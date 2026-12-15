// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_GUIDEOVERLAYCONTROLLER_H_
#define SCANTAILOR_PAGE_LAYOUT_GUIDEOVERLAYCONTROLLER_H_

#include <interaction/DraggableLineSegment.h>

#include <QCoreApplication>
#include <QLineF>
#include <QPointF>
#include <QRectF>
#include <QTransform>
#include <functional>
#include <memory>
#include <unordered_map>

#include "../Guide.h"
#include "../GuideSnap.h"
#include "ObjectDragHandler.h"

class InteractionHandler;
class InteractionState;
class QPainter;

namespace page_layout {

class Settings;

/**
 * Owns guide storage, drag interaction handlers, painting, and snap queries
 * for page_layout::ImageView.
 */
class GuideOverlayController {
  Q_DECLARE_TR_FUNCTIONS(page_layout::GuideOverlayController)

 public:
  struct Host {
    std::shared_ptr<Settings> settings;
    std::function<bool()> isAlignmentNull;
    std::function<QRectF()> outerRect;
    std::function<QRectF()> viewportRect;
    std::function<QTransform()> widgetToVirtual;
    std::function<QTransform()> virtualToWidget;
    std::function<QPointF()> virtualToOutputMmScale;
    std::function<void(InteractionHandler&)> attachHandler;
    std::function<void()> updateViewport;
  };

  explicit GuideOverlayController(Host host);

  void loadFromSettings();

  bool empty() const { return m_guides.empty(); }

  void addHorizontalGuideAtWidgetPos(const QPointF& widgetPos);

  void addVerticalGuideAtWidgetPos(const QPointF& widgetPos);

  void removeAllGuides();

  void removeGuide(int index);

  void setInteractionEnabled(bool enabled);

  int guideUnderMouse(const QPointF& screenMousePos, const InteractionState& state) const;

  void paint(QPainter& painter) const;

  QPointF findNearestSnapDelta(const QRectF& foundAreaInVirtual, guide_snap::AxisMode axisMode) const;

 private:
  QTransform widgetToGuideCs() const;

  QTransform guideToWidgetCs() const;

  void syncGuidesSettings();

  void setupGuideInteraction(int index);

  QLineF guidePosition(int index) const;

  void guideMoveRequest(int index, QLineF line);

  void guideDragFinished();

  QLineF widgetGuideLine(int index) const;

  Host m_host;
  std::unordered_map<int, Guide> m_guides;
  int m_guidesFreeIndex = 0;
  std::unordered_map<int, DraggableLineSegment> m_draggableGuides;
  std::unordered_map<int, ObjectDragHandler> m_draggableGuideHandlers;
};

}  // namespace page_layout

#endif  // SCANTAILOR_PAGE_LAYOUT_GUIDEOVERLAYCONTROLLER_H_
