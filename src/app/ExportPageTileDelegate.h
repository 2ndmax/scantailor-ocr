// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_EXPORTPAGETILEDELEGATE_H_
#define SCANTAILOR_APP_EXPORTPAGETILEDELEGATE_H_

#include <QIcon>
#include <QPixmap>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStyledItemDelegate>
#include <functional>

#include "ProcessingOptions.h"

class ExportPage;
class QListWidget;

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

  /** Data of the items of the page list, besides the file name, thumbnail and tick. */
  enum PageRole {
    ENTRY_INDEX_ROLE = Qt::UserRole,
    KEY_ROLE,
    /** The sign above the thumbnail, a PageSign. */
    SIGN_ROLE,
    /** The position of the page in the PDF, starting at 1; 0 if it's not in the PDF. */
    POSITION_ROLE
  };

  /** A warning outweighs information. */
  enum PageSign { NO_SIGN, INFORMATION_SIGN, WARNING_SIGN };

  static QString warningSign();

  /** With the emoji variation selector, as there is no colored character of its own. */
  static QString informationSign();

  /**
   * A thumbnail, or a placeholder in the proportions of the pages if \p thumbnail is null.
   * The placeholder of a page that isn't output yet says so and has the hourglass. A page changed
   * since the output has a circular arrow.
   */
  static QIcon makeThumbnailIcon(const QListWidget* pageList,
                                 const QPixmap& thumbnail,
                                 double placeholderAspect,
                                 bool missing = false,
                                 bool outdated = false);

  /**
   * The tooltip of a tile outside the file name: color mode, compression in the output folder and
   * in the PDF, warnings and notes. Built when it's shown, for the compression chosen then.
   */
  static QString formatPageToolTip(const ExportPage& page, const ProcessingOptions::Pdf& pdfOpts);

  /** \param toolTipProvider Builds the page tooltip when requested for an entry index. */
  explicit ExportPageTileDelegate(std::function<QString(int)> toolTipProvider, QObject* parent = nullptr);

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
  static QRect nameRect(const QStyleOptionViewItem& option);
  static int headerHeight(const QStyleOptionViewItem& option);
  static QRect checkRect(const QStyleOptionViewItem& option);

  std::function<QString(int)> m_toolTipProvider;
};

#endif  // SCANTAILOR_APP_EXPORTPAGETILEDELEGATE_H_
