// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_GUIDESNAP_H_
#define SCANTAILOR_PAGE_LAYOUT_GUIDESNAP_H_

#include <QPointF>
#include <QRectF>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "Alignment.h"
#include "Guide.h"

namespace page_layout::guide_snap {

enum class AxisMode { NearestSingle, HorizontalOnly, VerticalOnly, BothAxes };

inline double guidePosInVirtual(const Guide& guide, const QPointF& virtualToOutputMmScale, const QPointF& outerCenter) {
  if (guide.getOrientation() == Qt::Vertical) {
    return (virtualToOutputMmScale.x() > 0.0) ? (guide.getPosition() / virtualToOutputMmScale.x() + outerCenter.x())
                                              : outerCenter.x();
  }
  return (virtualToOutputMmScale.y() > 0.0) ? (guide.getPosition() / virtualToOutputMmScale.y() + outerCenter.y())
                                            : outerCenter.y();
}

inline QPointF findNearestGuideDelta(const std::vector<Guide>& guides,
                                     const QRectF& foundAreaInVirtual,
                                     const QPointF& virtualToOutputMmScale,
                                     const QPointF& outerCenter,
                                     const AxisMode axisMode) {
  const bool onlyHorizontalDirection = (axisMode == AxisMode::HorizontalOnly);
  const bool onlyVerticalDirection = (axisMode == AxisMode::VerticalOnly);
  const bool bothDirections = (axisMode == AxisMode::BothAxes);

  QPointF delta;
  double minDistX = std::numeric_limits<double>::max();
  double minDistY = std::numeric_limits<double>::max();

  const auto updateAxis
      = [bothDirections](const double guidePos, const double areaMin, const double areaMax, double& minDistSelf,
                         const double otherMinDist, auto setSelf, auto setOther) {
          const double diffMin = guidePos - areaMin;
          const double diffMax = guidePos - areaMax;
          const double diff = (std::abs(diffMin) <= std::abs(diffMax)) ? diffMin : diffMax;
          const double dist = std::abs(diff);
          const double minDist = bothDirections ? minDistSelf : std::min(minDistSelf, otherMinDist);
          if (dist < minDist) {
            minDistSelf = dist;
            setSelf(diff);
            if (!bothDirections) {
              setOther(0.0);
            }
          }
        };

  for (const Guide& guide : guides) {
    if (guide.getOrientation() == Qt::Vertical) {
      if (onlyVerticalDirection) {
        continue;
      }
      updateAxis(
          guidePosInVirtual(guide, virtualToOutputMmScale, outerCenter), foundAreaInVirtual.left(),
          foundAreaInVirtual.right(), minDistX, minDistY, [&delta](const double v) { delta.setX(v); },
          [&delta](const double v) { delta.setY(v); });
    } else {
      if (onlyHorizontalDirection) {
        continue;
      }
      updateAxis(
          guidePosInVirtual(guide, virtualToOutputMmScale, outerCenter), foundAreaInVirtual.top(),
          foundAreaInVirtual.bottom(), minDistY, minDistX, [&delta](const double v) { delta.setY(v); },
          [&delta](const double v) { delta.setX(v); });
    }
  }
  return delta;
}

inline QPointF adjustGuideSnapDelta(QPointF delta,
                                    const QRectF& middleRect,
                                    const QRectF& innerRect,
                                    const QRectF& outerRect,
                                    const Alignment& alignment) {
  QRectF correctedMiddleRect = middleRect;
  correctedMiddleRect.translate(-delta);
  correctedMiddleRect |= innerRect;

  // Compensate center shift when the middle rect grows under centered/auto alignment; edge-aligned
  // pages anchor directly at that edge so no extra shift compensation applies.
  const bool centerCompX = (alignment.horizontal() != Alignment::LEFT) && (alignment.horizontal() != Alignment::RIGHT);
  const bool centerCompY = (alignment.vertical() != Alignment::TOP) && (alignment.vertical() != Alignment::BOTTOM);
  const double xCorrection
      = centerCompX ? std::copysign(std::max(0.0, correctedMiddleRect.width() - middleRect.width()), delta.x()) : 0.0;
  const double yCorrection
      = centerCompY ? std::copysign(std::max(0.0, correctedMiddleRect.height() - middleRect.height()), delta.y()) : 0.0;
  delta.setX(delta.x() + xCorrection);
  delta.setY(delta.y() + yCorrection);

  correctedMiddleRect.translate(-xCorrection, -yCorrection);
  correctedMiddleRect |= innerRect;

  const double excessX = std::max(0.0, correctedMiddleRect.width() - outerRect.width());
  const double excessY = std::max(0.0, correctedMiddleRect.height() - outerRect.height());
  delta.setX(delta.x() - std::copysign(std::min(std::abs(delta.x()), excessX), delta.x()));
  delta.setY(delta.y() - std::copysign(std::min(std::abs(delta.y()), excessY), delta.y()));
  return delta;
}

}  // namespace page_layout::guide_snap

#endif  // SCANTAILOR_PAGE_LAYOUT_GUIDESNAP_H_
