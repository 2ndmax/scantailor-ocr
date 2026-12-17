// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DefaultParamsDialog.h"

#include <filters/output/ColorParams.h>
#include <filters/output/DewarpingOptions.h>
#include <filters/output/PictureShapeOptions.h>
#include <filters/output/ui/BinarizationPanel.h>
#include <filters/output/ui/OutputPanels.h>
#include <filters/select_content/ui/DetectionPanel.h>

#include <QCoreApplication>
#include <QLineEdit>
#include <QLocale>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStyle>
#include <QWindow>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

#include "CollapsibleGroupBox.h"
#include "CoreUtils.h"
#include "DefaultParamsProfileController.h"
#include "ExportOptionsPanel.h"
#include "ProfileSettingsXml.h"
#include "TiffCompressionPanel.h"
#include "UnitsProvider.h"
#include "WidgetUtils.h"

using namespace core;
using namespace output;
using namespace page_layout;

DefaultParamsDialog::DefaultParamsDialog(QWidget* parent)
    : QDialog(parent), m_currentUnits(MILLIMETRES), m_links([this] { setupUiConnections(); }) {
  setupUi(this);
  setupOutputPanels();
  CollapsibleGroupBox::styleGroupBoxes(this);
  rotationPanel->setProfileMode();
  deskewPanel->setProfileMode();

  m_split = std::make_unique<page_split::SplitControls>(page_split::SplitControls::Context::Profile, splitFields,
                                                        pageOrderLayout);

  output::controls::setupCommonControls<Form>(*this);

  m_layout = std::make_unique<page_layout::LayoutControls>(page_layout::LayoutControls::Context::Profile, marginsFields,
                                                           matchSizeFields, outputSizeFields, alignmentFields);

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
      [this](const ProjectProfile& params) { loadParams(params); },
      [this] { return currentParams(); },
  };
  m_profileController = std::make_unique<DefaultParamsProfileController>(std::move(profileHost), this);
  m_profileController->initialize();

  setupUiConnections();
}

DefaultParamsDialog::~DefaultParamsDialog() = default;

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

void DefaultParamsDialog::updatePageLayoutDisplay(const DefaultParams::PageLayoutParams& params) {
  m_layout->load(params, m_currentUnits);
}

void DefaultParamsDialog::updateOutputDisplay(const DefaultParams::OutputParams& params) {
  const ColorParams& colorParams = params.colorParams;
  output::controls::displayColorMode<Form>(*this, colorParams.colorMode());

  const ColorCommonOptions& colorCommonOptions = colorParams.colorCommonOptions();
  thresholdOptions->load(colorParams.blackWhiteOptions());
  colorModePanel->load(colorParams, ColorModePanel::MixedIllumination::ClearColor);
  fillingOptions->load(colorCommonOptions);

  denoisingOptions->load(colorCommonOptions, EnhancementPanel::Inactive::Disable);
  colorOperationsOptions->load(colorParams);

  pictureShapeOptions->load(params.pictureShapeOptions);

  m_outputDpi = params.dpi.vertical();
  dpiSelector->setEditText(CoreUtils::dpiText(m_outputDpi));

  splittingControls->load(params.splittingOptions);
  output::controls::loadDespeckle<Form>(*this, params.despeckleLevel);
  dewarpingControls->load(params.dewarpingOptions, params.depthPerception, DewarpingPanel::Results::Hide);
}

void DefaultParamsDialog::setupUiConnections() {
  m_links.bind(blackOnWhiteDetectionCB, &QAbstractButton::toggled, blackOnWhiteDetectionAtOutputCB,
               &QWidget::setEnabled);
  m_links.bind(colorModePanel, &ColorModePanel::modeChanged, this, &DefaultParamsDialog::colorModeChanged);
  m_links.bind(dpiSelector, &QComboBox::activated, this, &DefaultParamsDialog::dpiSelectionChanged);
  m_links.bind(dpiSelector->lineEdit(), &QLineEdit::editingFinished, this, &DefaultParamsDialog::dpiSelectionChanged);
  m_profileController->bindConnections(m_links);
  m_links.bind(despeckleCB, &QAbstractButton::clicked, this, &DefaultParamsDialog::despeckleToggled);
  m_links.bind(despeckleSlider, &QAbstractSlider::valueChanged, this,
               &DefaultParamsDialog::despeckleSliderValueChanged);
}

void DefaultParamsDialog::colorModeChanged(const ColorMode colorMode) {
  output::controls::displayColorMode<Form>(*this, colorMode);
  colorOperationsOptions->setColorMode(colorMode);
}

void DefaultParamsDialog::loadParams(const ProjectProfile& stored) {
  auto block = m_links.block();

  const DefaultParams params = stored.defaults.inUnits(
      DefaultParams::displayUnits(stored.defaults.units, UnitsProvider::getInstance().getUnits()));

  // must be done before updating the displays in order to set the precise of the spin boxes
  updateUnits(params.units);

  rotationPanel->setRotation(params.fixOrientation.imageRotation);
  m_split->load(params.pageSplit);
  deskewPanel->loadProfile(params.deskew);
  detectionPanel->loadProfile(params.selectContent, params.units);
  updatePageLayoutDisplay(params.pageLayout);
  updateOutputDisplay(params.outputOptions);
  updateProcessingDisplay(stored.processingOptions);

  m_loadedProfile = std::make_unique<ProjectProfile>(stored);
  const auto shown = buildParams();
  m_shownDefaults = profileSettingsXml(shown->defaults);
  m_shownProcessing = profileSettingsXml(shown->processingOptions);
}

void DefaultParamsDialog::updateProcessingDisplay(const ProcessingOptions& options) {
  // Deskew tab.
  blackOnWhiteDetectionCB->setChecked(options.blackOnWhiteDetection);
  blackOnWhiteDetectionAtOutputCB->setChecked(options.blackOnWhiteAtOutput);
  blackOnWhiteDetectionAtOutputCB->setEnabled(options.blackOnWhiteDetection);

  // The TIFF compression (Output tab) and the Export tab.
  m_tiffCompressionPanel->setCompression(options.tiffCompression);
  m_exportPanel->setOptions(options);
}

ProcessingOptions DefaultParamsDialog::buildProcessingOptions() const {
  ProcessingOptions options;
  options.blackOnWhiteDetection = blackOnWhiteDetectionCB->isChecked();
  options.blackOnWhiteAtOutput = blackOnWhiteDetectionAtOutputCB->isChecked();
  options.tiffCompression = m_tiffCompressionPanel->compression();
  m_exportPanel->storeOptions(options);
  return options;
}

void DefaultParamsDialog::setupOutputPanels() {
  auto* tiffGroup = new QGroupBox(tr("TIFF Compression"));
  tiffGroup->setAlignment(Qt::AlignCenter);
  auto* layout = new QVBoxLayout(tiffGroup);
  m_tiffCompressionPanel = new TiffCompressionPanel;
  layout->addWidget(m_tiffCompressionPanel);
  verticalLayout_17->insertWidget(verticalLayout_17->indexOf(dewarpingPanel) + 1, tiffGroup);

  auto* exportTab = new QWidget;
  auto* tabLayout = new QVBoxLayout(exportTab);
  tabLayout->setContentsMargins(0, 9, 0, 3);
  auto* scrollArea = new QScrollArea;
  scrollArea->setWidgetResizable(true);
  tabLayout->addWidget(scrollArea);
  m_exportPanel = new ExportOptionsPanel(ExportOptionsPanel::Context::Profile);
  scrollArea->setWidget(m_exportPanel);
  tabWidget->insertTab(tabWidget->indexOf(tab_6) + 1, exportTab, tr("Export"));
}

std::unique_ptr<ProjectProfile> DefaultParamsDialog::buildParams() const {
  DefaultParams::FixOrientationParams fixOrientationParams(rotationPanel->rotation());

  const auto pageSplitParams = m_split->value();

  const auto deskewParams = deskewPanel->profile();

  const auto selectContentParams = detectionPanel->profile();

  const auto& pageLayoutParams = m_layout->value();

  const int dpi = m_outputDpi;
  ColorParams colorParams;

  ColorCommonOptions colorCommonOptions;
  fillingOptions->save(colorCommonOptions);
  denoisingOptions->save(colorCommonOptions);
  colorParams.setColorCommonOptions(colorCommonOptions);

  BlackWhiteOptions blackWhiteOptions;
  thresholdOptions->save(blackWhiteOptions);
  colorParams.setBlackWhiteOptions(blackWhiteOptions);
  colorModePanel->save(colorParams);
  colorOperationsOptions->save(colorParams);

  const double despeckleLevel = output::controls::saveDespeckle<Form>(*this);

  DefaultParams::OutputParams outputParams{Dpi(dpi, dpi),
                                           colorParams,
                                           splittingControls->value(),
                                           pictureShapeOptions->value(),
                                           dewarpingControls->depth(),
                                           dewarpingControls->value(),
                                           despeckleLevel};

  auto profile = std::make_unique<ProjectProfile>();
  profile->defaults = DefaultParams(fixOrientationParams, deskewParams, pageSplitParams, selectContentParams,
                                    pageLayoutParams, outputParams);
  profile->defaults.units = m_currentUnits;
  profile->processingOptions = buildProcessingOptions();
  return profile;
}

void DefaultParamsDialog::updateUnits(const Units units) {
  m_currentUnits = units;
  unitsLabel->setText(unitsToLocalizedString(units));
}

void DefaultParamsDialog::dpiSelectionChanged() {
  if (const std::optional<int> dpi
      = output::controls::validateDpiInput(this, dpiSelector, m_checkingDpi, m_outputDpi)) {
    m_outputDpi = *dpi;
  }
}

void DefaultParamsDialog::accept() {
  if (m_profileController->commitChanges()) {
    QDialog::accept();
  }
}

std::unique_ptr<ProjectProfile> DefaultParamsDialog::currentParams() const {
  std::unique_ptr<ProjectProfile> shown = buildParams();
  // Keep the original precision of each part that the user left alone.
  if (m_loadedProfile) {
    if (profileSettingsXml(shown->defaults) == m_shownDefaults) {
      shown->defaults = m_loadedProfile->defaults;
    }
    if (profileSettingsXml(shown->processingOptions) == m_shownProcessing) {
      shown->processingOptions = m_loadedProfile->processingOptions;
    }
  }
  return shown;
}

void DefaultParamsDialog::despeckleToggled(bool checked) {
  output::controls::updateDespeckleEnabled<Form>(*this, checked);
}

void DefaultParamsDialog::despeckleSliderValueChanged(int value) {
  WidgetUtils::showSliderValue(despeckleSlider, despeckleValueLabel, 0.1 * value);
}
