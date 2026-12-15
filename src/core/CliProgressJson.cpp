// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <QJsonArray>
#include <QJsonObject>
#include <QTextStream>
#include <memory>

#include "CliJsonHelpers.h"
#include "CommandLineInternal.h"
#include "OutputFileNameGenerator.h"
#include "PageInfo.h"

namespace {

using cli_json::colorModeName;
using cli_json::errorKindName;
using cli_json::nativePath;
using cli_json::pageIdentity;
using cli_json::writeProgressLine;

/** Writes pass-start (when entering a new pass) and page progress JSON lines for stage processing. */
void emitStageProgressJson(const OutputFileNameGenerator& outFileNameGen,
                           const StageSequence::PageProgress& p,
                           int& lastProgressPassFilterIdx,
                           QTextStream& progressJson) {
  const QString step
      = CommandLineRun::Options::stepName(static_cast<CommandLineRun::Options::LastStep>(p.lastFilterIdx));
  if (p.lastFilterIdx != lastProgressPassFilterIdx) {
    lastProgressPassFilterIdx = p.lastFilterIdx;
    cli_internal::emitPassStartProgressJson(step, p.total, progressJson);
  }
  QJsonObject pageObj = pageIdentity(p.page);
  pageObj["step"] = step;
  pageObj["done"] = p.done;
  pageObj["total"] = p.total;
  if (p.status == StageSequence::PageProgress::OK) {
    pageObj["status"] = QStringLiteral("ok");
  } else if (p.status == StageSequence::PageProgress::FAILED) {
    pageObj["status"] = QStringLiteral("failed");
    pageObj["errorKind"] = errorKindName(p.failure.kind);
    pageObj["reasons"] = QJsonArray::fromStringList(p.failure.reasons);
  } else {
    pageObj["status"] = QStringLiteral("skipped");
  }
  if (step == QStringLiteral("output")) {
    pageObj["outputFile"] = nativePath(outFileNameGen.filePathFor(p.page.id()));
  }
  writeProgressLine(progressJson, QStringLiteral("page"), pageObj);
}

}  // namespace

namespace cli_internal {

void emitPassStartProgressJson(const QString& step, const int total, QTextStream& progressJson) {
  QJsonObject passStart;
  passStart["step"] = step;
  passStart["total"] = total;
  writeProgressLine(progressJson, QStringLiteral("pass-start"), passStart);
}

StageSequence::ProgressCallback makeStageProgressCallback(const StageSequence& stages,
                                                          const OutputFileNameGenerator& outFileNameGen,
                                                          QTextStream& out,
                                                          const std::atomic<bool>& cancel,
                                                          QTextStream* progressJson) {
  const auto lastProgressPassFilterIdx = std::make_shared<int>(-1);
  return [&stages, &outFileNameGen, &out, &cancel, progressJson,
          lastProgressPassFilterIdx](const StageSequence::PageProgress& p) {
    out << CommandLineRun::tr("%1: %2 of %3").arg(stages.filterAt(p.lastFilterIdx)->getName()).arg(p.done).arg(p.total)
        << Qt::endl;
    if (progressJson) {
      emitStageProgressJson(outFileNameGen, p, *lastProgressPassFilterIdx, *progressJson);
    }
    return !cancel;
  };
}

void emitOrientationProgressJson(const PageInfo& page,
                                 const fix_orientation::OrientationDetection::PageResult& pr,
                                 const int done,
                                 const int total,
                                 QTextStream& progressJson) {
  QJsonObject pageObj = pageIdentity(page);
  pageObj["step"] = QStringLiteral("orientation-detect");
  pageObj["done"] = done;
  pageObj["total"] = total;
  if (pr.status == fix_orientation::OrientationDetection::PageResult::DETECTED
      || pr.status == fix_orientation::OrientationDetection::PageResult::BOOK_RULE) {
    pageObj["status"] = QStringLiteral("ok");
    pageObj["rotation"] = pr.angle;
    pageObj["rotationDetection"] = (pr.status == fix_orientation::OrientationDetection::PageResult::DETECTED)
                                       ? QStringLiteral("detected")
                                       : QStringLiteral("book-rule");
  } else if (pr.status == fix_orientation::OrientationDetection::PageResult::UNDECIDED) {
    pageObj["status"] = QStringLiteral("uncertain");
  } else {
    pageObj["status"] = QStringLiteral("failed");
  }
  writeProgressLine(progressJson, QStringLiteral("page"), pageObj);
}

void emitColorModeProgressJson(const PageInfo& page,
                               const output::ColorModeDetection::PageResult& pr,
                               const int done,
                               const int total,
                               QTextStream& progressJson) {
  QJsonObject pageObj = pageIdentity(page);
  pageObj["step"] = QStringLiteral("color-mode-detect");
  pageObj["done"] = done;
  pageObj["total"] = total;
  if (pr.status == output::ColorModeDetection::PageResult::DETECTED) {
    pageObj["status"] = QStringLiteral("ok");
    pageObj["colorMode"] = colorModeName(pr.mode);
  } else if (pr.status == output::ColorModeDetection::PageResult::SKIPPED) {
    pageObj["status"] = QStringLiteral("skipped");
  } else {
    pageObj["status"] = QStringLiteral("failed");
    pageObj["errorKind"] = QStringLiteral("LOAD_FAILED");
  }
  writeProgressLine(progressJson, QStringLiteral("page"), pageObj);
}

}  // namespace cli_internal
