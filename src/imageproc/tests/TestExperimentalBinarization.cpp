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

namespace {
// Independent reference for binarizeMultiScale preserving exact intermediate float
// operations, row-major overlapping in-place block updates, rounding, and clamping.
BinaryImage referenceMultiScale(const GrayImage& src, int windowSize, double k, int delta, bool inPlace = true) {
  if (src.isNull()) {
    return BinaryImage();
  }
  GrayImage map(src);
  const int radius = std::max(1, windowSize / 2);
  const int w = src.width();
  const int h = src.height();
  const int srcStride = src.stride();
  const int mapStride = map.stride();

  unsigned int whcp = (h + w) >> 1;
  unsigned int blsz = 1;
  unsigned int level = 0;
  while (blsz < whcp) {
    ++level;
    blsz <<= 1;
  }
  blsz >>= 1;
  unsigned int rsz = 1;
  while ((static_cast<int>(rsz) < radius) && (level > 1)) {
    --level;
    rsz <<= 1;
  }

  unsigned int globalMin = map.data()[0];
  unsigned int globalMax = globalMin;
  for (int y = 0; y < h; ++y) {
    const uint8_t* line = map.data() + static_cast<size_t>(y) * mapStride;
    for (int x = 0; x < w; ++x) {
      const unsigned int px = line[x];
      globalMin = std::min(globalMin, px);
      globalMax = std::max(globalMax, px);
    }
  }
  float initMean = static_cast<float>(globalMax + globalMin);
  initMean *= 0.5f;
  initMean += 0.5f;
  map.fill(static_cast<uint8_t>(static_cast<unsigned int>(initMean)));

  const float coef = static_cast<float>(k);
  const float sensitivity = (coef < 0.0f) ? -coef : coef;
  const float sensdiv = sensitivity + 1.0f;
  const float senspos = (coef < 0.0f) ? (sensitivity / sensdiv) : (1.0f / sensdiv);
  const float sensinv = (coef < 0.0f) ? (1.0f / sensdiv) : (sensitivity / sensdiv);

  const uint8_t* const srcData = src.data();
  for (unsigned int l = 0; l < level; ++l) {
    const GrayImage levelSnapshot = inPlace ? GrayImage() : map;
    const uint8_t* const readBase = inPlace ? map.data() : levelSnapshot.data();
    const int readStride = inPlace ? mapStride : levelSnapshot.stride();
    const unsigned int cnth = (h + blsz - 1) / blsz;
    const unsigned int cntw = (w + blsz - 1) / blsz;
    const unsigned int maskover = static_cast<unsigned int>(1.5f * static_cast<float>(blsz));
    for (unsigned int i = 0; i < cnth; ++i) {
      const int y0 = static_cast<int>(i * blsz);
      const int y1 = std::min(h, static_cast<int>(y0 + maskover));
      for (unsigned int j = 0; j < cntw; ++j) {
        const int x0 = static_cast<int>(j * blsz);
        const int x1 = std::min(w, static_cast<int>(x0 + maskover));
        unsigned int blkMin = srcData[static_cast<size_t>(y0) * srcStride + x0];
        unsigned int blkMax = blkMin;
        for (int y = y0; y < y1; ++y) {
          for (int x = x0; x < x1; ++x) {
            const unsigned int px = srcData[static_cast<size_t>(y) * srcStride + x];
            blkMin = std::min(blkMin, px);
            blkMax = std::max(blkMax, px);
          }
        }
        float blkMean = static_cast<float>(blkMax + blkMin);
        blkMean *= 0.5f;
        blkMean *= sensinv;
        for (int y = y0; y < y1; ++y) {
          for (int x = x0; x < x1; ++x) {
            float val = static_cast<float>(readBase[static_cast<size_t>(y) * readStride + x]);
            val *= senspos;
            val += blkMean;
            val += 0.5f;
            val = (val < 0.0f) ? 0.0f : ((val < 255.0f) ? val : 255.0f);
            map.data()[static_cast<size_t>(y) * mapStride + x] = static_cast<uint8_t>(val);
          }
        }
      }
    }
    blsz >>= 1;
  }

  BinaryImage out(w, h, WHITE);
  for (int y = 0; y < h; ++y) {
    const uint8_t* srcLine = srcData + static_cast<size_t>(y) * srcStride;
    const uint8_t* mapLine = map.data() + static_cast<size_t>(y) * mapStride;
    for (int x = 0; x < w; ++x) {
      if (srcLine[x] < static_cast<int>(mapLine[x]) + delta) {
        out.setPixel(x, y, BLACK);
      }
    }
  }
  return out;
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_multiscale_matches_reference_across_scales_coeffs_and_overlaps) {
  constexpr int width = 97;
  constexpr int height = 73;
  GrayImage page(QSize(width, height));
  for (int y = 0; y < height; ++y) {
    uint8_t* line = page.data() + static_cast<size_t>(y) * page.stride();
    for (int x = 0; x < width; ++x) {
      int val = 180 - (90 * x) / width + (50 * y) / height;
      if ((x >= 12) && (x < 36) && (y >= 10) && (y < 32)) {
        val = ((x + y) % 5 == 0) ? 10 : 245;
      } else if ((x >= 52) && (x < 84) && (y >= 34) && (y < 66)) {
        val = ((x % 7) < 2) ? 20 : 120;
      } else if ((x % 13) == 4 && (y >= 8) && (y < 65)) {
        val = 55;
      }
      line[x] = static_cast<uint8_t>(std::clamp(val, 0, 255));
    }
  }
  page.data()[0] = 0;
  page.data()[static_cast<size_t>(height - 1) * page.stride() + (width - 1)] = 255;

  const std::vector<int> windowSizes = {1, 2, 3, 8, 16, 40, 400};
  const std::vector<double> coeffs = {-2.0, -0.75, -0.2, 0.0, 0.2, 0.8, 2.5};
  const std::vector<int> deltas = {-15, 0, 15};

  int posVsNegDiffs = 0;
  for (const int ws : windowSizes) {
    for (const double k : coeffs) {
      for (const int delta : deltas) {
        BOOST_TEST_CONTEXT("windowSize=" << ws << ", k=" << k << ", delta=" << delta) {
          const BinaryImage expected = referenceMultiScale(page, ws, k, delta);
          const BinaryImage actual = binarizeMultiScale(page, ws, k, delta);
          BOOST_CHECK(actual == expected);
        }
      }
    }
    if (binarizeMultiScale(page, ws, 0.2, 0) != binarizeMultiScale(page, ws, -0.2, 0)) {
      ++posVsNegDiffs;
    }
  }
  BOOST_CHECK_GT(posVsNegDiffs, 0);

  // Confirm that the overlapping in-place update order actually changes the output compared
  // with a snapshot-based out-of-place level pass, so this test genuinely protects that invariant.
  GrayImage quad(QSize(64, 64));
  for (int y = 0; y < 64; ++y) {
    uint8_t* line = quad.data() + static_cast<size_t>(y) * quad.stride();
    for (int x = 0; x < 64; ++x) {
      const bool left = x < 32;
      const bool top = y < 32;
      if (top && left) {
        line[x] = 20;
      } else if (top && !left) {
        line[x] = 140;
      } else if (!top && left) {
        line[x] = 100;
      } else {
        line[x] = 240;
      }
    }
  }
  bool overlapOrderMatters = false;
  for (const double k : {-0.5, 0.2, 0.8}) {
    for (const int ws : {4, 8, 16}) {
      const BinaryImage inPlaceRef = referenceMultiScale(quad, ws, k, 0, true);
      const BinaryImage snapshotRef = referenceMultiScale(quad, ws, k, 0, false);
      const BinaryImage actual = binarizeMultiScale(quad, ws, k, 0);
      BOOST_CHECK(actual == inPlaceRef);
      if (inPlaceRef != snapshotRef) {
        overlapOrderMatters = true;
      }
    }
  }
  BOOST_CHECK(overlapOrderMatters);
}

BOOST_AUTO_TEST_CASE(test_multiscale_handles_null_and_tiny_images) {
  BOOST_CHECK(binarizeMultiScale(GrayImage(), 40, 0.2, 0).isNull());

  const std::vector<QSize> sizes = {QSize(1, 1), QSize(2, 1), QSize(1, 2), QSize(2, 2), QSize(3, 5)};
  for (const QSize& size : sizes) {
    GrayImage img(size);
    for (int y = 0; y < size.height(); ++y) {
      uint8_t* line = img.data() + static_cast<size_t>(y) * img.stride();
      for (int x = 0; x < size.width(); ++x) {
        line[x] = static_cast<uint8_t>((x * 73 + y * 131 + 29) & 0xff);
      }
    }
    for (const int ws : {1, 2, 10}) {
      for (const double k : {-0.5, 0.2}) {
        BOOST_TEST_CONTEXT("size=" << size.width() << "x" << size.height() << ", ws=" << ws << ", k=" << k) {
          BOOST_CHECK(binarizeMultiScale(img, ws, k, 0) == referenceMultiScale(img, ws, k, 0));
        }
      }
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
