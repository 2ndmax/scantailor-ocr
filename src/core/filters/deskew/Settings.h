// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_SETTINGS_H_
#define SCANTAILOR_DESKEW_SETTINGS_H_

#include <cstdint>
#include <optional>
#include <unordered_map>

#include "PageSettings.h"
#include "Params.h"

class AbstractRelinker;
class ProjectIdReader;
class QDomElement;

namespace deskew {
class Settings : public core::PageSettings<Params> {
 public:
  Settings();

  virtual ~Settings() = default;

  void clear();

  /**
   * Replaces the settings with those of the project file's element of this filter.
   */
  void load(const ProjectIdReader& reader, const QDomElement& filterEl);

  void performRelinking(const AbstractRelinker& relinker);

  struct PendingAutoOblique {
    bool enabled = false;
    uint64_t generation = 0;
  };

  void setPendingAutoOblique(const PageId& pageId, bool enabled);

  std::optional<PendingAutoOblique> pendingAutoOblique(const PageId& pageId) const;

  void consumePendingAutoOblique(const PageId& pageId, uint64_t generation);

  std::optional<bool> takePendingAutoOblique(const PageId& pageId);

 private:
  std::unordered_map<PageId, PendingAutoOblique> m_pendingAutoOblique;
  uint64_t m_nextPendingGeneration = 1;
};
}  // namespace deskew
#endif  // ifndef SCANTAILOR_DESKEW_SETTINGS_H_
