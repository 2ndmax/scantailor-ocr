// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Filter.h"

#include <ColorModeDetector.h>
#include <Dpm.h>
#include <ImageLoader.h>
#include <OrderByCompletenessProvider.h>
#include <Transform.h>

#include <utility>

#include "CacheDrivenTask.h"
#include "DefaultOutputParams.h"
#include "GeometryCollector.h"
#include "ImageTransformation.h"
#include "LastImageViewTab.h"
#include "OrderByColorModeProvider.h"
#include "OutputGenerator.h"
#include "PageInfo.h"
#include "ProjectIdReader.h"
#include "ProjectIdWriter.h"
#include "Settings.h"
#include "Task.h"
#include "ThumbnailPixmapCache.h"
#include "Utils.h"

namespace output {
Filter::Filter(std::shared_ptr<ProcessingOptions> processingOptions)
    : m_settings(std::make_shared<Settings>()),
      m_processingOptions(std::move(processingOptions)),
      m_lastTab(std::make_shared<LastImageViewTab>()) {
  const PageOrderOption::ProviderPtr defaultOrder;
  const auto orderByCompleteness = std::make_shared<OrderByCompletenessProvider>();
  addPageOrderOption({tr("Natural order"), defaultOrder});
  addPageOrderOption({tr("Order by completeness"), orderByCompleteness,
                      tr("Processed pages first, then the pages not processed yet, each in natural order.")});
  addPageOrderOption({tr("Order by color mode"), std::make_shared<OrderByColorModeProvider>(m_settings),
                      tr("Black and white first, then color / grayscale, then mixed, each in natural order.")});
}

Filter::~Filter() = default;

QString Filter::getName() const {
  return QCoreApplication::translate("output::Filter", "Output");
}

PageView Filter::getView() const {
  return PAGE_VIEW;
}

void Filter::performRelinking(const AbstractRelinker& relinker) {
  m_settings->performRelinking(relinker);
}

QDomElement Filter::saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const {
  QDomElement filterEl(doc.createElement("output"));

  writer.enumPages(
      [&](const PageId& pageId, int numericId) { this->writePageSettings(doc, filterEl, pageId, numericId); });
  return filterEl;
}

void Filter::writePageSettings(QDomDocument& doc, QDomElement& filterEl, const PageId& pageId, int numericId) const {
  const Params params(m_settings->getParams(pageId));

  QDomElement pageEl(doc.createElement("page"));
  pageEl.setAttribute("id", numericId);

  pageEl.appendChild(m_settings->pictureZonesForPage(pageId).toXml(doc, "zones"));
  pageEl.appendChild(m_settings->fillZonesForPage(pageId).toXml(doc, "fill-zones"));
  pageEl.appendChild(params.toXml(doc, "params"));
  pageEl.appendChild(m_settings->getOutputProcessingParams(pageId).toXml(doc, "processing-params"));

  std::unique_ptr<OutputParams> outputParams(m_settings->getOutputParams(pageId));
  if (outputParams) {
    pageEl.appendChild(outputParams->toXml(doc, "output-params"));
  }

  filterEl.appendChild(pageEl);
}

void Filter::loadSettings(const ProjectIdReader& reader, const QDomElement& filtersEl) {
  m_settings->load(reader, filtersEl.namedItem("output").toElement());
}

std::shared_ptr<Task> Filter::createTask(const PageId& pageId,
                                         std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
                                         const OutputFileNameGenerator& outFileNameGen,
                                         const bool batch,
                                         const bool debug) {
  return std::make_shared<Task>(std::static_pointer_cast<Filter>(shared_from_this()), m_settings,
                                std::move(thumbnailCache), pageId, outFileNameGen, m_lastTab->get(),
                                *m_processingOptions, batch, debug);
}

std::shared_ptr<CacheDrivenTask> Filter::createCacheDrivenTask(const OutputFileNameGenerator& outFileNameGen) {
  return std::make_shared<CacheDrivenTask>(m_settings, outFileNameGen);
}

void Filter::loadDefaultSettings(const PageInfo& pageInfo, const DefaultOutputParams& defaults) {
  if (!m_settings->isParamsNull(pageInfo.id()))
    return;

  m_settings->setParams(pageInfo.id(), Utils::buildDefaultParams(defaults));
}

bool Filter::isMixedMode(const PageId& pageId) const {
  return m_settings->getParams(pageId).colorParams().colorMode() == MIXED;
}

ColorMode Filter::colorMode(const PageId& pageId) const {
  return m_settings->getParams(pageId).colorParams().colorMode();
}

bool Filter::hasOutputParams(const PageId& pageId) const {
  return m_settings->getOutputParams(pageId) != nullptr;
}

Filter::DewarpingSummary Filter::dewarpingSummary(const PageId& pageId) const {
  const Params params = m_settings->getParams(pageId);
  const DewarpingOptions& opts = params.dewarpingOptions();
  DewarpingSummary s;
  s.mode = DewarpingOptions::formatDewarpingMode(opts.dewarpingMode());
  s.isOff = (opts.dewarpingMode() == OFF);
  s.modelValid = params.distortionModel().isValid();
  s.noModelFound = opts.noModelFound();
  return s;
}

Filter::PageSettingsSummary Filter::pageSettingsSummary(const PageId& pageId) const {
  const Params params = m_settings->getParams(pageId);
  const BlackWhiteOptions& bw = params.colorParams().blackWhiteOptions();
  const ColorCommonOptions& cc = params.colorParams().colorCommonOptions();
  const DewarpingOptions& dw = params.dewarpingOptions();
  PageSettingsSummary s;
  s.dpiX = params.outputDpi().horizontal();
  s.dpiY = params.outputDpi().vertical();
  s.colorMode = params.colorParams().colorMode();
  s.binarizationMethod = formatBinarizationMethodName(bw.getBinarizationMethod());
  s.thresholdAdjustment = bw.values().thresholdAdjustment;
  s.despeckleLevel = params.despeckleLevel();
  s.dewarpingMode = DewarpingOptions::formatDewarpingMode(dw.dewarpingMode());
  s.fillOffcut = cc.fillOffcut();
  s.fillOutsidePageBox = cc.fillOutsidePageBox();
  s.fillMargins = cc.fillMargins();
  s.fillingColor = cc.getFillingColor();
  s.normalizeIlluminationBW = bw.normalizeIllumination();
  s.normalizeIlluminationColor = cc.normalizeIllumination();
  s.grayscaleOutput = cc.isGrayscaleOutput();
  s.dewarpingPostDeskew = dw.needPostDeskew();
  s.dewarpingEvenOutLetterWidths = dw.evenOutLetterWidths();
  s.depthPerception = params.depthPerception().value();
  s.blackOnWhite = params.isBlackOnWhite();
  s.pictureShape = params.pictureShapeOptions();
  s.splitting = params.splittingOptions();
  s.photoAdjustments = params.colorParams().photoAdjustments();
  s.colorCommon = cc;
  s.blackWhite = bw;
  return s;
}

QString Filter::formatBinarizationMethodName(const BinarizationMethod method) {
  const QString name = BlackWhiteOptions::formatBinarizationMethod(method);
  return name.isEmpty() ? QStringLiteral("otsu") : name;
}

bool Filter::parseBinarizationMethodName(const QString& name, BinarizationMethod* out) {
  return BlackWhiteOptions::findMethod(name.trimmed().toLower(), out);
}

QString Filter::formatFillingColorName(const FillingColor color) {
  switch (color) {
    case FILL_BACKGROUND:
      return QStringLiteral("background");
    case FILL_WHITE:
      return QStringLiteral("white");
    case FILL_BLACK:
      return QStringLiteral("black");
  }
  return QStringLiteral("background");
}

bool Filter::parseFillingColorName(const QString& name, FillingColor* out) {
  const QString lower = name.trimmed().toLower();
  if (lower == QLatin1String("background")) {
    *out = FILL_BACKGROUND;
    return true;
  }
  if (lower == QLatin1String("white")) {
    *out = FILL_WHITE;
    return true;
  }
  if (lower == QLatin1String("black")) {
    *out = FILL_BLACK;
    return true;
  }
  return false;
}

QString Filter::formatPictureShapeName(const PictureShape shape) {
  switch (shape) {
    case OFF_SHAPE:
      return QStringLiteral("off");
    case FREE_SHAPE:
      return QStringLiteral("free");
    case RECTANGULAR_SHAPE:
      return QStringLiteral("rectangular");
  }
  return QStringLiteral("free");
}

QString Filter::formatSplittingModeName(const SplittingMode mode) {
  switch (mode) {
    case BLACK_AND_WHITE_FOREGROUND:
      return QStringLiteral("bw");
    case COLOR_FOREGROUND:
      return QStringLiteral("color");
  }
  return QStringLiteral("bw");
}

void Filter::applyPictureShapePatch(const PictureShapePatch& patch, PictureShapeOptions& target) {
  if (patch.shape) {
    target.setPictureShape(*patch.shape);
  }
  if (patch.sensitivity) {
    target.setSensitivity(*patch.sensitivity);
  }
  if (patch.higherSearchSensitivity) {
    target.setHigherSearchSensitivity(*patch.higherSearchSensitivity);
  }
}

void Filter::applySplittingPatch(const SplittingPatch& patch, SplittingOptions& target) {
  if (patch.splitOutput) {
    target.setSplitOutput(*patch.splitOutput);
  }
  if (patch.mode) {
    target.setSplittingMode(*patch.mode);
  }
  if (patch.originalBackground) {
    target.setOriginalBackgroundEnabled(*patch.originalBackground);
  }
}

void Filter::applyPhotoAdjustmentsPatch(const PhotoAdjustmentsPatch& patch, PhotoAdjustments& target) {
  if (patch.temperature) {
    target.setTemperature(*patch.temperature);
  }
  if (patch.tint) {
    target.setTint(*patch.tint);
  }
  if (patch.exposure) {
    target.setExposure(*patch.exposure);
  }
  if (patch.contrast) {
    target.setContrast(*patch.contrast);
  }
  if (patch.highlights) {
    target.setHighlights(*patch.highlights);
  }
  if (patch.shadows) {
    target.setShadows(*patch.shadows);
  }
  if (patch.whites) {
    target.setWhites(*patch.whites);
  }
  if (patch.blacks) {
    target.setBlacks(*patch.blacks);
  }
  if (patch.keepWhite) {
    target.setKeepWhite(*patch.keepWhite);
  }
}

namespace {
bool hasBlackWhiteDetailPatch(const Filter::PageSettingsPatch& patch) {
  return patch.savitzkyGolaySmoothing || patch.morphologicalSmoothing || patch.methodCoef || patch.methodWindowSize
         || patch.lowerBound || patch.upperBound || patch.coloredDimming || patch.colorSegmenter;
}

bool hasBlackWhitePatch(const Filter::PageSettingsPatch& patch) {
  return patch.binarizationMethod || patch.thresholdAdjustment || patch.normalizeIlluminationBW
         || hasBlackWhiteDetailPatch(patch);
}

bool hasColorCommonPatch(const Filter::PageSettingsPatch& patch) {
  return patch.fillOffcut || patch.fillOutsidePageBox || patch.fillMargins || patch.fillingColor
         || patch.normalizeIlluminationColor || patch.grayscaleOutput || patch.wiener || patch.subtractBackground
         || patch.chromaDenoise || patch.knn || patch.sharpen || patch.posterization;
}

template <typename Options, typename Value>
void setIfPresent(Options& options, const std::optional<Value>& value, void (Options::*setter)(Value)) {
  if (value.has_value()) {
    (options.*setter)(*value);
  }
}

void applyPosterizationPatch(const Filter::PosterizationPatch& patch, ColorCommonOptions& cc) {
  using Posterization = ColorCommonOptions::PosterizationOptions;
  Posterization post = cc.getPosterizationOptions();
  setIfPresent(post, patch.enabled, &Posterization::setEnabled);
  setIfPresent(post, patch.level, &Posterization::setLevel);
  setIfPresent(post, patch.normalizationEnabled, &Posterization::setNormalizationEnabled);
  setIfPresent(post, patch.forceBlackAndWhite, &Posterization::setForceBlackAndWhite);
  cc.setPosterizationOptions(post);
}

void applyColorCommonDetailPatch(const Filter::PageSettingsPatch& patch, ColorCommonOptions& cc) {
  if (patch.wiener) {
    setIfPresent(cc, patch.wiener->coef, &ColorCommonOptions::setWienerCoef);
    setIfPresent(cc, patch.wiener->windowSize, &ColorCommonOptions::setWienerWindowSize);
  }
  if (patch.subtractBackground) {
    setIfPresent(cc, patch.subtractBackground->coef, &ColorCommonOptions::setSubtractBackgroundCoef);
    setIfPresent(cc, patch.subtractBackground->radius, &ColorCommonOptions::setSubtractBackgroundRadius);
    setIfPresent(cc, patch.subtractBackground->white, &ColorCommonOptions::setSubtractBackgroundWhite);
  }
  if (patch.chromaDenoise) {
    setIfPresent(cc, patch.chromaDenoise->enabled, &ColorCommonOptions::setChromaDenoise);
    setIfPresent(cc, patch.chromaDenoise->radius, &ColorCommonOptions::setChromaRadius);
    setIfPresent(cc, patch.chromaDenoise->grayLimit, &ColorCommonOptions::setChromaGrayLimit);
  }
  if (patch.knn) {
    setIfPresent(cc, patch.knn->coef, &ColorCommonOptions::setKnnCoef);
    setIfPresent(cc, patch.knn->radius, &ColorCommonOptions::setKnnRadius);
  }
  if (patch.sharpen) {
    setIfPresent(cc, patch.sharpen->coef, &ColorCommonOptions::setSharpenCoef);
    setIfPresent(cc, patch.sharpen->radius, &ColorCommonOptions::setSharpenRadius);
  }
  if (patch.posterization) {
    applyPosterizationPatch(*patch.posterization, cc);
  }
}

void applyColorSegmenterPatch(const Filter::ColorSegmenterPatch& patch, BlackWhiteOptions& bw) {
  using Segmenter = BlackWhiteOptions::ColorSegmenterOptions;
  Segmenter cs = bw.getColorSegmenterOptions();
  setIfPresent(cs, patch.enabled, &Segmenter::setEnabled);
  setIfPresent(cs, patch.noiseReduction, &Segmenter::setNoiseReduction);
  setIfPresent(cs, patch.redThresholdAdjustment, &Segmenter::setRedThresholdAdjustment);
  setIfPresent(cs, patch.greenThresholdAdjustment, &Segmenter::setGreenThresholdAdjustment);
  setIfPresent(cs, patch.blueThresholdAdjustment, &Segmenter::setBlueThresholdAdjustment);
  setIfPresent(cs, patch.posterize, &Segmenter::setPosterizeEnabled);
  setIfPresent(cs, patch.kmeans, &Segmenter::setKMeansEnabled);
  setIfPresent(cs, patch.kmeansColors, &Segmenter::setKMeansColors);
  setIfPresent(cs, patch.kmeansBlackFixed, &Segmenter::setKMeansBlackFixed);
  bw.setColorSegmenterOptions(cs);
}

void applyBlackWhiteMethodValues(const Filter::PageSettingsPatch& patch, BlackWhiteOptions& bw) {
  if (!patch.thresholdAdjustment && !patch.methodCoef && !patch.methodWindowSize) {
    return;
  }
  BlackWhiteOptions::MethodValues vals = bw.values();
  vals.thresholdAdjustment = patch.thresholdAdjustment.value_or(vals.thresholdAdjustment);
  vals.coef = patch.methodCoef.value_or(vals.coef);
  vals.windowSize = patch.methodWindowSize.value_or(vals.windowSize);
  bw.setValues(bw.getBinarizationMethod(), vals);
}

void applyBlackWhiteDetailPatch(const Filter::PageSettingsPatch& patch, BlackWhiteOptions& bw) {
  setIfPresent(bw, patch.savitzkyGolaySmoothing, &BlackWhiteOptions::setSavitzkyGolaySmoothingEnabled);
  setIfPresent(bw, patch.morphologicalSmoothing, &BlackWhiteOptions::setMorphologicalSmoothingEnabled);
  setIfPresent(bw, patch.lowerBound, &BlackWhiteOptions::setLowerBound);
  setIfPresent(bw, patch.upperBound, &BlackWhiteOptions::setUpperBound);
  setIfPresent(bw, patch.coloredDimming, &BlackWhiteOptions::setColoredDimming);
  if (patch.colorSegmenter) {
    applyColorSegmenterPatch(*patch.colorSegmenter, bw);
  }
}

void applyDewarpingPatch(const Filter::PageSettingsPatch& patch,
                         const Params& current,
                         Settings& settings,
                         const PageId& pageId) {
  if (!patch.dewarpingMode && !patch.dewarpingPostDeskew && !patch.dewarpingEvenOutLetterWidths) {
    return;
  }
  DewarpingOptions dewarp = current.dewarpingOptions();
  if (patch.dewarpingMode) {
    dewarp.setDewarpingMode(*patch.dewarpingMode);
  }
  if (patch.dewarpingPostDeskew) {
    dewarp.setPostDeskew(*patch.dewarpingPostDeskew);
  }
  if (patch.dewarpingEvenOutLetterWidths) {
    dewarp.setEvenOutLetterWidths(*patch.dewarpingEvenOutLetterWidths);
  }
  settings.setDewarpingOptions(pageId, dewarp);
}
}  // namespace

void Filter::applyBlackWhitePatch(const PageSettingsPatch& patch, ColorParams& cp) {
  if (!hasBlackWhitePatch(patch)) {
    return;
  }
  BlackWhiteOptions bw = cp.blackWhiteOptions();
  setIfPresent(bw, patch.binarizationMethod, &BlackWhiteOptions::setBinarizationMethod);
  applyBlackWhiteMethodValues(patch, bw);
  setIfPresent(bw, patch.normalizeIlluminationBW, &BlackWhiteOptions::setNormalizeIllumination);
  applyBlackWhiteDetailPatch(patch, bw);
  cp.setBlackWhiteOptions(bw);
}

void Filter::applyColorCommonPatch(const PageSettingsPatch& patch, ColorParams& cp) {
  if (!hasColorCommonPatch(patch)) {
    return;
  }
  ColorCommonOptions cc = cp.colorCommonOptions();
  setIfPresent(cc, patch.fillOffcut, &ColorCommonOptions::setFillOffcut);
  setIfPresent(cc, patch.fillOutsidePageBox, &ColorCommonOptions::setFillOutsidePageBox);
  setIfPresent(cc, patch.fillMargins, &ColorCommonOptions::setFillMargins);
  setIfPresent(cc, patch.fillingColor, &ColorCommonOptions::setFillingColor);
  setIfPresent(cc, patch.normalizeIlluminationColor, &ColorCommonOptions::setNormalizeIllumination);
  setIfPresent(cc, patch.grayscaleOutput, &ColorCommonOptions::setGrayscaleOutput);
  applyColorCommonDetailPatch(patch, cc);
  cp.setColorCommonOptions(cc);
}

void Filter::applyPageSettings(const PageId& pageId, const PageSettingsPatch& patch) {
  const Params current = m_settings->getParams(pageId);
  if (patch.dpi || patch.dpiY) {
    const int x = patch.dpi ? *patch.dpi : current.outputDpi().horizontal();
    const int y = patch.dpiY ? *patch.dpiY : (patch.dpi ? *patch.dpi : current.outputDpi().vertical());
    m_settings->setDpi(pageId, Dpi(x, y));
  }
  if (patch.colorMode || hasBlackWhitePatch(patch) || hasColorCommonPatch(patch) || patch.photoAdjustments) {
    ColorParams cp = current.colorParams();
    if (patch.colorMode) {
      cp.setColorMode(*patch.colorMode);
    }
    applyBlackWhitePatch(patch, cp);
    applyColorCommonPatch(patch, cp);
    if (patch.photoAdjustments) {
      PhotoAdjustments pa = cp.photoAdjustments();
      applyPhotoAdjustmentsPatch(*patch.photoAdjustments, pa);
      cp.setPhotoAdjustments(pa);
    }
    m_settings->setColorParams(pageId, cp);
  }
  if (patch.pictureShape) {
    PictureShapeOptions ps = current.pictureShapeOptions();
    applyPictureShapePatch(*patch.pictureShape, ps);
    m_settings->setPictureShapeOptions(pageId, ps);
  }
  if (patch.splitting) {
    SplittingOptions sp = current.splittingOptions();
    applySplittingPatch(*patch.splitting, sp);
    m_settings->setSplittingOptions(pageId, sp);
  }
  if (patch.despeckleLevel) {
    m_settings->setDespeckleLevel(pageId, *patch.despeckleLevel);
  }
  applyDewarpingPatch(patch, current, *m_settings, pageId);
  if (patch.depthPerception) {
    m_settings->setDepthPerception(pageId, DepthPerception(*patch.depthPerception));
  }
  if (patch.blackOnWhite) {
    m_settings->setBlackOnWhite(pageId, *patch.blackOnWhite);
    OutputProcessingParams opp = m_settings->getOutputProcessingParams(pageId);
    opp.setBlackOnWhiteSetManually(true);
    m_settings->setOutputProcessingParams(pageId, opp);
  }
}

bool Filter::detectColorMode(const PageInfo& pageInfo,
                             const GeometryCollector& geometry,
                             const ColorModeDetector::Options& options,
                             const TaskStatus& status,
                             ColorMode* detectedMode) {
  const QImage source = ImageLoader::load(pageInfo.id().imageId());
  if (source.isNull()) {
    return false;
  }

  // The content area at 300 dpi, independent of the output resolution.
  const Dpi detectionDpi(300, 300);
  ImageTransformation xform(geometry.xform());
  xform.postScaleToDpi(detectionDpi);
  const QRect contentRect = OutputGenerator(xform, geometry.contentRectPhys()).outputContentRect();

  ColorMode mode = BLACK_AND_WHITE;  // A page without content stays black and white.
  if ((contentRect.width() >= 16) && (contentRect.height() >= 16)) {
    QImage content = imageproc::transform(source, xform.transform(), contentRect,
                                          imageproc::OutsidePixels::assumeWeakColor(Qt::white));
    const Dpm dpm(detectionDpi);
    content.setDotsPerMeterX(dpm.horizontal());
    content.setDotsPerMeterY(dpm.vertical());

    switch (ColorModeDetector::detect(content, options, status)) {
      case ColorModeDetector::Mode::BlackWhite:
        mode = BLACK_AND_WHITE;
        break;
      case ColorModeDetector::Mode::Mixed:
        mode = MIXED;
        break;
      case ColorModeDetector::Mode::Grayscale:
      case ColorModeDetector::Mode::Color:
        mode = COLOR_GRAYSCALE;
        break;
    }
  }

  ColorParams colorParams = m_settings->getParams(pageInfo.id()).colorParams();
  colorParams.setColorMode(mode);
  m_settings->setColorParams(pageInfo.id(), colorParams);
  if (detectedMode) {
    *detectedMode = mode;
  }
  return true;
}
}  // namespace output
