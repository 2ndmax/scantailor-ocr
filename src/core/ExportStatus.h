// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_EXPORTSTATUS_H_
#define SCANTAILOR_CORE_EXPORTSTATUS_H_

#include <QString>
#include <QStringList>
#include <optional>
#include <set>
#include <vector>

#include "ExportJob.h"
#include "ExportPage.h"
#include "ExportQuality.h"
#include "PageId.h"
#include "PageInfo.h"
#include "ProcessingOptions.h"

struct ProjectSession;

/**
 * Widget-free, strictly read-only evaluation of a project's export state.
 * Never creates folders, writes probe files, copies OCR language files, or runs image processing.
 */
struct ExportStatus {
  enum class Readiness {
    /** No hard blockers and no unverified checks remain. */
    READY,
    /** No hard blockers found, but at least one aspect could not be verified without side effects. */
    UNVERIFIED,
    /** At least one hard blocker prevents a default direct export. */
    BLOCKED
  };

  struct ExistingTarget {
    QString path;
    bool isDir = false;
    std::optional<int> fileCount;
  };

  struct TargetStatus {
    QString exportBase;
    QString exportFolder;
    QStringList outputs;
    bool folderExists = false;
    /** Always nullopt on read-only checks when the folder is usable, because writability is not probed. */
    std::optional<bool> folderWritable;
    /** One of: "unknown", "not-a-directory", "invalid-path". */
    QString folderWritableState;
    std::vector<ExistingTarget> existing;
    ExportPaths::ProjectCollision projectCollision;
  };

  struct OcrStatus {
    bool required = false;
    QStringList languages;
    QStringList missing;
    bool commonDirFound = false;
    /** True when all required languages are installed, but spread across multiple folders. */
    bool wouldGatherFiles = false;
  };

  struct PageEntry {
    int pageIndex = 0;
    PageInfo pageInfo;
    ExportPage exportPage;
    ExportQuality::PageQuality quality;
    QStringList warnings;
    QStringList notes;
  };

  struct Summary {
    int selectedPages = 0;
    int upToDate = 0;
    int missing = 0;
    int outdated = 0;
    int unverifiable = 0;
  };

  QString projectFile;
  QString outputFolder;
  ProcessingOptions::Formats formats;
  bool textLayer = true;
  Summary summary;
  TargetStatus targets;
  OcrStatus ocr;
  Readiness readiness = Readiness::BLOCKED;
  QStringList blockers;
  QStringList unverified;
  ExportQuality::QualitySummary qualitySummary;
  std::vector<PageEntry> pages;

  /**
   * Evaluates the export status for \p session without any filesystem writes or OCR file copying.
   *
   * \param projectFile Absolute path to the project file.
   * \param session Loaded ProjectSession (should be loaded with WithoutSideEffects).
   * \param selectedPages Optional subset of pages to evaluate; nullptr selects all pages.
   * \param exportBase Export base path (folder + base name without format extension).
   * \param formats Export formats to check.
   */
  static ExportStatus evaluate(const QString& projectFile,
                               const ProjectSession& session,
                               const std::set<PageId>* selectedPages,
                               const QString& exportBase,
                               const ProcessingOptions::Formats& formats);
};

#endif  // SCANTAILOR_CORE_EXPORTSTATUS_H_
