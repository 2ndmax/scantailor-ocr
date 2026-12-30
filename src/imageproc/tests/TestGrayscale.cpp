// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BWColor.h>
#include <BinaryImage.h>
#include <GrayImage.h>
#include <Grayscale.h>

#include <QImage>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstring>
#include <limits>
#include <random>
#include <utility>
#include <vector>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

BOOST_AUTO_TEST_SUITE(GrayscaleTestSuite)

BOOST_AUTO_TEST_CASE(test_null_image) {
  BOOST_CHECK(toGrayscale(QImage()).isNull());
}

BOOST_AUTO_TEST_CASE(test_mono_to_grayscale) {
  const int w = 50;
  const int h = 64;

  QImage mono(w, h, QImage::Format_Mono);
  std::memset(mono.bits(), 0, static_cast<size_t>(mono.sizeInBytes()));
  mono.setColorCount(2);
  mono.setColor(0, 0xff000000);
  mono.setColor(1, 0xffffffff);
  QImage gray(w, h, QImage::Format_Indexed8);
  gray.setColorTable(createGrayscalePalette());

  std::mt19937 rng(0x5CA1E002u);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const unsigned rnd = rng() & 1u;
      mono.setPixel(x, y, rnd ? 0 : 1);
      gray.setPixel(x, y, rnd ? 0 : 255);
    }
  }

  const QImage monoLsb(mono.convertToFormat(QImage::Format_MonoLSB));

  BOOST_REQUIRE(toGrayscale(mono) == gray);
  BOOST_CHECK(toGrayscale(monoLsb) == gray);
}

BOOST_AUTO_TEST_CASE(test_argb32_to_grayscale) {
  const int w = 50;
  const int h = 64;
  QImage argb32(w, h, QImage::Format_ARGB32);
  QImage gray(w, h, QImage::Format_Indexed8);
  gray.setColorTable(createGrayscalePalette());

  std::mt19937 rng(0x5CA1E003u);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const unsigned rnd = rng() & 1u;
      argb32.setPixel(x, y, rnd ? 0x80303030 : 0x80606060);
      gray.setPixel(x, y, rnd ? 0x30 : 0x60);
    }
  }

  BOOST_CHECK(toGrayscale(argb32) == gray);
}

BOOST_AUTO_TEST_CASE(test_rgb888_to_grayscale) {
  const int w = 53;
  const int h = 41;
  QImage rgb888(w, h, QImage::Format_RGB888);
  QImage gray(w, h, QImage::Format_Indexed8);
  gray.setColorTable(createGrayscalePalette());

  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int r = (x * 7 + y * 13) & 0xff;
      const int g = (x * 19 + y * 5) & 0xff;
      const int b = (x * 11 + y * 23) & 0xff;
      rgb888.setPixel(x, y, qRgb(r, g, b));
      gray.setPixel(x, y, qGray(r, g, b));
    }
  }

  BOOST_CHECK(toGrayscale(rgb888) == gray);
}

BOOST_AUTO_TEST_CASE(test_indexed8_non_identity_grayscale_palettes) {
  // Two-entry grayscale palette: index 1 means white (255), not gray level 1.
  {
    QImage twoTone(4, 1, QImage::Format_Indexed8);
    twoTone.setColorTable({qRgb(0, 0, 0), qRgb(255, 255, 255)});
    twoTone.setPixel(0, 0, 0);
    twoTone.setPixel(1, 0, 1);
    twoTone.setPixel(2, 0, 0);
    twoTone.setPixel(3, 0, 1);

    const QImage gray = toGrayscale(twoTone);
    BOOST_REQUIRE_EQUAL(gray.colorCount(), 256);
    BOOST_CHECK_EQUAL(qGray(gray.pixel(0, 0)), 0);
    BOOST_CHECK_EQUAL(qGray(gray.pixel(1, 0)), 255);
  }

  // Inverted 256-entry grayscale palette: index i maps to 255 - i.
  {
    QImage inverted(4, 1, QImage::Format_Indexed8);
    QVector<QRgb> table(256);
    for (int i = 0; i < 256; ++i) {
      table[i] = qRgb(255 - i, 255 - i, 255 - i);
    }
    inverted.setColorTable(table);
    inverted.setPixel(0, 0, 10);
    inverted.setPixel(1, 0, 200);
    inverted.setPixel(2, 0, 0);
    inverted.setPixel(3, 0, 255);

    const QImage gray = toGrayscale(inverted);
    BOOST_CHECK_EQUAL(qGray(gray.pixel(0, 0)), 245);
    BOOST_CHECK_EQUAL(qGray(gray.pixel(1, 0)), 55);
    BOOST_CHECK_EQUAL(qGray(gray.pixel(2, 0)), 255);
    BOOST_CHECK_EQUAL(qGray(gray.pixel(3, 0)), 0);
  }

  // Standard 256-entry identity palette is preserved as-is.
  {
    QImage identity(4, 1, QImage::Format_Indexed8);
    identity.setColorTable(createGrayscalePalette());
    identity.setPixel(0, 0, 0);
    identity.setPixel(1, 0, 42);
    identity.setPixel(2, 0, 180);
    identity.setPixel(3, 0, 255);

    const QImage gray = toGrayscale(identity);
    BOOST_CHECK(gray == identity);
  }
}

BOOST_AUTO_TEST_CASE(test_stretch_gray_range_clamps_extreme_and_nan_fractions) {
  GrayImage src(QSize(10, 10));
  for (int y = 0; y < 10; ++y) {
    uint8_t* line = src.data() + y * src.stride();
    for (int x = 0; x < 10; ++x) {
      line[x] = static_cast<uint8_t>(20 + x * 20);
    }
  }
  const GrayImage clippedAllBlack = stretchGrayRange(src, 300.0, 0.0);
  for (int y = 0; y < 10; ++y) {
    const uint8_t* line = clippedAllBlack.data() + y * clippedAllBlack.stride();
    for (int x = 0; x < 10; ++x) {
      BOOST_REQUIRE_EQUAL(int(line[x]), 0);
    }
  }

  BOOST_CHECK(stretchGrayRange(src, -1.0, 0.0) == stretchGrayRange(src, 0.0, 0.0));
  const double qnan = std::numeric_limits<double>::quiet_NaN();
  BOOST_CHECK(stretchGrayRange(src, qnan, qnan) == stretchGrayRange(src, 0.0, 0.0));
  const double inf = std::numeric_limits<double>::infinity();
  BOOST_CHECK(stretchGrayRange(src, -inf, -inf) == stretchGrayRange(src, 0.0, 0.0));
}

BOOST_AUTO_TEST_CASE(test_stretch_gray_range_null_and_constant_images) {
  BOOST_CHECK(stretchGrayRange(GrayImage(), 0.1, 0.2).isNull());

  const auto checkAllEqual = [](const GrayImage& img, const int expected) {
    for (int y = 0; y < img.height(); ++y) {
      const uint8_t* line = img.data() + y * img.stride();
      for (int x = 0; x < img.width(); ++x) {
        BOOST_REQUIRE_EQUAL(int(line[x]), expected);
      }
    }
  };

  for (const uint8_t value : {uint8_t(0), uint8_t(100), uint8_t(255)}) {
    GrayImage constant(QSize(5, 2));
    constant.fill(value);
    // Current behavior: min == max == value yields avg = value, mapping value -> 0.
    checkAllEqual(stretchGrayRange(constant, 0.0, 0.0), 0);
  }

  // With numPixels = 10 and clip = 0.99, llround(9.9) == 10 is not < 10, so the search
  // runs past the single occupied bin to min = 255 and max = 0 (avg = 127).
  GrayImage darkConst(QSize(5, 2));
  darkConst.fill(100);
  checkAllEqual(stretchGrayRange(darkConst, 0.99, 0.99), 0);

  GrayImage brightConst(QSize(5, 2));
  brightConst.fill(200);
  checkAllEqual(stretchGrayRange(brightConst, 0.99, 0.99), 255);
}

BOOST_AUTO_TEST_CASE(test_stretch_gray_range_exact_boundaries_empty_ranges_and_asymmetric_clipping) {
  // 100 pixels with empty histogram ranges at both ends and between every occupied bin.
  // Bins: 20 (10 px), 60 (15 px), 140 (20 px), 220 (25 px), 240 (30 px).
  const std::vector<std::pair<uint8_t, int>> bins = {
      {20, 10}, {60, 15}, {140, 20}, {220, 25}, {240, 30},
  };
  GrayImage src(QSize(10, 10));
  int idx = 0;
  for (const auto& [level, count] : bins) {
    for (int i = 0; i < count; ++i, ++idx) {
      src.data()[(idx / 10) * src.stride() + (idx % 10)] = level;
    }
  }
  BOOST_REQUIRE_EQUAL(idx, 100);

  const auto makeExpected = [](const GrayImage& input, const int minLevel, const int maxLevel) {
    uint8_t lut[256];
    if (minLevel >= maxLevel) {
      const int avg = (minLevel + maxLevel) / 2;
      for (int i = 0; i <= avg; ++i) {
        lut[i] = 0;
      }
      for (int i = avg + 1; i < 256; ++i) {
        lut[i] = 255;
      }
    } else {
      const int denom = maxLevel - minLevel;
      for (int i = 0; i < 256; ++i) {
        const int clamped = std::clamp(i, minLevel, maxLevel);
        lut[i] = static_cast<uint8_t>((255 * (clamped - minLevel) + denom / 2) / denom);
      }
    }
    GrayImage expected(input.size());
    for (int y = 0; y < input.height(); ++y) {
      const uint8_t* sLine = input.data() + y * input.stride();
      uint8_t* dLine = expected.data() + y * expected.stride();
      for (int x = 0; x < input.width(); ++x) {
        dLine[x] = lut[sLine[x]];
      }
    }
    return expected;
  };

  struct Case {
    double blackClip;
    double whiteClip;
    int expectedMin;
    int expectedMax;
  };

  const std::vector<Case> cases = {
      // No clipping: skips leading (0..19) and trailing (241..255) empty ranges.
      {0.0, 0.0, 20, 240},
      // Exact black boundary: clipPixels = 9 breaks at 20, 10 advances across empty 21..59 to 60.
      {0.09, 0.0, 20, 240},
      {0.10, 0.0, 60, 240},
      {0.24, 0.0, 60, 240},
      {0.25, 0.0, 140, 240},
      // Exact white boundary: clipPixels = 29 breaks at 240, 30 advances across empty 221..239 to 220.
      {0.0, 0.29, 20, 240},
      {0.0, 0.30, 20, 220},
      {0.0, 0.54, 20, 220},
      {0.0, 0.55, 20, 140},
      // Asymmetric clipping including crossing bounds (min >= max).
      {0.10, 0.30, 60, 220},
      {0.25, 0.55, 140, 140},
      {0.45, 0.55, 220, 140},
      // Legacy behavior for values >= 1.0 (treated directly as gray levels, not inverted on white).
      // Non-finite values (including +inf) are sanitized to 0.0 before the >= 1.0 check.
      {80.0, 180.0, 80, 180},
      {180.0, 80.0, 180, 80},
      {0.0, 300.0, 20, 255},
      {300.0, 300.0, 255, 255},
      {1.0, 255.0, 1, 255},
      {0.0, std::numeric_limits<double>::infinity(), 20, 240},
      {std::numeric_limits<double>::infinity(), 0.0, 20, 240},
  };

  for (const Case& tc : cases) {
    const GrayImage actual = stretchGrayRange(src, tc.blackClip, tc.whiteClip);
    const GrayImage expected = makeExpected(src, tc.expectedMin, tc.expectedMax);
    BOOST_CHECK_MESSAGE(actual == expected, "mismatch for blackClip=" << tc.blackClip << ", whiteClip=" << tc.whiteClip
                                                                      << " (expected min=" << tc.expectedMin
                                                                      << ", max=" << tc.expectedMax << ")");
  }

  // Verify exact half-way llround behavior (numPixels = 10: 0.25 * 10 = 2.5 -> 3, 0.15 * 10 = 1.5 -> 2).
  // Bins: 10 (2 px), 50 (1 px), 200 (2 px), 250 (5 px).
  GrayImage small(QSize(5, 2));
  const uint8_t smallVals[10] = {10, 10, 50, 200, 200, 250, 250, 250, 250, 250};
  for (int i = 0; i < 10; ++i) {
    small.data()[(i / 5) * small.stride() + (i % 5)] = smallVals[i];
  }
  // blackClip = 0.15 -> llround(1.5) = 2 -> skips 10 (2 px) -> min = 50.
  // whiteClip = 0.50 -> llround(5.0) = 5 -> skips 250 (5 px) -> max = 200.
  BOOST_CHECK(stretchGrayRange(small, 0.15, 0.50) == makeExpected(small, 50, 200));
  // blackClip = 0.25 -> llround(2.5) = 3 -> skips 10 (2 px) and 50 (1 px, rem 1 == 1) -> min = 200.
  BOOST_CHECK(stretchGrayRange(small, 0.25, 0.0) == makeExpected(small, 200, 250));
}

BOOST_AUTO_TEST_CASE(test_stretch_gray_range_matches_odd_stride_and_rounding_ties) {
  // Odd width exercises stride padding and rounding ties in (255 * (v - min) + denom / 2) / denom.
  GrayImage src(QSize(13, 3));
  for (int y = 0; y < src.height(); ++y) {
    uint8_t* line = src.data() + y * src.stride();
    for (int x = 0; x < src.width(); ++x) {
      line[x] = static_cast<uint8_t>(30 + ((y * 13 + x) * 5));
    }
  }
  // With 39 pixels and blackClip = 0.08 -> llround(3.12) = 3 -> skips first 3 values (30, 35, 40) -> min = 45.
  // whiteClip = 0.05 -> llround(1.95) = 2 -> skips last 2 values (220, 215) -> max = 210.
  const GrayImage actual = stretchGrayRange(src, 0.08, 0.05);
  const int minLevel = 45;
  const int maxLevel = 210;
  const int denom = maxLevel - minLevel;
  for (int y = 0; y < src.height(); ++y) {
    const uint8_t* sLine = src.data() + y * src.stride();
    const uint8_t* dLine = actual.data() + y * actual.stride();
    for (int x = 0; x < src.width(); ++x) {
      const int clamped = std::clamp(int(sLine[x]), minLevel, maxLevel);
      const int expected = (255 * (clamped - minLevel) + denom / 2) / denom;
      BOOST_REQUIRE_EQUAL(int(dLine[x]), expected);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_mono_histogram_accumulates_identical_palette_grays) {
  QImage mono(4, 2, QImage::Format_Mono);
  mono.setColorCount(2);
  mono.setColor(0, qRgb(100, 100, 100));
  mono.setColor(1, qRgb(100, 100, 100));
  mono.fill(0);
  mono.setPixel(0, 0, 1);
  mono.setPixel(2, 1, 1);

  const GrayscaleHistogram hist(mono);
  BOOST_CHECK_EQUAL(hist[100], 8);

  BinaryImage mask(4, 2, WHITE);
  mask.setPixel(0, 0, BLACK);
  mask.setPixel(1, 0, BLACK);
  mask.setPixel(2, 1, BLACK);
  const GrayscaleHistogram maskedHist(mono, mask);
  BOOST_CHECK_EQUAL(maskedHist[100], 3);
}

BOOST_AUTO_TEST_CASE(test_mono_histogram_masked_distinct_palette_colors) {
  // Regression test: GrayscaleHistogram::fromMonoMSBImage must convert QImage::Format_Mono
  // words from big-endian before masking against host-endian BinaryImage words.
  for (const int width : {4, 40}) {
    QImage mono(width, 2, QImage::Format_Mono);
    std::memset(mono.bits(), 0, static_cast<size_t>(mono.sizeInBytes()));
    mono.setColorCount(2);
    mono.setColor(0, qRgb(20, 20, 20));
    mono.setColor(1, qRgb(220, 220, 220));
    mono.setPixel(0, 0, 1);
    mono.setPixel(2, 1, 1);
    if (width > 32) {
      mono.setPixel(33, 0, 1);
    }

    BinaryImage mask(width, 2, WHITE);
    mask.setPixel(0, 0, BLACK);  // color 1 (220)
    mask.setPixel(1, 0, BLACK);  // color 0 (20)
    mask.setPixel(2, 1, BLACK);  // color 1 (220)
    if (width > 32) {
      mask.setPixel(33, 0, BLACK);  // color 1 (220)
      mask.setPixel(35, 1, BLACK);  // color 0 (20)
    }

    const GrayscaleHistogram maskedHist(mono, mask);
    BOOST_CHECK_EQUAL(maskedHist[20], width > 32 ? 2 : 1);
    BOOST_CHECK_EQUAL(maskedHist[220], width > 32 ? 3 : 2);
  }
}

BOOST_AUTO_TEST_CASE(test_histogram_and_to_grayscale_invariants_across_formats) {
  std::mt19937 rng(0x5CA1E0C3u);
  for (const int w : {1, 4, 7, 9, 31, 32, 33, 65}) {
    const int h = 5;
    QImage mono(w, h, QImage::Format_Mono);
    std::memset(mono.bits(), 0, static_cast<size_t>(mono.sizeInBytes()));
    mono.setColorTable({qRgb(240, 240, 240), qRgb(30, 30, 30)});

    QImage monoInv(w, h, QImage::Format_Mono);
    std::memset(monoInv.bits(), 0, static_cast<size_t>(monoInv.sizeInBytes()));
    monoInv.setColorTable({qRgb(30, 30, 30), qRgb(240, 240, 240)});

    QImage indexed(w, h, QImage::Format_Indexed8);
    indexed.setColorTable(createGrayscalePalette());
    QImage gray8(w, h, QImage::Format_Grayscale8);
    QImage rgb32(w, h, QImage::Format_RGB32);
    QImage argb32(w, h, QImage::Format_ARGB32);
    QImage rgb888(w, h, QImage::Format_RGB888);

    BinaryImage mask(w, h, WHITE);
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        const unsigned bit = rng() & 1u;
        const int g = static_cast<int>(rng() % 256u);
        mono.setPixel(x, y, bit);
        monoInv.setPixel(x, y, bit);
        indexed.setPixel(x, y, static_cast<unsigned>(g));
        gray8.scanLine(y)[x] = static_cast<uint8_t>(g);
        rgb32.setPixel(x, y, qRgb(g, (g + 40) & 255, (g + 80) & 255));
        argb32.setPixel(x, y, qRgba(g, (g + 40) & 255, (g + 80) & 255, 200));
        rgb888.setPixel(x, y, qRgb(g, (g + 40) & 255, (g + 80) & 255));
        if ((rng() & 1u) != 0) {
          mask.setPixel(x, y, BLACK);
        }
      }
    }

    const QImage monoLsb = mono.convertToFormat(QImage::Format_MonoLSB);
    const BinaryImage allBlack(w, h, BLACK);
    const BinaryImage allWhite(w, h, WHITE);
    const BinaryImage invMask = mask.inverted();

    for (const QImage& img : {mono, monoInv, monoLsb, indexed, gray8, rgb32, argb32, rgb888}) {
      const GrayscaleHistogram unmasked(img);
      const GrayscaleHistogram fullMasked(img, allBlack);
      const GrayscaleHistogram emptyMasked(img, allWhite);
      const GrayscaleHistogram partA(img, mask);
      const GrayscaleHistogram partB(img, invMask);

      int total = 0;
      for (int i = 0; i < 256; ++i) {
        BOOST_REQUIRE_EQUAL(unmasked[i], fullMasked[i]);
        BOOST_REQUIRE_EQUAL(emptyMasked[i], 0);
        BOOST_REQUIRE_EQUAL(partA[i] + partB[i], unmasked[i]);
        total += unmasked[i];
      }
      BOOST_REQUIRE_EQUAL(total, w * h);

      // Idempotency of toGrayscale().
      const QImage g1 = toGrayscale(img);
      const QImage g2 = toGrayscale(g1);
      BOOST_REQUIRE(g1 == g2);
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
