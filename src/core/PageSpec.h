// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PAGESPEC_H_
#define SCANTAILOR_CORE_PAGESPEC_H_

#include <QString>
#include <optional>
#include <set>

#include "PageId.h"

class PageSequence;

namespace page_spec {

// A bare filename matches in any directory. Paths are compared as absolute paths.
class FilePattern {
 public:
  explicit FilePattern(const QString& pattern);
  bool matches(const ImageId& image) const;

 private:
  bool m_hasPath;
  QString m_pattern;
};

// Append all matches. A repeated target still counts as a match.
bool matchPages(const PageSequence& pages,
                const QString& file,
                std::optional<PageId::SubPage> side,
                std::set<PageId>* result);
bool matchImages(const PageSequence& images, const QString& file, std::optional<int> page, std::set<ImageId>* result);

/** Validates --pages syntax without needing a loaded project. */
bool validate(const QString& spec, QString* error = nullptr);

/** Resolves --pages against \p pages into \p selected. */
bool resolve(const QString& spec, const PageSequence& pages, std::set<PageId>* selected, QString* error = nullptr);

/** Whether \p pageId is included in \p selectedPages (null means all pages). */
bool isPageInSelection(const PageId& pageId, const std::set<PageId>* selectedPages);

}  // namespace page_spec

#endif
