// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Filter.h"

#include <ColorModeDetector.h>
#include <Dpi.h>
#include <Dpm.h>
#include <ImageLoader.h>
#include <OrderByCompletenessProvider.h>
#include <Transform.h>

#include <QPolygonF>
#include <utility>

#include "ImageTransformation.h"
#include "LastImageViewTab.h"
#include "OrderByColorModeProvider.h"
#include "OutputFileNameGenerator.h"
#include "OutputGenerator.h"
#include "OutputGeometry.h"
#include "OutputImageCache.h"
#include "OutputParams.h"
#include "OutputRenderPlan.h"
#include "PageInfo.h"
#include "Params.h"
#include "ProjectIdReader.h"
#include "ProjectIdWriter.h"
#include "Settings.h"
#include "ThumbnailPixmapCache.h"

template class SettingsFilter<output::Settings>;

namespace output {
Filter::Filter(std::shared_ptr<ProcessingOptions> processingOptions)
    : SettingsFilter("output", PAGE_VIEW),
      m_processingOptions(std::move(processingOptions)),
      m_lastTab(std::make_shared<LastImageViewTab>()),
      m_imageCache(std::make_shared<OutputImageCache>()) {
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
    m_settings->setManualBlackOnWhite(pageId, *patch.blackOnWhite);
  }
}

bool Filter::isOutputUpToDate(const PageId& pageId,
                              ImageTransformation& xform,
                              const QPolygonF& contentRectPhys,
                              const OutputFileNameGenerator& outFileNameGen,
                              Dpi* outputDpi) const {
  return checkOutputStatus(pageId, xform, contentRectPhys, outFileNameGen, nullptr, outputDpi)
         == OutputCheckStatus::UP_TO_DATE;
}

Filter::OutputCheckStatus Filter::checkOutputStatus(const PageId& pageId,
                                                    ImageTransformation& xform,
                                                    const QPolygonF& contentRectPhys,
                                                    const OutputFileNameGenerator& outFileNameGen,
                                                    QString* reason,
                                                    Dpi* outputDpi) const {
  const Params params(m_settings->getParams(pageId));
  if (outputDpi) {
    *outputDpi = params.outputDpi();
  }
  xform.postScaleToDpi(params.outputDpi());

  const std::unique_ptr<OutputParams> storedOutputParams(m_settings->getOutputParams(pageId));
  if (!storedOutputParams) {
    if (reason) {
      *reason = QStringLiteral("missing-output-params");
    }
    return OutputCheckStatus::UNVERIFIABLE;
  }

  const OutputRenderPlan plan(*m_settings, pageId, params, xform, contentRectPhys, outFileNameGen);
  if (plan.isUpToDate(*storedOutputParams)) {
    if (reason) {
      reason->clear();
    }
    return OutputCheckStatus::UP_TO_DATE;
  }
  if (reason) {
    *reason = QStringLiteral("output-params-changed");
  }
  return OutputCheckStatus::OUTDATED;
}

bool Filter::detectColorMode(const PageInfo& pageInfo,
                             const OutputGeometry& geometry,
                             const ColorModeDetector::Options& options,
                             const TaskStatus& status,
                             ColorMode* detectedMode) {
  const QImage source = ImageLoader::load(pageInfo.id().imageId());
  if (source.isNull()) {
    return false;
  }

  // The content area at 300 dpi, independent of the output resolution.
  const Dpi detectionDpi(300, 300);
  ImageTransformation xform(geometry.xform);
  xform.postScaleToDpi(detectionDpi);
  const QRect contentRect = OutputGenerator(xform, geometry.contentRectPhys).outputContentRect();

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
