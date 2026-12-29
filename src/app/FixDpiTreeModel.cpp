// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "FixDpiTreeModel.h"

#include <QCoreApplication>
#include <QDir>
#include <algorithm>

namespace {
StateIcon::Color stateColor(const ImageMetadata& metadata) {
  switch (metadata.worseDpiStatus()) {
    case ImageMetadata::DPI_OK:
      return StateIcon::Green;
    case ImageMetadata::DPI_UNDEFINED:
    case ImageMetadata::DPI_TOO_SMALL_TO_PROCESS:
      return StateIcon::Red;
    default:
      return StateIcon::Yellow;
  }
}

QString trFixDpi(const char* text) {
  return QCoreApplication::translate("FixDpiDialog", text);
}
}  // namespace

FixDpiTreeModel::Tag FixDpiTreeModel::m_folderNodeId;

FixDpiTreeModel::FixDpiTreeModel(const std::vector<ImageFileInfo>& files) : m_files(files) {
  const auto numFiles = static_cast<int>(m_files.size());
  for (int i = 0; i < numFiles; ++i) {
    const QString path(m_files[i].fileInfo().absolutePath());
    auto folder = std::find_if(m_folders.begin(), m_folders.end(),
                               [&path](const Folder& folder) { return folder.path == path; });
    if (folder == m_folders.end()) {
      m_folders.push_back(Folder{path, {}});
      folder = m_folders.end() - 1;
    }
    const auto numImages = static_cast<int>(m_files[i].imageInfo().size());
    for (int j = 0; j < numImages; ++j) {
      folder->images.push_back(Image{i, j});
    }
  }
}

bool FixDpiTreeModel::allDpisDefined() const {
  return std::all_of(m_folders.begin(), m_folders.end(), [this](const Folder& folder) {
    return std::all_of(folder.images.begin(), folder.images.end(),
                       [this](const Image& image) { return metadataOf(image).isDpiOK(); });
  });
}

int FixDpiTreeModel::imageCount() const {
  int count = 0;
  for (const Folder& folder : m_folders) {
    count += static_cast<int>(folder.images.size());
  }
  return count;
}

int FixDpiTreeModel::notOkImageCount() const {
  int count = 0;
  for (const Folder& folder : m_folders) {
    count += notOkImageCount(folder);
  }
  return count;
}

int FixDpiTreeModel::notOkImageCount(const Folder& folder) const {
  return static_cast<int>(std::count_if(folder.images.begin(), folder.images.end(),
                                        [this](const Image& image) { return metadataOf(image).needsFixing(); }));
}

StateIcon::Color FixDpiTreeModel::stateColor(const Folder& folder) const {
  StateIcon::Color color = StateIcon::Green;
  for (const Image& image : folder.images) {
    switch (::stateColor(metadataOf(image))) {
      case StateIcon::Red:
        return StateIcon::Red;
      case StateIcon::Yellow:
        color = StateIcon::Yellow;
        break;
      default:
        break;
    }
  }
  return color;
}

bool FixDpiTreeModel::isVisibleForFilter(const QModelIndex& parent, const int row) const {
  if (!parent.isValid()) {
    // A folder.
    return notOkImageCount(m_folders[row]) > 0;
  }
  // An image.
  return metadataOf(m_folders[parent.row()].images[row]).needsFixing();
}

void FixDpiTreeModel::applyDpiToSelection(const FixDpiScope scope, const Dpi& dpi, const QItemSelection& selection) {
  // The tree doesn't change its rows here, so the indexes stay valid.
  const auto indexes = selection.indexes();
  for (const QModelIndex& index : indexes) {
    if (index.column() != 0) {
      continue;
    }
    for (const Image& image : imagesOf(index, scope)) {
      ImageMetadata& metadata = m_files[image.fileIdx].imageInfo()[image.imageIdx];
      metadata = ImageMetadata(metadata.size(), dpi);
    }
  }

  // Images, their folders and the counts of other folders may have changed.
  const int numFolders = rowCount(QModelIndex());
  for (int i = 0; i < numFolders; ++i) {
    const QModelIndex folderIndex(index(i, 0, QModelIndex()));
    const int numImages = rowCount(folderIndex);
    if (numImages > 0) {
      emit dataChanged(index(0, 0, folderIndex), index(numImages - 1, 1, folderIndex));
    }
  }
  if (numFolders > 0) {
    emit dataChanged(index(0, 0, QModelIndex()), index(numFolders - 1, 1, QModelIndex()));
  }
}

std::vector<QSize> FixDpiTreeModel::pixelSizesOf(const QModelIndex& index, const FixDpiScope scope) const {
  std::vector<QSize> sizes;
  for (const Image& image : imagesOf(index, scope)) {
    const QSize& size = metadataOf(image).size();
    if (std::find(sizes.begin(), sizes.end(), size) == sizes.end()) {
      sizes.push_back(size);
    }
  }
  return sizes;
}

const ImageMetadata& FixDpiTreeModel::metadataOf(const Image& image) const {
  return m_files[image.fileIdx].imageInfo()[image.imageIdx];
}

std::vector<FixDpiTreeModel::Image> FixDpiTreeModel::imagesOf(const QModelIndex& index, const FixDpiScope scope) const {
  const QModelIndex parent(index.parent());
  if (parent.isValid()) {
    // An image on its own.
    return {m_folders[parent.row()].images[index.row()]};
  }

  std::vector<Image> images;
  for (const Image& image : m_folders[index.row()].images) {
    if ((scope == FixDpiScope::ALL) || metadataOf(image).needsFixing()) {
      images.push_back(image);
    }
  }
  return images;
}

QSize FixDpiTreeModel::commonDpi(const QModelIndex& index, const FixDpiScope scope) const {
  const std::vector<Image> images(imagesOf(index, scope));
  if (images.empty()) {
    return QSize();
  }

  // Not Dpi::toSize(), which drops a resolution with only one axis defined.
  const auto sizeOf = [this](const Image& image) {
    const Dpi& dpi = metadataOf(image).dpi();
    return QSize(dpi.horizontal(), dpi.vertical());
  };
  const QSize dpi(sizeOf(images.front()));
  for (const Image& image : images) {
    if (sizeOf(image) != dpi) {
      return QSize();
    }
  }
  return dpi;
}

QString FixDpiTreeModel::dpiText(const ImageMetadata& metadata) {
  const Dpi& dpi = metadata.dpi();
  const QString text(QString("%1 %2 %3 dpi").arg(dpi.horizontal()).arg(QChar(0x00D7)).arg(dpi.vertical()));
  switch (metadata.worseDpiStatus()) {
    case ImageMetadata::DPI_OK:
      return text;
    case ImageMetadata::DPI_UNDEFINED:
      return trFixDpi("undefined");
    case ImageMetadata::DPI_TOO_LARGE:
      return trFixDpi("%1, too large").arg(text);
    case ImageMetadata::DPI_TOO_SMALL:
    case ImageMetadata::DPI_TOO_SMALL_FOR_THIS_PIXEL_SIZE:
    case ImageMetadata::DPI_TOO_SMALL_TO_PROCESS:
      return trFixDpi("%1, too small").arg(text);
  }
  return text;
}

int FixDpiTreeModel::columnCount(const QModelIndex& /*parent*/) const {
  return 2;
}

int FixDpiTreeModel::rowCount(const QModelIndex& parent) const {
  if (!parent.isValid()) {
    // Folders.
    return static_cast<int>(m_folders.size());
  } else if ((parent.internalPointer() == &m_folderNodeId) && (parent.column() == 0)) {
    // Images within a folder.
    return static_cast<int>(m_folders[parent.row()].images.size());
  } else {
    // Children of an image.
    return 0;
  }
}

QModelIndex FixDpiTreeModel::index(const int row, const int column, const QModelIndex& parent) const {
  if (!hasIndex(row, column, parent)) {
    return QModelIndex();
  }
  if (!parent.isValid()) {
    // A folder.
    return createIndex(row, column, &m_folderNodeId);
  } else if (parent.internalPointer() == &m_folderNodeId) {
    // An image within a folder.
    return createIndex(row, column, (void*) &m_folders[parent.row()]);
  }
  return QModelIndex();
}

QModelIndex FixDpiTreeModel::parent(const QModelIndex& index) const {
  const void* const ptr = index.internalPointer();

  if (!index.isValid() || (ptr == &m_folderNodeId)) {
    // Folder -> tree root.
    return QModelIndex();
  }
  // Image -> folder.
  const auto* folder = static_cast<const Folder*>(ptr);
  return createIndex(static_cast<int>(folder - &m_folders[0]), 0, &m_folderNodeId);
}

QVariant FixDpiTreeModel::data(const QModelIndex& index, const int role) const {
  if (!index.isValid()) {
    // Should not happen.
    return QVariant();
  }

  if (role == DPI_ROLE) {
    return commonDpi(index, FixDpiScope::ALL);
  } else if (role == NOT_OK_DPI_ROLE) {
    return commonDpi(index, FixDpiScope::NOT_OK);
  } else if (role == Qt::DecorationRole) {
    if (index.column() != 0) {
      return QVariant();
    }
  } else if ((role != Qt::DisplayRole) && (role != Qt::ToolTipRole)) {
    return QVariant();
  }

  if (index.internalPointer() == &m_folderNodeId) {
    // Folder.
    const Folder& folder = m_folders[index.row()];
    if (role == Qt::DecorationRole) {
      return StateIcon::pixmap(stateColor(folder));
    }
    if (index.column() == 0) {
      return QDir::toNativeSeparators(folder.path);
    }
    if (m_folders.size() <= 1) {
      return QVariant();
    }
    return trFixDpi("%1 of %2 need fixing").arg(notOkImageCount(folder)).arg(static_cast<int>(folder.images.size()));
  }

  // Image.
  const auto* folder = static_cast<const Folder*>(index.internalPointer());
  const Image& image = folder->images[index.row()];
  if (role == Qt::DecorationRole) {
    return StateIcon::pixmap(::stateColor(metadataOf(image)));
  }
  if (index.column() == 1) {
    return dpiText(metadataOf(image));
  }
  const ImageFileInfo& file = m_files[image.fileIdx];
  if (role == Qt::ToolTipRole) {
    return QDir::toNativeSeparators(file.fileInfo().absoluteFilePath());
  }
  const QString fname(file.fileInfo().fileName());
  // The real page number, as pages of a multi-page file may have been removed from the project.
  const std::vector<int>& pageNumbers = file.pageNumbers();
  if ((image.imageIdx < static_cast<int>(pageNumbers.size())) && (pageNumbers[image.imageIdx] > 0)) {
    return trFixDpi("%1 (page %2)").arg(fname).arg(pageNumbers[image.imageIdx]);
  }
  if (file.imageInfo().size() == 1) {
    return fname;
  }
  // Page numbers aren't known (files to import): they are the position in the file.
  return trFixDpi("%1 (page %2)").arg(fname).arg(image.imageIdx + 1);
}

FixDpiFilterModel::FixDpiFilterModel(FixDpiTreeModel& delegate) : m_delegate(delegate), m_needFixingOnly(false) {
  setDynamicSortFilter(true);
  setSourceModel(&delegate);
}

void FixDpiFilterModel::setNeedFixingOnly(const bool needFixingOnly) {
  if (m_needFixingOnly != needFixingOnly) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    m_needFixingOnly = needFixingOnly;
    endFilterChange();
#else
    m_needFixingOnly = needFixingOnly;
    invalidateFilter();
#endif
  }
}

bool FixDpiFilterModel::filterAcceptsRow(const int sourceRow, const QModelIndex& sourceParent) const {
  return !m_needFixingOnly || m_delegate.isVisibleForFilter(sourceParent, sourceRow);
}

QVariant FixDpiFilterModel::data(const QModelIndex& index, int role) const {
  if (m_needFixingOnly && (role == FixDpiTreeModel::DPI_ROLE)) {
    role = FixDpiTreeModel::NOT_OK_DPI_ROLE;
  }
  return QSortFilterProxyModel::data(index, role);
}
