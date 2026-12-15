// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTSESSION_H_
#define SCANTAILOR_CORE_PROJECTSESSION_H_

#include <QString>
#include <Qt>
#include <memory>
#include <set>
#include <vector>

#include "BeforeOrAfter.h"
#include "OutputFileNameGenerator.h"
#include "PageInfo.h"
#include "PageView.h"
#include "SelectedPage.h"

class AbstractRelinker;
struct ProjectProfile;
class ImageFileInfo;
class ProjectPages;
class ProjectReader;
class StageSequence;
class ThumbnailPixmapCache;

/**
 * An open project as processing needs it: its pages, its steps with their settings and where
 * the output goes. The app takes the parts over into its window; a command line tool or a
 * test uses them directly.
 */
struct ProjectSession {
  /**
   * How a project is loaded. \c Normal makes the side effects a loaded project has always had
   * (recreating a deleted output folder, the cache folder and the thumbnail cache); \c
   * WithoutSideEffects leaves the disk and the thumbnail cache untouched, for describing a
   * project without changing it.
   */
  enum class LoadMode { Normal, WithoutSideEffects };

  /** Create the pages and initialize the project from the same profile, including its page order. */
  static ProjectSession fromFiles(const std::vector<ImageFileInfo>& files,
                                  const QString& outDir,
                                  const QString& inputDir,
                                  const ProjectProfile& profile,
                                  bool createThumbnails = true,
                                  LoadMode mode = LoadMode::Normal);

  /**
   * A new project of \p pages. \p inputDir is the folder its images come from; a project
   * without images remembers it. \p outDir may be empty for no project at all.
   */
  static ProjectSession createNew(const std::shared_ptr<ProjectPages>& pages,
                                  const QString& outDir,
                                  const QString& inputDir,
                                  const ProjectProfile& startValues,
                                  bool createThumbnails = true,
                                  LoadMode mode = LoadMode::Normal);

  /** An empty session without pages or output folder, e.g. when no project is open. */
  static ProjectSession createEmpty();

  /** An empty session initialized with \p startValues. */
  static ProjectSession createEmpty(const ProjectProfile& startValues);

  /** A project read from its file. Settings the file lacks come from \p fallback. */
  static ProjectSession load(const ProjectReader& reader,
                             const ProjectProfile& fallback,
                             LoadMode mode = LoadMode::Normal,
                             bool createThumbnails = true);

  /** Whether a project with an output folder is currently open. */
  bool isLoaded() const { return !outFileNameGen.outDir().isEmpty(); }

  /** Writes the project file. Returns false if it could not be written. */
  bool write(const QString& projectFile) const;

  /** Returns true if \p projectFile on disk already matches the serialized session bytes. */
  bool matchesFile(const QString& projectFile) const;

  /** Updates paths across pages, stages, output naming, selection and optional cache/thumbnails. */
  void performRelinking(const AbstractRelinker& relinker, bool createCacheDir = true);

  /** Updates layout direction on pages and output naming, optionally renaming split output files/thumbnails. */
  void setLayoutDirection(Qt::LayoutDirection dir, bool renameOutputFiles = true);

  /** Renames split output files and thumbnails from \p previousDir to outFileNameGen.layoutDirection(). */
  void renameOutputFilesForLayoutDirection(Qt::LayoutDirection previousDir);

  /** Inserts all images of \p file, registers the file name disambiguator, and returns inserted pages. */
  std::vector<PageInfo> insertImageFile(const ImageFileInfo& file,
                                        BeforeOrAfter beforeOrAfter,
                                        ImageId anchor,
                                        PageView view);

  /** Inserts all images of \p files in order, advancing \p anchor when \p beforeOrAfter == AFTER. */
  std::vector<PageInfo> insertImageFiles(const std::vector<ImageFileInfo>& files,
                                         BeforeOrAfter beforeOrAfter,
                                         ImageId anchor,
                                         PageView view);

  /** Removes \p removedPages from pages and page_layout settings, and optionally deletes their files/thumbnails. */
  void removePages(const std::set<PageId>& removedPages, bool removeFiles = false);

  /** Removes output files and orphaned input thumbnails for \p removedPages. */
  void removeFilesForRemovedPages(const std::set<PageId>& removedPages) const;

  std::shared_ptr<ProjectPages> pages;
  std::shared_ptr<StageSequence> stages;
  OutputFileNameGenerator outFileNameGen;
  /** Null without an output folder, or when loaded without side effects. */
  std::shared_ptr<ThumbnailPixmapCache> thumbnailCache;
  SelectedPage selectedPage;
  /** Only for a project without images: the folder they are to come from. */
  QString emptyProjectInputDir;
};

#endif  // SCANTAILOR_CORE_PROJECTSESSION_H_
