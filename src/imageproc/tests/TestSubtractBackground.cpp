// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <GrayImage.h>
#include <SubtractBackground.h>

#include <QImage>
#include <array>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace imageproc {
namespace tests {

BOOST_AUTO_TEST_SUITE(SubtractBackgroundTestSuite)

namespace {
// A background getting brighter from left to right, with small dark "letters", away from the edges.
GrayImage makePage(const int w, const int h) {
  GrayImage image(QSize(w, h));
  for (int y = 0; y < h; ++y) {
    uint8_t* line = image.data() + y * image.stride();
    for (int x = 0; x < w; ++x) {
      const bool letter = (x % 20 >= 10) && (x % 20 < 13) && (y % 20 >= 10) && (y % 20 < 18);
      line[x] = letter ? 20 : static_cast<uint8_t>(150 + 80 * x / (w - 1));
    }
  }
  return image;
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_null_image) {
  GrayImage gray;
  subtractBackgroundInPlace(gray, 10, 1.0);
  BOOST_CHECK(gray.isNull());

  QImage image;
  subtractBackgroundColorInPlace(image, 10, 1.0);
  BOOST_CHECK(image.isNull());
}

BOOST_AUTO_TEST_CASE(test_off_leaves_image_unchanged) {
  const GrayImage original = makePage(200, 100);
  GrayImage image(original);
  subtractBackgroundInPlace(image, 15, 0.0);
  BOOST_CHECK(image == original);
}

BOOST_AUTO_TEST_CASE(test_uniform_image_unchanged) {
  GrayImage image(QSize(120, 80));
  image.fill(200);
  const GrayImage original(image);
  subtractBackgroundInPlace(image, 30, 1.0);
  BOOST_CHECK(image == original);
}

BOOST_AUTO_TEST_CASE(test_background_evened_out) {
  // Both the direct and the reduced median path.
  for (const int radius : {6, 40}) {
    GrayImage image = makePage(400, 200);
    subtractBackgroundInPlace(image, radius, 1.0);
    for (int y = 0; y < image.height(); ++y) {
      const uint8_t* line = image.data() + y * image.stride();
      for (int x = 0; x < image.width(); ++x) {
        const bool letter = (x % 20 >= 10) && (x % 20 < 13) && (y % 20 >= 10) && (y % 20 < 18);
        if (letter) {
          BOOST_REQUIRE_LT(line[x], 120);
        } else {
          BOOST_REQUIRE_GE(line[x], 220);
        }
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_color_keeps_hue) {
  QImage image(100, 60, QImage::Format_RGB32);
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      const int bg = 150 + x;
      image.setPixel(x, y, qRgb(bg, bg, bg - 20));
    }
  }
  image.setPixel(50, 30, qRgb(200, 30, 30));
  subtractBackgroundColorInPlace(image, 10, 1.0);

  const QRgb red = image.pixel(50, 30);
  BOOST_CHECK_GT(qRed(red), qGreen(red) + 100);
  // The paper on the left has been brightened to the level of the right side.
  BOOST_CHECK_GT(qRed(image.pixel(5, 30)), 230);
}

BOOST_AUTO_TEST_CASE(test_white_paper_removes_yellowing) {
  QImage image(100, 60, QImage::Format_RGB32);
  image.fill(qRgb(235, 220, 160));
  for (int x = 40; x < 44; ++x) {
    for (int y = 25; y < 35; ++y) {
      image.setPixel(x, y, qRgb(40, 35, 25));
    }
  }
  subtractBackgroundColorInPlace(image, 10, 1.0, true);

  const QRgb paper = image.pixel(10, 10);
  BOOST_CHECK_GE(qRed(paper), 253);
  BOOST_CHECK_GE(qGreen(paper), 253);
  BOOST_CHECK_GE(qBlue(paper), 253);
  const QRgb text = image.pixel(41, 30);
  BOOST_CHECK_LT(qRed(text) + qGreen(text) + qBlue(text), 3 * 80);
}

BOOST_AUTO_TEST_CASE(test_nan_coef_and_invalid_radius_leave_image_unchanged) {
  const double qnan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();

  const GrayImage grayOrig = makePage(60, 40);
  for (const double badCoef : {qnan, inf, 0.0, -1.0}) {
    GrayImage gray(grayOrig);
    subtractBackgroundInPlace(gray, 10, badCoef);
    BOOST_CHECK(gray == grayOrig);
  }
  GrayImage grayBadRadius(grayOrig);
  subtractBackgroundInPlace(grayBadRadius, 0, 1.0);
  BOOST_CHECK(grayBadRadius == grayOrig);

  QImage colorOrig(60, 40, QImage::Format_RGB32);
  colorOrig.fill(qRgb(220, 210, 180));
  for (const bool whitePaper : {false, true}) {
    for (const double badCoef : {qnan, inf, 0.0, -1.0}) {
      QImage color = colorOrig.copy();
      subtractBackgroundColorInPlace(color, 10, badCoef, whitePaper);
      BOOST_CHECK(color == colorOrig);
    }
    QImage colorBadRadius = colorOrig.copy();
    subtractBackgroundColorInPlace(colorBadRadius, -5, 1.0, whitePaper);
    BOOST_CHECK(colorBadRadius == colorOrig);
  }
}

BOOST_AUTO_TEST_CASE(test_incomplete_edge_blocks) {
  const std::array<QSize, 5> sizes = {QSize(1, 1), QSize(1, 17), QSize(17, 1), QSize(17, 19), QSize(33, 37)};
  const std::array<int, 5> radii = {15, 16, 24, 40, 80};

  for (const QSize& size : sizes) {
    for (const int radius : radii) {
      GrayImage gray(size);
      gray.fill(200);
      const GrayImage grayExpected(gray);
      subtractBackgroundInPlace(gray, radius, 1.0);
      BOOST_CHECK(gray == grayExpected);

      QImage gray8(size, QImage::Format_Grayscale8);
      gray8.fill(200);
      const QImage gray8Expected = gray8.copy();
      subtractBackgroundColorInPlace(gray8, radius, 1.0, false);
      BOOST_CHECK(gray8 == gray8Expected);

      QImage gray8White = gray8.copy();
      subtractBackgroundColorInPlace(gray8White, radius, 1.0, true);
      for (int y = 0; y < size.height(); ++y) {
        const uint8_t* line = gray8White.constScanLine(y);
        for (int x = 0; x < size.width(); ++x) {
          BOOST_REQUIRE_EQUAL(line[x], 255);
        }
      }

      QImage color(size, QImage::Format_RGB32);
      color.fill(qRgb(200, 190, 180));
      const QImage colorExpected = color.copy();
      subtractBackgroundColorInPlace(color, radius, 1.0, false);
      BOOST_CHECK(color == colorExpected);

      QImage colorWhite = color.copy();
      subtractBackgroundColorInPlace(colorWhite, radius, 1.0, true);
      for (int y = 0; y < size.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(colorWhite.constScanLine(y));
        for (int x = 0; x < size.width(); ++x) {
          BOOST_REQUIRE_EQUAL(line[x], qRgb(255, 255, 255));
        }
      }
    }
  }

  // Trailing partial block with a darker strip must stay bounded and brighten uniformly.
  GrayImage edgePage = makePage(53, 37);
  subtractBackgroundInPlace(edgePage, 24, 1.0);  // factor = 3, trailing blocks are 2 px wide and 1 px tall.
  for (int y = 0; y < edgePage.height(); ++y) {
    const uint8_t* line = edgePage.data() + y * edgePage.stride();
    for (int x = 0; x < edgePage.width(); ++x) {
      const bool letter = (x % 20 >= 10) && (x % 20 < 13) && (y % 20 >= 10) && (y % 20 < 18);
      if (letter) {
        BOOST_REQUIRE_LT(line[x], 130);
      } else {
        BOOST_REQUIRE_GE(line[x], 210);
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_small_image_with_very_large_radius) {
  // Radius 524288 gives factor 65536 (full block area 2^32); INT_MAX exercises maximum factor.
  const std::array<int, 2> largeRadii = {524288, std::numeric_limits<int>::max()};

  for (const int radius : largeRadii) {
    // 1x1 boundary image.
    GrayImage single(QSize(1, 1));
    single.fill(180);
    const GrayImage singleExpected(single);
    subtractBackgroundInPlace(single, radius, 1.0);
    BOOST_CHECK(single == singleExpected);

    // Non-uniform 17x13 image reduces to a single block whose average is uniform across the image.
    GrayImage gray(QSize(17, 13));
    gray.fill(180);
    for (int x = 0; x < 10; ++x) {
      gray.data()[x] = 20;
    }
    const GrayImage grayExpected(gray);
    subtractBackgroundInPlace(gray, radius, 1.0);
    BOOST_CHECK(gray == grayExpected);

    // 8-bit grayscale QImage: subtract path leaves single-block image unchanged; whitePaper divides by average 173.
    QImage gray8(17, 13, QImage::Format_Grayscale8);
    gray8.fill(180);
    for (int x = 0; x < 10; ++x) {
      gray8.scanLine(0)[x] = 20;
    }
    const QImage gray8Expected = gray8.copy();
    subtractBackgroundColorInPlace(gray8, radius, 1.0, false);
    BOOST_CHECK(gray8 == gray8Expected);

    QImage gray8White = gray8Expected.copy();
    subtractBackgroundColorInPlace(gray8White, radius, 1.0, true);
    BOOST_CHECK_EQUAL(gray8White.constScanLine(0)[0], 29);
    BOOST_CHECK_EQUAL(gray8White.constScanLine(10)[10], 255);

    // 32-bit RGB32 QImage: subtract path leaves single-block image unchanged; whitePaper uses per-channel averages
    // (193, 173, 144).
    QImage color(17, 13, QImage::Format_RGB32);
    color.fill(qRgb(200, 180, 150));
    for (int x = 0; x < 10; ++x) {
      color.setPixel(x, 0, qRgb(40, 30, 20));
    }
    const QImage colorExpected = color.copy();
    subtractBackgroundColorInPlace(color, radius, 1.0, false);
    BOOST_CHECK(color == colorExpected);

    QImage colorWhite = colorExpected.copy();
    subtractBackgroundColorInPlace(colorWhite, radius, 1.0, true);
    BOOST_CHECK_EQUAL(colorWhite.pixel(0, 0), qRgb(53, 44, 35));
    BOOST_CHECK_EQUAL(colorWhite.pixel(10, 10), qRgb(255, 255, 255));
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
