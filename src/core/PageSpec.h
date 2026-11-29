// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PAGESPEC_H_
#define SCANTAILOR_CORE_PAGESPEC_H_

#include <QString>
#include <set>

#include "PageId.h"

class PageSequence;

namespace page_spec {

/** Compares two path or filename strings (case-insensitively on Windows). */
bool pathsEqualForMatch(const QString& a, const QString& b);

/** Validates --pages syntax without needing a loaded project. */
bool validate(const QString& spec, QString* error = nullptr);

/** Resolves --pages against \p pages into \p selected. */
bool resolve(const QString& spec, const PageSequence& pages, std::set<PageId>* selected, QString* error = nullptr);

/** Whether \p pageId is included in \p selectedPages (null means all pages). */
bool isPageInSelection(const PageId& pageId, const std::set<PageId>* selectedPages);

}  // namespace page_spec

#endif
