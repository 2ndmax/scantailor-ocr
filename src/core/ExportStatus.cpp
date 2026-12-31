// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportStatus.h"

#include <QDir>
#include <QFileInfo>
#include <map>

#include "OcrLanguages.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PageView.h"
#include "PathNames.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "StageSequence.h"

namespace {

bool isValidExistingOrCreatableFolder(const QString& folder,
                                      bool* exists,
                                      QString* writableState,
                                      std::optional<bool>* writable) {
  const QFileInfo info(folder);
  *exists = info.exists();
  if (!path_names::invalidNewPathReason(folder).isEmpty()) {
    *writableState = QStringLiteral("invalid-path");
    *writable = false;
    return false;
  }
  if (*exists && !info.isDir()) {
    *writableState = QStringLiteral("not-a-directory");
    *writable = false;
    return false;
  }
  // Check nearest existing ancestor when the target folder does not exist yet.
  if (!*exists) {
    QString current = QDir::cleanPath(info.absoluteFilePath());
    while (true) {
      const QFileInfo ancestor(current);
      if (ancestor.exists()) {
        if (!ancestor.isDir()) {
          *writableState = QStringLiteral("not-a-directory");
          *writable = false;
          return false;
        }
        break;
      }
      const QString parent = QDir::cleanPath(ancestor.absolutePath());
      if (parent == current) {
        break;
      }
      current = parent;
    }
  }
  // Never run write probes (isWritableDir / canCreateOrWriteDir) in read-only export status.
  *writableState = QStringLiteral("unknown");
  *writable = std::nullopt;
  return true;
}

ExportStatus::TargetStatus evaluateTargets(const QString& projectFile,
                                           const ProjectSession& session,
                                           const QString& exportBase,
                                           const ProcessingOptions::Formats& formats) {
  ExportStatus::TargetStatus target;
  target.exportBase = exportBase;
  const QFileInfo baseInfo(exportBase);
  target.exportFolder = baseInfo.path();

  const ExportPaths paths = ExportPaths::fromBase(exportBase);
  target.outputs = paths.selectedOutputs(formats);

  isValidExistingOrCreatableFolder(target.exportFolder, &target.folderExists, &target.folderWritableState,
                                   &target.folderWritable);

  const auto selectedFiles = paths.selectedFiles(formats);
  for (const QString& file : selectedFiles) {
    const QFileInfo info(file);
    if (info.exists() || info.isSymLink()) {
      ExportStatus::ExistingTarget item;
      item.path = file;
      item.isDir = info.isDir();
      if (item.isDir) {
        item.fileCount = static_cast<int>(QDir(file).entryList(QDir::Files | QDir::Hidden).size());
      }
      target.existing.push_back(std::move(item));
    }
  }
  if (formats.alto) {
    const QFileInfo info(paths.altoDir);
    if (info.exists() || info.isSymLink()) {
      ExportStatus::ExistingTarget item;
      item.path = paths.altoDir;
      item.isDir = info.isDir();
      if (item.isDir) {
        item.fileCount = static_cast<int>(QDir(paths.altoDir).entryList(QDir::Files | QDir::Hidden).size());
      }
      target.existing.push_back(std::move(item));
    }
  }

  target.projectCollision = paths.checkProjectCollision(formats, projectFile, session.pages.get());
  return target;
}

ExportStatus::OcrStatus evaluateOcr(const ProcessingOptions& procOptions, const ProcessingOptions::Formats& formats) {
  ExportStatus::OcrStatus ocr;
  ocr.required = formats.needsTextRecognition(procOptions.pdf.textLayer);
  ocr.languages = procOptions.ocr.languages;
  if (!ocr.languages.isEmpty()) {
    ocr.missing = OcrLanguages::missing(ocr.languages);
    ocr.commonDirFound = !OcrLanguages::commonDir(ocr.languages).isEmpty();
    ocr.wouldGatherFiles = ocr.required && ocr.missing.isEmpty() && !ocr.commonDirFound;
  }
  return ocr;
}

}  // namespace

ExportStatus ExportStatus::evaluate(const QString& projectFile,
                                    const ProjectSession& session,
                                    const std::set<PageId>* selectedPages,
                                    const QString& exportBase,
                                    const ProcessingOptions::Formats& formats) {
  ExportStatus status;
  status.projectFile = projectFile;
  status.outputFolder = session.outFileNameGen.outDir();
  status.formats = formats;

  const StageSequence& stages = *session.stages;
  const ProcessingOptions& procOptions = *stages.processingOptions();
  status.textLayer = procOptions.pdf.textLayer;

  const PageSequence allPages = session.pages->toPageSequence(PAGE_VIEW);
  const std::vector<ExportPage> allExportPages = stages.pdfExportPages(*session.pages, session.outFileNameGen);

  std::map<PageId, PageInfo> pageInfoById;
  std::map<PageId, int> pageIndexById;
  int idx = 0;
  for (const PageInfo& info : allPages) {
    ++idx;
    pageInfoById.emplace(info.id(), info);
    pageIndexById.emplace(info.id(), idx);
  }

  std::vector<const ExportPage*> qualityPages;
  for (const ExportPage& expPage : allExportPages) {
    if (selectedPages && !page_spec::isPageInSelection(expPage.pageId(), selectedPages)) {
      continue;
    }

    PageEntry entry;
    const auto indexIt = pageIndexById.find(expPage.pageId());
    if (indexIt != pageIndexById.end()) {
      entry.pageIndex = indexIt->second;
    }
    const auto infoIt = pageInfoById.find(expPage.pageId());
    if (infoIt != pageInfoById.end()) {
      entry.pageInfo = infoIt->second;
    }
    entry.exportPage = expPage;

    ++status.summary.selectedPages;
    switch (expPage.status()) {
      case ExportPage::Status::UP_TO_DATE:
        ++status.summary.upToDate;
        break;
      case ExportPage::Status::MISSING:
        ++status.summary.missing;
        break;
      case ExportPage::Status::OUTDATED:
        ++status.summary.outdated;
        break;
      case ExportPage::Status::UNVERIFIABLE:
        ++status.summary.unverifiable;
        break;
    }

    if (expPage.kind() != ExportPage::MISSING) {
      entry.quality = ExportQuality::analyzePage(expPage, procOptions.pdf);
      entry.warnings = ExportQuality::pageWarnings(expPage, entry.quality, procOptions.pdf);
      entry.notes = ExportQuality::pageNotes(entry.quality);
      // allExportPages is const and outlives summarize(), whereas status.pages may reallocate while growing.
      qualityPages.push_back(&expPage);
    }
    status.pages.push_back(std::move(entry));
  }

  status.qualitySummary = ExportQuality::summarize(qualityPages, procOptions.pdf);
  status.targets = evaluateTargets(projectFile, session, exportBase, formats);
  status.ocr = evaluateOcr(procOptions, formats);

  // Collect definite blockers for a default direct export (no processing, no overwrite).
  if (status.summary.selectedPages == 0) {
    status.blockers.push_back(QStringLiteral("no-pages-selected"));
  }
  if (!status.formats.any()) {
    status.blockers.push_back(QStringLiteral("no-formats-selected"));
  }
  if (status.summary.missing > 0) {
    status.blockers.push_back(QStringLiteral("missing-pages"));
  }
  if (status.summary.outdated > 0) {
    status.blockers.push_back(QStringLiteral("outdated-pages"));
  }
  if (status.summary.unverifiable > 0) {
    status.blockers.push_back(QStringLiteral("unverifiable-pages"));
  }
  if (status.targets.folderWritable.has_value() && !*status.targets.folderWritable) {
    status.blockers.push_back(QStringLiteral("invalid-export-folder"));
  }
  if (status.targets.projectCollision.exists()) {
    status.blockers.push_back(QStringLiteral("project-collision"));
  }
  if (!status.targets.existing.empty()) {
    status.blockers.push_back(QStringLiteral("existing-outputs"));
  }
  if (status.ocr.required) {
    if (status.ocr.languages.isEmpty()) {
      status.blockers.push_back(QStringLiteral("no-ocr-languages"));
    } else if (!status.ocr.missing.isEmpty()) {
      status.blockers.push_back(QStringLiteral("missing-ocr-languages"));
    }
  }

  // Collect aspects that cannot be verified in a strictly read-only check.
  if (!status.targets.folderWritable.has_value()) {
    status.unverified.push_back(QStringLiteral("export-folder-writability"));
  }
  if (status.ocr.wouldGatherFiles) {
    status.unverified.push_back(QStringLiteral("ocr-language-gathering"));
  }

  if (!status.blockers.isEmpty()) {
    status.readiness = Readiness::BLOCKED;
  } else if (!status.unverified.isEmpty()) {
    status.readiness = Readiness::UNVERIFIED;
  } else {
    status.readiness = Readiness::READY;
  }

  return status;
}
