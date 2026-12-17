// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectFilesModel.h"

#include <core/gui/ColorSchemeManager.h>

#include <QBrush>
#include <QVector>
#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

#include "SmartFilenameOrdering.h"

namespace {
struct ItemVisualOrdering {
  bool operator()(const ProjectFilesModel::Item& lhs, const ProjectFilesModel::Item& rhs) const {
    const bool lhsFailed = (lhs.status() == ProjectFilesModel::Item::STATUS_LOAD_FAILED);
    const bool rhsFailed = (rhs.status() == ProjectFilesModel::Item::STATUS_LOAD_FAILED);
    if (lhsFailed != rhsFailed) {
      // Failed ones go to the top.
      return lhsFailed;
    }
    return SmartFilenameOrdering()(lhs.fileInfo(), rhs.fileInfo());
  }
};
}  // namespace

ProjectFilesModel::ProjectFilesModel() = default;

ProjectFilesModel::~ProjectFilesModel() = default;

std::vector<QFileInfo> ProjectFilesModel::files() const {
  std::vector<QFileInfo> result;
  result.reserve(m_items.size());
  for (const Item& item : m_items) {
    result.push_back(item.fileInfo());
  }
  return result;
}

std::vector<ProjectFilesModel::Item> ProjectFilesModel::itemsForSelection(const QItemSelection& selection) const {
  std::vector<Item> result;
  for (const QItemSelectionRange& range : selection) {
    for (int row = range.top(); row <= range.bottom(); ++row) {
      result.push_back(m_items[row]);
    }
  }
  return result;
}

void ProjectFilesModel::clear() {
  if (m_items.empty()) {
    return;
  }
  beginRemoveRows(QModelIndex(), 0, static_cast<int>(m_items.size() - 1));
  m_items.clear();
  endRemoveRows();
}

void ProjectFilesModel::append(std::vector<Item> items) {
  if (items.empty()) {
    return;
  }
  beginInsertRows(QModelIndex(), static_cast<int>(m_items.size()),
                  static_cast<int>(m_items.size() + items.size() - 1));
  m_items.insert(m_items.end(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
  endInsertRows();
}

void ProjectFilesModel::assign(std::vector<Item> items) {
  clear();
  append(std::move(items));
}

void ProjectFilesModel::remove(const QItemSelection& selection) {
  if (selection.isEmpty()) {
    return;
  }

  using Range = std::pair<int, int>;
  QVector<Range> sortedRanges;
  for (const auto& range : selection) {
    sortedRanges.push_back(Range(range.top(), range.bottom()));
  }

  std::sort(sortedRanges.begin(), sortedRanges.end(),
            [](const Range& lhs, const Range& rhs) { return lhs.first < rhs.first; });

  int rowsRemoved = 0;
  for (const Range& range : sortedRanges) {
    const int first = range.first - rowsRemoved;
    const int last = range.second - rowsRemoved;
    beginRemoveRows(QModelIndex(), first, last);
    m_items.erase(m_items.begin() + first, m_items.begin() + (last + 1));
    endRemoveRows();
    rowsRemoved += last - first + 1;
  }
}

void ProjectFilesModel::prepareForLoadingFiles() {
  std::deque<int> itemIndexes;
  const auto numItems = static_cast<int>(m_items.size());
  for (int i = 0; i < numItems; ++i) {
    itemIndexes.push_back(i);
  }

  std::sort(itemIndexes.begin(), itemIndexes.end(),
            [this](int lhs, int rhs) { return ItemVisualOrdering()(m_items[lhs], m_items[rhs]); });

  m_itemsToLoad.swap(itemIndexes);
}

ProjectFilesModel::LoadStatus ProjectFilesModel::loadNextFile() {
  if (m_itemsToLoad.empty()) {
    return NO_MORE_FILES;
  }

  const int itemIdx = m_itemsToLoad.front();
  Item& item = m_items[itemIdx];
  QStringList loadErrors;
  QStringList partialReads;
  std::optional<ImageFileInfo> loaded = ImageFileInfo::load(item.fileInfo(), &loadErrors, &partialReads);

  LoadStatus status;
  if (loaded.has_value()) {
    status = LOAD_OK;
    item.perPageMetadata().swap(loaded->imageInfo());
    item.setStatus(Item::STATUS_LOAD_OK);
    item.setLoadError(QString());
    item.setPartialReads(partialReads);
  } else {
    status = LOAD_FAILED;
    item.setStatus(Item::STATUS_LOAD_FAILED);
    item.setLoadError(loadErrors.join(QLatin1Char('\n')));
  }
  const QModelIndex idx(index(itemIdx, 0));
  emit dataChanged(idx, idx);

  m_itemsToLoad.pop_front();
  return status;
}

int ProjectFilesModel::rowCount(const QModelIndex& /*parent*/) const {
  return static_cast<int>(m_items.size());
}

QVariant ProjectFilesModel::data(const QModelIndex& index, const int role) const {
  const Item& item = m_items[index.row()];
  switch (role) {
    case Qt::DisplayRole:
      return item.fileInfo().fileName();
    case Qt::ForegroundRole:
      // Only the files that failed to load stand out; the others need no attention.
      if (item.status() == Item::STATUS_LOAD_FAILED) {
        return QBrush(ColorSchemeManager::instance().getColorParam("ErrorText"));
      }
      return QVariant();
    case Qt::ToolTipRole:
      if (!item.loadError().isEmpty()) {
        return item.loadError();
      }
      break;
    default:
      break;
  }
  return QVariant();
}

Qt::ItemFlags ProjectFilesModel::flags(const QModelIndex& index) const {
  return m_items[index.row()].flags();
}

ProjectFilesSortingModel::ProjectFilesSortingModel(ProjectFilesModel& delegate) : m_delegate(delegate) {
  setSourceModel(&delegate);
  setDynamicSortFilter(true);
  sort(0);
}

bool ProjectFilesSortingModel::lessThan(const QModelIndex& lhs, const QModelIndex& rhs) const {
  const ProjectFilesModel::Item& lhsItem = m_delegate.item(lhs);
  const ProjectFilesModel::Item& rhsItem = m_delegate.item(rhs);
  return ItemVisualOrdering()(lhsItem, rhsItem);
}
