// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "GuideOverlayController.h"

#include <OverlayStyle.h>

#include <QPainter>
#include <functional>
#include <utility>
#include <vector>

#include "../Settings.h"
#include "InteractionHandler.h"
#include "InteractionState.h"

namespace page_layout {

GuideOverlayController::GuideOverlayController(Host host) : m_host(std::move(host)) {}

void GuideOverlayController::loadFromSettings() {
  const std::vector<Guide> guides(m_host.settings->guides());
  for (const Guide& guide : guides) {
    m_guides[m_guidesFreeIndex] = guide;
    setupGuideInteraction(m_guidesFreeIndex++);
  }
}

void GuideOverlayController::addHorizontalGuideAtWidgetPos(const QPointF& widgetPos) {
  if (m_host.isAlignmentNull()) {
    return;
  }

  m_guides[m_guidesFreeIndex] = Guide(Qt::Horizontal, widgetToGuideCs().map(widgetPos).y());
  setupGuideInteraction(m_guidesFreeIndex++);

  m_host.updateViewport();
  syncGuidesSettings();
}

void GuideOverlayController::addVerticalGuideAtWidgetPos(const QPointF& widgetPos) {
  if (m_host.isAlignmentNull()) {
    return;
  }

  m_guides[m_guidesFreeIndex] = Guide(Qt::Vertical, widgetToGuideCs().map(widgetPos).x());
  setupGuideInteraction(m_guidesFreeIndex++);

  m_host.updateViewport();
  syncGuidesSettings();
}

void GuideOverlayController::removeAllGuides() {
  if (m_host.isAlignmentNull()) {
    return;
  }

  m_draggableGuideHandlers.clear();
  m_draggableGuides.clear();

  m_guides.clear();
  m_guidesFreeIndex = 0;

  m_host.updateViewport();
  syncGuidesSettings();
}

void GuideOverlayController::removeGuide(const int index) {
  if (m_host.isAlignmentNull()) {
    return;
  }
  if (m_guides.find(index) == m_guides.end()) {
    return;
  }

  m_draggableGuideHandlers.erase(index);
  m_draggableGuides.erase(index);
  m_guides.erase(index);

  m_host.updateViewport();
  syncGuidesSettings();
}

void GuideOverlayController::setInteractionEnabled(const bool enabled) {
  if (enabled) {
    for (auto& idxAndGuideHandler : m_draggableGuideHandlers) {
      m_host.attachHandler(idxAndGuideHandler.second);
    }
  } else {
    for (auto& idxAndGuideHandler : m_draggableGuideHandlers) {
      idxAndGuideHandler.second.unlink();
    }
  }
}

int GuideOverlayController::guideUnderMouse(const QPointF& screenMousePos, const InteractionState& state) const {
  for (const auto& idxAndGuide : m_guides) {
    const QLineF guide(widgetGuideLine(idxAndGuide.first));
    if (Proximity::pointAndLineSegment(screenMousePos, guide) <= state.proximityThreshold()) {
      return idxAndGuide.first;
    }
  }
  return -1;
}

void GuideOverlayController::paint(QPainter& painter) const {
  if (m_guides.empty()) {
    return;
  }
  painter.setWorldTransform(QTransform());

  QPen guidePen(OverlayStyle::pen(OverlayStyle::secondary(), OverlayStyle::Line::Normal));
  // Dotted, so that the guides are told apart from the dashed outer box of the same color.
  guidePen.setStyle(Qt::DotLine);
  painter.setPen(guidePen);
  painter.setBrush(Qt::NoBrush);

  for (const auto& idxAndGuide : m_guides) {
    painter.drawLine(widgetGuideLine(idxAndGuide.first));
  }
}

QPointF GuideOverlayController::findNearestSnapDelta(const QRectF& foundAreaInVirtual,
                                                     const guide_snap::AxisMode axisMode) const {
  std::vector<Guide> guides;
  guides.reserve(m_guides.size());
  for (const auto& idxAndGuide : m_guides) {
    guides.emplace_back(idxAndGuide.second);
  }
  return guide_snap::findNearestGuideDelta(guides, foundAreaInVirtual, m_host.virtualToOutputMmScale(),
                                           m_host.outerRect().center(), axisMode);
}

QTransform GuideOverlayController::widgetToGuideCs() const {
  const QPointF scale = m_host.virtualToOutputMmScale();
  const QRectF outer = m_host.outerRect();
  QTransform xform(m_host.widgetToVirtual());
  xform *= QTransform().translate(-outer.center().x(), -outer.center().y());
  xform *= QTransform::fromScale(scale.x(), scale.y());
  return xform;
}

QTransform GuideOverlayController::guideToWidgetCs() const {
  return widgetToGuideCs().inverted();
}

void GuideOverlayController::syncGuidesSettings() {
  std::vector<Guide> guides;
  guides.reserve(m_guides.size());
  for (const auto& idxAndGuide : m_guides) {
    guides.emplace_back(idxAndGuide.second);
  }
  m_host.settings->setGuides(guides);
}

void GuideOverlayController::setupGuideInteraction(const int index) {
  m_draggableGuides[index].setProximityPriority(1);
  m_draggableGuides[index].setPositionCallback(std::bind(&GuideOverlayController::guidePosition, this, index));
  m_draggableGuides[index].setMoveRequestCallback(
      std::bind(&GuideOverlayController::guideMoveRequest, this, index, std::placeholders::_1));
  m_draggableGuides[index].setDragFinishedCallback(std::bind(&GuideOverlayController::guideDragFinished, this));

  const Qt::CursorShape cursorShape
      = (m_guides[index].getOrientation() == Qt::Horizontal) ? Qt::SplitVCursor : Qt::SplitHCursor;
  m_draggableGuideHandlers[index].setObject(&m_draggableGuides[index]);
  m_draggableGuideHandlers[index].setProximityCursor(cursorShape);
  m_draggableGuideHandlers[index].setInteractionCursor(cursorShape);
  m_draggableGuideHandlers[index].setProximityStatusTip(tr("Drag the guide."));
  m_draggableGuideHandlers[index].setKeyboardModifiers({Qt::ControlModifier | Qt::AltModifier});

  if (!m_host.isAlignmentNull()) {
    m_host.attachHandler(m_draggableGuideHandlers[index]);
  }
}

QLineF GuideOverlayController::guidePosition(const int index) const {
  return widgetGuideLine(index);
}

void GuideOverlayController::guideMoveRequest(const int index, QLineF line) {
  const QRectF validArea(m_host.virtualToWidget().mapRect(m_host.outerRect()));

  // Limit movement.
  if (m_guides[index].getOrientation() == Qt::Horizontal) {
    const double linePos = line.y1();
    const double top = validArea.top() - linePos;
    const double bottom = linePos - validArea.bottom();
    if (top > 0.0) {
      line.translate(0.0, top);
    } else if (bottom > 0.0) {
      line.translate(0.0, -bottom);
    }
  } else {
    const double linePos = line.x1();
    const double left = validArea.left() - linePos;
    const double right = linePos - validArea.right();
    if (left > 0.0) {
      line.translate(left, 0.0);
    } else if (right > 0.0) {
      line.translate(-right, 0.0);
    }
  }

  m_guides[index] = widgetToGuideCs().map(line);
  m_host.updateViewport();
}

void GuideOverlayController::guideDragFinished() {
  syncGuidesSettings();
}

QLineF GuideOverlayController::widgetGuideLine(const int index) const {
  const QRectF widgetRect(m_host.viewportRect());
  const Guide& guide = m_guides.at(index);
  QLineF guideLine = guideToWidgetCs().map(guide);
  if (guide.getOrientation() == Qt::Horizontal) {
    guideLine = QLineF(widgetRect.left(), guideLine.y1(), widgetRect.right(), guideLine.y2());
  } else {
    guideLine = QLineF(guideLine.x1(), widgetRect.top(), guideLine.x2(), widgetRect.bottom());
  }
  return guideLine;
}

}  // namespace page_layout
