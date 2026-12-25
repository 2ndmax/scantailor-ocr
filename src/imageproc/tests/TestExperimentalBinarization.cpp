// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BinaryImage.h>
#include <ExperimentalBinarization.h>
#include <GrayImage.h>
#include <LocalWindow.h>

#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace imageproc {
namespace tests {

BOOST_AUTO_TEST_SUITE(ExperimentalBinarizationTestSuite)

namespace {
// Paper getting darker from 230 on the left to 170 on the right, as near a spine, with dark
// vertical strokes (ink of 40) every 20 pixels.
GrayImage makePage() {
  GrayImage image(QSize(400, 200));
  for (int y = 0; y < image.height(); ++y) {
    uint8_t* line = image.data() + y * image.stride();
    for (int x = 0; x < image.width(); ++x) {
      const int paper = 230 - (60 * x) / image.width();
      const bool stroke = (y >= 50) && (y < 150) && ((x % 20) >= 8) && ((x % 20) < 12);
      line[x] = static_cast<uint8_t>(stroke ? 40 : paper);
    }
  }
  return image;
}

bool isStroke(const int x, const int y) {
  return (y >= 50) && (y < 150) && ((x % 20) >= 8) && ((x % 20) < 12);
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_strokes_black_paper_white) {
  const GrayImage page = makePage();
  const std::vector<std::pair<std::string, std::function<BinaryImage(const GrayImage&)>>> methods = {
      {"Gatos", [](const GrayImage& g) { return binarizeGatos(g); }},
      {"Nick", [](const GrayImage& g) { return binarizeNick(g); }},
      {"Singh", [](const GrayImage& g) { return binarizeSingh(g); }},
      {"Robust", [](const GrayImage& g) { return binarizeRobust(g); }},
      {"MultiScale", [](const GrayImage& g) { return binarizeMultiScale(g); }},
  };
  for (const auto& [name, binarize] : methods) {
    BOOST_TEST_CONTEXT(name) {
      const BinaryImage result = binarize(page);
      BOOST_REQUIRE_EQUAL(result.width(), page.width());
      BOOST_REQUIRE_EQUAL(result.height(), page.height());
      // Away from the image border, where the windows are cut off.
      int wrongStrokes = 0;
      int wrongPaper = 0;
      int strokes = 0;
      int paper = 0;
      for (int y = 20; y < 180; ++y) {
        for (int x = 20; x < 380; ++x) {
          const bool black = result.getPixel(x, y) == BLACK;
          if (isStroke(x, y)) {
            ++strokes;
            wrongStrokes += black ? 0 : 1;
          } else {
            ++paper;
            wrongPaper += black ? 1 : 0;
          }
        }
      }
      BOOST_CHECK_LT(wrongStrokes, strokes / 20);
      BOOST_CHECK_LT(wrongPaper, paper / 20);
      // The same input gives the same result.
      BOOST_CHECK(binarize(page) == result);
    }
  }
}

// The mean window of Singh is centred on the pixel, so a symmetric image gives a symmetric result.
// The smallest window (radius 1) shows a window that is one column short on the right: the gray
// neighbour left of a bright column then has a mean without the column and stays white, while the
// one on the right turns black.
BOOST_AUTO_TEST_CASE(test_gatos_window_too_large_for_32_bits_keeps_dark_print_black) {
  // The background under the print is the mean of a window of more than about 16.8 million white pixels.
  // Its sum doesn't fit 32 bits; wrapped around, it gave a tiny background and the print turned white.
  const int side = 4200;
  const int printSide = 100;
  GrayImage page{QSize(side, side)};
  page.fill(255);
  for (int y = 0; y < printSide; ++y) {
    std::fill_n(page.data() + y * page.stride(), printSide, uint8_t(50));
  }

  const BinaryImage result = binarizeGatos(page, 9999, 0.2, 0);

  BOOST_TEST(result.countBlackPixels() > printSide * printSide * 9 / 10);
}

BOOST_AUTO_TEST_CASE(test_gatos_near_max_32bit_area_keeps_dark_print_black) {
  // 4104 * 4104 - 400 = 16,842,416 <= MAX_AREA_FOR_32_BITS, so uint32_t gray_sum_bg is used,
  // but adding (niblack_sum_bg >> 1) in uint32_t still exceeded 2^32 and collapsed bg to 0.
  const int side = 4104;
  const int printSide = 20;
  GrayImage page{QSize(side, side)};
  page.fill(255);
  for (int y = 0; y < printSide; ++y) {
    std::fill_n(page.data() + y * page.stride(), printSide, uint8_t(50));
  }

  const BinaryImage result = binarizeGatos(page, 9999, 0.2, 0);
  BOOST_TEST(result.countBlackPixels() > printSide * printSide * 9 / 10);
}

BOOST_AUTO_TEST_CASE(test_singh_window_is_centred) {
  GrayImage image(QSize(21, 5));
  for (int y = 0; y < image.height(); ++y) {
    uint8_t* line = image.data() + y * image.stride();
    for (int x = 0; x < image.width(); ++x) {
      line[x] = (x == 10) ? 250 : 100;
    }
  }

  const BinaryImage result = binarizeSingh(image, 3);
  for (int y = 0; y < image.height(); ++y) {
    for (int d = 1; d <= 10; ++d) {
      BOOST_TEST_CONTEXT("y = " << y << ", distance = " << d) {
        BOOST_CHECK(result.getPixel(10 - d, y) == result.getPixel(10 + d, y));
      }
    }
  }
  // The gray neighbours of the bright column are darker than their mean.
  BOOST_CHECK(result.getPixel(9, 2) == BLACK);
}

// Robust used to turn pixels lighter than twice their local mean black, such as light strokes on a
// dark ground. Above: paper with dark strokes, below: a dark ground with light strokes.
BOOST_AUTO_TEST_CASE(test_robust_keeps_light_strokes_on_dark_ground_white) {
  GrayImage image(QSize(100, 100));
  for (int y = 0; y < image.height(); ++y) {
    uint8_t* line = image.data() + y * image.stride();
    for (int x = 0; x < image.width(); ++x) {
      const bool stroke = (x % 10) == 5;
      if (y < 50) {
        line[x] = static_cast<uint8_t>(stroke ? 40 : 220);
      } else {
        line[x] = static_cast<uint8_t>(stroke ? 250 : 20);
      }
    }
  }

  const BinaryImage result = binarizeRobust(image, 40, 1.0);
  for (int x = 15; x < 85; x += 10) {
    BOOST_TEST_CONTEXT("x = " << x) {
      BOOST_CHECK(result.getPixel(x, 25) == BLACK);
      BOOST_CHECK(result.getPixel(x, 75) == WHITE);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_nick_uniform_inputs_with_delta_above_50) {
  constexpr int side = 128;
  constexpr int windowSize = 31;
  constexpr double k = 0.1;

  for (const uint8_t gray : {uint8_t(240), uint8_t(0), uint8_t(255)}) {
    GrayImage uniform(QSize(side, side));
    uniform.fill(gray);
    for (const int delta : {-50, 49, 50, 51, 80, 100}) {
      BOOST_TEST_CONTEXT("gray = " << int(gray) << ", delta = " << delta) {
        const BinaryImage result = binarizeNick(uniform, windowSize, k, delta);
        BOOST_REQUIRE_EQUAL(result.width(), side);
        BOOST_REQUIRE_EQUAL(result.height(), side);
        // For uniform input, deviation is 0 and the clamped threshold never exceeds the pixel value,
        // so the strict comparison (pixel < threshold) keeps every pixel white.
        BOOST_CHECK_EQUAL(result.countBlackPixels(), 0);
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_nick_mixed_contrast_clamps_only_negative_radicand) {
  constexpr int width = 160;
  constexpr int height = 128;
  constexpr int windowSize = 31;
  constexpr double k = 0.5;
  constexpr int probeX = 120;
  constexpr int probeY = 64;

  // Quadrant layout:
  // - top-left: uniform light paper (240), negative radicand for delta > 50
  // - bottom-left: low-contrast strokes (200 on 230), negative radicand for delta = 80
  // - right half: high-contrast vertical bars (0 and 240), positive radicand for delta = 80,
  //   with a single mid-gray probe pixel (65) at (probeX, probeY).
  GrayImage page(QSize(width, height));
  for (int y = 0; y < height; ++y) {
    uint8_t* line = page.data() + y * page.stride();
    for (int x = 0; x < width; ++x) {
      if (x < 80) {
        if (y < 64) {
          line[x] = 240;
        } else {
          line[x] = ((x % 12) < 4) ? 200 : 230;
        }
      } else {
        line[x] = ((x % 4) < 2) ? 0 : 240;
      }
    }
  }
  page.data()[probeY * page.stride() + probeX] = 65;

  const auto toThresholdByte = [](double value) -> uint8_t {
    return static_cast<uint8_t>(value < 0.0 ? 0.0 : value < 255.0 ? value : 255.0);
  };

  const GrayWindowDeviations windows(page.data(), page.stride(), width, height,
                                     LocalWindow::ofRadius(std::max(1, windowSize / 2)));
  const float strength = static_cast<float>(k);

  const BinaryImage at50 = binarizeNick(page, windowSize, k, 50);
  const BinaryImage at80 = binarizeNick(page, windowSize, k, 80);

  // If delta or factor were wrongly clamped to 50/0, the high-contrast probe pixel would match delta = 50 (white).
  BOOST_CHECK(at50.getPixel(probeX, probeY) == WHITE);
  BOOST_CHECK(at80.getPixel(probeX, probeY) == BLACK);

  // Check uniform paper area well away from quadrant edges stays white for delta = 80.
  int uniformPaperBlack = 0;
  for (int y = 16; y < 48; ++y) {
    for (int x = 16; x < 64; ++x) {
      if (at80.getPixel(x, y) == BLACK) {
        ++uniformPaperBlack;
      }
    }
  }
  BOOST_CHECK_EQUAL(uniformPaperBlack, 0);

  // Verify every pixel against the exact formula for negative and valid non-negative parameters.
  for (const int delta : {-50, -20, 0, 49, 50, 51, 80, 100}) {
    BOOST_TEST_CONTEXT("delta = " << delta) {
      const double factor = (50.0 - delta) * 0.01;
      const BinaryImage actual = binarizeNick(page, windowSize, k, delta);
      int negativeRadicandPixels = 0;
      int positiveRadicandPixels = 0;
      int positiveRadicandDiffVs50 = 0;
      int mismatches = 0;

      int y = 0;
      windows.forEachPixel(
          [&](int x, double mean, double deviation) {
            const uint8_t pixel = page.data()[y * page.stride() + x];
            const double radicand = deviation * deviation + factor * mean * mean;
            if (radicand < 0.0) {
              ++negativeRadicandPixels;
            } else if (radicand > 0.0) {
              ++positiveRadicandPixels;
            }
            const double clamped = radicand < 0.0 ? 0.0 : radicand;
            const uint8_t expectedThr = toThresholdByte(mean - strength * std::sqrt(clamped));
            const bool expectedBlack = pixel < expectedThr;
            const bool actualBlack = actual.getPixel(x, y) == BLACK;
            if (actualBlack != expectedBlack) {
              ++mismatches;
            }
            if ((delta > 50) && (radicand > 0.0)) {
              const bool at50Black = at50.getPixel(x, y) == BLACK;
              if (actualBlack != at50Black) {
                ++positiveRadicandDiffVs50;
              }
            }
          },
          [&] { ++y; });

      BOOST_CHECK_EQUAL(mismatches, 0);
      if (delta <= 50) {
        BOOST_CHECK_EQUAL(negativeRadicandPixels, 0);
      } else {
        BOOST_CHECK_GT(negativeRadicandPixels, 0);
        BOOST_CHECK_GT(positiveRadicandPixels, 0);
      }
      if (delta == 80) {
        BOOST_CHECK_GT(positiveRadicandDiffVs50, 0);
      }
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
