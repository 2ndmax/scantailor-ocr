// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Settings.h"

#include <QDomElement>

#include "CoreUtils.h"
#include "ProjectIdReader.h"

using namespace core;

namespace deskew {
// The angles are around zero, so the threshold is in degrees.
Settings::Settings() : PageSettings([](const Params& params) { return params.deskewAngle(); }, true) {}

void Settings::clear() {
  const QMutexLocker lock(&m_mutex);
  clearLocked();
  m_pendingAutoOblique.clear();
}

void Settings::performRelinking(const AbstractRelinker& relinker) {
  relink(relinker, m_pendingAutoOblique);
}

void Settings::setPendingAutoOblique(const PageId& pageId, const bool enabled) {
  QMutexLocker locker(&m_mutex);
  CoreUtils::mapSetValue(m_pendingAutoOblique, pageId, PendingAutoOblique{enabled, m_nextPendingGeneration++});
}

std::optional<Settings::PendingAutoOblique> Settings::pendingAutoOblique(const PageId& pageId) const {
  QMutexLocker locker(&m_mutex);
  const auto it = m_pendingAutoOblique.find(pageId);
  if (it == m_pendingAutoOblique.end()) {
    return std::nullopt;
  }
  return it->second;
}

void Settings::consumePendingAutoOblique(const PageId& pageId, const uint64_t generation) {
  QMutexLocker locker(&m_mutex);
  const auto it = m_pendingAutoOblique.find(pageId);
  if ((it != m_pendingAutoOblique.end()) && (it->second.generation == generation)) {
    m_pendingAutoOblique.erase(it);
  }
}

std::optional<bool> Settings::takePendingAutoOblique(const PageId& pageId) {
  QMutexLocker locker(&m_mutex);
  const auto it = m_pendingAutoOblique.find(pageId);
  if (it == m_pendingAutoOblique.end()) {
    return std::nullopt;
  }
  const bool value = it->second.enabled;
  m_pendingAutoOblique.erase(it);
  return value;
}

void Settings::load(const ProjectIdReader& reader, const QDomElement& filterEl) {
  clear();

  // Projects without a per-page detection method had one for the whole project.
  const SkewDetection legacyDetection
      = filterEl.attribute("algoContentBased", "1") != "0" ? DETECT_CONTENT : DETECT_TOP_EDGE;

  reader.forEachPageParams(filterEl, [&](const PageId& id, const QDomElement& params) {
    setPageParams(id, Params(params, legacyDetection));
  });
}  // Settings::load
}  // namespace deskew
