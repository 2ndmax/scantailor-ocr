// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTINFOWRITER_H_
#define SCANTAILOR_CORE_PROJECTINFOWRITER_H_

#include <QString>
#include <set>

#include "PageId.h"

class QTextStream;
struct ProjectSession;

namespace project_info {

/**
 * Serializes the project's metadata, default parameters, and per-page stage settings as
 * schemaVersion 1 JSON onto \p out. If \p selectedPages is non-null, only pages in that set
 * are emitted (retaining their 1-based pageIndex in the full project sequence).
 */
void writeProjectInfo(const QString& projectFile,
                      const ProjectSession& session,
                      const std::set<PageId>* selectedPages,
                      QTextStream& out);

}  // namespace project_info

#endif  // SCANTAILOR_CORE_PROJECTINFOWRITER_H_
