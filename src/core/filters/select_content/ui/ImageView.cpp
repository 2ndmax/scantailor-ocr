// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ImageView.h"

#include <OverlayStyle.h>
#include <TaskStatus.h>

#include <QDebug>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <cmath>

#include "ImagePresentation.h"
#include "ImageTransformation.h"

using namespace imageproc;

namespace select_content {
ImageView::ImageView(const QImage& image,
                     const QImage& downscaledImage,
                     const ContentMask& contentMask,
                     const ImageTransformation& xform,
                     const QRectF& contentRect,
                     const QRectF& pageRect,
                     const bool pageRectEnabled)
    : ImageViewBase(image, downscaledImage, ImagePresentation(xform.transform(), xform.resultingPreCropArea())),
      m_noContentMenu(new QMenu(this)),
      m_haveContentMenu(new QMenu(this)),
      m_contentRect(contentRect.isEmpty() ? QRectF() : contentRect),
      m_pageRect(pageRect),
      m_pageRectEnabled(pageRectEnabled),
      m_pageRectReloadRequested(false),
      m_minBoxSize(10.0, 10.0),
      m_contentMask(contentMask),
      m_adjustmentVerticalModifier(Qt::ControlModifier),
      m_adjustmentHorizontalModifier(Qt::ShiftModifier) {
  interactionState().setDefaultStatusTip(
      tr("Use the context menu to create or remove the content box. Hold Shift to drag a box. Double-click "
         "on content to automatically adjust the content box."));

  const auto configureBox
      = [this](DraggablePoint(&corners)[4], ObjectDragHandler(&cornerHandlers)[4], DraggableLineSegment(&edges)[4],
               ObjectDragHandler(&edgeHandlers)[4], DraggablePolygon& area, ObjectDragHandler& areaHandler,
               const int basePriority, const QString& resizeTip, const QString& moveTip, auto cornerPos,
               auto cornerMove, auto edgePos, auto edgeMove, auto rectPos, auto rectMove, auto dragFinished) {
          for (int i = 0; i < 4; ++i) {
            corners[i].setProximityPriority(basePriority + 1);
            corners[i].setPositionCallback(
                [this, cornerPos, corner = kRectCorners[i]] { return (this->*cornerPos)(corner); });
            corners[i].setMoveRequestCallback(
                [this, cornerMove, corner = kRectCorners[i]](const QPointF& pos, Qt::KeyboardModifiers) {
                  (this->*cornerMove)(corner, pos);
                });
            corners[i].setDragFinishedCallback([this, dragFinished](const QPointF&) { (this->*dragFinished)(); });
            cornerHandlers[i].setObject(&corners[i]);
            cornerHandlers[i].setProximityStatusTip(resizeTip);
            const Qt::CursorShape cornerCursor = rectCornerCursor(i);
            cornerHandlers[i].setProximityCursor(cornerCursor);
            cornerHandlers[i].setInteractionCursor(cornerCursor);

            edges[i].setProximityPriority(basePriority);
            edges[i].setPositionCallback([this, edgePos, edge = kRectEdges[i]] { return (this->*edgePos)(edge); });
            edges[i].setMoveRequestCallback(
                [this, edgeMove, edge = kRectEdges[i]](const QLineF& line, Qt::KeyboardModifiers) {
                  (this->*edgeMove)(edge, line);
                });
            edges[i].setDragFinishedCallback([this, dragFinished](const QPointF&) { (this->*dragFinished)(); });
            edgeHandlers[i].setObject(&edges[i]);
            edgeHandlers[i].setProximityStatusTip(resizeTip);
            const Qt::CursorShape edgeCursor = rectEdgeCursor(i);
            edgeHandlers[i].setProximityCursor(edgeCursor);
            edgeHandlers[i].setInteractionCursor(edgeCursor);
          }

          area.setProximityPriority((basePriority + 1) / 2);
          area.setPositionCallback([this, rectPos] { return (this->*rectPos)(); });
          area.setMoveRequestCallback([this, rectMove](const QPolygonF& polyMoved) { (this->*rectMove)(polyMoved); });
          area.setDragFinishedCallback([this, dragFinished](const QPointF&) { (this->*dragFinished)(); });
          areaHandler.setObject(&area);
          areaHandler.setProximityStatusTip(moveTip);
          areaHandler.setInteractionStatusTip(tr("Release the left mouse button to finish dragging."));
          areaHandler.setKeyboardModifiers({Qt::ShiftModifier});
          areaHandler.setProximityCursor(Qt::DragMoveCursor);
          areaHandler.setInteractionCursor(Qt::DragMoveCursor);
        };

  configureBox(m_contentRectCorners, m_contentRectCornerHandlers, m_contentRectEdges, m_contentRectEdgeHandlers,
               m_contentRectArea, m_contentRectAreaHandler, 3, tr("Drag lines or corners to resize the content box."),
               tr("Hold the left mouse button and drag to move the content box."),
               &ImageView::contentRectCornerPosition, &ImageView::contentRectCornerMoveRequest,
               &ImageView::contentRectEdgePosition, &ImageView::contentRectEdgeMoveRequest,
               &ImageView::contentRectPosition, &ImageView::contentRectMoveRequest,
               &ImageView::contentRectDragFinished);
  configureBox(m_pageRectCorners, m_pageRectCornerHandlers, m_pageRectEdges, m_pageRectEdgeHandlers, m_pageRectArea,
               m_pageRectAreaHandler, 1, tr("Drag lines or corners to resize the page box."),
               tr("Hold the left mouse button and drag to move the page box."), &ImageView::pageRectCornerPosition,
               &ImageView::pageRectCornerMoveRequest, &ImageView::pageRectEdgePosition,
               &ImageView::pageRectEdgeMoveRequest, &ImageView::pageRectPosition, &ImageView::pageRectMoveRequest,
               &ImageView::pageRectDragFinished);

  for (int i = 0; i < 4; ++i) {
    if (hasContentRect()) {
      makeLastFollower(m_contentRectCornerHandlers[i]);
      makeLastFollower(m_contentRectEdgeHandlers[i]);
    }
    if (m_pageRectEnabled) {
      makeLastFollower(m_pageRectCornerHandlers[i]);
      makeLastFollower(m_pageRectEdgeHandlers[i]);
    }
  }
  if (hasContentRect()) {
    makeLastFollower(m_contentRectAreaHandler);
  }
  if (m_pageRectEnabled) {
    makeLastFollower(m_pageRectAreaHandler);
  }

  rootInteractionHandler().makeLastFollower(*this);
  // A double click corrects the content box here.
  attachStandardPanZoom().setZoomAllOnDoubleClick(false);

  QAction* create = m_noContentMenu->addAction(tr("Create Content Box"));
  QAction* remove = m_haveContentMenu->addAction(tr("Remove Content Box"));
  create->setShortcut(QKeySequence("Ins"));
  remove->setShortcut(QKeySequence("Delete"));
  addAction(create);
  addAction(remove);
  connect(create, &QAction::triggered, this, &ImageView::createContentBox);
  connect(remove, &QAction::triggered, this, &ImageView::removeContentBox);
}

ImageView::~ImageView() = default;

void ImageView::createContentBox() {
  if (hasContentRect()) {
    return;
  }
  if (interactionState().captured()) {
    return;
  }

  const QRectF virtualRect(virtualDisplayRect());
  QRectF contentRect(0, 0, virtualRect.width() * 0.7, virtualRect.height() * 0.7);
  contentRect.moveCenter(virtualRect.center());
  m_contentRect = contentRect;
  forcePageRectDescribeContent();
  enableContentRectInteraction(true);

  updateViewport();
  // Like after dragging: forcePageRectDescribeContent() may have enlarged the page box,
  // which has to be stored as well.
  contentRectDragFinished();
}

void ImageView::removeContentBox() {
  if (!hasContentRect()) {
    return;
  }
  if (interactionState().captured()) {
    return;
  }

  enableContentRectInteraction(false);
  m_contentRect = QRectF();

  updateViewport();
  emit manualContentRectSet(m_contentRect);
}

void ImageView::onPaint(QPainter& painter, const InteractionState& /*interaction*/) {
  if (!hasContentRect() && !m_pageRectEnabled) {
    return;
  }

  painter.setRenderHints(QPainter::Antialiasing, true);

  if (m_pageRectEnabled) {
    // Draw the page bounding box.
    painter.setPen(OverlayStyle::pen(OverlayStyle::secondary(), OverlayStyle::Line::Normal));

    painter.setBrush(Qt::NoBrush);

    painter.drawRect(m_pageRect);
  }

  if (!hasContentRect()) {
    return;
  }

  // Draw the content bounding box.
  painter.setPen(OverlayStyle::pen(OverlayStyle::primary(), OverlayStyle::Line::Normal));

  painter.setBrush(OverlayStyle::primary(50));

  // Pen strokes will be outside of m_contentRect - that's how drawRect() works.
  painter.drawRect(m_contentRect);
}  // ImageView::onPaint

void ImageView::onContextMenuEvent(QContextMenuEvent* event, InteractionState& interaction) {
  if (interaction.captured()) {
    // No context menus during resizing.
    return;
  }

  if (!hasContentRect()) {
    m_noContentMenu->popup(event->globalPos());
  } else {
    m_haveContentMenu->popup(event->globalPos());
  }
}

QPointF ImageView::contentRectCornerPosition(int edgeMask) const {
  return rectCorner(virtualToWidget().mapRect(m_contentRect), edgeMask);
}

void ImageView::contentRectCornerMoveRequest(int edgeMask, const QPointF& pos) {
  QRectF r(resizeRectByEdges(virtualToWidget().mapRect(m_contentRect), edgeMask, pos, m_minBoxSize));

  forceInsideImage(r, edgeMask);
  m_contentRect = widgetToVirtual().mapRect(r);

  forcePageRectDescribeContent();

  updateViewport();
}

QLineF ImageView::contentRectEdgePosition(int edge) const {
  return rectEdge(virtualToWidget().mapRect(m_contentRect), edge);
}

void ImageView::contentRectEdgeMoveRequest(int edge, const QLineF& line) {
  contentRectCornerMoveRequest(edge, line.p1());
}

void ImageView::contentRectDragFinished() {
  emit manualContentRectSet(m_contentRect);
  if (m_pageRectReloadRequested) {
    emit manualPageRectSet(m_pageRect);
    m_pageRectReloadRequested = false;
  }
}

QPointF ImageView::pageRectCornerPosition(int edgeMask) const {
  return rectCorner(virtualToWidget().mapRect(m_pageRect), edgeMask);
}

void ImageView::pageRectCornerMoveRequest(int edgeMask, const QPointF& pos) {
  QRectF r(resizeRectByEdges(virtualToWidget().mapRect(m_pageRect), edgeMask, pos, m_minBoxSize));
  forceInsideImage(r, edgeMask);
  m_pageRect = widgetToVirtual().mapRect(r);
  forcePageRectDescribeContent();

  updateViewport();
  emit pageRectSizeChanged(m_pageRect.size());
}

QLineF ImageView::pageRectEdgePosition(int edge) const {
  return rectEdge(virtualToWidget().mapRect(m_pageRect), edge);
}

void ImageView::pageRectEdgeMoveRequest(int edge, const QLineF& line) {
  pageRectCornerMoveRequest(edge, line.p1());
}

void ImageView::pageRectDragFinished() {
  emit manualPageRectSet(m_pageRect);
  m_pageRectReloadRequested = false;
}

QRectF ImageView::clampPageRectToImage(const QRectF& pageRect) const {
  const QRectF imageRect(virtualDisplayRect());
  if (imageRect.isEmpty()) {
    return pageRect;
  }

  QRectF bounded(pageRect);
  if (bounded.left() < imageRect.left()) {
    bounded.translate(imageRect.left() - bounded.left(), 0.0);
  }
  if (bounded.right() > imageRect.right()) {
    bounded.translate(imageRect.right() - bounded.right(), 0.0);
  }
  if (bounded.top() < imageRect.top()) {
    bounded.translate(0.0, imageRect.top() - bounded.top());
  }
  if (bounded.bottom() > imageRect.bottom()) {
    bounded.translate(0.0, imageRect.bottom() - bounded.bottom());
  }

  bounded = bounded.intersected(imageRect);
  return bounded.isEmpty() ? imageRect : bounded;
}

void ImageView::forceInsideImage(QRectF& widgetRect, const int edgeMask) const {
  const qreal minw = m_minBoxSize.width();
  const qreal minh = m_minBoxSize.height();
  const QRectF imageRect(virtualToWidget().mapRect(virtualDisplayRect()));

  if ((edgeMask & LEFT) && (widgetRect.left() < imageRect.left())) {
    widgetRect.setLeft(imageRect.left());
    widgetRect.setRight(std::max(widgetRect.right(), widgetRect.left() + minw));
  }
  if ((edgeMask & RIGHT) && (widgetRect.right() > imageRect.right())) {
    widgetRect.setRight(imageRect.right());
    widgetRect.setLeft(std::min(widgetRect.left(), widgetRect.right() - minw));
  }
  if ((edgeMask & TOP) && (widgetRect.top() < imageRect.top())) {
    widgetRect.setTop(imageRect.top());
    widgetRect.setBottom(std::max(widgetRect.bottom(), widgetRect.top() + minh));
  }
  if ((edgeMask & BOTTOM) && (widgetRect.bottom() > imageRect.bottom())) {
    widgetRect.setBottom(imageRect.bottom());
    widgetRect.setTop(std::min(widgetRect.top(), widgetRect.bottom() - minh));
  }
}

void ImageView::forcePageRectDescribeContent() {
  if (!hasContentRect()) {
    return;
  }

  const QRectF oldPageRect = m_pageRect;
  m_pageRect |= m_contentRect;
  if (m_pageRectEnabled && (m_pageRect != oldPageRect)) {
    m_pageRectReloadRequested = true;
    emit pageRectSizeChanged(m_pageRect.size());
  }
}

QRectF ImageView::contentRectPosition() const {
  return virtualToWidget().mapRect(m_contentRect);
}

void ImageView::contentRectMoveRequest(const QPolygonF& polyMoved) {
  QRectF contentRectInWidget(polyMoved.boundingRect());

  const QRectF imageRect(virtualToWidget().mapRect(virtualDisplayRect()));
  if (contentRectInWidget.left() < imageRect.left()) {
    contentRectInWidget.translate(imageRect.left() - contentRectInWidget.left(), 0);
  }
  if (contentRectInWidget.right() > imageRect.right()) {
    contentRectInWidget.translate(imageRect.right() - contentRectInWidget.right(), 0);
  }
  if (contentRectInWidget.top() < imageRect.top()) {
    contentRectInWidget.translate(0, imageRect.top() - contentRectInWidget.top());
  }
  if (contentRectInWidget.bottom() > imageRect.bottom()) {
    contentRectInWidget.translate(0, imageRect.bottom() - contentRectInWidget.bottom());
  }

  m_contentRect = widgetToVirtual().mapRect(contentRectInWidget);

  forcePageRectDescribeContent();

  updateViewport();
}

QRectF ImageView::pageRectPosition() const {
  return virtualToWidget().mapRect(m_pageRect);
}

void ImageView::pageRectMoveRequest(const QPolygonF& polyMoved) {
  QRectF pageRectInWidget(polyMoved.boundingRect());

  const QRectF imageRect(virtualToWidget().mapRect(virtualDisplayRect()));
  if (pageRectInWidget.left() < imageRect.left()) {
    pageRectInWidget.translate(imageRect.left() - pageRectInWidget.left(), 0);
  }
  if (pageRectInWidget.right() > imageRect.right()) {
    pageRectInWidget.translate(imageRect.right() - pageRectInWidget.right(), 0);
  }
  if (pageRectInWidget.top() < imageRect.top()) {
    pageRectInWidget.translate(0, imageRect.top() - pageRectInWidget.top());
  }
  if (pageRectInWidget.bottom() > imageRect.bottom()) {
    pageRectInWidget.translate(0, imageRect.bottom() - pageRectInWidget.bottom());
  }
  pageRectInWidget = pageRectInWidget.intersected(imageRect);

  if (hasContentRect()) {
    const QRectF contentRect(virtualToWidget().mapRect(m_contentRect));
    if (pageRectInWidget.left() > contentRect.left()) {
      pageRectInWidget.translate(contentRect.left() - pageRectInWidget.left(), 0);
    }
    if (pageRectInWidget.right() < contentRect.right()) {
      pageRectInWidget.translate(contentRect.right() - pageRectInWidget.right(), 0);
    }
    if (pageRectInWidget.top() > contentRect.top()) {
      pageRectInWidget.translate(0, contentRect.top() - pageRectInWidget.top());
    }
    if (pageRectInWidget.bottom() < contentRect.bottom()) {
      pageRectInWidget.translate(0, contentRect.bottom() - pageRectInWidget.bottom());
    }
  }

  m_pageRect = widgetToVirtual().mapRect(pageRectInWidget);

  updateViewport();
}

void ImageView::pageRectSetExternally(const QRectF& pageRect) {
  if (!m_pageRectEnabled) {
    return;
  }
  m_pageRect = clampPageRectToImage(pageRect);

  forcePageRectDescribeContent();
  if (m_pageRect != pageRect) {
    emit pageRectSizeChanged(m_pageRect.size());
  }
  // A size typed in the options is a manual page box too, even if the content didn't make it grow.
  emit manualPageRectSet(m_pageRect);
  m_pageRectReloadRequested = false;

  updateViewport();
}

void ImageView::onMouseDoubleClickEvent(QMouseEvent* event, InteractionState& /*interaction*/) {
  if (event->button() == Qt::LeftButton) {
    if (hasContentRect() && !m_contentMask.isNull()) {
      correctContentBox(QPointF(0.5, 0.5) + event->pos(), event->modifiers());
    }
  }
}

void ImageView::correctContentBox(const QPointF& pos, const Qt::KeyboardModifiers mask) {
  const QTransform widgetToContentImage(widgetToImage() * m_contentMask.originalToContentXform());
  const QTransform contentImageToVirtual(m_contentMask.contentToOriginalXform() * imageToVirtual());

  const QPointF contentPos = widgetToContentImage.map(pos);
  QRect findingArea((contentPos - QPointF(15, 15)).toPoint(), QSize(30, 30));
  QRect foundArea = m_contentMask.findContentInArea(findingArea);
  if (foundArea.isEmpty()) {
    return;
  }

  const QPointF posInVirtual = widgetToVirtual().map(pos);
  const QRectF foundAreaInVirtual = contentImageToVirtual.mapRect(QRectF(foundArea)).intersected(virtualDisplayRect());
  if (foundAreaInVirtual.isEmpty()) {
    return;
  }

  // If click position is inside the content rect, adjust the nearest side of the rect,
  // else include the content at the position into the content rect.
  if (!m_contentRect.contains(posInVirtual)) {
    m_contentRect |= foundAreaInVirtual;
    forcePageRectDescribeContent();
  } else {
    const bool onlyHorizontalDirection = (mask == m_adjustmentHorizontalModifier);
    const bool onlyVerticalDirection = (mask == m_adjustmentVerticalModifier);
    const bool bothDirections = (mask == (m_adjustmentVerticalModifier | m_adjustmentHorizontalModifier));

    const double topDist = posInVirtual.y() - m_contentRect.top();
    const double leftDist = posInVirtual.x() - m_contentRect.left();
    const double bottomDist = m_contentRect.bottom() - posInVirtual.y();
    const double rightDist = m_contentRect.right() - posInVirtual.x();
    // Compared directly: a map keyed by the distance would lose an edge when two distances are equal.
    const int horEdge = (leftDist < rightDist) ? LEFT : RIGHT;
    const int vertEdge = (topDist < bottomDist) ? TOP : BOTTOM;
    const double horDist = std::min(leftDist, rightDist);
    const double vertDist = std::min(topDist, bottomDist);

    int edgeMask;
    if (onlyHorizontalDirection) {
      edgeMask = horEdge;
    } else if (onlyVerticalDirection) {
      edgeMask = vertEdge;
    } else if (bothDirections) {
      edgeMask = horEdge | vertEdge;
    } else {
      edgeMask = (horDist <= vertDist) ? horEdge : vertEdge;
    }

    QPointF movePoint;
    if (edgeMask & TOP) {
      movePoint.setY(foundAreaInVirtual.top());
    } else if (edgeMask & BOTTOM) {
      movePoint.setY(foundAreaInVirtual.bottom());
    }
    if (edgeMask & LEFT) {
      movePoint.setX(foundAreaInVirtual.left());
    } else if (edgeMask & RIGHT) {
      movePoint.setX(foundAreaInVirtual.right());
    }

    contentRectCornerMoveRequest(edgeMask, virtualToWidget().map(movePoint));
  }

  updateViewport();
  contentRectDragFinished();
}

void ImageView::setPageRectEnabled(const bool state) {
  m_pageRectEnabled = state;
  enablePageRectInteraction(state);
  updateViewport();
}

void ImageView::enableContentRectInteraction(const bool state) {
  if (state) {
    for (int i = 0; i < 4; ++i) {
      makeLastFollower(m_contentRectCornerHandlers[i]);
      makeLastFollower(m_contentRectEdgeHandlers[i]);
    }
    makeLastFollower(m_contentRectAreaHandler);
  } else {
    for (int i = 0; i < 4; ++i) {
      m_contentRectCornerHandlers[i].unlink();
      m_contentRectEdgeHandlers[i].unlink();
    }
    m_contentRectAreaHandler.unlink();
  }
}

void ImageView::enablePageRectInteraction(const bool state) {
  if (state) {
    for (int i = 0; i < 4; ++i) {
      makeLastFollower(m_pageRectCornerHandlers[i]);
      makeLastFollower(m_pageRectEdgeHandlers[i]);
    }
    makeLastFollower(m_pageRectAreaHandler);
  } else {
    for (int i = 0; i < 4; ++i) {
      m_pageRectCornerHandlers[i].unlink();
      m_pageRectEdgeHandlers[i].unlink();
    }
    m_pageRectAreaHandler.unlink();
  }
}
}  // namespace select_content
