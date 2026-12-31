// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectPages.h"

#include <QDebug>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include "AbstractRelinker.h"
#include "ImageFileInfo.h"
#include "ImageInfo.h"
#include "OrthogonalRotation.h"
#include "PageSequence.h"
#include "RelinkablePath.h"

ProjectPages::ProjectPages(const Qt::LayoutDirection layoutDirection) {
  initSubPagesInOrder(layoutDirection);
}

ProjectPages::ProjectPages(const std::vector<ImageInfo>& info, const Qt::LayoutDirection layoutDirection) {
  initSubPagesInOrder(layoutDirection);

  std::unordered_set<ImageId> seen;
  for (const ImageInfo& image : info) {
    ImageDesc imageDesc(image);
    if (!imageDesc.enforceRules() || !seen.insert(imageDesc.id).second) {
      continue;
    }

    m_images.push_back(imageDesc);
  }
}

ProjectPages::ProjectPages(const std::vector<ImageFileInfo>& files,
                           const Pages pages,
                           const Qt::LayoutDirection layoutDirection) {
  initSubPagesInOrder(layoutDirection);

  std::unordered_set<ImageId> seen;
  for (const ImageFileInfo& file : files) {
    const QString& filePath = file.fileInfo().absoluteFilePath();
    const std::vector<ImageMetadata>& images = file.imageInfo();
    const auto numImages = static_cast<int>(images.size());
    for (int i = 0; i < numImages; ++i) {
      const ImageMetadata& metadata = images[i];
      const ImageId id(ImageId::ofImageInFile(filePath, numImages, i));
      if (!seen.insert(id).second) {
        continue;
      }
      m_images.emplace_back(id, metadata, pages);
    }
  }
}

std::shared_ptr<ProjectPages> ProjectPages::createNew(const std::vector<ImageFileInfo>& files,
                                                      Qt::LayoutDirection pageOrder) {
  return std::make_shared<ProjectPages>(files, AUTO_PAGES, pageOrder);
}

ProjectPages::~ProjectPages() = default;

Qt::LayoutDirection ProjectPages::layoutDirection() const {
  QMutexLocker locker(&m_mutex);
  if (m_subPagesInOrder[0] == PageId::LEFT_PAGE) {
    return Qt::LeftToRight;
  } else {
    assert(m_subPagesInOrder[0] == PageId::RIGHT_PAGE);
    return Qt::RightToLeft;
  }
}

void ProjectPages::setLayoutDirection(const Qt::LayoutDirection dir) {
  if (layoutDirection() == dir) {
    return;
  }
  {
    QMutexLocker locker(&m_mutex);
    initSubPagesInOrder(dir);
  }
  emit layoutDirectionChanged(dir);
  emit modified();
}

void ProjectPages::initSubPagesInOrder(const Qt::LayoutDirection layoutDirection) {
  if (layoutDirection == Qt::LeftToRight) {
    m_subPagesInOrder[0] = PageId::LEFT_PAGE;
    m_subPagesInOrder[1] = PageId::RIGHT_PAGE;
  } else {
    m_subPagesInOrder[0] = PageId::RIGHT_PAGE;
    m_subPagesInOrder[1] = PageId::LEFT_PAGE;
  }
}

PageSequence ProjectPages::toPageSequence(const PageView view) const {
  assert(view == PAGE_VIEW || view == IMAGE_VIEW);
  PageSequence pages;
  QMutexLocker locker(&m_mutex);
  for (const ImageDesc& image : m_images) {
    if (view == IMAGE_VIEW) {
      pages.append(image.pageInfo());
      continue;
    }
    assert(image.numSubPages >= 1 && image.numSubPages <= 2);
    for (int j = 0; j < image.numSubPages; ++j) {
      pages.append(image.pageInfo(image.logicalPageToSubPage(j, m_subPagesInOrder)));
    }
  }
  return pages;
}

std::shared_ptr<ProjectPages> ProjectPages::clone() const {
  auto copy = std::make_shared<ProjectPages>();
  QMutexLocker locker(&m_mutex);
  copy->m_images = m_images;
  std::copy_n(m_subPagesInOrder, 2, copy->m_subPagesInOrder);
  return copy;
}

void ProjectPages::commitImages(ProjectPages&& draft) {
  if (&draft == this) {
    return;
  }
  const auto sameImage = [](const ImageDesc& a, const ImageDesc& b) {
    return a.id == b.id && a.metadata == b.metadata && a.numSubPages == b.numSubPages
           && a.leftHalfRemoved == b.leftHalfRemoved && a.rightHalfRemoved == b.rightHalfRemoved;
  };
  Qt::LayoutDirection direction;
  bool directionChanged;
  {
    std::scoped_lock lock(m_mutex, draft.m_mutex);
    direction = draft.m_subPagesInOrder[0] == PageId::LEFT_PAGE ? Qt::LeftToRight : Qt::RightToLeft;
    directionChanged = m_subPagesInOrder[0] != draft.m_subPagesInOrder[0];
    if (!directionChanged
        && std::equal(m_images.begin(), m_images.end(), draft.m_images.begin(), draft.m_images.end(), sameImage)) {
      return;
    }
    initSubPagesInOrder(direction);
    m_images = std::move(draft.m_images);
  }
  if (directionChanged) {
    emit layoutDirectionChanged(direction);
  }
  emit modified();
}

PageInfo ProjectPages::findImageInfo(const ImageId& id) const {
  QMutexLocker locker(&m_mutex);
  for (const ImageDesc& image : m_images) {
    if (image.id == id) {
      return image.pageInfo();
    }
  }
  return PageInfo();
}

std::vector<PageInfo> ProjectPages::pagesForImage(const ImageId& id) const {
  std::vector<PageInfo> pages;
  QMutexLocker locker(&m_mutex);
  for (const ImageDesc& image : m_images) {
    if (image.id == id) {
      assert(image.numSubPages >= 1 && image.numSubPages <= 2);
      pages.reserve(static_cast<size_t>(image.numSubPages));
      for (int j = 0; j < image.numSubPages; ++j) {
        pages.push_back(image.pageInfo(image.logicalPageToSubPage(j, m_subPagesInOrder)));
      }
      break;
    }
  }
  return pages;
}

void ProjectPages::listRelinkablePaths(const std::function<void(const RelinkablePath&)>& sink) const {
  // It's generally a bad idea to do callbacks while holding an internal mutex,
  // so we accumulate results into this vector first.
  std::vector<QString> files;

  {
    QMutexLocker locker(&m_mutex);

    files.reserve(m_images.size());
    for (const ImageDesc& image : m_images) {
      files.push_back(image.id.filePath());
    }
  }

  for (const QString& file : files) {
    sink(RelinkablePath(file, RelinkablePath::File));
  }
}

void ProjectPages::performRelinking(const AbstractRelinker& relinker) {
  std::unordered_map<QString, QString> replacements;
  {
    QMutexLocker locker(&m_mutex);
    for (const ImageDesc& image : m_images) {
      replacements.emplace(image.id.filePath(), QString());
    }
  }

  for (auto& entry : replacements) {
    entry.second = relinker.substitutionPathFor(RelinkablePath(entry.first, RelinkablePath::File));
  }

  {
    QMutexLocker locker(&m_mutex);
    for (ImageDesc& image : m_images) {
      const auto it = replacements.find(image.id.filePath());
      if (it != replacements.end()) {
        image.id.setFilePath(it->second);
      }
    }
  }
}

void ProjectPages::setLayoutTypeFor(const ImageId& imageId, const LayoutType layout) {
  bool wasModified = false;

  {
    QMutexLocker locker(&m_mutex);
    setLayoutTypeForImpl(imageId, layout, &wasModified);
  }

  if (wasModified) {
    emit modified();
  }
}

void ProjectPages::setLayoutTypeForAllPages(const LayoutType layout) {
  bool wasModified = false;

  {
    QMutexLocker locker(&m_mutex);
    setLayoutTypeForAllPagesImpl(layout, &wasModified);
  }

  if (wasModified) {
    emit modified();
  }
}

void ProjectPages::autoSetLayoutTypeFor(const ImageId& imageId, const OrthogonalRotation rotation) {
  bool wasModified = false;

  {
    QMutexLocker locker(&m_mutex);
    autoSetLayoutTypeForImpl(imageId, rotation, &wasModified);
  }

  if (wasModified) {
    emit modified();
  }
}

void ProjectPages::updateImageMetadata(const ImageId& imageId, const ImageMetadata& metadata) {
  bool wasModified = false;

  {
    QMutexLocker locker(&m_mutex);
    updateImageMetadataImpl(imageId, metadata, &wasModified);
  }

  if (wasModified) {
    emit modified();
  }
}

int ProjectPages::adviseNumberOfLogicalPages(const ImageMetadata& metadata, const OrthogonalRotation rotation) {
  const QSize size(rotation.rotate(metadata.size()));
  const QSize dpi(rotation.rotate(metadata.dpi().toSize()));

  if (static_cast<int64_t>(size.width()) * dpi.height() > static_cast<int64_t>(size.height()) * dpi.width()) {
    return 2;
  } else {
    return 1;
  }
}

int ProjectPages::numImages() const {
  QMutexLocker locker(&m_mutex);
  return static_cast<int>(m_images.size());
}

std::vector<PageInfo> ProjectPages::insertImage(const ImageInfo& newImage,
                                                BeforeOrAfter beforeOrAfter,
                                                const ImageId& existing,
                                                const PageView view) {
  bool wasModified = false;
  std::vector<PageInfo> pages;

  {
    QMutexLocker locker(&m_mutex);
    pages = insertImageImpl(newImage, beforeOrAfter, existing, view, wasModified);
  }

  // Emitted without holding the mutex, as receivers may call back into this object.
  if (wasModified) {
    emit modified();
  }
  return pages;
}

void ProjectPages::removePages(const std::set<PageId>& pages) {
  bool wasModified = false;

  {
    QMutexLocker locker(&m_mutex);
    removePagesImpl(pages, wasModified);
  }

  if (wasModified) {
    emit modified();
  }
}

PageInfo ProjectPages::unremovePage(const PageId& pageId) {
  bool wasModified = false;

  PageInfo pageInfo;

  {
    QMutexLocker locker(&m_mutex);
    pageInfo = unremovePageImpl(pageId, wasModified);
  }

  if (wasModified) {
    emit modified();
  }
  return pageInfo;
}

bool ProjectPages::validateDpis() const {
  QMutexLocker locker(&m_mutex);

  for (const ImageDesc& image : m_images) {
    if (!image.metadata.isDpiOK()) {
      return false;
    }
  }
  return true;
}

namespace {
struct File {
  QString fileName;
  mutable std::vector<ImageMetadata> metadata;

  explicit File(const QString& fname) : fileName(fname) {}

  std::vector<int> pageNumbers;

  explicit operator ImageFileInfo() const { return ImageFileInfo(QFileInfo(fileName), metadata, pageNumbers); }
};
}  // anonymous namespace

std::vector<ImageFileInfo> ProjectPages::toImageFileInfo() const {
  std::vector<File> files;
  std::unordered_map<QString, size_t> indexByName;

  {
    QMutexLocker locker(&m_mutex);

    for (const ImageDesc& image : m_images) {
      const QString filePath = image.id.filePath();
      const auto [it, inserted] = indexByName.emplace(filePath, files.size());
      if (inserted) {
        files.emplace_back(filePath);
      }
      File& f = files[it->second];
      f.metadata.push_back(image.metadata);
      // The real page numbers, as pages of a multi-page file may have been removed.
      f.pageNumbers.push_back(image.id.page());
    }
  }
  return std::vector<ImageFileInfo>(files.begin(), files.end());
}

void ProjectPages::updateMetadataFrom(const std::vector<ImageFileInfo>& files) {
  // toImageFileInfo() lists the images of each file in the order of m_images, so the
  // metadata goes back in the same order. Page numbers can't be used for this: images of
  // multi-page files count from 1, those of single-page files are 0.
  struct Source {
    const std::vector<ImageMetadata>* metadata;
    size_t next;
  };
  std::unordered_map<QString, Source> sources;
  for (const ImageFileInfo& file : files) {
    sources[file.fileInfo().absoluteFilePath()] = Source{&file.imageInfo(), 0};
  }

  bool wasModified = false;
  {
    QMutexLocker locker(&m_mutex);

    for (ImageDesc& image : m_images) {
      // The same conversion as in toImageFileInfo().
      const auto it = sources.find(QFileInfo(image.id.filePath()).absoluteFilePath());
      if (it == sources.end()) {
        continue;
      }
      Source& source = it->second;
      if (source.next < source.metadata->size()) {
        const ImageMetadata& metadata = (*source.metadata)[source.next++];
        if (image.metadata != metadata) {
          image.metadata = metadata;
          wasModified = true;
        }
      }
    }
  }

  // As in updateImageMetadata(): the change gets saved automatically.
  if (wasModified) {
    emit modified();
  }
}

void ProjectPages::setLayoutTypeForImpl(const ImageId& imageId, const LayoutType layout, bool* modified) {
  const int numPages = (layout == TWO_PAGE_LAYOUT ? 2 : 1);
  for (ImageDesc& image : m_images) {
    if (image.id == imageId) {
      if (image.setNumLogicalPages(numPages)) {
        *modified = true;
      }
      break;
    }
  }
}

void ProjectPages::setLayoutTypeForAllPagesImpl(const LayoutType layout, bool* modified) {
  const int numPages = (layout == TWO_PAGE_LAYOUT ? 2 : 1);
  for (ImageDesc& image : m_images) {
    if (image.setNumLogicalPages(numPages)) {
      *modified = true;
    }
  }
}

void ProjectPages::autoSetLayoutTypeForImpl(const ImageId& imageId, const OrthogonalRotation rotation, bool* modified) {
  for (ImageDesc& image : m_images) {
    if (image.id == imageId) {
      if (image.setNumLogicalPages(adviseNumberOfLogicalPages(image.metadata, rotation))) {
        *modified = true;
      }
      break;
    }
  }
}

void ProjectPages::updateImageMetadataImpl(const ImageId& imageId, const ImageMetadata& metadata, bool* modified) {
  const auto numImages = static_cast<int>(m_images.size());
  for (int i = 0; i < numImages; ++i) {
    ImageDesc& image = m_images[i];
    if (image.id == imageId) {
      if (image.metadata != metadata) {
        image.metadata = metadata;
        *modified = true;
      }
      break;
    }
  }
}

std::vector<PageInfo> ProjectPages::insertImageImpl(const ImageInfo& newImage,
                                                    BeforeOrAfter beforeOrAfter,
                                                    const ImageId& existing,
                                                    const PageView view,
                                                    bool& modified) {
  std::vector<PageInfo> logicalPages;

  if (std::any_of(m_images.begin(), m_images.end(), [&](const ImageDesc& image) { return image.id == newImage.id; })) {
    return logicalPages;
  }

  auto it(m_images.begin());
  const auto end(m_images.end());
  for (; it != end && it->id != existing; ++it) {
    // Continue until we find the existing image.
  }
  if (it == end) {
    // Existing image not found.
    if ((beforeOrAfter != BEFORE) || !existing.isNull()) {
      return logicalPages;
    }  // Otherwise we can still handle that case.
  }
  if (beforeOrAfter == AFTER) {
    ++it;
  }

  ImageDesc imageDesc(newImage);

  if (!imageDesc.enforceRules()) {
    return logicalPages;
  }

  m_images.insert(it, imageDesc);
  modified = true;

  if (view == IMAGE_VIEW) {
    logicalPages.push_back(imageDesc.pageInfo());
  } else {
    // The same pages as toPageSequence() has: the remaining half is the left or right one, not
    // the first or second in the reading order.
    for (int i = 0; i < imageDesc.numSubPages; ++i) {
      logicalPages.push_back(imageDesc.pageInfo(imageDesc.logicalPageToSubPage(i, m_subPagesInOrder)));
    }
  }
  return logicalPages;
}  // ProjectPages::insertImageImpl

void ProjectPages::removePagesImpl(const std::set<PageId>& toRemove, bool& modified) {
  const auto toRemoveEnd(toRemove.end());

  std::vector<ImageDesc> newImages;
  newImages.reserve(m_images.size());

  const auto numOldImages = static_cast<int>(m_images.size());
  for (int i = 0; i < numOldImages; ++i) {
    ImageDesc image(m_images[i]);

    if (toRemove.find(PageId(image.id, PageId::SINGLE_PAGE)) != toRemoveEnd) {
      image.numSubPages = 0;
      modified = true;
    } else {
      // A half counts only if the image shows it: a selection from before the layout changed can
      // name a half of a single page, or one already removed, and must not remove the whole image.
      const auto showsHalf = [&image, this](const PageId::SubPage half) {
        for (int page = 0; page < image.numSubPages; ++page) {
          if (image.logicalPageToSubPage(page, m_subPagesInOrder) == half) {
            return true;
          }
        }
        return false;
      };
      if (showsHalf(PageId::LEFT_PAGE) && (toRemove.find(PageId(image.id, PageId::LEFT_PAGE)) != toRemoveEnd)) {
        image.leftHalfRemoved = true;
        --image.numSubPages;
        modified = true;
      }
      if (showsHalf(PageId::RIGHT_PAGE) && (toRemove.find(PageId(image.id, PageId::RIGHT_PAGE)) != toRemoveEnd)) {
        image.rightHalfRemoved = true;
        --image.numSubPages;
        modified = true;
      }
    }

    if (image.numSubPages > 0) {
      newImages.push_back(image);
    }
  }

  newImages.swap(m_images);
}  // ProjectPages::removePagesImpl

PageInfo ProjectPages::unremovePageImpl(const PageId& pageId, bool& modified) {
  if (pageId.subPage() == PageId::SINGLE_PAGE) {
    // These can't be unremoved.
    return PageInfo();
  }

  auto it(m_images.begin());
  const auto end(m_images.end());
  for (; it != end && it->id != pageId.imageId(); ++it) {
    // Continue until we find the corresponding image.
  }
  if (it == end) {
    // The corresponding image wasn't found.
    return PageInfo();
  }

  ImageDesc& image = *it;

  if (image.numSubPages != 1) {
    return PageInfo();
  }

  if ((pageId.subPage() == PageId::LEFT_PAGE) && image.leftHalfRemoved) {
    image.leftHalfRemoved = false;
  } else if ((pageId.subPage() == PageId::RIGHT_PAGE) && image.rightHalfRemoved) {
    image.rightHalfRemoved = false;
  } else {
    return PageInfo();
  }

  image.numSubPages = 2;
  modified = true;
  return image.pageInfo(pageId.subPage());
}  // ProjectPages::unremovePageImpl

/*========================= ProjectPages::ImageDesc ======================*/

ProjectPages::ImageDesc::ImageDesc(const ImageInfo& imageInfo) : ImageInfo(imageInfo) {}

ProjectPages::ImageDesc::ImageDesc(const ImageId& id, const ImageMetadata& metadata, const Pages pages)
    : ImageInfo(id, metadata, 0, false, false) {
  switch (pages) {
    case ONE_PAGE:
      numSubPages = 1;
      break;
    case TWO_PAGES:
      numSubPages = 2;
      break;
    case AUTO_PAGES:
      numSubPages = adviseNumberOfLogicalPages(metadata, OrthogonalRotation());
      break;
  }
}

bool ProjectPages::ImageDesc::setNumLogicalPages(int wanted) {
  if ((wanted == 2) && (leftHalfRemoved != rightHalfRemoved)) {
    // Both can't be removed, but we handle that case anyway
    // by treating it like none are removed.
    --wanted;
  }
  if (wanted == numSubPages) {
    return false;
  }
  numSubPages = wanted;
  return true;
}

bool ProjectPages::ImageDesc::enforceRules() {
  if ((numSubPages != 1) && (numSubPages != 2)) {
    return false;
  }
  if ((numSubPages == 2) || (leftHalfRemoved && rightHalfRemoved)) {
    leftHalfRemoved = false;
    rightHalfRemoved = false;
  }
  return true;
}

PageId::SubPage ProjectPages::ImageDesc::logicalPageToSubPage(const int logicalPage,
                                                              const PageId::SubPage* subPagesInOrder) const {
  assert(numSubPages >= 1 && numSubPages <= 2);
  assert(logicalPage >= 0 && logicalPage < numSubPages);

  if (numSubPages == 1) {
    if (leftHalfRemoved && !rightHalfRemoved) {
      return PageId::RIGHT_PAGE;
    } else if (rightHalfRemoved && !leftHalfRemoved) {
      return PageId::LEFT_PAGE;
    } else {
      return PageId::SINGLE_PAGE;
    }
  } else {
    return subPagesInOrder[logicalPage];
  }
}
