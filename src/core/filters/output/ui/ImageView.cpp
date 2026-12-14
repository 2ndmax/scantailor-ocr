// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ImageView.h"

#include <QContextMenuEvent>
#include <QMenu>
#include <QPainter>

#include "../OutputMargins.h"
#include "ApplicationSettings.h"
#include "ImagePresentation.h"
#include "OverlayStyle.h"

namespace output {
ImageView::ImageView(const QImage& image, const QImage& downscaledImage)
    : ImageViewBase(image, downscaledImage, ImagePresentation(QTransform(), QRectF(image.rect())), OutputMargins()),
      m_dragHandler(*this),
      m_zoomHandler(*this) {
  rootInteractionHandler().makeLastFollower(m_dragHandler);
  rootInteractionHandler().makeLastFollower(m_zoomHandler);
  setContextMenuPolicy(Qt::DefaultContextMenu);
}

ImageView::~ImageView() = default;

void ImageView::paintEvent(QPaintEvent* event) {
  ImageViewBase::paintEvent(event);
  if (ApplicationSettings::getInstance().get(ApplicationSettings::OutputShowGuides)) {
    QPainter painter(viewport());
    painter.save();
    drawGuides(painter);
    painter.restore();
  }
}

void ImageView::drawGuides(QPainter& painter) {
  const QRect vp = viewport()->rect();
  const int cx = vp.center().x();
  const int cy = vp.center().y();
  QPen pen(OverlayStyle::pen(OverlayStyle::secondary(), OverlayStyle::Line::Fine));
  pen.setStyle(Qt::DashLine);
  painter.setPen(pen);
  painter.drawLine(cx, vp.top(), cx, vp.bottom());
  painter.drawLine(vp.left(), cy, vp.right(), cy);
}

void ImageView::contextMenuEvent(QContextMenuEvent* event) {
  QMenu menu(this);
  QAction* showGuidesAction = menu.addAction(tr("Show Guides"));
  showGuidesAction->setCheckable(true);
  showGuidesAction->setChecked(ApplicationSettings::getInstance().get(ApplicationSettings::OutputShowGuides));
  connect(showGuidesAction, &QAction::toggled,
          [](bool checked) { ApplicationSettings::getInstance().set(ApplicationSettings::OutputShowGuides, checked); });
  menu.exec(event->globalPos());
  updateViewport();
}
}  // namespace output
