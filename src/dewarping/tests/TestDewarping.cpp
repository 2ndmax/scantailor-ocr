// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <AvgUnitVector.h>
#include <BinaryImage.h>
#include <Constants.h>
#include <Curve.h>
#include <CylindricalSurfaceDewarper.h>
#include <DebugImages.h>
#include <DewarpingPointMapper.h>
#include <DistortionModel.h>
#include <DistortionModelBuilder.h>
#include <Dpi.h>
#include <GrayImage.h>
#include <Grid.h>
#include <GridUtils.h>
#include <RasterDewarper.h>
#include <SEDM.h>
#include <TaskStatus.h>
#include <TextLineTracer.h>
#include <ThreadBudget.h>
#include <TopBottomEdgeTracer.h>
#include <TowardsLineTracer.h>
#include <WidthCorrection.h>
#include <WidthProfile.h>
#include <XSpline.h>

#include <QColor>
#include <QDomDocument>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace dewarping {
struct TextLineTracerTestAccess {
  static void findMidLineSeeds(const imageproc::SEDM& sedm, const QLineF& midLine, std::vector<QPoint>& seeds) {
    TextLineTracer::findMidLineSeeds(sedm, midLine, seeds);
  }

  static void traceAsCurved(const imageproc::GrayImage& input,
                            const Dpi& dpi,
                            const QRect& contentRect,
                            DistortionModelBuilder& output) {
    TextLineTracer::traceAsCurved(input, dpi, contentRect, output);
  }

  static QLineF calcMidLine(const QLineF& line1, const QLineF& line2) {
    return TextLineTracer::calcMidLine(line1, line2);
  }

  static void bendLikeTheTextLines(const std::list<std::vector<QPointF>>& polylines,
                                   std::vector<QPointF>& top,
                                   std::vector<QPointF>& bottom) {
    TextLineTracer::bendLikeTheTextLinesForTest(polylines, top, bottom);
  }
};

struct CylindricalSurfaceDewarperTestAccess {
  static void setDirectrixArcLength(CylindricalSurfaceDewarper& dewarper, double arcLen) {
    dewarper.m_directrixArcLength = arcLen;
  }
};

namespace tests {
namespace {
const double kNaN = std::numeric_limits<double>::quiet_NaN();

QImage uniformGray(const QSize& size, const uint8_t level) {
  imageproc::GrayImage image(size);
  image.fill(level);
  return image.toQImage();
}

class NoCancelStatus : public TaskStatus {
 public:
  void cancel() override {}
  bool isCancelled() const override { return false; }
  void throwIfCancelled() const override {}
};

const QSize kPageSize(1000, 1500);  // A page at 200 DPI, the resolution the tracer works at.
const int kTextLeft = 100;
const int kTextRight = 900;
const int kLineStep = 34;
// The tracer works on a blurred page, so its lines end a little off the ink.
const double kLineEndOffset = 15.0;

QImage blankPage() {
  QImage page(kPageSize, QImage::Format_Grayscale8);
  page.fill(Qt::white);
  return page;
}

/** A line of text: dark letters, grouped into words, from \p left to exactly \p right. */
void drawTextLine(QImage& page, const int left, const int right, const int y, const double degrees = 0) {
  const int letterWidth = 7;
  const int letterHeight = 16;
  QPainter painter(&page);
  painter.translate(kPageSize.width() / 2.0, y);
  painter.rotate(degrees);
  painter.translate(-kPageSize.width() / 2.0, -y);
  int lettersInWord = 0;
  for (int x = left; x + letterWidth < right; x += 11) {
    painter.fillRect(x, y, letterWidth, letterHeight, Qt::black);
    if (++lettersInWord == 6) {
      x += 8;
      lettersInWord = 0;
    }
  }
  painter.fillRect(right - letterWidth, y, letterWidth, letterHeight, Qt::black);
}

void drawTextLines(QImage& page, const int count, const int firstY, const int left = kTextLeft) {
  for (int i = 0; i < count; ++i) {
    drawTextLine(page, left, kTextRight, firstY + i * kLineStep);
  }
}

// The rules of curved pages, which the automatic method no longer follows on the flat pages drawn here.
DistortionModelBuilder traceLines(const QImage& page) {
  DistortionModelBuilder builder(Vec2d(0, 1));
  TextLineTracerTestAccess::traceAsCurved(imageproc::GrayImage(page), Dpi(200, 200), page.rect(), builder);
  return builder;
}

DistortionModel traceTrapezoid(const QImage& page) {
  return TextLineTracer::traceTrapezoid(imageproc::GrayImage(page), Dpi(200, 200), page.rect());
}

double slopeInDegrees(const Curve& curve) {
  const QLineF line(curve.polyline().front(), curve.polyline().back());
  return std::atan2(line.dy(), line.dx()) / constants::DEG2RAD;
}

double tiltInDegrees(const QLineF& line) {
  return std::atan2(line.dx(), line.dy()) / constants::DEG2RAD;
}

double xAtY(const QLineF& line, const double y) {
  return line.x1() + line.dx() * (y - line.y1()) / line.dy();
}
}  // namespace

BOOST_AUTO_TEST_SUITE(DewarpingTestSuite)

BOOST_AUTO_TEST_CASE(test_curve_with_non_finite_points_is_invalid) {
  // A damaged project file can hold NaN or infinity anywhere in a curve.
  BOOST_TEST(Curve(std::vector<QPointF>{{0, 0}, {50, 1}, {100, 0}}).isValid());
  BOOST_TEST(!Curve(std::vector<QPointF>{{0, 0}, {kNaN, kNaN}, {100, 0}}).isValid());
  BOOST_TEST(!Curve(std::vector<QPointF>{{0, 0}, {std::numeric_limits<double>::infinity(), 1}, {100, 0}}).isValid());

  DistortionModel model;
  model.setTopCurve(Curve(std::vector<QPointF>{{0, 0}, {kNaN, kNaN}, {1500, 0}}));
  model.setBottomCurve(Curve(std::vector<QPointF>{{0, 1500}, {750, 1500}, {1500, 1500}}));
  BOOST_TEST(!model.isValid());
}

BOOST_AUTO_TEST_CASE(test_dewarping_with_nan_grid_points) {
  // NaN passed the overflow guard and ended in an integer division by zero.
  const std::vector<QPointF> top{{0, 0}, {kNaN, kNaN}, {1500, 0}};
  const std::vector<QPointF> bottom{{0, 1500}, {750, 1500}, {1500, 1500}};
  const CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);
  const QImage result = RasterDewarper::dewarp(uniformGray(QSize(1500, 1500), 200), QSize(8, 8), dewarper,
                                               QRectF(0, 0, 8, 8), QColor(Qt::white));
  BOOST_CHECK(result.size() == QSize(8, 8));
}

BOOST_AUTO_TEST_CASE(test_large_footprint_keeps_the_gray_level) {
  // Each output pixel covers 500 x 500 source pixels; the 32 bit weights overflowed.
  const std::vector<QPointF> top{{0, 0}, {1000, 0}, {2000, 0}};
  const std::vector<QPointF> bottom{{0, 2000}, {1000, 2000}, {2000, 2000}};
  const CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);
  const QImage result = RasterDewarper::dewarp(uniformGray(QSize(2000, 2000), 200), QSize(4, 4), dewarper,
                                               QRectF(0, 0, 4, 4), QColor(Qt::white));
  BOOST_REQUIRE(result.size() == QSize(4, 4));
  for (int y = 0; y < 4; ++y) {
    for (int x = 0; x < 4; ++x) {
      BOOST_TEST(std::abs(qGray(result.pixel(x, y)) - 200) <= 1);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_footprint_beyond_two_million_pixels_keeps_the_gray_level) {
  // The single output pixel covers 2000 x 2000 source pixels. In 1/32 pixel units that area is
  // 4.1e9 and was computed in int before widening, which overflows above 2^21 source pixels.
  const std::vector<QPointF> top{{0, 0}, {1000, 0}, {2000, 0}};
  const std::vector<QPointF> bottom{{0, 2000}, {1000, 2000}, {2000, 2000}};
  const CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);
  const QImage result = RasterDewarper::dewarp(uniformGray(QSize(2000, 2000), 200), QSize(1, 1), dewarper,
                                               QRectF(0, 0, 1, 1), QColor(Qt::white));
  BOOST_REQUIRE(result.size() == QSize(1, 1));
  BOOST_TEST(std::abs(qGray(result.pixel(0, 0)) - 200) <= 1);
}

BOOST_AUTO_TEST_CASE(test_mid_line_outside_the_image) {
  // A mid line that misses the image can't be clipped; it was traversed as it was, reading the
  // distance map outside its memory.
  const imageproc::SEDM sedm(imageproc::BinaryImage(QSize(100, 80), imageproc::WHITE));
  std::vector<QPoint> seeds;
  TextLineTracerTestAccess::findMidLineSeeds(sedm, QLineF(-100000, -100000, -100000, 100000), seeds);
  BOOST_TEST(seeds.empty());
}

// The dewarper needs two points on each directrix; fewer used to be read as if they were there.
BOOST_AUTO_TEST_CASE(test_directrix_with_fewer_than_two_points_is_rejected) {
  const std::vector<QPointF> good{{0, 0}, {1000, 0}};
  const std::vector<QPointF> single{{0, 2000}};
  BOOST_CHECK_THROW(CylindricalSurfaceDewarper(good, single, 2.0), std::invalid_argument);
  BOOST_CHECK_THROW(CylindricalSurfaceDewarper(single, good, 2.0), std::invalid_argument);
}

// The lines of a page scanned from a thick book run together at the spine: here the top line sinks by 3 px and
// the bottom line rises by 10 px over their first 250 px, and the lines between them in proportion. Bends under
// 1 % of the page height were skipped when looking for the level that stays straight, which then was taken to be
// the middle of the page: the line there kept its bend.
BOOST_AUTO_TEST_CASE(test_slightly_bent_page_gets_its_middle_line_straight) {
  const auto nearSpine = [](const double x) {
    const double share = std::max(0.0, 1.0 - x / 250.0);
    return share * share;
  };
  std::vector<QPointF> top;
  std::vector<QPointF> bottom;
  for (double x = 0; x <= 1000; x += 25) {
    top.emplace_back(x, 3.0 * nearSpine(x));
    bottom.emplace_back(x, 2000.0 - 10.0 * nearSpine(x));
  }
  const CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);

  // Halfway between the curves the line rises by 3.5 px at the spine.
  const auto onMiddleLine = [&](const double x) { return QPointF(x, 1000.0 - 3.5 * nearSpine(x)); };
  const double halfAPixel = 0.5 / 2000.0;
  for (const double x : {0.0, 50.0, 125.0}) {
    const double offLevel
        = dewarper.mapToDewarpedSpace(onMiddleLine(x)).y() - dewarper.mapToDewarpedSpace(onMiddleLine(600)).y();
    BOOST_CHECK_MESSAGE(std::fabs(offLevel) < halfAPixel,
                        "at x = " << x << " the line is off by " << offLevel * 2000 << " px");
  }
}

BOOST_AUTO_TEST_CASE(test_full_page_of_text_keeps_a_model) {
  QImage page = blankPage();
  drawTextLines(page, 38, 100);
  const DistortionModelBuilder builder = traceLines(page);
  BOOST_TEST(builder.tryBuildModel().isValid());
}

BOOST_AUTO_TEST_CASE(test_page_number_does_not_tilt_the_right_edge) {
  // Text on the upper part only: the right edge used to run from the text to the page number.
  QImage page = blankPage();
  drawTextLines(page, 16, 100);
  QPainter(&page).fillRect(480, 1420, 40, 16, Qt::black);

  const DistortionModelBuilder builder = traceLines(page);
  BOOST_TEST(builder.tryBuildModel().isValid());
  const QLineF rightEdge = builder.verticalBounds().second;
  BOOST_TEST(std::fabs(tiltInDegrees(rightEdge)) < 0.5);
  BOOST_TEST(std::fabs(xAtY(rightEdge, 1400) - kTextRight) < kLineEndOffset);
}

BOOST_AUTO_TEST_CASE(test_indented_block_does_not_tilt_the_left_edge) {
  // Indented lines at the bottom used to pull the left edge inwards.
  QImage page = blankPage();
  drawTextLines(page, 14, 100);
  drawTextLines(page, 26, 100 + 14 * kLineStep, kTextLeft + 80);

  const DistortionModelBuilder builder = traceLines(page);
  BOOST_TEST(builder.tryBuildModel().isValid());
  const QLineF leftEdge = builder.verticalBounds().first;
  BOOST_TEST(std::fabs(tiltInDegrees(leftEdge)) < 0.5);
  BOOST_TEST(std::fabs(xAtY(leftEdge, 1400) - kTextLeft) < kLineEndOffset);
}

// The content box is as tight as the lines, so that only the number of lines can refuse them.
DistortionModelBuilder traceLinesInTightBox(const int lineCount) {
  QImage page = blankPage();
  const int firstY = 700;
  drawTextLines(page, lineCount, firstY);
  const QRect tightBox(0, firstY - 10, kPageSize.width(), (lineCount - 1) * kLineStep + 36);
  DistortionModelBuilder builder(Vec2d(0, 1));
  TextLineTracerTestAccess::traceAsCurved(imageproc::GrayImage(page), Dpi(200, 200), tightBox, builder);
  return builder;
}

BOOST_AUTO_TEST_CASE(test_too_few_lines_give_no_model) {
  BOOST_TEST(!traceLinesInTightBox(2).tryBuildModel().isValid());
}

BOOST_AUTO_TEST_CASE(test_three_lines_are_enough_for_a_model) {
  BOOST_TEST(traceLinesInTightBox(3).tryBuildModel().isValid());
}

BOOST_AUTO_TEST_CASE(test_short_text_block_gives_no_model) {
  // The lines span too little of the page: small errors would grow towards the page's other end.
  QImage page = blankPage();
  drawTextLines(page, 8, 100);
  BOOST_TEST(!traceLines(page).tryBuildModel().isValid());
}

BOOST_AUTO_TEST_CASE(test_lines_on_part_of_the_text_give_no_model) {
  // Two narrow columns above leave no traced lines there, so the model would be extrapolated over them.
  QImage page = blankPage();
  for (int i = 0; i < 18; ++i) {
    const int y = 100 + i * kLineStep;
    drawTextLine(page, kTextLeft, 280, y);
    drawTextLine(page, 560, 740, y);
  }
  drawTextLines(page, 12, 100 + 18 * kLineStep);
  BOOST_TEST(!traceLines(page).tryBuildModel().isValid());
}

BOOST_AUTO_TEST_CASE(test_trapezoid_of_straight_text_is_a_rectangle_around_it) {
  QImage page = blankPage();
  drawTextLines(page, 38, 100);
  const DistortionModel model = traceTrapezoid(page);
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(model.topCurve().polyline().size() == 2u);
  BOOST_TEST(model.bottomCurve().polyline().size() == 2u);
  BOOST_TEST(std::fabs(slopeInDegrees(model.topCurve())) < 0.1);
  BOOST_TEST(std::fabs(slopeInDegrees(model.bottomCurve())) < 0.1);
  BOOST_TEST(std::fabs(model.topCurve().polyline().front().x() - kTextLeft) < kLineEndOffset);
  BOOST_TEST(std::fabs(model.topCurve().polyline().back().x() - kTextRight) < kLineEndOffset);
}

BOOST_AUTO_TEST_CASE(test_trapezoid_follows_lines_that_fan_out) {
  QImage page = blankPage();
  const int numLines = 38;
  for (int i = 0; i < numLines; ++i) {
    drawTextLine(page, kTextLeft, kTextRight, 100 + i * kLineStep, -0.5 + 1.0 * i / (numLines - 1));
  }
  const DistortionModel model = traceTrapezoid(page);
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(std::fabs(slopeInDegrees(model.topCurve()) - (-0.5)) < 0.15);
  BOOST_TEST(std::fabs(slopeInDegrees(model.bottomCurve()) - 0.5) < 0.15);
}

BOOST_AUTO_TEST_CASE(test_trapezoid_follows_edges_that_converge) {
  QImage page = blankPage();
  const int numLines = 38;
  const int leftStep = 2;
  for (int i = 0; i < numLines; ++i) {
    drawTextLine(page, kTextLeft + i * leftStep, kTextRight, 100 + i * kLineStep);
  }
  const DistortionModel model = traceTrapezoid(page);
  BOOST_REQUIRE(model.isValid());
  const double leftShift = model.bottomCurve().polyline().front().x() - model.topCurve().polyline().front().x();
  BOOST_TEST(std::fabs(leftShift - (numLines - 1) * leftStep) < kLineEndOffset);
  const double rightShift = model.bottomCurve().polyline().back().x() - model.topCurve().polyline().back().x();
  BOOST_TEST(std::fabs(rightShift) < kLineEndOffset);
}

// How far the lower end of an edge of the model lies to the right of its upper end.
double leftEdgeShift(const DistortionModel& model) {
  return model.bottomCurve().polyline().front().x() - model.topCurve().polyline().front().x();
}

double rightEdgeShift(const DistortionModel& model) {
  return model.bottomCurve().polyline().back().x() - model.topCurve().polyline().back().x();
}

// A right end for ragged lines: eleven places, 20 px apart, in no order.
int raggedRight(const int lineIndex) {
  return kTextRight - ((lineIndex * 37) % 11) * 20;
}

BOOST_AUTO_TEST_CASE(test_trapezoid_takes_no_edge_from_a_third_of_ragged_line_ends) {
  // Every third right end lies on a line that leans by 2 degrees, the others are ragged. A quarter of the
  // ends used to be enough for an edge, which then squeezed the flat page into a trapezoid.
  QImage page = blankPage();
  const int numLines = 36;
  for (int i = 0; i < numLines; ++i) {
    const int right = (i % 3 == 0) ? static_cast<int>(700 + 0.035 * i * kLineStep) : raggedRight(i);
    drawTextLine(page, kTextLeft, right, 100 + i * kLineStep);
  }
  const DistortionModel model = traceTrapezoid(page);
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(std::fabs(leftEdgeShift(model)) < 3.0);
  BOOST_TEST(std::fabs(rightEdgeShift(model)) < 3.0);
}

BOOST_AUTO_TEST_CASE(test_trapezoid_does_not_copy_a_leaning_edge_to_ragged_line_ends) {
  // The left edge leans, the right ends are ragged. The right edge used to get the slope of the left one,
  // which turns a trapezoid into a parallelogram, worse than the page was. One edge can't tell the shape.
  QImage page = blankPage();
  const int numLines = 36;
  for (int i = 0; i < numLines; ++i) {
    drawTextLine(page, kTextLeft + i, raggedRight(i), 100 + i * kLineStep);
  }
  const DistortionModel model = traceTrapezoid(page);
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(std::fabs(leftEdgeShift(model)) < 3.0);
  BOOST_TEST(std::fabs(rightEdgeShift(model)) < 3.0);
}

BOOST_AUTO_TEST_CASE(test_trapezoid_edges_of_ragged_text_do_not_follow_leaning_lines) {
  // The lines lean by 1.5 degrees, as sagging lines of a curved page do, but the left edge is vertical. So the
  // page is not turned, and edges at right angles to the lines would shear it.
  QImage page = blankPage();
  for (int i = 0; i < 36; ++i) {
    drawTextLine(page, kTextLeft, raggedRight(i), 100 + i * kLineStep, 1.5);
  }
  const DistortionModel model = traceTrapezoid(page);
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(std::fabs(leftEdgeShift(model)) < 3.0);
  BOOST_TEST(std::fabs(rightEdgeShift(model)) < 3.0);
}

BOOST_AUTO_TEST_CASE(test_trapezoid_edges_of_a_turned_ragged_page_turn_with_it) {
  // A page turned by half a degree: the left edge stands at right angles to the lines, and with no right edge
  // to see, both edges follow it.
  QImage flat = blankPage();
  for (int i = 0; i < 36; ++i) {
    drawTextLine(flat, kTextLeft, raggedRight(i), 100 + i * kLineStep);
  }
  QImage page = blankPage();
  {
    QPainter painter(&page);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.translate(kPageSize.width() / 2.0, kPageSize.height() / 2.0);
    painter.rotate(0.5);
    painter.translate(-kPageSize.width() / 2.0, -kPageSize.height() / 2.0);
    painter.drawImage(0, 0, flat);
  }
  const DistortionModel model = traceTrapezoid(page);
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(std::fabs(slopeInDegrees(model.topCurve()) - 0.5) < 0.15);
  const std::vector<QPointF>& top = model.topCurve().polyline();
  const std::vector<QPointF>& bottom = model.bottomCurve().polyline();
  BOOST_TEST(std::fabs(tiltInDegrees(QLineF(top.front(), bottom.front())) - (-0.5)) < 0.15);
  BOOST_TEST(std::fabs(tiltInDegrees(QLineF(top.back(), bottom.back())) - (-0.5)) < 0.15);
}

BOOST_AUTO_TEST_CASE(test_trapezoid_of_a_short_block_stays_parallel) {
  // Lines over a quarter of the page can't tell how the page converges further down.
  QImage page = blankPage();
  for (int i = 0; i < 12; ++i) {
    drawTextLine(page, kTextLeft + i, kTextRight, 100 + i * kLineStep, 0.05 * i);
  }
  const DistortionModel model = traceTrapezoid(page);
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(slopeInDegrees(model.topCurve()) == slopeInDegrees(model.bottomCurve()),
             boost::test_tools::tolerance(1e-3));
  BOOST_TEST(model.topCurve().polyline().front().x() == model.bottomCurve().polyline().front().x(),
             boost::test_tools::tolerance(1e-3));
}

BOOST_AUTO_TEST_CASE(test_trapezoid_needs_eight_lines) {
  QImage page = blankPage();
  drawTextLines(page, 7, 100);
  BOOST_TEST(!traceTrapezoid(page).isValid());
  drawTextLines(page, 1, 100 + 7 * kLineStep);
  BOOST_TEST(traceTrapezoid(page).isValid());
}

// What the automatic method makes of a page: the model of a flat page, or nothing and the lines in \p builder.
std::optional<DistortionModel> traceAuto(const QImage& page, DistortionModelBuilder& builder) {
  return TextLineTracer::trace(imageproc::GrayImage(page), Dpi(200, 200), page.rect(), builder, NoCancelStatus());
}

// How far a curve leaves the straight line through its ends, in pixels.
double bendOf(const Curve& curve) {
  const std::vector<QPointF>& polyline = curve.polyline();
  const QLineF chord(polyline.front(), polyline.back());
  double bend = 0;
  for (const QPointF& pt : polyline) {
    const double onChord = chord.y1() + chord.dy() * (pt.x() - chord.x1()) / chord.dx();
    bend = std::max(bend, std::fabs(pt.y() - onChord));
  }
  return bend;
}

BOOST_AUTO_TEST_CASE(test_auto_takes_a_flat_page_as_straight) {
  // The curves of the automatic model were two of the traced lines as they are. On a scan, a traced line is a
  // few pixels off here and there, and so the model bent the lines of a flat page. Drawn pages are traced too
  // exactly to show the bend itself; the test holds on to the model of straight lines.
  QImage page = blankPage();
  drawTextLines(page, 36, 100);
  DistortionModelBuilder builder(Vec2d(0, 1));
  const std::optional<DistortionModel> model = traceAuto(page, builder);
  BOOST_REQUIRE(model.has_value());
  BOOST_REQUIRE(model->isValid());
  BOOST_TEST(model->topCurve().polyline().size() == 2u);
  BOOST_TEST(model->bottomCurve().polyline().size() == 2u);
  BOOST_TEST(std::fabs(slopeInDegrees(model->topCurve())) < 0.1);
  BOOST_TEST(!builder.tryBuildModel().isValid());
}

BOOST_AUTO_TEST_CASE(test_auto_leaves_a_flat_page_with_few_lines_alone) {
  // Straight lines need eight of them, as with Trapezoid.
  QImage page = blankPage();
  drawTextLines(page, 7, 100);
  DistortionModelBuilder builder(Vec2d(0, 1));
  const std::optional<DistortionModel> model = traceAuto(page, builder);
  BOOST_REQUIRE(model.has_value());
  BOOST_TEST(!model->isValid());
}

BOOST_AUTO_TEST_CASE(test_auto_takes_sagging_lines_as_curved) {
  // Every line hangs down towards the spine on the left, by 20 px at its end.
  QImage page = blankPage();
  {
    QPainter painter(&page);
    for (int i = 0; i < 36; ++i) {
      for (int x = kTextLeft; x + 7 <= kTextRight; x += 11) {
        const double fromSpine = static_cast<double>(x - kTextLeft) / (kTextRight - kTextLeft);
        const double sag = 20.0 * std::pow(1.0 - fromSpine, 3);
        painter.fillRect(QRectF(x, 100 + i * kLineStep + sag, 7, 16), Qt::black);
      }
    }
  }
  DistortionModelBuilder builder(Vec2d(0, 1));
  BOOST_TEST(!traceAuto(page, builder).has_value());
  const DistortionModel model = builder.tryBuildModel();
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(bendOf(model.topCurve()) > 3.0);
}

// A page scanned from a thick book: over their first quarter the lines run together towards the spine on the
// left. The lowest line rises by 6 px there, the top one sinks by 2.6 px, the others in proportion.
const int kSpineLines = 36;

double riseAtSpine(const int line, const double x) {
  const double fromSpine = (x - kTextLeft) / (kTextRight - kTextLeft);
  const double nearSpine = std::max(0.0, 1.0 - fromSpine / 0.25);
  const double height = static_cast<double>(line) / (kSpineLines - 1);
  return 6.0 * (height - 0.3) / 0.7 * nearSpine * nearSpine;
}

QImage pageWithLinesRunningTogetherAtTheSpine() {
  QImage page = blankPage();
  QPainter painter(&page);
  for (int i = 0; i < kSpineLines; ++i) {
    for (int x = kTextLeft; x + 7 <= kTextRight; x += 11) {
      painter.fillRect(QRectF(x, 100 + i * kLineStep - riseAtSpine(i, x), 7, 16), Qt::black);
    }
  }
  return page;
}

BOOST_AUTO_TEST_CASE(test_auto_straightens_lines_that_run_together_at_the_spine) {
  // Over the whole line the bend is too slight for a curved page, so the page got the trapezoid of a flat one,
  // whose straight lines left the bend at the spine as it was.
  const QImage page = pageWithLinesRunningTogetherAtTheSpine();
  DistortionModelBuilder builder(Vec2d(0, 1));
  const std::optional<DistortionModel> model = traceAuto(page, builder);
  BOOST_REQUIRE(model.has_value());
  BOOST_REQUIRE(model->isValid());

  const CylindricalSurfaceDewarper dewarper(model->topCurve().polyline(), model->bottomCurve().polyline(), 2.0);
  const double pixelsPerUnit = (kSpineLines - 1) * kLineStep;  // From the top line of the model to the bottom one.
  for (const int line : {2, 18, 32}) {
    const auto onLine = [&](const double x) { return QPointF(x, 100 + line * kLineStep + 8 - riseAtSpine(line, x)); };
    const double offLevel
        = (dewarper.mapToDewarpedSpace(onLine(kTextLeft + 10)).y() - dewarper.mapToDewarpedSpace(onLine(500)).y())
          * pixelsPerUnit;
    BOOST_CHECK_MESSAGE(std::fabs(offLevel) < 1.0, "line " << line << " is off by " << offLevel << " px at the spine");
  }
}

BOOST_AUTO_TEST_CASE(test_trapezoid_keeps_its_lines_straight_at_the_spine) {
  // Trapezoid takes the lines as straight, whatever they do at their ends.
  const DistortionModel model = traceTrapezoid(pageWithLinesRunningTogetherAtTheSpine());
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(model.topCurve().polyline().size() == 2u);
  BOOST_TEST(model.bottomCurve().polyline().size() == 2u);
}

// An A4 page at 300 DPI with 18 justified lines of words of 1 to 9 letters, drawn from \p seed the same way on
// every machine. \p contentBox gets the box around the text.
QImage justifiedPageAt300Dpi(const uint32_t seed, QRect& contentBox) {
  const int left = 300;
  const int right = 2180;
  const int top = 400;
  const int lineStep = 140;
  const int letterWidth = 14;
  const int letterHeight = 32;
  QImage page(QSize(2480, 3508), QImage::Format_Grayscale8);
  page.fill(Qt::white);
  QPainter painter(&page);
  uint32_t random = seed * 2654435761u + 12345u;
  for (int i = 0; i < 18; ++i) {
    const int y = top + i * lineStep;
    int x = left;
    while (x + letterWidth < right - 40) {
      random = random * 1664525u + 1013904223u;
      const int letters = 1 + static_cast<int>((random >> 16) % 9);
      for (int k = 0; k < letters && x + letterWidth < right - 40; ++k, x += 22) {
        painter.fillRect(x, y, letterWidth, letterHeight, Qt::black);
      }
      x += 20;
    }
    painter.fillRect(right - letterWidth, y, letterWidth, letterHeight, Qt::black);
  }
  contentBox = QRect(QPoint(left, top), QPoint(right - 1, top + 17 * lineStep + letterHeight - 1));
  return page;
}

BOOST_AUTO_TEST_CASE(test_lines_traced_to_both_edges_are_kept) {
  // A line is traced towards each edge of the text in steps, and both its ends often land one step beyond
  // the edges. Such lines were dropped: on these pages up to 14 of 18, and Trapezoid and Auto refused them.
  for (uint32_t seed = 0; seed < 8; ++seed) {
    QRect contentBox;
    const imageproc::GrayImage page(justifiedPageAt300Dpi(seed, contentBox));
    BOOST_CHECK_MESSAGE(TextLineTracer::tracedLines(page, Dpi(300, 300), contentBox).size() == 18u, "seed " << seed);
    BOOST_CHECK_MESSAGE(TextLineTracer::traceTrapezoid(page, Dpi(300, 300), contentBox).isValid(), "seed " << seed);
  }
}

// A valid model smaller than half a pixel in the output has an empty model domain; dewarp() gives a
// white page then, and the mapper of the zones divided by its width of 0.
BOOST_AUTO_TEST_CASE(test_point_mapper_stays_finite_for_an_empty_model_domain) {
  DistortionModel model;
  model.setTopCurve(Curve(std::vector<QPointF>{{100, 100}, {500, 80}, {900, 100}}));
  model.setBottomCurve(Curve(std::vector<QPointF>{{100, 1300}, {500, 1320}, {900, 1300}}));
  BOOST_REQUIRE(model.isValid());

  const DewarpingPointMapper mapper(model, 2.0, QTransform::fromScale(1e-4, 1e-4), QRect(0, 0, 1, 1), QTransform());
  for (const QPointF pt : {QPointF(0, 0), QPointF(0.5, 0.5)}) {
    const QPointF warped = mapper.mapToWarpedSpace(pt);
    BOOST_CHECK_MESSAGE((std::isfinite(warped.x()) && std::isfinite(warped.y())), pt.x() << ", " << pt.y());
  }
}

BOOST_AUTO_TEST_CASE(test_raster_dewarper_handles_collapsed_quad) {
  std::vector<QPointF> top{QPointF(0, 0), QPointF(20, 0)};
  std::vector<QPointF> bottom{QPointF(0, 20), QPointF(20, 20)};
  const CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);
  const QImage src = uniformGray(QSize(20, 20), 100);
  const QSize dstSize(4, 4);
  const QImage result = RasterDewarper::dewarp(src, dstSize, dewarper, QRectF(-5e8, -5e8, 1e9, 1e9), Qt::white);
  BOOST_CHECK(result.size() == dstSize);
}

BOOST_AUTO_TEST_CASE(test_binary_dewarp_matches_grayscale_dewarp) {
  auto makePattern = [](const int w, const int h, uint32_t seed) {
    imageproc::BinaryImage img(QSize(w, h), imageproc::WHITE);
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        seed = seed * 1664525u + 1013904223u;
        const bool checker = ((x / 7 + y / 5) & 1) != 0;
        const bool speck = (seed >> 24) < 40u;
        if (checker != speck) {
          img.setPixel(x, y, imageproc::BLACK);
        }
      }
    }
    return img;
  };

  auto requireEqual = [](const imageproc::BinaryImage& a, const imageproc::BinaryImage& b) {
    BOOST_REQUIRE(a.size() == b.size());
    for (int y = 0; y < a.height(); ++y) {
      for (int x = 0; x < a.width(); ++x) {
        BOOST_REQUIRE_EQUAL(a.getPixel(x, y), b.getPixel(x, y));
      }
    }
  };

  const struct {
    QSize srcSize;
    QSize dstSize;
    QRectF domain;
    bool curved;
  } cases[] = {
      {QSize(173, 191), QSize(173, 191), QRectF(0, 0, 173, 191), true},
      {QSize(259, 257), QSize(129, 131), QRectF(0, 0, 129, 131), true},   // downscale
      {QSize(65, 67), QSize(161, 163), QRectF(0, 0, 161, 163), false},    // upscale
      {QSize(193, 97), QSize(33, 17), QRectF(-10, -5, 53, 27), true},     // strong reduction + outside border
      {QSize(31, 33), QSize(32, 33), QRectF(0, 0, 32, 33), false},        // exact word boundary
      {QSize(20, 20), QSize(4, 4), QRectF(-5e8, -5e8, 1e9, 1e9), false},  // collapsed quad
  };

  const int savedThreads = ThreadBudget::maxThreads();
  for (size_t i = 0; i < std::size(cases); ++i) {
    const auto& tc = cases[i];
    const imageproc::BinaryImage src = makePattern(tc.srcSize.width(), tc.srcSize.height(), 0xB1A41234u + int(i));
    const double sw = tc.srcSize.width();
    const double sh = tc.srcSize.height();
    const std::vector<QPointF> top
        = tc.curved ? std::vector<QPointF>{{0, 8}, {sw * 0.5, 0}, {sw, 6}} : std::vector<QPointF>{{0, 0}, {sw, 0}};
    const std::vector<QPointF> bottom = tc.curved ? std::vector<QPointF>{{0, sh - 6}, {sw * 0.5, sh}, {sw, sh - 9}}
                                                  : std::vector<QPointF>{{0, sh}, {sw, sh}};
    const CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);

    for (const imageproc::BWColor bg : {imageproc::BLACK, imageproc::WHITE}) {
      const QColor qbg = (bg == imageproc::BLACK) ? Qt::black : Qt::white;
      const imageproc::BinaryImage ref(RasterDewarper::dewarp(src.toQImage(), tc.dstSize, dewarper, tc.domain, qbg));

      ThreadBudget::setMaxThreads(1);
      const imageproc::BinaryImage out1 = RasterDewarper::dewarp(src, tc.dstSize, dewarper, tc.domain, bg);
      ThreadBudget::setMaxThreads(4);
      const imageproc::BinaryImage out4 = RasterDewarper::dewarp(src, tc.dstSize, dewarper, tc.domain, bg);
      ThreadBudget::setMaxThreads(savedThreads);

      requireEqual(ref, out1);
      requireEqual(ref, out4);
    }
  }
  ThreadBudget::setMaxThreads(savedThreads);
}

BOOST_AUTO_TEST_CASE(test_model_domain_returns_empty_for_non_positive_or_nan_arc_length) {
  DistortionModel model;
  model.setTopCurve(Curve(std::vector<QPointF>{{0, 0}, {1500, 0}}));
  model.setBottomCurve(Curve(std::vector<QPointF>{{0, 1500}, {1500, 1500}}));
  BOOST_REQUIRE(model.isValid());

  const std::vector<QPointF> top{{0, 0}, {1500, 0}};
  const std::vector<QPointF> bottom{{0, 1500}, {1500, 1500}};
  CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);
  BOOST_REQUIRE(!model.modelDomain(dewarper, QTransform(), QRectF(0, 0, 1500, 1500)).isEmpty());

  for (const double badArcLen : {0.0, -1.0, kNaN, std::numeric_limits<double>::infinity()}) {
    CylindricalSurfaceDewarperTestAccess::setDirectrixArcLength(dewarper, badArcLen);
    BOOST_TEST(model.modelDomain(dewarper, QTransform(), QRectF(0, 0, 1500, 1500)).isEmpty());
  }
}

BOOST_AUTO_TEST_CASE(test_distortion_model_rejects_crossing_or_touching_curves) {
  // Valid corners, but top and bottom curves cross each other in the middle.
  {
    DistortionModel crossing;
    crossing.setTopCurve(Curve(std::vector<QPointF>{{0, 0}, {50, 90}, {100, 0}}));
    crossing.setBottomCurve(Curve(std::vector<QPointF>{{0, 100}, {50, 10}, {100, 100}}));
    BOOST_TEST(!crossing.isValid());
  }

  // Curves touch at a single interior point without crossing.
  {
    DistortionModel touching;
    touching.setTopCurve(Curve(std::vector<QPointF>{{0, 0}, {50, 50}, {100, 0}}));
    touching.setBottomCurve(Curve(std::vector<QPointF>{{0, 100}, {50, 50}, {100, 100}}));
    BOOST_TEST(!touching.isValid());
  }

  // Small unit-scale model should still be accepted by scale-normalized corner checks.
  {
    DistortionModel unitScale;
    unitScale.setTopCurve(Curve(std::vector<QPointF>{{0.0, 0.0}, {1.0, 0.0}}));
    unitScale.setBottomCurve(Curve(std::vector<QPointF>{{0.0, 1.0}, {1.0, 1.0}}));
    BOOST_TEST(unitScale.isValid());
  }

  // Collinear corners should be rejected regardless of coordinate magnitude.
  {
    DistortionModel collinear;
    collinear.setTopCurve(Curve(std::vector<QPointF>{{0, 0}, {1000, 0}}));
    collinear.setBottomCurve(Curve(std::vector<QPointF>{{1000, 0}, {2000, 0}}));
    BOOST_TEST(!collinear.isValid());
  }
}

BOOST_AUTO_TEST_CASE(test_avg_unit_vector_and_mid_line_handle_degenerate_vectors) {
  const auto checkUnitFinite = [](const Vec2f& v) {
    BOOST_TEST(std::isfinite(v[0]));
    BOOST_TEST(std::isfinite(v[1]));
    BOOST_TEST(std::sqrt(v.squaredNorm()) == 1.0f, boost::test_tools::tolerance(1e-5f));
  };

  // Both zero vectors.
  checkUnitFinite(calcAvgUnitVector({QLineF(0, 0, 0, 0), QLineF(5, 5, 5, 5)}));
  // One zero vector.
  checkUnitFinite(calcAvgUnitVector({QLineF(0, 0, 0, 0), QLineF(0, 0, 3, 4)}));
  checkUnitFinite(calcAvgUnitVector({QLineF(0, 0, 3, 4), QLineF(0, 0, 0, 0)}));
  // Opposing vectors.
  checkUnitFinite(calcAvgUnitVector({QLineF(0, 0, 1, 0), QLineF(0, 0, -1, 0)}));

  // calcMidLine with opposing intersecting lines and degenerate zero-length lines.
  const QLineF opposingMid = TextLineTracerTestAccess::calcMidLine(QLineF(0, 0, 10, 0), QLineF(10, 0, 0, 0));
  BOOST_TEST(std::isfinite(opposingMid.p1().x()));
  BOOST_TEST(std::isfinite(opposingMid.p2().x()));
  BOOST_TEST(opposingMid.length() > 0.5);

  const QLineF zeroMid = TextLineTracerTestAccess::calcMidLine(QLineF(0, 0, 0, 0), QLineF(1, 2, 1, 2));
  BOOST_TEST(std::isfinite(zeroMid.p2().x()));
  BOOST_TEST(std::isfinite(zeroMid.p2().y()));
  BOOST_TEST(zeroMid.length() > 0.5);
}

BOOST_AUTO_TEST_CASE(test_tracers_handle_tiny_and_null_images) {
  const std::vector<imageproc::GrayImage> tinyImages = {
      imageproc::GrayImage(),
      imageproc::GrayImage(uniformGray(QSize(1, 1), 128)),
      imageproc::GrayImage(uniformGray(QSize(2, 1), 128)),
      imageproc::GrayImage(uniformGray(QSize(1, 2), 128)),
      imageproc::GrayImage(uniformGray(QSize(2000, 2), 128)),
  };

  for (const imageproc::GrayImage& img : tinyImages) {
    DistortionModelBuilder builder(Vec2d(0, 1));
    const QRect rect = img.isNull() ? QRect() : img.rect();
    const std::optional<DistortionModel> autoModel
        = TextLineTracer::trace(img, Dpi(200, 200), rect, builder, NoCancelStatus());
    BOOST_TEST((!autoModel.has_value() || !autoModel->isValid()));
    BOOST_TEST(!TextLineTracer::traceTrapezoid(img, Dpi(200, 200), rect).isValid());
    BOOST_TEST(TextLineTracer::tracedLines(img, Dpi(200, 200), rect).empty());

    DistortionModelBuilder edgeBuilder(Vec2d(0, 1));
    TopBottomEdgeTracer::trace(img, {QLineF(0, 0, 0, 10), QLineF(10, 0, 10, 10)}, edgeBuilder, NoCancelStatus());
    BOOST_TEST(!edgeBuilder.tryBuildModel().isValid());
  }
}

BOOST_AUTO_TEST_CASE(test_point_mapper_rejects_singular_post_transform) {
  DistortionModel model;
  model.setTopCurve(Curve(std::vector<QPointF>{{0, 0}, {1000, 0}}));
  model.setBottomCurve(Curve(std::vector<QPointF>{{0, 1000}, {1000, 1000}}));
  BOOST_REQUIRE(model.isValid());

  const QTransform singular = QTransform::fromScale(0.0, 1.0);
  BOOST_CHECK_THROW(DewarpingPointMapper(model, 2.0, QTransform(), QRect(0, 0, 1000, 1000), singular),
                    std::invalid_argument);

  QTransform rotation;
  rotation.translate(500.0, 500.0);
  rotation.rotate(15.0);
  rotation.translate(-500.0, -500.0);
  const DewarpingPointMapper mapper(model, 2.0, QTransform(), QRect(0, 0, 1000, 1000), rotation);
  const QPointF warpedIn(250.0, 350.0);
  const QPointF dewarped = mapper.mapToDewarpedSpace(warpedIn);
  const QPointF roundTripped = mapper.mapToWarpedSpace(dewarped);
  BOOST_TEST(roundTripped.x() == warpedIn.x(), boost::test_tools::tolerance(1e-6));
  BOOST_TEST(roundTripped.y() == warpedIn.y(), boost::test_tools::tolerance(1e-6));
}

BOOST_AUTO_TEST_CASE(test_curve_spline_has_loops_handles_short_splines) {
  XSpline empty;
  BOOST_TEST(!Curve::splineHasLoops(empty));

  XSpline single;
  single.appendControlPoint(QPointF(10, 20), 0);
  BOOST_TEST(!Curve::splineHasLoops(single));

  XSpline twoPoints;
  twoPoints.appendControlPoint(QPointF(0, 0), 0);
  twoPoints.appendControlPoint(QPointF(100, 0), 0);
  BOOST_TEST(!Curve::splineHasLoops(twoPoints));

  XSpline looped;
  looped.appendControlPoint(QPointF(0, 0), 0);
  looped.appendControlPoint(QPointF(100, 0), 0);
  looped.appendControlPoint(QPointF(40, 0), 0);
  looped.appendControlPoint(QPointF(120, 0), 0);
  BOOST_TEST(Curve::splineHasLoops(looped));
}

BOOST_AUTO_TEST_CASE(test_bend_like_the_text_lines_skips_crossing_top_and_bottom) {
  // Top and bottom bounds satisfy top.y < bottom.y at their respective endpoints,
  // yet cross at x = 120 inside [leftEdge=100, rightEdge=300].
  std::vector<QPointF> top{{0, 0}, {300, 50}};
  std::vector<QPointF> bottom{{100, 10}, {300, 110}};

  std::list<std::vector<QPointF>> polylines;
  for (int row = 0; row < 12; ++row) {
    const double baseY = 10.0 + row * 3.0;
    std::vector<QPointF> poly;
    for (int x = 100; x <= 300; x += 20) {
      const double dip = (x == 120) ? 10.0 : 0.0;
      poly.emplace_back(x, baseY + dip);
    }
    polylines.push_back(std::move(poly));
  }

  TextLineTracerTestAccess::bendLikeTheTextLines(polylines, top, bottom);
  BOOST_REQUIRE(top.size() >= 2u);
  BOOST_REQUIRE(bottom.size() >= 2u);
  for (const QPointF& pt : top) {
    BOOST_TEST((std::isfinite(pt.x()) && std::isfinite(pt.y())));
  }
  for (const QPointF& pt : bottom) {
    BOOST_TEST((std::isfinite(pt.x()) && std::isfinite(pt.y())));
  }
}

BOOST_AUTO_TEST_CASE(test_width_correction_boundary_and_duplicate_profile_samples) {
  const WidthCorrection correction(std::vector<double>{0.0, 0.25, 0.6, 1.0});
  BOOST_REQUIRE(!correction.isNull());
  const double nearOne = std::nextafter(1.0, 0.0);
  const double mapped = correction.map(nearOne);
  BOOST_TEST(std::isfinite(mapped));
  BOOST_TEST(mapped >= 0.0);
  BOOST_TEST(mapped <= 1.0);

  const double unmapped = correction.unmap(nearOne);
  BOOST_TEST(std::isfinite(unmapped));
  BOOST_TEST(unmapped >= 0.0);
  BOOST_TEST(unmapped <= 1.0);

  // Duplicate adjacent x positions give du == 0.0 in interpolation (must not divide by zero).
  const std::vector<WidthProfile::Sample> duplicateX = {
      {100.0, 0.7}, {300.0, 0.8}, {300.0, 0.85}, {500.0, 1.0}, {700.0, 1.2}, {900.0, 1.1},
  };
  const WidthCorrection fromProfile = WidthProfile::toCorrection(duplicateX, 0.0, 1000.0);
  BOOST_TEST(!fromProfile.isNull());
  BOOST_TEST(std::isfinite(fromProfile.map(0.3)));
}

BOOST_AUTO_TEST_CASE(test_narrow_text_block_inside_wide_content_keeps_lines) {
  QImage page = blankPage();
  for (int i = 0; i < 24; ++i) {
    drawTextLine(page, 300, 700, 320 + i * kLineStep);
  }
  // Wide non-text blocks near the left and right margins widen detectVertContentBounds(),
  // which used to cause filterShortCurves() to discard the narrower text lines.
  {
    QPainter painter(&page);
    painter.fillRect(50, 80, 70, 200, Qt::black);
    painter.fillRect(880, 1200, 70, 200, Qt::black);
  }

  const imageproc::GrayImage gray(page);
  const std::vector<std::vector<QPointF>> lines = TextLineTracer::tracedLines(gray, Dpi(200, 200), page.rect());
  BOOST_TEST(lines.size() >= 18u);
  BOOST_TEST(TextLineTracer::traceTrapezoid(gray, Dpi(200, 200), page.rect()).isValid());
}

BOOST_AUTO_TEST_CASE(test_width_correction_xml_roundtrip_and_mapping) {
  const WidthCorrection empty;
  BOOST_TEST(empty.isNull());
  BOOST_TEST(empty.map(0.4) == 0.4);
  BOOST_TEST(empty.unmap(0.4) == 0.4);

  // Invalid sample vectors construct null WidthCorrection.
  BOOST_TEST(WidthCorrection(std::vector<double>{0.0}).isNull());
  BOOST_TEST(WidthCorrection(std::vector<double>{0.0, 0.5, 0.5, 1.0}).isNull());
  BOOST_TEST(WidthCorrection(std::vector<double>{0.1, 0.5, 1.0}).isNull());

  const WidthCorrection valid(std::vector<double>{0.0, 0.2, 0.55, 0.85, 1.0});
  BOOST_REQUIRE(!valid.isNull());

  // map/unmap roundtrip inside (0, 1) and identity/NaN pass-through outside.
  for (const double x : {0.1, 0.25, 0.5, 0.75, 0.9}) {
    const double mapped = valid.map(x);
    BOOST_TEST(mapped > 0.0);
    BOOST_TEST(mapped < 1.0);
    BOOST_TEST(valid.unmap(mapped) == x, boost::test_tools::tolerance(1e-9));
  }
  for (const double passthrough : {-0.2, 0.0, 1.0, 1.5}) {
    BOOST_TEST(valid.map(passthrough) == passthrough);
    BOOST_TEST(valid.unmap(passthrough) == passthrough);
  }
  BOOST_TEST(std::isnan(valid.map(kNaN)));
  BOOST_TEST(std::isnan(valid.unmap(kNaN)));

  QDomDocument doc;
  const QDomElement el = valid.toXml(doc, "width-correction");
  BOOST_REQUIRE(!el.isNull());
  const WidthCorrection parsed(el);
  BOOST_REQUIRE(!parsed.isNull());
  BOOST_TEST(valid.matches(parsed));
  BOOST_TEST(empty.toXml(doc, "width-correction").isNull());

  QDomElement badEl = doc.createElement("width-correction");
  badEl.setAttribute("samples", "0 0.5 invalid 1");
  BOOST_TEST(WidthCorrection(badEl).isNull());
}

BOOST_AUTO_TEST_CASE(test_width_profile_measure_and_to_correction) {
  const imageproc::GrayImage blank(uniformGray(QSize(200, 200), 255));
  BOOST_TEST(WidthProfile::measure(blank, QRect(0, 0, 200, 200), 300).empty());
  BOOST_TEST(WidthProfile::measure(blank, QRect(), 300).empty());

  // 300-DPI synthetic page with vertical dark stems narrower on the left (3 px) than on the right (7 px).
  QImage page(900, 600, QImage::Format_Grayscale8);
  page.fill(Qt::white);
  {
    QPainter painter(&page);
    for (int row = 0; row < 18; ++row) {
      const int y = 40 + row * 28;
      for (int x = 40; x < 840; x += 18) {
        const int stemW = (x < 320) ? 3 : 7;
        painter.fillRect(x, y, stemW, 14, Qt::black);
        painter.fillRect(x, y + 10, 10, 4, Qt::black);
      }
    }
  }

  const std::vector<WidthProfile::Sample> samples
      = WidthProfile::measure(imageproc::GrayImage(page), QRect(20, 20, 860, 560), 300);
  BOOST_REQUIRE_EQUAL(samples.size(), 20u);
  BOOST_TEST(samples.front().x == 60.5);
  BOOST_TEST(samples.back().x == 820.5);
  BOOST_CHECK_CLOSE(samples.front().scale, 0.60141048907675, 0.00001);
  BOOST_CHECK_CLOSE(samples.back().scale, 1.0002067492132, 0.00001);
  BOOST_TEST(samples.front().scale < samples.back().scale);

  const WidthCorrection corr = WidthProfile::toCorrection(samples, 20.0, 860.0);
  BOOST_TEST(!corr.isNull());

  // Flat scales and invalid modelWidth yield null corrections.
  std::vector<WidthProfile::Sample> flat;
  for (int i = 0; i < 6; ++i) {
    flat.push_back({100.0 + i * 150.0, 1.0});
  }
  BOOST_TEST(WidthProfile::toCorrection(flat, 0.0, 1000.0).isNull());
  BOOST_TEST(WidthProfile::toCorrection(samples, 0.0, 0.0).isNull());
}

BOOST_AUTO_TEST_CASE(test_top_bottom_edge_tracer_traces_page_borders) {
  QImage page(400, 600, QImage::Format_Grayscale8);
  page.fill(Qt::white);
  {
    QPainter painter(&page);
    painter.fillRect(0, 0, 400, 80, Qt::black);
    painter.fillRect(0, 520, 400, 80, Qt::black);
  }

  DistortionModelBuilder builder(Vec2d(0, 1));
  const std::pair<QLineF, QLineF> bounds(QLineF(40, 0, 40, 600), QLineF(360, 0, 360, 600));
  builder.setVerticalBounds(bounds.first, bounds.second);
  TopBottomEdgeTracer::trace(imageproc::GrayImage(page), bounds, builder, NoCancelStatus());
  const DistortionModel model = builder.tryBuildModel();
  BOOST_REQUIRE(model.isValid());
  BOOST_TEST(std::fabs(model.topCurve().polyline().front().y() - 80.0) < 15.0);
  BOOST_TEST(std::fabs(model.bottomCurve().polyline().front().y() - 520.0) < 15.0);

  struct StubDebugImages final : public DebugImages {
    int count = 0;
    bool allValid = true;
    void add(const QImage& image, const QString&, const std::function<QWidget*(const QImage&)>&) override {
      ++count;
      allValid = allValid && !image.isNull();
    }
    void add(const imageproc::BinaryImage& image,
             const QString&,
             const std::function<QWidget*(const QImage&)>&) override {
      ++count;
      allValid = allValid && !image.isNull();
    }
    bool empty() const override { return count == 0; }
    AutoRemovingFile retrieveNext(QString*, std::function<QWidget*(const QImage&)>*) override { return {}; }
  };

  StubDebugImages dbg;
  DistortionModelBuilder dbgBuilder(Vec2d(0, 1));
  dbgBuilder.setVerticalBounds(bounds.first, bounds.second);
  TopBottomEdgeTracer::trace(imageproc::GrayImage(page), bounds, dbgBuilder, NoCancelStatus(), &dbg);
  const DistortionModel dbgModel = dbgBuilder.tryBuildModel();
  BOOST_REQUIRE(dbgModel.isValid());
  BOOST_TEST(dbgModel.matches(model));
  BOOST_TEST(dbg.count > 0);
  BOOST_TEST(dbg.allValid);
}

BOOST_AUTO_TEST_CASE(test_curve_and_distortion_model_xml_roundtrip) {
  DistortionModel model;
  model.setTopCurve(Curve(std::vector<QPointF>{{100, 120}, {500, 100}, {900, 120}}));
  model.setBottomCurve(Curve(std::vector<QPointF>{{100, 1300}, {500, 1320}, {900, 1300}}));
  model.setWidthCorrection(WidthCorrection(std::vector<double>{0.0, 0.22, 0.5, 0.78, 1.0}));
  BOOST_REQUIRE(model.isValid());

  QDomDocument doc;
  const QDomElement el = model.toXml(doc, "distortion-model");
  BOOST_REQUIRE(!el.isNull());

  const DistortionModel reloaded(el);
  BOOST_REQUIRE(reloaded.isValid());
  BOOST_TEST(model.matches(reloaded));

  const Curve topReloaded(el.namedItem("top-curve").toElement());
  BOOST_TEST(topReloaded.isValid());
  BOOST_TEST(model.topCurve().matches(topReloaded));

  BOOST_TEST(DistortionModel().toXml(doc, "distortion-model").isNull());
}

BOOST_AUTO_TEST_CASE(test_grid_utils_bilinear_and_overlay) {
  Grid<float> emptyGrid;
  BOOST_TEST(visualizeGridOverlay(emptyGrid, [](float v) { return v; }).isNull());

  Grid<float> grid(3, 2, 0);
  grid.initInterior(0.0f);
  const auto setCell = [&](const int x, const int y, const float value) { grid.data()[y * grid.stride() + x] = value; };
  setCell(0, 0, 1.0f);
  setCell(1, 0, 3.0f);
  setCell(0, 1, 5.0f);
  setCell(1, 1, 7.0f);
  setCell(2, 0, -4.0f);

  const auto id = [](float v) { return v; };
  BOOST_TEST(sampleGridBilinear(grid, id, Vec2f(0.5f, 0.5f), -99.0f) == 4.0f, boost::test_tools::tolerance(1e-5f));
  BOOST_TEST(sampleGridBilinear(grid, id, Vec2f(-0.1f, 0.5f), -99.0f) == -99.0f);
  BOOST_TEST(sampleGridBilinear(grid, id, Vec2f(0.5f, -0.1f), -99.0f) == -99.0f);
  BOOST_TEST(sampleGridBilinear(grid, id, Vec2f(2.0f, 0.5f), -99.0f) == -99.0f);
  BOOST_TEST(sampleGridBilinear(grid, id, Vec2f(0.5f, 1.0f), -99.0f) == -99.0f);

  const QImage signedImg = visualizeGridOverlay(grid, id, nullptr, true);
  BOOST_REQUIRE(signedImg.size() == QSize(3, 2));
  const QRgb posPx = signedImg.pixel(1, 1);
  const QRgb negPx = signedImg.pixel(2, 0);
  BOOST_TEST(qRed(posPx) == 255);
  BOOST_TEST(qBlue(posPx) < 255);
  BOOST_TEST(qBlue(negPx) > qRed(negPx));

  const QImage unsignedImg = visualizeGridOverlay(grid, id, nullptr, false);
  const QRgb negUnsignedPx = unsignedImg.pixel(2, 0);
  BOOST_TEST(qRed(negUnsignedPx) > qBlue(negUnsignedPx));

  QImage bg(3, 2, QImage::Format_Grayscale8);
  bg.fill(128);
  const QImage withBg = visualizeGridOverlay(grid, id, &bg, true);
  BOOST_REQUIRE(withBg.size() == QSize(3, 2));
}

BOOST_AUTO_TEST_CASE(test_towards_line_tracer_rejects_initial_pos_outside_rect) {
  const imageproc::SEDM sedm(imageproc::BinaryImage(QSize(32, 32), imageproc::WHITE));
  Grid<float> pm(32, 32, 0);
  pm.initInterior(1.0f);
  const QLineF targetLine(16, 0, 16, 32);

  for (const QPoint& outOfBounds : {QPoint(-1, 10), QPoint(10, -1), QPoint(32, 10), QPoint(10, 32), QPoint(100, 100)}) {
    TowardsLineTracer tracer(&sedm, &pm, targetLine, outOfBounds);
    BOOST_CHECK(tracer.trace(5.0f) == nullptr);
    BOOST_CHECK(tracer.trace(5.0f) == nullptr);
  }
}

BOOST_AUTO_TEST_CASE(test_dewarp_grayscale8_matches_indexed_grayscale) {
  QImage gray8(64, 48, QImage::Format_Grayscale8);
  for (int y = 0; y < gray8.height(); ++y) {
    uint8_t* line = gray8.scanLine(y);
    for (int x = 0; x < gray8.width(); ++x) {
      line[x] = static_cast<uint8_t>((x * 7 + y * 13) & 0xff);
    }
  }
  const QImage indexed = imageproc::GrayImage(gray8).toQImage();

  const std::vector<QPointF> top{{0, 0}, {32, 2}, {64, 0}};
  const std::vector<QPointF> bottom{{0, 48}, {32, 46}, {64, 48}};
  const CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);
  const QSize dstSize(64, 48);
  const QRectF modelDomain(0, 0, 64, 48);
  const QColor bgColor(Qt::white);

  const QImage outGray8 = RasterDewarper::dewarp(gray8, dstSize, dewarper, modelDomain, bgColor);
  const QImage outIndexed = RasterDewarper::dewarp(indexed, dstSize, dewarper, modelDomain, bgColor);

  BOOST_REQUIRE(outGray8.size() == dstSize);
  BOOST_CHECK(outGray8.format() == QImage::Format_Indexed8);
  BOOST_TEST(outGray8.isGrayscale());
  BOOST_CHECK(outGray8 == outIndexed);
}

BOOST_AUTO_TEST_CASE(test_raster_dewarper_matches_across_thread_counts) {
  const QSize size(193, 127);
  QImage gray(size, QImage::Format_Grayscale8);
  QImage rgb(size, QImage::Format_RGB32);
  QImage argb(size, QImage::Format_ARGB32);
  for (int y = 0; y < size.height(); ++y) {
    auto* gLine = gray.scanLine(y);
    auto* rLine = reinterpret_cast<QRgb*>(rgb.scanLine(y));
    auto* aLine = reinterpret_cast<QRgb*>(argb.scanLine(y));
    for (int x = 0; x < size.width(); ++x) {
      const int g = (x * 7 + y * 13 + (x ^ y) * 5) & 0xff;
      gLine[x] = static_cast<uint8_t>(g);
      rLine[x] = qRgb(g, (x * 11) & 0xff, (y * 17) & 0xff);
      aLine[x] = qRgba(g, (x * 11) & 0xff, (y * 17) & 0xff, ((x + y) * 9) & 0xff);
    }
  }

  const std::vector<QPointF> top{{4, 6}, {96, 18}, {188, 4}};
  const std::vector<QPointF> bottom{{2, 118}, {96, 108}, {190, 120}};
  const CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);
  const QRectF modelDomain(0, 0, size.width(), size.height());
  const QColor bg(240, 235, 220, 200);
  const int savedThreads = ThreadBudget::maxThreads();
  const int multiThreads = std::min(4, ThreadBudget::availableThreads());

  for (const QImage& src : {gray, rgb, argb}) {
    ThreadBudget::setMaxThreads(1);
    const QImage single = RasterDewarper::dewarp(src, size, dewarper, modelDomain, bg);
    ThreadBudget::setMaxThreads(multiThreads);
    const QImage multi = RasterDewarper::dewarp(src, size, dewarper, modelDomain, bg);
    ThreadBudget::setMaxThreads(savedThreads);
    BOOST_REQUIRE(single.size() == size);
    BOOST_CHECK(single == multi);
  }
}

BOOST_AUTO_TEST_CASE(test_raster_dewarper_merged_indexed_and_mono_formats) {
  const QSize size(8, 6);
  const QSize dstSize(12, 9);
  const std::vector<QPointF> top{{0, 0}, {8, 0}};
  const std::vector<QPointF> bottom{{0, 6}, {8, 6}};
  const CylindricalSurfaceDewarper dewarper(top, bottom, 2.0);
  const QRectF modelDomain(0, 0, 8, 6);
  const QColor bg(12, 80, 200, 128);
  const int grayBg = qGray(bg.rgb());

  auto makeIndexed = [&](const QImage::Format fmt, const QList<QRgb>& table) {
    QImage img(size, fmt);
    img.setColorTable(table);
    img.fill(0);
    img.setPixel(1, 1, 1);
    return img;
  };

  const QImage indexedNonStdGray = makeIndexed(QImage::Format_Indexed8, {qRgb(240, 240, 240), qRgb(40, 40, 40)});
  BOOST_REQUIRE(indexedNonStdGray.allGray() && !indexedNonStdGray.isGrayscale());
  const QImage indexedColor = makeIndexed(QImage::Format_Indexed8, {qRgb(255, 0, 0), qRgb(0, 0, 255)});
  const QImage indexedAlpha = makeIndexed(QImage::Format_Indexed8, {qRgba(255, 0, 0, 128), qRgba(0, 0, 255, 255)});
  const QImage monoGray = makeIndexed(QImage::Format_Mono, {qRgb(255, 255, 255), qRgb(0, 0, 0)});
  const QImage monoLsbGray = makeIndexed(QImage::Format_MonoLSB, {qRgb(255, 255, 255), qRgb(0, 0, 0)});
  const QImage monoColor = makeIndexed(QImage::Format_Mono, {qRgb(255, 0, 0), qRgb(0, 128, 0)});
  const QImage monoLsbAlpha = makeIndexed(QImage::Format_MonoLSB, {qRgba(255, 0, 0, 100), qRgba(0, 128, 0, 255)});

  const struct {
    QImage src;
    QImage::Format expectedFmt;
    QRgb expectedBg;
    const char* label;
  } cases[] = {
      {indexedNonStdGray, QImage::Format_Indexed8, qRgb(grayBg, grayBg, grayBg), "Indexed8 non-std gray"},
      {indexedColor, QImage::Format_RGB32, bg.rgb(), "Indexed8 color"},
      {indexedAlpha, QImage::Format_ARGB32, bg.rgba(), "Indexed8 color+alpha"},
      {monoGray, QImage::Format_Indexed8, qRgb(grayBg, grayBg, grayBg), "Mono gray"},
      {monoLsbGray, QImage::Format_Indexed8, qRgb(grayBg, grayBg, grayBg), "MonoLSB gray"},
      {monoColor, QImage::Format_RGB32, bg.rgb(), "Mono color"},
      {monoLsbAlpha, QImage::Format_ARGB32, bg.rgba(), "MonoLSB color+alpha"},
  };

  for (const auto& tc : cases) {
    BOOST_TEST_INFO_SCOPE(tc.label);
    const QImage bgImg = RasterDewarper::makeBackgroundImage(tc.src, dstSize, bg);
    const QImage dewarped = RasterDewarper::dewarp(tc.src, dstSize, dewarper, modelDomain, bg);
    BOOST_CHECK_EQUAL(bgImg.format(), tc.expectedFmt);
    BOOST_CHECK_EQUAL(dewarped.format(), tc.expectedFmt);
    BOOST_CHECK(bgImg.size() == dstSize);
    BOOST_CHECK(dewarped.size() == dstSize);
    BOOST_CHECK_EQUAL(bgImg.pixel(0, 0), tc.expectedBg);
    if (tc.expectedFmt == QImage::Format_Indexed8) {
      BOOST_CHECK(bgImg.isGrayscale());
      BOOST_CHECK(dewarped.isGrayscale());
      BOOST_CHECK(bgImg.colorTable() == dewarped.colorTable());
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace dewarping
