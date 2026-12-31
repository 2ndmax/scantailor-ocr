// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BinaryThreshold.h>
#include <Constants.h>
#include <DebugImages.h>
#include <DefaultParams.h>
#include <Dpi.h>
#include <GrayImage.h>
#include <Grayscale.h>
#include <ImageId.h>
#include <ImageTransformation.h>
#include <filters/page_split/PageLayout.h>
#include <filters/page_split/PageLayoutEstimator.h>
#include <filters/page_split/Settings.h>
#include <filters/page_split/SpineLineFinder.h>
#include <filters/page_split/SplitDetectionMethod.h>
#include <filters/page_split/Utils.h>

#include <QDomDocument>
#include <QImage>
#include <QLineF>
#include <QPainter>
#include <QPolygonF>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <vector>

namespace Tests {
using namespace page_split;

namespace {
// A white page with a dark vertical line at x, the way the spine looks at 100 dpi.
imageproc::GrayImage pageWithLine(const int width, const int height, const int x) {
  imageproc::GrayImage image(QSize(width, height));
  image.fill(230);
  for (int y = 0; y < height; ++y) {
    uint8_t* row = image.data() + y * image.stride();
    row[x] = 80;
    row[x + 1] = 80;
  }
  return image;
}

imageproc::GrayImage pageWithTiltedLine(const int width,
                                        const int height,
                                        const double centerX,
                                        const double tiltDegrees,
                                        const uint8_t paper = 230,
                                        const uint8_t lineGray = 80,
                                        const int topDarkRows = 0,
                                        const int bottomDarkRows = 0,
                                        const uint8_t bgGray = 25) {
  imageproc::GrayImage image(QSize(width, height));
  const double halfH = 0.5 * (height - 1);
  const double dx = std::tan(tiltDegrees * constants::DEG2RAD) * halfH;
  for (int y = 0; y < height; ++y) {
    uint8_t* row = image.data() + y * image.stride();
    if (y < topDarkRows || y >= height - bottomDarkRows) {
      std::fill_n(row, width, bgGray);
      continue;
    }
    std::fill_n(row, width, paper);
    const int x = std::clamp(static_cast<int>(std::lround(centerX + (y - halfH) / halfH * dx)), 0, width - 1);
    row[x] = lineGray;
    if (x + 1 < width) {
      row[x + 1] = lineGray;
    }
  }
  return image;
}

class RecordingDebugImages : public DebugImages {
 public:
  struct Entry {
    QImage image;
    QString label;
  };

  void add(const QImage& image,
           const QString& label,
           const std::function<QWidget*(const QImage&)>& = std::function<QWidget*(const QImage&)>()) override {
    entries.push_back({image, label});
  }

  void add(const imageproc::BinaryImage&,
           const QString&,
           const std::function<QWidget*(const QImage&)>& = std::function<QWidget*(const QImage&)>()) override {}

  bool empty() const override { return entries.empty(); }

  AutoRemovingFile retrieveNext(QString* = nullptr, std::function<QWidget*(const QImage&)>* = nullptr) override {
    return AutoRemovingFile();
  }

  std::vector<Entry> entries;
};

/**
 * A spread at 300 dpi without a folding line: two blocks of "words" with ragged edges, the left
 * one from x = 300 to 1300, the right one from 1700 to 2700, so the whitespace is around 1500.
 * \p xScale stretches it horizontally, for unequal DPI.
 */
QImage spreadWithWhitespace(const double xScale = 1.0) {
  QImage image(static_cast<int>(3000 * xScale), 2000, QImage::Format_RGB32);
  image.fill(Qt::white);
  QPainter painter(&image);
  painter.setPen(Qt::NoPen);
  painter.setBrush(Qt::black);
  int row = 0;
  for (int y = 300; y < 1700; y += 50, ++row) {
    const int ragged = (row * 37) % 60;
    for (const int blockLeft : {300, 1700}) {
      for (int x = blockLeft + ragged; x + 100 <= blockLeft + 1000; x += 130) {
        painter.drawRect(QRectF(x * xScale, y, 100 * xScale, 25));
      }
    }
  }
  painter.end();
  const int dpm = static_cast<int>(std::lround(300 / 0.0254));
  QImage gray = imageproc::toGrayscale(image);
  gray.setDotsPerMeterX(static_cast<int>(std::lround(dpm * xScale)));
  gray.setDotsPerMeterY(dpm);
  return gray;
}

double splitX(const PageLayout& layout) {
  return layout.inscribedCutterLine(0).center().x();
}
}  // namespace

BOOST_AUTO_TEST_SUITE(SplitDetectionTestSuite)

BOOST_AUTO_TEST_CASE(layout_type_without_parameters_requires_detection) {
  Settings settings;
  const ImageId id("split.tif");
  Settings::UpdateAction update;
  update.setLayoutType(TWO_PAGES);
  settings.updatePage(id, update);
  const auto record = settings.getPageRecord(id);
  BOOST_REQUIRE(!record.params());
  const QSize size(600, 400);
  const ImageTransformation xform(QRectF(QPointF(), size), Dpi(300, 300));
  const Dependencies deps(size, xform.preRotation(), xform.origPreCropArea(), record.combinedLayoutType());
  const auto stored = page_split::Utils::resolveStoredLayout(record, deps, xform);
  BOOST_CHECK(!stored.layout);
  BOOST_CHECK(!stored.updateLayoutType);
}

BOOST_AUTO_TEST_CASE(test_split_update_conflicts_and_explicit_clears) {
  Settings settings;
  const ImageId id("split.tif");
  settings.setLayoutTypeForAllPages(TWO_PAGES);
  Settings::UpdateAction cut;
  cut.setParams(Params(PageLayout(QRectF(0, 0, 200, 300)), Dependencies(), MODE_MANUAL));
  bool conflict = false;
  BOOST_CHECK(settings.conditionalUpdate(id, cut, &conflict).isNull());
  BOOST_CHECK(conflict);
  BOOST_CHECK(settings.getPageRecord(id).isNull());

  cut.setLayoutType(SINGLE_PAGE_UNCUT);
  const auto saved = settings.conditionalUpdate(id, cut, &conflict);
  BOOST_CHECK(!conflict);
  BOOST_REQUIRE(saved.params());
  BOOST_CHECK(saved.combinedLayoutType() == SINGLE_PAGE_UNCUT);

  Settings::UpdateAction inherit;
  inherit.clearLayoutType();
  // A conditional update rejects the entire edit, even without a conflict pointer.
  BOOST_CHECK(settings.conditionalUpdate(id, inherit).params());
  BOOST_CHECK(settings.getPageRecord(id).combinedLayoutType() == SINGLE_PAGE_UNCUT);
  // An unconditional update accepts the new layout and drops incompatible parameters.
  settings.updatePage(id, inherit);
  BOOST_CHECK(settings.getPageRecord(id).isNull());
  BOOST_CHECK(settings.getPageRecord(id).combinedLayoutType() == TWO_PAGES);

  cut.clearParams();
  settings.updatePage(id, cut);
  const auto layoutOnly = settings.getPageRecord(id);
  BOOST_CHECK(!layoutOnly.params());
  BOOST_CHECK(layoutOnly.combinedLayoutType() == SINGLE_PAGE_UNCUT);
}

BOOST_AUTO_TEST_CASE(detection_method_strings) {
  BOOST_CHECK(splitDetectionMethodFromString(splitDetectionMethodToString(EDGES_DETECTION)) == EDGES_DETECTION);
  BOOST_CHECK(splitDetectionMethodFromString(splitDetectionMethodToString(SPINE_LINE_DETECTION))
              == SPINE_LINE_DETECTION);
  BOOST_CHECK(splitDetectionMethodFromString("unknown") == EDGES_DETECTION);
}

BOOST_AUTO_TEST_CASE(default_detection_method_roundtrip_xml) {
  DefaultParams::PageSplitParams original;
  BOOST_CHECK(original.detectionMethod == SPINE_LINE_DETECTION);
  original.detectionMethod = EDGES_DETECTION;

  QDomDocument doc;
  const QDomElement el = original.toXml(doc, "page-split-params");
  doc.appendChild(el);
  BOOST_CHECK(el.attribute("detectionMethod") == "edges");

  const DefaultParams::PageSplitParams restored(doc.documentElement());
  BOOST_CHECK(restored.detectionMethod == EDGES_DETECTION);
}

BOOST_AUTO_TEST_CASE(default_detection_method_missing_in_old_profiles) {
  QDomDocument doc;
  QDomElement el = doc.createElement("page-split-params");
  el.setAttribute("layoutType", "two-pages");
  doc.appendChild(el);

  const DefaultParams::PageSplitParams restored(doc.documentElement());
  BOOST_CHECK(restored.detectionMethod == SPINE_LINE_DETECTION);
}

BOOST_AUTO_TEST_CASE(page_without_method_keeps_edges) {
  // Pages of projects from before the detection methods have none.
  Settings settings;
  const ImageId imageId("/scan.png");
  BOOST_CHECK(!settings.isDetectionMethodSet(imageId));
  BOOST_CHECK(settings.detectionMethod(imageId) == EDGES_DETECTION);

  settings.setDetectionMethod(imageId, SPINE_LINE_DETECTION);
  BOOST_CHECK(settings.isDetectionMethodSet(imageId));
  BOOST_CHECK(settings.detectionMethod(imageId) == SPINE_LINE_DETECTION);

  settings.clear();
  BOOST_CHECK(!settings.isDetectionMethodSet(imageId));
}

BOOST_AUTO_TEST_CASE(spine_line_is_found_upright) {
  const imageproc::GrayImage image = pageWithLine(400, 300, 190);
  double score = 0.0;
  const QLineF spine
      = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 300), nullptr, nullptr, &score);
  BOOST_REQUIRE(!spine.isNull());
  BOOST_CHECK(score >= SpineLineFinder::MIN_SCORE);
  // A column counts the darkest of 3 pixels, so the columns next to the line score the same,
  // and of these the one closest to the center wins.
  BOOST_CHECK(std::fabs(spine.center().x() - 190.5) <= 2.0);
  // Several tilts score the same on a clean line; the upright one wins.
  BOOST_CHECK(std::fabs(spine.p1().x() - spine.p2().x()) < 1e-6);
}

BOOST_AUTO_TEST_CASE(no_spine_on_a_blank_page) {
  imageproc::GrayImage image(QSize(400, 300));
  image.fill(230);
  double score = 1.0;
  const QLineF spine
      = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 300), nullptr, nullptr, &score);
  BOOST_CHECK(spine.isNull());
  BOOST_CHECK(score < SpineLineFinder::MIN_SCORE);
}

BOOST_AUTO_TEST_CASE(spine_line_tilted_positive_and_negative_and_shifted_positions) {
  const double halfH = 0.5 * (300 - 1);

  {
    const double tiltDeg = 1.5;
    const double expectedDx = std::tan(tiltDeg * constants::DEG2RAD) * halfH;
    const imageproc::GrayImage image = pageWithTiltedLine(400, 300, 185.0, tiltDeg);
    std::vector<double> profile;
    double score = 0.0;
    const QLineF spine
        = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 300), nullptr, &profile, &score);
    BOOST_REQUIRE(!spine.isNull());
    BOOST_CHECK(score >= 0.9);
    BOOST_CHECK(std::fabs(spine.center().x() - 185.5) <= 2.0);
    BOOST_CHECK(spine.p2().x() > spine.p1().x());
    BOOST_CHECK(std::fabs((spine.p2().x() - spine.p1().x()) - 2.0 * expectedDx) <= 4.0);
    BOOST_REQUIRE_EQUAL(profile.size(), 400u);
    for (int x = 0; x < 160; ++x) {
      BOOST_CHECK_EQUAL(profile[x], 0.0);
    }
    for (int x = 241; x < 400; ++x) {
      BOOST_CHECK_EQUAL(profile[x], 0.0);
    }
    const double maxProfile = *std::max_element(profile.begin(), profile.end());
    BOOST_CHECK(std::fabs(maxProfile - score) < 1e-9);
  }

  {
    const double tiltDeg = -1.25;
    const double expectedDx = std::tan(tiltDeg * constants::DEG2RAD) * halfH;
    const imageproc::GrayImage image = pageWithTiltedLine(400, 300, 218.0, tiltDeg);
    double score = 0.0;
    const QLineF spine
        = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 300), nullptr, nullptr, &score);
    BOOST_REQUIRE(!spine.isNull());
    BOOST_CHECK(score >= 0.9);
    BOOST_CHECK(std::fabs(spine.center().x() - 218.5) <= 2.0);
    BOOST_CHECK(spine.p2().x() < spine.p1().x());
    BOOST_CHECK(std::fabs((spine.p2().x() - spine.p1().x()) - 2.0 * expectedDx) <= 4.0);
  }
}

BOOST_AUTO_TEST_CASE(spine_line_tie_breaking_prefers_closer_to_center_and_smaller_tilt) {
  // Subcase A: two identical vertical lines; 210 is closer to center 200 than 182.
  {
    imageproc::GrayImage image(QSize(400, 300));
    image.fill(230);
    for (int y = 0; y < 300; ++y) {
      uint8_t* row = image.data() + y * image.stride();
      row[182] = 80;
      row[183] = 80;
      row[210] = 80;
      row[211] = 80;
    }
    double score = 0.0;
    const QLineF spine
        = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 300), nullptr, nullptr, &score);
    BOOST_REQUIRE(!spine.isNull());
    BOOST_CHECK(std::fabs(score - 1.0) < 1e-9);
    BOOST_CHECK(std::fabs(spine.center().x() - 210.0) <= 2.0);
    BOOST_CHECK(std::fabs(spine.p1().x() - spine.p2().x()) < 1e-6);
  }

  // Subcase B: symmetric 1-px lines at x=190 and x=210 (columns 191 and 209 are equidistant from 200).
  // Strict '<' keeps the earlier (left, 191) column and tilt 0.
  {
    imageproc::GrayImage image(QSize(400, 300));
    image.fill(230);
    for (int y = 0; y < 300; ++y) {
      uint8_t* row = image.data() + y * image.stride();
      row[190] = 80;
      row[210] = 80;
    }
    double score = 0.0;
    const QLineF spine
        = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 300), nullptr, nullptr, &score);
    BOOST_REQUIRE(!spine.isNull());
    BOOST_CHECK(std::fabs(score - 1.0) < 1e-9);
    BOOST_CHECK(std::fabs(spine.p1().x() - 191.0) < 1e-6);
    BOOST_CHECK(std::fabs(spine.p2().x() - 191.0) < 1e-6);
  }
}

BOOST_AUTO_TEST_CASE(spine_line_ignores_dark_scanner_background) {
  const imageproc::GrayImage image = pageWithTiltedLine(400, 300, 196.0, 0.0, 220, 70, 60, 60, 20);
  double score = 0.0;
  const QLineF spine
      = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 300), nullptr, nullptr, &score);
  BOOST_REQUIRE(!spine.isNull());
  BOOST_CHECK(score >= 0.9);
  BOOST_CHECK(std::fabs(spine.center().x() - 196.5) <= 2.0);
  BOOST_CHECK(std::fabs(spine.p1().x() - spine.p2().x()) < 1e-6);

  imageproc::GrayImage allBlack(QSize(400, 300));
  allBlack.fill(0);
  score = 1.0;
  const QLineF blackSpine
      = SpineLineFinder::findSpine(allBlack, QTransform(), QRectF(0, 0, 400, 300), nullptr, nullptr, &score);
  BOOST_CHECK(blackSpine.isNull());
  BOOST_CHECK_EQUAL(score, 0.0);
}

BOOST_AUTO_TEST_CASE(spine_line_invalid_and_small_inputs_and_optional_outputs) {
  // Null image: score reset, profile untouched.
  {
    std::vector<double> profile{1.0, 2.0};
    double score = 0.75;
    const QLineF spine = SpineLineFinder::findSpine(imageproc::GrayImage(), QTransform(), QRectF(0, 0, 400, 300),
                                                    nullptr, &profile, &score);
    BOOST_CHECK(spine.isNull());
    BOOST_CHECK_EQUAL(score, 0.0);
    BOOST_CHECK_EQUAL(profile.size(), 2u);
  }

  // Empty virtualImageRect: score reset, profile untouched.
  {
    const imageproc::GrayImage image = pageWithLine(400, 300, 200);
    std::vector<double> profile{1.0, 2.0};
    double score = 0.75;
    const QLineF spine = SpineLineFinder::findSpine(image, QTransform(), QRectF(), nullptr, &profile, &score);
    BOOST_CHECK(spine.isNull());
    BOOST_CHECK_EQUAL(score, 0.0);
    BOOST_CHECK_EQUAL(profile.size(), 2u);
  }

  // Non-invertible transform: score reset, profile untouched.
  {
    const imageproc::GrayImage image = pageWithLine(400, 300, 200);
    std::vector<double> profile{1.0, 2.0};
    double score = 0.75;
    const QLineF spine = SpineLineFinder::findSpine(image, QTransform(0, 0, 0, 0, 0, 0), QRectF(0, 0, 400, 300),
                                                    nullptr, &profile, &score);
    BOOST_CHECK(spine.isNull());
    BOOST_CHECK_EQUAL(score, 0.0);
    BOOST_CHECK_EQUAL(profile.size(), 2u);
  }

  // Too narrow (31 < 32) and too short (19 < 20): score reset, profile resized to width zeros.
  for (const QSize sz : {QSize(31, 100), QSize(100, 19)}) {
    imageproc::GrayImage tiny(sz);
    tiny.fill(230);
    std::vector<double> profile{1.0};
    double score = 0.75;
    const QLineF spine
        = SpineLineFinder::findSpine(tiny, QTransform(), QRectF(QPointF(0, 0), sz), nullptr, &profile, &score);
    BOOST_CHECK(spine.isNull());
    BOOST_CHECK_EQUAL(score, 0.0);
    BOOST_REQUIRE_EQUAL(profile.size(), static_cast<size_t>(sz.width()));
    BOOST_CHECK(std::all_of(profile.begin(), profile.end(), [](double v) { return v == 0.0; }));
  }

  // Empty search window (translated far right so xLo >= xHi): score reset, profile zeroed.
  {
    const imageproc::GrayImage image = pageWithLine(400, 300, 200);
    std::vector<double> profile{1.0};
    double score = 0.75;
    const QLineF spine = SpineLineFinder::findSpine(image, QTransform().translate(1000.0, 0.0), QRectF(0, 0, 400, 300),
                                                    nullptr, &profile, &score);
    BOOST_CHECK(spine.isNull());
    BOOST_CHECK_EQUAL(score, 0.0);
    BOOST_REQUIRE_EQUAL(profile.size(), 400u);
    BOOST_CHECK(std::all_of(profile.begin(), profile.end(), [](double v) { return v == 0.0; }));
  }

  // Too few page rows (15 bright rows < 20 minimum, 85 dark rows).
  {
    imageproc::GrayImage image(QSize(400, 100));
    for (int y = 0; y < 100; ++y) {
      uint8_t* row = image.data() + y * image.stride();
      if (y < 85) {
        std::fill_n(row, 400, uint8_t(10));
      } else {
        std::fill_n(row, 400, uint8_t(230));
        row[200] = 80;
        row[201] = 80;
      }
    }
    std::vector<double> profile{1.0};
    double score = 0.75;
    const QLineF spine
        = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 100), nullptr, &profile, &score);
    BOOST_CHECK(spine.isNull());
    BOOST_CHECK_EQUAL(score, 0.0);
    BOOST_REQUIRE_EQUAL(profile.size(), 400u);
    BOOST_CHECK(std::all_of(profile.begin(), profile.end(), [](double v) { return v == 0.0; }));
  }
}

BOOST_AUTO_TEST_CASE(spine_line_transforms_extension_and_debug_output) {
  // Scaled + translated transform + debug output.
  {
    const imageproc::GrayImage image = pageWithLine(400, 300, 195);
    const QRectF virtualRect(100.0, 50.0, 1200.0, 900.0);
    const QTransform outToDs = QTransform().scale(1.0 / 3.0, 1.0 / 3.0).translate(-100.0, -50.0);
    RecordingDebugImages dbg;
    std::vector<double> profile;
    double score = 0.0;
    const QLineF spine = SpineLineFinder::findSpine(image, outToDs, virtualRect, &dbg, &profile, &score);
    BOOST_REQUIRE(!spine.isNull());
    BOOST_CHECK(std::fabs(spine.p1().y() - 50.0) < 1e-6);
    BOOST_CHECK(std::fabs(spine.p2().y() - 950.0) < 1e-6);
    BOOST_CHECK(std::fabs(spine.center().x() - (100.0 + 3.0 * 195.5)) <= 6.0);
    BOOST_REQUIRE_EQUAL(dbg.entries.size(), 1u);
    BOOST_CHECK(dbg.entries[0].label == QStringLiteral("spine_line"));
    BOOST_CHECK(dbg.entries[0].image.size() == QSize(400, 300));
  }

  // Axis-swapping transform: vertical spine in downscaled space becomes horizontal in virtual space.
  {
    const imageproc::GrayImage image = pageWithLine(400, 300, 200);
    const QRectF virtualRect(0.0, 0.0, 300.0, 400.0);
    const QTransform swapXY(0.0, 1.0, 1.0, 0.0, 0.0, 0.0);
    const QLineF spine = SpineLineFinder::findSpine(image, swapXY, virtualRect);
    BOOST_REQUIRE(!spine.isNull());
    BOOST_CHECK(std::fabs(spine.p1().y() - spine.p2().y()) < 1e-6);
    BOOST_CHECK(std::isfinite(spine.p1().x()));
    BOOST_CHECK(std::isfinite(spine.p2().x()));
    BOOST_CHECK(std::fabs(spine.p1().y() - 200.0) <= 2.0);
  }
}

BOOST_AUTO_TEST_CASE(spine_line_threshold_boundary_below_and_above_min_score) {
  auto makeWeakBandImage = [](const int band4Rows) {
    imageproc::GrayImage image(QSize(400, 300));
    image.fill(230);
    for (int y = 0; y < 240 + band4Rows; ++y) {
      uint8_t* row = image.data() + y * image.stride();
      row[198] = 80;
      row[199] = 80;
    }
    return image;
  };

  // Below threshold: 12 / 60 = 0.20 < 0.25 -> null spine, no debug image.
  {
    const imageproc::GrayImage image = makeWeakBandImage(12);
    RecordingDebugImages dbg;
    std::vector<double> profile;
    double score = 0.0;
    const QLineF spine
        = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 300), &dbg, &profile, &score);
    BOOST_CHECK(spine.isNull());
    BOOST_CHECK(std::fabs(score - 0.20) < 1e-6);
    BOOST_REQUIRE_EQUAL(profile.size(), 400u);
    BOOST_CHECK(std::fabs(profile[198] - 0.20) < 1e-6);
    BOOST_CHECK(dbg.entries.empty());
  }

  // Above threshold: 18 / 60 = 0.30 >= 0.25 -> valid spine, debug image emitted.
  {
    const imageproc::GrayImage image = makeWeakBandImage(18);
    RecordingDebugImages dbg;
    double score = 0.0;
    const QLineF spine = SpineLineFinder::findSpine(image, QTransform(), QRectF(0, 0, 400, 300), &dbg, nullptr, &score);
    BOOST_REQUIRE(!spine.isNull());
    BOOST_CHECK(std::fabs(score - 0.30) < 1e-6);
    BOOST_CHECK_EQUAL(dbg.entries.size(), 1u);
  }
}

// The whitespace split works in the coordinates of the trimmed page, like everything after
// Fix Orientation, so a trim of 400 pixels on the left moves the line by 400 pixels.
BOOST_AUTO_TEST_CASE(whitespace_split_follows_the_trim) {
  const QImage image = spreadWithWhitespace();
  ImageTransformation xform(QRectF(image.rect()), Dpi(300, 300));
  xform.setPreCropArea(QPolygonF(QRectF(400, 0, 2600, 2000)));
  const PageLayout layout = PageLayoutEstimator::estimatePageLayout(TWO_PAGES, EDGES_DETECTION, image, xform,
                                                                    imageproc::BinaryThreshold(128));
  BOOST_TEST_MESSAGE("split at " << splitX(layout));
  BOOST_CHECK(std::fabs(splitX(layout) - 1100) < 150);
  BOOST_CHECK(layout.uncutOutline().boundingRect() == xform.resultingRect());
}

// A 600 x 300 dpi scan is pre-scaled to equal DPI; the split line has to be in those coordinates.
BOOST_AUTO_TEST_CASE(whitespace_split_with_unequal_dpi) {
  const QImage image = spreadWithWhitespace(2.0);
  ImageTransformation xform(QRectF(image.rect()), Dpi(600, 300));
  xform.preScaleToEqualizeDpi();
  const PageLayout layout = PageLayoutEstimator::estimatePageLayout(TWO_PAGES, EDGES_DETECTION, image, xform,
                                                                    imageproc::BinaryThreshold(128));
  BOOST_TEST_MESSAGE("split at " << splitX(layout) << " in " << xform.resultingRect().width());
  BOOST_CHECK(std::fabs(splitX(layout) - 1500) < 150);
}

// A folding line in a trimmed spread: the layout lies within the trimmed page.
BOOST_AUTO_TEST_CASE(folding_line_split_follows_the_trim) {
  imageproc::GrayImage gray(QSize(3000, 2000));
  gray.fill(230);
  for (int y = 0; y < gray.height(); ++y) {
    std::fill_n(gray.data() + y * gray.stride() + 1700, 8, uint8_t(40));
  }
  QImage image = gray.toQImage();
  const int dpm = static_cast<int>(std::lround(300 / 0.0254));
  image.setDotsPerMeterX(dpm);
  image.setDotsPerMeterY(dpm);
  ImageTransformation xform(QRectF(image.rect()), Dpi(300, 300));
  xform.setPreCropArea(QPolygonF(QRectF(400, 0, 2600, 2000)));
  const PageLayout layout = PageLayoutEstimator::estimatePageLayout(TWO_PAGES, EDGES_DETECTION, image, xform,
                                                                    imageproc::BinaryThreshold(128));
  BOOST_TEST_MESSAGE("split at " << splitX(layout));
  BOOST_CHECK(std::fabs(splitX(layout) - 1304) < 10);
  BOOST_CHECK(layout.uncutOutline().boundingRect() == xform.resultingRect());
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
