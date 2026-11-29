// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_CLIJSONHELPERS_H_
#define SCANTAILOR_CORE_CLIJSONHELPERS_H_

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "AutoManualMode.h"
#include "StageSequence.h"
#include "filters/output/ColorParams.h"
#include "filters/page_split/PageLayout.h"

class Dpi;
class PageId;
class PageInfo;
class QTextStream;
struct ProjectSession;

namespace cli_json {

QString nativePath(const QString& path);

/** The page as the user finds it: its file, and which page of it. */
QString pageName(const PageId& page);

/** The name of a color mode, as the report of --report-file writes it. */
QString colorModeName(output::ColorMode mode);

QString autoManualModeName(AutoManualMode mode);

QString pageLayoutTypeName(page_split::PageLayout::Type type);

/** The name of the kind of a failed page, as the report of --report-file writes it. */
QString errorKindName(StageSequence::PageFailure::Kind kind);

/** The object with the two axes of a DPI. */
QJsonObject dpiObject(const Dpi& dpi);

/** The file, page and subPage of a page, as the report and the progress write them. */
QJsonObject pageIdentity(const PageInfo& page);

/** The fields of a page that --project-info and the report share: file, page, subPage, dpi,
 * dpiSource, colorMode and outputFile. */
QJsonObject basePageObject(const PageInfo& page,
                           const ProjectSession& session,
                           const QString& dpiSource,
                           output::ColorMode colorMode);

/** The native paths of \p paths as a JSON array, shared by the report and the progress. */
QJsonArray nativePaths(const QStringList& paths);

/** Writes one compact JSON line of the progress output. */
void writeProgressLine(QTextStream& json, const QString& event, QJsonObject fields);

}  // namespace cli_json

#endif  // SCANTAILOR_CORE_CLIJSONHELPERS_H_
