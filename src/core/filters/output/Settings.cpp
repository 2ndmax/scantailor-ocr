// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Settings.h"

#include <QDomElement>
#include <utility>

#include "CoreUtils.h"
#include "FillColorProperty.h"
#include "FillZonePropFactory.h"
#include "OutputZoneOps.h"
#include "PictureLayerProperty.h"
#include "PictureZonePropFactory.h"
#include "ProjectIdReader.h"
#include "RelinkedKeys.h"

using namespace core;

namespace output {
namespace {
// An update to a new page starts from defaults. Publish it only after the setter succeeds.
template <typename Table, typename Update>
void updatePage(Table& table, const PageId& id, Update update) {
  const auto it = table.find(id);
  if (it != table.end()) {
    update(it->second);
    return;
  }
  typename Table::mapped_type params;
  update(params);
  table.emplace(id, std::move(params));
}
}  // namespace

Settings::Settings()
    : m_defaultPictureZoneProps(initialPictureZoneProps()), m_defaultFillZoneProps(initialFillZoneProps()) {}

Settings::~Settings() = default;

void Settings::clear() {
  const QMutexLocker locker(&m_mutex);

  initialPictureZoneProps().swap(m_defaultPictureZoneProps);
  initialFillZoneProps().swap(m_defaultFillZoneProps);
  m_perPageParams.clear();
  m_perPageOutputParams.clear();
  m_perPagePictureZones.clear();
  m_perPageFillZones.clear();
  m_perPageOutputProcessingParams.clear();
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

  relinkTables(relinker, m_perPageParams, m_perPageOutputParams, m_perPagePictureZones, m_perPageFillZones,
               m_perPageOutputProcessingParams);
}  // Settings::performRelinking

Params Settings::getParams(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  return CoreUtils::valueOrDefault(m_perPageParams, pageId);
}

void Settings::setParams(const PageId& pageId, const Params& params) {
  const QMutexLocker locker(&m_mutex);
  CoreUtils::mapSetValue(m_perPageParams, pageId, params);
}

void Settings::setColorParams(const PageId& pageId, const ColorParams& prms) {
  const QMutexLocker locker(&m_mutex);
  updatePage(m_perPageParams, pageId, [&](Params& params) { params.setColorParams(prms); });
}

void Settings::setPictureShapeOptions(const PageId& pageId, PictureShapeOptions pictureShapeOptions) {
  const QMutexLocker locker(&m_mutex);
  updatePage(m_perPageParams, pageId, [&](Params& params) { params.setPictureShapeOptions(pictureShapeOptions); });
}

void Settings::setDpi(const PageId& pageId, const Dpi& dpi) {
  const QMutexLocker locker(&m_mutex);
  updatePage(m_perPageParams, pageId, [&](Params& params) { params.setOutputDpi(dpi); });
}

void Settings::setDewarpingOptions(const PageId& pageId, const DewarpingOptions& opt) {
  const QMutexLocker locker(&m_mutex);
  updatePage(m_perPageParams, pageId, [&](Params& params) { params.setDewarpingOptions(opt); });
}

void Settings::setSplittingOptions(const PageId& pageId, const SplittingOptions& opt) {
  const QMutexLocker locker(&m_mutex);
  updatePage(m_perPageParams, pageId, [&](Params& params) { params.setSplittingOptions(opt); });
}

void Settings::setDistortionModel(const PageId& pageId, const dewarping::DistortionModel& model) {
  const QMutexLocker locker(&m_mutex);
  updatePage(m_perPageParams, pageId, [&](Params& params) { params.setDistortionModel(model); });
}

void Settings::setDepthPerception(const PageId& pageId, const DepthPerception& depthPerception) {
  const QMutexLocker locker(&m_mutex);
  updatePage(m_perPageParams, pageId, [&](Params& params) { params.setDepthPerception(depthPerception); });
}

void Settings::setDespeckleLevel(const PageId& pageId, double level) {
  const QMutexLocker locker(&m_mutex);
  updatePage(m_perPageParams, pageId, [&](Params& params) { params.setDespeckleLevel(level); });
}

std::unique_ptr<OutputParams> Settings::getOutputParams(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  return CoreUtils::copyOrNull(m_perPageOutputParams, pageId);
}

void Settings::removeOutputParams(const PageId& pageId) {
  const QMutexLocker locker(&m_mutex);
  m_perPageOutputParams.erase(pageId);
}

void Settings::removeAllOutputParams() {
  const QMutexLocker locker(&m_mutex);
  m_perPageOutputParams.clear();
}

void Settings::setOutputParams(const PageId& pageId, const OutputParams& params) {
  const QMutexLocker locker(&m_mutex);
  CoreUtils::mapSetValue(m_perPageOutputParams, pageId, params);
}

ZoneSet Settings::pictureZonesForPage(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  return CoreUtils::valueOrDefault(m_perPagePictureZones, pageId);
}

ZoneSet Settings::fillZonesForPage(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  return CoreUtils::valueOrDefault(m_perPageFillZones, pageId);
}

void Settings::setPictureZones(const PageId& pageId, const ZoneSet& zones) {
  const QMutexLocker locker(&m_mutex);
  CoreUtils::mapSetValue(m_perPagePictureZones, pageId, zones);
}

void Settings::setFillZones(const PageId& pageId, const ZoneSet& zones) {
  const QMutexLocker locker(&m_mutex);
  CoreUtils::mapSetValue(m_perPageFillZones, pageId, zones);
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
  return CoreUtils::valueOrDefault(m_perPageOutputProcessingParams, pageId);
}

void Settings::setOutputProcessingParams(const PageId& pageId, const OutputProcessingParams& outputProcessingParams) {
  const QMutexLocker locker(&m_mutex);
  CoreUtils::mapSetValue(m_perPageOutputProcessingParams, pageId, outputProcessingParams);
}

bool Settings::isParamsNull(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  return m_perPageParams.find(pageId) == m_perPageParams.end();
}

void Settings::setBlackOnWhite(const PageId& pageId, const bool blackOnWhite) {
  const QMutexLocker locker(&m_mutex);
  updatePage(m_perPageParams, pageId, [&](Params& params) { params.setBlackOnWhite(blackOnWhite); });
}

void Settings::setDewarpingResult(const PageId& pageId, const double postDeskewAngle, const bool noModelFound) {
  const QMutexLocker locker(&m_mutex);

  updatePage(m_perPageParams, pageId, [&](Params& params) {
    auto options = params.dewarpingOptions();
    options.setPostDeskewAngle(postDeskewAngle);
    options.setNoModelFound(noModelFound);
    params.setDewarpingOptions(options);
  });
}

ZoneSet Settings::replaceAutoPictureZones(const PageId& pageId, const ZoneSet& autoZones) {
  const QMutexLocker locker(&m_mutex);

  ZoneSet zones = CoreUtils::valueOrDefault(m_perPagePictureZones, pageId);
  detail::removeAutoPictureZones(zones);
  for (const Zone& zone : autoZones) {
    zones.add(zone);
  }
  CoreUtils::mapSetValue(m_perPagePictureZones, pageId, zones);
  return zones;
}

void Settings::setAutoZonesFound(const PageId& pageId, const bool autoZonesFound) {
  const QMutexLocker locker(&m_mutex);

  m_perPageOutputProcessingParams[pageId].setAutoZonesFound(autoZonesFound);
}
}  // namespace output
