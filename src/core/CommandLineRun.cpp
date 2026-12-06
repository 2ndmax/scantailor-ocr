// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineRun.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include <ApplicationSettings.h>
#include <ColorModeDetector.h>
#include <CompositeCacheDrivenTask.h>
#include <CoreUtils.h>
#include <DefaultParamsProfileManager.h>
#include <DefaultParamsProvider.h>
#include <Dpi.h>
#include <NullTaskStatus.h>
#include <PageView.h>
#include <SmartFilenameOrdering.h>

#include "AbstractRelinker.h"
#include "BeforeOrAfter.h"
#include "CliJsonHelpers.h"
#include "DefaultParams.h"
#include "ExportJob.h"
#include "ImageFileInfo.h"
#include "ImageInfo.h"
#include "OcrLanguages.h"
#include "OrthogonalRotation.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PathNames.h"
#include "ProcessingOptions.h"
#include "ProjectEditApplier.h"
#include "ProjectFiles.h"
#include "ProjectInfoWriter.h"
#include "ProjectLock.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "ProjectRelinker.h"
#include "ProjectSession.h"
#include "RelinkablePath.h"
#include "RunReportWriter.h"
#include "StageSequence.h"
#include "ThreadBudget.h"
#include "VirtualFunction.h"
#include "filters/fix_orientation/OrientationDetection.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/output/ColorModeDetection.h"
#include "filters/output/Utils.h"
#include "filters/page_layout/Settings.h"

namespace {

using cli_json::colorModeName;
using cli_json::errorKindName;
using cli_json::nativePath;
using cli_json::nativePaths;
using cli_json::pageIdentity;
using cli_json::pageName;
using cli_json::writeProgressLine;
using page_spec::isPageInSelection;

/** The built-in profiles and their old name: "Source" is the old name of "Minimal". A profile
 * with \c listed == false is accepted by --profile but not shown by --profile-list. */
struct BuiltinProfile {
  const char* name;
  const char* canonical;
  bool listed;
};
const BuiltinProfile builtinProfiles[]
    = {{"Default", "Default", true}, {"Minimal", "Minimal", true}, {"Source", "Minimal", false}};

/** Whether \p name is the name of a built-in profile, including the old "Source". */
bool isBuiltinProfileName(const QString& name) {
  for (const BuiltinProfile& profile : builtinProfiles) {
    if (name == QLatin1String(profile.name)) {
      return true;
    }
  }
  return false;
}

/** The canonical name of a built-in profile: "Source" becomes "Minimal". Empty if not built-in. */
QString builtinProfileCanonicalName(const QString& name) {
  for (const BuiltinProfile& profile : builtinProfiles) {
    if (name == QLatin1String(profile.name)) {
      return QLatin1String(profile.canonical);
    }
  }
  return QString();
}

/** The profiles of \p folder, or of the profile folder of the program when it is empty. */
std::unique_ptr<DefaultParamsProfileManager> profileManager(const QString& folder) {
  return folder.isEmpty() ? std::make_unique<DefaultParamsProfileManager>()
                          : std::make_unique<DefaultParamsProfileManager>(folder);
}

/** The profile of the program, if it is readable; empty (null) otherwise. */
std::optional<QString> programProfileName() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  DefaultParamsProvider& provider = DefaultParamsProvider::getInstance();
  if (settings.getCurrentProfile() != provider.getProfileName()) {
    return std::nullopt;
  }
  return provider.getProfileName();
}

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

/** The images of the project whose resolution is missing or implausible. */
QStringList filesWithoutDpi(const ProjectPages& pages) {
  QStringList files;
  for (const ImageFileInfo& file : pages.toImageFileInfo()) {
    const std::vector<ImageMetadata>& images = file.imageInfo();
    if (std::any_of(images.begin(), images.end(), [](const ImageMetadata& image) { return !image.isDpiOK(); })) {
      files.push_back(nativePath(file.fileInfo().filePath()));
    }
  }
  return files;
}

/** Whether the two folders are the same, by canonical path when existing or cleaned absolute path. */
bool isSameFolder(const QString& lhs, const QString& rhs) {
  auto normalize = [](const QString& path) {
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? QDir::cleanPath(info.absoluteFilePath()) : canonical;
  };
#ifdef Q_OS_WIN
  return normalize(lhs).compare(normalize(rhs), Qt::CaseInsensitive) == 0;
#else
  return normalize(lhs) == normalize(rhs);
#endif
}

/**
 * The project is saved at the end of a run, which may take hours; this tells at the start that it
 * couldn't be.
 */
QString projectNotSavableMessage(const QString& projectFile) {
  return CommandLineRun::tr(
             "The project file can't be saved: %1. Its folder must take new files, and the file must "
             "not be read-only.")
      .arg(nativePath(projectFile));
}

/** Whether the DPI \p dpi is red for an image of the pixel size \p size, as ImageMetadata says. */
bool dpiIsRedFor(const QSize& size, const Dpi& dpi) {
  return !ImageMetadata(size, dpi).isDpiOK();
}

/** Loads one image file and reports load or partial-read errors to \p err. */
std::optional<ImageFileInfo> loadSingleFolderImage(const QFileInfo& file, QTextStream& err) {
  QStringList loadErrors;
  QStringList partialReads;
  std::optional<ImageFileInfo> loaded = ImageFileInfo::load(file, &loadErrors, &partialReads);
  if (!loaded.has_value()) {
    for (const QString& reason : loadErrors) {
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
  images.erase(std::remove_if(images.begin(), images.end(), [](const QFileInfo& file) { return file.isHidden(); }),
               images.end());
  std::sort(images.begin(), images.end(), SmartFilenameOrdering());
  QSet<QString> usablePaths;
  for (const QFileInfo& file : images) {
    usablePaths.insert(file.filePath());
  }

  bool failed = false;
  for (const QFileInfo& file : images) {
    // All bad files are named, not only the first one the folder happens to list.
    if (std::optional<ImageFileInfo> loaded = loadSingleFolderImage(file, err)) {
      files->push_back(std::move(*loaded));
    } else {
      failed = true;
    }
  }
  QFileInfoList all(QDir(inputDir).entryInfoList(QDir::Files | QDir::NoSymLinks));
  std::sort(all.begin(), all.end(), SmartFilenameOrdering());
  for (const QFileInfo& file : all) {
    if (!usablePaths.contains(file.filePath())
        && !file.fileName().endsWith(QStringLiteral(".ScanTailor.lock"), Qt::CaseInsensitive)) {
      passedOver->append(file.filePath());
    }
  }
  if (failed) {
    return false;
  }
  if (files->empty()) {
    err << CommandLineRun::tr("The input folder has no images: %1").arg(nativePath(inputDir)) << Qt::endl;
    return false;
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
  if (isSameFolder(folder, inputDir)) {
    err << CommandLineRun::tr("The input and the output folders can't be the same.") << Qt::endl;
    return std::nullopt;
  }
  return folder;
}

/** Validates that \p projectFile can be created as a new project file. */
bool validateNewProjectFile(const QString& projectFile, QTextStream& err) {
  const QString reason = path_names::invalidNewPathReason(projectFile);
  if (!reason.isEmpty()) {
    err << reason << Qt::endl;
    return false;
  }
  if (QFileInfo(projectFile).exists()) {
    err << CommandLineRun::tr("The project file exists: %1. Run scantailor-ocr-cli with it to process the project.")
               .arg(nativePath(projectFile))
        << Qt::endl;
    return false;
  }
  if (!QFileInfo(projectFile).absoluteDir().exists()) {
    err << CommandLineRun::tr("The folder of the project file doesn't exist: %1")
               .arg(nativePath(QFileInfo(projectFile).absoluteDir().absolutePath()))
        << Qt::endl;
    return false;
  }
  if (!path_names::canWriteFile(projectFile)) {
    err << projectNotSavableMessage(projectFile) << Qt::endl;
    return false;
  }
  return true;
}

/** Loads a profile passed via --profile (either a .stp file or a built-in/named profile). */
bool loadNamedOrFileProfile(const CommandLineRun::Options& options,
                            QTextStream& err,
                            DefaultParams* startValues,
                            QString* profileName) {
  const std::unique_ptr<DefaultParamsProfileManager> manager = profileManager(options.profileFolder);
  std::unique_ptr<DefaultParams> profile;
  if (options.profile.endsWith(QStringLiteral(".stp"), Qt::CaseInsensitive)) {
    QFile file(options.profile);
    if (file.open(QIODevice::ReadOnly)) {
      profile = DefaultParamsProfileManager::readProfile(file);
    }
    if (!profile) {
      err << CommandLineRun::tr("The profile file doesn't exist or can't be read: %1").arg(nativePath(options.profile))
          << Qt::endl;
      return false;
    }
    *profileName = options.profile;
    *startValues = std::move(*profile);
    return true;
  }

  const QString canonical = builtinProfileCanonicalName(options.profile);
  if (!canonical.isEmpty()) {
    profile
        = (canonical == QLatin1String("Default")) ? manager->createDefaultProfile() : manager->createMinimalProfile();
  } else {
    profile = manager->readProfile(options.profile);
  }
  if (!profile) {
    err << CommandLineRun::tr("The profile %1 isn't available.").arg(options.profile) << Qt::endl;
    return false;
  }
  *profileName = canonical.isEmpty() ? options.profile : canonical;
  *startValues = std::move(*profile);
  return true;
}

/** Resolves the start values and profile name from --profile or the program's profile. */
bool resolveStartValues(const CommandLineRun::Options& options,
                        QTextStream& out,
                        QTextStream& err,
                        DefaultParams* startValues,
                        QString* profileName) {
  if (!options.profile.isEmpty()) {
    if (!loadNamedOrFileProfile(options, err, startValues, profileName)) {
      return false;
    }
  } else {
    // The profile of the program: refuse it when it is unreadable.
    const std::optional<QString> programProfile = programProfileName();
    if (!programProfile) {
      err << CommandLineRun::tr(
          "The profile of the program isn't readable; pass --profile with the name or the "
          "file of one.")
          << Qt::endl;
      return false;
    }
    *startValues = DefaultParamsProvider::getInstance().getParams();
    *profileName = *programProfile;
  }
  out << CommandLineRun::tr("Profile: %1").arg(*profileName) << Qt::endl;
  return true;
}

/** Collects doubtful (yellow) DPI files and whether any file has a missing/too-small (red) DPI. */
void collectDpiWarnings(const std::vector<ImageFileInfo>& files, QStringList* yellowFiles, bool* redFound) {
  for (const ImageFileInfo& file : files) {
    bool yellow = false;
    for (const ImageMetadata& metadata : file.imageInfo()) {
      if (!metadata.isDpiOK()) {
        *redFound = true;
      } else if (metadata.worseDpiStatus() != ImageMetadata::DPI_OK) {
        yellow = true;
      }
    }
    if (yellow) {
      yellowFiles->append(nativePath(file.fileInfo().absoluteFilePath()));
    }
  }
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
        err << CommandLineRun::tr(
                   "The DPI value %1 is red for the image %2: it is missing or too small to "
                   "process.")
                   .arg(core::CoreUtils::dpiText(dpi.horizontal()))
                   .arg(nativePath(file.fileInfo().absoluteFilePath()))
            << Qt::endl;
        return false;
      }
    }
  }
  return true;
}

/** Prints the images whose DPI is missing or too small to process. */
void reportMissingDpi(const std::vector<ImageFileInfo>& files, QTextStream& err) {
  err << CommandLineRun::tr(
      "The resolution (DPI) of these images is missing or too small to process; set it "
      "once in ScanTailor OCR, or pass --dpi:")
      << Qt::endl;
  for (const ImageFileInfo& file : files) {
    for (const ImageMetadata& metadata : file.imageInfo()) {
      if (!metadata.isDpiOK()) {
        err << "  " << nativePath(file.fileInfo().absoluteFilePath()) << Qt::endl;
        break;
      }
    }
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

/** Validates image DPIs against --dpi / --dpi-fix, applies overrides, and prints notices. */
bool validateAndApplyDpi(const CommandLineRun::Options& options,
                         QTextStream& out,
                         QTextStream& err,
                         std::vector<ImageFileInfo>& files,
                         QStringList* fixedFiles) {
  // The red and the yellow of the files: red is no DPI at all or too small to process, yellow a
  // doubtful one.
  QStringList yellowFiles;
  bool redFound = false;
  collectDpiWarnings(files, &yellowFiles, &redFound);

  // --dpi: the value must not be red for any image; it is the DPI of all of them.
  if (options.dpi && !checkOverrideDpiNotRed(files, *options.dpi, false, err)) {
    return false;
  }
  // --dpi-fix: the value for the images that need fixing; one that is red for them is refused.
  if (options.dpiFix && !checkOverrideDpiNotRed(files, *options.dpiFix, true, err)) {
    return false;
  }
  if (!options.dpi && !options.dpiFix && redFound) {
    reportMissingDpi(files, err);
    return false;
  }
  // The DPI of the files: --dpi for all of them, --dpi-fix for the ones that need fixing.
  applyDpiOverrides(options, files, fixedFiles);

  if (!options.dpi && !options.dpiFix && !yellowFiles.isEmpty()) {
    err << CommandLineRun::tr("Warning: the resolution of these files is doubtful:") << Qt::endl;
    for (const QString& file : yellowFiles) {
      err << "  " << file << Qt::endl;
    }
  }
  if (options.dpi) {
    out << CommandLineRun::tr("DPI: %1").arg(core::CoreUtils::dpiText(options.dpi->horizontal())) << Qt::endl;
  }
  if (options.dpiFix && !fixedFiles->isEmpty()) {
    out << CommandLineRun::tr("Fixed the DPI of %n file(s) to %1:", nullptr, fixedFiles->size())
               .arg(core::CoreUtils::dpiText(options.dpiFix->horizontal()))
        << Qt::endl;
    for (const QString& file : *fixedFiles) {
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
  DefaultParams startValues;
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
  const std::shared_ptr<ProjectPages> pages
      = ProjectPages::createNew(files, startValues.getPageSplitParams().getPageOrder());
  const ProjectSession::LoadMode loadMode
      = (options.saveProject || (options.lastStep >= CommandLineRun::Options::OUTPUT))
            ? ProjectSession::LoadMode::Normal
            : ProjectSession::LoadMode::WithoutSideEffects;
  return ProjectSession::createNew(pages, *outDir, inputDir, startValues, false, loadMode);
}

bool checkReadableProject(const ProjectReader& reader, const bool allowEmptyProject, QTextStream& err) {
  if (const QStringList unc = reader.uncPaths(); !unc.isEmpty()) {
    QStringList shown;
    const int limit = std::min<int>(static_cast<int>(unc.size()), 5);
    for (int i = 0; i < limit; ++i) {
      shown << nativePath(unc.at(i));
    }
    QString listed = shown.join(QStringLiteral(", "));
    if (unc.size() > limit) {
      listed += QStringLiteral(" (+%1)").arg(unc.size() - limit);
    }
    err << CommandLineRun::tr("Warning: project references network (UNC) paths: %1").arg(listed) << Qt::endl;
  }
  // The app asks what to do with these; here they are left to the app.
  if (reader.isFromOlderVersion()) {
    err << CommandLineRun::tr(
        "The project was saved by ScanTailor Advanced or an older version of ScanTailor OCR. Open it once "
        "in ScanTailor OCR and save it there, then it can be processed here.")
        << Qt::endl;
    return false;
  }
  // Saved here, the project would lose these images from the file without a word.
  if (reader.numDamagedImages() > 0) {
    err << CommandLineRun::tr(
        "The project file is damaged: %n image(s) can't be read. Open the project in ScanTailor OCR, which "
        "offers a backup copy, and save it there, then it can be processed here.",
        nullptr, reader.numDamagedImages())
        << Qt::endl;
    return false;
  }
  if (!allowEmptyProject && (reader.pages()->numImages() == 0)) {
    err << CommandLineRun::tr("The project has no images.") << Qt::endl;
    return false;
  }
  return true;
}

/**
 * The session of a project file: refuses, after telling \p err, what it can't be processed with
 * (an older or damaged project, one without images or without a usable DPI). When \p runOptions
 * and/or \p editDoc are passed from a run, repairs missing/doubtful DPIs via imageEdits[].dpi
 * and/or --dpi-fix before the missing-DPI check.
 */
std::optional<ProjectSession> loadExistingProject(const ProjectReader& reader,
                                                  QTextStream& err,
                                                  ProjectSession::LoadMode mode,
                                                  const CommandLineRun::Options* runOptions = nullptr,
                                                  const ProjectEditApplier::Document* editDoc = nullptr,
                                                  QTextStream* out = nullptr,
                                                  QStringList* fixedFilesOut = nullptr,
                                                  CommandLineRun::ExitCode* errorExit = nullptr) {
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

  const QStringList noDpi = filesWithoutDpi(*reader.pages());
  if (!noDpi.isEmpty()) {
    err << CommandLineRun::tr(
        "The resolution (DPI) of these images is missing or implausible. Set it once in ScanTailor OCR, "
        "then the project can be processed here:")
        << Qt::endl;
    for (const QString& file : noDpi) {
      err << "  " << file << Qt::endl;
    }
    return std::nullopt;
  }
  // The fallback fills in what a project of 1.0.9 to 1.0.12 lacks.
  return ProjectSession::load(reader, DefaultParams(), mode, false);
}

/** Whether the project must be relinked before it can be processed; a deleted output folder is
 * acceptable when the project is still in place, because a run recreates it. */
bool projectNeedsRelinking(const ProjectSession& session) {
  const ProjectPages& pages = *session.pages;
  const QString outDir = session.outFileNameGen.outDir();
  if (!project_files::allImagesExist(pages)) {
    return true;
  }
  if (!QDir(outDir).exists()) {
    return !project_files::isProjectInPlace(pages, outDir, QString());
  }
  return false;
}

/** Opens an existing project read-only, validates relinking, and resolves an optional --pages filter. */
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

  ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
  if (read.error != ProjectReader::FileError::NONE) {
    err << nativePath(projectFile) << ": " << ProjectReader::errorMessage(read.error) << Qt::endl;
    *earlyExit = CommandLineRun::PROJECT_UNUSABLE;
    return std::nullopt;
  }
  std::optional<ProjectSession> session
      = loadExistingProject(*read.reader, err, ProjectSession::LoadMode::WithoutSideEffects);
  if (!session) {
    *earlyExit = CommandLineRun::PROJECT_UNUSABLE;
    return std::nullopt;
  }
  if (projectNeedsRelinking(*session)) {
    err << CommandLineRun::tr(
        "The output folder or some images of the project are missing, for example because the project was "
        "moved. Open it in ScanTailor OCR, relink it there and save it, then it can be processed here.")
        << Qt::endl;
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

/**
 * The checks of the command line that need no project content. Returns the absolute path and
 * name of the exported files through \p exportBase, or false after telling \p err what is wrong.
 */
bool checkExportOptions(const CommandLineRun::Options& options,
                        const QString& projectFile,
                        QString* exportBase,
                        ProcessingOptions::Formats* formats,
                        QTextStream& err) {
  if (!options.exports()) {
    return true;
  }
  if (options.exportDir && options.exportDir->isEmpty()) {
    err << CommandLineRun::tr("The folder after --export-folder is empty.") << Qt::endl;
    return false;
  }
  if (options.formats && !CommandLineRun::parseFormats(*options.formats, formats)) {
    err << CommandLineRun::tr("The list after --export-formats may only hold pdf, txt, hocr and alto: %1")
               .arg(*options.formats)
        << Qt::endl;
    return false;
  }

  // As in the app: next to the project file and named like it.
  const QFileInfo defaultBase(project_files::defaultExportBase(QFileInfo(projectFile).absoluteFilePath(), QString()));
  const QString name = ExportPaths::nameFromInput(options.exportName ? *options.exportName : defaultBase.fileName());
  const QString folder = options.exportDir ? QFileInfo(*options.exportDir).absoluteFilePath() : defaultBase.path();
  QString reason = path_names::invalidNameReason(name);
  if (reason.isEmpty()) {
    reason = path_names::invalidNewPathReason(folder);
  }
  if (!reason.isEmpty()) {
    err << reason << Qt::endl;
    return false;
  }
  // Without --export-folder it is the folder of the project file. If that is missing, reading the
  // project fails, which is told with the right exit code. A folder named on the command line must
  // take the files or be possible to create, which is checked now, before a long run; it is only
  // created once the project and the pages are known to be usable.
  if (options.exportDir && !path_names::canCreateOrWriteDir(folder)) {
    if (QFileInfo(folder).isDir()) {
      err << CommandLineRun::tr("The export folder can't be written to: %1").arg(nativePath(folder)) << Qt::endl;
    } else {
      err << CommandLineRun::tr("Unable to create the export folder: %1").arg(nativePath(folder)) << Qt::endl;
    }
    return false;
  }
  *exportBase = QDir(folder).filePath(name);
  return true;
}

/** The files the chosen formats create, for telling the user and for the report. */
QStringList selectedOutputs(const ExportPaths& paths, const ProcessingOptions::Formats& formats) {
  QStringList outputs;
  for (const auto& [chosen, path] : {std::pair(formats.pdf, paths.pdf), std::pair(formats.txt, paths.txt),
                                     std::pair(formats.hocr, paths.hocr), std::pair(formats.alto, paths.altoDir)}) {
    if (chosen) {
      outputs.push_back(nativePath(path));
    }
  }
  return outputs;
}

/** What the export of \p formats creates, for telling the user. */
QString describeOutputs(const ExportPaths& paths, const ProcessingOptions::Formats& formats) {
  return selectedOutputs(paths, formats).join(QStringLiteral(", "));
}

/**
 * Whether the export would replace the project file or one of its images, e.g. after a typing error.
 * QFileInfo compares existing files by their canonical path, so different spellings of the same file are
 * found. Only files that exist are compared: QFileInfo takes two missing files as equal, and a missing
 * image would make any export look like it replaced that image.
 * If so, it tells \p err which file it is.
 */
bool exportReplacesProjectFile(const ExportPaths& paths,
                               const ProcessingOptions::Formats& formats,
                               const QString& projectFile,
                               const ProjectPages& pages,
                               QTextStream& err) {
  const std::vector<ImageFileInfo> images = pages.toImageFileInfo();
  const auto replaces = [&](const QString& path, const bool asFolderOfTheFile) {
    const QFileInfo target(path);
    const auto hits = [&](const QFileInfo& file) {
      const QFileInfo other = asFolderOfTheFile ? QFileInfo(file.absolutePath()) : file;
      return target.exists() && other.exists() && (target == other);
    };
    if (hits(QFileInfo(projectFile))) {
      err << CommandLineRun::tr("The export would replace the project file: %1").arg(nativePath(path)) << Qt::endl;
      return true;
    }
    for (const ImageFileInfo& file : images) {
      if (hits(file.fileInfo())) {
        err << CommandLineRun::tr("The export would replace an image of the project: %1").arg(nativePath(path))
            << Qt::endl;
        return true;
      }
    }
    return false;
  };
  return (formats.pdf && replaces(paths.pdf, false)) || (formats.txt && replaces(paths.txt, false))
         || (formats.hocr && replaces(paths.hocr, false))
         // The ALTO folder is replaced as a whole, with everything in it.
         || (formats.alto && (replaces(paths.altoDir, false) || replaces(paths.altoDir, true)));
}

QString noOcrLanguageMessage() {
  return CommandLineRun::tr(
      "The export needs text recognition, but the project has no language ticked. Tick one in "
      "ScanTailor OCR, in the Export step.");
}

/**
 * Whether text recognition can run with the languages of the project: they are installed, and
 * there is one. The app asks about languages that aren't installed and offers to download them;
 * here, they end the run. Sets nothing up. Returns false after telling \p err why not.
 */
bool checkOcrLanguages(const QStringList& languages, QTextStream& err) {
  const QStringList missing = OcrLanguages::missing(languages);
  if (!missing.isEmpty()) {
    QStringList names;
    for (const QString& code : missing) {
      names.push_back(OcrLanguages::displayName(code));
    }
    err << CommandLineRun::tr(
               "The languages %1 of the project aren't installed on this computer. Download them in "
               "ScanTailor OCR, in the Export step with \"More languages\", or turn them off there.")
               .arg(names.join(QStringLiteral(", ")))
        << Qt::endl;
    return false;
  }
  if (languages.isEmpty()) {
    err << noOcrLanguageMessage() << Qt::endl;
    return false;
  }
  return true;
}

/**
 * Sets up the text recognition as the formats need it. Returns false after telling \p err why it
 * can't be done.
 */
bool setUpOcr(const ProcessingOptions& project, ExportOptions* options, QTextStream& err) {
  if (!options->formats.needsTextRecognition(options->pdf.textLayer)) {
    return true;
  }
  if (!checkOcrLanguages(project.ocr.languages, err)) {
    return false;
  }
  QString error;
  switch (options->setUpOcr(project.ocr.languages, project.ocr.pageLayout, &error)) {
    case ExportOptions::OcrSetup::DONE:
      return true;
    case ExportOptions::OcrSetup::NO_LANGUAGE:
      err << noOcrLanguageMessage() << Qt::endl;
      return false;
    case ExportOptions::OcrSetup::NOT_GATHERED:
      err << CommandLineRun::tr(
          "The files of the selected languages are in different folders, and they could not be "
          "copied into one folder, which text recognition needs.")
          << ' ' << error << Qt::endl;
      return false;
  }
  return false;
}

/** Creates \p formats from the output files, with the project's settings. */
CommandLineRun::ExitCode exportFiles(const ExportPaths& paths,
                                     const ProcessingOptions::Formats& formats,
                                     const ProjectSession& session,
                                     const std::set<PageId>* selectedPages,
                                     QTextStream& out,
                                     QTextStream& err,
                                     const std::atomic<bool>& cancel,
                                     QTextStream* progressJson) {
  // Ctrl+C during the last page of processing: that page was still output, but no export is wanted.
  if (cancel) {
    err << CommandLineRun::tr("Canceled. Nothing was exported.") << Qt::endl;
    return CommandLineRun::CANCELLED;
  }

  std::vector<ExportPage> pages = session.stages->pdfExportPages(*session.pages, session.outFileNameGen);
  if (selectedPages) {
    pages.erase(std::remove_if(pages.begin(), pages.end(),
                               [selectedPages](const ExportPage& page) {
                                 return !isPageInSelection(page.pageId(), selectedPages);
                               }),
                pages.end());
  }
  // Not expected after all pages were output, but the export would lack them or show an older state.
  bool complete = true;
  for (const ExportPage& page : pages) {
    if ((page.kind() == ExportPage::MISSING) || page.isOutdated()) {
      err << CommandLineRun::tr("%1: The output file is missing or outdated.").arg(pageName(page.pageId())) << Qt::endl;
      complete = false;
    }
  }
  if (!complete) {
    return CommandLineRun::EXPORT_FAILED;
  }

  const ProcessingOptions& project = *session.stages->processingOptions();
  ExportOptions options = ExportOptions::fromProject(project);
  options.formats = formats;
  options.threadCount = ExportJob::defaultThreadCount();
  if (!setUpOcr(project, &options, err)) {
    return CommandLineRun::EXPORT_FAILED;
  }

  ExportJob job(std::move(pages), paths, options);
  job.setCancelFlag(&cancel);
  // run() emits it in this thread, so the lambda is called directly.
  QObject::connect(&job, &ExportJob::progress, [&](const int pagesDone, const int pagesTotal) {
    out << CommandLineRun::tr("Export: %1 of %2").arg(pagesDone).arg(pagesTotal) << Qt::endl;
    if (progressJson) {
      QJsonObject exportObject;
      exportObject["done"] = pagesDone;
      exportObject["total"] = pagesTotal;
      writeProgressLine(*progressJson, QStringLiteral("export"), exportObject);
    }
    if (cancel) {
      job.cancel();
    }
  });
  job.run();

  if (job.succeeded()) {
    out << CommandLineRun::tr("Created: %1").arg(describeOutputs(paths, formats)) << Qt::endl;
    return CommandLineRun::SUCCESS;
  }
  if (job.wasCancelled()) {
    err << CommandLineRun::tr("Canceled. Nothing was exported.") << Qt::endl;
    return CommandLineRun::CANCELLED;
  }
  err << CommandLineRun::tr("The export failed.") << Qt::endl;
  for (const QString& error : job.errors()) {
    err << "  " << error << Qt::endl;
  }
  return CommandLineRun::EXPORT_FAILED;
}

/** The filter index the run stops at for \p step. */
int filterIndexForLastStep(const StageSequence& stages, CommandLineRun::Options::LastStep step) {
  switch (step) {
    case CommandLineRun::Options::FIX_ORIENTATION:
      return stages.fixOrientationFilterIdx();
    case CommandLineRun::Options::SPLIT_PAGES:
      return stages.pageSplitFilterIdx();
    case CommandLineRun::Options::DESKEW:
      return stages.deskewFilterIdx();
    case CommandLineRun::Options::SELECT_CONTENT:
      return stages.selectContentFilterIdx();
    case CommandLineRun::Options::MARGINS:
      return stages.pageLayoutFilterIdx();
    case CommandLineRun::Options::OUTPUT:
    case CommandLineRun::Options::EXPORT:
      return stages.outputFilterIdx();
  }
  return stages.outputFilterIdx();
}

/** The name of the step a filter index stands for, or an empty string. */
QString stepNameForFilterIndex(const StageSequence& stages, const int filterIdx) {
  for (int step = 0; step <= CommandLineRun::Options::EXPORT; ++step) {
    if (filterIndexForLastStep(stages, static_cast<CommandLineRun::Options::LastStep>(step)) == filterIdx) {
      return CommandLineRun::Options::stepName(static_cast<CommandLineRun::Options::LastStep>(step));
    }
  }
  return QString();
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

/** Checks that --report-file, if given, can be written at the end of the run. */
bool validateReportFile(const CommandLineRun::Options& options, QTextStream& err) {
  // REVIEW-NOTE (2026-11): a usage error or an unusable project returns before the report is written
  // -> exit codes 1 and 2 have no report. Not fixed because the spec leaves this open; a report with
  // only "run" would give scripts one artifact for every exit.
  // The folder of the report file must exist; the tool writes the report into it at the end, so
  // that it must be possible is checked now, before a long run.
  if (!options.reportFile) {
    return true;
  }
  if (options.reportFile->trimmed().isEmpty()) {
    err << CommandLineRun::tr("The report file could not be written: %1").arg(nativePath(*options.reportFile))
        << Qt::endl;
    return false;
  }
  const QString reason = path_names::invalidNewPathReason(*options.reportFile);
  if (!reason.isEmpty()) {
    err << reason << Qt::endl;
    return false;
  }
  const QFileInfo report(*options.reportFile);
  if (!report.absoluteDir().exists()) {
    err << CommandLineRun::tr("The folder of the report file doesn't exist: %1").arg(nativePath(report.absolutePath()))
        << Qt::endl;
    return false;
  }
  if (!path_names::canWriteFile(*options.reportFile)) {
    err << CommandLineRun::tr("The report file could not be written: %1").arg(nativePath(*options.reportFile))
        << Qt::endl;
    return false;
  }
  return true;
}

/** Validates folder-mode-only options (--output-folder, --profile, --dpi) and --dpi/--dpi-fix exclusion. */
bool validateFolderModeOnlyOptions(const CommandLineRun::Options& options, QTextStream& err) {
  if (options.dpi && options.dpiFix) {
    err << CommandLineRun::tr("The options --dpi and --dpi-fix exclude each other.") << Qt::endl;
    return false;
  }
  if (!options.inputFolder.isEmpty()) {
    return true;
  }
  // The project of a file: its values are its own; the options of the creation don't apply,
  // except --output-folder with --no-save to direct dry-run output into a separate folder,
  // and --dpi-fix to repair missing or doubtful DPIs.
  if (options.outputFolder && options.saveProject) {
    err << CommandLineRun::tr("The option --output-folder is only for the folder mode, which creates the project.")
        << Qt::endl;
    return false;
  }
  if (!options.profile.isEmpty()) {
    err << CommandLineRun::tr("The option --profile is only for the folder mode; the project knows its start values.")
        << Qt::endl;
    return false;
  }
  if (options.dpi) {
    err << CommandLineRun::tr("The option --dpi is only for the folder mode; the project knows the DPI of its images.")
        << Qt::endl;
    return false;
  }
  return true;
}

/** Validates --color-detect-* overrides (requires --color-mode-detect and finite in-range values). */
bool validateColorDetectOptions(const CommandLineRun::Options& options, QTextStream& err) {
  const bool hasOverrides = options.colorDetectMinColor.has_value() || options.colorDetectUsePictureZones.has_value()
                            || options.colorDetectMinPicture.has_value();
  if (!hasOverrides) {
    return true;
  }
  if (!options.colorModeDetect) {
    err << CommandLineRun::tr("--color-detect-* options require --color-mode-detect.") << Qt::endl;
    return false;
  }
  if (options.colorDetectMinColor
      && (!std::isfinite(*options.colorDetectMinColor) || (*options.colorDetectMinColor < 0.0)
          || (*options.colorDetectMinColor > 1.0))) {
    err << CommandLineRun::tr("Invalid --color-detect-min-color value: must be a finite number in [0.0, 1.0].")
        << Qt::endl;
    return false;
  }
  if (options.colorDetectMinPicture
      && (!std::isfinite(*options.colorDetectMinPicture) || (*options.colorDetectMinPicture < 0.01)
          || (*options.colorDetectMinPicture > 0.95))) {
    err << CommandLineRun::tr("Invalid --color-detect-min-picture value: must be a finite number in [0.01, 0.95].")
        << Qt::endl;
    return false;
  }
  return true;
}

/** Validates --color-mode-detect and --orientation-detect options. */
bool validateDetectionOptions(const CommandLineRun::Options& options, QTextStream& err) {
  if (!validateColorDetectOptions(options, err)) {
    return false;
  }
  // --color-mode-detect runs from the Margins step on, the geometry only exists there.
  if (options.colorModeDetect) {
    if (options.lastStep < CommandLineRun::Options::MARGINS) {
      err << CommandLineRun::tr("The option --color-mode-detect needs --last-step margins or later.") << Qt::endl;
      return false;
    }
    if (options.firstStep && (*options.firstStep == CommandLineRun::Options::OUTPUT)) {
      err << CommandLineRun::tr("--color-mode-detect cannot be combined with --first-step=output.") << Qt::endl;
      return false;
    }
  }
  // --orientation-detect runs before the first step (fix-orientation).
  if (!options.orientationDetect.isEmpty()) {
    if (options.firstStep && (*options.firstStep != CommandLineRun::Options::FIX_ORIENTATION)) {
      err << CommandLineRun::tr("--orientation-detect cannot be combined with --first-step after fix-orientation.")
          << Qt::endl;
      return false;
    }
    if (options.orientationDetect != QStringLiteral("pages") && options.orientationDetect != QStringLiteral("book")) {
      err << CommandLineRun::tr("Unknown method after --orientation-detect: %1. The methods are: pages and book.")
                 .arg(options.orientationDetect)
          << Qt::endl;
      return false;
    }
  }
  return true;
}

/** Validates --first-step, --last-step, --no-save, and export option combinations. */
bool validateStepAndSaveOptions(const CommandLineRun::Options& options, const bool folderMode, QTextStream& err) {
  // The export options lead the run to the export; an explicit earlier last step contradicts them.
  if ((options.exportDir || options.exportName || options.formats)
      && (options.lastStep != CommandLineRun::Options::EXPORT)) {
    err << CommandLineRun::tr(
        "The options --export-folder, --export-name and --export-formats need --last-step export.")
        << Qt::endl;
    return false;
  }
  if (!options.saveProject) {
    if (options.lastStep == CommandLineRun::Options::EXPORT) {
      err << CommandLineRun::tr("The option --no-save can't be used with --last-step export.") << Qt::endl;
      return false;
    }
    if ((options.lastStep == CommandLineRun::Options::OUTPUT) && !options.outputFolder) {
      err << CommandLineRun::tr(
          "With --no-save, the output step needs --output-folder, or stop earlier with --last-step margins.")
          << Qt::endl;
      return false;
    }
  }
  if (options.firstStep) {
    if (folderMode) {
      err << CommandLineRun::tr("The option --first-step is only for existing projects.") << Qt::endl;
      return false;
    }
    if (*options.firstStep == CommandLineRun::Options::EXPORT) {
      err << CommandLineRun::tr("The option --first-step must be a processing step (fix-orientation through output).")
          << Qt::endl;
      return false;
    }
    if (*options.firstStep > options.lastStep) {
      err << CommandLineRun::tr("The step after --first-step can't be later than --last-step.") << Qt::endl;
      return false;
    }
  }
  return true;
}

bool validateSaveAsTarget(const std::optional<QString>& saveAs, const bool saveProject, QTextStream& err) {
  if (!saveAs) {
    return true;
  }
  if (!saveProject) {
    err << CommandLineRun::tr("The options --save-as and --no-save exclude each other.") << Qt::endl;
    return false;
  }
  if (saveAs->trimmed().isEmpty()) {
    err << CommandLineRun::tr("The file after --save-as is empty.") << Qt::endl;
    return false;
  }
  if (!saveAs->endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    err << CommandLineRun::tr("The file after --save-as must end with .ScanTailor: %1").arg(*saveAs) << Qt::endl;
    return false;
  }
  const QString reason = path_names::invalidNewPathReason(*saveAs);
  if (!reason.isEmpty()) {
    err << reason << Qt::endl;
    return false;
  }
  return true;
}

/** Validates --save-as in project mode (rejected in folder mode, with --no-save, or without .ScanTailor). */
bool validateSaveAsOption(const CommandLineRun::Options& options, const bool folderMode, QTextStream& err) {
  if (!options.saveAs) {
    return true;
  }
  if (folderMode) {
    err << CommandLineRun::tr("The option --save-as is only for project mode; use --project-file in folder mode.")
        << Qt::endl;
    return false;
  }
  return validateSaveAsTarget(options.saveAs, options.saveProject, err);
}

/** Validates project-structure mutation options (--insert-image, --insert-before, --insert-after, --remove-pages). */
bool validateStructureOptions(const CommandLineRun::Options& options, const bool folderMode, QTextStream& err) {
  const bool hasInsert = !options.insertImages.isEmpty();
  if (folderMode) {
    if (hasInsert) {
      err << CommandLineRun::tr("The option --insert-image is only for existing projects.") << Qt::endl;
      return false;
    }
    if (options.insertBefore) {
      err << CommandLineRun::tr("The option --insert-before is only for existing projects.") << Qt::endl;
      return false;
    }
    if (options.insertAfter) {
      err << CommandLineRun::tr("The option --insert-after is only for existing projects.") << Qt::endl;
      return false;
    }
    if (options.removePages) {
      err << CommandLineRun::tr("The option --remove-pages is only for existing projects.") << Qt::endl;
      return false;
    }
    return true;
  }

  for (const QString& path : options.insertImages) {
    if (path.trimmed().isEmpty()) {
      err << CommandLineRun::tr("The option --insert-image needs a value.") << Qt::endl;
      return false;
    }
  }
  if (options.insertBefore && options.insertAfter) {
    err << CommandLineRun::tr("The options --insert-before and --insert-after exclude each other.") << Qt::endl;
    return false;
  }
  if (options.insertBefore) {
    if (options.insertBefore->trimmed().isEmpty()) {
      err << CommandLineRun::tr("The option --insert-before needs a value.") << Qt::endl;
      return false;
    }
    if (!hasInsert) {
      err << CommandLineRun::tr("The option --insert-before requires --insert-image.") << Qt::endl;
      return false;
    }
  }
  if (options.insertAfter) {
    if (options.insertAfter->trimmed().isEmpty()) {
      err << CommandLineRun::tr("The option --insert-after needs a value.") << Qt::endl;
      return false;
    }
    if (!hasInsert) {
      err << CommandLineRun::tr("The option --insert-after requires --insert-image.") << Qt::endl;
      return false;
    }
  }
  if (options.removePages) {
    QString specError;
    if (!CommandLineRun::validatePageSpec(*options.removePages, &specError)) {
      err << specError << Qt::endl;
      return false;
    }
  }
  return true;
}

/** Validates all command-line options before opening or creating a project. */
bool validateRunOptions(const CommandLineRun::Options& options, QTextStream& err) {
  if (!validateReportFile(options, err) || !validateFolderModeOnlyOptions(options, err)) {
    return false;
  }
  if (!validateDetectionOptions(options, err)) {
    return false;
  }
  const bool folderMode = !options.inputFolder.isEmpty();
  if (!validateSaveAsOption(options, folderMode, err) || !validateStructureOptions(options, folderMode, err)) {
    return false;
  }
  // --threads: the budget of this run; the setting of the program stays as it is.
  if (options.threads && (*options.threads < 1)) {
    err << CommandLineRun::tr("The number of threads after --threads is too small; it must be at least 1.") << Qt::endl;
    return false;
  }
  if (options.pages) {
    QString specError;
    if (!CommandLineRun::validatePageSpec(*options.pages, &specError)) {
      err << specError << Qt::endl;
      return false;
    }
  }
  return validateStepAndSaveOptions(options, folderMode, err);
}

/** Applies --output-folder in --no-save project mode, validating and creating the folder if needed. */
bool applyDryRunOutputFolder(const CommandLineRun::Options& options, ProjectSession& session, QTextStream& err) {
  if (options.saveProject || !options.outputFolder) {
    return true;
  }
  const QString probeOutDir = QFileInfo(*options.outputFolder).absoluteFilePath();
  const QString reason = path_names::invalidNewPathReason(probeOutDir);
  if (!reason.isEmpty()) {
    err << reason << Qt::endl;
    return false;
  }
  if (isSameFolder(probeOutDir, session.outFileNameGen.outDir())) {
    err << CommandLineRun::tr("With --no-save, --output-folder must differ from the project's output folder.")
        << Qt::endl;
    return false;
  }
  if ((options.lastStep >= CommandLineRun::Options::OUTPUT) && !QDir(probeOutDir).mkpath(probeOutDir)) {
    err << CommandLineRun::tr("Unable to create the output folder: %1").arg(nativePath(probeOutDir)) << Qt::endl;
    return false;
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
  const ProjectReader::FileResult read = ProjectReader::readFile(sourceProjectFile);
  if (read.error != ProjectReader::FileError::NONE) {
    err << nativePath(sourceProjectFile) << ": " << ProjectReader::errorMessage(read.error) << Qt::endl;
    return std::nullopt;
  }
  if (options.saveProject) {
    const QFileInfo targetInfo(targetProjectFile);
    if (!targetInfo.absoluteDir().exists()) {
      err << CommandLineRun::tr("The folder of the project file doesn't exist: %1")
                 .arg(nativePath(targetInfo.absoluteDir().absolutePath()))
          << Qt::endl;
      return std::nullopt;
    }
    if (!path_names::canWriteFile(targetProjectFile)) {
      err << projectNotSavableMessage(targetProjectFile) << Qt::endl;
      return std::nullopt;
    }
  }
  const ProjectSession::LoadMode loadMode
      = options.saveProject ? ProjectSession::LoadMode::Normal : ProjectSession::LoadMode::WithoutSideEffects;
  std::optional<ProjectSession> session
      = loadExistingProject(*read.reader, err, loadMode, &options, editDoc, &out, fixedFiles, errorExit);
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
    err << CommandLineRun::tr("The output folder can't be written to: %1").arg(nativePath(outDir)) << Qt::endl;
    return false;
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
    err << parseError << Qt::endl;
    return false;
  }
  if (options.formats && parsed.project && parsed.project->exportFormats) {
    err << CommandLineRun::tr("Cannot combine --export-formats with project.exportFormats in --apply.") << Qt::endl;
    return false;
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
    err << applyError << Qt::endl;
    return false;
  }
  if (!applyReport->defaultsShadowedPages.empty()) {
    err << CommandLineRun::tr(
        "Warning: defaults in --apply did not affect %n page(s) that already have their own settings.", nullptr,
        static_cast<int>(applyReport->defaultsShadowedPages.size()))
        << Qt::endl;
  }
  return true;
}

/** Resolves export formats/paths and verifies OCR languages and overwrite safety; nullopt on success. */
std::optional<CommandLineRun::ExitCode> prepareRunExport(const CommandLineRun::Options& options,
                                                         const QString& projectFile,
                                                         const QString& exportBase,
                                                         const ProjectSession& session,
                                                         QTextStream& out,
                                                         QTextStream& err,
                                                         ProcessingOptions::Formats* formats,
                                                         ExportPaths* exportPaths) {
  if (!options.formats) {
    // REVIEW-NOTE (2026-11): a project saved by 1.0.9 or 1.0.10 has no <processing-options> and no <default-params>,
    // one saved by 1.0.11 or 1.0.12 no <formats> -> the built-in defaults fill them in here, the default profile in
    // the app, so here only PDF is exported. Not fixed because no such projects are in use.
    *formats = session.stages->processingOptions()->formats;
    if (!formats->any()) {
      err << CommandLineRun::tr(
          "The project has no format ticked. Tick one in ScanTailor OCR, in the Export step, or name them "
          "with --export-formats.")
          << Qt::endl;
      return CommandLineRun::PROJECT_UNUSABLE;
    }
  }
  *exportPaths = ExportPaths::fromBase(exportBase);
  if (exportReplacesProjectFile(*exportPaths, *formats, projectFile, *session.pages, err)) {
    return CommandLineRun::USAGE_ERROR;
  }
  // The languages text recognition needs are known from the project; setting it up, which may
  // copy language files, waits for the export.
  const ProcessingOptions& project = *session.stages->processingOptions();
  if (formats->needsTextRecognition(project.pdf.textLayer) && !checkOcrLanguages(project.ocr.languages, err)) {
    return CommandLineRun::PROJECT_UNUSABLE;
  }
  // Before the processing, which may take long: a wrong name is noticed right away.
  out << CommandLineRun::tr("The export will create: %1").arg(describeOutputs(*exportPaths, *formats)) << Qt::endl;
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
    err << specError << Qt::endl;
    return false;
  }
  *selectedPages = storage;
  return true;
}

QString normalizedPathKey(const QString& path) {
  const QString cleaned = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
  return cleaned.toLower();
#else
  return cleaned;
#endif
}

/** Removes output TIFF files for \p pages across all output subdirectories, mirroring MainWindow::eraseOutputFiles. */
void eraseOutputFilesForPages(const ProjectSession& session, const std::set<PageId>& pages) {
  if (pages.empty()) {
    return;
  }
  const QStringList dirs(output::Utils::outputFileDirs(session.outFileNameGen.outDir()));
  std::vector<PageId::SubPage> eraseVariations;
  eraseVariations.reserve(3);

  for (const PageId& pageId : pages) {
    eraseVariations.clear();
    switch (pageId.subPage()) {
      case PageId::SINGLE_PAGE:
        eraseVariations.push_back(PageId::SINGLE_PAGE);
        eraseVariations.push_back(PageId::LEFT_PAGE);
        eraseVariations.push_back(PageId::RIGHT_PAGE);
        break;
      case PageId::LEFT_PAGE:
        eraseVariations.push_back(PageId::SINGLE_PAGE);
        eraseVariations.push_back(PageId::LEFT_PAGE);
        break;
      case PageId::RIGHT_PAGE:
        eraseVariations.push_back(PageId::SINGLE_PAGE);
        eraseVariations.push_back(PageId::RIGHT_PAGE);
        break;
    }
    for (const PageId::SubPage subpage : eraseVariations) {
      session.outFileNameGen.removeFiles(PageId(pageId.imageId(), subpage), dirs);
    }
  }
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
      err << CommandLineRun::tr("Image index out of range in insert anchor: %1 (project has %2 image(s)).")
                 .arg(trimmed)
                 .arg(count)
          << Qt::endl;
      return false;
    }
    *anchorOut = images.pageAt(static_cast<size_t>(idx - 1)).imageId();
    return true;
  }

  const bool hasSep = trimmed.contains(QLatin1Char('/')) || trimmed.contains(QLatin1Char('\\'));
  const QString cleanedPattern = hasSep ? QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath()) : trimmed;
  std::vector<ImageId> matches;
  for (const PageInfo& page : images) {
    const QFileInfo info(page.imageId().filePath());
    const QString candidate = hasSep ? QDir::cleanPath(info.absoluteFilePath()) : info.fileName();
    if (page_spec::pathsEqualForMatch(candidate, cleanedPattern)) {
      matches.push_back(page.imageId());
    }
  }
  if (matches.empty()) {
    err << CommandLineRun::tr("No image in the project matches \"%1\".").arg(trimmed) << Qt::endl;
    return false;
  }
  if (matches.size() > 1) {
    err << CommandLineRun::tr(
               "Multiple images in the project match \"%1\" (%2 matches); use a 1-based index or full path.")
               .arg(trimmed)
               .arg(matches.size())
        << Qt::endl;
    return false;
  }
  *anchorOut = matches.front();
  return true;
}

/** Checks for duplicate image paths and loads metadata for --insert-image files. */
std::optional<CommandLineRun::ExitCode> loadInsertImages(const CommandLineRun::Options& options,
                                                         const ProjectPages& pages,
                                                         std::vector<ImageFileInfo>* newFiles,
                                                         QTextStream& err) {
  QSet<QString> existingPaths;
  for (const PageInfo& page : pages.toPageSequence(IMAGE_VIEW)) {
    existingPaths.insert(normalizedPathKey(page.imageId().filePath()));
  }
  QSet<QString> seenInsertPaths;
  std::vector<QFileInfo> filesToLoad;
  filesToLoad.reserve(static_cast<size_t>(options.insertImages.size()));
  for (const QString& rawPath : options.insertImages) {
    const QFileInfo fileInfo(QFileInfo(rawPath).absoluteFilePath());
    const QString key = normalizedPathKey(fileInfo.absoluteFilePath());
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

/** Inserts loaded image files (expanding multi-page TIFFs) into \p session and registers disambiguator entries. */
void insertImagesIntoSession(const std::vector<ImageFileInfo>& newFiles,
                             const BeforeOrAfter beforeOrAfter,
                             ImageId anchor,
                             ProjectSession& session) {
  for (const ImageFileInfo& file : newFiles) {
    const QString absPath = file.fileInfo().absoluteFilePath();
    const int numImages = static_cast<int>(file.imageInfo().size());
    session.outFileNameGen.disambiguator()->registerFile(absPath);
    for (int imageNum = 0; imageNum < numImages; ++imageNum) {
      const ImageMetadata& metadata = file.imageInfo()[static_cast<size_t>(imageNum)];
      const int numSubPages = ProjectPages::adviseNumberOfLogicalPages(metadata, OrthogonalRotation());
      const ImageId imageId(ImageId::ofImageInFile(absPath, numImages, imageNum));
      const ImageInfo imageInfo(imageId, metadata, numSubPages, false, false);
      const std::vector<PageInfo> inserted = session.pages->insertImage(imageInfo, beforeOrAfter, anchor, PAGE_VIEW);
      if ((beforeOrAfter == AFTER) && !inserted.empty()) {
        anchor = inserted.back().imageId();
      }
    }
  }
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
    session.pages->removePages(pagesToRemove);
    session.stages->pageLayoutFilter()->settings()->removePagesMissingFrom(session.pages->toPageSequence(PAGE_VIEW));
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

    insertImagesIntoSession(newFiles, beforeOrAfter, anchor, session);
  }

  if (session.pages->numImages() == 0) {
    err << CommandLineRun::tr("The project has no pages left.") << Qt::endl;
    return CommandLineRun::PROJECT_UNUSABLE;
  }

  *removedPagesOut = std::move(pagesToRemove);
  return std::nullopt;
}

/** Writes pass-start (when entering a new pass) and page progress JSON lines for stage processing. */
void emitStageProgressJson(const StageSequence& stages,
                           const OutputFileNameGenerator& outFileNameGen,
                           const StageSequence::PageProgress& p,
                           int& lastProgressPassFilterIdx,
                           QTextStream& progressJson) {
  const QString step = stepNameForFilterIndex(stages, p.lastFilterIdx);
  if (p.lastFilterIdx != lastProgressPassFilterIdx) {
    lastProgressPassFilterIdx = p.lastFilterIdx;
    QJsonObject passStart;
    passStart["step"] = step;
    passStart["total"] = p.total;
    writeProgressLine(progressJson, QStringLiteral("pass-start"), passStart);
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

/** Builds the StageSequence progress callback that writes stdout progress and optional JSON lines. */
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
      emitStageProgressJson(stages, outFileNameGen, p, *lastProgressPassFilterIdx, *progressJson);
    }
    return !cancel;
  };
}

/** Emits one page progress JSON line for orientation detection. */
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
    QJsonObject passStart;
    passStart["step"] = QStringLiteral("orientation-detect");
    passStart["total"] = total;
    writeProgressLine(*progressJson, QStringLiteral("pass-start"), passStart);
  }
  int orientationDone = 0;
  const fix_orientation::OrientationDetection::Result result = fix_orientation::OrientationDetection::run(
      session.stages->fixOrientationFilter()->settings(), pages, selection, bookRule, NullTaskStatus(),
      [&cancel](const int) { return !cancel; },
      [&](const PageInfo& page, const fix_orientation::OrientationDetection::PageResult& pr) {
        detectedOrientations->emplace_back(page.imageId(), pr);
        if (progressJson) {
          ++orientationDone;
          emitOrientationProgressJson(page, pr, orientationDone, total, *progressJson);
        }
      });

  // Summary on stdout, shared with the app.
  out << fix_orientation::OrientationDetection::summary(result, selection, bookRule, [](const PageId& pageId) {
    return pageName(pageId);
  }) << Qt::endl;
  return result.cancelled;
}

/** Emits one page progress JSON line for color mode detection. */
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

/** Formats the human-readable summary for --color-mode-detect. */
QString formatColorModeSummary(const output::ColorModeDetection::Result& result) {
  QString summary
      = CommandLineRun::tr("Color mode detected for %n page(s): %1 black and white, %2 color / grayscale, %3 mixed.",
                           nullptr, result.blackAndWhite + result.colorGrayscale + result.mixed)
            .arg(result.blackAndWhite)
            .arg(result.colorGrayscale)
            .arg(result.mixed);
  if (result.skipped > 0) {
    summary += "\n\n"
               + CommandLineRun::tr("%n page(s) skipped because the steps before the detection have no result yet.",
                                    nullptr, result.skipped);
  }
  if (result.failed > 0) {
    summary += "\n\n" + CommandLineRun::tr("%n page(s) could not be loaded.", nullptr, result.failed);
  }
  if (result.cancelled) {
    summary += "\n\n" + CommandLineRun::tr("The detection was canceled.");
  }
  return summary;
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
  const std::shared_ptr<CompositeCacheDrivenTask> geometryTask(
      stages.createCacheDrivenTask(stages.outputFilterIdx(), session.outFileNameGen));
  const NullTaskStatus status;
  const int total = static_cast<int>(pages.size());
  if (progressJson) {
    QJsonObject passStart;
    passStart["step"] = QStringLiteral("color-mode-detect");
    passStart["total"] = total;
    writeProgressLine(*progressJson, QStringLiteral("pass-start"), passStart);
  }
  int colorModeDone = 0;
  const output::ColorModeDetection::Result result = output::ColorModeDetection::run(
      stages.outputFilter(), pages, geometryTask, detectOpts, status, [&cancel](const int) { return !cancel; },
      [&](const PageInfo& page, const output::ColorModeDetection::PageResult& pr) {
        if (!progressJson) {
          return;
        }
        ++colorModeDone;
        emitColorModeProgressJson(page, pr, colorModeDone, total, *progressJson);
      });
  *detectedPages = result.detected;
  *detectionCancelled = result.cancelled;
  out << formatColorModeSummary(result) << Qt::endl;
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

/** Validates PreviewOptions and resolves the target preview directory. */
bool validatePreviewOptions(const CommandLineRun::PreviewOptions& options, QString* previewDir, QTextStream& err) {
  if (options.previewFolder.trimmed().isEmpty()) {
    err << CommandLineRun::tr("The folder after --render-preview is empty.") << Qt::endl;
    return false;
  }
  *previewDir = QFileInfo(options.previewFolder).absoluteFilePath();
  const QString pathReason = path_names::invalidNewPathReason(*previewDir);
  if (!pathReason.isEmpty()) {
    err << pathReason << Qt::endl;
    return false;
  }
  if (options.maxSize < 64) {
    err << CommandLineRun::tr("The size after --preview-size must be at least 64 pixels.") << Qt::endl;
    return false;
  }
  return true;
}

QString previewSideSuffix(const PageId::SubPage subPage) {
  if (subPage == PageId::LEFT_PAGE) {
    return QStringLiteral("_L");
  }
  if (subPage == PageId::RIGHT_PAGE) {
    return QStringLiteral("_R");
  }
  return QString();
}

/** Renders and saves one preview image, returning its manifest entry or nullopt on failure. */
std::optional<QJsonObject> renderSinglePreviewPage(const ProjectSession& session,
                                                   const PageInfo& page,
                                                   const int pageIndex,
                                                   const QString& previewDir,
                                                   const CommandLineRun::PreviewOptions& options,
                                                   const PreviewRenderer::Options& renderOpts,
                                                   QTextStream& err) {
  const PreviewRenderer::Result res = PreviewRenderer::render(session, page, renderOpts);
  if (!res.ok()) {
    err << pageName(page.id()) << ": " << res.error << Qt::endl;
    return std::nullopt;
  }
  const QString stem = QFileInfo(page.imageId().filePath()).completeBaseName();
  const QString sideSuffix = previewSideSuffix(page.id().subPage());
  const QString stepStr = PreviewRenderer::stepName(res.renderedStep);
  const QString fileName
      = QStringLiteral("%1_%2%3_%4.png").arg(pageIndex, 4, 10, QLatin1Char('0')).arg(stem, sideSuffix, stepStr);
  const QString previewPath = QDir(previewDir).filePath(fileName);
  if (!res.image.save(previewPath, "PNG")) {
    err << CommandLineRun::tr("Unable to write preview image: %1").arg(nativePath(previewPath)) << Qt::endl;
    return std::nullopt;
  }
  QJsonObject entry = pageIdentity(page);
  entry["pageIndex"] = pageIndex;
  entry["step"] = stepStr;
  entry["overlay"] = options.overlay && (res.renderedStep != PreviewRenderer::FIX_ORIENTATION)
                     && (res.renderedStep != PreviewRenderer::OUTPUT);
  entry["width"] = res.image.width();
  entry["height"] = res.image.height();
  entry["previewFile"] = nativePath(previewPath);
  return entry;
}

/** Validates ContactSheetOptions and resolves the target output file path. */
bool validateContactSheetOptions(const CommandLineRun::ContactSheetOptions& options,
                                 QString* outFilePath,
                                 QTextStream& err) {
  if (options.outputFile.trimmed().isEmpty()) {
    err << CommandLineRun::tr("The file after --render-contact-sheet is empty.") << Qt::endl;
    return false;
  }
  *outFilePath = QFileInfo(options.outputFile).absoluteFilePath();
  const QString pathReason = path_names::invalidNewPathReason(*outFilePath);
  if (!pathReason.isEmpty()) {
    err << pathReason << Qt::endl;
    return false;
  }
  if (options.columns < 1) {
    err << CommandLineRun::tr("The column count after --contact-cols must be at least 1.") << Qt::endl;
    return false;
  }
  if (options.tileSize < 64) {
    err << CommandLineRun::tr("The tile size after --preview-size must be at least 64 pixels.") << Qt::endl;
    return false;
  }
  return true;
}

/** Validates RelinkOptions before accessing the project file. */
bool validateRelinkOptions(const CommandLineRun::RelinkOptions& options, QTextStream& err) {
  if (options.projectFile.trimmed().isEmpty()) {
    err << CommandLineRun::tr("The project file path is empty.") << Qt::endl;
    return false;
  }
  if (!options.projectFile.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    err << CommandLineRun::tr("The project file must end with .ScanTailor: %1").arg(options.projectFile) << Qt::endl;
    return false;
  }
  if (!validateSaveAsTarget(options.saveAs, options.saveProject, err)) {
    return false;
  }
  if (options.outputFolder) {
    if (options.outputFolder->trimmed().isEmpty()) {
      err << CommandLineRun::tr("The folder after --output-folder is empty.") << Qt::endl;
      return false;
    }
    const QString absOut = QFileInfo(*options.outputFolder).absoluteFilePath();
    const QFileInfo outInfo(absOut);
    if (outInfo.exists() && !outInfo.isDir()) {
      err << CommandLineRun::tr("The output folder can't be written to: %1").arg(nativePath(absOut)) << Qt::endl;
      return false;
    }
    const QString reason = path_names::invalidNewPathReason(absOut);
    if (!reason.isEmpty()) {
      err << reason << Qt::endl;
      return false;
    }
  }
  for (const auto& [oldPrefix, newPrefix] : options.prefixMappings) {
    if (oldPrefix.trimmed().isEmpty() || newPrefix.trimmed().isEmpty()) {
      err << CommandLineRun::tr("Relink prefix mappings must have non-empty old and new paths.") << Qt::endl;
      return false;
    }
    if (RelinkablePath::normalize(oldPrefix).isEmpty() || RelinkablePath::normalize(newPrefix).isEmpty()
        || !QDir::isAbsolutePath(newPrefix)) {
      err << CommandLineRun::tr("Invalid path in --relink-prefix mapping: %1=%2").arg(oldPrefix, newPrefix) << Qt::endl;
      return false;
    }
  }
  return true;
}

}  // namespace

bool CommandLineRun::parseFormats(const QString& list, ProcessingOptions::Formats* formats) {
  ProcessingOptions::Formats parsed;
  parsed.pdf = false;
  static const QRegularExpression separator(QStringLiteral("[,+]"));
  for (const QString& name : list.split(separator)) {
    const QString format = name.trimmed().toLower();
    if (format == QLatin1String("pdf")) {
      parsed.pdf = true;
    } else if (format == QLatin1String("txt")) {
      parsed.txt = true;
    } else if (format == QLatin1String("hocr")) {
      parsed.hocr = true;
    } else if (format == QLatin1String("alto")) {
      parsed.alto = true;
    } else {
      return false;
    }
  }
  *formats = parsed;
  return true;
}

bool CommandLineRun::validatePageSpec(const QString& spec, QString* error) {
  return page_spec::validate(spec, error);
}

bool CommandLineRun::resolvePageSpec(const QString& spec,
                                     const PageSequence& pages,
                                     std::set<PageId>* selected,
                                     QString* error) {
  return page_spec::resolve(spec, pages, selected, error);
}

QString CommandLineRun::Options::stepName(const LastStep step) {
  switch (step) {
    case FIX_ORIENTATION:
      return QStringLiteral("fix-orientation");
    case SPLIT_PAGES:
      return QStringLiteral("split-pages");
    case DESKEW:
      return QStringLiteral("deskew");
    case SELECT_CONTENT:
      return QStringLiteral("select-content");
    case MARGINS:
      return QStringLiteral("margins");
    case OUTPUT:
      return QStringLiteral("output");
    case EXPORT:
      return QStringLiteral("export");
  }
  return QString();
}

bool CommandLineRun::Options::parseLastStep(const QString& name, LastStep* step) {
  if (name == QLatin1String("fix-orientation")) {
    *step = FIX_ORIENTATION;
  } else if (name == QLatin1String("split-pages")) {
    *step = SPLIT_PAGES;
  } else if (name == QLatin1String("deskew")) {
    *step = DESKEW;
  } else if (name == QLatin1String("select-content")) {
    *step = SELECT_CONTENT;
  } else if (name == QLatin1String("margins")) {
    *step = MARGINS;
  } else if (name == QLatin1String("output")) {
    *step = OUTPUT;
  } else if (name == QLatin1String("export")) {
    *step = EXPORT;
  } else {
    return false;
  }
  return true;
}

CommandLineRun::ExitCode CommandLineRun::run(const Options& options,
                                             QTextStream& out,
                                             QTextStream& err,
                                             const std::atomic<bool>& cancel,
                                             QTextStream* progressJson) {
  if (!validateRunOptions(options, err)) {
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
  if (!checkExportOptions(options, targetProjectFile, &exportBase, &formats, err)) {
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

  if (projectNeedsRelinking(*session)) {
    err << tr(
        "The output folder or some images of the project are missing, for example because the project was "
        "moved. Open it in ScanTailor OCR, relink it there and save it, then it can be processed here.")
        << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  std::set<PageId> selectedPagesStorage;
  const std::set<PageId>* selectedPages = nullptr;
  if (!resolveRunSelectedPages(options, *session, &selectedPagesStorage, &selectedPages, err)) {
    return USAGE_ERROR;
  }

  if (options.saveProject && (session->outFileNameGen.layoutDirection() != layoutDirBeforeApply)) {
    const Qt::LayoutDirection targetDir = session->outFileNameGen.layoutDirection();
    session->outFileNameGen.setLayoutDirection(layoutDirBeforeApply);
    std::vector<ImageId> images;
    for (const PageInfo& pageInfo : session->pages->toPageSequence(IMAGE_VIEW)) {
      images.push_back(pageInfo.imageId());
    }
    session->outFileNameGen.setLayoutDirectionRenamingFiles(
        targetDir, images, output::Utils::outputFileDirs(session->outFileNameGen.outDir()));
  }

  if (options.saveProject && !removedPages.empty()) {
    eraseOutputFilesForPages(*session, removedPages);
  }

  const StageSequence& stages = *session->stages;
  const QSizeF aggregateBefore = stages.pageLayoutFilter()->settings()->getAggregateHardSizeMM();
  const StageSequence::ProgressCallback progress
      = makeStageProgressCallback(stages, session->outFileNameGen, out, cancel, progressJson);
  const int runLastFilterIdx = filterIndexForLastStep(stages, options.lastStep);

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
  const int runFirstFilterIdx = options.firstStep ? filterIndexForLastStep(stages, *options.firstStep) : 0;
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

CommandLineRun::ExitCode CommandLineRun::profileList(QTextStream& out, QTextStream&, const QString& profileDir) {
  QJsonObject root;
  root["schemaVersion"] = 1;

  // The profile a run without --profile takes, only when it is readable.
  const std::optional<QString> programProfile = programProfileName();
  if (programProfile) {
    root["profile"] = *programProfile;
  }

  QJsonArray profiles;
  // Built-in profiles first.
  for (const BuiltinProfile& builtin : builtinProfiles) {
    if (!builtin.listed) {
      continue;
    }
    QJsonObject entry;
    entry["name"] = QLatin1String(builtin.name);
    entry["source"] = QStringLiteral("built-in");
    profiles.append(entry);
  }

  // File profiles, sorted by name; skip names shadowed by the built-ins and unreadable files.
  const std::unique_ptr<DefaultParamsProfileManager> manager = profileManager(profileDir);
  std::list<QString> fileNames = manager->getProfileList();
  std::vector<QString> sorted(fileNames.begin(), fileNames.end());
  std::sort(sorted.begin(), sorted.end());
  for (const QString& name : sorted) {
    if (isBuiltinProfileName(name) || !manager->readProfile(name)) {
      continue;
    }
    QJsonObject entry;
    entry["name"] = name;
    entry["source"] = QStringLiteral("file");
    profiles.append(entry);
  }
  root["profiles"] = profiles;

  out << QJsonDocument(root).toJson(QJsonDocument::Indented);
  return SUCCESS;
}

CommandLineRun::ExitCode CommandLineRun::projectInfo(const QString& projectFile,
                                                     QTextStream& out,
                                                     QTextStream& err,
                                                     const std::optional<QString>& pagesSpec) {
  std::set<PageId> selectedPages;
  ExitCode earlyExit = SUCCESS;
  const std::optional<ProjectSession> session
      = openReadOnlySession(projectFile, pagesSpec, err, &selectedPages, &earlyExit);
  if (!session) {
    return earlyExit;
  }
  project_info::writeProjectInfo(projectFile, *session, pagesSpec ? &selectedPages : nullptr, out);
  return SUCCESS;
}

CommandLineRun::ExitCode CommandLineRun::renderPreview(const PreviewOptions& options,
                                                       QTextStream& out,
                                                       QTextStream& err) {
  QString previewDir;
  if (!validatePreviewOptions(options, &previewDir, err)) {
    return USAGE_ERROR;
  }
  std::set<PageId> selectedPages;
  ExitCode earlyExit = SUCCESS;
  const std::optional<ProjectSession> session
      = openReadOnlySession(options.projectFile, options.pages, err, &selectedPages, &earlyExit);
  if (!session) {
    return earlyExit;
  }
  if (!QDir().mkpath(previewDir)) {
    err << tr("Unable to create the preview folder: %1").arg(nativePath(previewDir)) << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  PreviewRenderer::Options renderOpts;
  renderOpts.step = options.step;
  renderOpts.maxSize = options.maxSize;
  renderOpts.overlay = options.overlay;

  QJsonArray previews;
  bool anyFailed = false;
  int pageIndex = 0;
  for (const PageInfo& page : session->pages->toPageSequence(PAGE_VIEW)) {
    ++pageIndex;
    if (options.pages && !isPageInSelection(page.id(), &selectedPages)) {
      continue;
    }
    if (const std::optional<QJsonObject> entry
        = renderSinglePreviewPage(*session, page, pageIndex, previewDir, options, renderOpts, err)) {
      previews.append(*entry);
    } else {
      anyFailed = true;
    }
  }

  QJsonObject root;
  root["schemaVersion"] = 1;
  root["projectFile"] = nativePath(options.projectFile);
  root["previewFolder"] = nativePath(previewDir);
  root["previews"] = previews;
  out << QJsonDocument(root).toJson(QJsonDocument::Indented);
  return anyFailed ? PAGES_FAILED : SUCCESS;
}

CommandLineRun::ExitCode CommandLineRun::renderContactSheet(const ContactSheetOptions& options,
                                                            QTextStream& out,
                                                            QTextStream& err) {
  QString outFilePath;
  if (!validateContactSheetOptions(options, &outFilePath, err)) {
    return USAGE_ERROR;
  }
  std::set<PageId> selectedPages;
  ExitCode earlyExit = SUCCESS;
  const std::optional<ProjectSession> session
      = openReadOnlySession(options.projectFile, options.pages, err, &selectedPages, &earlyExit);
  if (!session) {
    return earlyExit;
  }

  std::vector<std::pair<int, PageInfo>> targets;
  int pageIndex = 0;
  for (const PageInfo& page : session->pages->toPageSequence(PAGE_VIEW)) {
    ++pageIndex;
    if (!options.pages || isPageInSelection(page.id(), &selectedPages)) {
      targets.emplace_back(pageIndex, page);
    }
  }

  PreviewRenderer::ContactSheetOptions sheetOpts;
  sheetOpts.step = options.step;
  sheetOpts.columns = options.columns;
  sheetOpts.tileSize = options.tileSize;
  sheetOpts.overlay = options.overlay;

  const PreviewRenderer::ContactSheetResult res = PreviewRenderer::renderContactSheet(*session, targets, sheetOpts);
  if (!res.ok()) {
    err << res.error << Qt::endl;
    return PAGES_FAILED;
  }
  if (!QDir().mkpath(QFileInfo(outFilePath).absolutePath()) || !res.image.save(outFilePath, "PNG")) {
    err << tr("Unable to write contact sheet image: %1").arg(nativePath(outFilePath)) << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  QJsonArray tiles;
  for (size_t i = 0; i < res.tiles.size(); ++i) {
    const auto& t = res.tiles[i];
    QJsonObject entry = pageIdentity(targets[i].second);
    entry["pageIndex"] = t.pageIndex;
    entry["row"] = t.row;
    entry["col"] = t.col;
    entry["step"] = PreviewRenderer::stepName(t.renderedStep);
    entry["width"] = t.width;
    entry["height"] = t.height;
    tiles.append(entry);
  }

  QJsonObject root;
  root["schemaVersion"] = 1;
  root["projectFile"] = nativePath(options.projectFile);
  root["contactSheetFile"] = nativePath(outFilePath);
  root["columns"] = res.columns;
  root["rows"] = res.rows;
  root["width"] = res.image.width();
  root["height"] = res.image.height();
  root["tiles"] = tiles;
  out << QJsonDocument(root).toJson(QJsonDocument::Indented);
  return SUCCESS;
}

CommandLineRun::ExitCode CommandLineRun::relinkProject(const RelinkOptions& options,
                                                       QTextStream& out,
                                                       QTextStream& err) {
  if (!validateRelinkOptions(options, err)) {
    return USAGE_ERROR;
  }

  const QString targetProjectFile = options.saveAs ? QFileInfo(*options.saveAs).absoluteFilePath()
                                                   : QFileInfo(options.projectFile).absoluteFilePath();

  ProjectLock projectLock;
  if (options.saveProject) {
    const QFileInfo targetInfo(targetProjectFile);
    if (!targetInfo.absoluteDir().exists()) {
      err << tr("The folder of the project file doesn't exist: %1")
                 .arg(nativePath(targetInfo.absoluteDir().absolutePath()))
          << Qt::endl;
      return PROJECT_UNUSABLE;
    }
    if (!path_names::canWriteFile(targetProjectFile)) {
      err << projectNotSavableMessage(targetProjectFile) << Qt::endl;
      return PROJECT_UNUSABLE;
    }
    if (options.saveAs || QFileInfo(targetProjectFile).exists()) {
      ProjectLock::LockInfo holder;
      if (!projectLock.acquire(targetProjectFile, &holder)) {
        err << ProjectLock::formatLockedMessage(targetProjectFile, holder) << Qt::endl;
        return PROJECT_LOCKED;
      }
    }
  }

  const ProjectReader::FileResult read = ProjectReader::readFile(options.projectFile);
  if (read.error != ProjectReader::FileError::NONE) {
    err << nativePath(options.projectFile) << ": " << ProjectReader::errorMessage(read.error) << Qt::endl;
    return PROJECT_UNUSABLE;
  }
  if (!checkReadableProject(*read.reader, false, err)) {
    return PROJECT_UNUSABLE;
  }

  ProjectSession session
      = ProjectSession::load(*read.reader, DefaultParams(), ProjectSession::LoadMode::WithoutSideEffects, false);

  ProjectRelinker relinker;
  session.pages->listRelinkablePaths(ProxyFunction<ProjectRelinker&, void, const RelinkablePath&>(relinker));
  relinker.addPath(RelinkablePath(session.outFileNameGen.outDir(), RelinkablePath::Dir));

  for (const auto& [oldPrefix, newPrefix] : options.prefixMappings) {
    ProjectRelinker::Merge merge;
    if (!relinker.replacePrefix(oldPrefix, newPrefix, &merge)) {
      if (merge.count > 0) {
        QString msg = tr("Cannot relink %1 to %2 because multiple images would map to the same file: %3 and %4 -> %5.")
                          .arg(nativePath(oldPrefix), nativePath(newPrefix), nativePath(merge.origPath1),
                               nativePath(merge.origPath2), nativePath(merge.newPath));
        if (merge.count > 1) {
          msg += QLatin1Char(' ') + tr("%n file(s) would collide in total.", nullptr, merge.count);
        }
        err << msg << Qt::endl;
      } else {
        err << tr("Cannot relink %1 to %2.").arg(nativePath(oldPrefix), nativePath(newPrefix)) << Qt::endl;
      }
      return USAGE_ERROR;
    }
  }

  if (options.outputFolder) {
    relinker.setOutputDir(QFileInfo(*options.outputFolder).absoluteFilePath());
  }

  const std::shared_ptr<AbstractRelinker> abstractRelinker = relinker.buildRelinker();
  session.pages->performRelinking(*abstractRelinker);
  session.stages->performRelinking(*abstractRelinker);
  session.outFileNameGen.performRelinking(*abstractRelinker);
  if (!session.selectedPage.isNull()) {
    const PageId sel = session.selectedPage.get(PAGE_VIEW);
    const QString newSelPath
        = abstractRelinker->substitutionPathFor(RelinkablePath(sel.imageId().filePath(), RelinkablePath::File));
    if (newSelPath != sel.imageId().filePath()) {
      ImageId newImageId = sel.imageId();
      newImageId.setFilePath(newSelPath);
      session.selectedPage.set(PageId(newImageId, sel.subPage()), PAGE_VIEW);
    }
  }

  if (options.saveProject && !session.write(targetProjectFile)) {
    err << projectNotSavableMessage(targetProjectFile) << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  QJsonArray filesArray;
  int missingCount = 0;
  int relinkedCount = 0;
  for (const ProjectRelinker::FileItem& item : relinker.files()) {
    const bool exists = QFileInfo(item.path).isFile();
    const bool changed = (item.path != item.origPath);
    if (!exists) {
      ++missingCount;
    }
    if (changed) {
      ++relinkedCount;
    }
    QJsonObject fileObj;
    fileObj["origPath"] = nativePath(item.origPath);
    fileObj["path"] = nativePath(item.path);
    fileObj["exists"] = exists;
    fileObj["changed"] = changed;
    filesArray.append(fileObj);
  }

  QJsonObject root;
  root["schemaVersion"] = 1;
  root["projectFile"] = nativePath(targetProjectFile);
  root["saved"] = options.saveProject;
  root["outputFolder"] = nativePath(relinker.outputDir());
  root["outputFolderExists"] = QFileInfo(relinker.outputDir()).isDir();
  root["missingCount"] = missingCount;
  root["relinkedCount"] = relinkedCount;
  root["files"] = filesArray;
  out << QJsonDocument(root).toJson(QJsonDocument::Indented);
  return SUCCESS;
}
