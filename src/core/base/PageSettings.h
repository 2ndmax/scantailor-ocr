// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#pragma once

#include <QMutex>
#include <memory>
#include <unordered_map>

#include "CoreUtils.h"
#include "DeviationProvider.h"
#include "PageId.h"
#include "RelinkedKeys.h"

namespace core {
// Filters with one parameter set per page and one value for sorting by deviation.
// The same lock also protects any filter-specific state that must move with a page.
template <typename Params>
class PageSettings {
 public:
  std::unique_ptr<Params> getPageParams(const PageId& id) const {
    const QMutexLocker lock(&m_mutex);
    return CoreUtils::copyOrNull(m_pages, id);
  }

  bool isParamsNull(const PageId& id) const {
    const QMutexLocker lock(&m_mutex);
    return m_pages.find(id) == m_pages.end();
  }

  void setPageParams(const PageId& id, const Params& params) {
    const QMutexLocker lock(&m_mutex);
    setPageParamsLocked(id, params);
  }

  const DeviationProvider<PageId>& deviationProvider() const { return m_deviations; }

 protected:
  explicit PageSettings(double (*measure)(const Params&), bool absoluteThreshold = false) : m_measure(measure) {
    m_deviations.setAbsoluteThreshold(absoluteThreshold);
  }
  ~PageSettings() = default;

  std::unique_ptr<Params> getPageParamsLocked(const PageId& id) const { return CoreUtils::copyOrNull(m_pages, id); }

  void setPageParamsLocked(const PageId& id, const Params& params) {
    m_pages.insert_or_assign(id, params);
    m_deviations.addOrUpdate(id, m_measure(params));
  }

  void clearPageParams(const PageId& id) {
    const QMutexLocker lock(&m_mutex);
    m_pages.erase(id);
    m_deviations.remove(id);
  }

  void clearLocked() {
    m_pages.clear();
    m_deviations.clear();
  }

  template <typename... Tables>
  void relink(const AbstractRelinker& relinker, Tables&... related) {
    const QMutexLocker lock(&m_mutex);
    relinkTables(relinker, m_pages, related...);
    m_deviations.clear();
    for (const auto& [id, params] : m_pages) {
      m_deviations.addOrUpdate(id, m_measure(params));
    }
  }

  mutable QMutex m_mutex;

 private:
  double (*const m_measure)(const Params&);
  std::unordered_map<PageId, Params> m_pages;
  DeviationProvider<PageId> m_deviations;
};
}  // namespace core
