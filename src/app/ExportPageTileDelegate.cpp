// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportPageTileDelegate.h"

#include <QApplication>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionButton>
#include <QToolTip>
#include <algorithm>
#include <utility>

#include "AccentFrameButton.h"
#include "Application.h"
#include "ColorSchemeManager.h"
#include "ExportPage.h"
#include "ExportQuality.h"
#include "ThumbnailBase.h"

QString ExportPageTileDelegate::warningSign() {
  // Characters that emoji fonts show in color, such as Segoe UI Emoji on Windows.
  return QString(QChar(0x26A0));
}

QString ExportPageTileDelegate::informationSign() {
  return QStringLiteral(u"ℹ️");
}

ExportPageTileDelegate::ExportPageTileDelegate(std::function<QString(int)> toolTipProvider, QObject* parent)
    : QStyledItemDelegate(parent), m_toolTipProvider(std::move(toolTipProvider)) {}

QSize ExportPageTileDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& /*index*/) const {
  const int lineHeight = option.fontMetrics.height();
  return QSize(TILE_WIDTH, TILE_MARGIN + headerHeight(option) + TILE_MARGIN + THUMBNAIL_SIZE.height() + TILE_MARGIN
                               + lineHeight + TILE_MARGIN);
}

void ExportPageTileDelegate::paint(QPainter* painter,
                                   const QStyleOptionViewItem& option,
                                   const QModelIndex& index) const {
  const QStyle* style = option.widget ? option.widget->style() : QApplication::style();
  // QListWidget#exportPageList sets the imageView canvas background in QSS, which replaces Window/Base on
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
  const int position = index.data(POSITION_ROLE).toInt();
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
  const int sign = index.data(SIGN_ROLE).toInt();
  const QRect header(option.rect.left(), option.rect.top() + TILE_MARGIN, option.rect.width(), headerHeight(option));
  if (sign != NO_SIGN) {
    QFont font = option.font;
    font.setBold(true);
    painter->setFont(font);
    painter->setPen(palette.color(QPalette::WindowText));
    painter->drawText(header, Qt::AlignCenter, (sign == WARNING_SIGN) ? warningSign() : informationSign());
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
  const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
  if (!icon.isNull()) {
    icon.paint(painter, thumbnailRect, Qt::AlignCenter);
  }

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
  const QString tip = nameRect(option).contains(event->pos())
                          ? index.data(Qt::DisplayRole).toString()
                          : (m_toolTipProvider ? m_toolTipProvider(index.data(ENTRY_INDEX_ROLE).toInt()) : QString());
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

QIcon ExportPageTileDelegate::makeThumbnailIcon(const QListWidget* pageList,
                                                const QPixmap& thumbnail,
                                                const double placeholderAspect,
                                                const bool missing,
                                                const bool outdated) {
  // All icons have the same size, so that the texts line up.
  const QSize size = pageList->iconSize();
  // Painted in screen pixels, so that the icons stay sharp on scaled screens.
  const qreal dpr = pageList->devicePixelRatioF();
  QPixmap canvas(size * dpr);
  canvas.setDevicePixelRatio(dpr);
  canvas.fill(Qt::transparent);
  QPainter painter(&canvas);
  if (thumbnail.isNull()) {
    // Centered like the thumbnails, which keep their proportions.
    QSize placeholderSize = QSize(qRound(size.height() * placeholderAspect), size.height());
    if (placeholderSize.width() > size.width()) {
      placeholderSize = QSize(size.width(), qRound(size.width() / placeholderAspect));
    }
    placeholderSize = placeholderSize.expandedTo(QSize(2, 2));
    const QPoint topLeft((size.width() - placeholderSize.width()) / 2, (size.height() - placeholderSize.height()) / 2);
    const QRect rect = QRect(topLeft, placeholderSize).adjusted(0, 0, -1, -1);
    painter.fillRect(rect, QColor(220, 220, 220));
    painter.setPen(QColor(160, 160, 160));
    painter.drawRect(rect);
    if (missing) {
      // On the light grey of the placeholder, whatever the color scheme.
      painter.setFont(pageList->font());
      painter.setPen(QColor(80, 80, 80));
      painter.drawText(rect.adjusted(4, 4, -4, -4), Qt::AlignCenter | Qt::TextWordWrap, tr("Not output yet"));
    }
    if (missing || outdated) {
      // A page not output yet waits (hourglass); one changed since the output needs to be output again.
      const ThumbnailBase::Mark mark = missing ? ThumbnailBase::INCOMPLETE_MARK : ThumbnailBase::OUTDATED_MARK;
      ThumbnailBase::drawMark(painter, ThumbnailBase::markRect(rect), mark);
    }
  } else {
    QPixmap scaled = thumbnail.scaled(size * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    scaled.setDevicePixelRatio(dpr);
    const QSize scaledSize = scaled.deviceIndependentSize().toSize();
    const QPoint topLeft((size.width() - scaledSize.width()) / 2, (size.height() - scaledSize.height()) / 2);
    painter.drawPixmap(topLeft, scaled);
    painter.setPen(QColor(160, 160, 160));
    const QRect rect = QRect(topLeft, scaledSize).adjusted(0, 0, -1, -1);
    painter.drawRect(rect);
    if (outdated) {
      // The output file shows an older state of the page.
      ThumbnailBase::drawMark(painter, ThumbnailBase::markRect(rect), ThumbnailBase::OUTDATED_MARK);
    }
  }
  painter.end();
  return QIcon(canvas);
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
