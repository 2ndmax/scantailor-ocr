// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DefaultParamsDialog.h"

#include <core/gui/IconProvider.h>
#include <filters/deskew/Params.h>
#include <filters/output/ColorParams.h>
#include <filters/output/DewarpingOptions.h>
#include <filters/output/PictureShapeOptions.h>
#include <filters/output/ui/BinarizationMethods.h>
#include <filters/output/ui/ColorReductionControls.h>
#include <filters/output/ui/DewarpingMethodBox.h>
#include <filters/page_split/LayoutType.h>

#include <QCoreApplication>
#include <QLineEdit>
#include <QLocale>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QWindow>
#include <QtWidgets/QButtonGroup>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

#include "CollapsibleGroupBox.h"
#include "CoreUtils.h"
#include "DefaultParamsProfileController.h"
#include "ExportFormatsPanel.h"
#include "OcrPanel.h"
#include "PdfCompressionPanel.h"
#include "TiffCompressionPanel.h"
#include "UnitsProvider.h"
#include "WidgetUtils.h"

using namespace core;
using namespace page_split;
using namespace output;
using namespace page_layout;

DefaultParamsDialog::DefaultParamsDialog(QWidget* parent)
    : QDialog(parent), m_currentUnits(MILLIMETRES), m_links([this] { setupUiConnections(); }) {
  setupUi(this);
  setupOutputPanels();
  CollapsibleGroupBox::styleGroupBoxes(this);
  setupIcons();

  // The deskew mode buttons and the oblique mode buttons share a parent widget, so autoExclusive
  // would treat all four as one group. Explicit groups keep the two pairs apart.
  auto* deskewModeGroup = new QButtonGroup(this);
  deskewModeGroup->addButton(deskewAutoBtn);
  deskewModeGroup->addButton(deskewManualBtn);
  auto* deskewObliqueModeGroup = new QButtonGroup(this);
  deskewObliqueModeGroup->addButton(deskewObliqueAutoBtn);
  deskewObliqueModeGroup->addButton(deskewObliqueManualBtn);

  detectionMethodBox->addItem(tr("Edges"), EDGES_DETECTION);
  detectionMethodBox->addItem(tr("Spine line"), SPINE_LINE_DETECTION);

  output::controls::setupCommonControls<Ui::DefaultParamsDialog>(*this);
  QList<QGridLayout*> binarizationGrids = binarizationOptions->findChildren<QGridLayout*>();
  binarizationGrids.append(allMethodsLayout);
  WidgetUtils::alignLabelColumns(binarizationGrids);
  WidgetUtils::alignLabelColumns({pageDetectionGridLayout, gridLayout_6, contentDetectOptionsGrid});
  // "Reduce colors" starts where "Reduce noise" starts, its settings one indent further. The list
  // has its own row, so that its width doesn't move the fields of the settings.
  colorReductionChoiceLayout->setSpacing(segmenterChannelsLayout->horizontalSpacing());
  colorReductionLayout->setHorizontalSpacing(segmenterChannelsLayout->horizontalSpacing());
  // Percent fields are as wide as "100 %", the limits of the output size as "1000 %", the highest
  // enlargement.
  for (QSpinBox* spinBox : {maxEnlargeSpinBox, minReduceSpinBox}) {
    WidgetUtils::setNumberFieldWidth(spinBox, 1000);
  }
  for (QSpinBox* spinBox :
       {fillFactorSpinBox, borderToleranceSpinBox, pageDetectionToleranceSB, pictureShapeSensitivitySB}) {
    WidgetUtils::setNumberFieldWidth(spinBox, 100);
  }
  // Pixel fields of the filters are as wide as "999 px", fields without a unit as "-100".
  for (QSpinBox* spinBox :
       {chromaRadius, subtractBgRadius, knnRadius, wienerWindowSize, sharpenRadius, methodWindowSize}) {
    WidgetUtils::setNumberFieldWidth(spinBox, 999);
  }
  for (QAbstractSpinBox* spinBox : std::initializer_list<QAbstractSpinBox*>{
           chromaGrayLimit, subtractBgCoef, knnCoef, wienerCoef, sharpenCoef, otsuDelta, methodDelta, methodCoef,
           lowerBound, upperBound, coloredDimmingSB, redAdjustmentSB, greenAdjustmentSB, blueAdjustmentSB,
           reduceNoiseSB, kmeansColorsSB, posterizeLevelSB}) {
    WidgetUtils::setNumberFieldWidth(spinBox, -100, 0);
  }

  m_verticalMargins.setup(topMarginSpinBox, bottomMarginSpinBox, topBottomLink);
  m_horizontalMargins.setup(leftMarginSpinBox, rightMarginSpinBox, leftRightLink);

  m_alignmentControls.setup<Ui::DefaultParamsDialog>(*this);

  angleSpinBox->setRange(-deskew::MAX_DESKEW_ANGLE_DEG, deskew::MAX_DESKEW_ANGLE_DEG);
  WidgetUtils::setNumberFieldWidth(angleSpinBox, -deskew::MAX_DESKEW_ANGLE_DEG);
  // The items follow the order of deskew::SkewDetection, as in the Deskew step.
  deskewDetectionCB->addItem(QCoreApplication::translate("deskew::OptionsWidget", "Content"));
  deskewDetectionCB->addItem(QCoreApplication::translate("deskew::OptionsWidget", "Top page edge"));

  despeckleSlider->setMinimum(qRound(1.0 * 10));
  despeckleSlider->setMaximum(qRound(3.0 * 10));

  DefaultParamsProfileController::Host profileHost{
      this,
      tabWidget,
      profileCB,
      profileSaveButton,
      profileDeleteButton,
      readOnlyProfileHint,
      &m_links,
      [this](const DefaultParams& params) { loadParams(params); },
      [this] { return currentParams(); },
  };
  m_profileController = std::make_unique<DefaultParamsProfileController>(std::move(profileHost), this);
  m_profileController->initialize();

  connect(binarizationOptions, &QStackedWidget::currentChanged, this,
          &DefaultParamsDialog::updateBinarizationPageSizes);
  updateBinarizationPageSizes();

  setupUiConnections();
}

DefaultParamsDialog::~DefaultParamsDialog() = default;

void DefaultParamsDialog::updateBinarizationPageSizes() {
  // Only the page of the chosen method counts for the height, so the smoothing options follow
  // right below its settings. The widest page still counts for the width, so the window keeps
  // its width when the method changes.
  for (int i = 0; i < binarizationOptions->count(); ++i) {
    QWidget* methodPage = binarizationOptions->widget(i);
    const bool current = (i == binarizationOptions->currentIndex());
    methodPage->setSizePolicy(QSizePolicy::Preferred, current ? QSizePolicy::Preferred : QSizePolicy::Ignored);
  }
  binarizationOptions->updateGeometry();
}

void DefaultParamsDialog::showEvent(QShowEvent* event) {
  QDialog::showEvent(event);
  // Before the window appears on the screen.
  if (!m_fittedToContents) {
    m_fittedToContents = true;
    fitToContents();
  }
}

void DefaultParamsDialog::fitToContents() {
  QSize available(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
  if (const QScreen* screen = this->screen()) {
    available = screen->availableGeometry().size() - QSize(40, 80);
  }

  // A scroll area asks for little space on its own, so the window would open smaller than its
  // contents. For the first layout, each one asks for the full size of its contents. The width
  // stays the minimum, with room for a vertical scroll bar, so only the height ever scrolls.
  // A tab that was never shown reports too small a size, so each one is shown once.
  // The Output tab, with its many filters, is much taller than the others. It gets one and a half
  // times the height of the tallest other tab and scrolls beyond that; the others never scroll.
  const int currentTab = tabWidget->currentIndex();
  const int outputTab = tabWidget->indexOf(tab_6);
  std::vector<QScrollArea*> scrollAreas;
  std::vector<QScrollArea*> outputScrollAreas;
  int otherTabsHeight = 0;
  for (int i = 0; i < tabWidget->count(); ++i) {
    tabWidget->setCurrentIndex(i);
    // Only once polished, with the style sheet applied, do the widgets report their final size;
    // measured earlier, the Output tab came out too narrow and got a horizontal scroll bar.
    tabWidget->widget(i)->ensurePolished();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    for (QScrollArea* area : tabWidget->widget(i)->findChildren<QScrollArea*>()) {
      QWidget* contents = area->widget();
      if (!contents) {
        continue;
      }
      const int frame = 2 * area->frameWidth();
      const int scrollBar = style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, area);
      const QSize hint = contents->sizeHint();
      area->setMinimumSize(std::min(hint.width() + frame + scrollBar, available.width()), hint.height() + frame);
      scrollAreas.push_back(area);
      if (i == outputTab) {
        outputScrollAreas.push_back(area);
      } else {
        otherTabsHeight = std::max(otherTabsHeight, hint.height() + frame);
      }
    }
  }
  for (QScrollArea* area : outputScrollAreas) {
    area->setMinimumHeight(std::min(area->minimumHeight(), otherTabsHeight * 6 / 5));
  }
  tabWidget->setCurrentIndex(currentTab);

  // The layouts take the new minimum sizes into account only with their pending layout requests,
  // otherwise the window grows later, after it has been centered.
  QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
  layout()->invalidate();
  layout()->activate();
  // Not adjustSize(): it limits a window to two thirds of the screen.
  resize(sizeHint().expandedTo(minimumSizeHint()).boundedTo(available));
  // The dialog was centered for its earlier size. Center it again, with its title bar and frame,
  // and keep it on the screen.
  QMargins frame;
  if (const QWindow* window = windowHandle()) {
    frame = window->frameMargins();
  }
  const QSize frameSize = size() + QSize(frame.left() + frame.right(), frame.top() + frame.bottom());
  const QRect screenRect = this->screen() ? this->screen()->availableGeometry() : QRect();
  const QPoint center = parentWidget() ? parentWidget()->window()->frameGeometry().center() : screenRect.center();
  QPoint topLeft = center - QPoint(frameSize.width() / 2, frameSize.height() / 2);
  if (screenRect.isValid()) {
    topLeft.setX(std::max(screenRect.left(), std::min(topLeft.x(), screenRect.right() + 1 - frameSize.width())));
    topLeft.setY(std::max(screenRect.top(), std::min(topLeft.y(), screenRect.bottom() + 1 - frameSize.height())));
  }
  move(topLeft);

  // Afterwards the window may be made lower again, but not narrower.
  for (QScrollArea* area : scrollAreas) {
    area->setMinimumHeight(0);
  }
}

void DefaultParamsDialog::updateFixOrientationDisplay(const DefaultParams::FixOrientationParams& params) {
  m_orthogonalRotation = params.imageRotation;
  setRotationPixmap();
}

void DefaultParamsDialog::updatePageSplitDisplay(const DefaultParams::PageSplitParams& params) {
  LayoutType layoutType = params.layoutType;
  if (layoutType == AUTO_LAYOUT_TYPE) {
    layoutAutoBtn->setChecked(true);
    pageLayoutGroup->setEnabled(false);
  } else {
    layoutManualBtn->setChecked(true);
    pageLayoutGroup->setEnabled(true);
  }

  switch (layoutType) {
    case AUTO_LAYOUT_TYPE:
      // Uncheck all buttons. Can only be done
      // by playing with exclusiveness.
      twoPagesBtn->setChecked(true);
      twoPagesBtn->setAutoExclusive(false);
      twoPagesBtn->setChecked(false);
      twoPagesBtn->setAutoExclusive(true);
      break;
    case SINGLE_PAGE_UNCUT:
      singlePageUncutBtn->setChecked(true);
      break;
    case PAGE_PLUS_OFFCUT:
      pagePlusOffcutBtn->setChecked(true);
      break;
    case TWO_PAGES:
      twoPagesBtn->setChecked(true);
      break;
  }

  if (params.pageOrder == Qt::RightToLeft) {
    rightFirstBtn->setChecked(true);
  } else {
    leftFirstBtn->setChecked(true);
  }
  detectionMethodBox->setCurrentIndex(detectionMethodBox->findData(params.detectionMethod));
}

void DefaultParamsDialog::updateDeskewDisplay(const DefaultParams::DeskewParams& params) {
  AutoManualMode mode = params.mode;
  if (mode == MODE_AUTO) {
    deskewAutoBtn->setChecked(true);
  } else {
    deskewManualBtn->setChecked(true);
  }
  angleSpinBox->setEnabled(mode == MODE_MANUAL);
  // With the sign the Deskew step shows, so that an angle reads the same in both.
  angleSpinBox->setValue(deskew::degreesToSpinBox(params.deskewAngleDeg));
  deskewDetectionLabel->setEnabled(mode == MODE_AUTO);
  deskewDetectionCB->setEnabled(mode == MODE_AUTO);
  deskewDetectionCB->setCurrentIndex(params.detection);
  if (params.autoOblique) {
    deskewObliqueAutoBtn->setChecked(true);
  } else {
    deskewObliqueManualBtn->setChecked(true);
  }
}

void DefaultParamsDialog::updatePageDetectControls(const AutoManualMode mode) {
  pageDetectOptions->setEnabled(mode != MODE_DISABLED);
  fineTuneBtn->setEnabled(mode == MODE_AUTO);
  pageDetectionWidget->setEnabled(mode == MODE_AUTO);
  dimensionsWidget->setEnabled(mode == MODE_MANUAL);
}

void DefaultParamsDialog::updateSelectContentDisplay(const DefaultParams::SelectContentParams& params) {
  const AutoManualMode pageDetectMode = params.pageDetectMode;
  updatePageDetectControls(pageDetectMode);
  switch (pageDetectMode) {
    case MODE_AUTO:
      pageDetectAutoBtn->setChecked(true);
      break;
    case MODE_MANUAL:
      pageDetectManualBtn->setChecked(true);
      break;
    case MODE_DISABLED:
      pageDetectDisableBtn->setChecked(true);
      break;
  }

  if (params.contentDetectEnabled) {
    contentDetectAutoBtn->setChecked(true);
  } else {
    contentDetectDisableBtn->setChecked(true);
  }
  const select_content::DetectionOptions& detection = params.detectionOptions;
  fillFactorSpinBox->setValue(detection.fillFactor());
  borderToleranceSpinBox->setValue(detection.borderTolerance());
  ignorePageBoxCB->setChecked(detection.ignorePageBox());
  contentDetectOptions->setEnabled(params.contentDetectEnabled);

  const QSizeF& pageDetectionBox = params.getPageDetectionBox();
  pageDetectionBoxWidthSB->setValue(pageDetectionBox.width());
  pageDetectionBoxHeightSB->setValue(pageDetectionBox.height());
  pageDetectionToleranceSB->setValue(qRound(params.getPageDetectionTolerance() * 100));

  const QSizeF& pageRectSize = params.pageRectSize;
  widthSpinBox->setValue(pageRectSize.width());
  heightSpinBox->setValue(pageRectSize.height());
  fineTuneBtn->setChecked(params.fineTuneCorners);
}

void DefaultParamsDialog::updatePageLayoutDisplay(const DefaultParams::PageLayoutParams& params) {
  autoMargins->setChecked(params.autoMargins);
  marginsWidget->setEnabled(!params.autoMargins);

  const page_layout::OutputSizeOptions& outputSizeOptions = params.outputSizeOptions;
  ownTargetSizeCB->setChecked(outputSizeOptions.hasOwnTargetSize());
  targetWidthSpinBox->setValue(outputSizeOptions.targetSizeMM().width());
  targetHeightSpinBox->setValue(outputSizeOptions.targetSizeMM().height());
  maxEnlargeSpinBox->setValue(outputSizeOptions.maxEnlargePercent());
  minReduceSpinBox->setValue(outputSizeOptions.minReducePercent());
  updateTargetSizeEnabled();

  const Margins& margins = params.hardMargins;
  topMarginSpinBox->setValue(margins.top());
  rightMarginSpinBox->setValue(margins.right());
  bottomMarginSpinBox->setValue(margins.bottom());
  leftMarginSpinBox->setValue(margins.left());

  m_verticalMargins.load(margins.top(), margins.bottom());
  m_horizontalMargins.load(margins.left(), margins.right());

  m_alignmentControls.load(params.alignment);
}

void DefaultParamsDialog::updateOutputDisplay(const DefaultParams::OutputParams& params) {
  const ColorParams& colorParams = params.colorParams;
  output::controls::displayColorMode<Ui::DefaultParamsDialog>(*this, colorParams.colorMode());

  const ColorCommonOptions& colorCommonOptions = colorParams.colorCommonOptions();
  const BlackWhiteOptions& blackWhiteOptions = colorParams.blackWhiteOptions();
  fillMarginsCB->setChecked(colorCommonOptions.fillMargins());
  fillOffcutCB->setChecked(colorCommonOptions.fillOffcut());
  fillOutsidePageBoxCB->setChecked(colorCommonOptions.fillOutsidePageBox());
  m_bwNormalizeIllumination = blackWhiteOptions.normalizeIllumination();
  m_colorNormalizeIllumination = colorCommonOptions.normalizeIllumination();
  grayscaleOutputCB->setChecked(colorCommonOptions.isGrayscaleOutput());
  savitzkyGolaySmoothingCB->setChecked(blackWhiteOptions.isSavitzkyGolaySmoothingEnabled());
  morphologicalSmoothingCB->setChecked(blackWhiteOptions.isMorphologicalSmoothingEnabled());

  fillingColorBox->setCurrentIndex(fillingColorBox->findData(colorCommonOptions.getFillingColor()));

  m_enhancements.load<Ui::DefaultParamsDialog>(*this, colorCommonOptions, &QWidget::setEnabled);
  const auto& segmenterOptions = blackWhiteOptions.segmenter();
  color_reduction::loadSegmenter<Ui::DefaultParamsDialog>(*this, segmenterOptions);
  m_textColorReduction = color_reduction::textChoice(segmenterOptions);
  m_pagePosterize = colorCommonOptions.getPosterizationOptions().isEnabled();
  updateColorReductionControls();
  color_reduction::loadPosterization<Ui::DefaultParamsDialog>(*this, colorCommonOptions.getPosterizationOptions());

  thresholdMethodBox->setCurrentIndex(thresholdMethodBox->findData(blackWhiteOptions.getBinarizationMethod()));
  m_binarizationMethod = blackWhiteOptions.getBinarizationMethod();
  m_methodValues = blackWhiteOptions;
  showMethodValues();
  lowerBound->setValue(blackWhiteOptions.getLowerBound());
  upperBound->setValue(blackWhiteOptions.getUpperBound());
  coloredDimmingSB->setValue(blackWhiteOptions.getColoredDimming());

  output::controls::loadPictureShape<Ui::DefaultParamsDialog>(*this, params.pictureShapeOptions);

  m_outputDpi = params.dpi.vertical();
  dpiSelector->setEditText(CoreUtils::dpiText(m_outputDpi));

  output::controls::loadSplitting<Ui::DefaultParamsDialog>(*this, params.splittingOptions);
  output::controls::loadDespeckle<Ui::DefaultParamsDialog>(*this, params.despeckleLevel);
  output::controls::loadDewarping<Ui::DefaultParamsDialog>(*this, params.dewarpingOptions, params.depthPerception);

  // update the display
  thresholdMethodChanged(thresholdMethodBox->currentIndex());
  updateEqualizeIlluminationDisplay();
}

void DefaultParamsDialog::setupUiConnections() {
  m_links.bind(rotateLeftBtn, &QAbstractButton::clicked, this, &DefaultParamsDialog::rotateLeft);
  m_links.bind(rotateRightBtn, &QAbstractButton::clicked, this, &DefaultParamsDialog::rotateRight);
  m_links.bind(layoutManualBtn, &QAbstractButton::toggled, this, &DefaultParamsDialog::layoutModeToggled);
  m_links.bind(deskewAutoBtn, &QAbstractButton::toggled, this, &DefaultParamsDialog::deskewModeChanged);
  m_links.bind(pageDetectAutoBtn, &QAbstractButton::toggled, this, &DefaultParamsDialog::pageDetectAutoToggled);
  m_links.bind(contentDetectAutoBtn, &QAbstractButton::toggled, contentDetectOptions, &QWidget::setEnabled);
  m_links.bind(pageDetectManualBtn, &QAbstractButton::toggled, this, &DefaultParamsDialog::pageDetectManualToggled);
  m_links.bind(pageDetectDisableBtn, &QAbstractButton::toggled, this, &DefaultParamsDialog::pageDetectDisableToggled);
  m_links.bind(autoMargins, &QAbstractButton::toggled, this, &DefaultParamsDialog::autoMarginsToggled);
  m_links.bind(hAlignmentModeCB, &QComboBox::currentIndexChanged, this, &DefaultParamsDialog::alignmentModeChanged);
  m_links.bind(vAlignmentModeCB, &QComboBox::currentIndexChanged, this, &DefaultParamsDialog::alignmentModeChanged);
  m_links.bind(matchSizeModeCB, &QComboBox::currentIndexChanged, this, &DefaultParamsDialog::matchSizeModeChanged);
  m_links.bind(ownTargetSizeCB, &QAbstractButton::toggled, this, &DefaultParamsDialog::updateTargetSizeEnabled);
  m_verticalMargins.bind(m_links, this, [] {}, [this](bool) { m_verticalMargins.useSmallerMargin(); });
  m_horizontalMargins.bind(m_links, this, [] {}, [this](bool) { m_horizontalMargins.useSmallerMargin(); });
  m_links.bind(blackOnWhiteDetectionCB, &QAbstractButton::toggled, blackOnWhiteDetectionAtOutputCB,
               &QWidget::setEnabled);
  m_links.bind(colorModeBWBtn, &QAbstractButton::clicked, this, [this] { colorModeChanged(BLACK_AND_WHITE); });
  m_links.bind(colorModeColorBtn, &QAbstractButton::clicked, this, [this] { colorModeChanged(COLOR_GRAYSCALE); });
  m_links.bind(colorModeMixedBtn, &QAbstractButton::clicked, this, [this] { colorModeChanged(MIXED); });
  m_links.bind(thresholdMethodBox, &QComboBox::currentIndexChanged, this, &DefaultParamsDialog::thresholdMethodChanged);
  m_links.bind(pictureShapeSelector, &QComboBox::currentIndexChanged, this, &DefaultParamsDialog::pictureShapeChanged);
  m_links.bind(equalizeIlluminationCB, &QAbstractButton::clicked, this,
               &DefaultParamsDialog::equalizeIlluminationToggled);
  m_links.bind(equalizeIlluminationColorCB, &QAbstractButton::clicked, this,
               &DefaultParamsDialog::equalizeIlluminationColorToggled);
  m_links.bind(splittingCB, &QAbstractButton::clicked, this, &DefaultParamsDialog::splittingToggled);
  m_links.bind(bwForegroundRB, &QAbstractButton::clicked, this, &DefaultParamsDialog::bwForegroundToggled);
  m_links.bind(colorForegroundRB, &QAbstractButton::clicked, this, &DefaultParamsDialog::colorForegroundToggled);
  m_links.bind(dpiSelector, &QComboBox::activated, this, &DefaultParamsDialog::dpiSelectionChanged);
  m_links.bind(dpiSelector->lineEdit(), &QLineEdit::editingFinished, this, &DefaultParamsDialog::dpiSelectionChanged);
  m_links.bind(fillOffcutCB, &QAbstractButton::clicked, this, &DefaultParamsDialog::fillOffcutToggled);
  m_links.bind(fillOutsidePageBoxCB, &QAbstractButton::clicked, this, &DefaultParamsDialog::fillOutsidePageBoxToggled);
  for (const auto& [cb, widget] : std::initializer_list<std::pair<QCheckBox*, QWidget*>>{
           {chromaCB, chromaOptionsWidget},
           {subtractBgCB, subtractBgOptionsWidget},
           {knnCB, knnOptionsWidget},
           {sharpenCB, sharpenOptionsWidget},
           {wienerCB, wienerOptionsWidget},
       }) {
    m_links.bind(cb, &QAbstractButton::clicked, widget, &QWidget::setEnabled);
  }
  m_links.bind(dewarpingCB, &QAbstractButton::clicked, this, &DefaultParamsDialog::dewarpingModeChanged);
  m_links.bind(dewarpingMethodBox, &QComboBox::activated, this, &DefaultParamsDialog::dewarpingModeChanged);
  m_links.bind(depthPerceptionSlider, &QAbstractSlider::valueChanged, this,
               &DefaultParamsDialog::depthPerceptionChangedSlot);
  m_profileController->bindConnections(m_links);
  m_links.bind(colorSegmentationCB, &QAbstractButton::clicked, this, &DefaultParamsDialog::colorSegmentationToggled);
  m_links.bind(colorReductionCB, qOverload<int>(&QComboBox::currentIndexChanged), this,
               &DefaultParamsDialog::colorReductionChanged);
  m_links.bind(despeckleCB, &QAbstractButton::clicked, this, &DefaultParamsDialog::despeckleToggled);
  m_links.bind(despeckleSlider, &QAbstractSlider::valueChanged, this,
               &DefaultParamsDialog::despeckleSliderValueChanged);
}

void DefaultParamsDialog::rotateLeft() {
  OrthogonalRotation rotation(m_orthogonalRotation);
  rotation.prevClockwiseDirection();
  setRotation(rotation);
}

void DefaultParamsDialog::rotateRight() {
  OrthogonalRotation rotation(m_orthogonalRotation);
  rotation.nextClockwiseDirection();
  setRotation(rotation);
}

void DefaultParamsDialog::setRotation(const OrthogonalRotation& rotation) {
  if (rotation == m_orthogonalRotation) {
    return;
  }

  m_orthogonalRotation = rotation;
  setRotationPixmap();
}

void DefaultParamsDialog::setRotationPixmap() {
  const int degrees = m_orthogonalRotation.toDegrees();
  assert((degrees == 0) || (degrees == 90) || (degrees == 180) || (degrees == 270));
  const QIcon icon = IconProvider::getInstance().getIcon(QStringLiteral("orientation-%1").arg(degrees));
  rotationIndicator->setPixmap(icon.pixmap(QSize(32, 32)));
  rotationAngleLabel->setText(QStringLiteral("%1\u00B0").arg(degrees));
}

void DefaultParamsDialog::layoutModeToggled(const bool manual) {
  if (!manual) {
    // Uncheck all buttons. Can only be done
    // by playing with exclusiveness.
    twoPagesBtn->setChecked(true);
    twoPagesBtn->setAutoExclusive(false);
    twoPagesBtn->setChecked(false);
    twoPagesBtn->setAutoExclusive(true);
  } else {
    singlePageUncutBtn->setChecked(true);
  }
  pageLayoutGroup->setEnabled(manual);
}

void DefaultParamsDialog::deskewModeChanged(const bool autoMode) {
  angleSpinBox->setEnabled(!autoMode);
  deskewDetectionLabel->setEnabled(autoMode);
  deskewDetectionCB->setEnabled(autoMode);
}

void DefaultParamsDialog::pageDetectAutoToggled(const bool checked) {
  if (!checked) {
    return;  // The button checked instead does the work.
  }
  updatePageDetectControls(MODE_AUTO);
}

void DefaultParamsDialog::pageDetectManualToggled(const bool checked) {
  if (!checked) {
    return;
  }
  updatePageDetectControls(MODE_MANUAL);
}

void DefaultParamsDialog::pageDetectDisableToggled(const bool checked) {
  if (!checked) {
    return;
  }
  updatePageDetectControls(MODE_DISABLED);
}

void DefaultParamsDialog::autoMarginsToggled(const bool checked) {
  marginsWidget->setEnabled(!checked);
}

void DefaultParamsDialog::alignmentModeChanged(int /*index*/) {
  m_alignmentControls.update(m_alignmentControls.value());
}

void DefaultParamsDialog::updateTargetSizeEnabled() {
  const bool own = ownTargetSizeCB->isChecked();
  targetSizeLabel->setEnabled(own);
  targetWidthSpinBox->setEnabled(own);
  targetSizeTimesLabel->setEnabled(own);
  targetHeightSpinBox->setEnabled(own);
}

void DefaultParamsDialog::matchSizeModeChanged(int /*index*/) {
  m_alignmentControls.update(m_alignmentControls.value());
}

ColorMode DefaultParamsDialog::currentColorMode() const {
  return output::controls::currentColorMode<Ui::DefaultParamsDialog>(*this);
}

void DefaultParamsDialog::colorModeChanged(const ColorMode colorMode) {
  output::controls::displayColorMode<Ui::DefaultParamsDialog>(*this, colorMode);
  updateEqualizeIlluminationDisplay();
  updateColorReductionControls();
}

void DefaultParamsDialog::thresholdMethodChanged(const int idx) {
  const auto method = static_cast<BinarizationMethod>(thresholdMethodBox->itemData(idx).toInt());
  // The fields show one method at a time; the values of the others wait here.
  m_methodValues.setValues(static_cast<BinarizationMethod>(m_binarizationMethod), methodValuesInFields());
  m_binarizationMethod = method;
  showMethodValues();
  methodCoef->setToolTip(binarizationCoefToolTip(method));

  // Otsu has no window and no strength, all other methods have the same fields.
  binarizationOptions->setCurrentWidget((method == T_OTSU) ? page : page_2);
}

BlackWhiteOptions::MethodValues DefaultParamsDialog::methodValuesInFields() const {
  const QDoubleSpinBox* const delta = (m_binarizationMethod == T_OTSU) ? otsuDelta : methodDelta;
  return {static_cast<int>(delta->value()), methodCoef->value(), methodWindowSize->value()};
}

void DefaultParamsDialog::showMethodValues() {
  const BlackWhiteOptions::MethodValues values
      = m_methodValues.values(static_cast<BinarizationMethod>(m_binarizationMethod));
  otsuDelta->setValue(values.thresholdAdjustment);
  methodDelta->setValue(values.thresholdAdjustment);
  methodWindowSize->setValue(values.windowSize);
  methodCoef->setValue(values.coef);
}

void DefaultParamsDialog::pictureShapeChanged(const int idx) {
  const auto shapeMode = static_cast<PictureShape>(pictureShapeSelector->itemData(idx).toInt());
  output::controls::updatePictureShapeEnabled<Ui::DefaultParamsDialog>(*this, shapeMode);
}

void DefaultParamsDialog::equalizeIlluminationToggled(const bool checked) {
  // As in the Output step: the color setting in color mode, otherwise the black and white one.
  const auto colorMode = currentColorMode();
  if (colorMode == COLOR_GRAYSCALE) {
    m_colorNormalizeIllumination = checked;
  } else {
    m_bwNormalizeIllumination = checked;
    if ((colorMode == MIXED) && !checked) {
      m_colorNormalizeIllumination = false;
    }
  }
  updateEqualizeIlluminationDisplay();
}

void DefaultParamsDialog::equalizeIlluminationColorToggled(const bool checked) {
  m_colorNormalizeIllumination = checked;
}

void DefaultParamsDialog::updateEqualizeIlluminationDisplay() {
  output::controls::displayEqualizeIllumination<Ui::DefaultParamsDialog>(
      *this, currentColorMode(), m_bwNormalizeIllumination, m_colorNormalizeIllumination);
}

void DefaultParamsDialog::splittingToggled(const bool checked) {
  output::controls::updateSplittingEnabled<Ui::DefaultParamsDialog>(*this, checked, bwForegroundRB->isChecked());
}

void DefaultParamsDialog::bwForegroundToggled(bool checked) {
  if (!checked) {
    return;
  }
  output::controls::updateSplittingEnabled<Ui::DefaultParamsDialog>(*this, splittingCB->isChecked(), true);
}

void DefaultParamsDialog::colorForegroundToggled(bool checked) {
  if (!checked) {
    return;
  }
  output::controls::updateSplittingEnabled<Ui::DefaultParamsDialog>(*this, splittingCB->isChecked(), false);
}

void DefaultParamsDialog::loadParams(const DefaultParams& stored) {
  auto block = m_links.block();

  const DefaultParams params
      = stored.inUnits(DefaultParams::displayUnits(stored.units, UnitsProvider::getInstance().getUnits()));

  // must be done before updating the displays in order to set the precise of the spin boxes
  updateUnits(params.units);

  updateFixOrientationDisplay(params.fixOrientation);
  updatePageSplitDisplay(params.pageSplit);
  updateDeskewDisplay(params.deskew);
  updateSelectContentDisplay(params.selectContent);
  updatePageLayoutDisplay(params.pageLayout);
  updateOutputDisplay(params.outputOptions);
  updateProcessingDisplay(params.processingOptions);

  m_loadedParams = std::make_unique<DefaultParams>(stored);
  m_shownAfterLoad = DefaultParamsProfileController::paramsAsXml(*buildParams());
}

void DefaultParamsDialog::updateProcessingDisplay(const ProcessingOptions& options) {
  // Deskew tab.
  blackOnWhiteDetectionCB->setChecked(options.blackOnWhiteDetection);
  blackOnWhiteDetectionAtOutputCB->setChecked(options.blackOnWhiteAtOutput);
  blackOnWhiteDetectionAtOutputCB->setEnabled(options.blackOnWhiteDetection);

  // The TIFF compression (Output tab) and the Export tab.
  m_tiffCompressionPanel->setCompression(options.tiffCompression);
  m_exportFormatsPanel->setOptions(options);
  m_pdfCompressionPanel->setOptions(options.pdf);
  m_ocrPanel->setOptions(options.ocr);
  updateExportPanels();
}

void DefaultParamsDialog::updateExportPanels() {
  ProcessingOptions options;
  m_exportFormatsPanel->storeOptions(options);
  const bool needsText = options.needsTextRecognition();
  m_ocrGroup->setEnabled(needsText);
  m_ocrPanel->setTextNeeded(needsText);
  m_pdfCompressionGroup->setEnabled(options.formats.pdf);
}

ProcessingOptions DefaultParamsDialog::buildProcessingOptions() const {
  ProcessingOptions options;
  options.blackOnWhiteDetection = blackOnWhiteDetectionCB->isChecked();
  options.blackOnWhiteAtOutput = blackOnWhiteDetectionAtOutputCB->isChecked();
  options.tiffCompression = m_tiffCompressionPanel->compression();
  m_pdfCompressionPanel->storeOptions(options.pdf);
  m_exportFormatsPanel->storeOptions(options);
  m_ocrPanel->storeOptions(options.ocr);
  return options;
}

void DefaultParamsDialog::setupOutputPanels() {
  auto newGroup = [](const QString& title, QWidget* panel) {
    auto* group = new QGroupBox(title);
    group->setAlignment(Qt::AlignCenter);
    auto* layout = new QVBoxLayout(group);
    layout->addWidget(panel);
    return group;
  };

  // The TIFF files are made in the Output step, so their compression follows its last panel, as
  // in the step.
  m_tiffCompressionPanel = new TiffCompressionPanel;
  verticalLayout_17->insertWidget(verticalLayout_17->indexOf(dewarpingPanel) + 1,
                                  newGroup(tr("TIFF Compression"), m_tiffCompressionPanel));

  // The Export step gets a tab of its own, built like the other tabs: a scroll area with the panels
  // centered at the top. Two columns: the formats with the text recognition below them, and the PDF
  // compression beside them.
  auto* pdfTab = new QWidget;
  auto* tabLayout = new QVBoxLayout(pdfTab);
  tabLayout->setContentsMargins(0, 9, 0, 3);
  auto* pdfScrollArea = new QScrollArea;
  pdfScrollArea->setWidgetResizable(true);
  tabLayout->addWidget(pdfScrollArea);
  auto* contents = new QWidget;
  pdfScrollArea->setWidget(contents);
  auto* grid = new QGridLayout(contents);
  grid->setColumnStretch(0, 1);
  grid->setColumnStretch(3, 1);
  grid->setRowStretch(2, 1);

  m_exportFormatsPanel = new ExportFormatsPanel;
  grid->addWidget(newGroup(tr("Formats"), m_exportFormatsPanel), 0, 1, Qt::AlignTop);
  m_ocrPanel = new OcrPanel;
  m_ocrGroup = newGroup(tr("Text Recognition (OCR)"), m_ocrPanel);
  grid->addWidget(m_ocrGroup, 1, 1, Qt::AlignTop);
  m_pdfCompressionPanel = new PdfCompressionPanel;
  m_pdfCompressionGroup = newGroup(tr("PDF Compression"), m_pdfCompressionPanel);
  grid->addWidget(m_pdfCompressionGroup, 0, 2, 2, 1, Qt::AlignTop);
  connect(m_exportFormatsPanel, &ExportFormatsPanel::optionsChanged, this, &DefaultParamsDialog::updateExportPanels);

  // After the Output tab, as the steps.
  tabWidget->insertTab(tabWidget->indexOf(tab_6) + 1, pdfTab, tr("Export"));
}

std::unique_ptr<DefaultParams> DefaultParamsDialog::buildParams() const {
  DefaultParams::FixOrientationParams fixOrientationParams(m_orthogonalRotation);

  LayoutType layoutType;
  if (layoutAutoBtn->isChecked()) {
    layoutType = AUTO_LAYOUT_TYPE;
  } else if (singlePageUncutBtn->isChecked()) {
    layoutType = SINGLE_PAGE_UNCUT;
  } else if (pagePlusOffcutBtn->isChecked()) {
    layoutType = PAGE_PLUS_OFFCUT;
  } else {
    layoutType = TWO_PAGES;
  }
  DefaultParams::PageSplitParams pageSplitParams(layoutType);
  pageSplitParams.pageOrder = rightFirstBtn->isChecked() ? Qt::RightToLeft : Qt::LeftToRight;
  pageSplitParams.detectionMethod = static_cast<SplitDetectionMethod>(detectionMethodBox->currentData().toInt());

  DefaultParams::DeskewParams deskewParams(deskew::spinBoxToDegrees(angleSpinBox->value()),
                                           deskewAutoBtn->isChecked() ? MODE_AUTO : MODE_MANUAL,
                                           deskewObliqueAutoBtn->isChecked());
  deskewParams.detection = static_cast<deskew::SkewDetection>(deskewDetectionCB->currentIndex());

  const AutoManualMode pageBoxMode = pageDetectDisableBtn->isChecked()  ? MODE_DISABLED
                                     : pageDetectManualBtn->isChecked() ? MODE_MANUAL
                                                                        : MODE_AUTO;
  DefaultParams::SelectContentParams selectContentParams(QSizeF(widthSpinBox->value(), heightSpinBox->value()),
                                                         !contentDetectDisableBtn->isChecked(), pageBoxMode,
                                                         fineTuneBtn->isChecked());
  selectContentParams.detectionOptions = select_content::DetectionOptions(
      fillFactorSpinBox->value(), borderToleranceSpinBox->value(), ignorePageBoxCB->isChecked());
  selectContentParams.setPageDetectionBox(QSizeF(pageDetectionBoxWidthSB->value(), pageDetectionBoxHeightSB->value()));
  selectContentParams.setPageDetectionTolerance(pageDetectionToleranceSB->value() / 100.0);

  const Alignment alignment = m_alignmentControls.value();

  DefaultParams::PageLayoutParams pageLayoutParams(Margins(leftMarginSpinBox->value(), topMarginSpinBox->value(),
                                                           rightMarginSpinBox->value(), bottomMarginSpinBox->value()),
                                                   alignment, autoMargins->isChecked());
  page_layout::OutputSizeOptions outputSizeOptions;
  outputSizeOptions.setOwnTargetSize(ownTargetSizeCB->isChecked());
  // In the units of the profile, like the margins.
  outputSizeOptions.setTargetSizeMM(QSizeF(targetWidthSpinBox->value(), targetHeightSpinBox->value()));
  outputSizeOptions.setMaxEnlargePercent(maxEnlargeSpinBox->value());
  outputSizeOptions.setMinReducePercent(minReduceSpinBox->value());
  pageLayoutParams.outputSizeOptions = outputSizeOptions;

  const int dpi = m_outputDpi;
  ColorParams colorParams;
  colorParams.setColorMode(currentColorMode());

  ColorCommonOptions colorCommonOptions;
  colorCommonOptions.setFillingColor(static_cast<FillingColor>(fillingColorBox->currentData().toInt()));
  colorCommonOptions.setFillMargins(fillMarginsCB->isChecked());
  colorCommonOptions.setFillOffcut(fillOffcutCB->isChecked());
  colorCommonOptions.setFillOutsidePageBox(fillOutsidePageBoxCB->isChecked());
  m_enhancements.save<Ui::DefaultParamsDialog>(*this, colorCommonOptions);
  colorCommonOptions.setNormalizeIllumination(m_colorNormalizeIllumination);
  colorCommonOptions.setGrayscaleOutput(grayscaleOutputCB->isChecked());
  ColorCommonOptions::PosterizationOptions posterizationOptions = colorCommonOptions.getPosterizationOptions();
  color_reduction::savePosterization<Ui::DefaultParamsDialog>(*this, posterizationOptions, m_pagePosterize);
  colorCommonOptions.setPosterizationOptions(posterizationOptions);
  colorParams.setColorCommonOptions(colorCommonOptions);

  BlackWhiteOptions blackWhiteOptions;
  blackWhiteOptions.setNormalizeIllumination(m_bwNormalizeIllumination);
  blackWhiteOptions.setSavitzkyGolaySmoothingEnabled(savitzkyGolaySmoothingCB->isChecked());
  blackWhiteOptions.setMorphologicalSmoothingEnabled(morphologicalSmoothingCB->isChecked());
  BinarizationMethod binarizationMethod = static_cast<BinarizationMethod>(thresholdMethodBox->currentData().toInt());
  blackWhiteOptions.setBinarizationMethod(binarizationMethod);
  for (int i = 0; i < BlackWhiteOptions::METHOD_COUNT; ++i) {
    const auto method = static_cast<BinarizationMethod>(i);
    blackWhiteOptions.setValues(
        method, (method == binarizationMethod) ? methodValuesInFields() : m_methodValues.values(method));
  }
  blackWhiteOptions.setLowerBound(lowerBound->value());
  blackWhiteOptions.setUpperBound(upperBound->value());
  blackWhiteOptions.setColoredDimming(coloredDimmingSB->value());
  color_reduction::saveSegmenter<Ui::DefaultParamsDialog>(*this, blackWhiteOptions.segmenter(), m_textColorReduction);
  colorParams.setBlackWhiteOptions(blackWhiteOptions);

  const SplittingOptions splitOptions = output::controls::saveSplitting<Ui::DefaultParamsDialog>(*this);
  const PictureShapeOptions shapeOptions = output::controls::savePictureShape<Ui::DefaultParamsDialog>(*this);
  const DewarpingOptions dewarpingOptions = output::controls::saveDewarping<Ui::DefaultParamsDialog>(*this);
  const double despeckleLevel = output::controls::saveDespeckle<Ui::DefaultParamsDialog>(*this);

  DefaultParams::OutputParams outputParams{Dpi(dpi, dpi),
                                           colorParams,
                                           splitOptions,
                                           shapeOptions,
                                           DepthPerception(0.1 * depthPerceptionSlider->value()),
                                           dewarpingOptions,
                                           despeckleLevel};

  std::unique_ptr<DefaultParams> defaultParams = std::make_unique<DefaultParams>(
      fixOrientationParams, deskewParams, pageSplitParams, selectContentParams, pageLayoutParams, outputParams);
  defaultParams->units = m_currentUnits;
  defaultParams->processingOptions = buildProcessingOptions();
  return defaultParams;
}

void DefaultParamsDialog::updateUnits(const Units units) {
  m_currentUnits = units;
  unitsLabel->setText(unitsToLocalizedString(units));

  // Sizes, margins and target sizes alike; the unit is shown in the fields. As in the side bars:
  // sizes with three digits before the decimal point, in pixels four; margins up to 99.9 mm
  // (9.99 cm or in).
  const double widestMargin = (units == PIXELS) ? 999 : (units == MILLIMETRES) ? 99.9 : 9.99;
  const double widestSize = (units == PIXELS) ? 9999 : (units == MILLIMETRES) ? 999.9 : 99.99;
  for (QDoubleSpinBox* spinBox : {topMarginSpinBox, bottomMarginSpinBox, leftMarginSpinBox, rightMarginSpinBox}) {
    WidgetUtils::setUpLengthField(spinBox, units, widestMargin);
  }
  for (QDoubleSpinBox* spinBox : {widthSpinBox, heightSpinBox, pageDetectionBoxWidthSB, pageDetectionBoxHeightSB,
                                  targetWidthSpinBox, targetHeightSpinBox}) {
    WidgetUtils::setUpLengthField(spinBox, units, widestSize);
  }
}

void DefaultParamsDialog::dpiSelectionChanged() {
  if (const std::optional<int> dpi
      = output::controls::validateDpiInput(this, dpiSelector, m_checkingDpi, m_outputDpi)) {
    m_outputDpi = *dpi;
  }
}

void DefaultParamsDialog::fillOffcutToggled(const bool checked) {
  // Filling the offcut and filling outside the page box exclude each other, as in the Output step.
  if (checked) {
    fillOutsidePageBoxCB->setChecked(false);
  }
}

void DefaultParamsDialog::fillOutsidePageBoxToggled(const bool checked) {
  if (checked) {
    fillOffcutCB->setChecked(false);
  }
}

void DefaultParamsDialog::dewarpingModeChanged() {
  output::controls::updateDewarpingEnabled<Ui::DefaultParamsDialog>(
      *this, dewarpingCB->isChecked(), DewarpingMethodBox::selectedMethod(dewarpingMethodBox));
}

void DefaultParamsDialog::depthPerceptionChangedSlot(const int val) {
  WidgetUtils::showSliderValue(depthPerceptionSlider, depthPerceptionValueLabel, 0.1 * val);
}

void DefaultParamsDialog::accept() {
  if (m_profileController->commitChanges()) {
    QDialog::accept();
  }
}

std::unique_ptr<DefaultParams> DefaultParamsDialog::currentParams() const {
  std::unique_ptr<DefaultParams> shown = buildParams();
  // Unchanged since loading: the exact lengths, not those rounded to the decimals of the fields.
  if (m_loadedParams && (DefaultParamsProfileController::paramsAsXml(*shown) == m_shownAfterLoad)) {
    return std::make_unique<DefaultParams>(*m_loadedParams);
  }
  return shown;
}

void DefaultParamsDialog::colorSegmentationToggled(bool /*checked*/) {
  updateColorReductionControls();
}

void DefaultParamsDialog::updateColorReductionControls() {
  const bool text = color_reduction::forText(currentColorMode());
  const int choice
      = text ? m_textColorReduction : (m_pagePosterize ? color_reduction::POSTERIZE : color_reduction::NONE);
  color_reduction::display<Ui::DefaultParamsDialog>(*this, text, colorSegmentationCB->isChecked(), choice);
}

void DefaultParamsDialog::colorReductionChanged(const int index) {
  if (color_reduction::forText(currentColorMode())) {
    m_textColorReduction = index;
  } else {
    m_pagePosterize = (index == color_reduction::POSTERIZE);
  }
  updateColorReductionControls();
}

void DefaultParamsDialog::despeckleToggled(bool checked) {
  output::controls::updateDespeckleEnabled<Ui::DefaultParamsDialog>(*this, checked);
}

void DefaultParamsDialog::despeckleSliderValueChanged(int value) {
  WidgetUtils::showSliderValue(despeckleSlider, despeckleValueLabel, 0.1 * value);
}

void DefaultParamsDialog::setupIcons() {
  auto& iconProvider = IconProvider::getInstance();
  rotateLeftBtn->setIcon(iconProvider.getIcon("object-rotate-left"));
  rotateRightBtn->setIcon(iconProvider.getIcon("object-rotate-right"));
  singlePageUncutBtn->setIcon(iconProvider.getIcon("single_page_uncut"));
  pagePlusOffcutBtn->setIcon(iconProvider.getIcon("right_page_plus_offcut"));
  twoPagesBtn->setIcon(iconProvider.getIcon("two_pages"));
  leftFirstBtn->setIcon(iconProvider.getIcon("page_order_left_first"));
  rightFirstBtn->setIcon(iconProvider.getIcon("page_order_right_first"));
}
