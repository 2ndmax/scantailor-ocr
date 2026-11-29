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
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

#include <ApplicationSettings.h>
#include <CompositeCacheDrivenTask.h>
#include <CoreUtils.h>
#include <DefaultParamsProfileManager.h>
#include <DefaultParamsProvider.h>
#include <Dpi.h>
#include <NullTaskStatus.h>
#include <PageView.h>
#include <SmartFilenameOrdering.h>

#include <QFile>

#include "DefaultParams.h"
#include "ExportJob.h"
#include "ImageFileInfo.h"
#include "OcrLanguages.h"
#include "PageSequence.h"
#include "PathNames.h"
#include "ProcessingOptions.h"
#include "ProjectEditApplier.h"
#include "ProjectFiles.h"
#include "ProjectLock.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "ProjectSession.h"
#include "StageSequence.h"
#include "ThreadBudget.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/OrientationDetection.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/output/ColorModeDetection.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Settings.h"
#include "filters/select_content/Params.h"
#include "filters/select_content/Settings.h"

namespace {
void writeProgressLine(QTextStream& json, const QString& event, QJsonObject fields);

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

QString nativePath(const QString& path) {
  return QDir::toNativeSeparators(path);
}

/** The page as the user finds it: its file, and which page of it. */
QString pageName(const PageId& page) {
  QString name = nativePath(page.imageId().filePath());
  if (page.imageId().isMultiPageFile()) {
    name = CommandLineRun::tr("%1, page %2 of the file").arg(name).arg(page.imageId().page());
  }
  switch (page.subPage()) {
    case PageId::SINGLE_PAGE:
      break;
    case PageId::LEFT_PAGE:
      name = CommandLineRun::tr("%1, left page").arg(name);
      break;
    case PageId::RIGHT_PAGE:
      name = CommandLineRun::tr("%1, right page").arg(name);
      break;
  }
  return name;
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

/** Whether the two folders are the same, by their absolute cleaned paths. */
bool isSameFolder(const QString& lhs, const QString& rhs) {
  return QDir::cleanPath(QFileInfo(lhs).absoluteFilePath()) == QDir::cleanPath(QFileInfo(rhs).absoluteFilePath());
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
    QStringList loadErrors;
    QStringList partialReads;
    std::optional<ImageFileInfo> loaded = ImageFileInfo::load(file, &loadErrors, &partialReads);
    if (!loaded.has_value()) {
      for (const QString& reason : loadErrors) {
        err << file.filePath() << ": " << reason << Qt::endl;
      }
      // All bad files are named, not only the first one the folder happens to list.
      failed = true;
      continue;
    }
    if (!loaded->partialReads().isEmpty()) {
      err << file.filePath() << ": " << CommandLineRun::tr("The file is only partly readable.") << Qt::endl;
      for (const QString& reason : loaded->partialReads()) {
        err << "  " << reason << Qt::endl;
      }
      failed = true;
      continue;
    }
    files->push_back(std::move(*loaded));
  }
  QFileInfoList all(QDir(inputDir).entryInfoList(QDir::Files));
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
                                                  QStringList* fixedFilesOut) {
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

/**
 * The session of a project file: refuses, after telling \p err, what it can't be processed with
 * (an older or damaged project, one without images or without a usable DPI).
 */
std::optional<ProjectSession> loadExistingProject(const ProjectReader& reader,
                                                  QTextStream& err,
                                                  ProjectSession::LoadMode mode) {
  // The app asks what to do with these; here they are left to the app.
  if (reader.isFromOlderVersion()) {
    err << CommandLineRun::tr(
        "The project was saved by ScanTailor Advanced or an older version of ScanTailor OCR. Open it once "
        "in ScanTailor OCR and save it there, then it can be processed here.")
        << Qt::endl;
    return std::nullopt;
  }
  // Saved here, the project would lose these images from the file without a word.
  if (reader.numDamagedImages() > 0) {
    err << CommandLineRun::tr(
        "The project file is damaged: %n image(s) can't be read. Open the project in ScanTailor OCR, which "
        "offers a backup copy, and save it there, then it can be processed here.",
        nullptr, reader.numDamagedImages())
        << Qt::endl;
    return std::nullopt;
  }
  if (reader.pages()->numImages() == 0) {
    err << CommandLineRun::tr("The project has no images.") << Qt::endl;
    return std::nullopt;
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

/** Whether \p pageId is included in \p selectedPages (null means all pages). */
bool isPageInSelection(const PageId& pageId, const std::set<PageId>* selectedPages) {
  if (!selectedPages) {
    return true;
  }
  if (selectedPages->count(pageId) != 0) {
    return true;
  }
  return (pageId.subPage() != PageId::SINGLE_PAGE)
         && (selectedPages->count(PageId(pageId.imageId(), PageId::SINGLE_PAGE)) != 0);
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

/** The name of a color mode, as the report of --report-file writes it. */
QString colorModeName(const output::ColorMode mode) {
  switch (mode) {
    case output::BLACK_AND_WHITE:
      return QStringLiteral("black-and-white");
    case output::COLOR_GRAYSCALE:
      return QStringLiteral("color-grayscale");
    case output::MIXED:
      return QStringLiteral("mixed");
  }
  return QString();
}

QString autoManualModeName(const AutoManualMode mode) {
  return (mode == MODE_MANUAL) ? QStringLiteral("manual") : QStringLiteral("auto");
}

QString pageLayoutTypeName(const page_split::PageLayout::Type type) {
  switch (type) {
    case page_split::PageLayout::SINGLE_PAGE_UNCUT:
      return QStringLiteral("single-uncut");
    case page_split::PageLayout::SINGLE_PAGE_CUT:
      return QStringLiteral("page-plus-offcut");
    case page_split::PageLayout::TWO_PAGES:
      return QStringLiteral("two-pages");
  }
  return QStringLiteral("single-uncut");
}

struct EffectiveDeviationThresholds {
  CommandLineRun::Options::DeviationThreshold deskew;
  CommandLineRun::Options::DeviationThreshold content;
  CommandLineRun::Options::DeviationThreshold margins;
};

EffectiveDeviationThresholds resolveDeviationThresholds(const CommandLineRun::Options& options) {
  const ApplicationSettings& appSettings = ApplicationSettings::getInstance();
  EffectiveDeviationThresholds t;
  t.deskew = options.deskewDeviation
                 ? *options.deskewDeviation
                 : CommandLineRun::Options::DeviationThreshold{appSettings.getDeskewDeviationCoef(),
                                                               appSettings.getDeskewDeviationThreshold()};
  t.content = options.contentDeviation
                  ? *options.contentDeviation
                  : CommandLineRun::Options::DeviationThreshold{appSettings.getSelectContentDeviationCoef(),
                                                                appSettings.getSelectContentDeviationThreshold()};
  t.margins = options.marginsDeviation
                  ? *options.marginsDeviation
                  : CommandLineRun::Options::DeviationThreshold{appSettings.getMarginsDeviationCoef(),
                                                                appSettings.getMarginsDeviationThreshold()};
  return t;
}

QJsonObject thresholdObject(const CommandLineRun::Options::DeviationThreshold& t) {
  QJsonObject obj;
  obj["coef"] = t.coef;
  obj["threshold"] = t.threshold;
  return obj;
}

QJsonObject buildPageMetrics(const PageInfo& page,
                             const ProjectSession& session,
                             const CommandLineRun::Options& options,
                             const EffectiveDeviationThresholds& thresholds) {
  QJsonObject metrics;
  bool anyDeviant = false;
  const StageSequence& stages = *session.stages;

  // Split
  const page_split::Settings::Record splitRecord = stages.pageSplitFilter()->settings()->getPageRecord(page.imageId());
  if (const page_split::Params* splitParams = splitRecord.params()) {
    QJsonObject splitObj;
    splitObj["layoutType"] = pageLayoutTypeName(splitParams->pageLayout().type());
    splitObj["mode"] = autoManualModeName(splitParams->splitLineMode());
    metrics["split"] = splitObj;
  }

  // Deskew (GUI sign convention: positive = counter-clockwise)
  const auto deskewSettings = stages.deskewFilter()->settings();
  if (const std::unique_ptr<deskew::Params> deskewParams = deskewSettings->getPageParams(page.id())) {
    const bool deviant
        = deskewSettings->deviationProvider().isDeviant(page.id(), thresholds.deskew.coef, thresholds.deskew.threshold);
    QJsonObject deskewObj;
    deskewObj["angleDeg"] = deskew::degreesToSpinBox(deskewParams->deskewAngle());
    deskewObj["obliqueDeg"] = deskewParams->obliqueAngle();
    deskewObj["mode"] = autoManualModeName(deskewParams->mode());
    deskewObj["deviant"] = deviant;
    metrics["deskew"] = deskewObj;
    anyDeviant = anyDeviant || deviant;
  }

  // Select content
  const auto contentSettings = stages.selectContentFilter()->settings();
  if (const std::unique_ptr<select_content::Params> contentParams = contentSettings->getPageParams(page.id())) {
    const QRectF contentRect = contentParams->contentRect();
    const QRectF pageRect = contentParams->pageRect();
    const bool empty = contentRect.isEmpty();
    bool touchesEdge = false;
    if (!empty && !pageRect.isEmpty()) {
      constexpr double edgeTolPx = 2.0;
      touchesEdge = (std::abs(contentRect.left() - pageRect.left()) <= edgeTolPx)
                    || (std::abs(contentRect.top() - pageRect.top()) <= edgeTolPx)
                    || (std::abs(pageRect.right() - contentRect.right()) <= edgeTolPx)
                    || (std::abs(pageRect.bottom() - contentRect.bottom()) <= edgeTolPx);
    }
    const bool deviant = contentSettings->deviationProvider().isDeviant(page.id(), thresholds.content.coef,
                                                                        thresholds.content.threshold);
    QJsonObject contentObj;
    contentObj["empty"] = empty;
    contentObj["mode"] = autoManualModeName(contentParams->contentDetectionMode());
    if (!empty) {
      contentObj["widthMM"] = contentParams->contentSizeMM().width();
      contentObj["heightMM"] = contentParams->contentSizeMM().height();
    }
    contentObj["touchesPageEdge"] = touchesEdge;
    contentObj["deviant"] = deviant;
    metrics["selectContent"] = contentObj;
    anyDeviant = anyDeviant || deviant || empty || touchesEdge;
  }

  // Margins (page layout)
  const auto layoutSettings = stages.pageLayoutFilter()->settings();
  if (const std::unique_ptr<page_layout::Params> layoutParams = layoutSettings->getPageParams(page.id())) {
    const bool deviant = layoutSettings->deviationProvider().isDeviant(page.id(), thresholds.margins.coef,
                                                                       thresholds.margins.threshold);
    QJsonObject marginsObj;
    marginsObj["autoMargins"] = layoutParams->isAutoMarginsEnabled();
    marginsObj["deviant"] = deviant;
    metrics["margins"] = marginsObj;
    anyDeviant = anyDeviant || deviant;
  }

  // Dewarping (output)
  const output::Filter::DewarpingSummary dewarp = stages.outputFilter()->dewarpingSummary(page.id());
  if ((options.lastStep >= CommandLineRun::Options::OUTPUT) || stages.outputFilter()->hasOutputParams(page.id())
      || !dewarp.isOff) {
    QJsonObject dewarpObj;
    dewarpObj["mode"] = dewarp.mode;
    dewarpObj["modelValid"] = dewarp.modelValid;
    dewarpObj["noModelFound"] = dewarp.noModelFound;
    metrics["dewarping"] = dewarpObj;
    if (!dewarp.isOff && dewarp.noModelFound) {
      anyDeviant = true;
    }
  }

  metrics["deviant"] = anyDeviant;
  return metrics;
}

/** The name of the kind of a failed page, as the report of --report-file writes it. */
QString errorKindName(const StageSequence::PageFailure::Kind kind) {
  switch (kind) {
    case StageSequence::PageFailure::LOAD_FAILED:
      return QStringLiteral("LOAD_FAILED");
    case StageSequence::PageFailure::PROCESSING_FAILED:
      return QStringLiteral("PROCESSING_FAILED");
    case StageSequence::PageFailure::OUTPUT_TOO_LARGE:
      return QStringLiteral("OUTPUT_TOO_LARGE");
    case StageSequence::PageFailure::OUTPUT_NOT_WRITTEN:
      return QStringLiteral("OUTPUT_NOT_WRITTEN");
  }
  return QString();
}

/** The key of a page in the report: the file, the page of the file and the half of a split page. */
QString pageKey(const PageId& page) {
  return page.imageId().filePath() + QLatin1Char('#') + QString::number(page.imageId().page()) + QLatin1Char('#')
         + QString::number(static_cast<int>(page.subPage()));
}

/** The object with the two axes of a DPI. */
QJsonObject dpiObject(const Dpi& dpi) {
  QJsonObject object;
  object["horizontal"] = dpi.horizontal();
  object["vertical"] = dpi.vertical();
  return object;
}

/** The file, page and subPage of a page, as the report and the progress write them. */
QJsonObject pageIdentity(const PageInfo& page) {
  QJsonObject object;
  object["file"] = nativePath(page.imageId().filePath());
  if (page.imageId().isMultiPageFile()) {
    object["page"] = page.imageId().page();
  }
  if (page.id().subPage() != PageId::SINGLE_PAGE) {
    object["subPage"] = page.id().subPage() == PageId::LEFT_PAGE ? QStringLiteral("left") : QStringLiteral("right");
  }
  return object;
}

/** The fields of a page that --project-info and the report share: file, page, subPage, dpi,
 * dpiSource, colorMode and outputFile. */
QJsonObject basePageObject(const PageInfo& page,
                           const ProjectSession& session,
                           const QString& dpiSource,
                           const output::ColorMode colorMode) {
  QJsonObject object = pageIdentity(page);
  object["dpi"] = dpiObject(page.metadata().dpi());
  object["dpiSource"] = dpiSource;
  object["colorMode"] = colorModeName(colorMode);
  object["outputFile"] = nativePath(session.outFileNameGen.filePathFor(page.id()));
  return object;
}

/** The native paths of \p paths as a JSON array, shared by the report and the progress. */
QJsonArray nativePaths(const QStringList& paths) {
  QJsonArray array;
  for (const QString& path : paths) {
    array.append(nativePath(path));
  }
  return array;
}

/** Writes one compact JSON line of the progress output. */
void writeProgressLine(QTextStream& json, const QString& event, QJsonObject fields) {
  fields["schemaVersion"] = 1;
  fields["event"] = event;
  json << QJsonDocument(fields).toJson(QJsonDocument::Compact) << Qt::endl;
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

/**
 * Writes the report of the run to \p reportFile: the schema is the one in the doc of
 * Options::reportFile. Returns false after telling \p err why it couldn't be written.
 */
bool writeReportFile(
    const QString& reportFile,
    const QString& projectFile,
    const QString& usedProfile,
    const CommandLineRun::Options& options,
    const CommandLineRun::ExitCode exitCode,
    const bool cancelled,
    const ProjectSession& session,
    const std::set<PageId>* selectedPages,
    const bool aggregateSizeChanged,
    const std::set<PageId>& defaultsShadowedPages,
    const QStringList& passedOver,
    const std::vector<std::pair<PageId, output::ColorMode>>& detectedPages,
    const std::vector<std::pair<ImageId, fix_orientation::OrientationDetection::PageResult>>& detectedOrientations,
    const QStringList& exportedFiles,
    const std::vector<StageSequence::PageFailure>& pageFailures,
    const QStringList& fixedFiles,
    QTextStream& err) {
  std::map<QString, const StageSequence::PageFailure*> failuresByPage;
  for (const StageSequence::PageFailure& failure : pageFailures) {
    failuresByPage.emplace(pageKey(failure.page), &failure);
  }
  std::map<QString, output::ColorMode> detected;
  for (const std::pair<PageId, output::ColorMode>& entry : detectedPages) {
    detected.emplace(pageKey(entry.first), entry.second);
  }
  std::map<ImageId, fix_orientation::OrientationDetection::PageResult> detectedOrientation;
  for (const std::pair<ImageId, fix_orientation::OrientationDetection::PageResult>& entry : detectedOrientations) {
    detectedOrientation.emplace(entry.first, entry.second);
  }

  const EffectiveDeviationThresholds deviationThresholds = resolveDeviationThresholds(options);

  QJsonArray pages;
  for (const PageInfo& page : session.pages->toPageSequence(PAGE_VIEW)) {
    const QFileInfo file(page.imageId().filePath());

    const QString dpiSource = (options.dpi || fixedFiles.contains(file.absoluteFilePath()))
                                  ? QStringLiteral("command-line")
                                  : QStringLiteral("file");
    // Without detection, the page keeps the mode it has in the project. The flag says which of the
    // two the report shows.
    const auto detectedPage = detected.find(pageKey(page.id()));
    const bool colorModeDetected = detectedPage != detected.end();
    const output::ColorMode mode
        = detectedPage != detected.end() ? detectedPage->second : session.stages->outputFilter()->colorMode(page.id());
    QJsonObject pageObject = basePageObject(page, session, dpiSource, mode);
    pageObject["colorModeDetected"] = colorModeDetected;
    pageObject["rotation"]
        = session.stages->fixOrientationFilter()->settings()->getRotationFor(page.imageId()).toDegrees();
    if (!options.orientationDetect.isEmpty()) {
      const auto detectedOrientationIt = detectedOrientation.find(page.imageId());
      if (detectedOrientationIt != detectedOrientation.end()) {
        const fix_orientation::OrientationDetection::PageResult::Status status = detectedOrientationIt->second.status;
        QString value;
        switch (status) {
          case fix_orientation::OrientationDetection::PageResult::DETECTED:
            value = QStringLiteral("detected");
            break;
          case fix_orientation::OrientationDetection::PageResult::BOOK_RULE:
            value = QStringLiteral("book-rule");
            break;
          case fix_orientation::OrientationDetection::PageResult::UNDECIDED:
            value = QStringLiteral("undecided");
            break;
          case fix_orientation::OrientationDetection::PageResult::FAILED:
            value = QStringLiteral("failed");
            break;
        }
        pageObject["rotationDetection"] = value;
      }
    }
    const auto failure = failuresByPage.find(pageKey(page.id()));
    if (failure != failuresByPage.end()) {
      pageObject["status"] = QStringLiteral("failed");
      pageObject["errorKind"] = errorKindName(failure->second->kind);
      pageObject["reasons"] = QJsonArray::fromStringList(failure->second->reasons);
    } else if (!isPageInSelection(page.id(), selectedPages)) {
      pageObject["status"] = QStringLiteral("skipped");
    } else {
      pageObject["status"] = QStringLiteral("ok");
    }
    pageObject["metrics"] = buildPageMetrics(page, session, options, deviationThresholds);
    pages.append(pageObject);
  }

  QJsonArray exports = QJsonArray::fromStringList(exportedFiles);

  QJsonObject run;
  run["mode"] = options.inputFolder.isEmpty() ? QStringLiteral("project") : QStringLiteral("folder");
  run["projectFile"] = nativePath(projectFile);
  run["profile"] = usedProfile;
  run["lastStep"] = CommandLineRun::Options::stepName(options.lastStep);
  run["exitCode"] = static_cast<int>(exitCode);
  run["canceled"] = cancelled;
  run["saved"] = options.saveProject;
  if (aggregateSizeChanged) {
    run["aggregateSizeChanged"] = true;
  }
  if (!defaultsShadowedPages.empty()) {
    QJsonArray shadowed;
    for (const PageInfo& page : session.pages->toPageSequence(PAGE_VIEW)) {
      if (defaultsShadowedPages.count(page.id()) != 0) {
        shadowed.append(pageIdentity(page));
      }
    }
    run["defaultsShadowedPages"] = shadowed;
  }
  QJsonObject thresholdsObj;
  thresholdsObj["deskew"] = thresholdObject(deviationThresholds.deskew);
  thresholdsObj["selectContent"] = thresholdObject(deviationThresholds.content);
  thresholdsObj["margins"] = thresholdObject(deviationThresholds.margins);
  run["deviationThresholds"] = thresholdsObj;

  const QJsonArray passedOverFiles = nativePaths(passedOver);

  QJsonObject report;
  report["schemaVersion"] = 1;
  report["run"] = run;
  report["pages"] = pages;
  report["exports"] = exports;
  report["passedOver"] = passedOverFiles;

  QSaveFile file(reportFile);
  const QByteArray payload = QJsonDocument(report).toJson(QJsonDocument::Indented);
  if (!file.open(QIODevice::WriteOnly) || (file.write(payload) != payload.size()) || !file.commit()) {
    err << CommandLineRun::tr("The report file could not be written: %1").arg(nativePath(reportFile)) << Qt::endl;
    return false;
  }
  return true;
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

/** Validates options that only apply to folder mode (--output-folder, --profile, --dpi, --dpi-fix). */
bool validateFolderModeOnlyOptions(const CommandLineRun::Options& options, QTextStream& err) {
  if (!options.inputFolder.isEmpty()) {
    if (options.dpi && options.dpiFix) {
      err << CommandLineRun::tr("The options --dpi and --dpi-fix exclude each other.") << Qt::endl;
      return false;
    }
    return true;
  }
  // The project of a file: its values are its own; the options of the creation don't apply,
  // except --output-folder with --no-save to direct dry-run output into a separate folder.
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
  if (options.dpiFix) {
    err << CommandLineRun::tr(
        "The option --dpi-fix is only for the folder mode; the project knows the DPI of its images.")
        << Qt::endl;
    return false;
  }
  return true;
}

/** Validates all command-line options before opening or creating a project. */
bool validateRunOptions(const CommandLineRun::Options& options, QTextStream& err) {
  if (!validateReportFile(options, err)) {
    return false;
  }
  // ---- The usage checks of the command line ----
  if (!validateFolderModeOnlyOptions(options, err)) {
    return false;
  }
  const bool folderMode = !options.inputFolder.isEmpty();
  // --color-mode-detect runs from the Margins step on, the geometry only exists there.
  if (options.colorModeDetect) {
    if (!folderMode) {
      err << CommandLineRun::tr("The option --color-mode-detect is only for the folder mode.") << Qt::endl;
      return false;
    }
    if (options.lastStep < CommandLineRun::Options::MARGINS) {
      err << CommandLineRun::tr("The option --color-mode-detect needs --last-step margins or later.") << Qt::endl;
      return false;
    }
  }
  // --orientation-detect runs in the folder mode, before the first step.
  if (!options.orientationDetect.isEmpty()) {
    if (!folderMode) {
      err << CommandLineRun::tr("The option --orientation-detect is only for the folder mode.") << Qt::endl;
      return false;
    }
    if (options.orientationDetect != QStringLiteral("pages") && options.orientationDetect != QStringLiteral("book")) {
      err << CommandLineRun::tr("Unknown method after --orientation-detect: %1. The methods are: pages and book.")
                 .arg(options.orientationDetect)
          << Qt::endl;
      return false;
    }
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

/** Opens an existing project file or creates a new folder-mode project and checks output writability. */
std::optional<ProjectSession> openRunSession(const CommandLineRun::Options& options,
                                             const QString& projectFile,
                                             const ProjectEditApplier::Document* editDoc,
                                             QTextStream& out,
                                             QTextStream& err,
                                             QString* usedProfile,
                                             QStringList* passedOver,
                                             QStringList* fixedFiles) {
  const bool folderMode = !options.inputFolder.isEmpty();
  std::optional<ProjectSession> session;
  if (folderMode) {
    session = createFolderProject(options, projectFile, editDoc, out, err, usedProfile, passedOver, fixedFiles);
  } else {
    const ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
    if (read.error != ProjectReader::FileError::NONE) {
      err << nativePath(projectFile) << ": " << ProjectReader::errorMessage(read.error) << Qt::endl;
      return std::nullopt;
    }
    if (options.saveProject && !path_names::canWriteFile(projectFile)) {
      err << projectNotSavableMessage(projectFile) << Qt::endl;
      return std::nullopt;
    }
    const ProjectSession::LoadMode loadMode
        = options.saveProject ? ProjectSession::LoadMode::Normal : ProjectSession::LoadMode::WithoutSideEffects;
    session = loadExistingProject(*read.reader, err, loadMode);
    if (session && !options.saveProject && options.outputFolder) {
      const QString probeOutDir = QFileInfo(*options.outputFolder).absoluteFilePath();
      const QString reason = path_names::invalidNewPathReason(probeOutDir);
      if (!reason.isEmpty()) {
        err << reason << Qt::endl;
        return std::nullopt;
      }
      if (isSameFolder(probeOutDir, session->outFileNameGen.outDir())) {
        err << CommandLineRun::tr("With --no-save, --output-folder must differ from the project's output folder.")
            << Qt::endl;
        return std::nullopt;
      }
      if ((options.lastStep >= CommandLineRun::Options::OUTPUT) && !QDir(probeOutDir).mkpath(probeOutDir)) {
        err << CommandLineRun::tr("Unable to create the output folder: %1").arg(nativePath(probeOutDir)) << Qt::endl;
        return std::nullopt;
      }
      session->outFileNameGen.setOutDir(probeOutDir);
    }
  }
  if (!session) {
    return std::nullopt;
  }
  // The output folder takes the output and the cache of the pages; one that takes no files would
  // fail every page. A missing one of a project is left to the relinking check below, which tells
  // what to do; a missing one of a new project is created during processing.
  // REVIEW-NOTE (2026-11): an existing output folder that takes no new files -> refused here. Not
  // tested because a test can't make a folder unwritable on Windows without changing its access
  // rights; path_names::isWritableDir, which decides it, is tested on its own.
  if (options.saveProject || (options.lastStep >= CommandLineRun::Options::OUTPUT)) {
    const QString outDir = session->outFileNameGen.outDir();
    if (QFileInfo(outDir).isDir() ? !path_names::isWritableDir(outDir)
                                  : (folderMode && !path_names::canCreateOrWriteDir(outDir))) {
      err << CommandLineRun::tr("The output folder can't be written to: %1").arg(nativePath(outDir)) << Qt::endl;
      return std::nullopt;
    }
  }
  if (folderMode && !passedOver->isEmpty()) {
    out << CommandLineRun::tr("%n other file(s) passed over.", nullptr, passedOver->size()) << Qt::endl;
  }
  return session;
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
bool runColorModeDetection(const ProjectSession& session,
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
      stages.outputFilter(), pages, geometryTask, status, [&cancel](const int) { return !cancel; },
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
    const std::set<PageId>& defaultsShadowedPages,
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
    if (!writeReportFile(*options.reportFile, projectFile, usedProfile, options, exitCode,
                         exitCode == CommandLineRun::CANCELLED, session, selectedPages, aggregateSizeChanged,
                         defaultsShadowedPages, passedOver, detectedPages, detectedOrientations, exportedFiles,
                         processed.failures, fixedFiles, err)
        && (exitCode == CommandLineRun::SUCCESS)) {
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

namespace {
struct PageSpecToken {
  enum Kind { INDEX_RANGE, FILE_MATCH };
  Kind kind = INDEX_RANGE;
  int startIndex = 0;  // 1-based
  int endIndex = 0;    // 1-based
  QString filePattern;
  std::optional<PageId::SubPage> subPage;
  QString raw;
};

bool parsePageSpecTokens(const QString& spec, std::vector<PageSpecToken>* tokens, QString* error) {
  auto fail = [&](const QString& msg) {
    if (error) {
      *error = msg;
    }
    return false;
  };
  const QString trimmed = spec.trimmed();
  if (trimmed.isEmpty()) {
    return fail(CommandLineRun::tr("The value after --pages is empty."));
  }
  static const QRegularExpression sep(QStringLiteral("[,;]"));
  static const QRegularExpression indexRe(QStringLiteral("^(\\d+)(?:-(\\d+))?$"));
  const QStringList parts = trimmed.split(sep);
  for (const QString& rawPart : parts) {
    const QString part = rawPart.trimmed();
    if (part.isEmpty()) {
      return fail(CommandLineRun::tr("Empty entry in --pages: %1").arg(spec));
    }
    PageSpecToken tok;
    tok.raw = part;
    const QRegularExpressionMatch idxMatch = indexRe.match(part);
    if (idxMatch.hasMatch()) {
      bool okStart = false;
      const int start = idxMatch.captured(1).toInt(&okStart);
      int end = start;
      bool okEnd = true;
      if (!idxMatch.captured(2).isEmpty()) {
        end = idxMatch.captured(2).toInt(&okEnd);
      }
      if (!okStart || !okEnd || (start < 1) || (end < start)) {
        return fail(CommandLineRun::tr("Invalid page range in --pages: %1").arg(part));
      }
      tok.kind = PageSpecToken::INDEX_RANGE;
      tok.startIndex = start;
      tok.endIndex = end;
      tokens->push_back(std::move(tok));
      continue;
    }
    // File pattern, optionally with :L / :R / :left / :right suffix (avoiding Windows drive colon like C:\...).
    QString filePart = part;
    std::optional<PageId::SubPage> subPage;
    const qsizetype lastColon = part.lastIndexOf(QLatin1Char(':'));
    if (lastColon > 1) {
      const QString suffix = part.mid(lastColon + 1).toLower();
      if (suffix.isEmpty()) {
        return fail(CommandLineRun::tr("Invalid side suffix in --pages: %1").arg(part));
      }
      if ((suffix == QLatin1String("l")) || (suffix == QLatin1String("left"))) {
        subPage = PageId::LEFT_PAGE;
        filePart = part.left(lastColon);
      } else if ((suffix == QLatin1String("r")) || (suffix == QLatin1String("right"))) {
        subPage = PageId::RIGHT_PAGE;
        filePart = part.left(lastColon);
      } else if (!filePart.contains(QLatin1Char('/')) && !filePart.contains(QLatin1Char('\\'))) {
        return fail(CommandLineRun::tr("Unknown side suffix after ':' in --pages: %1 (use :L or :R).").arg(part));
      }
    }
    if (filePart.trimmed().isEmpty() || filePart.startsWith(QLatin1Char('-'))) {
      return fail(CommandLineRun::tr("Invalid entry in --pages: %1").arg(part));
    }
    tok.kind = PageSpecToken::FILE_MATCH;
    tok.filePattern = filePart;
    tok.subPage = subPage;
    tokens->push_back(std::move(tok));
  }
  return true;
}

bool pathsEqualForMatch(const QString& a, const QString& b) {
#ifdef Q_OS_WIN
  return QString::compare(a, b, Qt::CaseInsensitive) == 0;
#else
  return a == b;
#endif
}
}  // namespace

bool CommandLineRun::validatePageSpec(const QString& spec, QString* error) {
  std::vector<PageSpecToken> tokens;
  return parsePageSpecTokens(spec, &tokens, error);
}

bool CommandLineRun::resolvePageSpec(const QString& spec,
                                     const PageSequence& pages,
                                     std::set<PageId>* selected,
                                     QString* error) {
  std::vector<PageSpecToken> tokens;
  if (!parsePageSpecTokens(spec, &tokens, error)) {
    return false;
  }
  const int count = static_cast<int>(pages.numPages());
  std::set<PageId> result;
  for (const PageSpecToken& tok : tokens) {
    if (tok.kind == PageSpecToken::INDEX_RANGE) {
      if (tok.endIndex > count) {
        if (error) {
          *error = tr("Page index out of range in --pages: %1 (project has %2 page(s)).").arg(tok.raw).arg(count);
        }
        return false;
      }
      for (int idx = tok.startIndex; idx <= tok.endIndex; ++idx) {
        result.insert(pages.pageAt(static_cast<size_t>(idx - 1)).id());
      }
      continue;
    }
    const bool hasSep = tok.filePattern.contains(QLatin1Char('/')) || tok.filePattern.contains(QLatin1Char('\\'));
    const QString cleanedPattern
        = hasSep ? QDir::cleanPath(QFileInfo(tok.filePattern).absoluteFilePath()) : tok.filePattern;
    bool matched = false;
    for (const PageInfo& page : pages) {
      const QFileInfo info(page.imageId().filePath());
      const QString candidate = hasSep ? QDir::cleanPath(info.absoluteFilePath()) : info.fileName();
      if (!pathsEqualForMatch(candidate, cleanedPattern)) {
        continue;
      }
      if (tok.subPage && (page.id().subPage() != *tok.subPage)) {
        continue;
      }
      result.insert(page.id());
      matched = true;
    }
    if (!matched) {
      if (error) {
        *error = tr("No page in the project matches \"%1\" in --pages.").arg(tok.raw);
      }
      return false;
    }
  }
  *selected = std::move(result);
  return true;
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
  if (options.applyJson) {
    ProjectEditApplier::Document parsed;
    QString parseError;
    if (!ProjectEditApplier::parse(*options.applyJson, &parsed, &parseError)) {
      err << parseError << Qt::endl;
      return USAGE_ERROR;
    }
    editDoc = std::move(parsed);
  }
  const bool exporting = options.exports();

  // The project file: the one of the project, or the default of the new project of the folder.
  const QString projectFile
      = options.projectFile.isEmpty() ? project_files::defaultProjectFile(options.inputFolder) : options.projectFile;
  QString exportBase;
  ProcessingOptions::Formats formats;
  if (!checkExportOptions(options, projectFile, &exportBase, &formats, err)) {
    return USAGE_ERROR;
  }
  // Only now that all usage checks passed does the budget of this run replace the program's one.
  const ThreadBudgetGuard threadBudgetGuard(options.threads);

  // Acquire the project lock for writing runs so GUI and CLI never overwrite each other (D-15).
  ProjectLock projectLock;
  if (options.saveProject) {
    const QFileInfo projectInfo(projectFile);
    const bool shouldLock = options.inputFolder.isEmpty() ? projectInfo.exists() : projectInfo.absoluteDir().exists();
    if (shouldLock) {
      ProjectLock::LockInfo holder;
      if (!projectLock.acquire(projectFile, &holder)) {
        err << ProjectLock::formatLockedMessage(projectFile, holder) << Qt::endl;
        return PROJECT_LOCKED;
      }
    }
  }

  // The project session: of the file, or new of the folder.
  QStringList passedOver;
  QStringList fixedFiles;
  QString usedProfile;
  const ProjectEditApplier::Document* editDocPtr = editDoc ? &*editDoc : nullptr;
  std::optional<ProjectSession> session
      = openRunSession(options, projectFile, editDocPtr, out, err, &usedProfile, &passedOver, &fixedFiles);
  if (!session) {
    return PROJECT_UNUSABLE;
  }

  // Apply --apply edits before export checks and before processing (D-05).
  ProjectEditApplier::ApplyReport applyReport;
  if (editDoc) {
    QString applyError;
    const bool existingProject = options.inputFolder.isEmpty();
    if (!ProjectEditApplier::applyToSession(*editDoc, *session, existingProject, &applyReport, &applyError)) {
      err << applyError << Qt::endl;
      return USAGE_ERROR;
    }
    if (!applyReport.defaultsShadowedPages.empty()) {
      err << tr("Warning: defaults in --apply did not affect %n page(s) that already have their own settings.", nullptr,
                static_cast<int>(applyReport.defaultsShadowedPages.size()))
          << Qt::endl;
    }
  }

  ExportPaths exportPaths;
  if (exporting) {
    const std::optional<ExitCode> exportError
        = prepareRunExport(options, projectFile, exportBase, *session, out, err, &formats, &exportPaths);
    if (exportError) {
      return *exportError;
    }
  }

  const StageSequence& stages = *session->stages;
  // A deleted output folder is acceptable when the project is still in place, because a run recreates
  // it; projectNeedsRelinking covers that and the missing-image case.
  if (projectNeedsRelinking(*session)) {
    err << tr(
        "The output folder or some images of the project are missing, for example because the project was "
        "moved. Open it in ScanTailor OCR, relink it there and save it, then it can be processed here.")
        << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  std::set<PageId> selectedPagesStorage;
  const std::set<PageId>* selectedPages = nullptr;
  if (options.pages) {
    QString specError;
    if (!resolvePageSpec(*options.pages, session->pages->toPageSequence(PAGE_VIEW), &selectedPagesStorage,
                         &specError)) {
      err << specError << Qt::endl;
      return USAGE_ERROR;
    }
    selectedPages = &selectedPagesStorage;
  }

  const QSizeF aggregateBefore = stages.pageLayoutFilter()->settings()->getAggregateHardSizeMM();

  const StageSequence::ProgressCallback progress
      = makeStageProgressCallback(stages, session->outFileNameGen, out, cancel, progressJson);
  // The filter of the run's last step; the export runs after the Output step.
  const int runLastFilterIdx = filterIndexForLastStep(stages, options.lastStep);

  // --orientation-detect: before the first step, in the folder mode.
  std::vector<std::pair<ImageId, fix_orientation::OrientationDetection::PageResult>> detectedOrientations;
  bool orientationDetectionCancelled = false;
  if (!options.orientationDetect.isEmpty()) {
    orientationDetectionCancelled = runOrientationDetection(options.orientationDetect, *session, selectedPages,
                                                            applyReport.explicitOrientationImages, out, cancel,
                                                            progressJson, &detectedOrientations);
  }

  // --color-mode-detect: as the app's Detect Color Mode, between the Margins and the Output passes.
  // The hook also runs when the last step is Margins, where there is no Output pass.
  std::vector<std::pair<PageId, output::ColorMode>> detectedPages;
  bool detectionCancelled = false;
  StageSequence::AfterMarginsCallback afterMargins;
  if (options.colorModeDetect) {
    afterMargins = [&] {
      return runColorModeDetection(*session, selectedPages, applyReport.explicitColorModePages, out, cancel,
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

  bool aggregateSizeChanged = false;
  if (selectedPages && (options.lastStep >= Options::MARGINS) && aggregateBefore.isValid()) {
    const QSizeF aggregateAfter = stages.pageLayoutFilter()->settings()->getAggregateHardSizeMM();
    if (aggregateAfter.isValid()
        && ((std::abs(aggregateAfter.width() - aggregateBefore.width()) > 0.01)
            || (std::abs(aggregateAfter.height() - aggregateBefore.height()) > 0.01))) {
      aggregateSizeChanged = true;
      err << tr("Warning: the aggregate page size changed; other aligned pages may need reprocessing.") << Qt::endl;
    }
  }

  // Also after a failure or cancelling: the steps stored their results for the pages done.
  if (options.saveProject && !session->write(projectFile)) {
    err << tr("The project file could not be saved: %1").arg(nativePath(projectFile)) << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  return finalizeRun(options, projectFile, usedProfile, exportBase, exportPaths, formats, *session, selectedPages,
                     aggregateSizeChanged, applyReport.defaultsShadowedPages, processed, cancelled, passedOver,
                     detectedPages, detectedOrientations, fixedFiles, out, err, cancel, progressJson);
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
    if (isBuiltinProfileName(name)) {
      continue;
    }
    if (!manager->readProfile(name)) {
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
  if (pagesSpec) {
    QString specError;
    if (!validatePageSpec(*pagesSpec, &specError)) {
      err << specError << Qt::endl;
      return USAGE_ERROR;
    }
  }

  // Read like a run.
  ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
  if (read.error != ProjectReader::FileError::NONE) {
    err << nativePath(projectFile) << ": " << ProjectReader::errorMessage(read.error) << Qt::endl;
    return PROJECT_UNUSABLE;
  }
  std::optional<ProjectSession> session
      = loadExistingProject(*read.reader, err, ProjectSession::LoadMode::WithoutSideEffects);
  if (!session) {
    return PROJECT_UNUSABLE;
  }
  // Relink check with deleted output folder accepted when in place.
  if (projectNeedsRelinking(*session)) {
    err << tr(
        "The output folder or some images of the project are missing, for example because the project was "
        "moved. Open it in ScanTailor OCR, relink it there and save it, then it can be processed here.")
        << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  const PageSequence allPages = session->pages->toPageSequence(PAGE_VIEW);
  std::set<PageId> selectedPages;
  if (pagesSpec) {
    QString specError;
    if (!resolvePageSpec(*pagesSpec, allPages, &selectedPages, &specError)) {
      err << specError << Qt::endl;
      return USAGE_ERROR;
    }
  }

  auto layoutTypeName = [](const page_split::LayoutType type) {
    switch (type) {
      case page_split::AUTO_LAYOUT_TYPE:
        return QStringLiteral("auto");
      case page_split::SINGLE_PAGE_UNCUT:
        return QStringLiteral("single-uncut");
      case page_split::PAGE_PLUS_OFFCUT:
        return QStringLiteral("page-plus-offcut");
      case page_split::TWO_PAGES:
        return QStringLiteral("two-pages");
    }
    return QStringLiteral("auto");
  };

  auto alignmentObject = [](const page_layout::Alignment& align) {
    auto vName = [](const page_layout::Alignment::Vertical v) {
      switch (v) {
        case page_layout::Alignment::TOP:
          return QStringLiteral("top");
        case page_layout::Alignment::VCENTER:
          return QStringLiteral("vcenter");
        case page_layout::Alignment::BOTTOM:
          return QStringLiteral("bottom");
        case page_layout::Alignment::VAUTO:
          return QStringLiteral("auto");
        case page_layout::Alignment::VORIGINAL:
          return QStringLiteral("original");
      }
      return QStringLiteral("vcenter");
    };
    auto hName = [](const page_layout::Alignment::Horizontal h) {
      switch (h) {
        case page_layout::Alignment::LEFT:
          return QStringLiteral("left");
        case page_layout::Alignment::HCENTER:
          return QStringLiteral("hcenter");
        case page_layout::Alignment::RIGHT:
          return QStringLiteral("right");
        case page_layout::Alignment::HAUTO:
          return QStringLiteral("auto");
        case page_layout::Alignment::HORIGINAL:
          return QStringLiteral("original");
      }
      return QStringLiteral("hcenter");
    };
    QJsonObject obj;
    obj["vertical"] = vName(align.vertical());
    obj["horizontal"] = hName(align.horizontal());
    obj["null"] = align.isNull();
    obj["scaleToFit"] = align.isScaleToFit();
    return obj;
  };

  const StageSequence& stages = *session->stages;
  const ProcessingOptions& procOpts = *stages.processingOptions();
  const DefaultParams& defParams = *stages.defaultParams();

  QJsonObject projectObj;
  projectObj["layoutDirection"]
      = (session->pages->layoutDirection() == Qt::RightToLeft) ? QStringLiteral("RTL") : QStringLiteral("LTR");
  QJsonObject ocrObj;
  ocrObj["languages"] = QJsonArray::fromStringList(procOpts.ocr.languages);
  projectObj["ocr"] = ocrObj;
  QJsonArray exportFormats;
  if (procOpts.formats.pdf) {
    exportFormats.append(QStringLiteral("pdf"));
  }
  if (procOpts.formats.txt) {
    exportFormats.append(QStringLiteral("txt"));
  }
  if (procOpts.formats.hocr) {
    exportFormats.append(QStringLiteral("hocr"));
  }
  if (procOpts.formats.alto) {
    exportFormats.append(QStringLiteral("alto"));
  }
  projectObj["exportFormats"] = exportFormats;

  QJsonObject defaultsObj;
  {
    QJsonObject fo;
    fo["rotation"] = defParams.getFixOrientationParams().getImageRotation().toDegrees();
    defaultsObj["fixOrientation"] = fo;

    QJsonObject ps;
    ps["layoutType"] = layoutTypeName(defParams.getPageSplitParams().getLayoutType());
    defaultsObj["pageSplit"] = ps;

    QJsonObject dk;
    dk["mode"] = autoManualModeName(defParams.getDeskewParams().getMode());
    dk["angleDeg"] = deskew::degreesToSpinBox(defParams.getDeskewParams().getDeskewAngleDeg());
    defaultsObj["deskew"] = dk;

    QJsonObject sc;
    sc["mode"] = defParams.getSelectContentParams().isContentDetectEnabled() ? QStringLiteral("auto")
                                                                             : QStringLiteral("manual");
    defaultsObj["selectContent"] = sc;

    const DefaultParams::PageLayoutParams& pl = defParams.getPageLayoutParams();
    QJsonObject mg;
    mg["top"] = pl.getHardMargins().top();
    mg["bottom"] = pl.getHardMargins().bottom();
    mg["left"] = pl.getHardMargins().left();
    mg["right"] = pl.getHardMargins().right();
    mg["autoMargins"] = pl.isAutoMargins();
    mg["alignment"] = alignmentObject(pl.getAlignment());
    defaultsObj["margins"] = mg;

    const DefaultParams::OutputParams& outDef = defParams.getOutputParams();
    QJsonObject op;
    op["dpi"] = outDef.getDpi().horizontal();
    op["colorMode"] = colorModeName(outDef.getColorParams().colorMode());
    op["despeckleLevel"] = outDef.getDespeckleLevel();
    op["dewarpingMode"] = output::DewarpingOptions::formatDewarpingMode(outDef.getDewarpingOptions().dewarpingMode());
    defaultsObj["output"] = op;
  }

  QJsonObject root;
  root["schemaVersion"] = 1;
  root["mode"] = QStringLiteral("project");
  root["projectFile"] = nativePath(projectFile);
  root["outputFolder"] = nativePath(session->outFileNameGen.outDir());
  root["project"] = projectObj;
  root["defaults"] = defaultsObj;

  QJsonArray pages;
  int pageIndex = 0;
  for (const PageInfo& page : allPages) {
    ++pageIndex;
    if (pagesSpec && !isPageInSelection(page.id(), &selectedPages)) {
      continue;
    }
    const output::ColorMode mode = stages.outputFilter()->colorMode(page.id());
    QJsonObject pageObj = basePageObject(page, *session, QStringLiteral("file"), mode);
    pageObj["pageIndex"] = pageIndex;

    // 1. fixOrientation
    {
      QJsonObject fo;
      fo["rotation"] = stages.fixOrientationFilter()->settings()->getRotationFor(page.imageId()).toDegrees();
      pageObj["fixOrientation"] = fo;
    }

    // 2. pageSplit
    {
      const page_split::Settings::Record splitRecord
          = stages.pageSplitFilter()->settings()->getPageRecord(page.imageId());
      QJsonObject ps;
      ps["layoutType"] = layoutTypeName(splitRecord.combinedLayoutType());
      if (const page_split::Params* splitParams = splitRecord.params()) {
        ps["layoutType"] = pageLayoutTypeName(splitParams->pageLayout().type());
        ps["mode"] = autoManualModeName(splitParams->splitLineMode());
        const QRectF bounds = splitParams->pageLayout().uncutOutline().boundingRect();
        const int numCutters = splitParams->pageLayout().numCutters();
        if ((numCutters > 0) && (bounds.width() > 0.0) && (bounds.height() > 0.0)) {
          QJsonArray lines;
          for (int i = 0; i < numCutters; ++i) {
            const QLineF line = splitParams->pageLayout().inscribedCutterLine(i);
            QJsonObject p1;
            p1["x"] = (line.p1().x() - bounds.left()) / bounds.width();
            p1["y"] = (line.p1().y() - bounds.top()) / bounds.height();
            QJsonObject p2;
            p2["x"] = (line.p2().x() - bounds.left()) / bounds.width();
            p2["y"] = (line.p2().y() - bounds.top()) / bounds.height();
            QJsonObject lineObj;
            lineObj["p1"] = p1;
            lineObj["p2"] = p2;
            lines.append(lineObj);
          }
          ps["splitLines"] = lines;
        }
      }
      pageObj["pageSplit"] = ps;
    }

    // 3. deskew (GUI sign convention)
    if (const std::unique_ptr<deskew::Params> dkParams = stages.deskewFilter()->settings()->getPageParams(page.id())) {
      QJsonObject dk;
      dk["mode"] = autoManualModeName(dkParams->mode());
      dk["angleDeg"] = deskew::degreesToSpinBox(dkParams->deskewAngle());
      dk["obliqueDeg"] = dkParams->obliqueAngle();
      pageObj["deskew"] = dk;
    }

    // 4. selectContent (relative 0..1 coordinates in step space, D-16)
    if (const std::unique_ptr<select_content::Params> scParams
        = stages.selectContentFilter()->settings()->getPageParams(page.id())) {
      QJsonObject sc;
      sc["mode"] = autoManualModeName(scParams->contentDetectionMode());
      const QRectF contentRect = scParams->contentRect();
      const QRectF pageRect = scParams->pageRect();
      if (!contentRect.isEmpty() && (pageRect.width() > 0.0) && (pageRect.height() > 0.0)) {
        QJsonObject box;
        box["x"] = (contentRect.left() - pageRect.left()) / pageRect.width();
        box["y"] = (contentRect.top() - pageRect.top()) / pageRect.height();
        box["w"] = contentRect.width() / pageRect.width();
        box["h"] = contentRect.height() / pageRect.height();
        sc["contentBox"] = box;
      }
      if (!contentRect.isEmpty()) {
        sc["widthMM"] = scParams->contentSizeMM().width();
        sc["heightMM"] = scParams->contentSizeMM().height();
      }
      pageObj["selectContent"] = sc;
    }

    // 5. margins
    if (const std::unique_ptr<page_layout::Params> plParams
        = stages.pageLayoutFilter()->settings()->getPageParams(page.id())) {
      QJsonObject mg;
      const Margins& m = plParams->hardMarginsMM();
      mg["top"] = m.top();
      mg["bottom"] = m.bottom();
      mg["left"] = m.left();
      mg["right"] = m.right();
      mg["autoMargins"] = plParams->isAutoMarginsEnabled();
      mg["alignment"] = alignmentObject(plParams->alignment());
      pageObj["margins"] = mg;
    }

    // 6. output
    {
      const output::Filter::PageSettingsSummary outSummary = stages.outputFilter()->pageSettingsSummary(page.id());
      QJsonObject op;
      op["dpi"] = outSummary.dpiX;
      if (outSummary.dpiY != outSummary.dpiX) {
        op["dpiY"] = outSummary.dpiY;
      }
      op["colorMode"] = colorModeName(outSummary.colorMode);
      op["binarizationMethod"] = outSummary.binarizationMethod;
      op["thresholdAdjustment"] = outSummary.thresholdAdjustment;
      op["despeckleLevel"] = outSummary.despeckleLevel;
      op["dewarpingMode"] = outSummary.dewarpingMode;
      pageObj["output"] = op;
    }

    pages.append(pageObj);
  }
  root["pages"] = pages;

  out << QJsonDocument(root).toJson(QJsonDocument::Indented);
  return SUCCESS;
}

CommandLineRun::ExitCode CommandLineRun::renderPreview(const PreviewOptions& options,
                                                       QTextStream& out,
                                                       QTextStream& err) {
  if (options.previewFolder.trimmed().isEmpty()) {
    err << tr("The folder after --render-preview is empty.") << Qt::endl;
    return USAGE_ERROR;
  }
  const QString previewDir = QFileInfo(options.previewFolder).absoluteFilePath();
  const QString pathReason = path_names::invalidNewPathReason(previewDir);
  if (!pathReason.isEmpty()) {
    err << pathReason << Qt::endl;
    return USAGE_ERROR;
  }
  if (options.maxSize < 64) {
    err << tr("The size after --preview-size must be at least 64 pixels.") << Qt::endl;
    return USAGE_ERROR;
  }
  if (options.pages) {
    QString specError;
    if (!validatePageSpec(*options.pages, &specError)) {
      err << specError << Qt::endl;
      return USAGE_ERROR;
    }
  }

  ProjectReader::FileResult read = ProjectReader::readFile(options.projectFile);
  if (read.error != ProjectReader::FileError::NONE) {
    err << nativePath(options.projectFile) << ": " << ProjectReader::errorMessage(read.error) << Qt::endl;
    return PROJECT_UNUSABLE;
  }
  std::optional<ProjectSession> session
      = loadExistingProject(*read.reader, err, ProjectSession::LoadMode::WithoutSideEffects);
  if (!session) {
    return PROJECT_UNUSABLE;
  }
  if (projectNeedsRelinking(*session)) {
    err << tr(
        "The output folder or some images of the project are missing, for example because the project was "
        "moved. Open it in ScanTailor OCR, relink it there and save it, then it can be processed here.")
        << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  const PageSequence allPages = session->pages->toPageSequence(PAGE_VIEW);
  std::set<PageId> selectedPages;
  if (options.pages) {
    QString specError;
    if (!resolvePageSpec(*options.pages, allPages, &selectedPages, &specError)) {
      err << specError << Qt::endl;
      return USAGE_ERROR;
    }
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
  for (const PageInfo& page : allPages) {
    ++pageIndex;
    if (options.pages && !isPageInSelection(page.id(), &selectedPages)) {
      continue;
    }
    const PreviewRenderer::Result res = PreviewRenderer::render(*session, page, renderOpts);
    if (!res.ok()) {
      err << pageName(page.id()) << ": " << res.error << Qt::endl;
      anyFailed = true;
      continue;
    }
    const QString stem = QFileInfo(page.imageId().filePath()).completeBaseName();
    QString sideSuffix;
    if (page.id().subPage() == PageId::LEFT_PAGE) {
      sideSuffix = QStringLiteral("_L");
    } else if (page.id().subPage() == PageId::RIGHT_PAGE) {
      sideSuffix = QStringLiteral("_R");
    }
    const QString stepStr = PreviewRenderer::stepName(res.renderedStep);
    const QString fileName
        = QStringLiteral("%1_%2%3_%4.png").arg(pageIndex, 4, 10, QLatin1Char('0')).arg(stem, sideSuffix, stepStr);
    const QString previewPath = QDir(previewDir).filePath(fileName);
    if (!res.image.save(previewPath, "PNG")) {
      err << tr("Unable to write preview image: %1").arg(nativePath(previewPath)) << Qt::endl;
      anyFailed = true;
      continue;
    }
    QJsonObject entry = pageIdentity(page);
    entry["pageIndex"] = pageIndex;
    entry["step"] = stepStr;
    entry["overlay"] = options.overlay && (res.renderedStep != PreviewRenderer::FIX_ORIENTATION)
                       && (res.renderedStep != PreviewRenderer::OUTPUT);
    entry["width"] = res.image.width();
    entry["height"] = res.image.height();
    entry["previewFile"] = nativePath(previewPath);
    previews.append(entry);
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
  if (options.outputFile.trimmed().isEmpty()) {
    err << tr("The file after --render-contact-sheet is empty.") << Qt::endl;
    return USAGE_ERROR;
  }
  const QString outFilePath = QFileInfo(options.outputFile).absoluteFilePath();
  const QString pathReason = path_names::invalidNewPathReason(outFilePath);
  if (!pathReason.isEmpty()) {
    err << pathReason << Qt::endl;
    return USAGE_ERROR;
  }
  if (options.columns < 1) {
    err << tr("The column count after --contact-cols must be at least 1.") << Qt::endl;
    return USAGE_ERROR;
  }
  if (options.tileSize < 64) {
    err << tr("The tile size after --preview-size must be at least 64 pixels.") << Qt::endl;
    return USAGE_ERROR;
  }
  if (options.pages) {
    QString specError;
    if (!validatePageSpec(*options.pages, &specError)) {
      err << specError << Qt::endl;
      return USAGE_ERROR;
    }
  }

  ProjectReader::FileResult read = ProjectReader::readFile(options.projectFile);
  if (read.error != ProjectReader::FileError::NONE) {
    err << nativePath(options.projectFile) << ": " << ProjectReader::errorMessage(read.error) << Qt::endl;
    return PROJECT_UNUSABLE;
  }
  std::optional<ProjectSession> session
      = loadExistingProject(*read.reader, err, ProjectSession::LoadMode::WithoutSideEffects);
  if (!session) {
    return PROJECT_UNUSABLE;
  }
  if (projectNeedsRelinking(*session)) {
    err << tr(
        "The output folder or some images of the project are missing, for example because the project was "
        "moved. Open it in ScanTailor OCR, relink it there and save it, then it can be processed here.")
        << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  const PageSequence allPages = session->pages->toPageSequence(PAGE_VIEW);
  std::set<PageId> selectedPages;
  if (options.pages) {
    QString specError;
    if (!resolvePageSpec(*options.pages, allPages, &selectedPages, &specError)) {
      err << specError << Qt::endl;
      return USAGE_ERROR;
    }
  }

  std::vector<std::pair<int, PageInfo>> targets;
  int pageIndex = 0;
  for (const PageInfo& page : allPages) {
    ++pageIndex;
    if (options.pages && !isPageInSelection(page.id(), &selectedPages)) {
      continue;
    }
    targets.emplace_back(pageIndex, page);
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