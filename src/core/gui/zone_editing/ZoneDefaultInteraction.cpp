// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ZoneDefaultInteraction.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QShortcut>

#include "ImageViewBase.h"
#include "SerializableSpline.h"
#include "ZoneInteractionContext.h"

ZoneDefaultInteraction::ZoneDefaultInteraction(ZoneInteractionContext& context)
    : m_context(context), m_dragHandler(context.imageView()), m_dragWatcher(m_dragHandler) {
  makeLastFollower(m_dragHandler);
  m_dragHandler.makeFirstFollower(m_dragWatcher);

  m_vertexProximity.setProximityStatusTip(
      tr("Drag the corner. Hold Ctrl to make the angle at the corner a right angle. Press D to delete the corner."));
  m_segmentProximity.setProximityStatusTip(tr("Click to create a new corner here."));
  m_zoneAreaProximity.setProximityStatusTip(
      tr("Right-click to edit zone properties. Hold Shift to drag the zone or "
         "Shift+Ctrl to copy. Press Delete to delete this zone."));
  m_zoneAreaDragProximity.setProximityStatusTip(tr("Hold the left mouse button to drag the zone."));
  m_zoneAreaDragProximity.setProximityCursor(Qt::DragMoveCursor);
  m_zoneAreaDragCopyProximity.setProximityStatusTip(tr("Hold the left mouse button to copy and drag the zone."));
  m_zoneAreaDragCopyProximity.setProximityCursor(Qt::DragCopyCursor);
  m_context.imageView().interactionState().setDefaultStatusTip(
      tr("Click to start a new zone (lasso selection: hold the left mouse button and draw). Ctrl+Alt+Click copies "
         "the latest created zone. Z, X, C or the button at the bottom right switch the selection mode."));

  m_removeZoneShortcut = std::make_unique<QShortcut>(Qt::Key_Delete, &m_context.imageView());
  m_removeVertexShortcut = std::make_unique<QShortcut>(Qt::Key_D, &m_context.imageView());
  // Only while the image view has the focus: with the focus elsewhere, Delete would remove
  // the zone that happens to be under the mouse, without undo.
  m_removeZoneShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  m_removeVertexShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(m_removeZoneShortcut.get(), &QShortcut::activated, &m_context.imageView(),
                   std::bind(&ZoneDefaultInteraction::removeZoneUnderMouse, this));
  QObject::connect(m_removeVertexShortcut.get(), &QShortcut::activated, &m_context.imageView(),
                   std::bind(&ZoneDefaultInteraction::removeVertexUnderMouse, this));
}

void ZoneDefaultInteraction::onPaint(QPainter& painter, const InteractionState& interaction) {
  painter.setWorldMatrixEnabled(false);
  painter.setRenderHint(QPainter::Antialiasing);

  const QTransform toScreen(m_context.imageView().imageToWidget());

  const EditableSpline::Ptr nearVertexSpline
      = (!interaction.captured() && interaction.proximityLeader(m_vertexProximity)) ? m_nearestVertexSpline
                                                                                    : EditableSpline::Ptr();
  const EditableSpline::Ptr nearSegmentSpline
      = (!interaction.captured() && interaction.proximityLeader(m_segmentProximity)) ? m_nearestSegmentSpline
                                                                                     : EditableSpline::Ptr();
  const EditableSpline::Ptr activeSpline = nearVertexSpline ? nearVertexSpline : nearSegmentSpline;

  m_visualizer.drawSplines(painter, toScreen, m_context.zones(), activeSpline);

  if (activeSpline) {
    m_visualizer.prepareForActiveSpline(painter, activeSpline);
    if (nearVertexSpline) {
      painter.drawPolyline(BasicSplineVisualizer::screenPolylineSkipping(m_nearestVertex, toScreen));
    } else {
      QPolygonF points;
      SplineVertex::Ptr vertex(m_nearestSegment.prev);
      do {
        vertex = vertex->next(SplineVertex::LOOP);
        points.push_back(toScreen.map(vertex->point()));
      } while (vertex != m_nearestSegment.prev);
      painter.drawPolyline(points);
    }
  }

  if (interaction.proximityLeader(m_vertexProximity)) {
    // The two adjacent edges in the highlight color.
    m_visualizer.drawHighlightedVertex(painter, toScreen, m_nearestVertex, m_visualizer.activePen());
  } else if (interaction.proximityLeader(m_segmentProximity)) {
    const QLineF line(toScreen.map(m_nearestSegment.toLine()));
    // Draw the highlighted edge in the highlight color.
    QPen pen(m_visualizer.activePen());
    pen.setColor(m_visualizer.highlightDarkColor());
    painter.setPen(pen);
    painter.drawLine(line);

    m_visualizer.drawVertex(painter, m_screenPointOnSegment, m_visualizer.highlightBrightColor());
  } else if (!interaction.captured()) {
    m_visualizer.drawVertex(painter, m_screenMousePos, m_visualizer.solidColor());
  }
}  // ZoneDefaultInteraction::onPaint

void ZoneDefaultInteraction::onProximityUpdate(const QPointF& mousePos, InteractionState& interaction) {
  m_screenMousePos = mousePos;

  const QTransform toScreen(m_context.imageView().imageToWidget());
  const QTransform fromScreen(m_context.imageView().widgetToImage());
  const QPointF imageMousePos(fromScreen.map(mousePos));

  m_nearestVertex.reset();
  m_nearestVertexSpline.reset();
  m_nearestSegment = SplineSegment();
  m_nearestSegmentSpline.reset();
  m_splineUnderMouse.reset();

  Proximity bestVertexProximity;
  Proximity bestSegmentProximity;

  for (const EditableZoneSet::Zone& zone : m_context.zones()) {
    const EditableSpline::Ptr& spline = zone.spline();

    // REVIEW-NOTE (2026-10): a new polygon per zone and mouse move, only for containsPoint() -> one allocation
    // per zone on every move. Not fixed because a page has few zones with few vertices.
    if (spline->toPolygon().containsPoint(imageMousePos, Qt::WindingFill)) {
      m_splineUnderMouse = spline;
    }

    // Process vertices.
    for (SplineVertex::Ptr vert(spline->firstVertex()); vert; vert = vert->next(SplineVertex::NO_LOOP)) {
      const Proximity proximity(mousePos, toScreen.map(vert->point()));
      if (proximity < bestVertexProximity) {
        m_nearestVertex = vert;
        m_nearestVertexSpline = spline;
        bestVertexProximity = proximity;
      }
    }
    // Process segments.
    for (EditableSpline::SegmentIterator it(*spline); it.hasNext();) {
      const SplineSegment segment(it.next());
      const QLineF line(toScreen.map(segment.toLine()));
      QPointF pointOnSegment;
      const Proximity proximity(Proximity::pointAndLineSegment(mousePos, line, &pointOnSegment));
      if (proximity < bestSegmentProximity) {
        m_nearestSegment = segment;
        m_nearestSegmentSpline = spline;
        bestSegmentProximity = proximity;
        m_screenPointOnSegment = pointOnSegment;
      }
    }
  }

  interaction.updateProximity(m_vertexProximity, bestVertexProximity, 2);
  interaction.updateProximity(m_segmentProximity, bestSegmentProximity, 1);

  if (m_splineUnderMouse) {
    const Proximity zoneAreaProximity(std::min(bestVertexProximity, bestSegmentProximity));
    interaction.updateProximity(m_zoneAreaProximity, zoneAreaProximity, -1, zoneAreaProximity);
    // Asked for each time instead of remembering key events: a key released
    // in another window (Alt+Tab) would otherwise stay pressed for us.
    const Qt::KeyboardModifiers modifiers = QGuiApplication::keyboardModifiers();
    if (modifiers == Qt::ShiftModifier) {
      interaction.updateProximity(m_zoneAreaDragProximity, Proximity::fromSqDist(0), 0);
    } else if (modifiers == (Qt::ShiftModifier | Qt::ControlModifier)) {
      interaction.updateProximity(m_zoneAreaDragCopyProximity, Proximity::fromSqDist(0), 0);
    }
  }
}  // ZoneDefaultInteraction::onProximityUpdate

void ZoneDefaultInteraction::onMousePressEvent(QMouseEvent* event, InteractionState& interaction) {
  if (interaction.captured()) {
    return;
  }
  if (event->button() != Qt::LeftButton) {
    return;
  }

  if (interaction.proximityLeader(m_vertexProximity)) {
    switchToInteraction(m_context.createVertexDragInteraction(interaction, m_nearestVertexSpline, m_nearestVertex),
                        event);
  } else if (interaction.proximityLeader(m_segmentProximity)) {
    const QTransform fromScreen(m_context.imageView().widgetToImage());
    SplineVertex::Ptr vertex(m_nearestSegment.splitAt(fromScreen.map(m_screenPointOnSegment)));
    switchToInteraction(m_context.createVertexDragInteraction(interaction, m_nearestSegmentSpline, vertex), event);
  } else if (interaction.proximityLeader(m_zoneAreaDragProximity)) {
    switchToInteraction(m_context.createZoneDragInteraction(interaction, m_splineUnderMouse), event);
  } else if (interaction.proximityLeader(m_zoneAreaDragCopyProximity)) {
    auto newSpline = std::make_shared<EditableSpline>(SerializableSpline(*m_splineUnderMouse));
    m_context.zones().addZone(newSpline, *m_context.zones().propertiesFor(m_splineUnderMouse));
    switchToInteraction(m_context.createZoneDragInteraction(interaction, newSpline, /*isNewCopy=*/true), event);
  } else if ((m_context.getZoneCreationMode() == ZoneCreationMode::LASSO) && (event->modifiers() == Qt::NoModifier)) {
    switchToInteraction(m_context.createZoneCreationInteraction(interaction, event->pos()), event);
  }
}

void ZoneDefaultInteraction::onMouseReleaseEvent(QMouseEvent* event, InteractionState& interaction) {
  if (event->button() != Qt::LeftButton) {
    return;
  }

  if (!interaction.captured()) {
    return;
  }
  if (!m_dragHandler.isActive() || m_dragWatcher.haveSignificantDrag()) {
    return;
  }

  if (event->modifiers() == (Qt::ControlModifier | Qt::AltModifier)) {
    const QTransform fromScreen(m_context.imageView().widgetToImage());

    if (m_context.zones().begin() != m_context.zones().end()) {
      const EditableZoneSet::const_iterator latestZone = --m_context.zones().end();
      SerializableSpline serializableSpline(*(*latestZone).spline());

      const QPointF oldCenter = serializableSpline.toPolygon().boundingRect().center();
      const QPointF newCenter = fromScreen.map(event->pos() + QPointF(0.5, 0.5));
      const QPointF shift = newCenter - oldCenter;

      serializableSpline = serializableSpline.transformed(QTransform().translate(shift.x(), shift.y()));

      auto newSpline = std::make_shared<EditableSpline>(serializableSpline);
      m_context.zones().addZone(newSpline, *(*latestZone).properties());
      m_context.zones().commit();
    }

    event->accept();
    m_context.imageView().updateViewport();
    return;
  }

  switchToInteraction(m_context.createZoneCreationInteraction(interaction, event->pos()), event);
}

void ZoneDefaultInteraction::onMouseMoveEvent(QMouseEvent* event, InteractionState& /*interaction*/) {
  m_screenMousePos = event->pos() + QPointF(0.5, 0.5);
  m_context.imageView().updateViewport();
}

void ZoneDefaultInteraction::onContextMenuEvent(QContextMenuEvent* event, InteractionState& interaction) {
  if (interaction.captured()) {
    return;
  }
  event->accept();
  m_context.setLastContextMenuScreenPos(event->globalPos());  // Multi-monitor: use event position (issue #75).

  InteractionHandler* cmInteraction = m_context.createContextMenuInteraction(interaction);
  if (!cmInteraction) {
    return;
  }

  switchToInteraction(cmInteraction);
}

void ZoneDefaultInteraction::switchToInteraction(InteractionHandler* next, QEvent* event) {
  if (!next) {
    return;
  }
  if (event) {
    event->accept();
  }
  makePeerPreceeder(*next);
  delete this;
}

void ZoneDefaultInteraction::clearHoverCache() {
  m_splineUnderMouse.reset();
  m_nearestVertex.reset();
  m_nearestVertexSpline.reset();
  m_nearestSegmentSpline.reset();
  m_nearestSegment = SplineSegment();
}

void ZoneDefaultInteraction::removeZoneUnderMouse() {
  if (m_context.imageView().interactionState().captured()) {
    return;
  }
  if (m_splineUnderMouse) {
    EditableSpline::Ptr spline = m_splineUnderMouse;
    clearHoverCache();
    m_context.zones().removeZone(spline);
    m_context.zones().commit();
    m_context.imageView().updateViewport();
  }
}

void ZoneDefaultInteraction::removeVertexUnderMouse() {
  InteractionState& interaction = m_context.imageView().interactionState();
  if (interaction.captured()) {
    return;
  }
  if ((m_nearestVertex && m_nearestVertexSpline) && m_nearestVertexSpline->hasAtLeastSegments(4)
      && interaction.proximityLeader(m_vertexProximity)) {
    SplineVertex::Ptr vertex = m_nearestVertex;
    clearHoverCache();
    vertex->remove();
    m_context.zones().commit();
    m_context.imageView().updateViewport();
  }
}
