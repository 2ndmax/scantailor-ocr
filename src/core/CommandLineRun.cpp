// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineRun.h"

#include <ColorModeDetector.h>
#include <NullTaskStatus.h>
#include <PageView.h>

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "CliJsonHelpers.h"
#include "CommandLineInternal.h"
#include "ExportJob.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "ProcessingOptions.h"
#include "ProjectEditApplier.h"
#include "ProjectFiles.h"
#include "ProjectLock.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "RunReportWriter.h"
#include "StageSequence.h"
#include "ThreadBudget.h"
#include "filters/fix_orientation/OrientationDetection.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/output/ColorModeDetection.h"
#include "filters/page_layout/Settings.h"

namespace {

using cli_internal::applyEditDocumentToSession;
using cli_internal::applyStructuralMutations;
using cli_internal::checkProjectPaths;
using cli_internal::exportFiles;
using cli_internal::openRunSession;
using cli_internal::parseApplyEditDocument;
using cli_internal::prepareRunExport;
using cli_internal::reject;
using cli_internal::selectedOutputs;
using cli_json::nativePath;
using cli_json::nativePaths;
using cli_json::pageName;
using cli_json::writeProgressLine;
using page_spec::isPageInSelection;

QString failureMessage(const StageSequence::PageFailure& failure) {
  QString what;
  switch (failure.kind) {
    case StageSequence::PageFailure::LOAD_FAILED:
      what = CommandLineRun::tr("The image could not be loaded.");
      break;
    case StageSequence::PageFailure::PROCESSING_FAILED:
      what = CommandLineRun::tr("The page could not be processed.");
      break;
    case StageSequence::PageFailure::OUTPUT_TOO_LARGE:
      what = CommandLineRun::tr("The output page would be too large with the current settings.");
      break;
    case StageSequence::PageFailure::OUTPUT_NOT_WRITTEN:
      what = CommandLineRun::tr("The output file could not be written.");
      break;
  }
  QString message = pageName(failure.page) + QStringLiteral(": ") + what;
  if (!failure.reasons.isEmpty()) {
    message += QLatin1Char(' ') + failure.reasons.join(QStringLiteral(" "));
  }
  return message;
}

/** Acquires the project lock for writing runs so GUI and CLI never overwrite each other (D-15). */
std::optional<CommandLineRun::ExitCode> acquireRunLockIfNeeded(const CommandLineRun::Options& options,
                                                               const QString& projectFile,
                                                               ProjectLock& projectLock,
                                                               QTextStream& err) {
  if (!options.saveProject) {
    return std::nullopt;
  }
  const QFileInfo projectInfo(projectFile);
  const bool shouldLock
      = (options.inputFolder.isEmpty() && !options.saveAs) ? projectInfo.exists() : projectInfo.absoluteDir().exists();
  if (!shouldLock) {
    return std::nullopt;
  }
  ProjectLock::LockInfo holder;
  if (!projectLock.acquire(projectFile, &holder)) {
    err << ProjectLock::formatLockedMessage(projectFile, holder) << Qt::endl;
    return CommandLineRun::PROJECT_LOCKED;
  }
  return std::nullopt;
}

/** Resolves --pages selection for a run, or leaves \p selectedPages null when unselected. */
bool resolveRunSelectedPages(const CommandLineRun::Options& options,
                             const ProjectSession& session,
                             std::set<PageId>* storage,
                             const std::set<PageId>** selectedPages,
                             QTextStream& err) {
  if (!options.pages) {
    return true;
  }
  QString specError;
  if (!CommandLineRun::resolvePageSpec(*options.pages, session.pages->toPageSequence(PAGE_VIEW), storage, &specError)) {
    return reject(err, specError);
  }
  *selectedPages = storage;
  return true;
}

/** Runs --orientation-detect before the first stage pass; returns whether detection was cancelled. */
bool runOrientationDetection(
    const QString& method,
    const ProjectSession& session,
    const std::set<PageId>* selectedPages,
    const std::set<ImageId>& explicitOrientationImages,
    QTextStream& out,
    const std::atomic<bool>& cancel,
    QTextStream* progressJson,
    std::vector<std::pair<ImageId, fix_orientation::OrientationDetection::PageResult>>* detectedOrientations) {
  const bool bookRule = (method == QStringLiteral("book"));
  std::vector<PageInfo> pages;
  for (const PageInfo& page : session.pages->toPageSequence(IMAGE_VIEW)) {
    if (explicitOrientationImages.count(page.imageId()) != 0) {
      continue;
    }
    if (!selectedPages || std::any_of(selectedPages->begin(), selectedPages->end(), [&page](const PageId& id) {
          return id.imageId() == page.imageId();
        })) {
      pages.push_back(page);
    }
  }
  std::set<PageId> selection;
  for (const PageInfo& page : pages) {
    selection.insert(page.id());
  }
  const int total = static_cast<int>(pages.size());
  if (progressJson) {
    cli_internal::emitPassStartProgressJson(QStringLiteral("orientation-detect"), total, *progressJson);
  }
  int orientationDone = 0;
  const fix_orientation::OrientationDetection::Result result = fix_orientation::OrientationDetection::run(
      session.stages->fixOrientationFilter()->settings(), pages, selection, bookRule, NullTaskStatus(),
      [&cancel](const int) { return !cancel; },
      [&](const PageInfo& page, const fix_orientation::OrientationDetection::PageResult& pr) {
        detectedOrientations->emplace_back(page.imageId(), pr);
        if (progressJson) {
          ++orientationDone;
          cli_internal::emitOrientationProgressJson(page, pr, orientationDone, total, *progressJson);
        }
      });

  // Summary on stdout, shared with the app.
  out << fix_orientation::OrientationDetection::summary(result, selection, bookRule, [](const PageId& pageId) {
    return pageName(pageId);
  }) << Qt::endl;
  return result.cancelled;
}

/** Runs --color-mode-detect after the Margins pass; returns false if cancelled. */
bool runColorModeDetection(const CommandLineRun::Options& options,
                           const ProjectSession& session,
                           const std::set<PageId>* selectedPages,
                           const std::set<PageId>& explicitColorModePages,
                           QTextStream& out,
                           const std::atomic<bool>& cancel,
                           QTextStream* progressJson,
                           std::vector<std::pair<PageId, output::ColorMode>>* detectedPages,
                           bool* detectionCancelled) {
  std::vector<PageInfo> pages;
  for (const PageInfo& page : session.pages->toPageSequence(PAGE_VIEW)) {
    if (explicitColorModePages.count(page.id()) != 0) {
      continue;
    }
    if (isPageInSelection(page.id(), selectedPages)) {
      pages.push_back(page);
    }
  }
  const StageSequence& stages = *session.stages;
  ColorModeDetector::Options detectOpts;
  if (options.colorDetectMinColor) {
    detectOpts.minColorShare = *options.colorDetectMinColor;
  }
  if (options.colorDetectUsePictureZones) {
    detectOpts.usePictureZones = *options.colorDetectUsePictureZones;
  }
  if (options.colorDetectMinPicture) {
    detectOpts.minPictureShare = *options.colorDetectMinPicture;
  }
  const NullTaskStatus status;
  const int total = static_cast<int>(pages.size());
  if (progressJson) {
    cli_internal::emitPassStartProgressJson(QStringLiteral("color-mode-detect"), total, *progressJson);
  }
  int colorModeDone = 0;
  const output::ColorModeDetection::Result result = output::ColorModeDetection::run(
      stages.outputFilter(), pages, [&stages](const PageInfo& page) { return stages.cachedOutputGeometry(page); },
      detectOpts, status, [&cancel](const int) { return !cancel; },
      [&](const PageInfo& page, const output::ColorModeDetection::PageResult& pr) {
        if (!progressJson) {
          return;
        }
        ++colorModeDone;
        cli_internal::emitColorModeProgressJson(page, pr, colorModeDone, total, *progressJson);
      });
  *detectedPages = result.detected;
  *detectionCancelled = result.cancelled;
  out << output::ColorModeDetection::summary(result) << Qt::endl;
  return !result.cancelled && !cancel;
}

/** Checks whether processing a --pages subset changed the aggregate page layout size. */
bool checkAggregateSizeChanged(const CommandLineRun::Options& options,
                               const std::set<PageId>* selectedPages,
                               const QSizeF& aggregateBefore,
                               const StageSequence& stages,
                               QTextStream& err) {
  if (!selectedPages || (options.lastStep < CommandLineRun::Options::MARGINS) || !aggregateBefore.isValid()) {
    return false;
  }
  const QSizeF aggregateAfter = stages.pageLayoutFilter()->settings()->getAggregateHardSizeMM();
  if (!aggregateAfter.isValid()) {
    return false;
  }
  if ((std::abs(aggregateAfter.width() - aggregateBefore.width()) > 0.01)
      || (std::abs(aggregateAfter.height() - aggregateBefore.height()) > 0.01)) {
    err << CommandLineRun::tr("Warning: the aggregate page size changed; other aligned pages may need reprocessing.")
        << Qt::endl;
    return true;
  }
  return false;
}

/** Creates the export folder if needed and runs the export job. */
CommandLineRun::ExitCode runExportStep(const CommandLineRun::Options& options,
                                       const QString& exportBase,
                                       const ExportPaths& exportPaths,
                                       const ProcessingOptions::Formats& formats,
                                       const ProjectSession& session,
                                       const std::set<PageId>* selectedPages,
                                       QTextStream& out,
                                       QTextStream& err,
                                       const std::atomic<bool>& cancel,
                                       QTextStream* progressJson,
                                       QStringList* exportedFiles) {
  // The folder was checked at the start; this only fails if it changed during the run. The
  // pages are processed by then, so it is a failed export, told in the report too.
  // Fixed without a test: a failure here returned exit code 1 and wrote no report; no test can
  // make a folder that passed the check at the start fail to be created at the end.
  const QString folder = QFileInfo(exportBase).absolutePath();
  if (options.exportDir && !QFileInfo(folder).isDir() && !QDir().mkpath(folder)) {
    err << CommandLineRun::tr("Unable to create the export folder: %1").arg(nativePath(folder)) << Qt::endl;
    return CommandLineRun::EXPORT_FAILED;
  }
  const CommandLineRun::ExitCode exitCode
      = exportFiles(exportPaths, formats, session, selectedPages, out, err, cancel, progressJson);
  if (exitCode == CommandLineRun::SUCCESS) {
    *exportedFiles = selectedOutputs(exportPaths, formats);
  }
  return exitCode;
}

/** Reports processing outcome, runs export if applicable, and returns the resulting exit code. */
CommandLineRun::ExitCode determineProcessingExitCode(const CommandLineRun::Options& options,
                                                     const QString& exportBase,
                                                     const ExportPaths& exportPaths,
                                                     const ProcessingOptions::Formats& formats,
                                                     const ProjectSession& session,
                                                     const std::set<PageId>* selectedPages,
                                                     const StageSequence::ProcessAllResult& processed,
                                                     const bool cancelled,
                                                     QTextStream& out,
                                                     QTextStream& err,
                                                     const std::atomic<bool>& cancel,
                                                     QTextStream* progressJson,
                                                     QStringList* exportedFiles) {
  const bool exporting = options.exports();
  // The exit code of the run; the report file is written with it, also when pages failed or the
  // run was cancelled.
  std::optional<CommandLineRun::ExitCode> exitCode;
  if (cancelled) {
    err << CommandLineRun::tr("Canceled. The pages output so far keep their output files.") << Qt::endl;
    exitCode = CommandLineRun::CANCELLED;
  }
  if (!processed.failures.empty()) {
    err << CommandLineRun::tr("Pages that failed: %1").arg(processed.failures.size()) << Qt::endl;
    if (exporting) {
      err << CommandLineRun::tr("Nothing was exported, as not all pages were output.") << Qt::endl;
    }
    if (!exitCode) {
      exitCode = CommandLineRun::PAGES_FAILED;
    }
  }
  // A run that stops before the Output step ends there by design; without failures it is a
  // success. At the Output step or later, success also means the pages got output.
  const bool needsOutput
      = (options.lastStep == CommandLineRun::Options::OUTPUT) || (options.lastStep == CommandLineRun::Options::EXPORT);
  if (needsOutput && !processed.output && !exitCode) {
    err << CommandLineRun::tr("No page was output.") << Qt::endl;
    if (exporting) {
      err << CommandLineRun::tr("Nothing was exported, as not all pages were output.") << Qt::endl;
    }
    exitCode = CommandLineRun::PAGES_FAILED;
  }
  if (exitCode) {
    return *exitCode;
  }
  if (needsOutput) {
    out << CommandLineRun::tr("Done. The output is in %1").arg(nativePath(session.outFileNameGen.outDir())) << Qt::endl;
  } else {
    out << CommandLineRun::tr("Done.") << Qt::endl;
  }
  if (exporting) {
    return runExportStep(options, exportBase, exportPaths, formats, session, selectedPages, out, err, cancel,
                         progressJson, exportedFiles);
  }
  return CommandLineRun::SUCCESS;
}

/** Finalizes exit code, optional report file, and optional progress JSON run-end line. */
CommandLineRun::ExitCode finalizeRun(
    const CommandLineRun::Options& options,
    const QString& projectFile,
    const QString& usedProfile,
    const QString& exportBase,
    const ExportPaths& exportPaths,
    const ProcessingOptions::Formats& formats,
    const ProjectSession& session,
    const std::set<PageId>* selectedPages,
    const bool aggregateSizeChanged,
    const ProjectEditApplier::ApplyReport& applyReport,
    const StageSequence::ProcessAllResult& processed,
    const bool cancelled,
    const QStringList& passedOver,
    const std::vector<std::pair<PageId, output::ColorMode>>& detectedPages,
    const std::vector<std::pair<ImageId, fix_orientation::OrientationDetection::PageResult>>& detectedOrientations,
    const QStringList& fixedFiles,
    QTextStream& out,
    QTextStream& err,
    const std::atomic<bool>& cancel,
    QTextStream* progressJson) {
  QStringList exportedFiles;
  CommandLineRun::ExitCode exitCode
      = determineProcessingExitCode(options, exportBase, exportPaths, formats, session, selectedPages, processed,
                                    cancelled, out, err, cancel, progressJson, &exportedFiles);
  if (options.reportFile) {
    // cancelled follows the exit code: any cancellation, including one during the export, is exit 5.
    const run_report::ReportData reportData{projectFile,
                                            usedProfile,
                                            options,
                                            exitCode,
                                            exitCode == CommandLineRun::CANCELLED,
                                            session,
                                            selectedPages,
                                            aggregateSizeChanged,
                                            applyReport.defaultsShadowedPages,
                                            passedOver,
                                            detectedPages,
                                            detectedOrientations,
                                            exportedFiles,
                                            processed.failures,
                                            fixedFiles,
                                            applyReport.explicitDpiImages};
    if (!run_report::writeReportFile(*options.reportFile, reportData, err) && (exitCode == CommandLineRun::SUCCESS)) {
      exitCode = CommandLineRun::EXPORT_FAILED;
    }
  }
  // Exit codes 1 and 2 return earlier, and the late PROJECT_UNUSABLE from saving the project returns
  // before this point, so only 0, 3, 4 and 5 reach here.
  if (progressJson) {
    QJsonObject runEnd;
    runEnd["exitCode"] = static_cast<int>(exitCode);
    runEnd["exports"] = QJsonArray::fromStringList(exportedFiles);
    runEnd["passedOver"] = nativePaths(passedOver);
    writeProgressLine(*progressJson, QStringLiteral("run-end"), runEnd);
  }
  return exitCode;
}

int filterIndexForLastStep(CommandLineRun::Options::LastStep step) {
  return step >= CommandLineRun::Options::FIX_ORIENTATION && step <= CommandLineRun::Options::OUTPUT
             ? static_cast<int>(step)
             : StageSequence::outputFilterIdx();
}

/** Temporarily overrides ThreadBudget::maxThreads() for the lifetime of one CLI run. */
class ThreadBudgetGuard {
 public:
  explicit ThreadBudgetGuard(const std::optional<int> threads) {
    if (threads) {
      m_previous = ThreadBudget::maxThreads();
      ThreadBudget::setMaxThreads(*threads);
    }
  }
  ~ThreadBudgetGuard() {
    if (m_previous) {
      ThreadBudget::setMaxThreads(*m_previous);
    }
  }
  ThreadBudgetGuard(const ThreadBudgetGuard&) = delete;
  ThreadBudgetGuard& operator=(const ThreadBudgetGuard&) = delete;

 private:
  std::optional<int> m_previous;
};

}  // namespace

CommandLineRun::ExitCode CommandLineRun::run(const Options& options,
                                             QTextStream& out,
                                             QTextStream& err,
                                             const std::atomic<bool>& cancel,
                                             QTextStream* progressJson) {
  if (!cli_internal::validateRunOptions(options, err)) {
    return USAGE_ERROR;
  }
  std::optional<ProjectEditApplier::Document> editDoc;
  if (!parseApplyEditDocument(options, &editDoc, err)) {
    return USAGE_ERROR;
  }

  // The project file: the one of the project, or the default of the new project of the folder.
  const QString sourceProjectFile
      = options.projectFile.isEmpty() ? project_files::defaultProjectFile(options.inputFolder) : options.projectFile;
  const QString targetProjectFile = options.saveAs ? QFileInfo(*options.saveAs).absoluteFilePath() : sourceProjectFile;
  QString exportBase;
  ProcessingOptions::Formats formats;
  if (!cli_internal::checkExportOptions(options, targetProjectFile, &exportBase, &formats, err)) {
    return USAGE_ERROR;
  }
  // Only now that all usage checks passed does the budget of this run replace the program's one.
  const ThreadBudgetGuard threadBudgetGuard(options.threads);

  ProjectLock projectLock;
  if (const std::optional<ExitCode> lockError = acquireRunLockIfNeeded(options, targetProjectFile, projectLock, err)) {
    return *lockError;
  }
  ProjectLock sourceProjectLock;
  if (options.saveProject && options.saveAs && options.inputFolder.isEmpty()
      && !projectLock.holdsLockFor(sourceProjectFile) && QFileInfo::exists(sourceProjectFile)) {
    ProjectLock::LockInfo holder;
    if (!sourceProjectLock.acquire(sourceProjectFile, &holder)) {
      err << ProjectLock::formatLockedMessage(sourceProjectFile, holder) << Qt::endl;
      return PROJECT_LOCKED;
    }
  }

  QStringList passedOver;
  QStringList fixedFiles;
  QString usedProfile;
  const ProjectEditApplier::Document* editDocPtr = editDoc ? &*editDoc : nullptr;
  ExitCode openError = PROJECT_UNUSABLE;
  std::optional<ProjectSession> session = openRunSession(options, sourceProjectFile, targetProjectFile, editDocPtr, out,
                                                         err, &usedProfile, &passedOver, &fixedFiles, &openError);
  if (!session) {
    return openError;
  }

  std::set<PageId> removedPages;
  if (const std::optional<ExitCode> mutationError
      = applyStructuralMutations(options, *session, out, err, &fixedFiles, &removedPages)) {
    return *mutationError;
  }

  const Qt::LayoutDirection layoutDirBeforeApply = session->outFileNameGen.layoutDirection();
  // Apply --apply edits before export checks and before processing (D-05),
  // deferring split-output file renames until all validation checks succeed.
  ProjectEditApplier::ApplyReport applyReport;
  if (editDoc
      && !applyEditDocumentToSession(*editDoc, options.inputFolder.isEmpty(), false, *session, &applyReport, err)) {
    return USAGE_ERROR;
  }

  ExportPaths exportPaths;
  if (options.exports()) {
    if (const std::optional<ExitCode> exportError
        = prepareRunExport(options, targetProjectFile, exportBase, *session, out, err, &formats, &exportPaths)) {
      return *exportError;
    }
  }

  if (!checkProjectPaths(*session, err)) {
    return PROJECT_UNUSABLE;
  }

  std::set<PageId> selectedPagesStorage;
  const std::set<PageId>* selectedPages = nullptr;
  if (!resolveRunSelectedPages(options, *session, &selectedPagesStorage, &selectedPages, err)) {
    return USAGE_ERROR;
  }

  if (options.saveProject && (session->outFileNameGen.layoutDirection() != layoutDirBeforeApply)) {
    session->renameOutputFilesForLayoutDirection(layoutDirBeforeApply);
  }

  if (options.saveProject && !removedPages.empty()) {
    session->removeFilesForRemovedPages(removedPages);
  }

  const StageSequence& stages = *session->stages;
  const QSizeF aggregateBefore = stages.pageLayoutFilter()->settings()->getAggregateHardSizeMM();
  const StageSequence::ProgressCallback progress
      = cli_internal::makeStageProgressCallback(stages, session->outFileNameGen, out, cancel, progressJson);
  const int runLastFilterIdx = filterIndexForLastStep(options.lastStep);

  std::vector<std::pair<ImageId, fix_orientation::OrientationDetection::PageResult>> detectedOrientations;
  bool orientationDetectionCancelled = false;
  if (!options.orientationDetect.isEmpty()) {
    orientationDetectionCancelled = runOrientationDetection(options.orientationDetect, *session, selectedPages,
                                                            applyReport.explicitOrientationImages, out, cancel,
                                                            progressJson, &detectedOrientations);
  }

  std::vector<std::pair<PageId, output::ColorMode>> detectedPages;
  bool detectionCancelled = false;
  StageSequence::AfterMarginsCallback afterMargins;
  if (options.colorModeDetect) {
    afterMargins = [&] {
      return runColorModeDetection(options, *session, selectedPages, applyReport.explicitColorModePages, out, cancel,
                                   progressJson, &detectedPages, &detectionCancelled);
    };
  }

  // Without thumbnails: they are pixmaps, which need a GUI.
  const int runFirstFilterIdx = options.firstStep ? filterIndexForLastStep(*options.firstStep) : 0;
  StageSequence::ProcessAllResult processed;
  if (cancel || orientationDetectionCancelled) {
    processed.cancelled = true;
  } else {
    processed = stages.processAll(nullptr, session->outFileNameGen, runLastFilterIdx, progress, afterMargins,
                                  selectedPages, runFirstFilterIdx);
  }
  for (const StageSequence::PageFailure& failure : processed.failures) {
    err << failureMessage(failure) << Qt::endl;
  }
  const bool cancelled = processed.cancelled || detectionCancelled || orientationDetectionCancelled;
  const bool aggregateSizeChanged = checkAggregateSizeChanged(options, selectedPages, aggregateBefore, stages, err);

  // Also after a failure or cancelling: the steps stored their results for the pages done.
  if (options.saveProject && !session->write(targetProjectFile)) {
    err << tr("The project file could not be saved: %1").arg(nativePath(targetProjectFile)) << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  return finalizeRun(options, targetProjectFile, usedProfile, exportBase, exportPaths, formats, *session, selectedPages,
                     aggregateSizeChanged, applyReport, processed, cancelled, passedOver, detectedPages,
                     detectedOrientations, fixedFiles, out, err, cancel, progressJson);
}
