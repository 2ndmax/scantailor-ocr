// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_FIXDPITREEMODEL_H_
#define SCANTAILOR_APP_FIXDPITREEMODEL_H_

#include <QAbstractItemModel>
#include <QItemSelection>
#include <QSize>
#include <QSortFilterProxyModel>
#include <QString>
#include <vector>

#include "Dpi.h"
#include "ImageFileInfo.h"
#include "ImageMetadata.h"
#include "NonCopyable.h"
#include "StateIcon.h"

enum class FixDpiScope { ALL, NOT_OK };

/**
 * Presents the images as a two-level tree, as the Relinking dialog does: folders (in the order
 * of their first image) with their images below. Each page of a multi-page file is an image.
 * The second column shows the resolution of an image, or how many images of a folder need fixing.
 * A traffic light icon marks the state of an image, and of a folder that of its worst image.
 */
class FixDpiTreeModel : public QAbstractItemModel {
  DECLARE_NON_COPYABLE(FixDpiTreeModel)

 public:
  // Requests the resolution all images of an item have in common, as a QSize, undefined values
  // included; an invalid QSize if they have different ones.
  static constexpr int DPI_ROLE = Qt::UserRole;
  // Same as the one above, but only images that need fixing will be considered.
  // FixDpiFilterModel answers DPI_ROLE with this one while it shows only those images.
  static constexpr int NOT_OK_DPI_ROLE = Qt::UserRole + 1;

  explicit FixDpiTreeModel(const std::vector<ImageFileInfo>& files);

  const std::vector<ImageFileInfo>& files() const { return m_files; }

  /** Whether no image has an undefined resolution; doubtful ones don't count here. */
  bool allDpisDefined() const;

  int imageCount() const;

  int notOkImageCount() const;

  bool isVisibleForFilter(const QModelIndex& parent, int row) const;

  void applyDpiToSelection(FixDpiScope scope, const Dpi& dpi, const QItemSelection& selection);

  /** The pixel sizes of the images an item stands for, each once: of a folder or of one image. */
  std::vector<QSize> pixelSizesOf(const QModelIndex& index, FixDpiScope scope) const;

 private:
  struct Image {
    int fileIdx;
    int imageIdx;
  };

  struct Folder {
    QString path;
    std::vector<Image> images;
  };

  struct Tag {};

  int columnCount(const QModelIndex& parent) const override;

  int rowCount(const QModelIndex& parent) const override;

  QModelIndex index(int row, int column, const QModelIndex& parent) const override;

  QModelIndex parent(const QModelIndex& index) const override;

  QVariant data(const QModelIndex& index, int role) const override;

  const ImageMetadata& metadataOf(const Image& image) const;

  /**
   * The images of a folder or the single image an item stands for.
   * With NOT_OK, those of a folder are limited to the ones that need fixing.
   */
  std::vector<Image> imagesOf(const QModelIndex& index, FixDpiScope scope) const;

  int notOkImageCount(const Folder& folder) const;

  StateIcon::Color stateColor(const Folder& folder) const;

  QSize commonDpi(const QModelIndex& index, FixDpiScope scope) const;

  static QString dpiText(const ImageMetadata& metadata);

  static Tag m_folderNodeId;

  std::vector<ImageFileInfo> m_files;
  std::vector<Folder> m_folders;
};


class FixDpiFilterModel : public QSortFilterProxyModel {
  DECLARE_NON_COPYABLE(FixDpiFilterModel)

 public:
  explicit FixDpiFilterModel(FixDpiTreeModel& delegate);

  bool needFixingOnly() const { return m_needFixingOnly; }

  /** Shows only the folders and images that need fixing, or all of them. */
  void setNeedFixingOnly(bool needFixingOnly);

 private:
  bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;

  QVariant data(const QModelIndex& index, int role) const override;

  FixDpiTreeModel& m_delegate;
  bool m_needFixingOnly;
};


#endif  // ifndef SCANTAILOR_APP_FIXDPITREEMODEL_H_
