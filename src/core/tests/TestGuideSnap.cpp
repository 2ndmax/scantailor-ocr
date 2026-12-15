// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <filters/page_layout/GuideSnap.h>

#include <boost/test/unit_test.hpp>
#include <vector>

namespace Tests {
using namespace page_layout;
using namespace page_layout::guide_snap;

BOOST_AUTO_TEST_SUITE(GuideSnapTestSuite)

BOOST_AUTO_TEST_CASE(test_guide_pos_in_virtual) {
  const Guide vGuide(Qt::Vertical, -20.0);
  const Guide hGuide(Qt::Horizontal, 15.0);
  const QPointF scale(0.5, 0.25);
  const QPointF center(500.0, 600.0);

  BOOST_CHECK_CLOSE(guidePosInVirtual(vGuide, scale, center), 460.0, 1e-6);
  BOOST_CHECK_CLOSE(guidePosInVirtual(hGuide, scale, center), 660.0, 1e-6);
  BOOST_CHECK_CLOSE(guidePosInVirtual(vGuide, QPointF(0.0, 0.25), center), 500.0, 1e-6);
  BOOST_CHECK_CLOSE(guidePosInVirtual(hGuide, QPointF(0.5, 0.0), center), 600.0, 1e-6);
}

BOOST_AUTO_TEST_CASE(test_find_nearest_guide_delta_axis_modes) {
  // Outer center (500, 500), scale (1.0, 1.0):
  // vertical guide at -80 => x = 420; horizontal guide at +60 => y = 560.
  const std::vector<Guide> guides{Guide(Qt::Vertical, -80.0), Guide(Qt::Horizontal, 60.0)};
  const QRectF foundArea(400.0, 500.0, 100.0, 100.0);
  const QPointF scale(1.0, 1.0);
  const QPointF center(500.0, 500.0);

  // left=400 vs 420 => dx=+20; top=500/bottom=600 vs 560 => dy=-40. NearestSingle picks dx=+20.
  const QPointF single = findNearestGuideDelta(guides, foundArea, scale, center, AxisMode::NearestSingle);
  BOOST_CHECK_CLOSE(single.x(), 20.0, 1e-6);
  BOOST_CHECK_SMALL(single.y(), 1e-6);

  const QPointF horiz = findNearestGuideDelta(guides, foundArea, scale, center, AxisMode::HorizontalOnly);
  BOOST_CHECK_CLOSE(horiz.x(), 20.0, 1e-6);
  BOOST_CHECK_SMALL(horiz.y(), 1e-6);

  const QPointF vert = findNearestGuideDelta(guides, foundArea, scale, center, AxisMode::VerticalOnly);
  BOOST_CHECK_SMALL(vert.x(), 1e-6);
  BOOST_CHECK_CLOSE(vert.y(), -40.0, 1e-6);

  const QPointF both = findNearestGuideDelta(guides, foundArea, scale, center, AxisMode::BothAxes);
  BOOST_CHECK_CLOSE(both.x(), 20.0, 1e-6);
  BOOST_CHECK_CLOSE(both.y(), -40.0, 1e-6);
}

BOOST_AUTO_TEST_CASE(test_adjust_guide_snap_delta_alignment_and_clamping) {
  const QRectF innerRect(100.0, 100.0, 200.0, 200.0);
  const QRectF middleRect(80.0, 80.0, 240.0, 240.0);
  const QRectF outerRect(0.0, 0.0, 400.0, 400.0);

  // Shifting right by 40 shrinks left margin from 20 to -20 => correctedMiddleRect expands by 20;
  // under centered alignment centerComp adds +20 so final dx = +60.
  const Alignment centered(Alignment::VCENTER, Alignment::HCENTER);
  const QPointF adjCentered = adjustGuideSnapDelta(QPointF(40.0, 0.0), middleRect, innerRect, outerRect, centered);
  BOOST_CHECK_CLOSE(adjCentered.x(), 60.0, 1e-6);
  BOOST_CHECK_SMALL(adjCentered.y(), 1e-6);

  // Under LEFT edge alignment, no X center compensation is added (dx stays 40).
  const Alignment leftAligned(Alignment::VCENTER, Alignment::LEFT);
  const QPointF adjLeft = adjustGuideSnapDelta(QPointF(40.0, 0.0), middleRect, innerRect, outerRect, leftAligned);
  BOOST_CHECK_CLOSE(adjLeft.x(), 40.0, 1e-6);
  BOOST_CHECK_SMALL(adjLeft.y(), 1e-6);

  // Huge delta that would grow correctedMiddleRect past outerRect is clamped by excess.
  const QPointF adjClamped
      = adjustGuideSnapDelta(QPointF(500.0, 0.0), middleRect, innerRect, QRectF(80.0, 80.0, 250.0, 240.0), leftAligned);
  BOOST_CHECK_CLOSE(adjClamped.x(), 30.0, 1e-6);
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
