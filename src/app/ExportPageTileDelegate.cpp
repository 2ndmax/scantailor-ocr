// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportPageTileDelegate.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionButton>
#include <QToolTip>
#include <algorithm>

#include "AccentFrameButton.h"
#include "Application.h"
#include "ColorSchemeManager.h"
#include "ExportPage.h"
#include "ExportPageModel.h"
#include "ExportQuality.h"
#include "ThumbnailBase.h"

QString ExportPageTileDelegate::warningSign() {
  // Characters that emoji fonts show in color, such as Segoe UI Emoji on Windows.
  return QString(QChar(0x26A0));
}

QString ExportPageTileDelegate::informationSign() {
  return QStringLiteral(u"ℹ️");
}

QSize ExportPageTileDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& /*index*/) const {
  const int lineHeight = option.fontMetrics.height();
  return QSize(TILE_WIDTH, TILE_MARGIN + headerHeight(option) + TILE_MARGIN + THUMBNAIL_SIZE.height() + TILE_MARGIN
                               + lineHeight + TILE_MARGIN);
}

void ExportPageTileDelegate::paint(QPainter* painter,
                                   const QStyleOptionViewItem& option,
                                   const QModelIndex& index) const {
  const QStyle* style = option.widget ? option.widget->style() : QApplication::style();
  // QListView#exportPageList sets the imageView canvas background in QSS, which replaces Window/Base on
  // option.palette; read the application palette so each card keeps the normal Window surface and contrast.
  const QPalette palette = QApplication::palette();
  const bool checkable = index.flags().testFlag(Qt::ItemIsUserCheckable);
  const bool included = checkable && (index.data(Qt::CheckStateRole).toInt() == Qt::Checked);
  const bool selected = option.state.testFlag(QStyle::State_Selected);

  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);
  // Square or rounded corners, as the buttons of the color scheme.
  const bool rounded = ColorSchemeManager::instance().hasRoundedCorners();

  // Frame; selected tiles have one in the accent color.
  const QRectF frame = QRectF(option.rect).adjusted(1.5, 1.5, -1.5, -1.5);
  const double frameRadius = rounded ? 4.0 : 0.0;
  const QColor cardBackground = ColorSchemeManager::instance().getColorParam(QStringLiteral("ExportTileBackground"));
  const QColor cardBorder = ColorSchemeManager::instance().getColorParam(QStringLiteral("ExportTileBorder"));
  painter->setBrush(cardBackground);
  painter->setPen(selected ? QPen(AccentFrameButton::accentColor(), 2) : QPen(cardBorder, 1));
  painter->drawRoundedRect(frame, frameRadius, frameRadius);

  // Tick.
  if (checkable) {
    QStyleOptionButton check;
    check.rect = checkRect(option);
    check.state = QStyle::State_Enabled | (included ? QStyle::State_On : QStyle::State_Off);
    style->drawPrimitive(QStyle::PE_IndicatorCheckBox, &check, painter, option.widget);
  }

  // Position in the PDF.
  const int position = index.data(ExportPageModel::PositionRole).toInt();
  if (position > 0) {
    QFont font = option.font;
    font.setBold(true);
    const QFontMetrics metrics(font);
    const QString text = QString::number(position);
    const int height = headerHeight(option);
    const int width = std::max(height, metrics.horizontalAdvance(text) + 10);
    const QRect badge(option.rect.right() - TILE_MARGIN - width + 1, option.rect.top() + TILE_MARGIN, width, height);
    painter->setFont(font);
    painter->setPen(palette.color(QPalette::WindowText));
    painter->drawText(badge, Qt::AlignCenter, text);
  }

  // Warning or information sign, in the middle between tick and position.
  const int sign = index.data(ExportPageModel::SignRole).toInt();
  const QRect header(option.rect.left(), option.rect.top() + TILE_MARGIN, option.rect.width(), headerHeight(option));
  if (sign != ExportPageModel::None) {
    QFont font = option.font;
    font.setBold(true);
    painter->setFont(font);
    painter->setPen(palette.color(QPalette::WindowText));
    painter->drawText(header, Qt::AlignCenter, (sign == ExportPageModel::Warning) ? warningSign() : informationSign());
  }

  // Pages left out of the PDF are drawn faded; pages not output yet are not, so that their
  // placeholder stays readable.
  if (checkable && !included) {
    painter->setOpacity(0.4);
  }

  // Thumbnail.
  const int thumbnailTop = option.rect.top() + TILE_MARGIN + headerHeight(option) + TILE_MARGIN;
  const QRect thumbnailRect(option.rect.left() + (option.rect.width() - THUMBNAIL_SIZE.width()) / 2, thumbnailTop,
                            THUMBNAIL_SIZE.width(), THUMBNAIL_SIZE.height());
  drawThumbnail(*painter, thumbnailRect, index);

  // File name.
  const QRect textRect = nameRect(option);
  painter->setFont(option.font);
  painter->setPen(palette.color(QPalette::WindowText));
  painter->drawText(
      textRect, Qt::AlignHCenter | Qt::AlignVCenter,
      option.fontMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, textRect.width()));

  painter->restore();
}

bool ExportPageTileDelegate::editorEvent(QEvent* event,
                                         QAbstractItemModel* model,
                                         const QStyleOptionViewItem& option,
                                         const QModelIndex& index) {
  if (!index.flags().testFlag(Qt::ItemIsUserCheckable)) {
    return false;
  }
  bool toggle = false;
  if ((event->type() == QEvent::MouseButtonRelease) || (event->type() == QEvent::MouseButtonDblClick)) {
    const auto* mouseEvent = static_cast<QMouseEvent*>(event);
    const QPoint pos = mouseEvent->position().toPoint();
    if ((mouseEvent->button() != Qt::LeftButton) || !checkRect(option).adjusted(-2, -2, 2, 2).contains(pos)) {
      return false;
    }
    // A double click toggles once (on release), not twice.
    toggle = (event->type() == QEvent::MouseButtonRelease);
    if (!toggle) {
      return true;
    }
  } else if (event->type() == QEvent::KeyPress) {
    const int key = static_cast<QKeyEvent*>(event)->key();
    toggle = (key == Qt::Key_Space) || (key == Qt::Key_Select);
  }
  if (!toggle) {
    return false;
  }
  const bool included = (index.data(Qt::CheckStateRole).toInt() == Qt::Checked);
  return model->setData(index, included ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
}

bool ExportPageTileDelegate::helpEvent(QHelpEvent* event,
                                       QAbstractItemView* view,
                                       const QStyleOptionViewItem& option,
                                       const QModelIndex& index) {
  if (event->type() != QEvent::ToolTip) {
    return QStyledItemDelegate::helpEvent(event, view, option, index);
  }
  // The list may hand over the nearest tile for the background beside it; only the tile itself has a tooltip.
  // REVIEW-NOTE (2026-11): no regression test -> qt_tests doesn't build the views of the app. Fixed after a hand
  // test.
  if (!option.rect.contains(event->pos())) {
    QToolTip::hideText();
    return true;
  }
  const QString tip = nameRect(option).contains(event->pos()) ? index.data(Qt::DisplayRole).toString()
                                                              : index.data(Qt::ToolTipRole).toString();
  if (tip.isEmpty()) {
    QToolTip::hideText();
  } else {
    // Bound to the tile, so that the same text over another tile moves along.
    QToolTip::showText(event->globalPos(), Application::wrapToolTip(tip), view->viewport(), option.rect);
  }
  return true;
}

QRect ExportPageTileDelegate::nameRect(const QStyleOptionViewItem& option) {
  const int top
      = option.rect.top() + TILE_MARGIN + headerHeight(option) + TILE_MARGIN + THUMBNAIL_SIZE.height() + TILE_MARGIN;
  return QRect(option.rect.left() + TILE_MARGIN, top, option.rect.width() - 2 * TILE_MARGIN,
               option.fontMetrics.height());
}

int ExportPageTileDelegate::headerHeight(const QStyleOptionViewItem& option) {
  const QStyle* style = option.widget ? option.widget->style() : QApplication::style();
  return std::max(option.fontMetrics.height() + 4, style->pixelMetric(QStyle::PM_IndicatorHeight));
}

QRect ExportPageTileDelegate::checkRect(const QStyleOptionViewItem& option) {
  const QStyle* style = option.widget ? option.widget->style() : QApplication::style();
  const QSize size(style->pixelMetric(QStyle::PM_IndicatorWidth), style->pixelMetric(QStyle::PM_IndicatorHeight));
  const int top = option.rect.top() + TILE_MARGIN + (headerHeight(option) - size.height()) / 2;
  return QRect(QPoint(option.rect.left() + TILE_MARGIN, top), size);
}

void ExportPageTileDelegate::drawThumbnail(QPainter& painter, const QRect& area, const QModelIndex& index) {
  const QPixmap thumbnail = index.data(Qt::DecorationRole).value<QPixmap>();
  const bool missing = !index.flags().testFlag(Qt::ItemIsUserCheckable);
  const bool outdated = index.data(ExportPageModel::OutdatedRole).toBool();
  const QSize original = thumbnail.isNull()
                             ? QSize(qRound(1000 * index.data(ExportPageModel::AspectRole).toDouble()), 1000)
                             : thumbnail.size();
  QRect rect(QPoint(), original.scaled(area.size(), Qt::KeepAspectRatio).expandedTo(QSize(2, 2)));
  rect.moveCenter(area.center());
  painter.save();
  if (thumbnail.isNull()) {
    painter.fillRect(rect, QColor(220, 220, 220));
    if (missing) {
      painter.setPen(QColor(80, 80, 80));
      painter.drawText(rect.adjusted(4, 4, -4, -4), Qt::AlignCenter | Qt::TextWordWrap, tr("Not output yet"));
    }
  } else {
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawPixmap(rect, thumbnail);
  }
  painter.setPen(QColor(160, 160, 160));
  painter.setBrush(Qt::NoBrush);
  painter.drawRect(rect.adjusted(0, 0, -1, -1));
  if (missing || outdated) {
    ThumbnailBase::drawMark(painter, ThumbnailBase::markRect(rect),
                            missing ? ThumbnailBase::INCOMPLETE_MARK : ThumbnailBase::OUTDATED_MARK);
  }
  painter.restore();
}

QString ExportPageTileDelegate::formatPageToolTip(const ExportPage& page, const ProcessingOptions::Pdf& pdfOpts) {
  if (page.kind() == ExportPage::MISSING) {
    return tr("Not output yet. Process the page in the Output step to include it in the export.");
  }
  const ExportQuality::PageQuality quality = ExportQuality::analyzePage(page, pdfOpts);
  const QStringList warnings = ExportQuality::pageWarnings(page, quality, pdfOpts);
  const QStringList notes = ExportQuality::pageNotes(quality);
  // A method, marked if it loses quality.
  auto tiffMethod = [](const int compression) {
    const QString name = ExportPage::tiffCompressionName(compression);
    return ExportPage::isLossyTiffCompression(compression) ? tr("%1 (lossy)", "tooltip").arg(name) : name;
  };
  auto pdfMethod = [](const PdfCompression compression, const bool lossy) {
    const QString name = ExportQuality::pdfMethodName(compression);
    return lossy ? tr("%1 (lossy)", "tooltip").arg(name) : name;
  };

  QString mode;
  QString tiff;
  QString pdf;
  const QString picturePdf = pdfMethod(ExportQuality::pictureCompression(page, pdfOpts), quality.pdfLossy);
  switch (page.kind()) {
    case ExportPage::BITONAL:
      mode = tr("Black and white");
      tiff = tiffMethod(page.pictureCompression());
      pdf = pdfMethod(pdfOpts.bitonalCompression, false);
      break;
    case ExportPage::MRC:
      mode = tr("Mixed, split output");
      tiff = tr("%1 (picture), %2 (text)")
                 .arg(tiffMethod(page.pictureCompression()), tiffMethod(page.textCompression()));
      pdf = tr("%1 (picture), %2 (text)").arg(picturePdf, pdfMethod(pdfOpts.bitonalCompression, false));
      break;
    default:
      if (page.isMixedMode()) {
        mode = tr("Mixed");
      } else if (page.kind() == ExportPage::PALETTE) {
        mode = tr("Color / grayscale, posterized");
      } else {
        mode = tr("Color / grayscale");
      }
      tiff = tiffMethod(page.pictureCompression());
      pdf = picturePdf;
      break;
  }
  QStringList lines;
  if (page.isOutdated()) {
    lines.push_back(
        tr("Changed since the output. The export would show the state of the last output. Process the page in the "
           "Output step to include the changes."));
    lines.push_back(QString());
  }
  lines.push_back(tr("Color mode: %1").arg(mode));
  lines.push_back(tr("Compression TIFF: %1").arg(tiff));
  lines.push_back(tr("Compression PDF: %1").arg(pdf));
  if (!warnings.isEmpty() || !notes.isEmpty()) {
    lines.push_back(QString());
  }
  for (const QString& warning : warnings) {
    lines.push_back(warningSign() + ' ' + warning);
  }
  for (const QString& note : notes) {
    lines.push_back(informationSign() + ' ' + note);
  }
  return lines.join('\n');
}
