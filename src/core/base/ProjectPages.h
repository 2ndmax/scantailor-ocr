// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTPAGES_H_
#define SCANTAILOR_CORE_PROJECTPAGES_H_

#include <QMutex>
#include <QObject>
#include <QString>
#include <Qt>
#include <cstddef>
#include <memory>
#include <set>
#include <vector>

#include <functional>
#include "BeforeOrAfter.h"
#include "ImageId.h"
#include "ImageInfo.h"
#include "ImageMetadata.h"
#include "NonCopyable.h"

#include "PageId.h"
#include "PageInfo.h"
#include "PageView.h"

class DefaultParams;
class ImageFileInfo;
class OrthogonalRotation;
class PageSequence;
class RelinkablePath;
class AbstractRelinker;
class QDomElement;

class ProjectPages : public QObject {
  Q_OBJECT
  DECLARE_NON_COPYABLE(ProjectPages)

 public:
  enum Pages { ONE_PAGE, TWO_PAGES, AUTO_PAGES };

  enum LayoutType { ONE_PAGE_LAYOUT, TWO_PAGE_LAYOUT };

  explicit ProjectPages(Qt::LayoutDirection layoutDirection = Qt::LeftToRight);

  ProjectPages(const std::vector<ImageInfo>& images, Qt::LayoutDirection layoutDirection);

  ProjectPages(const std::vector<ImageFileInfo>& files, Pages pages, Qt::LayoutDirection layoutDirection);

  /**
   * The pages of a new project. Which half of a two-page layout comes first is taken from
   * the start values of the project.
   */
  static std::shared_ptr<ProjectPages> createNew(const std::vector<ImageFileInfo>& files,
                                                 Qt::LayoutDirection pageOrder);

  ~ProjectPages() override;

  Qt::LayoutDirection layoutDirection() const;

  /**
   * \brief Sets which half of a two-page layout comes first (issue #62).
   *
   * Emits layoutDirectionChanged() and modified() if the direction changes.
   */
  void setLayoutDirection(Qt::LayoutDirection dir);

  PageSequence toPageSequence(PageView view) const;

  /** An independent working copy for edits that may change the logical page sequence. */
  std::shared_ptr<ProjectPages> clone() const;

  /** Adopt the images of a private working copy, keeping this object's identity and connections. */
  void commitImages(ProjectPages&& draft);

  /** The IMAGE_VIEW entry for one image, or a null PageInfo if absent. */
  PageInfo findImageInfo(const ImageId& id) const;

  /** The PAGE_VIEW entries belonging to one image, in project layout order. */
  std::vector<PageInfo> pagesForImage(const ImageId& id) const;

  void listRelinkablePaths(const std::function<void(const RelinkablePath&)>& sink) const;

  /**
   * \note It's up to the caller to make sure different paths aren't collapsed into one.
   *       Having the same page more the once in a project is not supported by Scan Tailor.
   */
  void performRelinking(const AbstractRelinker& relinker);

  void setLayoutTypeFor(const ImageId& imageId, LayoutType layout);

  void setLayoutTypeForAllPages(LayoutType layout);

  void autoSetLayoutTypeFor(const ImageId& imageId, OrthogonalRotation rotation);

  void updateImageMetadata(const ImageId& imageId, const ImageMetadata& metadata);

  static int adviseNumberOfLogicalPages(const ImageMetadata& metadata, OrthogonalRotation rotation);

  int numImages() const;

  /**
   * \brief Insert an image before or after the existing one.
   *
   * If an image with the same ImageId is already present in this ProjectPages,
   * the request is rejected without modifying the project. Requesting to insert
   * a new image BEFORE the null one is legal and means inserting it at the end.
   *
   * \param newImage The image to insert.
   * \param beforeOrAfter Whether to insert before or after another image.
   * \param existing The image we are inserting before or after.
   * \param view This one only affects what is returned.
   * \return One or two logical page descriptors, or zero if the image already
   *         exists, the existing anchor wasn't found, or the image rules failed.
   *         If two are returned, they will be returned in the order dependent on
   *         the layout direction specified at construction time.
   */
  std::vector<PageInfo> insertImage(const ImageInfo& newImage,
                                    BeforeOrAfter beforeOrAfter,
                                    const ImageId& existing,
                                    PageView view);

  void removePages(const std::set<PageId>& pages);

  /**
   * \brief Unremoves half-a-page, if the other half is still present.
   *
   * \param pageId Left or right sub-page to restore.
   * \return A PageInfo corresponding to the page restored or
   *         a null PageInfo if restoring failed.
   */
  PageInfo unremovePage(const PageId& pageId);

  /**
   * \brief Check if all DPIs are OK, in terms of ImageMetadata::isDpiOK()
   *
   * \return true if all DPIs are OK, false if not.
   */
  bool validateDpis() const;

  std::vector<ImageFileInfo> toImageFileInfo() const;

  void updateMetadataFrom(const std::vector<ImageFileInfo>& files);

 signals:

  void modified();

  void layoutDirectionChanged(Qt::LayoutDirection dir);

 private:
  // The rules on the fields are at ImageInfo.
  struct ImageDesc : ImageInfo {
    explicit ImageDesc(const ImageInfo& imageInfo);

    ImageDesc(const ImageId& id, const ImageMetadata& metadata, Pages pages);

    PageInfo pageInfo(PageId::SubPage side = PageId::SINGLE_PAGE) const {
      return PageInfo(PageId(id, side), metadata, numSubPages, leftHalfRemoved, rightHalfRemoved);
    }

    PageId::SubPage logicalPageToSubPage(int logicalPage, const PageId::SubPage* subPagesInOrder) const;

    /**
     * \brief Sets the number of pages to \p wanted, one less if a half is removed.
     *
     * \return Whether the number changed.
     */
    bool setNumLogicalPages(int wanted);

    /**
     * \brief Clears the removed halves where the rules above forbid them.
     *
     * \return False if the number of pages is neither 1 nor 2; such an image is not taken.
     */
    bool enforceRules();
  };

  void initSubPagesInOrder(Qt::LayoutDirection layoutDirection);

  void setLayoutTypeForImpl(const ImageId& imageId, LayoutType layout, bool* modified);

  void setLayoutTypeForAllPagesImpl(LayoutType layout, bool* modified);

  void autoSetLayoutTypeForImpl(const ImageId& imageId, OrthogonalRotation rotation, bool* modified);

  void updateImageMetadataImpl(const ImageId& imageId, const ImageMetadata& metadata, bool* modified);

  std::vector<PageInfo> insertImageImpl(const ImageInfo& newImage,
                                        BeforeOrAfter beforeOrAfter,
                                        const ImageId& existing,
                                        PageView view,
                                        bool& modified);

  void removePagesImpl(const std::set<PageId>& pages, bool& modified);

  PageInfo unremovePageImpl(const PageId& pageId, bool& modified);

  mutable QMutex m_mutex;
  std::vector<ImageDesc> m_images;
  PageId::SubPage m_subPagesInOrder[2];
};


#endif  // ifndef SCANTAILOR_CORE_PROJECTPAGES_H_
