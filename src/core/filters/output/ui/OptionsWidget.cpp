// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OptionsWidget.h"

#include <tiff.h>

#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <algorithm>
#include <utility>

#include "../OutputProcessingParams.h"
#include "../OutputZoneOps.h"
#include "../Params.h"
#include "../Settings.h"
#include "ApplicationSettings.h"
#include "ApplyParamsDialog.h"
#include "BinarizationMethods.h"
#include "ColorModeDetector.h"
#include "ColorReductionControls.h"
#include "CoreUtils.h"
#include "DewarpingMethodBox.h"
#include "OptionsWidgetBinarizationLocal.h"
#include "OptionsWidgetBinarizationOtsu.h"
#include "PhotoAdjustmentsControls.h"
#include "ProcessingOptions.h"
#include "TiffCompressionPanel.h"
#include "WidgetUtils.h"

using namespace core;

namespace output {
OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings,
                             std::shared_ptr<ProcessingOptions> processingOptions,
                             const PageSelectionAccessor& pageSelectionAccessor,
                             std::shared_ptr<LastImageViewTab> lastTab)
    : PageOptionsWidget(pageSelectionAccessor),
      m_settings(std::move(settings)),
      m_processingOptions(std::move(processingOptions)),
      m_lastTab(std::move(lastTab)) {
  m_options.dpi = Dpi();  // No page loaded yet.
  setupUi(this);
  // Percent fields are as wide as "100 %", their highest value.
  for (QSpinBox* spinBox : {colorDetectionMinColorSB, colorDetectionMinPictureSB, pictureShapeSensitivitySB}) {
    core::WidgetUtils::setNumberFieldWidth(spinBox, 100);
  }
  // Pixel fields of the filters are as wide as "999 px", fields without a unit as "-100".
  for (QSpinBox* spinBox : {chromaRadius, subtractBgRadius, knnRadius, wienerWindowSize, sharpenRadius}) {
    core::WidgetUtils::setNumberFieldWidth(spinBox, 999);
  }
  for (QAbstractSpinBox* spinBox : std::initializer_list<QAbstractSpinBox*>{
           chromaGrayLimit, subtractBgCoef, knnCoef, wienerCoef, sharpenCoef, redAdjustmentSB, greenAdjustmentSB,
           blueAdjustmentSB, reduceNoiseSB, kmeansColorsSB, posterizeLevelSB, coloredDimmingSB, lowerBoundSB,
           upperBoundSB}) {
    core::WidgetUtils::setNumberFieldWidth(spinBox, -100, 0);
  }

  m_delayedReloadRequest.setSingleShot(true);

  depthPerceptionSlider->setMinimum(qRound(DepthPerception::minValue() * 10));
  depthPerceptionSlider->setMaximum(qRound(DepthPerception::maxValue() * 10));

  despeckleSlider->setMinimum(qRound(0.5 * 10));
  despeckleSlider->setMaximum(qRound(3.5 * 10));

  fillBinarizationMethodBox(thresholdMethodBox);

  fillingColorBox->addItem(tr("Background"), FILL_BACKGROUND);
  fillingColorBox->addItem(tr("White"), FILL_WHITE);
  fillingColorBox->addItem(tr("Black"), FILL_BLACK);

  while (binarizationOptions->count() != 0) {
    QWidget* dummy = binarizationOptions->widget(0);
    binarizationOptions->removeWidget(dummy);
    delete dummy;
  }
  addOptionsWidgetBinarization(new OptionsWidgetBinarizationOtsu(m_settings));
  // One panel per method, in the order of BinarizationMethod.
  for (int i = T_SAUVOLA; i <= T_MULTISCALE; ++i) {
    addOptionsWidgetBinarization(new OptionsWidgetBinarizationLocal(m_settings, static_cast<BinarizationMethod>(i)));
  }
  QList<QGridLayout*> binarizationGrids = binarizationOptions->findChildren<QGridLayout*>();
  binarizationGrids.append(allMethodsLayout);
  core::WidgetUtils::alignLabelColumns(binarizationGrids);
  // The fields of the enhancement filters start at the same place; column 0 is the indent.
  core::WidgetUtils::alignLabelColumns(
      {chromaOptionsLayout, subtractBgOptionsLayout, knnOptionsLayout, wienerOptionsLayout, sharpenOptionsLayout}, 1);
  // The settings of the threshold method are indented below the method list, as the settings of
  // the enhancement filters below their check boxes (a 15 px indent column plus the spacing).
  const int methodIndent = 15 + chromaOptionsLayout->horizontalSpacing();
  binarizationOptions->setContentsMargins(methodIndent, 0, 0, 0);
  // "Reduce colors" starts where "Reduce noise" starts, its settings one indent further. The list
  // has its own row, so that its width doesn't move the fields of the settings.
  colorReductionChoiceLayout->setSpacing(segmenterReductionLayout->horizontalSpacing());
  colorReductionLayout->setHorizontalSpacing(segmenterReductionLayout->horizontalSpacing());
  updateBinarizationOptionsDisplay(binarizationOptions->currentIndex());

  // The order follows color_reduction::Choice.
  colorReductionCB->addItem(tr("None", "color reduction"));
  colorReductionCB->addItem(tr("Posterize"));
  colorReductionCB->addItem(tr("K-means"));

  pictureShapeSelector->addItem(tr("Off"), OFF_SHAPE);
  pictureShapeSelector->addItem(tr("Contour mask"), FREE_SHAPE);
  pictureShapeSelector->addItem(tr("Rectangle"), RECTANGULAR_SHAPE);

  // Common resolutions; others can be typed in.
  for (const int dpi : {300, 400, 600, 1200}) {
    dpiSelector->addItem(CoreUtils::dpiText(dpi));
  }
  dpiSelector->setValidator(WidgetUtils::createDpiValidator(dpiSelector));
  WidgetUtils::setDpiFieldWidth(dpiSelector);

  DewarpingMethodBox::setUp(dewarpingMethodBox, dewarpingMethodLabel);

  m_photoAdjustmentsControls = new PhotoAdjustmentsControls(photoAdjustmentsPanel, colorBalanceGrid, toneGrid,
                                                            colorBalanceHeading, keepWhiteCB, this);

  updateDpiDisplay();
  updateColorsDisplay();
  updateDewarpingDisplay();

  connect(binarizationOptions, &QStackedWidget::currentChanged, this, &OptionsWidget::updateBinarizationOptionsDisplay);

  setupTiffCompressionPanel();
  OptionsWidget::setupUiConnections();
}

OptionsWidget::~OptionsWidget() = default;

template <typename PerPage>
void OptionsWidget::applyToPages(const std::set<PageId>& pages, PerPage&& perPage) {
  for (const PageId& pageId : pages) {
    perPage(pageId);
  }
  pagesChanged(pages);
}

template <typename Mutator>
void OptionsWidget::mutateBlackWhite(Mutator&& mutator, const bool delay) {
  BlackWhiteOptions bw(m_options.colorParams.blackWhiteOptions());
  mutator(bw);
  m_options.colorParams.setBlackWhiteOptions(bw);
  m_settings->setColorParams(m_pageId, m_options.colorParams);
  if (delay) {
    m_delayedReloadRequest.start(RELOAD_DELAY_MS);
  } else {
    requestReloadNow();
  }
}

template <typename Mutator>
void OptionsWidget::mutateColorCommon(Mutator&& mutator, const bool delay) {
  ColorCommonOptions cc(m_options.colorParams.colorCommonOptions());
  mutator(cc);
  m_options.colorParams.setColorCommonOptions(cc);
  m_settings->setColorParams(m_pageId, m_options.colorParams);
  if (delay) {
    m_delayedReloadRequest.start(RELOAD_DELAY_MS);
  } else {
    requestReloadNow();
  }
}

void OptionsWidget::setupTiffCompressionPanel() {
  // Built like the compression panel of the Export step. Unlike the other panels of this
  // step, it applies to all pages, so there is no "Apply to ..." button.
  auto* group = new CollapsibleGroupBox(tr("TIFF Compression"));
  group->setObjectName("tiffCompressionPanel");
  group->setToolTip(
      tr("Compression of the TIFF files in the output folder. Applies to the whole project. The PDF is compressed "
         "separately, so this doesn't change it. After a change, the output is created again: the current page "
         "right away, the other pages during the next batch processing."));
  auto* layout = new QVBoxLayout(group);
  m_tiffCompressionPanel = new TiffCompressionPanel;
  m_tiffCompressionPanel->setCompression(m_processingOptions->tiffCompression);
  layout->addWidget(m_tiffCompressionPanel);

  // At the bottom, above the spacer that pushes the panels up.
  verticalLayout_3->insertWidget(verticalLayout_3->count() - 1, group);

  connect(m_tiffCompressionPanel, &TiffCompressionPanel::compressionChanged, this,
          &OptionsWidget::tiffCompressionChanged);
}

void OptionsWidget::tiffCompressionChanged(const bool delayReload) {
  const TiffWriter::Compression old = m_processingOptions->tiffCompression;
  const TiffWriter::Compression compression = m_tiffCompressionPanel->compression();
  m_processingOptions->tiffCompression = compression;

  const bool changed = (compression.color != old.color) || (compression.palette != old.palette)
                       || (compression.bw != old.bw)
                       || ((compression.color == COMPRESSION_JPEG) && (compression.jpegQuality != old.jpegQuality));
  if (!changed) {
    return;
  }

  // The existing output files keep their compression unless they are written again.
  m_settings->removeAllOutputParams();
  emit invalidateAllThumbnails();
  if (delayReload) {
    // Don't recreate the page for every step of the spin box.
    m_delayedReloadRequest.start(RELOAD_DELAY_MS);
  } else {
    requestReloadNow();
  }
}

void OptionsWidget::preUpdateUI(const PageId& pageId) {
  auto block = m_links.block();

  if (pageId != m_pageId) {
    // A pending reload of the previous page is dropped, and so is its processing if it hasn't
    // finished, which would have updated its thumbnail.
    m_delayedReloadRequest.stop();
    if (!m_pageId.isNull()) {
      emit invalidateThumbnail(m_pageId);
    }
  }

  const Params params = m_settings->getParams(pageId);
  m_pageId = pageId;
  // The project may have been loaded after this panel was built.
  m_tiffCompressionPanel->setCompression(m_processingOptions->tiffCompression);
  m_options = params.options();

  updateDpiDisplay();
  updateColorsDisplay();
  updateDewarpingDisplay();
  updateProcessingDisplay();
}

void OptionsWidget::postUpdateUI() {
  auto block = m_links.block();

  updateProcessingDisplay();
  m_options.dewarpingOptions = m_settings->getParams(m_pageId).dewarpingOptions();
  updateDewarpingDisplay();
}

void OptionsWidget::tabChanged(const ImageViewTab tab) {
  m_lastTab->set(tab);
  updateDpiDisplay();
  updateColorsDisplay();
  updateDewarpingDisplay();
  reloadIfNecessary();
}

void OptionsWidget::distortionModelChanged(const dewarping::DistortionModel& model) {
  m_settings->setDistortionModel(m_pageId, model);

  m_options.dewarpingOptions.setDewarpingMode(MANUAL);
  m_settings->setDewarpingOptions(m_pageId, m_options.dewarpingOptions);
  updateDewarpingDisplay();
}

void OptionsWidget::colorModeChanged(const ColorMode mode) {
  m_options.colorParams.setColorMode(mode);
  m_settings->setColorParams(m_pageId, m_options.colorParams);
  updateColorsDisplay();
  requestReloadNow();
}

void OptionsWidget::equalizeIlluminationToggled(const bool checked) {
  // One check box for the setting the color mode uses: the color one in color mode, otherwise
  // the black and white one.
  if (m_options.colorParams.colorMode() == COLOR_GRAYSCALE) {
    equalizeIlluminationColorCB->setChecked(checked);
    mutateColorCommon([checked](ColorCommonOptions& cc) { cc.setNormalizeIllumination(checked); });
  } else {
    if (m_options.colorParams.colorMode() == MIXED) {
      // The color setting is kept; it only applies together with this one (see RenderParams).
      equalizeIlluminationColorCB->setChecked(
          checked && m_options.colorParams.colorCommonOptions().normalizeIllumination());
      equalizeIlluminationColorCB->setEnabled(checked);
    }
    mutateBlackWhite([checked](BlackWhiteOptions& bw) { bw.setNormalizeIllumination(checked); });
  }
}

void OptionsWidget::reloadAndInvalidateThumbnail() {
  requestReloadNow();
  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::dpiChanged(const std::set<PageId>& pages, const Dpi& dpi) {
  for (const PageId& pageId : pages) {
    const Params params(m_settings->getParams(pageId));
    // Keeps the curves found automatically, so they are not searched again at the new resolution.
    // Without curves found yet, "Manual" would mean no dewarping at all, so the page stays on its
    // method. A method that found nothing stores a flat stand-in, which is valid but no curves found.
    const DewarpingMode mode = params.dewarpingOptions().dewarpingMode();
    const bool curvesFound = params.distortionModel().isValid() && !params.dewarpingOptions().noModelFound();
    if (((mode == AUTO) || (mode == TRAPEZOID)) && curvesFound) {
      DewarpingOptions opt(params.dewarpingOptions());
      opt.setDewarpingMode(MANUAL);
      m_settings->setDewarpingOptions(pageId, opt);
    }
    m_settings->setDpi(pageId, dpi);
  }

  invalidateThumbnails(pages);

  if (pages.find(m_pageId) != pages.end()) {
    m_options.dpi = dpi;
    updateDpiDisplay();
    // The dewarping mode may have changed above.
    m_options.dewarpingOptions = m_settings->getParams(m_pageId).dewarpingOptions();
    updateDewarpingDisplay();
    requestReloadNow();
  }
}

void OptionsWidget::commitPhotoAdjustments(const PhotoAdjustments& adjustments) {
  if (adjustments == m_options.colorParams.photoAdjustments()) {
    return;
  }

  m_options.colorParams.setPhotoAdjustments(adjustments);
  m_settings->setColorParams(m_pageId, m_options.colorParams);
  // Don't recreate the page for every step of a field or of the keyboard.
  m_delayedReloadRequest.start(300);
}

void OptionsWidget::handleDespeckleLevelChange(const double level, const bool delay) {
  if (level == m_options.despeckleLevel) {
    return;
  }

  m_options.despeckleLevel = level;
  m_settings->setDespeckleLevel(m_pageId, level);

  bool handled = false;
  emit despeckleLevelChanged(level, &handled);

  if (handled) {
    // This means we are on the "Despeckling" tab.
    emit invalidateThumbnail(m_pageId);
  } else if (delay) {
    m_delayedReloadRequest.start(RELOAD_DELAY_MS);
  } else {
    requestReloadNow();
  }
}

void OptionsWidget::dewarpingChanged(const std::set<PageId>& pages, const DewarpingOptions& opt) {
  for (const PageId& pageId : pages) {
    // The angle of the post deskew was found for each page. It is left out when comparing the
    // options, so a page that isn't processed again would keep the angle of another one.
    DewarpingOptions pageOpt(opt);
    const DewarpingOptions oldPageOpt = m_settings->getParams(pageId).dewarpingOptions();
    pageOpt.setPostDeskewAngle(oldPageOpt.getPostDeskewAngle());
    pageOpt.setNoModelFound(oldPageOpt.noModelFound());
    m_settings->setDewarpingOptions(pageId, pageOpt);
  }

  invalidateThumbnails(pages);

  if ((pages.find(m_pageId) != pages.end()) && (m_options.dewarpingOptions != opt)) {
    m_options.dewarpingOptions = opt;

    // Reload on all tabs except TAB_DEWARPING (unless automatic mode must find curves anew),
    // because Fill Zones relies on static original <-> dewarped coordinate mappings.
    if (opt.findsCurvesItself() || (m_lastTab->get() != TAB_DEWARPING)) {
      m_lastTab->set(TAB_OUTPUT);
      updateDpiDisplay();
      updateColorsDisplay();
      updateDewarpingDisplay();
      requestReloadNow();
    } else {
      updateDewarpingDisplay();
    }
  }
}

void OptionsWidget::pagesChanged(const std::set<PageId>& pages) {
  invalidateThumbnails(pages);
  if (pages.find(m_pageId) != pages.end()) {
    requestReloadNow();
  }
}

void OptionsWidget::reloadIfNecessary() {
  ZoneSet savedPictureZones;
  ZoneSet savedFillZones;
  std::unique_ptr<OutputParams> outputParams(m_settings->getOutputParams(m_pageId));
  if (outputParams) {
    savedPictureZones = outputParams->pictureZones();
    savedFillZones = outputParams->fillZones();
  }
  const Params defaults;
  const Params& saved = outputParams ? outputParams->outputImageParams().params() : defaults;
  const DewarpingOptions& savedDewarpingOptions = saved.dewarpingOptions();
  const Params params(m_settings->getParams(m_pageId));

  if (!PictureZoneComparator::equal(savedPictureZones, m_settings->pictureZonesForPage(m_pageId))
      || !FillZoneComparator::equal(savedFillZones, m_settings->fillZonesForPage(m_pageId))
      || (saved.despeckleLevel() != params.despeckleLevel())) {
    requestReloadNow();
    return;
  }

  const DewarpingOptions& dewarpingOptions = params.dewarpingOptions();
  const DewarpingMode savedMode = savedDewarpingOptions.dewarpingMode();
  const DewarpingMode mode = dewarpingOptions.dewarpingMode();
  if ((savedMode == OFF) && (mode == OFF)) {
    return;
  }

  // Only Manual and Marginal modes apply post-deskew in OutputGenerator.
  const auto postDeskewActive = [](const DewarpingOptions& opt) {
    return opt.needPostDeskew() && ((opt.dewarpingMode() == MANUAL) || (opt.dewarpingMode() == MARGINAL));
  };
  bool reload = (saved.depthPerception().value() != params.depthPerception().value())
                || (savedDewarpingOptions.evenOutLetterWidths() != dewarpingOptions.evenOutLetterWidths())
                || (postDeskewActive(savedDewarpingOptions) != postDeskewActive(dewarpingOptions));
  // The automatic modes find the curves anew, so a changed model doesn't count there.
  const bool sameAutomaticMode = (savedMode == mode) && dewarpingOptions.findsCurvesItself();
  if (!reload && !sameAutomaticMode) {
    reload = !saved.distortionModel().matches(params.distortionModel()) || ((savedMode == OFF) != (mode == OFF));
  }
  if (reload) {
    requestReloadNow();
  }
}

void OptionsWidget::updateDpiDisplay() {
  // Changing the resolution sets the same value for both directions.
  const QSignalBlocker blocker(dpiSelector);
  dpiSelector->setEditText(CoreUtils::dpiText(std::max(m_options.dpi.horizontal(), m_options.dpi.vertical())));
}

void OptionsWidget::updateColorsDisplay() {
  auto block = m_links.block();
  const QSignalBlocker minColorBlocker(colorDetectionMinColorSB);
  const QSignalBlocker zonesBlocker(colorDetectionZonesCB);
  const QSignalBlocker minPictureBlocker(colorDetectionMinPictureSB);
  const QSignalBlocker coloredDimmingBlocker(coloredDimmingSB);
  const QSignalBlocker lowerBoundBlocker(lowerBoundSB);
  const QSignalBlocker upperBoundBlocker(upperBoundSB);

  const ColorMode colorMode = m_options.colorParams.colorMode();
  colorModeBWBtn->setChecked(colorMode == BLACK_AND_WHITE);
  colorModeColorBtn->setChecked(colorMode == COLOR_GRAYSCALE);
  colorModeMixedBtn->setChecked(colorMode == MIXED);
  const ColorModeDetector::Options colorDetection = ApplicationSettings::getInstance().getColorDetectionOptions();
  colorDetectionMinColorSB->setValue(qRound(colorDetection.minColorShare * 100));
  colorDetectionZonesCB->setChecked(colorDetection.usePictureZones);
  colorDetectionMinPictureSB->setValue(qRound(colorDetection.minPictureShare * 100));
  colorDetectionMinPictureLabel->setEnabled(colorDetectionZonesCB->isChecked());
  colorDetectionMinPictureSB->setEnabled(colorDetectionZonesCB->isChecked());

  const bool thresholdOptionsVisible = (colorMode == MIXED) || (colorMode == BLACK_AND_WHITE);
  const bool pictureShapeVisible = (colorMode == MIXED);
  const bool splittingOptionsVisible = (colorMode == MIXED);

  // All settings stay visible; those that the color mode doesn't use are grayed out.
  const ColorCommonOptions& colorCommonOptions = m_options.colorParams.colorCommonOptions();
  const BlackWhiteOptions& blackWhiteOptions = m_options.colorParams.blackWhiteOptions();

  fillMarginsCB->setChecked(colorCommonOptions.fillMargins());
  fillOffcutCB->setChecked(colorCommonOptions.fillOffcut());
  fillOutsidePageBoxCB->setChecked(colorCommonOptions.fillOutsidePageBox());
  equalizeIlluminationCB->setChecked((colorMode == COLOR_GRAYSCALE) ? colorCommonOptions.normalizeIllumination()
                                                                    : blackWhiteOptions.normalizeIllumination());
  const bool colorEqualizationUsable = (colorMode != MIXED) || blackWhiteOptions.normalizeIllumination();
  equalizeIlluminationColorCB->setChecked(colorCommonOptions.normalizeIllumination() && colorEqualizationUsable);
  equalizeIlluminationColorCB->setEnabled(colorMode == MIXED && blackWhiteOptions.normalizeIllumination());
  grayscaleOutputCB->setChecked(colorCommonOptions.isGrayscaleOutput());
  grayscaleOutputCB->setEnabled(colorMode != BLACK_AND_WHITE);
  savitzkyGolaySmoothingCB->setChecked(blackWhiteOptions.isSavitzkyGolaySmoothingEnabled());
  savitzkyGolaySmoothingCB->setEnabled(thresholdOptionsVisible);
  morphologicalSmoothingCB->setChecked(blackWhiteOptions.isMorphologicalSmoothingEnabled());
  morphologicalSmoothingCB->setEnabled(thresholdOptionsVisible);
  coloredDimmingSB->setValue(blackWhiteOptions.getColoredDimming());
  lowerBoundSB->setValue(blackWhiteOptions.getLowerBound());
  upperBoundSB->setValue(blackWhiteOptions.getUpperBound());

  pictureShapeOptions->setEnabled(pictureShapeVisible);
  thresholdOptions->setEnabled(thresholdOptionsVisible);
  despecklePanel->setEnabled(thresholdOptionsVisible);

  m_photoAdjustmentsControls->updateDisplay(colorMode, colorCommonOptions.isGrayscaleOutput(),
                                            m_options.colorParams.photoAdjustments());

  splittingOptions->setEnabled(splittingOptionsVisible);
  splittingCB->setChecked(m_options.splittingOptions.isSplitOutput());
  (m_options.splittingOptions.getSplittingMode() == BLACK_AND_WHITE_FOREGROUND ? bwForegroundRB : colorForegroundRB)
      ->setChecked(true);
  originalBackgroundCB->setChecked(m_options.splittingOptions.isOriginalBackgroundEnabled());
  colorForegroundRB->setEnabled(m_options.splittingOptions.isSplitOutput());
  bwForegroundRB->setEnabled(m_options.splittingOptions.isSplitOutput());
  updateOriginalBackgroundEnabled();

  thresholdMethodBox->setCurrentIndex(thresholdMethodBox->findData(blackWhiteOptions.getBinarizationMethod()));
  selectBinarizationPanel(blackWhiteOptions.getBinarizationMethod());

  // The areas to fill are used in every color mode, the color not in black and white.
  fillingColorLabel->setEnabled(colorMode != BLACK_AND_WHITE);
  fillingColorBox->setEnabled(colorMode != BLACK_AND_WHITE);
  fillingColorBox->setCurrentIndex(fillingColorBox->findData(colorCommonOptions.getFillingColor()));

  colorSegmentationCB->setEnabled(thresholdOptionsVisible);
  updateColorReductionControls();
  m_enhancements.load<Ui::OptionsWidget>(*this, colorCommonOptions, &QWidget::setVisible);
  const auto& segmenterOptions = blackWhiteOptions.getColorSegmenterOptions();
  colorSegmentationCB->setChecked(segmenterOptions.isEnabled());
  reduceNoiseSB->setValue(segmenterOptions.getNoiseReduction());
  redAdjustmentSB->setValue(segmenterOptions.getRedThresholdAdjustment());
  greenAdjustmentSB->setValue(segmenterOptions.getGreenThresholdAdjustment());
  blueAdjustmentSB->setValue(segmenterOptions.getBlueThresholdAdjustment());
  {
    const QSignalBlocker colorsBlocker(kmeansColorsSB);
    kmeansColorsSB->setValue(segmenterOptions.getKMeansColors());
    kmeansFixBlackCB->setChecked(segmenterOptions.isKMeansBlackFixed());
  }
  posterizeLevelSB->setValue(colorCommonOptions.getPosterizationOptions().getLevel());
  posterizeNormalizationCB->setChecked(colorCommonOptions.getPosterizationOptions().isNormalizationEnabled());
  posterizeForceBwCB->setChecked(colorCommonOptions.getPosterizationOptions().isForceBlackAndWhite());

  {
    const QSignalBlocker shapeBlocker(pictureShapeSelector);
    const QSignalBlocker sensitivityBlocker(pictureShapeSensitivitySB);
    const QSignalBlocker higherBlocker(higherSearchSensitivityCB);
    pictureShapeSelector->setCurrentIndex(pictureShapeSelector->findData(m_options.pictureShapeOptions.getPictureShape()));
    pictureShapeSensitivitySB->setValue(m_options.pictureShapeOptions.getSensitivity());
    pictureShapeSensitivityOptions->setEnabled(m_options.pictureShapeOptions.getPictureShape() == RECTANGULAR_SHAPE);
    higherSearchSensitivityCB->setChecked(m_options.pictureShapeOptions.isHigherSearchSensitivity());
    higherSearchSensitivityCB->setEnabled(m_options.pictureShapeOptions.getPictureShape() != OFF_SHAPE);
  }

  {
    const QSignalBlocker despeckleBlocker(despeckleCB);
    const QSignalBlocker sliderBlocker(despeckleSlider);
    despeckleCB->setChecked(m_options.despeckleLevel != 0);
    if (m_options.despeckleLevel != 0) {
      despeckleSlider->setValue(qRound(10 * m_options.despeckleLevel));
    }
    despeckleSlider->setEnabled(m_options.despeckleLevel != 0);
    despeckleValueLabel->setEnabled(m_options.despeckleLevel != 0);
    despeckleSlider->setToolTip(QLocale().toString(0.1 * despeckleSlider->value(), 'f', 1));
    despeckleValueLabel->setText(despeckleSlider->toolTip());
  }

  updateBinarizationWidgets();
}

void OptionsWidget::updateDewarpingDisplay() {
  const DewarpingMode mode = m_options.dewarpingOptions.dewarpingMode();
  dewarpingMethodBox->setEnabled(mode != OFF);
  dewarpingMethodLabel->setEnabled(mode != OFF);
  // Straight lines have no curvature for the depth perception to work on.
  depthPerceptionPanel->setEnabled((mode != OFF) && (mode != TRAPEZOID));
  evenOutLetterWidthsCB->setEnabled(mode != OFF);
  dewarpingNotFoundLabel->setVisible(
      m_options.dewarpingOptions.noModelFound() && ((mode == AUTO) || (mode == TRAPEZOID)));

  {
    const QSignalBlocker dewarpingBlocker(dewarpingCB);
    const QSignalBlocker postDeskewBlocker(dewarpingPostDeskewCB);
    const QSignalBlocker evenOutBlocker(evenOutLetterWidthsCB);
    dewarpingCB->setChecked(mode != OFF);
    if (mode != OFF) {
      // While dewarping is off, the list goes on showing the method used last.
      const QSignalBlocker methodBlocker(dewarpingMethodBox);
      DewarpingMethodBox::selectMethod(dewarpingMethodBox, mode);
    }
    dewarpingPostDeskewCB->setChecked(m_options.dewarpingOptions.needPostDeskew());
    evenOutLetterWidthsCB->setChecked(m_options.dewarpingOptions.evenOutLetterWidths());
  }

  // The angle found by the post deskew is shown where it is used.
  QString postDeskewText = tr("Post deskew");
  if (m_options.dewarpingOptions.needPostDeskew() && ((mode == MANUAL) || (mode == MARGINAL))) {
    double deskewAngle = -std::round(m_options.dewarpingOptions.getPostDeskewAngle() * 100) / 100;
    if (deskewAngle == 0.0) {
      deskewAngle = 0.0;  // Avoid "-0" for a small positive angle.
    }
    postDeskewText += " (" + QString::number(deskewAngle) + QChar(0x00B0) + ")";
  }
  dewarpingPostDeskewCB->setText(postDeskewText);
  // Only Manual and Marginal deskew the page after dewarping.
  dewarpingPostDeskewCB->setEnabled((mode == MANUAL) || (mode == MARGINAL));

  {
    const QSignalBlocker sliderBlocker(depthPerceptionSlider);
    depthPerceptionSlider->setValue(qRound(m_options.depthPerception.value() * 10));
  }
  depthPerceptionValueLabel->setText(QLocale().toString(m_options.depthPerception.value(), 'f', 1));
}

void OptionsWidget::setForeground(SplittingMode mode) {
  m_options.splittingOptions.setSplittingMode(mode);
  updateOriginalBackgroundEnabled();
  m_settings->setSplittingOptions(m_pageId, m_options.splittingOptions);
  requestReloadNow();
}

void OptionsWidget::updateOriginalBackgroundEnabled() {
  originalBackgroundCB->setEnabled(m_options.splittingOptions.isSplitOutput()
                                   && (m_options.splittingOptions.getSplittingMode() == BLACK_AND_WHITE_FOREGROUND));
}

void OptionsWidget::updateColorReductionControls() {
  const bool text = color_reduction::forText(m_options.colorParams.colorMode());
  const auto& segmenter = m_options.colorParams.blackWhiteOptions().getColorSegmenterOptions();
  const bool pagePosterize = m_options.colorParams.colorCommonOptions().getPosterizationOptions().isEnabled();
  const auto choice = text ? color_reduction::textChoice(segmenter)
                           : (pagePosterize ? color_reduction::POSTERIZE : color_reduction::NONE);
  color_reduction::display<Ui::OptionsWidget>(*this, text, segmenter.isEnabled(), choice);
}

void OptionsWidget::updateBinarizationOptionsDisplay(int idx) {
  for (int i = 0; i < binarizationOptions->count(); i++) {
    QWidget* currentWidget = binarizationOptions->widget(i);
    currentWidget->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    currentWidget->resize(0, 0);

    disconnect(static_cast<OptionsWidgetBinarization*>(currentWidget), &OptionsWidgetBinarization::stateChanged, this,
               &OptionsWidget::reloadAndInvalidateThumbnail);
  }

  QWidget* widget = binarizationOptions->widget(idx);
  if (widget == nullptr) {
    return;
  }
  widget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
  widget->adjustSize();
  binarizationOptions->adjustSize();

  connect(static_cast<OptionsWidgetBinarization*>(widget), &OptionsWidgetBinarization::stateChanged, this,
          &OptionsWidget::reloadAndInvalidateThumbnail);
}

void OptionsWidget::selectBinarizationPanel(const BinarizationMethod method) {
  for (int i = 0; i < binarizationOptions->count(); ++i) {
    if (static_cast<OptionsWidgetBinarization*>(binarizationOptions->widget(i))->method() == method) {
      binarizationOptions->setCurrentIndex(i);
      return;
    }
  }
}

void OptionsWidget::requestReloadNow() {
  m_delayedReloadRequest.stop();
  emit reloadRequested();
}

template <typename OnAccepted>
ApplyParamsDialog* OptionsWidget::openApplyDialog(const QString& title, OnAccepted&& onAccepted) {
  auto* dialog = createPageDialog<ApplyParamsDialog>();
  if (!title.isEmpty()) {
    dialog->setWindowTitle(title);
  }
  dialog->show();
  connect(dialog, &ApplyParamsDialog::accepted, this, std::forward<OnAccepted>(onAccepted));
  return dialog;
}

void OptionsWidget::addOptionsWidgetBinarization(OptionsWidgetBinarization* widget) {
  widget->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
  binarizationOptions->addWidget(widget);
  connect(widget, &OptionsWidgetBinarization::colorParamsChanged, this, [this] {
    // Binarization subwidgets write settings directly; keep our copy current.
    m_options.colorParams = m_settings->getParams(m_pageId).colorParams();
  });
}

void OptionsWidget::updateBinarizationWidgets() {
  // Only OptionsWidgetBinarization objects are added, see addOptionsWidgetBinarization().
  for (int i = 0; i < binarizationOptions->count(); i++) {
    static_cast<OptionsWidgetBinarization*>(binarizationOptions->widget(i))->updateUi(m_pageId);
  }
}

void OptionsWidget::connectColorControls() {
  m_links.bind(colorModeBWBtn, &QAbstractButton::clicked, this, [this] { colorModeChanged(BLACK_AND_WHITE); });
  m_links.bind(colorModeColorBtn, &QAbstractButton::clicked, this, [this] { colorModeChanged(COLOR_GRAYSCALE); });
  m_links.bind(colorModeMixedBtn, &QAbstractButton::clicked, this, [this] { colorModeChanged(MIXED); });

  m_links.bind(colorDetectionBtn, &QAbstractButton::clicked, this, [this] {
    openApplyDialog(tr("Detect Color Mode"), &OptionsWidget::colorModeDetectionRequested)->setThisPageIncluded(true);
  });
  m_links.bind(colorDetectionMinColorSB, &QSpinBox::valueChanged, this,
               [](int pct) { ApplicationSettings::getInstance().setColorDetectionMinColorShare(pct / 100.0); });
  m_links.bind(colorDetectionZonesCB, &QAbstractButton::clicked, this, [this](bool checked) {
    ApplicationSettings::getInstance().setColorDetectionUsePictureZones(checked);
    colorDetectionMinPictureLabel->setEnabled(checked);
    colorDetectionMinPictureSB->setEnabled(checked);
  });
  m_links.bind(colorDetectionMinPictureSB, &QSpinBox::valueChanged, this,
               [](int pct) { ApplicationSettings::getInstance().setColorDetectionMinPictureShare(pct / 100.0); });

  m_links.bind(thresholdMethodBox, &QComboBox::currentIndexChanged, this, [this](int idx) {
    const auto method = static_cast<BinarizationMethod>(thresholdMethodBox->itemData(idx).toInt());
    selectBinarizationPanel(method);
    mutateBlackWhite([method](BlackWhiteOptions& bw) { bw.setBinarizationMethod(method); });
  });
  m_links.bind(fillingColorBox, &QComboBox::currentIndexChanged, this, [this](int idx) {
    const auto color = static_cast<FillingColor>(fillingColorBox->itemData(idx).toInt());
    mutateColorCommon([color](ColorCommonOptions& cc) { cc.setFillingColor(color); });
  });

  m_links.bind(pictureShapeSelector, &QComboBox::currentIndexChanged, this, [this](int idx) {
    const auto shapeMode = static_cast<PictureShape>(pictureShapeSelector->itemData(idx).toInt());
    m_options.pictureShapeOptions.setPictureShape(shapeMode);
    m_settings->setPictureShapeOptions(m_pageId, m_options.pictureShapeOptions);
    pictureShapeSensitivityOptions->setEnabled(shapeMode == RECTANGULAR_SHAPE);
    higherSearchSensitivityCB->setEnabled(shapeMode != OFF_SHAPE);
    requestReloadNow();
  });
  m_links.bind(pictureShapeSensitivitySB, &QSpinBox::valueChanged, this, [this](int value) {
    m_options.pictureShapeOptions.setSensitivity(value);
    m_settings->setPictureShapeOptions(m_pageId, m_options.pictureShapeOptions);
    m_delayedReloadRequest.start(RELOAD_DELAY_MS);
  });
  m_links.bind(higherSearchSensitivityCB, &QAbstractButton::clicked, this, [this](bool checked) {
    m_options.pictureShapeOptions.setHigherSearchSensitivity(checked);
    m_settings->setPictureShapeOptions(m_pageId, m_options.pictureShapeOptions);
    requestReloadNow();
  });

  m_links.bind(coloredDimmingSB, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    mutateBlackWhite([value](BlackWhiteOptions& bw) { bw.setColoredDimming(value); }, true);
  });
  const auto boundChanged = [this] {
    mutateBlackWhite(
        [this](BlackWhiteOptions& bw) {
          bw.setLowerBound(lowerBoundSB->value());
          bw.setUpperBound(upperBoundSB->value());
        },
        true);
  };
  m_links.bind(lowerBoundSB, &QSpinBox::valueChanged, this, boundChanged);
  m_links.bind(upperBoundSB, &QSpinBox::valueChanged, this, boundChanged);

  m_links.bind(applyColorsButton, &QAbstractButton::clicked, this, [this] {
    auto* dialog = createPageDialog<ApplyParamsDialog>();
    dialog->showModeParts();
    dialog->show();
    connect(dialog, &ApplyParamsDialog::accepted, this, [this, dialog](const std::set<PageId>& pages) {
      const bool applyMode = dialog->isColorModeChosen();
      const bool applyOther = dialog->isOtherSettingsChosen();
      applyToPages(pages, [this, applyMode, applyOther](const PageId& pageId) {
        const ColorParams pageColorParams = m_settings->getParams(pageId).colorParams();
        ColorParams colorParams = applyOther ? m_options.colorParams : pageColorParams;
        colorParams.setPhotoAdjustments(pageColorParams.photoAdjustments());
        colorParams.setColorMode(applyMode ? m_options.colorParams.colorMode() : pageColorParams.colorMode());
        m_settings->setColorParams(pageId, colorParams);
        if (applyOther) {
          m_settings->setPictureShapeOptions(pageId, m_options.pictureShapeOptions);
        }
      });
    });
  });
}

void OptionsWidget::connectColorToggles() {
  using Color = ColorCommonOptions;
  using BW = BlackWhiteOptions;
  m_links.bind(fillMarginsCB, &QAbstractButton::clicked, this,
               [this](bool on) { mutateColorCommon([on](Color& c) { c.setFillMargins(on); }); });
  // Only clicks are connected, so unchecking the other option won't request a second reload.
  const auto bindExclusiveFill = [this](QCheckBox* box, auto setter, QCheckBox* other, auto otherSetter) {
    m_links.bind(box, &QAbstractButton::clicked, this, [this, setter, other, otherSetter](bool on) {
      mutateColorCommon([&](Color& c) {
        (c.*setter)(on);
        if (on) {
          (c.*otherSetter)(false);
          other->setChecked(false);
        }
      });
    });
  };
  bindExclusiveFill(fillOffcutCB, &Color::setFillOffcut, fillOutsidePageBoxCB, &Color::setFillOutsidePageBox);
  bindExclusiveFill(fillOutsidePageBoxCB, &Color::setFillOutsidePageBox, fillOffcutCB, &Color::setFillOffcut);
  m_links.bind(equalizeIlluminationCB, &QAbstractButton::clicked, this, &OptionsWidget::equalizeIlluminationToggled);
  m_links.bind(equalizeIlluminationColorCB, &QAbstractButton::clicked, this,
               [this](bool on) { mutateColorCommon([on](Color& c) { c.setNormalizeIllumination(on); }); });
  m_links.bind(grayscaleOutputCB, &QAbstractButton::clicked, this, [this](bool on) {
    ColorCommonOptions cc = m_options.colorParams.colorCommonOptions();
    cc.setGrayscaleOutput(on);
    m_options.colorParams.setColorCommonOptions(cc);
    m_settings->setColorParams(m_pageId, m_options.colorParams);
    reloadAndInvalidateThumbnail();
  });
  m_links.bind(savitzkyGolaySmoothingCB, &QAbstractButton::clicked, this,
               [this](bool on) { mutateBlackWhite([on](BW& bw) { bw.setSavitzkyGolaySmoothingEnabled(on); }); });
  m_links.bind(morphologicalSmoothingCB, &QAbstractButton::clicked, this,
               [this](bool on) { mutateBlackWhite([on](BW& bw) { bw.setMorphologicalSmoothingEnabled(on); }); });
}

void OptionsWidget::connectEnhancements() {
  using Options = ColorCommonOptions;
  const auto bindInt = [this](QSpinBox* box, auto setter) {
    m_links.bind(box, &QSpinBox::valueChanged, this, [this, setter](int value) {
      mutateColorCommon([value, setter](Options& o) { (o.*setter)(value); }, true);
    });
  };
  const auto bind = [this](QCheckBox* box, QWidget* panel, QDoubleSpinBox* strength, double& last, auto setter) {
    m_links.bind(box, &QAbstractButton::clicked, this, [this, panel, &last, setter](bool on) {
      panel->setVisible(on);
      mutateColorCommon([on, last, setter](Options& o) { (o.*setter)(on ? last : 0.0); });
    });
    m_links.bind(strength, &QDoubleSpinBox::valueChanged, this, [this, box, &last, setter](double value) {
      if (box->isChecked()) {
        last = value;
        mutateColorCommon([value, setter](Options& o) { (o.*setter)(value); }, true);
      }
    });
  };

  m_links.bind(chromaCB, &QAbstractButton::clicked, this, [this](bool on) {
    chromaOptionsWidget->setVisible(on);
    mutateColorCommon([on](Options& o) { o.setChromaDenoise(on); });
  });
  bindInt(chromaRadius, &Options::setChromaRadius);
  bindInt(chromaGrayLimit, &Options::setChromaGrayLimit);
  bind(subtractBgCB, subtractBgOptionsWidget, subtractBgCoef, m_enhancements.subtractBg,
       &Options::setSubtractBackgroundCoef);
  bindInt(subtractBgRadius, &Options::setSubtractBackgroundRadius);
  m_links.bind(subtractBgWhiteCB, &QAbstractButton::clicked, this,
               [this](bool white) { mutateColorCommon([white](Options& o) { o.setSubtractBackgroundWhite(white); }); });
  bind(knnCB, knnOptionsWidget, knnCoef, m_enhancements.knn, &Options::setKnnCoef);
  bindInt(knnRadius, &Options::setKnnRadius);
  bind(sharpenCB, sharpenOptionsWidget, sharpenCoef, m_enhancements.sharpen, &Options::setSharpenCoef);
  bindInt(sharpenRadius, &Options::setSharpenRadius);
  bind(wienerCB, wienerOptionsWidget, wienerCoef, m_enhancements.wiener, &Options::setWienerCoef);
  bindInt(wienerWindowSize, &Options::setWienerWindowSize);
}

void OptionsWidget::connectColorReduction() {
  using Segmenter = BlackWhiteOptions::ColorSegmenterOptions;
  using Poster = ColorCommonOptions::PosterizationOptions;
  const auto segment = [this](auto setter, auto value, bool delay) {
    mutateBlackWhite(
        [setter, value](BlackWhiteOptions& bw) {
          auto options = bw.getColorSegmenterOptions();
          (options.*setter)(value);
          bw.setColorSegmenterOptions(options);
        },
        delay);
  };
  const auto posterize = [this](auto setter, auto value, bool delay) {
    mutateColorCommon(
        [setter, value](ColorCommonOptions& cc) {
          auto options = cc.getPosterizationOptions();
          (options.*setter)(value);
          cc.setPosterizationOptions(options);
        },
        delay);
  };

  // Debounce numeric changes. A click immediately commits the pending preview.
  const auto number = [this](QSpinBox* box, auto update, auto setter) {
    m_links.bind(box, &QSpinBox::valueChanged, this, [update, setter](int value) { update(setter, value, true); });
  };
  const auto toggle = [this](QCheckBox* box, auto update, auto setter) {
    m_links.bind(box, &QAbstractButton::clicked, this,
                 [update, setter](bool checked) { update(setter, checked, false); });
  };
  m_links.bind(colorSegmentationCB, &QAbstractButton::clicked, this, [this, segment](bool checked) {
    segment(&Segmenter::setEnabled, checked, false);
    updateColorReductionControls();
  });
  m_links.bind(colorReductionCB, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (color_reduction::forText(m_options.colorParams.colorMode())) {
      BlackWhiteOptions bw = m_options.colorParams.blackWhiteOptions();
      auto seg = bw.getColorSegmenterOptions();
      seg.setPosterizeEnabled(index == color_reduction::POSTERIZE);
      seg.setKMeansEnabled(index == color_reduction::KMEANS);
      bw.setColorSegmenterOptions(seg);
      m_options.colorParams.setBlackWhiteOptions(bw);
    } else {
      ColorCommonOptions cc = m_options.colorParams.colorCommonOptions();
      auto post = cc.getPosterizationOptions();
      post.setEnabled(index == color_reduction::POSTERIZE);
      cc.setPosterizationOptions(post);
      m_options.colorParams.setColorCommonOptions(cc);
    }
    m_settings->setColorParams(m_pageId, m_options.colorParams);
    updateColorReductionControls();
    requestReloadNow();
  });
  number(reduceNoiseSB, segment, &Segmenter::setNoiseReduction);
  number(kmeansColorsSB, segment, &Segmenter::setKMeansColors);
  toggle(kmeansFixBlackCB, segment, &Segmenter::setKMeansBlackFixed);
  number(redAdjustmentSB, segment, &Segmenter::setRedThresholdAdjustment);
  number(greenAdjustmentSB, segment, &Segmenter::setGreenThresholdAdjustment);
  number(blueAdjustmentSB, segment, &Segmenter::setBlueThresholdAdjustment);
  number(posterizeLevelSB, posterize, &Poster::setLevel);
  toggle(posterizeNormalizationCB, posterize, &Poster::setNormalizationEnabled);
  toggle(posterizeForceBwCB, posterize, &Poster::setForceBlackAndWhite);
}

void OptionsWidget::connectDewarpingAndDespeckle() {
  const auto mutateDewarping = [this](auto mutator) {
    DewarpingOptions opt(m_options.dewarpingOptions);
    mutator(opt);
    dewarpingChanged({m_pageId}, opt);
  };
  m_links.bind(dewarpingCB, &QAbstractButton::clicked, this, [this, mutateDewarping](bool on) {
    mutateDewarping([this, on](DewarpingOptions& opt) {
      opt.setDewarpingMode(on ? DewarpingMethodBox::selectedMethod(dewarpingMethodBox) : OFF);
    });
  });
  m_links.bind(dewarpingMethodBox, &QComboBox::activated, this, [this, mutateDewarping] {
    mutateDewarping(
        [this](DewarpingOptions& opt) { opt.setDewarpingMode(DewarpingMethodBox::selectedMethod(dewarpingMethodBox)); });
  });
  m_links.bind(dewarpingPostDeskewCB, &QAbstractButton::clicked, this,
               [mutateDewarping](bool checked) { mutateDewarping([checked](DewarpingOptions& o) { o.setPostDeskew(checked); }); });
  m_links.bind(evenOutLetterWidthsCB, &QAbstractButton::clicked, this, [mutateDewarping](bool checked) {
    mutateDewarping([checked](DewarpingOptions& o) { o.setEvenOutLetterWidths(checked); });
  });
  m_links.bind(applyDewarpingButton, &QAbstractButton::clicked, this, [this] {
    openApplyDialog(tr("Apply Dewarping"), [this](const std::set<PageId>& pages) {
      for (const PageId& pageId : pages) {
        m_settings->setDepthPerception(pageId, m_options.depthPerception);
      }
      dewarpingChanged(pages, m_options.dewarpingOptions);
    });
  });

  m_links.bind(depthPerceptionSlider, &QAbstractSlider::valueChanged, this, [this](int val) {
    m_options.depthPerception.setValue(0.1 * val);
    WidgetUtils::showSliderValue(depthPerceptionSlider, depthPerceptionValueLabel, m_options.depthPerception.value());
    m_settings->setDepthPerception(m_pageId, m_options.depthPerception);
    emit depthPerceptionChanged(m_options.depthPerception.value());
    if (!depthPerceptionSlider->isSliderDown() && (m_lastTab->get() != TAB_DEWARPING)) {
      m_delayedReloadRequest.start(RELOAD_DELAY_MS);
    }
  });
  m_links.bind(depthPerceptionSlider, &QAbstractSlider::sliderReleased, this, [this] {
    if (m_lastTab->get() != TAB_DEWARPING) {
      m_delayedReloadRequest.start(RELOAD_DELAY_MS);
    }
  });

  m_links.bind(despeckleCB, &QAbstractButton::clicked, this, [this](bool checked) {
    handleDespeckleLevelChange(checked ? 0.1 * despeckleSlider->value() : 0.0);
    despeckleSlider->setEnabled(checked);
    despeckleValueLabel->setEnabled(checked);
  });
  m_links.bind(despeckleSlider, &QAbstractSlider::sliderReleased, this,
               [this] { handleDespeckleLevelChange(0.1 * despeckleSlider->value()); });
  m_links.bind(despeckleSlider, &QAbstractSlider::valueChanged, this, [this](int value) {
    const double newValue = 0.1 * value;
    WidgetUtils::showSliderValue(despeckleSlider, despeckleValueLabel, newValue);
    if (!despeckleSlider->isSliderDown()) {
      handleDespeckleLevelChange(newValue, true);
    }
  });
  m_links.bind(applyDespeckleButton, &QAbstractButton::clicked, this, [this] {
    openApplyDialog(tr("Apply Despeckling"), [this](const std::set<PageId>& pages) {
      applyToPages(pages, [this](const PageId& pageId) { m_settings->setDespeckleLevel(pageId, m_options.despeckleLevel); });
    });
  });
}

void OptionsWidget::setupUiConnections() {
  const auto onDpiEdited = [this] {
    if (m_checkingDpi) {
      return;
    }
    bool ok = false;
    const int dpi = CoreUtils::dpiFromText(dpiSelector->currentText(), &ok);
    if (!ok || (dpi < output::OutputOptions::MIN_DPI) || (dpi > output::OutputOptions::MAX_UI_DPI)) {
      m_checkingDpi = true;
      QMessageBox::warning(this, tr("Output Resolution"), tr("The resolution must be between 72 and 1200 DPI."));
      updateDpiDisplay();
      m_checkingDpi = false;
      return;
    }
    if (Dpi(dpi, dpi) != m_options.dpi) {
      dpiChanged({m_pageId}, Dpi(dpi, dpi));
    }
  };
  m_links.bind(dpiSelector, &QComboBox::activated, this, onDpiEdited);
  m_links.bind(dpiSelector->lineEdit(), &QLineEdit::editingFinished, this, onDpiEdited);
  m_links.bind(applyDpiButton, &QAbstractButton::clicked, this, [this] {
    openApplyDialog(tr("Apply Output Resolution"), [this](const std::set<PageId>& pages) { dpiChanged(pages, m_options.dpi); });
  });

  connectColorControls();
  connectEnhancements();
  connectColorReduction();
  connectColorToggles();

  m_links.bind(splittingCB, &QAbstractButton::clicked, this, [this](bool checked) {
    m_options.splittingOptions.setSplitOutput(checked);
    bwForegroundRB->setEnabled(checked);
    colorForegroundRB->setEnabled(checked);
    updateOriginalBackgroundEnabled();
    m_settings->setSplittingOptions(m_pageId, m_options.splittingOptions);
    requestReloadNow();
  });
  m_links.bind(bwForegroundRB, &QAbstractButton::clicked, this, [this] { setForeground(BLACK_AND_WHITE_FOREGROUND); });
  m_links.bind(colorForegroundRB, &QAbstractButton::clicked, this, [this] { setForeground(COLOR_FOREGROUND); });
  m_links.bind(originalBackgroundCB, &QAbstractButton::clicked, this, [this](bool checked) {
    m_options.splittingOptions.setOriginalBackgroundEnabled(checked);
    m_settings->setSplittingOptions(m_pageId, m_options.splittingOptions);
    requestReloadNow();
  });
  m_links.bind(applySplittingButton, &QAbstractButton::clicked, this, [this] {
    openApplyDialog(tr("Apply Splitting"), [this](const std::set<PageId>& pages) {
      applyToPages(pages,
                   [this](const PageId& pageId) { m_settings->setSplittingOptions(pageId, m_options.splittingOptions); });
    });
  });

  connectDewarpingAndDespeckle();
  m_links.bind(&m_delayedReloadRequest, &QTimer::timeout, this, &OptionsWidget::reloadRequested);

  m_photoAdjustmentsControls->setupConnections(
      m_links, [this](const PhotoAdjustments& adjustments) { commitPhotoAdjustments(adjustments); });
  m_links.bind(applyPhotoAdjustmentsButton, &QAbstractButton::clicked, this, [this] {
    openApplyDialog(tr("Apply Photo Adjustments"), [this](const std::set<PageId>& pages) {
      applyToPages(pages, [this](const PageId& pageId) {
        ColorParams colorParams = m_settings->getParams(pageId).colorParams();
        colorParams.setPhotoAdjustments(m_options.colorParams.photoAdjustments());
        m_settings->setColorParams(pageId, colorParams);
      });
    });
  });

  m_links.bind(blackOnWhiteCB, &QAbstractButton::clicked, this, [this](bool value) {
    m_settings->setBlackOnWhite(m_pageId, value);
    OutputProcessingParams processingParams = m_settings->getOutputProcessingParams(m_pageId);
    processingParams.setBlackOnWhiteSetManually(true);
    m_settings->setOutputProcessingParams(m_pageId, processingParams);
    requestReloadNow();
  });
  m_links.bind(applyProcessingOptionsButton, &QAbstractButton::clicked, this, [this] {
    openApplyDialog(tr("Apply Content"), [this](const std::set<PageId>& pages) {
      const bool blackOnWhite = m_settings->getParams(m_pageId).isBlackOnWhite();
      applyToPages(pages, [this, blackOnWhite](const PageId& pageId) {
        m_settings->setBlackOnWhite(pageId, blackOnWhite);
        OutputProcessingParams processingParams = m_settings->getOutputProcessingParams(pageId);
        processingParams.setBlackOnWhiteSetManually(true);
        m_settings->setOutputProcessingParams(pageId, processingParams);
      });
    });
  });
}

ImageViewTab OptionsWidget::lastTab() const {
  return m_lastTab->get();
}

const DepthPerception& OptionsWidget::depthPerception() const {
  return m_options.depthPerception;
}

void OptionsWidget::updateProcessingDisplay() {
  blackOnWhiteCB->setChecked(m_settings->getParams(m_pageId).isBlackOnWhite());
}
}  // namespace output
