// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_EXPORTPAGETILEDELEGATE_H_
#define SCANTAILOR_APP_EXPORTPAGETILEDELEGATE_H_

#include <QRect>
#include <QSize>
#include <QString>
#include <QStyledItemDelegate>

#include "ProcessingOptions.h"

class ExportPage;

/**
 * Draws each page of the Export list as a tile: tick, warning sign and position in the PDF on top,
 * the thumbnail in the middle, the file name below.
 */
class ExportPageTileDelegate : public QStyledItemDelegate {
  Q_OBJECT

 public:
  /** The area of a tile the thumbnail is fitted into. */
  static constexpr QSize THUMBNAIL_SIZE{120, 160};
  static constexpr int TILE_MARGIN = 6;
  static constexpr int TILE_WIDTH = THUMBNAIL_SIZE.width() + 4 * TILE_MARGIN;

  static QString warningSign();

  /** With the emoji variation selector, as there is no colored character of its own. */
  static QString informationSign();

  /**
   * The tooltip of a tile outside the file name: color mode, compression in the output folder and
   * in the PDF, warnings and notes. Built when it's shown, for the compression chosen then.
   */
  static QString formatPageToolTip(const ExportPage& page, const ProcessingOptions::Pdf& pdfOpts);

  using QStyledItemDelegate::QStyledItemDelegate;

  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

  bool editorEvent(QEvent* event,
                   QAbstractItemModel* model,
                   const QStyleOptionViewItem& option,
                   const QModelIndex& index) override;

  /** The file name shows its full text, the rest of the tile the information about the page. */
  bool helpEvent(QHelpEvent* event,
                 QAbstractItemView* view,
                 const QStyleOptionViewItem& option,
                 const QModelIndex& index) override;

 private:
  static void drawThumbnail(QPainter& painter, const QRect& area, const QModelIndex& index);
  static QRect nameRect(const QStyleOptionViewItem& option);
  static int headerHeight(const QStyleOptionViewItem& option);
  static QRect checkRect(const QStyleOptionViewItem& option);
};

#endif  // SCANTAILOR_APP_EXPORTPAGETILEDELEGATE_H_
