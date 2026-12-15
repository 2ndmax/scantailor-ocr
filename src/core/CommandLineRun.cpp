// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineRun.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>
#include <algorithm>
#include <utility>
#include <vector>

#include <ApplicationSettings.h>
#include <ColorModeDetector.h>
#include <DefaultParamsProfileManager.h>
#include <Dpi.h>
#include <NullTaskStatus.h>
#include <PageView.h>

#include "BeforeOrAfter.h"
#include "CliJsonHelpers.h"
#include "CommandLineInternal.h"
#include "ExportJob.h"
#include "ImageFileInfo.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PathNames.h"
#include "ProcessingOptions.h"
#include "ProjectEditApplier.h"
#include "ProjectFiles.h"
#include "ProjectLock.h"
#include "ProjectPages.h"
#include "ProjectProfile.h"
#include "ProjectReader.h"
#include "ProjectSession.h"
#include "RunReportWriter.h"
#include "StageSequence.h"
#include "ThreadBudget.h"
#include "filters/fix_orientation/OrientationDetection.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/output/ColorModeDetection.h"
#include "filters/page_layout/Settings.h"

namespace {

using cli_internal::checkProjectPaths;
using cli_internal::checkProjectTarget;
using cli_internal::checkReadableProject;
using cli_internal::createFolderProject;
using cli_internal::exportFiles;
using cli_internal::loadExistingProject;
using cli_internal::loadSingleFolderImage;
using cli_internal::prepareRunExport;
using cli_internal::profileManager;
using cli_internal::projectNotSavableMessage;
using cli_internal::readProject;
using cli_internal::reject;
using cli_internal::selectedOutputs;
using cli_internal::validateAndApplyDpi;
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

/** Applies --output-folder in --no-save project mode, validating and creating the folder if needed. */
bool applyDryRunOutputFolder(const CommandLineRun::Options& options, ProjectSession& session, QTextStream& err) {
  if (options.saveProject || !options.outputFolder) {
    return true;
  }
  const QString probeOutDir = QFileInfo(*options.outputFolder).absoluteFilePath();
  const QString reason = path_names::invalidNewPathReason(probeOutDir);
  if (!reason.isEmpty()) {
    return reject(err, reason);
  }
  if (project_files::isSameFolder(probeOutDir, session.outFileNameGen.outDir())) {
    return reject(err,
                  CommandLineRun::tr("With --no-save, --output-folder must differ from the project's output folder."));
  }
  if ((options.lastStep >= CommandLineRun::Options::OUTPUT) && !QDir(probeOutDir).mkpath(probeOutDir)) {
    return reject(err, CommandLineRun::tr("Unable to create the output folder: %1").arg(nativePath(probeOutDir)));
  }
  session.outFileNameGen.setOutDir(probeOutDir);
  return true;
}

/** Opens an existing project file for a run and applies any dry-run output folder override. */
std::optional<ProjectSession> openExistingRunSession(const CommandLineRun::Options& options,
                                                     const QString& sourceProjectFile,
                                                     const QString& targetProjectFile,
                                                     const ProjectEditApplier::Document* editDoc,
                                                     QTextStream& out,
                                                     QTextStream& err,
                                                     QStringList* fixedFiles,
                                                     CommandLineRun::ExitCode* errorExit) {
  const auto reader = readProject(sourceProjectFile, err);
  if (!reader) {
    return std::nullopt;
  }
  if (options.saveProject && !checkProjectTarget(targetProjectFile, err)) {
    return std::nullopt;
  }
  const ProjectSession::LoadMode loadMode
      = options.saveProject ? ProjectSession::LoadMode::Normal : ProjectSession::LoadMode::WithoutSideEffects;
  std::optional<ProjectSession> session
      = loadExistingProject(*reader, err, loadMode, &options, editDoc, &out, fixedFiles, errorExit);
  if (!session || !applyDryRunOutputFolder(options, *session, err)) {
    return std::nullopt;
  }
  return session;
}

/** Checks that the session's output folder can be written to when processing writes there. */
bool checkOutputFolderWritable(const CommandLineRun::Options& options,
                               const bool folderMode,
                               const ProjectSession& session,
                               QTextStream& err) {
  // The output folder takes the output and the cache of the pages; one that takes no files would
  // fail every page. A missing one of a project is left to the relinking check below, which tells
  // what to do; a missing one of a new project is created during processing.
  // REVIEW-NOTE (2026-11): an existing output folder that takes no new files -> refused here. Not
  // tested because a test can't make a folder unwritable on Windows without changing its access
  // rights; path_names::isWritableDir, which decides it, is tested on its own.
  if (!options.saveProject && (options.lastStep < CommandLineRun::Options::OUTPUT)) {
    return true;
  }
  const QString outDir = session.outFileNameGen.outDir();
  if (QFileInfo(outDir).isDir() ? !path_names::isWritableDir(outDir)
                                : (folderMode && !path_names::canCreateOrWriteDir(outDir))) {
    return reject(err, CommandLineRun::tr("The output folder can't be written to: %1").arg(nativePath(outDir)));
  }
  return true;
}

/** Opens an existing project file or creates a new folder-mode project and checks output writability. */
std::optional<ProjectSession> openRunSession(const CommandLineRun::Options& options,
                                             const QString& sourceProjectFile,
                                             const QString& targetProjectFile,
                                             const ProjectEditApplier::Document* editDoc,
                                             QTextStream& out,
                                             QTextStream& err,
                                             QString* usedProfile,
                                             QStringList* passedOver,
                                             QStringList* fixedFiles,
                                             CommandLineRun::ExitCode* errorExit) {
  *errorExit = CommandLineRun::PROJECT_UNUSABLE;
  const bool folderMode = !options.inputFolder.isEmpty();
  std::optional<ProjectSession> session = folderMode
                                              ? createFolderProject(options, targetProjectFile, editDoc, out, err,
                                                                    usedProfile, passedOver, fixedFiles, errorExit)
                                              : openExistingRunSession(options, sourceProjectFile, targetProjectFile,
                                                                       editDoc, out, err, fixedFiles, errorExit);
  if (!session || !checkOutputFolderWritable(options, folderMode, *session, err)) {
    return std::nullopt;
  }
  if (folderMode && !passedOver->isEmpty()) {
    out << CommandLineRun::tr("%n other file(s) passed over.", nullptr, passedOver->size()) << Qt::endl;
  }
  return session;
}

/** Parses --apply JSON if provided and checks option conflicts; returns false on error after writing to \p err. */
bool parseApplyEditDocument(const CommandLineRun::Options& options,
                            std::optional<ProjectEditApplier::Document>* editDoc,
                            QTextStream& err) {
  if (!options.applyJson) {
    return true;
  }
  ProjectEditApplier::Document parsed;
  QString parseError;
  if (!ProjectEditApplier::parse(*options.applyJson, &parsed, &parseError)) {
    return reject(err, parseError);
  }
  if (options.formats && parsed.project && parsed.project->exportFormats) {
    return reject(err, CommandLineRun::tr("Cannot combine --export-formats with project.exportFormats in --apply."));
  }
  *editDoc = std::move(parsed);
  return true;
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

/** Applies --apply edits to \p session and warns if defaults were shadowed. */
bool applyEditDocumentToSession(const ProjectEditApplier::Document& editDoc,
                                const bool existingProject,
                                const bool renameOutputFiles,
                                ProjectSession& session,
                                ProjectEditApplier::ApplyReport* applyReport,
                                QTextStream& err) {
  QString applyError;
  if (!ProjectEditApplier::applyToSession(editDoc, session, existingProject, applyReport, &applyError,
                                          renameOutputFiles)) {
    return reject(err, applyError);
  }
  if (!applyReport->defaultsShadowedPages.empty()) {
    err << CommandLineRun::tr(
        "Warning: defaults in --apply did not affect %n page(s) that already have their own settings.", nullptr,
        static_cast<int>(applyReport->defaultsShadowedPages.size()))
        << Qt::endl;
  }
  return true;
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

/** Resolves a 1-based image index or filename/path against IMAGE_VIEW to a single ImageId. */
bool resolveAnchorImage(const QString& anchorSpec, const PageSequence& images, ImageId* anchorOut, QTextStream& err) {
  const QString trimmed = anchorSpec.trimmed();
  static const QRegularExpression indexRe(QStringLiteral("^(\\d+)$"));
  const QRegularExpressionMatch idxMatch = indexRe.match(trimmed);
  const int count = static_cast<int>(images.numPages());
  if (idxMatch.hasMatch()) {
    bool ok = false;
    const int idx = idxMatch.captured(1).toInt(&ok);
    if (!ok || (idx < 1) || (idx > count)) {
      return reject(err, CommandLineRun::tr("Image index out of range in insert anchor: %1 (project has %2 image(s)).")
                             .arg(trimmed)
                             .arg(count));
    }
    *anchorOut = images.pageAt(static_cast<size_t>(idx - 1)).imageId();
    return true;
  }

  const page_spec::FilePattern pattern(trimmed);
  std::vector<ImageId> matches;
  for (const PageInfo& page : images) {
    if (pattern.matches(page.imageId())) {
      matches.push_back(page.imageId());
    }
  }
  if (matches.empty()) {
    return reject(err, CommandLineRun::tr("No image in the project matches \"%1\".").arg(trimmed));
  }
  if (matches.size() > 1) {
    return reject(err,
                  CommandLineRun::tr(
                      "Multiple images in the project match \"%1\" (%2 matches); use a 1-based index or full path.")
                      .arg(trimmed)
                      .arg(matches.size()));
  }
  *anchorOut = matches.front();
  return true;
}

/** Checks for duplicate image paths and loads metadata for --insert-image files. */
std::optional<CommandLineRun::ExitCode> loadInsertImages(const CommandLineRun::Options& options,
                                                         const ProjectPages& pages,
                                                         std::vector<ImageFileInfo>* newFiles,
                                                         QTextStream& err) {
  const QSet<QString> existingPaths = project_files::projectImagePathKeys(pages);
  QSet<QString> seenInsertPaths;
  std::vector<QFileInfo> filesToLoad;
  filesToLoad.reserve(static_cast<size_t>(options.insertImages.size()));
  for (const QString& rawPath : options.insertImages) {
    const QFileInfo fileInfo(QFileInfo(rawPath).absoluteFilePath());
    const QString key = project_files::imagePathKey(fileInfo.absoluteFilePath());
    if (existingPaths.contains(key)) {
      err << CommandLineRun::tr("Image is already in the project: %1").arg(nativePath(fileInfo.absoluteFilePath()))
          << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    if (seenInsertPaths.contains(key)) {
      err << CommandLineRun::tr("Duplicate image in --insert-image: %1").arg(nativePath(fileInfo.absoluteFilePath()))
          << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    seenInsertPaths.insert(key);
    filesToLoad.push_back(fileInfo);
  }

  newFiles->reserve(filesToLoad.size());
  for (const QFileInfo& fileInfo : filesToLoad) {
    if (!fileInfo.exists() || !fileInfo.isFile()) {
      err << CommandLineRun::tr("Image file doesn't exist: %1").arg(nativePath(fileInfo.filePath())) << Qt::endl;
      return CommandLineRun::PROJECT_UNUSABLE;
    }
    std::optional<ImageFileInfo> loaded = loadSingleFolderImage(fileInfo, err);
    if (!loaded.has_value() || loaded->imageInfo().empty()) {
      if (loaded.has_value()) {
        err << nativePath(fileInfo.filePath()) << ": " << CommandLineRun::tr("The image file has no pages.")
            << Qt::endl;
      }
      return CommandLineRun::PROJECT_UNUSABLE;
    }
    newFiles->push_back(std::move(*loaded));
  }
  return std::nullopt;
}

/** Applies --remove-pages and --insert-image to \p session; collects removed pages for deferred output cleanup. */
std::optional<CommandLineRun::ExitCode> applyStructuralMutations(const CommandLineRun::Options& options,
                                                                 ProjectSession& session,
                                                                 QTextStream& out,
                                                                 QTextStream& err,
                                                                 QStringList* fixedFiles,
                                                                 std::set<PageId>* removedPagesOut) {
  if (!options.removePages && options.insertImages.isEmpty()) {
    return std::nullopt;
  }

  std::set<PageId> pagesToRemove;
  if (options.removePages) {
    QString specError;
    if (!CommandLineRun::resolvePageSpec(*options.removePages, session.pages->toPageSequence(PAGE_VIEW), &pagesToRemove,
                                         &specError)) {
      err << specError << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    session.removePages(pagesToRemove, false);
  }

  if (!options.insertImages.isEmpty()) {
    BeforeOrAfter beforeOrAfter = BEFORE;
    ImageId anchor;
    if (options.insertBefore || options.insertAfter) {
      beforeOrAfter = options.insertBefore ? BEFORE : AFTER;
      const QString& anchorSpec = options.insertBefore ? *options.insertBefore : *options.insertAfter;
      if (!resolveAnchorImage(anchorSpec, session.pages->toPageSequence(IMAGE_VIEW), &anchor, err)) {
        return CommandLineRun::USAGE_ERROR;
      }
    }

    std::vector<ImageFileInfo> newFiles;
    if (const std::optional<CommandLineRun::ExitCode> loadErr
        = loadInsertImages(options, *session.pages, &newFiles, err)) {
      return loadErr;
    }

    QStringList insertFixedFiles;
    if (!validateAndApplyDpi(options, out, err, newFiles, &insertFixedFiles)) {
      return CommandLineRun::PROJECT_UNUSABLE;
    }
    if (fixedFiles != nullptr) {
      for (const QString& path : insertFixedFiles) {
        if (!fixedFiles->contains(path)) {
          fixedFiles->append(path);
        }
      }
    }

    session.insertImageFiles(newFiles, beforeOrAfter, anchor, PAGE_VIEW);
  }

  if (session.pages->numImages() == 0) {
    err << CommandLineRun::tr("The project has no pages left.") << Qt::endl;
    return CommandLineRun::PROJECT_UNUSABLE;
  }

  *removedPagesOut = std::move(pagesToRemove);
  return std::nullopt;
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

namespace cli_internal {

bool reject(QTextStream& err, const QString& message) {
  err << message << Qt::endl;
  return false;
}

std::unique_ptr<DefaultParamsProfileManager> profileManager(const QString& folder) {
  return folder.isEmpty() ? std::make_unique<DefaultParamsProfileManager>()
                          : std::make_unique<DefaultParamsProfileManager>(folder);
}

QString projectNotSavableMessage(const QString& projectFile) {
  return CommandLineRun::tr(
             "The project file can't be saved: %1. Its folder must take new files, and the file must "
             "not be read-only.")
      .arg(nativePath(projectFile));
}

bool checkProjectTarget(const QString& path, QTextStream& err) {
  const QDir folder = QFileInfo(path).absoluteDir();
  if (!folder.exists()) {
    return reject(
        err,
        CommandLineRun::tr("The folder of the project file doesn't exist: %1").arg(nativePath(folder.absolutePath())));
  }
  if (!path_names::canWriteFile(path)) {
    return reject(err, projectNotSavableMessage(path));
  }
  return true;
}

std::unique_ptr<ProjectReader> readProject(const QString& path, QTextStream& err) {
  auto result = ProjectReader::readFile(path);
  if (result.error != ProjectReader::FileError::NONE) {
    err << nativePath(path) << ": " << ProjectReader::errorMessage(result.error) << Qt::endl;
    return nullptr;
  }
  return std::move(result.reader);
}

bool checkReadableProject(const ProjectReader& reader, const bool allowEmptyProject, QTextStream& err) {
  const ProjectReader::OpenDiagnostics diag = reader.inspect();
  if (!diag.uncPaths.isEmpty()) {
    QStringList shown;
    const int limit = std::min<int>(static_cast<int>(diag.uncPaths.size()), 5);
    for (int i = 0; i < limit; ++i) {
      shown << nativePath(diag.uncPaths.at(i));
    }
    QString listed = shown.join(QStringLiteral(", "));
    if (diag.uncPaths.size() > limit) {
      listed += QStringLiteral(" (+%1)").arg(diag.uncPaths.size() - limit);
    }
    err << CommandLineRun::tr("Warning: project references network (UNC) paths: %1").arg(listed) << Qt::endl;
  }
  // The app asks what to do with these; here they are left to the app.
  if (diag.olderVersion) {
    return reject(
        err, CommandLineRun::tr(
                 "The project was saved by ScanTailor Advanced or an older version of ScanTailor OCR. Open it once "
                 "in ScanTailor OCR and save it there, then it can be processed here."));
  }
  // Saved here, the project would lose these images from the file without a word.
  if (diag.damagedImages > 0) {
    return reject(
        err, CommandLineRun::tr(
                 "The project file is damaged: %n image(s) can't be read. Open the project in ScanTailor OCR, which "
                 "offers a backup copy, and save it there, then it can be processed here.",
                 nullptr, diag.damagedImages));
  }
  if (!allowEmptyProject && diag.emptyProject) {
    return reject(err, CommandLineRun::tr("The project has no images."));
  }
  return true;
}

std::optional<ProjectSession> loadExistingProject(const ProjectReader& reader,
                                                  QTextStream& err,
                                                  ProjectSession::LoadMode mode,
                                                  const CommandLineRun::Options* runOptions,
                                                  const ProjectEditApplier::Document* editDoc,
                                                  QTextStream* out,
                                                  QStringList* fixedFilesOut,
                                                  CommandLineRun::ExitCode* errorExit) {
  const bool allowEmptyProject = (runOptions != nullptr) && !runOptions->insertImages.isEmpty();
  if (!checkReadableProject(reader, allowEmptyProject, err)) {
    return std::nullopt;
  }

  const bool hasApplyDpiEdits
      = editDoc
        && std::any_of(editDoc->imageEdits.begin(), editDoc->imageEdits.end(),
                       [](const ProjectEditApplier::ImageEditEntry& entry) { return entry.patches.dpi.has_value(); });
  const bool hasDpiFix = runOptions && runOptions->dpiFix.has_value();
  if (hasApplyDpiEdits || hasDpiFix) {
    std::vector<ImageFileInfo> files = reader.pages()->toImageFileInfo();
    if (hasApplyDpiEdits) {
      QString applyDpiError;
      if (!ProjectEditApplier::applyImageDpisToFiles(*editDoc, &files, &applyDpiError)) {
        err << applyDpiError << Qt::endl;
        if (errorExit) {
          *errorExit = CommandLineRun::USAGE_ERROR;
        }
        return std::nullopt;
      }
    }
    if (hasDpiFix && out) {
      QStringList fixedFiles;
      if (!validateAndApplyDpi(*runOptions, *out, err, files, &fixedFiles)) {
        return std::nullopt;
      }
      if (fixedFilesOut != nullptr) {
        *fixedFilesOut = std::move(fixedFiles);
      }
    }
    reader.pages()->updateMetadataFrom(files);
  }

  const QStringList noDpi = project_files::inspectDpis(*reader.pages()).missingOrTooSmallFiles;
  if (!noDpi.isEmpty()) {
    err << CommandLineRun::tr(
        "The resolution (DPI) of these images is missing or implausible. Set it once in ScanTailor OCR, "
        "then the project can be processed here:")
        << Qt::endl;
    for (const QString& file : noDpi) {
      err << "  " << nativePath(file) << Qt::endl;
    }
    return std::nullopt;
  }
  // The fallback fills in what a project of 1.0.9 to 1.0.12 lacks.
  return ProjectSession::load(reader, ProjectProfile(), mode, false);
}

bool checkProjectPaths(const ProjectSession& session, QTextStream& err) {
  const ProjectPages& pages = *session.pages;
  const QString outDir = session.outFileNameGen.outDir();
  if (project_files::allImagesExist(pages)
      && (QDir(outDir).exists() || project_files::isProjectInPlace(pages, outDir, QString()))) {
    return true;
  }
  return reject(err,
                CommandLineRun::tr(
                    "The output folder or some images of the project are missing, for example because the project was "
                    "moved. Open it in ScanTailor OCR, relink it there and save it, then it can be processed here."));
}

std::optional<ProjectSession> openReadOnlySession(const QString& projectFile,
                                                  const std::optional<QString>& pagesSpec,
                                                  QTextStream& err,
                                                  std::set<PageId>* selectedPagesOut,
                                                  CommandLineRun::ExitCode* earlyExit) {
  if (pagesSpec) {
    QString specError;
    if (!CommandLineRun::validatePageSpec(*pagesSpec, &specError)) {
      err << specError << Qt::endl;
      *earlyExit = CommandLineRun::USAGE_ERROR;
      return std::nullopt;
    }
  }

  const auto reader = readProject(projectFile, err);
  if (!reader) {
    *earlyExit = CommandLineRun::PROJECT_UNUSABLE;
    return std::nullopt;
  }
  std::optional<ProjectSession> session
      = loadExistingProject(*reader, err, ProjectSession::LoadMode::WithoutSideEffects);
  if (!session || !checkProjectPaths(*session, err)) {
    *earlyExit = CommandLineRun::PROJECT_UNUSABLE;
    return std::nullopt;
  }

  if (pagesSpec) {
    QString specError;
    if (!CommandLineRun::resolvePageSpec(*pagesSpec, session->pages->toPageSequence(PAGE_VIEW), selectedPagesOut,
                                         &specError)) {
      err << specError << Qt::endl;
      *earlyExit = CommandLineRun::USAGE_ERROR;
      return std::nullopt;
    }
  }
  return session;
}

}  // namespace cli_internal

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
