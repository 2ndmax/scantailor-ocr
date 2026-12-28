// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_EXPORTPAGEMODEL_H_
#define SCANTAILOR_APP_EXPORTPAGEMODEL_H_

#include <QAbstractListModel>
#include <QPixmap>
#include <memory>
#include <set>
#include <vector>

#include "ExportPage.h"
#include "ExportQuality.h"
#include "ThumbnailPixmapCache.h"

/** The export order and ticks. Highlighting tiles for moving is independent of the export. */
class ExportPageModel : public QAbstractListModel {
  Q_OBJECT

 public:
  enum Role { PositionRole = Qt::UserRole, SignRole, OutdatedRole, AspectRole };
  enum Sign { None, Information, Warning };

  ExportPageModel(std::shared_ptr<ThumbnailPixmapCache> cache,
                  std::shared_ptr<const ProcessingOptions> options,
                  QObject* parent = nullptr);

  int rowCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
  Qt::ItemFlags flags(const QModelIndex& index) const override;
  bool setData(const QModelIndex& index, const QVariant& value, int role) override;
  Qt::DropActions supportedDropActions() const override { return Qt::MoveAction; }
  bool moveRows(const QModelIndex& source, int first, int count, const QModelIndex& destination, int before) override;
  bool removeRows(int first, int count, const QModelIndex& parent = {}) override;

  void setPages(std::vector<ExportPage> pages);
  void setAllChecked(bool checked);
  void compressionChanged();

  int missingCount() const { return m_missing; }
  int outdatedCount() const { return m_outdated; }
  const QStringList& checkedFiles() const { return m_checkedFiles; }
  std::vector<ExportPage> checkedPages(int* outdated) const;
  std::set<PageId> pagesToOutput() const;
  ExportQuality::QualitySummary qualitySummary() const;

 signals:
  void exportChanged();

 private:
  class ThumbnailHandler;

  struct Row {
    ExportPage page;
    QString key;
    bool checked = false;
    int position = 0;
    QPixmap thumbnail{};
    std::shared_ptr<ThumbnailHandler> request{};

    bool available() const { return page.kind() != ExportPage::MISSING; }
  };

  void renumber();
  void notifyChange();
  void requestThumbnail(const QPersistentModelIndex& index);
  void showThumbnail(const QModelIndex& index, const QPixmap& thumbnail);

  std::shared_ptr<ThumbnailPixmapCache> m_cache;
  std::shared_ptr<const ProcessingOptions> m_options;
  std::vector<Row> m_rows;
  QStringList m_checkedFiles;
  int m_missing = 0;
  int m_outdated = 0;
  double m_aspect = 0;
};
#endif  // SCANTAILOR_APP_EXPORTPAGEMODEL_H_
