// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineInternal.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QTextStream>
#include <algorithm>
#include <filesystem>
#include <map>
#include <utility>
#include <vector>

#include "CliJsonHelpers.h"
#include "ExportJob.h"
#include "ExportPage.h"
#include "ExportStatus.h"
#include "ExportStatusWriter.h"
#include "ImageFileInfo.h"
#include "OcrLanguages.h"
#include "OcrTextOutputs.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PageView.h"
#include "PathNames.h"
#include "ProcessingOptions.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "RunReportWriter.h"
#include "StageSequence.h"

namespace {

using cli_internal::reject;
using cli_internal::selectedOutputs;
using cli_json::pageName;
using cli_json::writeProgressLine;
using page_spec::isPageInSelection;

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

QString normalizedPathKey(const QString& path) {
  // Resolve links in the existing prefix even when the export target does not exist yet.
  const QFileInfo info(path);
  std::error_code error;
  const auto canonical = std::filesystem::weakly_canonical(info.filesystemAbsoluteFilePath(), error);
  const QString resolved = error ? QDir::cleanPath(info.absoluteFilePath()) : QFileInfo(canonical).filePath();
#ifdef Q_OS_WIN
  return resolved.toLower();
#else
  return resolved;
#endif
}

QStringList pathComponents(const QString& path) {
  const QString key = QDir::fromNativeSeparators(normalizedPathKey(path));
  return key.split(QLatin1Char('/'), Qt::SkipEmptyParts);
}

bool isSameOrAncestorPath(const QString& candidateDir, const QString& targetPath) {
  const QStringList dirParts = pathComponents(candidateDir);
  const QStringList targetParts = pathComponents(targetPath);
  if (dirParts.isEmpty() || (dirParts.size() > targetParts.size())) {
    return false;
  }
  for (qsizetype i = 0; i < dirParts.size(); ++i) {
    if (dirParts[i] != targetParts[i]) {
      return false;
    }
  }
  return true;
}

bool validateExportOnlyReportPath(const std::optional<QString>& reportFile, QTextStream& err) {
  if (!reportFile) {
    return true;
  }
  if (reportFile->trimmed().isEmpty()) {
    return reject(
        err, CommandLineRun::tr("The report file could not be written: %1").arg(cli_json::nativePath(*reportFile)));
  }
  const QString reason = path_names::invalidNewPathReason(*reportFile);
  if (!reason.isEmpty()) {
    return reject(err, reason);
  }
  const QFileInfo info(*reportFile);
  if (!info.absoluteDir().exists()) {
    return reject(err, CommandLineRun::tr("The folder of the report file doesn't exist: %1")
                           .arg(cli_json::nativePath(info.absolutePath())));
  }
  if (info.isSymLink() || info.isDir()) {
    return reject(
        err, CommandLineRun::tr("The report file could not be written: %1").arg(cli_json::nativePath(*reportFile)));
  }
  if (info.exists()) {
    return reject(err, CommandLineRun::tr("The report file already exists: %1").arg(cli_json::nativePath(*reportFile)));
  }
  return true;
}

struct FileStamp {
  bool exists = false;
  qint64 size = 0;
  qint64 mtimeMs = 0;

  bool operator==(const FileStamp& other) const {
    return (exists == other.exists) && (size == other.size) && (mtimeMs == other.mtimeMs);
  }
  bool operator!=(const FileStamp& other) const { return !(*this == other); }
};

FileStamp stampFile(const QString& path) {
  const QFileInfo info(path);
  if (!info.exists()) {
    return {};
  }
  return {true, info.size(), info.lastModified().toMSecsSinceEpoch()};
}

std::map<QString, FileStamp> snapshotSourceStamps(const QString& projectFile, const std::vector<ExportPage>& pages) {
  std::map<QString, FileStamp> stamps;
  stamps[projectFile] = stampFile(projectFile);
  for (const ExportPage& page : pages) {
    stamps[page.mainFile()] = stampFile(page.mainFile());
    if (!page.foregroundFile().isEmpty()) {
      stamps[page.foregroundFile()] = stampFile(page.foregroundFile());
    }
    if (!page.backgroundFile().isEmpty()) {
      stamps[page.backgroundFile()] = stampFile(page.backgroundFile());
    }
  }
  return stamps;
}

bool stampsChanged(const std::map<QString, FileStamp>& before) {
  for (const auto& [path, stamp] : before) {
    if (stampFile(path) != stamp) {
      return true;
    }
  }
  return false;
}

QStringList collectMissingDirsToCreate(const QString& targetFolder) {
  QStringList missing;
  QString current = QDir::cleanPath(QFileInfo(targetFolder).absoluteFilePath());
  while (true) {
    const QFileInfo info(current);
    if (info.exists()) {
      break;
    }
    missing.push_back(current);
    const QString parent = QDir::cleanPath(info.absolutePath());
    if (parent == current) {
      break;
    }
    current = parent;
  }
  return missing;
}

void removeEmptyDirs(const QStringList& dirs) {
  for (const QString& dir : dirs) {
    QDir().rmdir(dir);
  }
}

enum class ProtectedPath { None, File, Folder };

struct ProtectedPaths {
  QStringList files;
  QStringList folders;
  QStringList subfolders;

  ProtectedPath conflict(const QString& target, bool isFolder) const {
    const QString key = normalizedPathKey(target);
    const auto overlaps = [&](const QString& path) {
      return isFolder ? isSameOrAncestorPath(target, path) : key == normalizedPathKey(path);
    };
    if (std::any_of(files.cbegin(), files.cend(), overlaps)) {
      return ProtectedPath::File;
    }
    if (std::any_of(folders.cbegin(), folders.cend(), overlaps) || insideProtectedSubfolder(target)) {
      return ProtectedPath::Folder;
    }
    return ProtectedPath::None;
  }

  bool insideProtectedSubfolder(const QString& target) const {
    return std::any_of(subfolders.cbegin(), subfolders.cend(),
                       [&](const QString& folder) { return isSameOrAncestorPath(folder, target); });
  }
};

ProtectedPaths protectedPathsFor(const QString& projectFile, const ProjectSession& session) {
  const QString outDir = session.outFileNameGen.outDir();
  const QDir outRoot(outDir);
  const QStringList protectedSubDirs{
      outRoot.filePath(QStringLiteral("cache")),          outRoot.filePath(QStringLiteral("foreground")),
      outRoot.filePath(QStringLiteral("background")),     outRoot.filePath(QStringLiteral("original_background")),
      outRoot.filePath(QStringLiteral("cache/automask")), outRoot.filePath(QStringLiteral("cache/speckles")),
  };
  const QStringList protectedDirs = QStringList{outDir} + protectedSubDirs;
  QStringList protectedFiles{projectFile};
  for (const ImageFileInfo& img : session.pages->toImageFileInfo()) {
    protectedFiles.push_back(img.fileInfo().filePath());
  }
  for (const PageInfo& pageInfo : session.pages->toPageSequence(PAGE_VIEW)) {
    const OutputPaths outPaths = session.outFileNameGen.pathsFor(pageInfo.id());
    protectedFiles.push_back(outPaths.mainFile);
    protectedFiles.push_back(outPaths.foreground);
    protectedFiles.push_back(outPaths.background);
    protectedFiles.push_back(outPaths.originalBackground);
    protectedFiles.push_back(outPaths.automask);
    protectedFiles.push_back(outPaths.speckles);
  }
  return {std::move(protectedFiles), protectedDirs, protectedSubDirs};
}

bool checkTargetOverlap(const QStringList& fileTargets, const QString& altoDir, bool exportAlto, QTextStream& err) {
  // Ensure selected targets do not overlap with each other.
  for (qsizetype i = 0; i < fileTargets.size(); ++i) {
    const QString keyI = normalizedPathKey(fileTargets[i]);
    for (qsizetype j = i + 1; j < fileTargets.size(); ++j) {
      if (keyI == normalizedPathKey(fileTargets[j])) {
        return reject(err, CommandLineRun::tr("Export targets overlap: %1 and %2.")
                               .arg(cli_json::nativePath(fileTargets[i]), cli_json::nativePath(fileTargets[j])));
      }
    }
    if (exportAlto && isSameOrAncestorPath(altoDir, fileTargets[i])) {
      return reject(err, CommandLineRun::tr("Export targets overlap: %1 and %2.")
                             .arg(cli_json::nativePath(altoDir), cli_json::nativePath(fileTargets[i])));
    }
  }
  return true;
}

bool checkExportOnlyCollisions(const ExportPaths& paths,
                               const ProcessingOptions::Formats& formats,
                               const QString& projectFile,
                               const ProjectSession& session,
                               const std::optional<QString>& reportFile,
                               QTextStream& err) {
  // Check project file and input images (reusing ExportPaths::checkProjectCollision).
  if (exportReplacesProjectFile(paths, formats, projectFile, *session.pages, err)) {
    return false;
  }

  const QStringList fileTargets = paths.selectedFiles(formats);
  if (!checkTargetOverlap(fileTargets, paths.altoDir, formats.alto, err)) {
    return false;
  }

  const ProtectedPaths protectedPaths = protectedPathsFor(projectFile, session);
  for (const QString& target : fileTargets) {
    const auto conflict = protectedPaths.conflict(target, false);
    if (conflict == ProtectedPath::File) {
      return reject(err, CommandLineRun::tr("The export target conflicts with a protected project or output file: %1")
                             .arg(cli_json::nativePath(target)));
    }
    if (conflict == ProtectedPath::Folder) {
      return reject(err, CommandLineRun::tr("The export target conflicts with a protected project or output folder: %1")
                             .arg(cli_json::nativePath(target)));
    }
  }

  if (formats.alto) {
    const auto conflict = protectedPaths.conflict(paths.altoDir, true);
    if (conflict == ProtectedPath::File) {
      return reject(err,
                    CommandLineRun::tr("The ALTO export folder conflicts with a protected project or output file: %1")
                        .arg(cli_json::nativePath(paths.altoDir)));
    }
    if (conflict == ProtectedPath::Folder) {
      return reject(err,
                    CommandLineRun::tr("The ALTO export folder conflicts with a protected project or output folder: %1")
                        .arg(cli_json::nativePath(paths.altoDir)));
    }
  }

  if (reportFile) {
    const QString absReport = QFileInfo(*reportFile).absoluteFilePath();
    const auto conflict = protectedPaths.conflict(absReport, false);
    if (conflict == ProtectedPath::File) {
      return reject(err, CommandLineRun::tr("The report file conflicts with a protected project or output file: %1")
                             .arg(cli_json::nativePath(absReport)));
    }
    if (conflict == ProtectedPath::Folder) {
      return reject(err, CommandLineRun::tr("The report file conflicts with a protected project or output folder: %1")
                             .arg(cli_json::nativePath(absReport)));
    }
    const QString reportKey = normalizedPathKey(absReport);
    for (const QString& target : fileTargets) {
      if (reportKey == normalizedPathKey(target)) {
        return reject(err, CommandLineRun::tr("The report file conflicts with an export target: %1")
                               .arg(cli_json::nativePath(absReport)));
      }
    }
    if (formats.alto && isSameOrAncestorPath(paths.altoDir, absReport)) {
      return reject(err, CommandLineRun::tr("The report file conflicts with the ALTO export folder: %1")
                             .arg(cli_json::nativePath(absReport)));
    }
  }

  return true;
}

bool checkExistingExportOnlyTargets(const ExportPaths& paths,
                                    const ProcessingOptions::Formats& formats,
                                    const bool overwrite,
                                    QTextStream& err) {
  QStringList existing;
  const auto selectedFiles = paths.selectedFiles(formats);
  for (const QString& file : selectedFiles) {
    const QFileInfo info(file);
    if (!info.exists() && !info.isSymLink()) {
      continue;
    }
    if (!overwrite) {
      existing.push_back(cli_json::nativePath(file));
      continue;
    }
    if (info.isSymLink() || info.isDir()) {
      return reject(err, CommandLineRun::tr("Cannot overwrite a folder or symbolic link as an export file: %1")
                             .arg(cli_json::nativePath(file)));
    }
    if (!QFile(file).permissions().testFlag(QFileDevice::WriteUser)) {
      return reject(err,
                    CommandLineRun::tr("Cannot overwrite read-only export file: %1").arg(cli_json::nativePath(file)));
    }
  }
  if (formats.alto) {
    const QFileInfo info(paths.altoDir);
    if (info.exists() || info.isSymLink()) {
      if (!overwrite) {
        existing.push_back(cli_json::nativePath(paths.altoDir));
      } else if (info.isSymLink() || !info.isDir()) {
        return reject(err, CommandLineRun::tr("Cannot overwrite a file or symbolic link as an ALTO folder: %1")
                               .arg(cli_json::nativePath(paths.altoDir)));
      } else if (!OcrTextOutputs::holdsOnlyAltoFiles(paths.altoDir)) {
        return reject(err, OcrTextOutputs::foreignFilesInFolderMessage(paths.altoDir));
      }
    }
  }
  if (!existing.isEmpty()) {
    return reject(err, CommandLineRun::tr("Export targets already exist (pass --overwrite to replace them): %1")
                           .arg(existing.join(QStringLiteral(", "))));
  }
  return true;
}

CommandLineRun::ExitCode finalizeExportOnly(const CommandLineRun::ExportOnlyOptions& options,
                                            const QString& absProjectFile,
                                            const ProjectSession& session,
                                            const std::set<PageId>* selectedPages,
                                            const run_report::ExportOnlyMeta& meta,
                                            const QStringList& exportedFiles,
                                            CommandLineRun::ExitCode exitCode,
                                            QTextStream& err,
                                            QTextStream* progressJson) {
  if (options.reportFile) {
    CommandLineRun::Options reportOpts;
    reportOpts.projectFile = absProjectFile;
    reportOpts.lastStep = CommandLineRun::Options::EXPORT;
    reportOpts.saveProject = false;
    reportOpts.reportFile = options.reportFile;
    const std::set<PageId> emptyPages;
    const std::set<ImageId> emptyImages;
    const QStringList emptyStrings;
    const std::vector<std::pair<PageId, output::ColorMode>> emptyColors;
    const std::vector<std::pair<ImageId, fix_orientation::OrientationDetection::PageResult>> emptyOrientations;
    const std::vector<StageSequence::PageFailure> emptyFailures;
    const run_report::ReportData reportData{absProjectFile,
                                            QString(),
                                            reportOpts,
                                            exitCode,
                                            exitCode == CommandLineRun::CANCELLED,
                                            session,
                                            selectedPages,
                                            false,
                                            emptyPages,
                                            emptyStrings,
                                            emptyColors,
                                            emptyOrientations,
                                            exportedFiles,
                                            emptyFailures,
                                            emptyStrings,
                                            emptyImages,
                                            &meta};
    if (!run_report::writeReportFile(*options.reportFile, reportData, err, /*allowOverwrite=*/false)
        && (exitCode == CommandLineRun::SUCCESS)) {
      exitCode = CommandLineRun::EXPORT_FAILED;
    }
  }
  if (progressJson) {
    QJsonObject runEnd;
    runEnd["exitCode"] = static_cast<int>(exitCode);
    runEnd["exports"] = QJsonArray::fromStringList(exportedFiles);
    runEnd["passedOver"] = QJsonArray();
    writeProgressLine(*progressJson, QStringLiteral("run-end"), runEnd);
  }
  return exitCode;
}

}  // namespace

namespace cli_internal {

bool setUpOcrForExport(const ProcessingOptions& project, ExportOptions* options, QTextStream& err) {
  return setUpOcr(project, options, err);
}

CommandLineRun::ExitCode runExportJob(std::vector<ExportPage> pages,
                                      const ExportPaths& paths,
                                      const ExportOptions& options,
                                      QTextStream& out,
                                      QTextStream& err,
                                      const std::atomic<bool>& cancel,
                                      QTextStream* progressJson,
                                      QStringList* publishedOutputsOut) {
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

  if (publishedOutputsOut) {
    *publishedOutputsOut = job.publishedOutputs();
  }
  if (job.succeeded()) {
    out << CommandLineRun::tr("Created: %1").arg(describeOutputs(paths, options.formats)) << Qt::endl;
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

/** The files the chosen formats create, for telling the user and for the report. */
QStringList selectedOutputs(const ExportPaths& paths, const ProcessingOptions::Formats& formats) {
  QStringList outputs = paths.selectedOutputs(formats);
  for (QString& path : outputs) {
    path = cli_json::nativePath(path);
  }
  return outputs;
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
  if (!setUpOcrForExport(project, &options, err)) {
    return CommandLineRun::EXPORT_FAILED;
  }

  return runExportJob(std::move(pages), paths, options, out, err, cancel, progressJson);
}

}  // namespace cli_internal

namespace {
bool validateExportOnlyOptions(const CommandLineRun::ExportOnlyOptions& options,
                               std::optional<ProcessingOptions::Formats>& overrideFormats,
                               QTextStream& err) {
  if (options.projectFile.trimmed().isEmpty()) {
    err << CommandLineRun::tr("The project file path is empty.") << Qt::endl;
    return false;
  }
  if (!options.projectFile.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    err << CommandLineRun::tr("The project file must end with .ScanTailor: %1").arg(options.projectFile) << Qt::endl;
    return false;
  }
  if (options.threads && (*options.threads < 1)) {
    err << CommandLineRun::tr("The number of threads after --threads is too small; it must be at least 1.") << Qt::endl;
    return false;
  }
  if (!validateExportOnlyReportPath(options.reportFile, err)) {
    return false;
  }
  if (options.formats) {
    ProcessingOptions::Formats parsed;
    if (!CommandLineRun::parseFormats(*options.formats, &parsed)) {
      err << CommandLineRun::tr("The list after --export-formats may only hold pdf, txt, hocr and alto: %1")
                 .arg(*options.formats)
          << Qt::endl;
      return false;
    }
    overrideFormats = parsed;
  }

  return true;
}

std::vector<ExportPage> collectExportPages(const ExportStatus& status, run_report::ExportOnlyMeta& meta) {
  std::vector<ExportPage> exportPages;
  exportPages.reserve(status.pages.size());
  for (const ExportStatus::PageEntry& entry : status.pages) {
    meta.pageStatuses[entry.exportPage.pageId()] = entry.exportPage.status();
    meta.pageStatusReasons[entry.exportPage.pageId()] = entry.exportPage.statusReason();
    exportPages.push_back(entry.exportPage);
  }

  return exportPages;
}

bool hasOutdatedOrUnverifiable(const ExportStatus::Summary& summary) {
  return summary.outdated > 0 || summary.unverifiable > 0;
}

bool checkExportPages(const ExportStatus::Summary& summary,
                      const std::vector<ExportPage>& exportPages,
                      bool allowOutdated,
                      QTextStream& err) {
  // Check page status gates before touching the filesystem or OCR directories.
  if (summary.missing > 0) {
    for (const ExportPage& page : exportPages) {
      if (page.status() == ExportPage::Status::MISSING) {
        const QString detail = page.statusReason().isEmpty() ? QStringLiteral("file-missing") : page.statusReason();
        err << CommandLineRun::tr("%1: Output file is missing or unreadable (%2).").arg(pageName(page.pageId()), detail)
            << Qt::endl;
      }
    }
    return false;
  }

  if (hasOutdatedOrUnverifiable(summary) && !allowOutdated) {
    for (const ExportPage& page : exportPages) {
      if ((page.status() == ExportPage::Status::OUTDATED) || (page.status() == ExportPage::Status::UNVERIFIABLE)) {
        const QString st = export_status::statusName(page.status());
        const QString detail = page.statusReason().isEmpty() ? st : page.statusReason();
        err << CommandLineRun::tr("%1: Output file is %2 (%3). Pass --allow-outdated to export existing files anyway.")
                   .arg(pageName(page.pageId()), st, detail)
            << Qt::endl;
      }
    }
    return false;
  }

  return true;
}

bool checkWritableExportFolder(const QString& exportFolder, QTextStream& err) {
  // Concretely verify export folder writability now that all read-only checks passed.
  if (!path_names::canCreateOrWriteDir(exportFolder)) {
    if (QFileInfo(exportFolder).isDir()) {
      err << CommandLineRun::tr("The export folder can't be written to: %1").arg(cli_json::nativePath(exportFolder))
          << Qt::endl;
    } else {
      err << CommandLineRun::tr("Unable to create the export folder: %1").arg(cli_json::nativePath(exportFolder))
          << Qt::endl;
    }
    return false;
  }

  return true;
}

bool prepareExportOnlyOcr(const ExportStatus::OcrStatus& ocr,
                          const ProcessingOptions& project,
                          ExportOptions& exportOptions,
                          QTextStream& err) {
  if (!ocr.required) {
    return true;
  }
  if (ocr.wouldGatherFiles) {
    err << CommandLineRun::tr(
        "Note: copying OCR language files into the user tessdata directory because they are spread across "
        "multiple folders.")
        << Qt::endl;
  }

  return cli_internal::setUpOcrForExport(project, &exportOptions, err);
}
}  // namespace

CommandLineRun::ExitCode CommandLineRun::exportOnly(const ExportOnlyOptions& options,
                                                    QTextStream& out,
                                                    QTextStream& err,
                                                    const std::atomic<bool>& cancel,
                                                    QTextStream* progressJson) {
  std::optional<ProcessingOptions::Formats> overrideFormats;
  if (!validateExportOnlyOptions(options, overrideFormats, err)) {
    return USAGE_ERROR;
  }

  const QString absProjectFile = QFileInfo(options.projectFile).absoluteFilePath();
  QString exportFolder;
  QString exportBase;
  if (!cli_internal::resolveExportTarget(absProjectFile, options.exportDir, options.exportName, &exportFolder, nullptr,
                                         &exportBase, err)) {
    return USAGE_ERROR;
  }

  const FileStamp projectStampAtStart = stampFile(absProjectFile);
  std::set<PageId> selectedPages;
  ExitCode earlyExit = SUCCESS;
  const std::optional<ProjectSession> session
      = cli_internal::openReadOnlySession(absProjectFile, options.pages, err, &selectedPages, &earlyExit);
  if (!session) {
    return earlyExit;
  }
  const std::set<PageId>* selectedPagesPtr = options.pages ? &selectedPages : nullptr;

  const ProcessingOptions& project = *session->stages->processingOptions();
  const ProcessingOptions::Formats formats = overrideFormats ? *overrideFormats : project.formats;
  if (!formats.any()) {
    err << tr(
        "The project has no format ticked. Tick one in ScanTailor OCR, in the Export step, or name them "
        "with --export-formats.")
        << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  const ExportPaths exportPaths = ExportPaths::fromBase(exportBase);
  if (!checkExportOnlyCollisions(exportPaths, formats, absProjectFile, *session, options.reportFile, err)) {
    return USAGE_ERROR;
  }

  // Re-evaluate freshness and prerequisites immediately before exporting (strictly read-only).
  const ExportStatus status = ExportStatus::evaluate(absProjectFile, *session, selectedPagesPtr, exportBase, formats);

  run_report::ExportOnlyMeta meta;
  meta.allowOutdated = options.allowOutdated;
  meta.overwrite = options.overwrite;
  meta.summary = status.summary;
  auto exportPages = collectExportPages(status, meta);
  const auto finish = [&](ExitCode code, const QStringList& files = {}) {
    return finalizeExportOnly(options, absProjectFile, *session, selectedPagesPtr, meta, files, code, err,
                              progressJson);
  };

  if (status.summary.selectedPages == 0) {
    err << tr("No pages are selected for export.") << Qt::endl;
    return PROJECT_UNUSABLE;
  }

  if (!checkExportPages(status.summary, exportPages, options.allowOutdated, err)) {
    return finish(EXPORT_FAILED);
  }

  // Existing-target overwrite gate is strictly separate from --allow-outdated.
  if (!checkExistingExportOnlyTargets(exportPaths, formats, options.overwrite, err)) {
    return finish(EXPORT_FAILED);
  }

  // Check OCR language availability before any write probes or folder creation.
  if (status.ocr.required && !checkOcrLanguages(status.ocr.languages, err)) {
    return PROJECT_UNUSABLE;
  }

  if (!checkWritableExportFolder(exportFolder, err)) {
    return finish(EXPORT_FAILED);
  }

  if (cancel) {
    err << tr("Canceled. Nothing was exported.") << Qt::endl;
    return finish(CANCELLED);
  }

  if (hasOutdatedOrUnverifiable(status.summary)) {
    err << tr("Warning: exporting existing output files with --allow-outdated (%1 outdated, %2 unverifiable).")
               .arg(status.summary.outdated)
               .arg(status.summary.unverifiable)
        << Qt::endl;
  }

  // Snapshot source and output timestamps before OCR setup and export job.
  std::map<QString, FileStamp> sourceStamps = snapshotSourceStamps(absProjectFile, exportPages);
  sourceStamps[absProjectFile] = projectStampAtStart;

  ExportOptions exportOptions = ExportOptions::fromProject(project);
  exportOptions.formats = formats;
  exportOptions.allowOverwrite = options.overwrite;
  const cli_internal::ThreadBudgetGuard threadBudgetGuard(options.threads);
  exportOptions.threadCount = options.threads ? *options.threads : ExportJob::defaultThreadCount();

  if (!prepareExportOnlyOcr(status.ocr, project, exportOptions, err)) {
    return finish(EXPORT_FAILED);
  }

  if (cancel) {
    err << tr("Canceled. Nothing was exported.") << Qt::endl;
    return finish(CANCELLED);
  }

  if (stampsChanged(sourceStamps)) {
    meta.sourcesChangedDuringExport = true;
    err << tr("The project file or one of its output files changed before the export started. Please retry.")
        << Qt::endl;
    return finish(EXPORT_FAILED);
  }

  const QStringList createdDirs = collectMissingDirsToCreate(exportFolder);
  if (!QFileInfo(exportFolder).isDir() && !QDir().mkpath(exportFolder)) {
    err << tr("Unable to create the export folder: %1").arg(cli_json::nativePath(exportFolder)) << Qt::endl;
    return finish(EXPORT_FAILED);
  }

  out << tr("The export will create: %1").arg(describeOutputs(exportPaths, formats)) << Qt::endl;
  QStringList exportedFiles;
  ExitCode exitCode = cli_internal::runExportJob(std::move(exportPages), exportPaths, exportOptions, out, err, cancel,
                                                 progressJson, &exportedFiles);

  if (stampsChanged(sourceStamps)) {
    meta.sourcesChangedDuringExport = true;
    err << tr("Warning: the project file or one of its output files changed while the export was running.") << Qt::endl;
  }

  if (exitCode != SUCCESS) {
    removeEmptyDirs(createdDirs);
  }

  return finish(exitCode, exportedFiles);
}
