// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <utility>
#include <vector>

#include "AbstractRelinker.h"
#include "CliJsonHelpers.h"
#include "CommandLineInternal.h"
#include "DefaultParamsProfileManager.h"
#include "DefaultParamsProvider.h"
#include "ExportJob.h"
#include "ExportStatus.h"
#include "ExportStatusWriter.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PageView.h"
#include "PathNames.h"
#include "ProjectFiles.h"
#include "ProjectInfoWriter.h"
#include "ProjectLock.h"
#include "ProjectPages.h"
#include "ProjectProfile.h"
#include "ProjectReader.h"
#include "ProjectRelinker.h"
#include "RelinkablePath.h"

namespace {

using cli_internal::checkProjectTarget;
using cli_internal::checkReadableProject;
using cli_internal::openReadOnlySession;
using cli_internal::profileManager;
using cli_internal::projectNotSavableMessage;
using cli_internal::readProject;
using cli_internal::reject;
using cli_internal::validateSaveAsTarget;
using cli_json::nativePath;
using cli_json::pageIdentity;
using cli_json::pageName;
using page_spec::isPageInSelection;

/** Validates PreviewOptions and resolves the target preview directory. */
bool validatePreviewOptions(const CommandLineRun::PreviewOptions& options, QString* previewDir, QTextStream& err) {
  if (options.previewFolder.trimmed().isEmpty()) {
    return reject(err, CommandLineRun::tr("The folder after --render-preview is empty."));
  }
  *previewDir = QFileInfo(options.previewFolder).absoluteFilePath();
  const QString pathReason = path_names::invalidNewPathReason(*previewDir);
  if (!pathReason.isEmpty()) {
    return reject(err, pathReason);
  }
  if (options.maxSize < 64) {
    return reject(err, CommandLineRun::tr("The size after --preview-size must be at least 64 pixels."));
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
    return reject(err, CommandLineRun::tr("The file after --render-contact-sheet is empty."));
  }
  *outFilePath = QFileInfo(options.outputFile).absoluteFilePath();
  const QString pathReason = path_names::invalidNewPathReason(*outFilePath);
  if (!pathReason.isEmpty()) {
    return reject(err, pathReason);
  }
  if (options.columns < 1) {
    return reject(err, CommandLineRun::tr("The column count after --contact-cols must be at least 1."));
  }
  if (options.tileSize < 64) {
    return reject(err, CommandLineRun::tr("The tile size after --preview-size must be at least 64 pixels."));
  }
  return true;
}

/** Validates RelinkOptions before accessing the project file. */
bool validateRelinkOptions(const CommandLineRun::RelinkOptions& options, QTextStream& err) {
  if (options.projectFile.trimmed().isEmpty()) {
    return reject(err, CommandLineRun::tr("The project file path is empty."));
  }
  if (!options.projectFile.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    return reject(err, CommandLineRun::tr("The project file must end with .ScanTailor: %1").arg(options.projectFile));
  }
  if (!validateSaveAsTarget(options.saveAs, options.saveProject, err)) {
    return false;
  }
  if (options.outputFolder) {
    if (options.outputFolder->trimmed().isEmpty()) {
      return reject(err, CommandLineRun::tr("The folder after --output-folder is empty."));
    }
    const QString absOut = QFileInfo(*options.outputFolder).absoluteFilePath();
    const QFileInfo outInfo(absOut);
    if (outInfo.exists() && !outInfo.isDir()) {
      return reject(err, CommandLineRun::tr("The output folder can't be written to: %1").arg(nativePath(absOut)));
    }
    const QString reason = path_names::invalidNewPathReason(absOut);
    if (!reason.isEmpty()) {
      return reject(err, reason);
    }
  }
  for (const auto& [oldPrefix, newPrefix] : options.prefixMappings) {
    if (oldPrefix.trimmed().isEmpty() || newPrefix.trimmed().isEmpty()) {
      return reject(err, CommandLineRun::tr("Relink prefix mappings must have non-empty old and new paths."));
    }
    if (RelinkablePath::normalize(oldPrefix).isEmpty() || RelinkablePath::normalize(newPrefix).isEmpty()
        || !QDir::isAbsolutePath(newPrefix)) {
      return reject(err,
                    CommandLineRun::tr("Invalid path in --relink-prefix mapping: %1=%2").arg(oldPrefix, newPrefix));
    }
  }
  return true;
}

}  // namespace

CommandLineRun::ExitCode CommandLineRun::profileList(QTextStream& out, QTextStream&, const QString& profileDir) {
  QJsonObject root;
  root["schemaVersion"] = 1;

  // The profile a run without --profile takes, only when it is readable.
  const std::optional<QString> programProfile = DefaultParamsProvider::getInstance().readableProfileName();
  if (programProfile) {
    root["profile"] = *programProfile;
  }

  QJsonArray profiles;
  const std::unique_ptr<DefaultParamsProfileManager> manager = profileManager(profileDir);
  for (const DefaultParamsProfileManager::ProfileEntry& item : manager->listAvailableProfiles()) {
    QJsonObject entry;
    entry["name"] = item.name;
    entry["source"] = item.builtin ? QStringLiteral("built-in") : QStringLiteral("file");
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

CommandLineRun::ExitCode CommandLineRun::exportStatus(const ExportStatusOptions& options,
                                                      QTextStream& out,
                                                      QTextStream& err) {
  if (options.projectFile.trimmed().isEmpty()) {
    err << tr("The project file path is empty.") << Qt::endl;
    return USAGE_ERROR;
  }
  if (!options.projectFile.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    err << tr("The project file must end with .ScanTailor: %1").arg(options.projectFile) << Qt::endl;
    return USAGE_ERROR;
  }
  if (options.exportDir && options.exportDir->trimmed().isEmpty()) {
    err << tr("The folder after --export-folder is empty.") << Qt::endl;
    return USAGE_ERROR;
  }
  if (options.exportName && options.exportName->trimmed().isEmpty()) {
    err << tr("The name after --export-name is empty.") << Qt::endl;
    return USAGE_ERROR;
  }
  std::optional<ProcessingOptions::Formats> overrideFormats;
  if (options.formats) {
    ProcessingOptions::Formats parsed;
    if (!parseFormats(*options.formats, &parsed)) {
      err << tr("The list after --export-formats may only hold pdf, txt, hocr and alto: %1").arg(*options.formats)
          << Qt::endl;
      return USAGE_ERROR;
    }
    overrideFormats = parsed;
  }

  const QString absProjectFile = QFileInfo(options.projectFile).absoluteFilePath();
  const QFileInfo defaultBase(project_files::defaultExportBase(absProjectFile, QString()));
  const QString name = ExportPaths::nameFromInput(options.exportName ? *options.exportName : defaultBase.fileName());
  const QString folder = options.exportDir ? QFileInfo(*options.exportDir).absoluteFilePath() : defaultBase.path();
  QString pathReason = path_names::invalidNameReason(name);
  if (pathReason.isEmpty()) {
    pathReason = path_names::invalidNewPathReason(folder);
  }
  if (!pathReason.isEmpty()) {
    err << pathReason << Qt::endl;
    return USAGE_ERROR;
  }

  std::set<PageId> selectedPages;
  ExitCode earlyExit = SUCCESS;
  const std::optional<ProjectSession> session
      = openReadOnlySession(absProjectFile, options.pages, err, &selectedPages, &earlyExit);
  if (!session) {
    return earlyExit;
  }

  const ProcessingOptions::Formats formats
      = overrideFormats ? *overrideFormats : session->stages->processingOptions()->formats;
  const QString exportBase = QDir(folder).filePath(name);
  const ExportStatus status
      = ExportStatus::evaluate(absProjectFile, *session, options.pages ? &selectedPages : nullptr, exportBase, formats);
  export_status::writeExportStatus(status, out);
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
    if (!checkProjectTarget(targetProjectFile, err)) {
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

  const auto reader = readProject(options.projectFile, err);
  if (!reader) {
    return PROJECT_UNUSABLE;
  }
  if (!checkReadableProject(*reader, false, err)) {
    return PROJECT_UNUSABLE;
  }

  ProjectSession session
      = ProjectSession::load(*reader, ProjectProfile(), ProjectSession::LoadMode::WithoutSideEffects, false);

  ProjectRelinker relinker;
  session.pages->listRelinkablePaths([&](const RelinkablePath& path) { relinker(path); });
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
  session.performRelinking(*abstractRelinker, false);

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
