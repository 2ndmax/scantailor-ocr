// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ImageView.h"

#include <ApplicationSettings.h>
#include <NullTaskStatus.h>
#include <OverlayStyle.h>
#include <PolygonUtils.h>
#include <UnitsConverter.h>
#include <imageproc/GrayImage.h>
#include <imageproc/Transform.h>

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "../GuideSnap.h"
#include "../Params.h"
#include "../Settings.h"
#include "../Utils.h"
#include "GuideOverlayController.h"
#include "ImagePresentation.h"
#include "OptionsWidget.h"

using namespace imageproc;

namespace page_layout {
ImageView::ImageView(const std::shared_ptr<Settings>& settings,
                     const PageId& pageId,
                     const QImage& image,
                     const QImage& downscaledImage,
                     const ContentMask& contentMask,
                     const ImageTransformation& xform,
                     const QRectF& adaptedContentRect,
                     const OptionsWidget& optWidget)
    : ImageViewBase(image,
                    downscaledImage,
                    ImagePresentation(xform.transform(), xform.resultingPreCropArea()),
                    Margins(5, 5, 5, 5)),
      m_settings(settings),
      m_pageId(pageId),
      m_pixelsToMmXform(UnitsConverter(xform.origDpi()).transform(PIXELS, MILLIMETRES)),
      m_mmToPixelsXform(m_pixelsToMmXform.inverted()),
      m_xform(xform),
      m_innerRect(adaptedContentRect),
      m_aggregateHardSizeMM(settings->getAggregateHardSizeMM()),
      m_committedAggregateHardSizeMM(m_aggregateHardSizeMM),
      m_alignment(optWidget.alignment()),
      m_leftRightLinked(optWidget.leftRightLinked()),
      m_topBottomLinked(optWidget.topBottomLinked()),
      m_contextMenu(new QMenu(this)),
      m_guideUnderMouse(-1),
      m_innerRectVerticalDragModifier(Qt::ControlModifier),
      m_innerRectHorizontalDragModifier(Qt::ShiftModifier),
      m_nullContentRect((m_innerRect.width() < 1) && (m_innerRect.height() < 1)),
      m_contentMask(contentMask) {
  interactionState().setDefaultStatusTip(tr("Resize margins by dragging any of the solid lines."));

  // Setup interaction stuff.
  const auto configureRect
      = [this](DraggableObject(&corners)[4], ObjectDragHandler(&cornerHandlers)[4], DraggableObject(&edges)[4],
               ObjectDragHandler(&edgeHandlers)[4], const QRectF* rect, const int basePriority, auto dragContinuation) {
          for (int i = 0; i < 4; ++i) {
            corners[i].setProximityPriorityCallback([p = basePriority + 1] { return p; });
            corners[i].setProximityCallback([this, corner = kRectCorners[i], rect](const QPointF& mousePos) {
              return cornerProximity(corner, rect, mousePos);
            });
            corners[i].setDragInitiatedCallback([this](const QPointF& mousePos) { dragInitiated(mousePos); });
            corners[i].setDragContinuationCallback(
                [this, dragContinuation, corner = kRectCorners[i]](const QPointF& pos, Qt::KeyboardModifiers) {
                  (this->*dragContinuation)(corner, pos);
                });
            corners[i].setDragFinishedCallback([this](const QPointF&) { dragFinished(); });
            cornerHandlers[i].setObject(&corners[i]);
            const Qt::CursorShape cornerCursor = rectCornerCursor(i);
            cornerHandlers[i].setProximityCursor(cornerCursor);
            cornerHandlers[i].setInteractionCursor(cornerCursor);

            edges[i].setProximityPriorityCallback([basePriority] { return basePriority; });
            edges[i].setProximityCallback([this, edge = kRectEdges[i], rect](const QPointF& mousePos) {
              return edgeProximity(edge, rect, mousePos);
            });
            edges[i].setDragInitiatedCallback([this](const QPointF& mousePos) { dragInitiated(mousePos); });
            edges[i].setDragContinuationCallback(
                [this, dragContinuation, edge = kRectEdges[i]](const QPointF& pos, Qt::KeyboardModifiers) {
                  (this->*dragContinuation)(edge, pos);
                });
            edges[i].setDragFinishedCallback([this](const QPointF&) { dragFinished(); });
            edgeHandlers[i].setObject(&edges[i]);
            const Qt::CursorShape edgeCursor = rectEdgeCursor(i);
            edgeHandlers[i].setProximityCursor(edgeCursor);
            edgeHandlers[i].setInteractionCursor(edgeCursor);
          }
        };

  configureRect(m_innerCorners, m_innerCornerHandlers, m_innerEdges, m_innerEdgeHandlers, &m_innerRect, 3,
                &ImageView::innerRectDragContinuation);
  configureRect(m_middleCorners, m_middleCornerHandlers, m_middleEdges, m_middleEdgeHandlers, &m_middleRect, 1,
                &ImageView::middleRectDragContinuation);

  for (int i = 0; i < 4; ++i) {
    if (isShowingMiddleRectEnabled()) {
      makeLastFollower(m_middleCornerHandlers[i]);
      makeLastFollower(m_middleEdgeHandlers[i]);
    }
    if (!m_nullContentRect) {
      makeLastFollower(m_innerCornerHandlers[i]);
      makeLastFollower(m_innerEdgeHandlers[i]);
    }
  }

  {
    m_innerRectArea.setProximityCallback(
        [this](const QPointF& mousePos) { return rectProximity(m_innerRect, mousePos); });
    m_innerRectArea.setDragInitiatedCallback([this](const QPointF& mousePos) { dragInitiated(mousePos); });
    m_innerRectArea.setDragContinuationCallback(
        [this](const QPointF& mousePos, const Qt::KeyboardModifiers mask) { innerRectMoveRequest(mousePos, mask); });
    m_innerRectArea.setDragFinishedCallback([this](const QPointF&) { dragFinished(); });
    m_innerRectAreaHandler.setObject(&m_innerRectArea);
    m_innerRectAreaHandler.setProximityStatusTip(tr("Hold the left mouse button to drag the page content."));
    m_innerRectAreaHandler.setInteractionStatusTip(tr("Release the left mouse button to finish dragging."));
    m_innerRectAreaHandler.setKeyboardModifiers({m_innerRectVerticalDragModifier, m_innerRectHorizontalDragModifier,
                                                 m_innerRectVerticalDragModifier | m_innerRectHorizontalDragModifier});
    Qt::CursorShape cursor = Qt::DragMoveCursor;
    m_innerRectAreaHandler.setProximityCursor(cursor);
    m_innerRectAreaHandler.setInteractionCursor(cursor);
    makeLastFollower(m_innerRectAreaHandler);
  }

  rootInteractionHandler().makeLastFollower(*this);
  // A double click attaches the content to the nearest guide here.
  attachStandardPanZoom().setZoomAllOnDoubleClick(false);

  setupContextMenuInteraction();
  setupGuides();

  recalcBoxesAndFit(optWidget.marginsMM());
}

ImageView::~ImageView() = default;

void ImageView::marginsSetExternally(const Margins& marginsMm) {
  const AggregateSizeChanged changed = commitHardMargins(marginsMm);

  recalcBoxesAndFit(marginsMm);

  invalidateThumbnails(changed);
}

void ImageView::leftRightLinkToggled(const bool linked) {
  m_leftRightLinked = linked;
  if (linked) {
    Margins marginsMm(calcHardMarginsMM());
    if (marginsMm.left() != marginsMm.right()) {
      const double newMargin = std::min(marginsMm.left(), marginsMm.right());
      marginsMm.setLeft(newMargin);
      marginsMm.setRight(newMargin);

      const AggregateSizeChanged changed = commitHardMargins(marginsMm);

      recalcBoxesAndFit(marginsMm);
      emit marginsSetLocally(marginsMm);

      invalidateThumbnails(changed);
    }
  }
}

void ImageView::topBottomLinkToggled(const bool linked) {
  m_topBottomLinked = linked;
  if (linked) {
    Margins marginsMm(calcHardMarginsMM());
    if (marginsMm.top() != marginsMm.bottom()) {
      const double newMargin = std::min(marginsMm.top(), marginsMm.bottom());
      marginsMm.setTop(newMargin);
      marginsMm.setBottom(newMargin);

      const AggregateSizeChanged changed = commitHardMargins(marginsMm);

      recalcBoxesAndFit(marginsMm);
      emit marginsSetLocally(marginsMm);

      invalidateThumbnails(changed);
    }
  }
}

void ImageView::alignmentChanged(const Alignment& alignment) {
  m_alignment = alignment;

  const Settings::AggregateSizeChanged sizeChanged = m_settings->setPageAlignment(m_pageId, alignment);
  // With "Match size" turned on or off, the page may change the common size.
  m_aggregateHardSizeMM = m_settings->getAggregateHardSizeMM();
  m_committedAggregateHardSizeMM = m_aggregateHardSizeMM;

  recalcBoxesAndFit(calcHardMarginsMM());

  m_guideController->setInteractionEnabled(!m_alignment.isNull());

  enableMiddleRectInteraction(isShowingMiddleRectEnabled());

  if (sizeChanged == Settings::AGGREGATE_SIZE_CHANGED) {
    emit invalidateAllThumbnails();
  } else {
    emit invalidateThumbnail(m_pageId);
  }
}

void ImageView::aggregateHardSizeChanged() {
  m_aggregateHardSizeMM = m_settings->getAggregateHardSizeMM();
  m_committedAggregateHardSizeMM = m_aggregateHardSizeMM;
  // The output size may have changed the scale factor as well.
  const Margins marginsMm(calcHardMarginsMM());
  if (calcScaleFactor(marginsMm) != m_scaleFactor) {
    recalcBoxesAndFit(marginsMm);
  } else {
    recalcOuterRect();
  }
  updatePresentationTransform(FIT);
}

void ImageView::onPaint(QPainter& painter, const InteractionState& /*interaction*/) {
  QColor bgColor;
  QColor fgColor;
  if (m_alignment.isNull()) {
    // "Align with other pages" is turned off.
    // Different color is useful on a thumbnail list to
    // distinguish "safe" pages from potentially problematic ones.
    bgColor = OverlayStyle::primary(70);
    fgColor = OverlayStyle::primary();
  } else {
    bgColor = OverlayStyle::secondary(40);
    fgColor = OverlayStyle::secondary();
  }

  QPainterPath outerOutline;
  outerOutline.addPolygon(PolygonUtils::round(m_alignment.isNull() ? m_middleRect : m_outerRect));

  QPainterPath contentOutline;
  contentOutline.addPolygon(PolygonUtils::round(m_innerRect));

  painter.setRenderHint(QPainter::Antialiasing, false);

  painter.setPen(Qt::NoPen);
  painter.setBrush(bgColor);

  if (!m_nullContentRect) {
    painter.drawPath(outerOutline.subtracted(contentOutline));
  } else {
    painter.drawPath(outerOutline);
  }

  QPen pen(OverlayStyle::pen(fgColor, OverlayStyle::Line::Normal));
  painter.setPen(pen);
  painter.setBrush(Qt::NoBrush);

  if (isShowingMiddleRectEnabled()) {
    painter.drawRect(m_middleRect);
  }
  if (!m_nullContentRect) {
    painter.drawRect(m_innerRect);
  }

  if (!m_alignment.isNull()) {
    pen.setStyle(Qt::DashLine);
    painter.setPen(pen);
    painter.drawRect(m_outerRect);

    // Draw guides.
    m_guideController->paint(painter);
  }
}  // ImageView::onPaint

Proximity ImageView::cornerProximity(const int edgeMask, const QRectF* box, const QPointF& mousePos) const {
  return Proximity(rectCorner(virtualToWidget().mapRect(*box), edgeMask), mousePos);
}

Proximity ImageView::edgeProximity(const int edgeMask, const QRectF* box, const QPointF& mousePos) const {
  return Proximity::pointAndLineSegment(mousePos, rectEdge(virtualToWidget().mapRect(*box), edgeMask));
}

void ImageView::dragInitiated(const QPointF& mousePos) {
  m_beforeResizing.middleWidgetRect = virtualToWidget().mapRect(m_middleRect);
  m_beforeResizing.virtToWidget = virtualToWidget();
  m_beforeResizing.widgetToVirt = widgetToVirtual();
  m_beforeResizing.mousePos = mousePos;
  m_beforeResizing.focalPoint = getWidgetFocalPoint();
}

void ImageView::innerRectDragContinuation(int edgeMask, const QPointF& mousePos) {
  // What really happens when we resize the inner box is resizing
  // the middle box in the opposite direction and moving the scene
  // on screen so that the object being dragged is still under mouse.

  const QPointF delta(mousePos - m_beforeResizing.mousePos);
  qreal leftAdjust = 0;
  qreal rightAdjust = 0;
  qreal topAdjust = 0;
  qreal bottomAdjust = 0;

  if (edgeMask & LEFT) {
    leftAdjust = delta.x();
    if (m_leftRightLinked) {
      rightAdjust = -leftAdjust;
    }
  } else if (edgeMask & RIGHT) {
    rightAdjust = delta.x();
    if (m_leftRightLinked) {
      leftAdjust = -rightAdjust;
    }
  }
  if (edgeMask & TOP) {
    topAdjust = delta.y();
    if (m_topBottomLinked) {
      bottomAdjust = -topAdjust;
    }
  } else if (edgeMask & BOTTOM) {
    bottomAdjust = delta.y();
    if (m_topBottomLinked) {
      topAdjust = -bottomAdjust;
    }
  }

  QRectF widgetRect(m_beforeResizing.middleWidgetRect);
  widgetRect.adjust(-leftAdjust, -topAdjust, -rightAdjust, -bottomAdjust);

  m_middleRect = m_beforeResizing.widgetToVirt.mapRect(widgetRect);
  forceNonNegativeHardMargins(m_middleRect);
  widgetRect = m_beforeResizing.virtToWidget.mapRect(m_middleRect);

  qreal effectiveDx = 0;
  qreal effectiveDy = 0;

  const QRectF& oldWidgetRect = m_beforeResizing.middleWidgetRect;
  if (edgeMask & LEFT) {
    effectiveDx = oldWidgetRect.left() - widgetRect.left();
  } else if (edgeMask & RIGHT) {
    effectiveDx = oldWidgetRect.right() - widgetRect.right();
  }
  if (edgeMask & TOP) {
    effectiveDy = oldWidgetRect.top() - widgetRect.top();
  } else if (edgeMask & BOTTOM) {
    effectiveDy = oldWidgetRect.bottom() - widgetRect.bottom();
  }

  // Updating the focal point is what makes the image move
  // as we drag an inner edge.
  QPointF fp(m_beforeResizing.focalPoint);
  fp += QPointF(effectiveDx, effectiveDy);
  setWidgetFocalPoint(fp);

  m_aggregateHardSizeMM = m_settings->getAggregateHardSizeMM(m_pageId, hardSizeMM(), m_alignment);

  recalcOuterRect();

  updatePresentationTransform(DONT_FIT);

  emit marginsSetLocally(calcHardMarginsMM());
}  // ImageView::innerRectDragContinuation

void ImageView::middleRectDragContinuation(const int edgeMask, const QPointF& mousePos) {
  const QPointF delta(mousePos - m_beforeResizing.mousePos);
  qreal leftAdjust = 0;
  qreal rightAdjust = 0;
  qreal topAdjust = 0;
  qreal bottomAdjust = 0;

  const QRectF bounds(maxViewportRect());
  const QRectF oldMiddleRect(m_beforeResizing.middleWidgetRect);

  if (edgeMask & LEFT) {
    leftAdjust = delta.x();
    if (oldMiddleRect.left() + leftAdjust < bounds.left()) {
      leftAdjust = bounds.left() - oldMiddleRect.left();
    }
    if (m_leftRightLinked) {
      rightAdjust = -leftAdjust;
    }
  } else if (edgeMask & RIGHT) {
    rightAdjust = delta.x();
    if (oldMiddleRect.right() + rightAdjust > bounds.right()) {
      rightAdjust = bounds.right() - oldMiddleRect.right();
    }
    if (m_leftRightLinked) {
      leftAdjust = -rightAdjust;
    }
  }
  if (edgeMask & TOP) {
    topAdjust = delta.y();
    if (oldMiddleRect.top() + topAdjust < bounds.top()) {
      topAdjust = bounds.top() - oldMiddleRect.top();
    }
    if (m_topBottomLinked) {
      bottomAdjust = -topAdjust;
    }
  } else if (edgeMask & BOTTOM) {
    bottomAdjust = delta.y();
    if (oldMiddleRect.bottom() + bottomAdjust > bounds.bottom()) {
      bottomAdjust = bounds.bottom() - oldMiddleRect.bottom();
    }
    if (m_topBottomLinked) {
      topAdjust = -bottomAdjust;
    }
  }

  {
    QRectF widgetRect(oldMiddleRect);
    widgetRect.adjust(leftAdjust, topAdjust, rightAdjust, bottomAdjust);

    m_middleRect = m_beforeResizing.widgetToVirt.mapRect(widgetRect);
    forceNonNegativeHardMargins(m_middleRect);  // invalidates widgetRect
  }

  m_aggregateHardSizeMM = m_settings->getAggregateHardSizeMM(m_pageId, hardSizeMM(), m_alignment);

  recalcOuterRect();

  updatePresentationTransform(DONT_FIT);

  emit marginsSetLocally(calcHardMarginsMM());
}  // ImageView::middleRectDragContinuation

void ImageView::dragFinished() {
  const Margins marginsMm(calcHardMarginsMM());
  const AggregateSizeChanged aggSizeChanged(commitHardMargins(marginsMm));
  // With "Scale", the scale factor depends on the margins. The boxes are drawn with the new one,
  // or the next drag and the stored margins would still use the old one.
  if (calcScaleFactor(marginsMm) != m_scaleFactor) {
    recalcBoxesAndFit(marginsMm);
  }

  const QRectF extendedViewport(maxViewportRect().adjusted(-0.5, -0.5, 0.5, 0.5));
  if (extendedViewport.contains(m_beforeResizing.middleWidgetRect)) {
    updatePresentationTransform(FIT);
  } else {
    updatePresentationTransform(DONT_FIT);
  }

  invalidateThumbnails(aggSizeChanged);
}

/**
 * Updates m_middleRect and m_outerRect based on \p marginsMm,
 * m_aggregateHardSizeMM and m_alignment, updates the displayed area.
 */
void ImageView::recalcBoxesAndFit(const Margins& marginsMm) {
  const QTransform virtToMm(virtualToImage() * m_pixelsToMmXform);
  const QTransform mmToVirt(m_mmToPixelsXform * imageToVirtual());

  m_scaleFactor = calcScaleFactor(marginsMm);

  QPolygonF polyMm(virtToMm.map(m_innerRect));
  Utils::extendPolyRectWithMargins(polyMm, Utils::marginsDividedBy(marginsMm, m_scaleFactor));

  const QRectF middleRect(mmToVirt.map(polyMm).boundingRect());

  extendWithSoftMargins(polyMm);

  const QRectF outerRect(mmToVirt.map(polyMm).boundingRect());
  updateTransformAndFixFocalPoint(
      ImagePresentation(imageToVirtual(), m_xform.resultingPreCropArea().intersected(outerRect), outerRect),
      CENTER_IF_FITS);

  m_middleRect = middleRect;
  m_outerRect = outerRect;

  updatePhysSize();
}

/**
 * Updates the virtual image area to be displayed by ImageViewBase,
 * optionally ensuring that this area completely fits into the view.
 *
 * \note virtualToImage() and imageToVirtual() are not affected by this.
 */
void ImageView::updatePresentationTransform(const FitMode fitMode) {
  if (fitMode == DONT_FIT) {
    updateTransformPreservingScale(
        ImagePresentation(imageToVirtual(), m_xform.resultingPreCropArea().intersected(m_outerRect), m_outerRect));
  } else {
    setZoomLevel(1.0);
    updateTransformAndFixFocalPoint(
        ImagePresentation(imageToVirtual(), m_xform.resultingPreCropArea().intersected(m_outerRect), m_outerRect),
        CENTER_IF_FITS);
  }
}

void ImageView::forceNonNegativeHardMargins(QRectF& middleRect) const {
  if (middleRect.left() > m_innerRect.left()) {
    middleRect.setLeft(m_innerRect.left());
  }
  if (middleRect.right() < m_innerRect.right()) {
    middleRect.setRight(m_innerRect.right());
  }
  if (middleRect.top() > m_innerRect.top()) {
    middleRect.setTop(m_innerRect.top());
  }
  if (middleRect.bottom() < m_innerRect.bottom()) {
    middleRect.setBottom(m_innerRect.bottom());
  }
}

/**
 * \brief Calculates margins in millimeters between m_innerRect and m_middleRect.
 */
Margins ImageView::calcHardMarginsMM() const {
  const QPointF center(m_innerRect.center());

  const QLineF topMarginLine(QPointF(center.x(), m_middleRect.top()), QPointF(center.x(), m_innerRect.top()));

  const QLineF bottomMarginLine(QPointF(center.x(), m_innerRect.bottom()), QPointF(center.x(), m_middleRect.bottom()));

  const QLineF leftMarginLine(QPointF(m_middleRect.left(), center.y()), QPointF(m_innerRect.left(), center.y()));

  const QLineF rightMarginLine(QPointF(m_innerRect.right(), center.y()), QPointF(m_middleRect.right(), center.y()));

  const QTransform virtToMm(virtualToImage() * m_pixelsToMmXform);

  const double topSign = (m_middleRect.top() <= m_innerRect.top()) ? 1.0 : -1.0;
  const double bottomSign = (m_middleRect.bottom() >= m_innerRect.bottom()) ? 1.0 : -1.0;
  const double leftSign = (m_middleRect.left() <= m_innerRect.left()) ? 1.0 : -1.0;
  const double rightSign = (m_middleRect.right() >= m_innerRect.right()) ? 1.0 : -1.0;

  // The margins are shown divided by the scale factor.
  const double factor = m_scaleFactor;
  Margins margins;
  margins.setTop(topSign * virtToMm.map(topMarginLine).length() * factor);
  margins.setBottom(bottomSign * virtToMm.map(bottomMarginLine).length() * factor);
  margins.setLeft(leftSign * virtToMm.map(leftMarginLine).length() * factor);
  margins.setRight(rightSign * virtToMm.map(rightMarginLine).length() * factor);
  return margins;
}  // ImageView::calcHardMarginsMM

/**
 * \brief Recalculates m_outerRect based on m_middleRect, m_aggregateHardSizeMM
 *        and m_alignment.
 */
void ImageView::recalcOuterRect() {
  const QTransform virtToMm(virtualToImage() * m_pixelsToMmXform);
  const QTransform mmToVirt(m_mmToPixelsXform * imageToVirtual());

  QPolygonF polyMm(virtToMm.map(m_middleRect));
  extendWithSoftMargins(polyMm);

  m_outerRect = mmToVirt.map(polyMm).boundingRect();
  updatePhysSize();
}

double ImageView::calcScaleFactor(const Margins& hardMarginsMm) const {
  const std::unique_ptr<Params> params(m_settings->getPageParams(m_pageId));
  // Without params (the page was removed meanwhile) there is nothing to scale, as in the options panel.
  if (!params) {
    return 1.0;
  }
  return Utils::calcScaleFactor(m_settings->outputSizeOptions(), *params, origRectToSizeMM(m_innerRect), hardMarginsMm,
                                m_alignment, m_aggregateHardSizeMM);
}

QSizeF ImageView::hardSizeMM() const {
  if (m_scaleFactor == 1.0) {
    return origRectToSizeMM(m_middleRect);
  }
  const QSizeF contentSizeMm(origRectToSizeMM(m_innerRect));
  const Margins marginsMm(calcHardMarginsMM());
  return QSizeF(contentSizeMm.width() + marginsMm.left() + marginsMm.right(),
                contentSizeMm.height() + marginsMm.top() + marginsMm.bottom());
}

void ImageView::extendWithSoftMargins(QPolygonF& polyMm) const {
  // The soft margins fill the scaled page up to the output size; shown divided by the factor.
  const double factor = m_scaleFactor;
  const QSizeF hardSizeMm(QLineF(polyMm[0], polyMm[1]).length() * factor,
                          QLineF(polyMm[0], polyMm[3]).length() * factor);
  const std::unique_ptr<Params> params(m_settings->getPageParams(m_pageId));
  // The page may have been removed from the settings meanwhile (another project loaded, pages
  // removed); then the soft margins don't take the content into account.
  const QRectF contentRect = params ? params->contentRect() : QRectF();
  const QSizeF contentSizeMm = params ? params->contentSizeMM() : QSizeF();
  const QRectF pageRect = params ? params->pageRect() : QRectF();
  const Margins softMarginsMm(
      Utils::calcSoftMarginsMM(hardSizeMm, m_settings->outputSizeOptions().targetSizeMM(m_aggregateHardSizeMM),
                               m_alignment, contentRect, contentSizeMm, pageRect));
  Utils::extendPolyRectWithMargins(polyMm, Utils::marginsDividedBy(softMarginsMm, factor));
}

QSizeF ImageView::origRectToSizeMM(const QRectF& rect) const {
  const QTransform virtToMm(virtualToImage() * m_pixelsToMmXform);

  const QLineF horLine(rect.topLeft(), rect.topRight());
  const QLineF vertLine(rect.topLeft(), rect.bottomLeft());

  const QSizeF sizeMm(virtToMm.map(horLine).length(), virtToMm.map(vertLine).length());
  return sizeMm;
}

ImageView::AggregateSizeChanged ImageView::commitHardMargins(const Margins& marginsMm) {
  m_settings->setHardMarginsMM(m_pageId, marginsMm);
  m_aggregateHardSizeMM = m_settings->getAggregateHardSizeMM();

  AggregateSizeChanged changed = AGGREGATE_SIZE_UNCHANGED;
  if (m_committedAggregateHardSizeMM != m_aggregateHardSizeMM) {
    changed = AGGREGATE_SIZE_CHANGED;
  }

  m_committedAggregateHardSizeMM = m_aggregateHardSizeMM;
  return changed;
}

void ImageView::invalidateThumbnails(const AggregateSizeChanged aggSizeChanged) {
  if (aggSizeChanged == AGGREGATE_SIZE_CHANGED) {
    emit invalidateAllThumbnails();
  } else {
    emit invalidateThumbnail(m_pageId);
  }
}

void ImageView::updatePhysSize() {
  if (m_outerRect.isValid()) {
    // The size of the output page: the page rect is enlarged by the scale factor.
    infoProvider().setPhysSize(m_outerRect.size() * m_scaleFactor);
  } else {
    ImageViewBase::updatePhysSize();
  }
}

void ImageView::setupContextMenuInteraction() {
  m_addHorizontalGuideAction = m_contextMenu->addAction(tr("Add a Horizontal Guide"));
  m_addVerticalGuideAction = m_contextMenu->addAction(tr("Add a Vertical Guide"));
  m_removeAllGuidesAction = m_contextMenu->addAction(tr("Remove All Guides"));
  m_removeGuideUnderMouseAction = m_contextMenu->addAction(tr("Remove This Guide"));
  m_guideActionsSeparator = m_contextMenu->addSeparator();
  m_showMiddleRectAction = m_contextMenu->addAction(tr("Show Hard Margins Rectangle"));
  m_showMiddleRectAction->setCheckable(true);
  m_showMiddleRectAction->setChecked(
      ApplicationSettings::getInstance().get(ApplicationSettings::PageLayoutShowMiddleRect));

  connect(m_addHorizontalGuideAction, &QAction::triggered, this,
          [this]() { m_guideController->addHorizontalGuideAtWidgetPos(m_lastContextMenuPos); });
  connect(m_addVerticalGuideAction, &QAction::triggered, this,
          [this]() { m_guideController->addVerticalGuideAtWidgetPos(m_lastContextMenuPos); });
  connect(m_removeAllGuidesAction, &QAction::triggered, this, [this]() { m_guideController->removeAllGuides(); });
  connect(m_removeGuideUnderMouseAction, &QAction::triggered, this,
          [this]() { m_guideController->removeGuide(m_guideUnderMouse); });
  connect(m_showMiddleRectAction, &QAction::toggled, this, [this](bool checked) {
    if (!m_alignment.isNull() && !m_nullContentRect) {
      enableMiddleRectInteraction(checked);
      ApplicationSettings::getInstance().set(ApplicationSettings::PageLayoutShowMiddleRect, checked);
    }
  });
}

void ImageView::onContextMenuEvent(QContextMenuEvent* event, InteractionState& interaction) {
  if (interaction.captured()) {
    // No context menus during resizing.
    return;
  }
  if (m_alignment.isNull()) {
    return;
  }

  const QPointF eventPos = QPointF(0.5, 0.5) + event->pos();
  // No context menus outside the outer rect.
  if (!m_outerRect.contains(widgetToVirtual().map(eventPos))) {
    return;
  }

  m_guideUnderMouse = m_guideController->guideUnderMouse(eventPos, interaction);
  if (m_guideUnderMouse == -1) {
    m_addHorizontalGuideAction->setVisible(true);
    m_addVerticalGuideAction->setVisible(true);
    m_removeAllGuidesAction->setVisible(!m_guideController->empty());
    m_removeGuideUnderMouseAction->setVisible(false);
    m_guideActionsSeparator->setVisible(!m_nullContentRect);
    m_showMiddleRectAction->setVisible(!m_nullContentRect);

    m_lastContextMenuPos = eventPos;
  } else {
    m_addHorizontalGuideAction->setVisible(false);
    m_addVerticalGuideAction->setVisible(false);
    m_removeAllGuidesAction->setVisible(false);
    m_removeGuideUnderMouseAction->setVisible(true);
    m_guideActionsSeparator->setVisible(false);
    m_showMiddleRectAction->setVisible(false);
  }

  m_contextMenu->popup(event->globalPos());
}

void ImageView::setupGuides() {
  GuideOverlayController::Host host;
  host.settings = m_settings;
  host.isAlignmentNull = [this]() { return m_alignment.isNull(); };
  host.outerRect = [this]() { return m_outerRect; };
  host.viewportRect = [this]() { return viewport()->rect(); };
  host.widgetToVirtual = [this]() { return widgetToVirtual(); };
  host.virtualToWidget = [this]() { return virtualToWidget(); };
  host.virtualToOutputMmScale = [this]() { return virtualToOutputMmScale(); };
  host.attachHandler = [this](InteractionHandler& handler) { makeLastFollower(handler); };
  host.updateViewport = [this]() { updateViewport(); };

  m_guideController = std::make_unique<GuideOverlayController>(std::move(host));
  m_guideController->loadFromSettings();
}

QPointF ImageView::virtualToOutputMmScale() const {
  const QTransform virtToMm(virtualToImage() * m_pixelsToMmXform);
  const double sx = virtToMm.map(QLineF(0.0, 0.0, 1.0, 0.0)).length() * m_scaleFactor;
  const double sy = virtToMm.map(QLineF(0.0, 0.0, 0.0, 1.0)).length() * m_scaleFactor;
  return QPointF(sx, sy);
}

void ImageView::innerRectMoveRequest(const QPointF& mousePos, const Qt::KeyboardModifiers mask) {
  QPointF delta(mousePos - m_beforeResizing.mousePos);
  if (mask == m_innerRectVerticalDragModifier) {
    delta.setX(0);
  } else if (mask == m_innerRectHorizontalDragModifier) {
    delta.setY(0);
  }

  QRectF widgetRect(m_beforeResizing.middleWidgetRect);
  widgetRect.translate(-delta);
  m_middleRect = m_beforeResizing.widgetToVirt.mapRect(widgetRect);
  forceNonNegativeHardMargins(m_middleRect);

  // Updating the focal point is what makes the image move
  // as we drag an inner edge.
  QPointF fp(m_beforeResizing.focalPoint);
  fp += delta;
  setWidgetFocalPoint(fp);

  m_aggregateHardSizeMM = m_settings->getAggregateHardSizeMM(m_pageId, hardSizeMM(), m_alignment);

  recalcOuterRect();

  updatePresentationTransform(DONT_FIT);

  emit marginsSetLocally(calcHardMarginsMM());
}

Proximity ImageView::rectProximity(const QRectF& box, const QPointF& mousePos) const {
  double value = virtualToWidget().mapRect(box).contains(mousePos) ? 0 : std::numeric_limits<double>::max();
  return Proximity::fromSqDist(value);
}

void ImageView::onMouseDoubleClickEvent(QMouseEvent* event, InteractionState& /*interaction*/) {
  if (event->button() == Qt::LeftButton) {
    if (!m_alignment.isNull() && !m_guideController->empty()) {
      attachContentToNearestGuide(QPointF(0.5, 0.5) + event->pos(), event->modifiers());
    }
  }
}

void ImageView::attachContentToNearestGuide(const QPointF& pos, const Qt::KeyboardModifiers mask) {
  const QTransform widgetToContentImage(widgetToImage() * m_contentMask.originalToContentXform());
  const QTransform contentImageToVirtual(m_contentMask.contentToOriginalXform() * imageToVirtual());

  const QPointF contentPos = widgetToContentImage.map(pos);
  QRect findingArea((contentPos - QPointF(15, 15)).toPoint(), QSize(30, 30));
  QRect foundArea = m_contentMask.findContentInArea(findingArea);
  if (foundArea.isEmpty()) {
    return;
  }

  const QRectF foundAreaInVirtual = contentImageToVirtual.mapRect(QRectF(foundArea)).intersected(m_innerRect);
  if (foundAreaInVirtual.isEmpty()) {
    return;
  }

  guide_snap::AxisMode axisMode = guide_snap::AxisMode::NearestSingle;
  if (mask == (m_innerRectVerticalDragModifier | m_innerRectHorizontalDragModifier)) {
    axisMode = guide_snap::AxisMode::BothAxes;
  } else if (mask == m_innerRectHorizontalDragModifier) {
    axisMode = guide_snap::AxisMode::HorizontalOnly;
  } else if (mask == m_innerRectVerticalDragModifier) {
    axisMode = guide_snap::AxisMode::VerticalOnly;
  }

  QPointF delta = m_guideController->findNearestSnapDelta(foundAreaInVirtual, axisMode);
  if (delta.isNull()) {
    return;
  }

  delta = guide_snap::adjustGuideSnapDelta(delta, m_middleRect, m_innerRect, m_outerRect, m_alignment);

  // Move the page content.
  dragInitiated(virtualToWidget().map(QPointF(0, 0)));
  innerRectMoveRequest(virtualToWidget().map(delta));
  dragFinished();
}

void ImageView::enableMiddleRectInteraction(const bool state) {
  bool internalState = m_middleCornerHandlers[0].is_linked();
  if (state == internalState) {
    // Don't enable or disable the interaction if that's already done.
    return;
  }

  if (state) {
    for (int i = 0; i < 4; ++i) {
      makeLastFollower(m_middleCornerHandlers[i]);
      makeLastFollower(m_middleEdgeHandlers[i]);
    }
  } else {
    for (int i = 0; i < 4; ++i) {
      m_middleCornerHandlers[i].unlink();
      m_middleEdgeHandlers[i].unlink();
    }
  }

  updateViewport();
}

bool ImageView::isShowingMiddleRectEnabled() const {
  return (!m_nullContentRect && ApplicationSettings::getInstance().get(ApplicationSettings::PageLayoutShowMiddleRect))
         || m_alignment.isNull();
}
}  // namespace page_layout
