// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Settings.h"

#include <QDomElement>
#include <utility>

#include "FillColorProperty.h"
#include "FillZonePropFactory.h"
#include "OutputZoneOps.h"
#include "PictureLayerProperty.h"
#include "PictureZonePropFactory.h"
#include "ProjectIdReader.h"
#include "RelinkedKeys.h"

namespace output {
const Settings::PageState& Settings::pageOrEmpty(const PageId& id) const {
  static const PageState empty;
  const auto it = m_pages.find(id);
  return it == m_pages.end() ? empty : it->second;
}

// An update to a new page starts from defaults. Publish it only after the setter succeeds.
template <typename Update>
void Settings::updatePage(const PageId& id, Update update) {
  const QMutexLocker locker(&m_mutex);
  const auto it = m_pages.find(id);
  if (it != m_pages.end() && it->second.params) {
    update(*it->second.params);
    return;
  }
  Params params;
  update(params);
  m_pages[id].params = std::move(params);
}

Settings::Settings()
    : m_defaultPictureZoneProps(initialPictureZoneProps()), m_defaultFillZoneProps(initialFillZoneProps()) {}

Settings::~Settings() = default;

void Settings::clear() {
  const QMutexLocker locker(&m_mutex);

  initialPictureZoneProps().swap(m_defaultPictureZoneProps);
  initialFillZoneProps().swap(m_defaultFillZoneProps);
  m_pages.clear();
}

void Settings::load(const ProjectIdReader& reader, const QDomElement& filterEl) {
  clear();

  reader.forEachPage(filterEl, [this](const PageId& id, const QDomElement& el) { loadPage(id, el); });
}

void Settings::loadPage(const PageId& pageId, const QDomElement& pageEl) {
  const ZoneSet pictureZones(pageEl.namedItem("zones").toElement(), PictureZonePropFactory());
  if (!pictureZones.empty()) {
    setPictureZones(pageId, pictureZones);
  }

  const ZoneSet fillZones(pageEl.namedItem("fill-zones").toElement(), FillZonePropFactory());
  if (!fillZones.empty()) {
    setFillZones(pageId, fillZones);
  }

  const QDomElement paramsEl(pageEl.namedItem("params").toElement());
  if (!paramsEl.isNull()) {
    const Params params(paramsEl);
    setParams(pageId, params);
  }

  const QDomElement outputProcessingParamsEl(pageEl.namedItem("processing-params").toElement());
  if (!outputProcessingParamsEl.isNull()) {
    const OutputProcessingParams outputProcessingParams(outputProcessingParamsEl);
    setOutputProcessingParams(pageId, outputProcessingParams);
  }

  const QDomElement outputParamsEl(pageEl.namedItem("output-params").toElement());
  if (!outputParamsEl.isNull()) {
    const OutputParams outputParams(outputParamsEl);
    setOutputParams(pageId, outputParams);
  }
}

void Settings::performRelinking(const AbstractRelinker& relinker) {
  const QMutexLocker locker(&m_mutex);

  relinkTables(relinker, m_pages);
}  // Settings::performRelinking

Params Settings::getParams(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  const auto& params = pageOrEmpty(pageId).params;
  return params ? *params : Params();
}

void Settings::setParams(const PageId& pageId, const Params& params) {
  const QMutexLocker locker(&m_mutex);
  m_pages[pageId].params = params;
}

void Settings::updateOptions(const PageId& pageId, const std::function<void(OutputOptions&)>& update) {
  updatePage(pageId, [&](Params& params) { update(params.options()); });
}

void Settings::setColorParams(const PageId& pageId, const ColorParams& prms) {
  updatePage(pageId, [&](Params& params) { params.setColorParams(prms); });
}

void Settings::setPictureShapeOptions(const PageId& pageId, PictureShapeOptions pictureShapeOptions) {
  updatePage(pageId, [&](Params& params) { params.setPictureShapeOptions(pictureShapeOptions); });
}

void Settings::setDpi(const PageId& pageId, const Dpi& dpi) {
  updatePage(pageId, [&](Params& params) { params.setOutputDpi(dpi); });
}

void Settings::setDewarpingOptions(const PageId& pageId, const DewarpingOptions& opt) {
  updatePage(pageId, [&](Params& params) { params.setDewarpingOptions(opt); });
}

void Settings::setSplittingOptions(const PageId& pageId, const SplittingOptions& opt) {
  updatePage(pageId, [&](Params& params) { params.setSplittingOptions(opt); });
}

void Settings::setDistortionModel(const PageId& pageId, const dewarping::DistortionModel& model) {
  updatePage(pageId, [&](Params& params) { params.setDistortionModel(model); });
}

void Settings::setDepthPerception(const PageId& pageId, const DepthPerception& depthPerception) {
  updatePage(pageId, [&](Params& params) { params.setDepthPerception(depthPerception); });
}

void Settings::setDespeckleLevel(const PageId& pageId, double level) {
  updatePage(pageId, [&](Params& params) { params.setDespeckleLevel(level); });
}

std::unique_ptr<OutputParams> Settings::getOutputParams(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  const auto& output = pageOrEmpty(pageId).output;
  return output ? std::make_unique<OutputParams>(*output) : nullptr;
}

void Settings::removeOutputParams(const PageId& pageId) {
  const QMutexLocker locker(&m_mutex);
  const auto it = m_pages.find(pageId);
  if (it != m_pages.end()) {
    if (it->second.onlyCache()) {
      m_pages.erase(it);
    } else {
      it->second.output.reset();
    }
  }
}

void Settings::removeAllOutputParams() {
  const QMutexLocker locker(&m_mutex);
  for (auto it = m_pages.begin(); it != m_pages.end();) {
    if (it->second.onlyCache()) {
      it = m_pages.erase(it);
    } else {
      it->second.output.reset();
      ++it;
    }
  }
}

void Settings::setOutputParams(const PageId& pageId, const OutputParams& params) {
  const QMutexLocker locker(&m_mutex);
  m_pages[pageId].output = std::make_shared<const OutputParams>(params);
}

ZoneSet Settings::pictureZonesForPage(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  const auto& zones = pageOrEmpty(pageId).pictureZones;
  return zones ? *zones : ZoneSet();
}

ZoneSet Settings::fillZonesForPage(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  const auto& zones = pageOrEmpty(pageId).fillZones;
  return zones ? *zones : ZoneSet();
}

void Settings::setPictureZones(const PageId& pageId, const ZoneSet& zones) {
  const QMutexLocker locker(&m_mutex);
  m_pages[pageId].pictureZones = zones;
}

void Settings::setFillZones(const PageId& pageId, const ZoneSet& zones) {
  const QMutexLocker locker(&m_mutex);
  m_pages[pageId].fillZones = zones;
}

PropertySet Settings::defaultPictureZoneProperties() const {
  const QMutexLocker locker(&m_mutex);
  return m_defaultPictureZoneProps;
}

PropertySet Settings::defaultFillZoneProperties() const {
  const QMutexLocker locker(&m_mutex);
  return m_defaultFillZoneProps;
}

void Settings::setDefaultPictureZoneProperties(const PropertySet& props) {
  const QMutexLocker locker(&m_mutex);
  m_defaultPictureZoneProps = props;
}

void Settings::setDefaultFillZoneProperties(const PropertySet& props) {
  const QMutexLocker locker(&m_mutex);
  m_defaultFillZoneProps = props;
}

PropertySet Settings::initialPictureZoneProps() {
  PropertySet props;
  props.locateOrCreate<PictureLayerProperty>()->setLayer(PictureLayerProperty::ZONEPAINTER2);
  return props;
}

PropertySet Settings::initialFillZoneProps() {
  PropertySet props;
  props.locateOrCreate<FillColorProperty>()->setColor(Qt::white);
  return props;
}

OutputProcessingParams Settings::getOutputProcessingParams(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  return pageOrEmpty(pageId).processing.value_or(OutputProcessingParams());
}

void Settings::setOutputProcessingParams(const PageId& pageId, const OutputProcessingParams& outputProcessingParams) {
  const QMutexLocker locker(&m_mutex);
  m_pages[pageId].processing = outputProcessingParams;
}

bool Settings::isParamsNull(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  return !pageOrEmpty(pageId).params;
}

void Settings::setBlackOnWhite(const PageId& pageId, const bool blackOnWhite) {
  updatePage(pageId, [&](Params& params) { params.setBlackOnWhite(blackOnWhite); });
}

void Settings::setManualBlackOnWhite(const PageId& pageId, bool blackOnWhite) {
  const QMutexLocker locker(&m_mutex);
  auto& page = m_pages[pageId];
  page.ensureParams().setBlackOnWhite(blackOnWhite);
  page.ensureProcessing().setBlackOnWhiteSetManually(true);
}

bool Settings::applyDetectedBlackOnWhite(const PageId& pageId, bool detected) {
  const QMutexLocker locker(&m_mutex);
  const auto& page = pageOrEmpty(pageId);
  const bool current = page.params ? page.params->isBlackOnWhite() : Params().isBlackOnWhite();
  if (current != detected && (!page.processing || !page.processing->isBlackOnWhiteSetManually())) {
    m_pages[pageId].ensureParams().setBlackOnWhite(detected);
    return detected;
  }
  return current;
}

void Settings::setDewarpingResult(const PageId& pageId, const double postDeskewAngle, const bool noModelFound) {
  updatePage(pageId, [&](Params& params) {
    auto& options = params.options().dewarpingOptions;
    options.setPostDeskewAngle(postDeskewAngle);
    options.setNoModelFound(noModelFound);
  });
}

ZoneSet Settings::replaceAutoPictureZones(const PageId& pageId,
                                           const ZoneSet& autoZones,
                                           std::optional<bool> found) {
  const QMutexLocker locker(&m_mutex);

  auto& page = m_pages[pageId];
  auto& stored = page.pictureZones;
  ZoneSet zones = stored ? *stored : ZoneSet();
  detail::removeAutoPictureZones(zones);
  for (const Zone& zone : autoZones) {
    zones.add(zone);
  }
  stored = zones;
  if (found.has_value()) {
    page.ensureProcessing().setAutoZonesFound(*found);
  }
  return zones;
}

void Settings::setAutoZonesFound(const PageId& pageId, const bool autoZonesFound) {
  const QMutexLocker locker(&m_mutex);

  m_pages[pageId].ensureProcessing().setAutoZonesFound(autoZonesFound);
}
}  // namespace output
