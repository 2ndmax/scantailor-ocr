// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Settings.h"

#include <QDomElement>

#include "ProjectIdReader.h"
#include "RelinkedKeys.h"

namespace page_split {
Settings::Settings() : m_defaultLayoutType(AUTO_LAYOUT_TYPE) {}

Settings::~Settings() = default;

void Settings::clear() {
  QMutexLocker locker(&m_mutex);

  m_perPageRecords.clear();
  m_perPageMethods.clear();
  m_defaultLayoutType = AUTO_LAYOUT_TYPE;
}

void Settings::performRelinking(const AbstractRelinker& relinker) {
  QMutexLocker locker(&m_mutex);
  relinkTables(relinker, m_perPageRecords, m_perPageMethods);
}

SplitDetectionMethod Settings::detectionMethod(const ImageId& imageId) const {
  QMutexLocker locker(&m_mutex);
  const auto it(m_perPageMethods.find(imageId));
  return (it == m_perPageMethods.end()) ? EDGES_DETECTION : it->second;
}

bool Settings::isDetectionMethodSet(const ImageId& imageId) const {
  QMutexLocker locker(&m_mutex);
  return m_perPageMethods.count(imageId) != 0;
}

void Settings::setDetectionMethod(const ImageId& imageId, const SplitDetectionMethod method) {
  QMutexLocker locker(&m_mutex);
  m_perPageMethods[imageId] = method;
}

LayoutType Settings::defaultLayoutType() const {
  QMutexLocker locker(&m_mutex);
  return m_defaultLayoutType;
}

void Settings::setLayoutTypeForAllPages(const LayoutType layoutType) {
  QMutexLocker locker(&m_mutex);

  auto it(m_perPageRecords.begin());
  const auto end(m_perPageRecords.end());
  while (it != end) {
    if (it->second.hasLayoutTypeConflict(layoutType)) {
      m_perPageRecords.erase(it++);
    } else {
      it->second.layout.reset();
      ++it;
    }
  }

  m_defaultLayoutType = layoutType;
}

Settings::Record Settings::getPageRecord(const ImageId& imageId) const {
  QMutexLocker locker(&m_mutex);
  const auto it = m_perPageRecords.find(imageId);
  return it == m_perPageRecords.end() ? Record(m_defaultLayoutType) : Record(it->second, m_defaultLayoutType);
}

void Settings::updatePage(const ImageId& imageId, const UpdateAction& action) {
  applyUpdate(imageId, action, OnConflict::ClearParams, nullptr);
}

Settings::Record Settings::conditionalUpdate(const ImageId& imageId, const UpdateAction& action, bool* conflict) {
  return applyUpdate(imageId, action, OnConflict::Reject, conflict);
}

Settings::Record Settings::applyUpdate(const ImageId& imageId,
                                       const UpdateAction& action,
                                       OnConflict policy,
                                       bool* conflict) {
  QMutexLocker locker(&m_mutex);
  const auto it = m_perPageRecords.find(imageId);
  const auto current = [&] {
    return it == m_perPageRecords.end() ? Record(m_defaultLayoutType) : Record(it->second, m_defaultLayoutType);
  };
  Record record = current();
  record.update(action);
  const bool incompatible = record.hasLayoutTypeConflict();
  if (conflict) {
    *conflict = incompatible;
  }
  if (incompatible) {
    if (policy == OnConflict::Reject) {
      return current();
    }
    record.pageParams.reset();
  }

  if (record.isNull()) {
    if (it != m_perPageRecords.end()) {
      m_perPageRecords.erase(it);
    }
  } else if (it == m_perPageRecords.end()) {
    m_perPageRecords.emplace_hint(it, imageId, static_cast<const BaseRecord&>(record));
  } else {
    it->second = record;
  }
  return record;
}

void Settings::Record::update(const UpdateAction& action) {
  action.m_layout.apply(layout);
  action.m_params.apply(pageParams);
}

void Settings::load(const ProjectIdReader& reader, const QDomElement& filterEl) {
  clear();

  const QString defaultLayoutType(filterEl.attribute("defaultLayoutType"));
  setLayoutTypeForAllPages(layoutTypeFromString(defaultLayoutType));

  reader.forEachImage(filterEl, [&](const ImageId& imageId, const QDomElement& el) {
    Settings::UpdateAction update;

    const QString layoutType(el.attribute("layoutType"));
    if (!layoutType.isEmpty()) {
      update.setLayoutType(layoutTypeFromString(layoutType));
    }

    QDomElement paramsEl(el.namedItem("params").toElement());
    if (!paramsEl.isNull()) {
      update.setParams(Params(paramsEl));
    }

    updatePage(imageId, update);
    // Projects from before the detection methods have none; their pages keep Edges.
    if (el.hasAttribute("detectionMethod")) {
      setDetectionMethod(imageId, splitDetectionMethodFromString(el.attribute("detectionMethod")));
    }
  });
}  // Settings::load
}  // namespace page_split
