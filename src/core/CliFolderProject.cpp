// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineInternal.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QSize>
#include <QTextStream>
#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "CliJsonHelpers.h"
#include "CoreUtils.h"
#include "DefaultParamsProfileManager.h"
#include "DefaultParamsProvider.h"
#include "Dpi.h"
#include "ImageFileInfo.h"
#include "ImageMetadata.h"
#include "PathNames.h"
#include "ProjectEditApplier.h"
#include "ProjectFiles.h"
#include "ProjectProfile.h"
#include "ProjectSession.h"
#include "SmartFilenameOrdering.h"

namespace {

using cli_internal::checkProjectTarget;
using cli_internal::loadSingleFolderImage;
using cli_internal::profileManager;
using cli_internal::reject;
using cli_internal::validateAndApplyDpi;
using cli_json::nativePath;

/** Whether the DPI \p dpi is red for an image of the pixel size \p size, as ImageMetadata says. */
bool dpiIsRedFor(const QSize& size, const Dpi& dpi) {
  return !ImageMetadata(size, dpi).isDpiOK();
}

/**
 * The importable images of the folder of a new project, sorted as the app sorts them, loaded
 * with their metadata. Refuses, after telling \p err, a file that can't be read or is only
 * partly readable, and when there is none. \p passedOver is filled with the other files of the
 * folder, which are only counted.
 */
bool loadFolderFiles(const QString& inputDir,
                     QTextStream& err,
                     std::vector<ImageFileInfo>* files,
                     QStringList* passedOver) {
  QFileInfoList images = project_files::importableImagesIn(inputDir);
  // The app's Project Files dialog also lists hidden files, so the shared helper keeps them. They
  // are no scans here, and neither is the output of the default output folder in the input folder.
  images.removeIf([](const QFileInfo& file) { return file.isHidden(); });
  std::sort(images.begin(), images.end(), SmartFilenameOrdering());
  QSet<QString> usablePaths;
  for (const QFileInfo& file : std::as_const(images)) {
    usablePaths.insert(file.filePath());
  }

  bool failed = false;
  for (const QFileInfo& file : std::as_const(images)) {
    // All bad files are named, not only the first one the folder happens to list.
    if (std::optional<ImageFileInfo> loaded = loadSingleFolderImage(file, err)) {
      files->push_back(std::move(*loaded));
    } else {
      failed = true;
    }
  }
  QFileInfoList all(QDir(inputDir).entryInfoList(QDir::Files | QDir::NoSymLinks));
  std::sort(all.begin(), all.end(), SmartFilenameOrdering());
  for (const QFileInfo& file : std::as_const(all)) {
    if (!usablePaths.contains(file.filePath())
        && !file.fileName().endsWith(QStringLiteral(".ScanTailor.lock"), Qt::CaseInsensitive)) {
      passedOver->append(file.filePath());
    }
  }
  if (failed) {
    return false;
  }
  if (files->empty()) {
    return reject(err, CommandLineRun::tr("The input folder has no images: %1").arg(nativePath(inputDir)));
  }
  return true;
}

/** Resolves and validates the output folder for a new folder-mode project. */
std::optional<QString> resolveOutputFolder(const CommandLineRun::Options& options,
                                           const QString& inputDir,
                                           QTextStream& err) {
  QString outDir = project_files::defaultOutputDir(inputDir);
  if (!options.outputFolder) {
    if (QFileInfo(outDir).isSymLink()) {
      err << CommandLineRun::tr("Unable to create the output folder: %1").arg(nativePath(outDir)) << Qt::endl;
      return std::nullopt;
    }
    return outDir;
  }
  const QString folder = QFileInfo(*options.outputFolder).absoluteFilePath();
  const QString reason = path_names::invalidNewPathReason(folder);
  if (!reason.isEmpty()) {
    err << reason << Qt::endl;
    return std::nullopt;
  }
  if (project_files::isSameFolder(folder, inputDir)) {
    err << CommandLineRun::tr("The input and the output folders can't be the same.") << Qt::endl;
    return std::nullopt;
  }
  return folder;
}

/** Validates that \p projectFile can be created as a new project file. */
bool validateNewProjectFile(const QString& projectFile, QTextStream& err) {
  const QString reason = path_names::invalidNewPathReason(projectFile);
  if (!reason.isEmpty()) {
    return reject(err, reason);
  }
  if (QFileInfo::exists(projectFile)) {
    return reject(
        err, CommandLineRun::tr("The project file exists: %1. Run scantailor-ocr-cli with it to process the project.")
                 .arg(nativePath(projectFile)));
  }
  return checkProjectTarget(projectFile, err);
}

/** Loads a profile passed via --profile (either a .stp file or a built-in/named profile). */
bool loadNamedOrFileProfile(const CommandLineRun::Options& options,
                            QTextStream& err,
                            ProjectProfile* startValues,
                            QString* profileName) {
  const std::unique_ptr<DefaultParamsProfileManager> manager = profileManager(options.profileFolder);
  DefaultParamsProfileManager::ResolvedProfile resolved = manager->resolveProfile(options.profile);
  if (!resolved.params) {
    if (resolved.isFile) {
      return reject(
          err,
          CommandLineRun::tr("The profile file doesn't exist or can't be read: %1").arg(nativePath(options.profile)));
    }
    return reject(err, CommandLineRun::tr("The profile %1 isn't available.").arg(options.profile));
  }
  *profileName = resolved.canonicalName;
  *startValues = std::move(*resolved.params);
  return true;
}

/** Resolves the start values and profile name from --profile or the program's profile. */
bool resolveStartValues(const CommandLineRun::Options& options,
                        QTextStream& out,
                        QTextStream& err,
                        ProjectProfile* startValues,
                        QString* profileName) {
  if (!options.profile.isEmpty()) {
    if (!loadNamedOrFileProfile(options, err, startValues, profileName)) {
      return false;
    }
  } else {
    // The profile of the program: refuse it when it is unreadable.
    const std::optional<QString> programProfile = DefaultParamsProvider::getInstance().readableProfileName();
    if (!programProfile) {
      return reject(err,
                    CommandLineRun::tr("The profile of the program isn't readable; pass --profile with the name or the "
                                       "file of one."));
    }
    *startValues = DefaultParamsProvider::getInstance().getProfile();
    *profileName = *programProfile;
  }
  out << CommandLineRun::tr("Profile: %1").arg(*profileName) << Qt::endl;
  return true;
}

/** Checks that an override DPI (--dpi or --dpi-fix) is not red for the target images. */
bool checkOverrideDpiNotRed(const std::vector<ImageFileInfo>& files,
                            const Dpi& dpi,
                            const bool onlyFixing,
                            QTextStream& err) {
  for (const ImageFileInfo& file : files) {
    for (const ImageMetadata& metadata : file.imageInfo()) {
      if (onlyFixing && !metadata.needsFixing()) {
        continue;
      }
      if (dpiIsRedFor(metadata.size(), dpi)) {
        return reject(
            err, CommandLineRun::tr("The DPI value %1 is red for the image %2: it is missing or too small to "
                                    "process.")
                     .arg(core::CoreUtils::dpiText(dpi.horizontal()), nativePath(file.fileInfo().absoluteFilePath())));
      }
    }
  }
  return true;
}

/** Prints the images whose DPI is missing or too small to process. */
void reportMissingDpi(const QStringList& missingFiles, QTextStream& err) {
  err << CommandLineRun::tr(
      "The resolution (DPI) of these images is missing or too small to process; set it "
      "once in ScanTailor OCR, or pass --dpi:")
      << Qt::endl;
  for (const QString& file : missingFiles) {
    err << "  " << nativePath(file) << Qt::endl;
  }
}

/** Applies --dpi or --dpi-fix to \p files and records the files changed by --dpi-fix. */
void applyDpiOverrides(const CommandLineRun::Options& options,
                       std::vector<ImageFileInfo>& files,
                       QStringList* fixedFiles) {
  for (ImageFileInfo& file : files) {
    for (ImageMetadata& metadata : file.imageInfo()) {
      if (options.dpi) {
        metadata.setDpi(*options.dpi);
      } else if (options.dpiFix && metadata.needsFixing()) {
        metadata.setDpi(*options.dpiFix);
        if (!fixedFiles->contains(file.fileInfo().absoluteFilePath())) {
          fixedFiles->append(file.fileInfo().absoluteFilePath());
        }
      }
    }
  }
}

}  // namespace

namespace cli_internal {

/** Loads one image file and reports load or partial-read errors to \p err. */
std::optional<ImageFileInfo> loadSingleFolderImage(const QFileInfo& file, QTextStream& err) {
  QStringList loadErrors;
  QStringList partialReads;
  std::optional<ImageFileInfo> loaded = ImageFileInfo::load(file, &loadErrors, &partialReads);
  if (!loaded.has_value()) {
    for (const QString& reason : std::as_const(loadErrors)) {
      err << file.filePath() << ": " << reason << Qt::endl;
    }
    return std::nullopt;
  }
  if (!loaded->partialReads().isEmpty()) {
    err << file.filePath() << ": " << CommandLineRun::tr("The file is only partly readable.") << Qt::endl;
    for (const QString& reason : loaded->partialReads()) {
      err << "  " << reason << Qt::endl;
    }
    return std::nullopt;
  }
  return loaded;
}

/** Validates image DPIs against --dpi / --dpi-fix, applies overrides, and prints notices. */
bool validateAndApplyDpi(const CommandLineRun::Options& options,
                         QTextStream& out,
                         QTextStream& err,
                         std::vector<ImageFileInfo>& files,
                         QStringList* fixedFiles) {
  // The red and the yellow of the files: red is no DPI at all or too small to process, yellow a
  // doubtful one.
  const project_files::DpiSummary dpiSummary = project_files::inspectDpis(files);

  // --dpi: the value must not be red for any image; it is the DPI of all of them.
  if (options.dpi && !checkOverrideDpiNotRed(files, *options.dpi, false, err)) {
    return false;
  }
  // --dpi-fix: the value for the images that need fixing; one that is red for them is refused.
  if (options.dpiFix && !checkOverrideDpiNotRed(files, *options.dpiFix, true, err)) {
    return false;
  }
  if (!options.dpi && !options.dpiFix && dpiSummary.hasMissingOrTooSmall()) {
    reportMissingDpi(dpiSummary.missingOrTooSmallFiles, err);
    return false;
  }
  // The DPI of the files: --dpi for all of them, --dpi-fix for the ones that need fixing.
  applyDpiOverrides(options, files, fixedFiles);

  if (!options.dpi && !options.dpiFix && dpiSummary.hasDoubtful()) {
    err << CommandLineRun::tr("Warning: the resolution of these files is doubtful:") << Qt::endl;
    for (const QString& file : dpiSummary.doubtfulFiles) {
      err << "  " << nativePath(file) << Qt::endl;
    }
  }
  if (options.dpi) {
    out << CommandLineRun::tr("DPI: %1").arg(core::CoreUtils::dpiText(options.dpi->horizontal())) << Qt::endl;
  }
  if (options.dpiFix && !fixedFiles->isEmpty()) {
    const qsizetype count = fixedFiles->size();
    const QString dpi = core::CoreUtils::dpiText(options.dpiFix->horizontal());
    out << (count == 1 ? CommandLineRun::tr("Fixed the DPI of 1 file to %1:").arg(dpi)
                       : CommandLineRun::tr("Fixed the DPI of %1 files to %2:").arg(count).arg(dpi))
        << Qt::endl;
    for (const QString& file : std::as_const(*fixedFiles)) {
      out << "  " << nativePath(file) << Qt::endl;
    }
  }
  return true;
}

/**
 * The new project of the folder: the files of the input folder, the profile and the output
 * folder, as the Project Files dialog of the app has them, without its questions. Returns false
 * after telling \p err why it can't be done; \p passedOver is filled with the other files of
 * the input folder, which are only counted.
 */
std::optional<ProjectSession> createFolderProject(const CommandLineRun::Options& options,
                                                  const QString& projectFile,
                                                  const ProjectEditApplier::Document* editDoc,
                                                  QTextStream& out,
                                                  QTextStream& err,
                                                  QString* profileOut,
                                                  QStringList* passedOver,
                                                  QStringList* fixedFilesOut,
                                                  CommandLineRun::ExitCode* errorExit) {
  const QString inputDir = QFileInfo(options.inputFolder).absoluteFilePath();
  if (!QDir(inputDir).exists()) {
    err << CommandLineRun::tr("The input folder doesn't exist: %1").arg(nativePath(inputDir)) << Qt::endl;
    return std::nullopt;
  }
  // The output folder: --output-folder, created, or the default <input>/out.
  const std::optional<QString> outDir = resolveOutputFolder(options, inputDir, err);
  if (!outDir) {
    return std::nullopt;
  }
  // The project file: --project-file or the default of the folder; the default the app creates
  // on the fly, here it must not exist yet. With --no-save, nothing is written there.
  if (options.saveProject && !validateNewProjectFile(projectFile, err)) {
    return std::nullopt;
  }

  // The profile: --profile or the one of the program.
  ProjectProfile startValues;
  QString profileName;
  if (!resolveStartValues(options, out, err, &startValues, &profileName)) {
    return std::nullopt;
  }
  // The report names the profile that was used, not the spelling of --profile.
  *profileOut = profileName;
  if (editDoc) {
    ProjectEditApplier::applyToStartValues(*editDoc, startValues);
  }

  std::vector<ImageFileInfo> files;
  if (!loadFolderFiles(inputDir, err, &files, passedOver)) {
    return std::nullopt;
  }
  if (editDoc) {
    QString applyDpiError;
    if (!ProjectEditApplier::applyImageDpisToFiles(*editDoc, &files, &applyDpiError)) {
      err << applyDpiError << Qt::endl;
      *errorExit = CommandLineRun::USAGE_ERROR;
      return std::nullopt;
    }
  }
  QStringList fixedFiles;
  if (!validateAndApplyDpi(options, out, err, files, &fixedFiles)) {
    return std::nullopt;
  }

  // Create the folder only now that the project is known to be usable; a refused one leaves no
  // empty folder behind. In a --no-save run before Output, nothing is written there.
  if (options.outputFolder && (options.saveProject || (options.lastStep >= CommandLineRun::Options::OUTPUT))
      && !QDir(*outDir).mkpath(*outDir)) {
    err << CommandLineRun::tr("Unable to create the output folder: %1").arg(nativePath(*outDir)) << Qt::endl;
    return std::nullopt;
  }

  // The project: its pages take the files, whose DPI is set; its start values and page order
  // the profile.
  if (fixedFilesOut != nullptr) {
    *fixedFilesOut = fixedFiles;
  }
  const ProjectSession::LoadMode loadMode
      = (options.saveProject || (options.lastStep >= CommandLineRun::Options::OUTPUT))
            ? ProjectSession::LoadMode::Normal
            : ProjectSession::LoadMode::WithoutSideEffects;
  return ProjectSession::fromFiles(files, *outDir, inputDir, startValues, false, loadMode);
}

}  // namespace cli_internal
