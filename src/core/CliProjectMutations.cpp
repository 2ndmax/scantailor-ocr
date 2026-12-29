// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineInternal.h"

#include <PageView.h>

#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>
#include <utility>
#include <vector>

#include "BeforeOrAfter.h"
#include "CliJsonHelpers.h"
#include "ImageFileInfo.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "ProjectFiles.h"
#include "ProjectPages.h"

namespace {

using cli_json::nativePath;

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
      return cli_internal::reject(
          err, CommandLineRun::tr("Image index out of range in insert anchor: %1 (project has %2 image(s)).")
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
    return cli_internal::reject(err, CommandLineRun::tr("No image in the project matches \"%1\".").arg(trimmed));
  }
  if (matches.size() > 1) {
    return cli_internal::reject(
        err, CommandLineRun::tr(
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
    std::optional<ImageFileInfo> loaded = cli_internal::loadSingleFolderImage(fileInfo, err);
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

}  // namespace

namespace cli_internal {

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
      for (const QString& path : std::as_const(insertFixedFiles)) {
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

}  // namespace cli_internal
