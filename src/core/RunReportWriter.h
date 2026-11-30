// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_RUNREPORTWRITER_H_
#define SCANTAILOR_CORE_RUNREPORTWRITER_H_

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <set>
#include <utility>
#include <vector>

#include "CommandLineRun.h"
#include "ImageId.h"
#include "PageId.h"
#include "StageSequence.h"
#include "filters/fix_orientation/OrientationDetection.h"
#include "filters/output/ColorParams.h"

class PageInfo;
class QTextStream;
struct ProjectSession;

namespace run_report {

struct EffectiveDeviationThresholds {
  CommandLineRun::Options::DeviationThreshold deskew;
  CommandLineRun::Options::DeviationThreshold content;
  CommandLineRun::Options::DeviationThreshold margins;
};

struct ReportData {
  QString projectFile;
  QString usedProfile;
  const CommandLineRun::Options& options;
  CommandLineRun::ExitCode exitCode = CommandLineRun::SUCCESS;
  bool cancelled = false;
  const ProjectSession& session;
  const std::set<PageId>* selectedPages = nullptr;
  bool aggregateSizeChanged = false;
  const std::set<PageId>& defaultsShadowedPages;
  const QStringList& passedOver;
  const std::vector<std::pair<PageId, output::ColorMode>>& detectedPages;
  const std::vector<std::pair<ImageId, fix_orientation::OrientationDetection::PageResult>>& detectedOrientations;
  const QStringList& exportedFiles;
  const std::vector<StageSequence::PageFailure>& pageFailures;
  const QStringList& fixedFiles;
  const std::set<ImageId>& applyDpiImages;
};

EffectiveDeviationThresholds resolveDeviationThresholds(const CommandLineRun::Options& options);

QJsonObject buildPageMetrics(const PageInfo& page,
                             const ProjectSession& session,
                             const CommandLineRun::Options& options,
                             const EffectiveDeviationThresholds& thresholds);

/**
 * Writes the report of the run to \p reportFile: the schema is the one in the doc of
 * CommandLineRun::Options::reportFile. Returns false after telling \p err why it couldn't be written.
 */
bool writeReportFile(const QString& reportFile, const ReportData& data, QTextStream& err);

}  // namespace run_report

#endif  // SCANTAILOR_CORE_RUNREPORTWRITER_H_
