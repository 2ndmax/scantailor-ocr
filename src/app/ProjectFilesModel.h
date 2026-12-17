// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_PROJECTFILESMODEL_H_
#define SCANTAILOR_APP_PROJECTFILESMODEL_H_

#include <QAbstractListModel>
#include <QFileInfo>
#include <QItemSelection>
#include <QSortFilterProxyModel>
#include <QString>
#include <QStringList>
#include <deque>
#include <vector>

#include "ImageFileInfo.h"
#include "ImageMetadata.h"
#include "NonCopyable.h"

class ProjectFilesModel : public QAbstractListModel {
  DECLARE_NON_COPYABLE(ProjectFilesModel)

 public:
  class Item {
   public:
    enum Status { STATUS_DEFAULT, STATUS_LOAD_OK, STATUS_LOAD_FAILED };

    Item(const QFileInfo& fileInfo, Qt::ItemFlags flags)
        : m_fileInfo(fileInfo), m_flags(flags), m_status(STATUS_DEFAULT) {}

    const QFileInfo& fileInfo() const { return m_fileInfo; }

    Qt::ItemFlags flags() const { return m_flags; }

    Status status() const { return m_status; }

    void setStatus(Status status) { m_status = status; }

    const QString& loadError() const { return m_loadError; }

    void setLoadError(const QString& error) { m_loadError = error; }

    const std::vector<ImageMetadata>& perPageMetadata() const { return m_perPageMetadata; }

    std::vector<ImageMetadata>& perPageMetadata() { return m_perPageMetadata; }

    /** See ImageFileInfo::partialReads(). */
    const QStringList& partialReads() const { return m_partialReads; }

    void setPartialReads(const QStringList& reasons) { m_partialReads = reasons; }

   private:
    QFileInfo m_fileInfo;
    Qt::ItemFlags m_flags;
    std::vector<ImageMetadata> m_perPageMetadata;
    Status m_status;
    QString m_loadError;
    QStringList m_partialReads;
  };

  enum LoadStatus { LOAD_OK, LOAD_FAILED, NO_MORE_FILES };

  ProjectFilesModel();

  ~ProjectFilesModel() override;

  std::vector<QFileInfo> files() const;

  const Item& item(const QModelIndex& index) const { return m_items[index.row()]; }

  const std::vector<Item>& items() const { return m_items; }

  std::vector<Item> itemsForSelection(const QItemSelection& selection) const;

  size_t count() const { return m_items.size(); }

  void clear();

  void append(std::vector<Item> items);

  void assign(std::vector<Item> items);

  void remove(const QItemSelection& selection);

  void prepareForLoadingFiles();

  LoadStatus loadNextFile();

 private:
  int rowCount(const QModelIndex& parent) const override;

  QVariant data(const QModelIndex& index, int role) const override;

  Qt::ItemFlags flags(const QModelIndex& index) const override;

  std::vector<Item> m_items;
  std::deque<int> m_itemsToLoad;
};


class ProjectFilesSortingModel : public QSortFilterProxyModel {
  DECLARE_NON_COPYABLE(ProjectFilesSortingModel)

 public:
  explicit ProjectFilesSortingModel(ProjectFilesModel& delegate);

 private:
  bool lessThan(const QModelIndex& lhs, const QModelIndex& rhs) const override;

  ProjectFilesModel& m_delegate;
};


#endif  // ifndef SCANTAILOR_APP_PROJECTFILESMODEL_H_
