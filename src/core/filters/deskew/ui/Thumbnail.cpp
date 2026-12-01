// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Thumbnail.h"

#include <OverlayStyle.h>

#include <QPainter>
#include <utility>

namespace deskew {
Thumbnail::Thumbnail(std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
                     const QSizeF& maxSize,
                     const ImageId& imageId,
                     const ImageTransformation& xform,
                     bool deviant)
    : ThumbnailBase(std::move(thumbnailCache), maxSize, imageId, xform) {
  if (deviant) {
    addMark(this, DEVIANT_MARK);
  }
}

void Thumbnail::prePaintOverImage(QPainter& painter,
                                  const QTransform& /*imageToDisplay*/,
                                  const QTransform& /*thumbToDisplay*/) {
  painter.setRenderHint(QPainter::Antialiasing, false);

  painter.setPen(OverlayStyle::pen(OverlayStyle::primary(70), OverlayStyle::Line::Thumbnail));

  const QRectF boundingRect(this->boundingRect());

  const double cellSize = 8;
  const double left = boundingRect.left();
  const double right = boundingRect.right();
  const double top = boundingRect.top();
  const double bottom = boundingRect.bottom();
  const double w = boundingRect.width();
  const double h = boundingRect.height();

  const QPointF center(boundingRect.center());
  QVector<QLineF> lines;
  for (int i = 0;; ++i) {
    const double y = center.y() - i * cellSize;
    if (!(y > 0.0)) {
      break;
    }
    lines.push_back(QLineF(left, y, right, y));
  }
  for (int i = 1;; ++i) {
    const double y = center.y() + i * cellSize;
    if (!(y < h)) {
      break;
    }
    lines.push_back(QLineF(left, y, right, y));
  }
  for (int i = 0;; ++i) {
    const double x = center.x() - i * cellSize;
    if (!(x > 0.0)) {
      break;
    }
    lines.push_back(QLineF(x, top, x, bottom));
  }
  for (int i = 1;; ++i) {
    const double x = center.x() + i * cellSize;
    if (!(x < w)) {
      break;
    }
    lines.push_back(QLineF(x, top, x, bottom));
  }
  painter.drawLines(lines);

}  // Thumbnail::paintOverImage
}  // namespace deskew
