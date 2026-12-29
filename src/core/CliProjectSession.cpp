// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineInternal.h"

#include <DefaultParamsProfileManager.h>
#include <PageView.h>

#include <QDir>
#include <QFileInfo>
#include <QTextStream>
#include <algorithm>
#include <utility>
#include <vector>

#include "CliJsonHelpers.h"
#include "ImageFileInfo.h"
#include "PageSequence.h"
#include "PathNames.h"
#include "ProjectFiles.h"
#include "ProjectPages.h"
#include "ProjectProfile.h"
#include "ProjectReader.h"

namespace {

using cli_json::nativePath;

/** Applies --output-folder in --no-save project mode, validating and creating the folder if needed. */
bool applyDryRunOutputFolder(const CommandLineRun::Options& options, ProjectSession& session, QTextStream& err) {
  if (options.saveProject || !options.outputFolder) {
    return true;
  }
  const QString probeOutDir = QFileInfo(*options.outputFolder).absoluteFilePath();
  const QString reason = path_names::invalidNewPathReason(probeOutDir);
  if (!reason.isEmpty()) {
    return cli_internal::reject(err, reason);
  }
  if (project_files::isSameFolder(probeOutDir, session.outFileNameGen.outDir())) {
    return cli_internal::reject(
        err, CommandLineRun::tr("With --no-save, --output-folder must differ from the project's output folder."));
  }
  if ((options.lastStep >= CommandLineRun::Options::OUTPUT) && !QDir(probeOutDir).mkpath(probeOutDir)) {
    return cli_internal::reject(
        err, CommandLineRun::tr("Unable to create the output folder: %1").arg(nativePath(probeOutDir)));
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
  const auto reader = cli_internal::readProject(sourceProjectFile, err);
  if (!reader) {
    return std::nullopt;
  }
  if (options.saveProject && !cli_internal::checkProjectTarget(targetProjectFile, err)) {
    return std::nullopt;
  }
  const ProjectSession::LoadMode loadMode
      = options.saveProject ? ProjectSession::LoadMode::Normal : ProjectSession::LoadMode::WithoutSideEffects;
  std::optional<ProjectSession> session
      = cli_internal::loadExistingProject(*reader, err, loadMode, &options, editDoc, &out, fixedFiles, errorExit);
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
    return cli_internal::reject(
        err, CommandLineRun::tr("The output folder can't be written to: %1").arg(nativePath(outDir)));
  }
  return true;
}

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
    const qsizetype count = passedOver->size();
    out << (count == 1 ? CommandLineRun::tr("1 other file passed over.")
                       : CommandLineRun::tr("%1 other files passed over.").arg(count))
        << Qt::endl;
  }
  return session;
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
