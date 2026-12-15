// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectSession.h"

#include <QDir>
#include <QFile>

#include "AbstractRelinker.h"
#include "CoreUtils.h"
#include "FileNameDisambiguator.h"
#include "ImageFileInfo.h"
#include "ImageInfo.h"
#include "OrthogonalRotation.h"
#include "PageSequence.h"
#include "ProjectFiles.h"
#include "ProjectPages.h"
#include "ProjectProfile.h"
#include "ProjectReader.h"
#include "ProjectWriter.h"
#include "StageSequence.h"
#include "ThumbnailPixmapCache.h"
#include "filters/output/Utils.h"
#include "filters/page_layout/Settings.h"

namespace {
/** What a new and a loaded project have in common. \p reader is null for a new project. */
ProjectSession setUp(const std::shared_ptr<ProjectPages>& pages,
                     const QString& outDir,
                     const QString& inputDir,
                     const ProjectReader* reader,
                     const ProjectProfile& profile,
                     const ProjectSession::LoadMode mode,
                     const bool createThumbnails) {
  ProjectSession session;
  session.pages = pages;

  if (pages->numImages() == 0) {
    if (!inputDir.isEmpty()) {
      session.emptyProjectInputDir = inputDir;
    } else if (reader && !reader->directories().empty()) {
      session.emptyProjectInputDir = reader->directories().front();
    }
  }

  const bool withSideEffects = (mode == ProjectSession::LoadMode::Normal);
  if (withSideEffects && !outDir.isEmpty() && !QDir(outDir).exists()
      && project_files::isProjectInPlace(*pages, outDir, session.emptyProjectInputDir)) {
    // The output folder was deleted, e.g. to output everything again. The project is
    // where it was, so the folder is created again rather than asking for relinking.
    QDir().mkdir(outDir);
  }
  if (withSideEffects && !outDir.isEmpty()) {
    core::CoreUtils::maybeCreateCacheDir(outDir);
  }

  if (reader) {
    session.selectedPage = reader->selectedPage();
  }

  const std::shared_ptr<FileNameDisambiguator> disambiguator
      = reader ? reader->namingDisambiguator() : std::make_shared<FileNameDisambiguator>();
  session.outFileNameGen = OutputFileNameGenerator(disambiguator, outDir, pages->layoutDirection());
  for (const PageInfo& page : pages->toPageSequence(IMAGE_VIEW)) {
    disambiguator->registerFile(page.imageId().filePath());
  }

  session.stages = std::make_shared<StageSequence>(pages);
  // New projects start with the default parameters; older projects take what they lack from them.
  if (reader) {
    session.stages->loadProject(*reader, profile);
  } else {
    session.stages->startNewProject(profile);
  }

  // Thumbnails are stored relative to the output folder. Loading without side effects or with
  // createThumbnails == false creates no cache and leaves this pointer null.
  if (withSideEffects && createThumbnails && !outDir.isEmpty()) {
    session.thumbnailCache = core::CoreUtils::createThumbnailCache(outDir);
  }
  return session;
}
}  // namespace

ProjectSession ProjectSession::fromFiles(const std::vector<ImageFileInfo>& files,
                                         const QString& outDir,
                                         const QString& inputDir,
                                         const ProjectProfile& profile,
                                         const bool createThumbnails,
                                         const LoadMode mode) {
  return createNew(ProjectPages::createNew(files, profile.defaults.pageSplit.pageOrder), outDir, inputDir, profile,
                   createThumbnails, mode);
}

ProjectSession ProjectSession::createNew(const std::shared_ptr<ProjectPages>& pages,
                                         const QString& outDir,
                                         const QString& inputDir,
                                         const ProjectProfile& startValues,
                                         const bool createThumbnails,
                                         const ProjectSession::LoadMode mode) {
  return setUp(pages, outDir, inputDir, nullptr, startValues, mode, createThumbnails);
}

ProjectSession ProjectSession::createEmpty() {
  return createEmpty(ProjectProfile());
}

ProjectSession ProjectSession::createEmpty(const ProjectProfile& startValues) {
  return createNew(std::make_shared<ProjectPages>(), QString(), QString(), startValues, false,
                   LoadMode::WithoutSideEffects);
}

ProjectSession ProjectSession::load(const ProjectReader& reader,
                                    const ProjectProfile& fallback,
                                    const ProjectSession::LoadMode mode,
                                    const bool createThumbnails) {
  return setUp(reader.pages(), reader.outputDirectory(), QString(), &reader, fallback, mode, createThumbnails);
}

bool ProjectSession::write(const QString& projectFile) const {
  if (!pages || !stages) {
    return false;
  }
  return ProjectWriter(pages, selectedPage, outFileNameGen, emptyProjectInputDir).write(projectFile, *stages);
}

bool ProjectSession::matchesFile(const QString& projectFile) const {
  if (!pages || !stages || projectFile.isEmpty()) {
    return false;
  }
  QFile file(projectFile);
  if (!file.open(QIODevice::ReadOnly)) {
    return false;
  }
  const QByteArray serialized
      = ProjectWriter(pages, selectedPage, outFileNameGen, emptyProjectInputDir).serialize(projectFile, *stages);
  if (!file.isSequential() && (file.size() != serialized.size())) {
    return false;
  }
  return file.readAll() == serialized;
}

void ProjectSession::performRelinking(const AbstractRelinker& relinker, const bool createCacheDir) {
  if (pages) {
    pages->performRelinking(relinker);
  }
  if (stages) {
    stages->performRelinking(relinker);
  }
  outFileNameGen.performRelinking(relinker);
  selectedPage.performRelinking(relinker);

  const QString outDir = outFileNameGen.outDir();
  if (createCacheDir && !outDir.isEmpty()) {
    core::CoreUtils::maybeCreateCacheDir(outDir);
  }
  if (thumbnailCache && !outDir.isEmpty()) {
    thumbnailCache->setThumbDir(core::CoreUtils::outputDirToThumbDir(outDir));
  }
}

void ProjectSession::setLayoutDirection(const Qt::LayoutDirection dir, const bool renameOutputFiles) {
  if (pages) {
    pages->setLayoutDirection(dir);
  }
  if (!renameOutputFiles) {
    outFileNameGen.setLayoutDirection(dir);
    return;
  }
  const Qt::LayoutDirection previousDir = outFileNameGen.layoutDirection();
  if (dir == previousDir) {
    return;
  }
  outFileNameGen.setLayoutDirection(dir);
  renameOutputFilesForLayoutDirection(previousDir);
}

void ProjectSession::renameOutputFilesForLayoutDirection(const Qt::LayoutDirection previousDir) {
  const Qt::LayoutDirection targetDir = outFileNameGen.layoutDirection();
  if (previousDir == targetDir) {
    return;
  }
  const QString outDir = outFileNameGen.outDir();
  if (outDir.isEmpty()) {
    return;
  }
  std::vector<ImageId> images;
  if (pages) {
    for (const PageInfo& pageInfo : pages->toPageSequence(IMAGE_VIEW)) {
      images.push_back(pageInfo.imageId());
    }
  }
  OutputFileNameGenerator oldGenerator(outFileNameGen);
  oldGenerator.setLayoutDirection(previousDir);
  outFileNameGen.setLayoutDirection(previousDir);
  outFileNameGen.setLayoutDirectionRenamingFiles(targetDir, images, output::Utils::outputFileDirs(outDir));
  if (thumbnailCache) {
    for (const ImageId& imageId : images) {
      for (const PageId::SubPage subPage : {PageId::LEFT_PAGE, PageId::RIGHT_PAGE}) {
        const PageId pageId(imageId, subPage);
        thumbnailCache->renameThumbnails(ImageId(oldGenerator.filePathFor(pageId)),
                                         ImageId(outFileNameGen.filePathFor(pageId)));
      }
    }
  }
}

std::vector<PageInfo> ProjectSession::insertImageFile(const ImageFileInfo& file,
                                                      const BeforeOrAfter beforeOrAfter,
                                                      ImageId anchor,
                                                      const PageView view) {
  std::vector<PageInfo> inserted;
  if (!pages) {
    return inserted;
  }
  const QString absPath = file.fileInfo().absoluteFilePath();
  const int numImages = static_cast<int>(file.imageInfo().size());
  bool registered = false;
  for (int imageNum = 0; imageNum < numImages; ++imageNum) {
    const ImageMetadata& metadata = file.imageInfo()[static_cast<size_t>(imageNum)];
    const int numSubPages = ProjectPages::adviseNumberOfLogicalPages(metadata, OrthogonalRotation());
    const ImageId imageId(ImageId::ofImageInFile(absPath, numImages, imageNum));
    const ImageInfo imageInfo(imageId, metadata, numSubPages, false, false);
    const std::vector<PageInfo> newPages = pages->insertImage(imageInfo, beforeOrAfter, anchor, view);
    if (!newPages.empty()) {
      if (!registered) {
        outFileNameGen.disambiguator()->registerFile(absPath);
        registered = true;
      }
      inserted.insert(inserted.end(), newPages.begin(), newPages.end());
      if (beforeOrAfter == AFTER) {
        anchor = newPages.back().imageId();
      }
    }
  }
  return inserted;
}

std::vector<PageInfo> ProjectSession::insertImageFiles(const std::vector<ImageFileInfo>& files,
                                                       const BeforeOrAfter beforeOrAfter,
                                                       ImageId anchor,
                                                       const PageView view) {
  std::vector<PageInfo> inserted;
  for (const ImageFileInfo& file : files) {
    const std::vector<PageInfo> newPages = insertImageFile(file, beforeOrAfter, anchor, view);
    if (!newPages.empty()) {
      inserted.insert(inserted.end(), newPages.begin(), newPages.end());
      if (beforeOrAfter == AFTER) {
        anchor = newPages.back().imageId();
      }
    }
  }
  return inserted;
}

void ProjectSession::removePages(const std::set<PageId>& removedPages, const bool removeFiles) {
  if (removedPages.empty() || !pages) {
    return;
  }
  pages->removePages(removedPages);
  if (stages) {
    stages->pageLayoutFilter()->settings()->removePagesMissingFrom(pages->toPageSequence(PAGE_VIEW));
  }
  if (removeFiles) {
    removeFilesForRemovedPages(removedPages);
  }
}

void ProjectSession::removeFilesForRemovedPages(const std::set<PageId>& removedPages) const {
  if (removedPages.empty()) {
    return;
  }
  if (!outFileNameGen.outDir().isEmpty()) {
    output::Utils::removePageFiles(outFileNameGen, removedPages, thumbnailCache.get());
  }
  if (thumbnailCache && pages) {
    std::set<ImageId> imagesInProject;
    for (const PageInfo& pageInfo : pages->toPageSequence(IMAGE_VIEW)) {
      imagesInProject.insert(pageInfo.imageId());
    }
    for (const PageId& pageId : removedPages) {
      if (imagesInProject.count(pageId.imageId()) == 0) {
        thumbnailCache->removeThumbnails(pageId.imageId());
      }
    }
  }
}
