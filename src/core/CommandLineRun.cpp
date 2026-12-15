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
#include <CoreUtils.h>
#include <DefaultParamsProfileManager.h>
#include <DefaultParamsProvider.h>
#include <Dpi.h>
#include <NullTaskStatus.h>
#include <PageView.h>
#include <SmartFilenameOrdering.h>

#include "BeforeOrAfter.h"
#include "CliJsonHelpers.h"
#include "CommandLineInternal.h"
#include "DefaultParams.h"
#include "ExportJob.h"
#include "ImageFileInfo.h"
#include "OcrLanguages.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PathNames.h"
#include "ProcessingOptions.h"
#include "ProjectEditApplier.h"
#include "ProjectFiles.h"
#include "ProjectLock.h"
#include "ProjectPages.h"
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
using cli_internal::loadExistingProject;
using cli_internal::profileManager;
using cli_internal::projectNotSavableMessage;
using cli_internal::readProject;
using cli_internal::reject;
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
  images.removeIf([](const QFileInfo& file) { return file.isHidden(); });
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
  if (QFileInfo(projectFile).exists()) {
    return reject(
        err, CommandLineRun::tr("The project file exists: %1. Run scantailor-ocr-cli with it to process the project.")
                 .arg(nativePath(projectFile)));
  }
  return checkProjectTarget(projectFile, err);
}

/** Loads a profile passed via --profile (either a .stp file or a built-in/named profile). */
bool loadNamedOrFileProfile(const CommandLineRun::Options& options,
                            QTextStream& err,
                            DefaultParams* startValues,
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
                        DefaultParams* startValues,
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
    *startValues = DefaultParamsProvider::getInstance().getParams();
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
        return reject(err, CommandLineRun::tr("The DPI value %1 is red for the image %2: it is missing or too small to "
                                              "process.")
                               .arg(core::CoreUtils::dpiText(dpi.horizontal()))
                               .arg(nativePath(file.fileInfo().absoluteFilePath())));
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
  const std::shared_ptr<ProjectPages> pages = ProjectPages::createNew(files, startValues.pageSplit.pageOrder);
  const ProjectSession::LoadMode loadMode
      = (options.saveProject || (options.lastStep >= CommandLineRun::Options::OUTPUT))
            ? ProjectSession::LoadMode::Normal
            : ProjectSession::LoadMode::WithoutSideEffects;
  return ProjectSession::createNew(pages, *outDir, inputDir, startValues, false, loadMode);
}

/** The files the chosen formats create, for telling the user and for the report. */
QStringList selectedOutputs(const ExportPaths& paths, const ProcessingOptions::Formats& formats) {
  QStringList outputs = paths.selectedOutputs(formats);
  for (QString& path : outputs) {
    path = nativePath(path);
  }
  return outputs;
}

/** What the export of \p formats creates, for telling the user. */
QString describeOutputs(const ExportPaths& paths, const ProcessingOptions::Formats& formats) {
  return selectedOutputs(paths, formats).join(QStringLiteral(", "));
}

/**
 * Whether the export would replace the project file or one of its images, e.g. after a typing error.
 * If so, it tells \p err which file it is.
 */
bool exportReplacesProjectFile(const ExportPaths& paths,
                               const ProcessingOptions::Formats& formats,
                               const QString& projectFile,
                               const ProjectPages& pages,
                               QTextStream& err) {
  const ExportPaths::ProjectCollision collision = paths.checkProjectCollision(formats, projectFile, &pages);
  if (collision.exists()) {
    err << ExportPaths::collisionMessage(collision) << Qt::endl;
    return true;
  }
  return false;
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
    return reject(
        err, CommandLineRun::tr("The languages %1 of the project aren't installed on this computer. Download them in "
                                "ScanTailor OCR, in the Export step with \"More languages\", or turn them off there.")
                 .arg(names.join(QStringLiteral(", "))));
  }
  if (languages.isEmpty()) {
    return reject(err, noOcrLanguageMessage());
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
      return reject(err, noOcrLanguageMessage());
    case ExportOptions::OcrSetup::NOT_GATHERED:
      err << ExportOptions::ocrNotGatheredMessage(error) << Qt::endl;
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
  return ProjectSession::load(reader, DefaultParams(), mode, false);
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
