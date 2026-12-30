// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "EditableZoneSet.h"

EditableZoneSet::EditableZoneSet() = default;

void EditableZoneSet::setDefaultProperties(const PropertySet& props) {
  m_defaultProps = props;
}

void EditableZoneSet::addZone(const EditableSpline::Ptr& spline) {
  addZone(spline, m_defaultProps);
}

void EditableZoneSet::addZone(const EditableSpline::Ptr& spline, const PropertySet& props) {
  if (m_zoneIndex.find(spline) != m_zoneIndex.end()) {
    return;
  }
  auto newProps = std::make_shared<PropertySet>(props);
  auto it = m_zoneItems.emplace(m_zoneItems.end(), spline, std::move(newProps));
  m_zoneIndex.emplace(spline, it);
}

void EditableZoneSet::removeZone(const EditableSpline::Ptr& spline) {
  const auto mapIt = m_zoneIndex.find(spline);
  if (mapIt != m_zoneIndex.end()) {
    m_zoneItems.erase(mapIt->second);
    m_zoneIndex.erase(mapIt);
  }
}

void EditableZoneSet::commit() {
  emit committed();
}

std::shared_ptr<PropertySet> EditableZoneSet::propertiesFor(const EditableSpline::Ptr& spline) {
  const auto it = m_zoneIndex.find(spline);
  return (it != m_zoneIndex.end()) ? it->second->second : nullptr;
}

std::shared_ptr<const PropertySet> EditableZoneSet::propertiesFor(const EditableSpline::Ptr& spline) const {
  const auto it = m_zoneIndex.find(spline);
  return (it != m_zoneIndex.end()) ? it->second->second : nullptr;
}
