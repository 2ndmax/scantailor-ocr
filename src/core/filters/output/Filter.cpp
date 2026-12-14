// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Filter.h"

#include <ColorModeDetector.h>
#include <Dpi.h>
#include <Dpm.h>
#include <ImageLoader.h>
#include <OrderByCompletenessProvider.h>
#include <Transform.h>

#include <QFileInfo>
#include <QPolygonF>
#include <utility>

#include "CacheDrivenTask.h"
#include "GeometryCollector.h"
#include "ImageTransformation.h"
#include "LastImageViewTab.h"
#include "OrderByColorModeProvider.h"
#include "OutputFileNameGenerator.h"
#include "OutputGenerator.h"
#include "OutputImageParams.h"
#include "OutputParams.h"
#include "PageInfo.h"
#include "Params.h"
#include "ProjectIdReader.h"
#include "ProjectIdWriter.h"
#include "RenderParams.h"
#include "Settings.h"
#include "Task.h"
#include "ThumbnailPixmapCache.h"

template class SettingsFilter<output::Settings>;

namespace output {
Filter::Filter(std::shared_ptr<ProcessingOptions> processingOptions)
    : SettingsFilter("output", PAGE_VIEW),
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

QString Filter::getName() const {
  return QCoreApplication::translate("output::Filter", "Output");
}

QDomElement Filter::saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const {
  QDomElement filterEl(doc.createElement(m_tag));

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

void Filter::loadDefaultSettings(const PageInfo& pageInfo, const OutputOptions& defaults) {
  if (!m_settings->isParamsNull(pageInfo.id()))
    return;

  m_settings->setParams(pageInfo.id(), Params(defaults));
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
  return {params.options(), params.isBlackOnWhite()};
}

QString Filter::formatBinarizationMethodName(const BinarizationMethod method) {
  const QString name = BlackWhiteOptions::formatBinarizationMethod(method);
  return name.isEmpty() ? QStringLiteral("otsu") : name;
}

bool Filter::parseBinarizationMethodName(const QString& name, BinarizationMethod* out) {
  return BlackWhiteOptions::findMethod(name.trimmed().toLower(), out);
}

void Filter::PageSettingsPatch::applyTo(OutputOptions& options) const {
  for (const auto& update : updates) {
    update(options);
  }
}

void Filter::applyPageSettings(const PageId& pageId, const PageSettingsPatch& patch) {
  if (!patch.updates.empty()) {
    m_settings->updateOptions(pageId, [&](OutputOptions& options) { patch.applyTo(options); });
  }
  if (patch.blackOnWhite) {
    m_settings->setBlackOnWhite(pageId, *patch.blackOnWhite);
    OutputProcessingParams opp = m_settings->getOutputProcessingParams(pageId);
    opp.setBlackOnWhiteSetManually(true);
    m_settings->setOutputProcessingParams(pageId, opp);
  }
}

bool Filter::isOutputUpToDate(const PageId& pageId,
                              ImageTransformation& xform,
                              const QPolygonF& contentRectPhys,
                              const OutputFileNameGenerator& outFileNameGen,
                              Dpi* outputDpi) const {
  const Params params(m_settings->getParams(pageId));
  if (outputDpi) {
    *outputDpi = params.outputDpi();
  }
  xform.postScaleToDpi(params.outputDpi());

  const std::unique_ptr<OutputParams> storedOutputParams(m_settings->getOutputParams(pageId));
  if (!storedOutputParams) {
    return false;
  }

  const OutputGenerator generator(xform, contentRectPhys);
  const OutputImageParams newOutputImageParams(generator.outputImageSize(), generator.outputContentRect(), xform,
                                               params, m_settings->getOutputProcessingParams(pageId));
  return storedOutputParams->isUpToDate(newOutputImageParams, m_settings->pictureZonesForPage(pageId),
                                        m_settings->fillZonesForPage(pageId), QFileInfo(pageId.imageId().filePath()),
                                        QFileInfo(outFileNameGen.filePathFor(pageId)), outFileNameGen.outDir(),
                                        RenderParams(params.colorParams(), params.splittingOptions()));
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
