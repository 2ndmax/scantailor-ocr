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
  m_revisions.clear();
}

void Settings::performRelinking(const AbstractRelinker& relinker) {
  relink(relinker, m_pendingAutoOblique, m_revisions);
}

void Settings::bumpRevisionLocked(const PageId& pageId) {
  CoreUtils::mapSetValue(m_revisions, pageId, m_nextRevision++);
}

uint64_t Settings::revisionLocked(const PageId& pageId) const {
  const auto it = m_revisions.find(pageId);
  return (it == m_revisions.end()) ? 0 : it->second;
}

void Settings::setPageParams(const PageId& id, const Params& params) {
  QMutexLocker locker(&m_mutex);
  setPageParamsLocked(id, params);
  bumpRevisionLocked(id);
}

Settings::Snapshot Settings::snapshot(const PageId& pageId) const {
  QMutexLocker locker(&m_mutex);
  Snapshot snap;
  snap.params = getPageParamsLocked(pageId);
  const auto it = m_pendingAutoOblique.find(pageId);
  if (it != m_pendingAutoOblique.end()) {
    snap.pendingAutoOblique = it->second;
  }
  snap.revision = revisionLocked(pageId);
  return snap;
}

bool Settings::commitMeasuredParams(const PageId& pageId,
                                    const uint64_t expectedRevision,
                                    const Params& params,
                                    const std::optional<uint64_t> pendingGeneration) {
  QMutexLocker locker(&m_mutex);
  if (revisionLocked(pageId) != expectedRevision) {
    return false;
  }
  setPageParamsLocked(pageId, params);
  if (pendingGeneration) {
    const auto it = m_pendingAutoOblique.find(pageId);
    if ((it != m_pendingAutoOblique.end()) && (it->second.generation == *pendingGeneration)) {
      m_pendingAutoOblique.erase(it);
    }
  }
  bumpRevisionLocked(pageId);
  return true;
}

void Settings::setPendingAutoOblique(const PageId& pageId, const bool enabled) {
  QMutexLocker locker(&m_mutex);
  CoreUtils::mapSetValue(m_pendingAutoOblique, pageId, PendingAutoOblique{enabled, m_nextPendingGeneration++});
  bumpRevisionLocked(pageId);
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
    bumpRevisionLocked(pageId);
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
  bumpRevisionLocked(pageId);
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
