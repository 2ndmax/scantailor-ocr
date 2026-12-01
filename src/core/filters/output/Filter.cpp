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

namespace {
QString binarizationMethodName(const BinarizationMethod method) {
  switch (method) {
    case T_OTSU:
      return QStringLiteral("otsu");
    case T_SAUVOLA:
      return QStringLiteral("sauvola");
    case T_WOLF:
      return QStringLiteral("wolf");
    case T_FOX:
      return QStringLiteral("fox");
    case T_WINDOW:
      return QStringLiteral("window");
    case T_BRADLEY:
      return QStringLiteral("bradley");
    case T_GRAD:
      return QStringLiteral("grad");
    case T_EDGEPLUS:
      return QStringLiteral("edgeplus");
    case T_BLURDIV:
      return QStringLiteral("blurdiv");
    case T_EDGEDIV:
      return QStringLiteral("edgediv");
    case T_GATOS:
      return QStringLiteral("gatos");
    case T_NICK:
      return QStringLiteral("nick");
    case T_SINGH:
      return QStringLiteral("singh");
    case T_ROBUST:
      return QStringLiteral("robust");
    case T_MULTISCALE:
      return QStringLiteral("multiscale");
  }
  return QStringLiteral("otsu");
}
}  // namespace

Filter::PageSettingsSummary Filter::pageSettingsSummary(const PageId& pageId) const {
  const Params params = m_settings->getParams(pageId);
  const BlackWhiteOptions& bw = params.colorParams().blackWhiteOptions();
  const ColorCommonOptions& cc = params.colorParams().colorCommonOptions();
  const DewarpingOptions& dw = params.dewarpingOptions();
  PageSettingsSummary s;
  s.dpiX = params.outputDpi().horizontal();
  s.dpiY = params.outputDpi().vertical();
  s.colorMode = params.colorParams().colorMode();
  s.binarizationMethod = binarizationMethodName(bw.getBinarizationMethod());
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
  return binarizationMethodName(method);
}

bool Filter::parseBinarizationMethodName(const QString& name, BinarizationMethod* out) {
  const QString lower = name.trimmed().toLower();
  for (int i = 0; i < BlackWhiteOptions::METHOD_COUNT; ++i) {
    const auto method = static_cast<BinarizationMethod>(i);
    if (binarizationMethodName(method) == lower) {
      *out = method;
      return true;
    }
  }
  return false;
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

void applyWienerPatch(const Filter::WienerPatch& patch, ColorCommonOptions& cc) {
  if (patch.coef) {
    cc.setWienerCoef(*patch.coef);
  }
  if (patch.windowSize) {
    cc.setWienerWindowSize(*patch.windowSize);
  }
}

void applySubtractBackgroundPatch(const Filter::SubtractBackgroundPatch& patch, ColorCommonOptions& cc) {
  if (patch.coef) {
    cc.setSubtractBackgroundCoef(*patch.coef);
  }
  if (patch.radius) {
    cc.setSubtractBackgroundRadius(*patch.radius);
  }
  if (patch.white) {
    cc.setSubtractBackgroundWhite(*patch.white);
  }
}

void applyChromaDenoisePatch(const Filter::ChromaDenoisePatch& patch, ColorCommonOptions& cc) {
  if (patch.enabled) {
    cc.setChromaDenoise(*patch.enabled);
  }
  if (patch.radius) {
    cc.setChromaRadius(*patch.radius);
  }
  if (patch.grayLimit) {
    cc.setChromaGrayLimit(*patch.grayLimit);
  }
}

void applyKnnPatch(const Filter::KnnPatch& patch, ColorCommonOptions& cc) {
  if (patch.coef) {
    cc.setKnnCoef(*patch.coef);
  }
  if (patch.radius) {
    cc.setKnnRadius(*patch.radius);
  }
}

void applySharpenPatch(const Filter::SharpenPatch& patch, ColorCommonOptions& cc) {
  if (patch.coef) {
    cc.setSharpenCoef(*patch.coef);
  }
  if (patch.radius) {
    cc.setSharpenRadius(*patch.radius);
  }
}

void applyPosterizationPatch(const Filter::PosterizationPatch& patch, ColorCommonOptions& cc) {
  ColorCommonOptions::PosterizationOptions post = cc.getPosterizationOptions();
  if (patch.enabled) {
    post.setEnabled(*patch.enabled);
  }
  if (patch.level) {
    post.setLevel(*patch.level);
  }
  if (patch.normalizationEnabled) {
    post.setNormalizationEnabled(*patch.normalizationEnabled);
  }
  if (patch.forceBlackAndWhite) {
    post.setForceBlackAndWhite(*patch.forceBlackAndWhite);
  }
  cc.setPosterizationOptions(post);
}

void applyColorCommonDetailPatch(const Filter::PageSettingsPatch& patch, ColorCommonOptions& cc) {
  if (patch.wiener) {
    applyWienerPatch(*patch.wiener, cc);
  }
  if (patch.subtractBackground) {
    applySubtractBackgroundPatch(*patch.subtractBackground, cc);
  }
  if (patch.chromaDenoise) {
    applyChromaDenoisePatch(*patch.chromaDenoise, cc);
  }
  if (patch.knn) {
    applyKnnPatch(*patch.knn, cc);
  }
  if (patch.sharpen) {
    applySharpenPatch(*patch.sharpen, cc);
  }
  if (patch.posterization) {
    applyPosterizationPatch(*patch.posterization, cc);
  }
}

void applyColorSegmenterPatch(const Filter::ColorSegmenterPatch& patch, BlackWhiteOptions& bw) {
  BlackWhiteOptions::ColorSegmenterOptions cs = bw.getColorSegmenterOptions();
  if (patch.enabled) {
    cs.setEnabled(*patch.enabled);
  }
  if (patch.noiseReduction) {
    cs.setNoiseReduction(*patch.noiseReduction);
  }
  if (patch.redThresholdAdjustment) {
    cs.setRedThresholdAdjustment(*patch.redThresholdAdjustment);
  }
  if (patch.greenThresholdAdjustment) {
    cs.setGreenThresholdAdjustment(*patch.greenThresholdAdjustment);
  }
  if (patch.blueThresholdAdjustment) {
    cs.setBlueThresholdAdjustment(*patch.blueThresholdAdjustment);
  }
  if (patch.posterize) {
    cs.setPosterizeEnabled(*patch.posterize);
  }
  if (patch.kmeans) {
    cs.setKMeansEnabled(*patch.kmeans);
  }
  if (patch.kmeansColors) {
    cs.setKMeansColors(*patch.kmeansColors);
  }
  if (patch.kmeansBlackFixed) {
    cs.setKMeansBlackFixed(*patch.kmeansBlackFixed);
  }
  bw.setColorSegmenterOptions(cs);
}

void applyBlackWhiteMethodValues(const Filter::PageSettingsPatch& patch, BlackWhiteOptions& bw) {
  if (!patch.thresholdAdjustment && !patch.methodCoef && !patch.methodWindowSize) {
    return;
  }
  BlackWhiteOptions::MethodValues vals = bw.values();
  if (patch.thresholdAdjustment) {
    vals.thresholdAdjustment = *patch.thresholdAdjustment;
  }
  if (patch.methodCoef) {
    vals.coef = *patch.methodCoef;
  }
  if (patch.methodWindowSize) {
    vals.windowSize = *patch.methodWindowSize;
  }
  bw.setValues(bw.getBinarizationMethod(), vals);
}

void applyBlackWhiteDetailPatch(const Filter::PageSettingsPatch& patch, BlackWhiteOptions& bw) {
  if (patch.savitzkyGolaySmoothing) {
    bw.setSavitzkyGolaySmoothingEnabled(*patch.savitzkyGolaySmoothing);
  }
  if (patch.morphologicalSmoothing) {
    bw.setMorphologicalSmoothingEnabled(*patch.morphologicalSmoothing);
  }
  if (patch.lowerBound) {
    bw.setLowerBound(*patch.lowerBound);
  }
  if (patch.upperBound) {
    bw.setUpperBound(*patch.upperBound);
  }
  if (patch.coloredDimming) {
    bw.setColoredDimming(*patch.coloredDimming);
  }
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
  if (patch.binarizationMethod) {
    bw.setBinarizationMethod(*patch.binarizationMethod);
  }
  applyBlackWhiteMethodValues(patch, bw);
  if (patch.normalizeIlluminationBW) {
    bw.setNormalizeIllumination(*patch.normalizeIlluminationBW);
  }
  applyBlackWhiteDetailPatch(patch, bw);
  cp.setBlackWhiteOptions(bw);
}

void Filter::applyColorCommonPatch(const PageSettingsPatch& patch, ColorParams& cp) {
  if (!hasColorCommonPatch(patch)) {
    return;
  }
  ColorCommonOptions cc = cp.colorCommonOptions();
  if (patch.fillOffcut) {
    cc.setFillOffcut(*patch.fillOffcut);
  }
  if (patch.fillOutsidePageBox) {
    cc.setFillOutsidePageBox(*patch.fillOutsidePageBox);
  }
  if (patch.fillMargins) {
    cc.setFillMargins(*patch.fillMargins);
  }
  if (patch.fillingColor) {
    cc.setFillingColor(*patch.fillingColor);
  }
  if (patch.normalizeIlluminationColor) {
    cc.setNormalizeIllumination(*patch.normalizeIlluminationColor);
  }
  if (patch.grayscaleOutput) {
    cc.setGrayscaleOutput(*patch.grayscaleOutput);
  }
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
