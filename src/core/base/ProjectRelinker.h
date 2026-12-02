// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTRELINKER_H_
#define SCANTAILOR_CORE_PROJECTRELINKER_H_

#include <QString>
#include <memory>
#include <set>
#include <vector>

class AbstractRelinker;
class RelinkablePath;

/**
 * Widget-free relinking planner for project image files and output directory.
 * Mirrors RelinkingModel's prefix replacement, merge-collision detection, and
 * AbstractRelinker construction semantics without requiring Qt Widgets or threads.
 */
class ProjectRelinker {
 public:
  struct FileItem {
    QString origPath;
    QString path;
  };

  /** Describes a change that would remap different original files to the same destination. */
  struct Merge {
    QString origPath1;
    QString origPath2;
    QString newPath;
    int count = 0;
  };

  /** Adds a file or the single output folder, deduplicating by normalizedPath(). */
  void addPath(const RelinkablePath& path);

  void operator()(const RelinkablePath& path) { addPath(path); }

  /**
   * Replaces \p oldPrefix with \p newPrefix across collected file paths (exact file match or
   * directory prefix match) and updates the output folder when it shares a directory prefix.
   * Rejects any change that would map two distinct original files to the same destination path,
   * leaving state untouched, populating \p merge, and returning false.
   */
  bool replacePrefix(const QString& oldPrefix, const QString& newPrefix, Merge* merge = nullptr);

  /** Updates the output folder path (if one was added). */
  void setOutputDir(const QString& newOutDir);

  /** Builds an AbstractRelinker representing all path mappings from origPath to current path. */
  std::shared_ptr<AbstractRelinker> buildRelinker() const;

  const std::vector<FileItem>& files() const { return m_files; }

  bool hasOutputDir() const { return m_hasOutputDir; }

  const QString& outputDir() const { return m_outputDir; }

  const QString& origOutputDir() const { return m_origOutputDir; }

 private:
  bool findMerge(const std::vector<QString>& newPaths, Merge* merge) const;

  std::set<QString> m_origPathSet;
  std::vector<FileItem> m_files;
  bool m_hasOutputDir = false;
  QString m_origOutputDir;
  QString m_outputDir;
};

#endif  // SCANTAILOR_CORE_PROJECTRELINKER_H_
