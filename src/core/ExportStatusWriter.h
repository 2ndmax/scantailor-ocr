// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_EXPORTSTATUSWRITER_H_
#define SCANTAILOR_CORE_EXPORTSTATUSWRITER_H_

#include <QString>

#include "ExportPage.h"

class QJsonObject;
class QTextStream;
struct ExportStatus;

namespace export_status {

/** Machine-readable name for an ExportPage::Status ("up-to-date", "missing", "outdated", "unverifiable"). */
QString statusName(ExportPage::Status status);

/** Serializes \p status into a schemaVersion 1 JSON object. */
QJsonObject toJson(const ExportStatus& status);

/** Writes \p status as indented JSON to \p out. */
void writeExportStatus(const ExportStatus& status, QTextStream& out);

}  // namespace export_status

#endif  // SCANTAILOR_CORE_EXPORTSTATUSWRITER_H_
