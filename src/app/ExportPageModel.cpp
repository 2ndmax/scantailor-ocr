// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportPageModel.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QTimer>
#include <algorithm>
#include <utility>

#include "ExportPageTileDelegate.h"
#include "PdfPageOrder.h"
#include "ThumbnailLoadResult.h"

ExportPageModel::ExportPageModel(std::shared_ptr<ThumbnailPixmapCache> cache,
                                 std::shared_ptr<const ProcessingOptions> options,
                                 QObject* parent)
    : QAbstractListModel(parent), m_cache(std::move(cache)), m_options(std::move(options)) {}

int ExportPageModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

Qt::ItemFlags ExportPageModel::flags(const QModelIndex& index) const {
  if (!index.isValid()) {
    return Qt::ItemIsDropEnabled;
  }
  if (!m_rows[index.row()].available()) {
    return Qt::ItemIsEnabled;
  }
  return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled;
}

QVariant ExportPageModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid()) {
    return {};
  }
  const Row& row = m_rows[index.row()];
  switch (role) {
    case Qt::DisplayRole:
      return QFileInfo(row.key).fileName();
    case Qt::CheckStateRole:
      return row.checked ? Qt::Checked : Qt::Unchecked;
    case Qt::DecorationRole:
      return row.thumbnail;
    case Qt::ToolTipRole:
      return ExportPageTileDelegate::formatPageToolTip(row.page, m_options->pdf);
    case PositionRole:
      return row.position;
    case OutdatedRole:
      return row.page.isOutdated();
    case AspectRole:
      return m_aspect > 0 ? m_aspect : 0.7071;
    case SignRole: {
      const auto quality = ExportQuality::analyzePage(row.page, m_options->pdf);
      return int(quality.hasWarnings() ? Warning : quality.hasNotes() ? Information : None);
    }
    default:
      return {};
  }
}

void ExportPageModel::setPages(std::vector<ExportPage> pages) {
  std::vector<PdfPageOrder::Item> previous;
  QHash<QString, QPixmap> thumbnails;
  for (const Row& row : m_rows) {
    previous.push_back({row.key, row.checked});
    if (!row.thumbnail.isNull()) {
      thumbnails.insert(row.key, row.thumbnail);
    }
  }
  std::vector<QString> keys;
  QHash<QString, int> byFile;
  for (int i = 0; i < static_cast<int>(pages.size()); ++i) {
    keys.push_back(QDir::cleanPath(pages[i].mainFile()));
    byFile.insert(keys.back(), i);
  }

  std::vector<Row> rows;
  rows.reserve(pages.size());
  for (const auto& item : PdfPageOrder::merge(previous, keys)) {
    rows.push_back({std::move(pages[byFile.value(item.key)]), item.key, item.checked});
    Row& row = rows.back();
    if (row.available()) {
      row.thumbnail = thumbnails.value(item.key);
    }
  }
  beginResetModel();
  m_rows = std::move(rows);
  renumber();
  endResetModel();
  emit exportChanged();

  if (m_cache) {
    for (int i = 0; i < rowCount(); ++i) {
      if (m_rows[i].available()) {
        requestThumbnail(index(i));
      }
    }
  }
}

bool ExportPageModel::setData(const QModelIndex& index, const QVariant& value, int role) {
  if (!index.isValid() || role != Qt::CheckStateRole || !m_rows[index.row()].available()) {
    return false;
  }
  Row& row = m_rows[index.row()];
  const bool checked = value.toInt() == Qt::Checked;
  if (checked != row.checked) {
    row.checked = checked;
    renumber();
    notifyChange();
  }
  return true;
}

void ExportPageModel::setAllChecked(bool checked) {
  for (Row& row : m_rows) {
    // Missing files keep their tick for when they become available.
    if (row.available()) {
      row.checked = checked;
    }
  }
  renumber();
  notifyChange();
}

bool ExportPageModel::moveRows(const QModelIndex& source,
                               int first,
                               int count,
                               const QModelIndex& destination,
                               int before) {
  if (source.isValid() || destination.isValid() || first < 0 || count <= 0 || first > rowCount() - count || before < 0
      || before > rowCount() || !beginMoveRows(source, first, first + count - 1, destination, before)) {
    return false;
  }
  auto start = m_rows.begin() + first;
  auto target = m_rows.begin() + before;
  if (before < first) {
    std::rotate(target, start, start + count);
  } else {
    std::rotate(start, start + count, target);
  }
  renumber();
  endMoveRows();
  notifyChange();
  return true;
}

bool ExportPageModel::removeRows(int first, int count, const QModelIndex& parent) {
  if (parent.isValid() || first < 0 || count <= 0 || first > rowCount() - count) {
    return false;
  }
  beginRemoveRows(parent, first, first + count - 1);
  m_rows.erase(m_rows.begin() + first, m_rows.begin() + first + count);
  renumber();
  endRemoveRows();
  notifyChange();
  return true;
}

void ExportPageModel::renumber() {
  m_checkedFiles.clear();
  m_missing = 0;
  m_outdated = 0;
  for (Row& row : m_rows) {
    m_missing += !row.available();
    m_outdated += row.page.isOutdated();
    row.position = 0;
    if (row.available() && row.checked) {
      m_checkedFiles.append(row.key);
      row.position = static_cast<int>(m_checkedFiles.size());
    }
  }
}

void ExportPageModel::notifyChange() {
  if (rowCount()) {
    emit dataChanged(index(0), index(rowCount() - 1), {Qt::CheckStateRole, PositionRole});
  }
  emit exportChanged();
}

void ExportPageModel::compressionChanged() {
  if (rowCount()) {
    emit dataChanged(index(0), index(rowCount() - 1), {SignRole, Qt::ToolTipRole});
  }
}

std::vector<ExportPage> ExportPageModel::checkedPages(int* outdated) const {
  std::vector<ExportPage> pages;
  pages.reserve(m_checkedFiles.size());
  *outdated = 0;
  for (const Row& row : m_rows) {
    if (row.position) {
      pages.push_back(row.page);
      *outdated += row.page.isOutdated();
    }
  }
  return pages;
}

std::set<PageId> ExportPageModel::pagesToOutput() const {
  std::vector<ExportPage> pages;
  pages.reserve(m_rows.size());
  for (const Row& row : m_rows) {
    pages.push_back(row.page);
  }
  return ExportPage::pagesToOutput(pages);
}

ExportQuality::QualitySummary ExportPageModel::qualitySummary() const {
  std::vector<const ExportPage*> pages;
  pages.reserve(m_checkedFiles.size());
  for (const Row& row : m_rows) {
    if (row.position) {
      pages.push_back(&row.page);
    }
  }
  return ExportQuality::summarize(pages, m_options->pdf);
}

// The index follows its file across moves and becomes invalid on removal or reset.
class ExportPageModel::ThumbnailHandler : public ThumbnailPixmapCache::CompletionHandler {
 public:
  ThumbnailHandler(ExportPageModel* model, QPersistentModelIndex index) : m_model(model), m_index(std::move(index)) {}

  void operator()(const ThumbnailLoadResult& result) override {
    if (!m_index.isValid()) {
      return;
    }
    if (result.status() == ThumbnailLoadResult::LOADED) {
      m_model->showThumbnail(m_index, result.pixmap());
    } else if (result.status() == ThumbnailLoadResult::REQUEST_EXPIRED) {
      QTimer::singleShot(0, m_model, [model = m_model, index = m_index] {
        if (index.isValid()) {
          model->requestThumbnail(index);
        }
      });
    }
    if (m_index.isValid()) {
      m_model->m_rows[m_index.row()].request.reset();
    }
  }

 private:
  ExportPageModel* m_model;
  QPersistentModelIndex m_index;
};

void ExportPageModel::requestThumbnail(const QPersistentModelIndex& index) {
  Row& row = m_rows[index.row()];
  row.request = std::make_shared<ThumbnailHandler>(this, index);
  QPixmap pixmap;
  auto status = m_cache->loadRequest(ImageId(row.page.mainFile()), pixmap, row.request);
  if (status != ThumbnailPixmapCache::QUEUED) {
    row.request.reset();
    if (status == ThumbnailPixmapCache::LOADED) {
      showThumbnail(index, pixmap);
    }
  }
}

void ExportPageModel::showThumbnail(const QModelIndex& idx, const QPixmap& thumbnail) {
  // A project may have thousands of pages and the shared cache may supply much larger images.
  const QSize limit = ExportPageTileDelegate::THUMBNAIL_SIZE * qGuiApp->devicePixelRatio();
  m_rows[idx.row()].thumbnail = limit.expandedTo(thumbnail.size()) == limit
                                    ? thumbnail
                                    : thumbnail.scaled(limit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  if (m_aspect == 0.0 && !thumbnail.isNull()) {
    m_aspect = double(thumbnail.width()) / thumbnail.height();
    emit dataChanged(index(0), index(rowCount() - 1), {Qt::DecorationRole, AspectRole});
  } else {
    emit dataChanged(idx, idx, {Qt::DecorationRole});
  }
}
