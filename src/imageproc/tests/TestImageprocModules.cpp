// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <AdjustBrightness.h>
#include <BWColor.h>
#include <BackgroundColorCalculator.h>
#include <BinaryImage.h>
#include <BinaryThreshold.h>
#include <ColorInterpolation.h>
#include <ColorMixer.h>
#include <ColorSegmenter.h>
#include <Connectivity.h>
#include <ConnectivityMap.h>
#include <Dpi.h>
#include <DrawOver.h>
#include <GrayImage.h>
#include <Grayscale.h>
#include <InfluenceMap.h>
#include <IntegralImage.h>
#include <MorphGradientDetect.h>
#include <ThreadBudget.h>
#include <UpscaleIntegerTimes.h>

#include <QColor>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>

namespace imageproc {
namespace tests {
namespace {
class ScopedThreadLimit {
 public:
  explicit ScopedThreadLimit(const int maxThreads) : m_saved(ThreadBudget::maxThreads()) {
    ThreadBudget::setMaxThreads(maxThreads);
  }

  ~ScopedThreadLimit() { ThreadBudget::setMaxThreads(m_saved); }

  ScopedThreadLimit(const ScopedThreadLimit&) = delete;
  ScopedThreadLimit& operator=(const ScopedThreadLimit&) = delete;

 private:
  int m_saved;
};

QImage makeDeterministicColorImage(const int width, const int height, const bool withAlpha, const uint32_t seed) {
  QImage img(width, height, withAlpha ? QImage::Format_ARGB32 : QImage::Format_RGB32);
  std::mt19937 rng(seed);
  for (int y = 0; y < height; ++y) {
    auto* line = reinterpret_cast<uint32_t*>(img.scanLine(y));
    for (int x = 0; x < width; ++x) {
      int r = static_cast<int>(rng() & 0xFFu);
      int g = static_cast<int>(rng() & 0xFFu);
      int b = static_cast<int>(rng() & 0xFFu);
      // Mix in extreme saturated values to exercise clamping to 0 and 255.
      if (((x + y) % 19) == 0) {
        r = 255;
        g = 0;
        b = 0;
      } else if (((x + y) % 23) == 0) {
        r = 0;
        g = 255;
        b = 255;
      }
      int a = 0xFF;
      if (withAlpha) {
        const int sel = (x + y * 5) % 7;
        a = (sel == 0) ? 0 : ((sel == 1) ? 0xFF : static_cast<int>(1u + (rng() % 254u)));
      }
      line[x] = qRgba(r, g, b, a);
    }
  }
  return img;
}

QImage makeDeterministicBrightnessImage(const int width, const int height, const uint32_t seed) {
  QImage img(width, height, QImage::Format_Indexed8);
  img.setColorTable(createGrayscalePalette());
  std::mt19937 rng(seed);
  for (int y = 0; y < height; ++y) {
    uchar* line = img.scanLine(y);
    for (int x = 0; x < width; ++x) {
      if (((x + y) % 17) == 0) {
        line[x] = 0;
      } else if (((x + y) % 29) == 0) {
        line[x] = 255;
      } else {
        line[x] = static_cast<uchar>(rng() & 0xFFu);
      }
    }
  }
  return img;
}

void referenceAdjustBrightnessSerial(QImage& rgbImage, const QImage& brightness, const double wr, const double wb) {
  auto* rgbLine = reinterpret_cast<uint32_t*>(rgbImage.bits());
  const qsizetype rgbWpl = rgbImage.bytesPerLine() / 4;
  const uint8_t* brLine = brightness.constBits();
  const qsizetype brBpl = brightness.bytesPerLine();
  const int width = rgbImage.width();
  const int height = rgbImage.height();
  const double wg = 1.0 - wr - wb;
  const double wu = 1.0 - wb;
  const double wv = 1.0 - wr;
  const double rWg = 1.0 / wg;
  const double rWu = 1.0 / wu;
  const double rWv = 1.0 / wv;

  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      uint32_t RGB = rgbLine[x];
      const double R = (RGB >> 16) & 0xFF;
      const double G = (RGB >> 8) & 0xFF;
      const double B = RGB & 0xFF;

      const double Y = wr * R + wg * G + wb * B;
      const double U = (B - Y) * rWu;
      const double V = (R - Y) * rWv;

      const double new_Y = brLine[x];
      const double new_R = new_Y + V * wv;
      const double new_B = new_Y + U * wu;
      const double new_G = (new_Y - new_R * wr - new_B * wb) * rWg;

      RGB &= 0xFF000000;
      RGB |= uint32_t(qBound(0, int(new_R + 0.5), 255)) << 16;
      RGB |= uint32_t(qBound(0, int(new_G + 0.5), 255)) << 8;
      RGB |= uint32_t(qBound(0, int(new_B + 0.5), 255));
      rgbLine[x] = RGB;
    }
    rgbLine += rgbWpl;
    brLine += brBpl;
  }
}

void requireImageActiveBytesIdentical(const QImage& a, const QImage& b) {
  BOOST_REQUIRE_EQUAL(a.format(), b.format());
  BOOST_REQUIRE(a.size() == b.size());
  const int rowBytes = (a.width() * a.depth() + 7) / 8;
  for (int y = 0; y < a.height(); ++y) {
    BOOST_REQUIRE_EQUAL(std::memcmp(a.constScanLine(y), b.constScanLine(y), static_cast<std::size_t>(rowBytes)), 0);
  }
}

// Compares (A)RGB32 images against an independent reference implementation where FMA contraction
// (e.g. -march=x86-64-v3 / -march=native) can flip a channel by 1 LSB at exact .5 boundaries.
void requireRgb32PixelsClose(const QImage& a, const QImage& b, const int maxChannelDiff = 1) {
  BOOST_REQUIRE_EQUAL(a.format(), b.format());
  BOOST_REQUIRE(a.size() == b.size());
  for (int y = 0; y < a.height(); ++y) {
    const auto* aLine = reinterpret_cast<const uint32_t*>(a.constScanLine(y));
    const auto* bLine = reinterpret_cast<const uint32_t*>(b.constScanLine(y));
    for (int x = 0; x < a.width(); ++x) {
      const uint32_t pa = aLine[x];
      const uint32_t pb = bLine[x];
      BOOST_REQUIRE_EQUAL(qAlpha(pa), qAlpha(pb));
      BOOST_REQUIRE_LE(std::abs(qRed(pa) - qRed(pb)), maxChannelDiff);
      BOOST_REQUIRE_LE(std::abs(qGreen(pa) - qGreen(pb)), maxChannelDiff);
      BOOST_REQUIRE_LE(std::abs(qBlue(pa) - qBlue(pb)), maxChannelDiff);
    }
  }
}
}  // namespace

BOOST_AUTO_TEST_SUITE(ImageprocModulesTestSuite)

BOOST_AUTO_TEST_CASE(color_mixer_integer_and_float_accumulators) {
  {
    GrayColorMixer<uint64_t> intHalf;
    intHalf.add(0, 1);
    intHalf.add(1, 1);
    BOOST_CHECK_EQUAL(intHalf.mix(2), 1);

    GrayColorMixer<float> floatHalf;
    floatHalf.add(0, 1.0f);
    floatHalf.add(1, 1.0f);
    BOOST_CHECK_EQUAL(floatHalf.mix(2.0f), 1);

    GrayColorMixer<uint64_t> intWeighted;
    intWeighted.add(100, 1);
    intWeighted.add(200, 3);
    BOOST_CHECK_EQUAL(intWeighted.mix(4), 175);

    GrayColorMixer<float> floatWeighted;
    floatWeighted.add(100, 1.0f);
    floatWeighted.add(200, 3.0f);
    BOOST_CHECK_EQUAL(floatWeighted.mix(4.0f), 175);
  }

  {
    RgbColorMixer<uint64_t> intRgb;
    intRgb.add(qRgb(10, 100, 200), 1);
    intRgb.add(qRgb(50, 200, 100), 3);
    BOOST_CHECK_EQUAL(intRgb.mix(4), uint32_t(qRgba(40, 175, 125, 0xff)));

    RgbColorMixer<float> floatRgb;
    floatRgb.add(qRgb(10, 100, 200), 1.0f);
    floatRgb.add(qRgb(50, 200, 100), 3.0f);
    BOOST_CHECK_EQUAL(floatRgb.mix(4.0f), uint32_t(qRgba(40, 175, 125, 0xff)));
  }

  {
    ArgbColorMixer<uint64_t> intArgb;
    intArgb.add(qRgba(200, 0, 0, 200), 1);
    intArgb.add(qRgba(0, 0, 100, 0), 3);
    BOOST_CHECK_EQUAL(intArgb.mix(4), uint32_t(qRgba(200, 0, 0, 50)));

    ArgbColorMixer<float> floatArgb;
    floatArgb.add(qRgba(200, 0, 0, 200), 1.0f);
    floatArgb.add(qRgba(0, 0, 100, 0), 3.0f);
    BOOST_CHECK_EQUAL(floatArgb.mix(4.0f), uint32_t(qRgba(200, 0, 0, 50)));

    ArgbColorMixer<uint64_t> intTransparent;
    intTransparent.add(qRgba(12, 34, 56, 0), 2);
    intTransparent.add(qRgba(200, 100, 50, 0), 3);
    BOOST_CHECK_EQUAL(intTransparent.mix(5), 0u);

    ArgbColorMixer<float> floatTransparent;
    floatTransparent.add(qRgba(12, 34, 56, 0), 2.0f);
    floatTransparent.add(qRgba(200, 100, 50, 0), 3.0f);
    BOOST_CHECK_EQUAL(floatTransparent.mix(5.0f), 0u);
  }
}

BOOST_AUTO_TEST_CASE(exact_weight_divisor_matches_integer_division) {
  const uint64_t weights[] = {
      1,    2,    3,     5,     7,     31,      32,      33,      1023,     1024,     1025,
      4095, 4096, 65535, 65536, 65537, 8388606, 8388607, 8388608, 16777215, 16777216, 100000000ULL,
  };
  for (const uint64_t w : weights) {
    const ExactWeightDivisor divisor(w);
    BOOST_REQUIRE_EQUAL(divisor.weight(), w);
    const uint64_t half = w >> 1;
    const auto checkAccum = [&](const uint64_t accum) {
      const uint32_t expected = static_cast<uint32_t>((accum + half) / w);
      BOOST_REQUIRE_EQUAL(divisor.divideRounded(accum), expected);
    };
    checkAccum(0);
    checkAccum(1);
    checkAccum(half);
    checkAccum(w - 1);
    checkAccum(w);
    checkAccum(uint64_t(255) * w);
    for (const uint64_t k : {uint64_t(1), uint64_t(127), uint64_t(128), uint64_t(255)}) {
      const uint64_t boundary = k * w - half;
      if (boundary > 0) {
        checkAccum(boundary - 1);
      }
      checkAccum(boundary);
    }
  }

  for (const uint64_t w : {uint64_t(8388607), uint64_t(8388608), uint64_t(16777215), uint64_t(16777216)}) {
    const ExactWeightDivisor divisor(w);
    const uint64_t w1 = w / 3;
    const uint64_t w2 = w - w1;
    GrayColorMixer<uint64_t> gray;
    gray.add(37, w1);
    gray.add(213, w2);
    BOOST_CHECK_EQUAL(gray.mix(w), gray.mix(divisor));

    RgbColorMixer<uint64_t> rgb;
    rgb.add(qRgb(12, 128, 250), w1);
    rgb.add(qRgb(241, 63, 7), w2);
    BOOST_CHECK_EQUAL(rgb.mix(w), rgb.mix(divisor));
  }
}

BOOST_AUTO_TEST_CASE(integral_image_checks_padding_before_adding_the_border) {
  constexpr int max = std::numeric_limits<int>::max();
  BOOST_CHECK_THROW(IntegralImage<unsigned>(max, 1), std::invalid_argument);
  BOOST_CHECK_THROW(IntegralImage<unsigned>(QSize(1, max)), std::invalid_argument);
  BOOST_CHECK_NO_THROW(IntegralImage<unsigned>(max, 0));
  BOOST_CHECK_NO_THROW(IntegralImage<unsigned>(QSize(0, max)));
}

BOOST_AUTO_TEST_CASE(integral_image_sums_and_empty_dimensions) {
  for (const QSize emptySize : {QSize(0, 5), QSize(5, 0)}) {
    IntegralImage<uint32_t> empty(emptySize);
    empty.beginRow();
    empty.push(7);
    empty.pushRow([](int) { return uint32_t(3); });
    BOOST_CHECK_EQUAL(empty.sum(QRect(0, 0, 1, 1)), 0u);
    BOOST_CHECK_EQUAL(empty.sum(QRect()), 0u);
  }

  // 4x3 grid populated with values 1..12.
  const uint32_t grid[3][4] = {
      {1, 2, 3, 4},
      {5, 6, 7, 8},
      {9, 10, 11, 12},
  };
  IntegralImage<uint32_t> viaPush(4, 3);
  IntegralImage<uint32_t> viaPushRow(4, 3);
  for (int y = 0; y < 3; ++y) {
    viaPush.beginRow();
    for (int x = 0; x < 4; ++x) {
      viaPush.push(grid[y][x]);
    }
    viaPushRow.pushRow([&](int x) { return grid[y][x]; });
  }

  for (const IntegralImage<uint32_t>* ii : {&viaPush, &viaPushRow}) {
    BOOST_CHECK_EQUAL(ii->sum(QRect()), 0u);
    BOOST_CHECK_EQUAL(ii->sum(QRect(0, 0, 1, 1)), 1u);
    BOOST_CHECK_EQUAL(ii->sum(QRect(3, 2, 1, 1)), 12u);
    BOOST_CHECK_EQUAL(ii->sum(QRect(1, 1, 2, 2)), 6u + 7u + 10u + 11u);
    BOOST_CHECK_EQUAL(ii->sum(QRect(0, 0, 4, 1)), 1u + 2u + 3u + 4u);
    BOOST_CHECK_EQUAL(ii->sum(QRect(3, 0, 1, 3)), 4u + 8u + 12u);
    BOOST_CHECK_EQUAL(ii->sum(QRect(0, 0, 4, 3)), 78u);
  }
}

BOOST_AUTO_TEST_CASE(test_background_color_calculator) {
  QImage gray(30, 30, QImage::Format_Indexed8);
  gray.setColorTable(createGrayscalePalette());
  gray.fill(220);
  for (int y = 0; y < 5; ++y) {
    for (int x = 0; x < 5; ++x) {
      gray.setPixel(x, y, 20);
    }
  }
  const QColor grayBg = BackgroundColorCalculator::calcDominantBackgroundColor(gray);
  BOOST_CHECK_CLOSE(static_cast<double>(grayBg.red()), 220.0, 2.0);

  QImage rgb(30, 30, QImage::Format_RGB32);
  rgb.fill(qRgb(240, 230, 220));
  BinaryImage mask(30, 30, BLACK);
  mask.fill(QRect(0, 0, 5, 5), WHITE);
  for (int y = 0; y < 5; ++y) {
    for (int x = 0; x < 5; ++x) {
      rgb.setPixel(x, y, qRgb(10, 10, 10));
    }
  }
  const QColor rgbBg = BackgroundColorCalculator::calcDominantBackgroundColor(rgb, mask);
  BOOST_CHECK_GT(rgbBg.red(), 220);
  BOOST_CHECK_GT(rgbBg.green(), 210);
  BOOST_CHECK_GT(rgbBg.blue(), 200);
}

BOOST_AUTO_TEST_CASE(test_color_segmenter) {
  QImage color(40, 20, QImage::Format_RGB32);
  color.fill(Qt::white);
  BinaryImage mask(40, 20, WHITE);
  for (int y = 4; y < 14; ++y) {
    for (int x = 4; x < 12; ++x) {
      color.setPixel(x, y, qRgb(210, 30, 30));
      mask.setPixel(x, y, BLACK);
    }
    for (int x = 24; x < 32; ++x) {
      color.setPixel(x, y, qRgb(30, 30, 210));
      mask.setPixel(x, y, BLACK);
    }
  }

  const ColorSegmenter segmenter(Dpi(300, 300), 10);
  const QImage segmented = segmenter.segment(mask, color);
  BOOST_REQUIRE(segmented.size() == color.size());
  BOOST_CHECK_EQUAL(segmented.format(), QImage::Format_RGB32);
  BOOST_CHECK_GT(qRed(segmented.pixel(8, 8)), 150);
  BOOST_CHECK_GT(qBlue(segmented.pixel(28, 8)), 150);
  BOOST_CHECK_EQUAL(segmented.pixel(0, 0), qRgb(255, 255, 255));
}

BOOST_AUTO_TEST_CASE(test_influence_map) {
  BinaryImage seeds(21, 21, WHITE);
  seeds.setPixel(2, 10, BLACK);
  seeds.setPixel(18, 10, BLACK);

  const ConnectivityMap cmap(seeds, CONN8);
  BOOST_REQUIRE_EQUAL(cmap.maxLabel(), 2u);
  const uint32_t leftLabel = cmap.data()[10 * cmap.stride() + 2];
  const uint32_t rightLabel = cmap.data()[10 * cmap.stride() + 18];
  BOOST_REQUIRE_NE(leftLabel, rightLabel);

  const InfluenceMap imap(cmap);
  BOOST_CHECK_EQUAL(imap.data()[10 * imap.stride() + 5].label, leftLabel);
  BOOST_CHECK_EQUAL(imap.data()[10 * imap.stride() + 15].label, rightLabel);

  const ConnectivityMap extended(imap);
  BOOST_CHECK_EQUAL(extended.maxLabel(), cmap.maxLabel());
  BOOST_CHECK_EQUAL(extended.data()[10 * extended.stride() + 5], leftLabel);
}

BOOST_AUTO_TEST_CASE(test_morph_gradient_detect) {
  GrayImage flat(QSize(16, 16));
  flat.fill(120);
  const GrayImage flatGrad = morphGradientDetectDarkSide(flat, QSize(3, 3));
  for (int y = 0; y < flatGrad.height(); ++y) {
    for (int x = 0; x < flatGrad.width(); ++x) {
      BOOST_CHECK_EQUAL(flatGrad.data()[y * flatGrad.stride() + x], 0);
    }
  }

  GrayImage step(QSize(16, 16));
  for (int y = 0; y < 16; ++y) {
    uint8_t* line = step.data() + y * step.stride();
    for (int x = 0; x < 16; ++x) {
      line[x] = (x < 8) ? 40 : 200;
    }
  }
  const GrayImage darkSide = morphGradientDetectDarkSide(step, QSize(3, 3));
  const GrayImage lightSide = morphGradientDetectLightSide(step, QSize(3, 3));
  BOOST_CHECK_GT(darkSide.data()[8 * darkSide.stride() + 7], 100);
  BOOST_CHECK_EQUAL(darkSide.data()[8 * darkSide.stride() + 8], 0);
  BOOST_CHECK_GT(lightSide.data()[8 * lightSide.stride() + 8], 100);
  BOOST_CHECK_EQUAL(lightSide.data()[8 * lightSide.stride() + 7], 0);
}

BOOST_AUTO_TEST_CASE(test_upscale_integer_times) {
  BinaryImage src(4, 4, WHITE);
  src.setPixel(1, 2, BLACK);

  const BinaryImage scaled = upscaleIntegerTimes(src, 3, 2);
  BOOST_REQUIRE(scaled.size() == QSize(12, 8));
  BOOST_CHECK_EQUAL(scaled.countBlackPixels(), 6);
  BOOST_CHECK_EQUAL(scaled.getPixel(3, 4), BLACK);
  BOOST_CHECK_EQUAL(scaled.getPixel(5, 5), BLACK);
  BOOST_CHECK_EQUAL(scaled.getPixel(2, 4), WHITE);

  const BinaryImage padded = upscaleIntegerTimes(src, QSize(14, 10), WHITE);
  BOOST_REQUIRE(padded.size() == QSize(14, 10));
  BOOST_CHECK_EQUAL(padded.countBlackPixels(), 6);

  BOOST_CHECK_THROW(upscaleIntegerTimes(src, 0, 2), std::invalid_argument);
  BOOST_CHECK_THROW(upscaleIntegerTimes(src, 2, 0), std::invalid_argument);
  BOOST_CHECK_THROW(upscaleIntegerTimes(src, -1, 2), std::invalid_argument);
  BOOST_CHECK_THROW(upscaleIntegerTimes(src, std::numeric_limits<int>::max(), 1), std::invalid_argument);
  BOOST_CHECK(upscaleIntegerTimes(BinaryImage(), QSize(0, 0), WHITE).isNull());
}

BOOST_AUTO_TEST_CASE(test_draw_over) {
  QImage dst(10, 10, QImage::Format_RGB32);
  dst.fill(qRgb(10, 20, 30));
  QImage src(6, 6, QImage::Format_RGB32);
  src.fill(qRgb(200, 150, 100));

  drawOver(dst, QRect(2, 3, 4, 4), src, QRect(1, 1, 4, 4));
  BOOST_CHECK_EQUAL(dst.pixel(2, 3), qRgb(200, 150, 100));
  BOOST_CHECK_EQUAL(dst.pixel(5, 6), qRgb(200, 150, 100));
  BOOST_CHECK_EQUAL(dst.pixel(1, 3), qRgb(10, 20, 30));
  BOOST_CHECK_EQUAL(dst.pixel(6, 6), qRgb(10, 20, 30));

  // Controlled external buffers with distinct row pitches, positive left margins,
  // and rects reaching the bottom row of both source and destination.
  struct DrawOverPitchCase {
    QImage::Format format;
    int bytesPerPixel;
    int dstWidth;
    int dstHeight;
    int dstBpl;
    QRect dstRect;
    int srcWidth;
    int srcHeight;
    int srcBpl;
    QRect srcRect;
  };

  const DrawOverPitchCase cases[] = {
      // 8-bit tightly packed bottom-edge case (different pitches, interior right edge).
      {QImage::Format_Indexed8, 1, 12, 5, 12, QRect(3, 2, 4, 3), 8, 4, 8, QRect(2, 1, 4, 3)},
      // 8-bit tightly packed bottom-right-edge case.
      {QImage::Format_Indexed8, 1, 12, 5, 12, QRect(5, 2, 7, 3), 8, 4, 8, QRect(1, 1, 7, 3)},
      // 8-bit with distinct extra padding on destination and source.
      {QImage::Format_Indexed8, 1, 9, 5, 20, QRect(2, 2, 5, 3), 7, 4, 12, QRect(1, 1, 5, 3)},
      // 32-bit tightly packed bottom-edge case (different pitches, interior right edge).
      {QImage::Format_RGB32, 4, 7, 5, 28, QRect(2, 2, 3, 3), 5, 4, 20, QRect(1, 1, 3, 3)},
      // 32-bit tightly packed bottom-right-edge case.
      {QImage::Format_RGB32, 4, 7, 5, 28, QRect(3, 2, 4, 3), 5, 4, 20, QRect(1, 1, 4, 3)},
      // 32-bit with distinct extra padding on destination and source.
      {QImage::Format_RGB32, 4, 7, 5, 40, QRect(1, 2, 4, 3), 5, 4, 28, QRect(1, 1, 4, 3)},
  };

  for (const DrawOverPitchCase& c : cases) {
    BOOST_REQUIRE_NE(c.dstBpl, c.srcBpl);
    BOOST_REQUIRE_GT(c.dstRect.left(), 0);
    BOOST_REQUIRE_GT(c.srcRect.left(), 0);
    BOOST_REQUIRE_EQUAL(c.dstRect.bottom(), c.dstHeight - 1);
    BOOST_REQUIRE_EQUAL(c.srcRect.bottom(), c.srcHeight - 1);

    std::vector<uint8_t> dstBuf(static_cast<std::size_t>(c.dstBpl) * static_cast<std::size_t>(c.dstHeight), 0xA5u);
    std::vector<uint8_t> srcBuf(static_cast<std::size_t>(c.srcBpl) * static_cast<std::size_t>(c.srcHeight), 0x5Au);

    for (int y = 0; y < c.dstHeight; ++y) {
      const std::size_t rowOff = static_cast<std::size_t>(y) * static_cast<std::size_t>(c.dstBpl);
      for (int b = 0; b < c.dstWidth * c.bytesPerPixel; ++b) {
        dstBuf[rowOff + static_cast<std::size_t>(b)] = static_cast<uint8_t>((17 + y * 31 + b * 7) & 0xFF);
      }
    }
    for (int y = 0; y < c.srcHeight; ++y) {
      const std::size_t rowOff = static_cast<std::size_t>(y) * static_cast<std::size_t>(c.srcBpl);
      for (int b = 0; b < c.srcWidth * c.bytesPerPixel; ++b) {
        srcBuf[rowOff + static_cast<std::size_t>(b)] = static_cast<uint8_t>((129 + y * 23 + b * 11) & 0xFF);
      }
    }

    std::vector<uint8_t> expectedDst = dstBuf;
    const std::vector<uint8_t> expectedSrc = srcBuf;
    const std::size_t copyBytes
        = static_cast<std::size_t>(c.srcRect.width()) * static_cast<std::size_t>(c.bytesPerPixel);
    const std::size_t dstLeftBytes
        = static_cast<std::size_t>(c.dstRect.left()) * static_cast<std::size_t>(c.bytesPerPixel);
    const std::size_t srcLeftBytes
        = static_cast<std::size_t>(c.srcRect.left()) * static_cast<std::size_t>(c.bytesPerPixel);
    for (int y = 0; y < c.srcRect.height(); ++y) {
      const std::size_t dstOff
          = static_cast<std::size_t>(c.dstRect.top() + y) * static_cast<std::size_t>(c.dstBpl) + dstLeftBytes;
      const std::size_t srcOff
          = static_cast<std::size_t>(c.srcRect.top() + y) * static_cast<std::size_t>(c.srcBpl) + srcLeftBytes;
      std::memcpy(expectedDst.data() + dstOff, expectedSrc.data() + srcOff, copyBytes);
    }

    QImage extDst(dstBuf.data(), c.dstWidth, c.dstHeight, c.dstBpl, c.format);
    QImage extSrc(srcBuf.data(), c.srcWidth, c.srcHeight, c.srcBpl, c.format);
    if (c.format == QImage::Format_Indexed8) {
      const QList<QRgb> palette = createGrayscalePalette();
      extDst.setColorTable(palette);
      extSrc.setColorTable(palette);
    }
    BOOST_REQUIRE_EQUAL(extDst.bytesPerLine(), c.dstBpl);
    BOOST_REQUIRE_EQUAL(extSrc.bytesPerLine(), c.srcBpl);

    drawOver(extDst, c.dstRect, extSrc, c.srcRect);
    // Re-verify external buffers were not detached and match byte-for-byte including neighbors and padding.
    BOOST_CHECK(extDst.constBits() == dstBuf.data());
    BOOST_CHECK(extSrc.constBits() == srcBuf.data());
    BOOST_TEST(dstBuf == expectedDst, boost::test_tools::per_element());
    BOOST_TEST(srcBuf == expectedSrc, boost::test_tools::per_element());
  }

  // Shared QImage destination must detach without modifying the source copy.
  {
    QImage original(6, 5, QImage::Format_RGB32);
    for (int y = 0; y < original.height(); ++y) {
      auto* line = reinterpret_cast<uint32_t*>(original.scanLine(y));
      for (int x = 0; x < original.width(); ++x) {
        line[x] = qRgb((x * 37) & 0xFF, (y * 53) & 0xFF, ((x + y) * 29) & 0xFF);
      }
    }
    const QImage snapshot = original.copy();
    QImage sharedDst = original;
    QImage expected = snapshot.copy();
    const QRect dstRect(2, 2, 3, 3);
    const QRect srcRect(1, 1, 3, 3);
    for (int y = 0; y < srcRect.height(); ++y) {
      for (int x = 0; x < srcRect.width(); ++x) {
        expected.setPixel(dstRect.left() + x, dstRect.top() + y, snapshot.pixel(srcRect.left() + x, srcRect.top() + y));
      }
    }

    drawOver(sharedDst, dstRect, original, srcRect);
    requireImageActiveBytesIdentical(snapshot, original);
    requireImageActiveBytesIdentical(expected, sharedDst);
  }
}

BOOST_AUTO_TEST_CASE(test_adjust_brightness_and_color_interpolation) {
  QImage rgb(4, 4, QImage::Format_RGB32);
  rgb.fill(qRgb(100, 120, 140));
  QImage target(4, 4, QImage::Format_Indexed8);
  target.setColorTable(createGrayscalePalette());
  target.fill(200);

  adjustBrightnessGrayscale(rgb, target);
  const QRgb brightened = rgb.pixel(0, 0);
  BOOST_CHECK_GT(qRed(brightened), 100);
  BOOST_CHECK_GT(qGreen(brightened), 120);
  BOOST_CHECK_GT(qBlue(brightened), 140);

  const QColor from(0, 100, 200);
  const QColor to(100, 200, 0);
  const QColor c0 = colorInterpolation(from, to, 0.0);
  const QColor c1 = colorInterpolation(from, to, 1.0);
  const QColor mid = colorInterpolation(from, to, 0.5);
  BOOST_CHECK_EQUAL(c0.red(), 0);
  BOOST_CHECK_EQUAL(c0.green(), 100);
  BOOST_CHECK_EQUAL(c0.blue(), 200);
  BOOST_CHECK_EQUAL(c1.red(), 100);
  BOOST_CHECK_EQUAL(c1.green(), 200);
  BOOST_CHECK_EQUAL(c1.blue(), 0);
  BOOST_CHECK_EQUAL(mid.red(), 50);
  BOOST_CHECK_EQUAL(mid.green(), 150);
  BOOST_CHECK_EQUAL(mid.blue(), 100);
}

BOOST_AUTO_TEST_CASE(test_adjust_brightness_multithread_and_edge_cases) {
  // Odd width triggers row padding in Indexed8 brightness; height >= 4 * 32 ensures 4 slices with 4 threads.
  const int width = 131;
  const int height = 193;
  BOOST_REQUIRE_GE(height / 32, 4);

  const QImage brightness = makeDeterministicBrightnessImage(width, height, 0xB8170001u);
  BOOST_REQUIRE_GT(brightness.bytesPerLine(), brightness.width());

  for (const bool withAlpha : {false, true}) {
    const QImage base = makeDeterministicColorImage(width, height, withAlpha, withAlpha ? 0xA1FA0002u : 0xC0100003u);

    for (const bool useYuv : {false, true}) {
      const double wr = useYuv ? 0.299 : (11.0 / 32.0);
      const double wb = useYuv ? 0.114 : (5.0 / 32.0);
      const auto runAdjust = [useYuv](QImage& img, const QImage& br) {
        if (useYuv) {
          adjustBrightnessYUV(img, br);
        } else {
          adjustBrightnessGrayscale(img, br);
        }
      };

      QImage ref = base.copy();
      referenceAdjustBrightnessSerial(ref, brightness, wr, wb);

      QImage out1 = base.copy();
      {
        ScopedThreadLimit limit1(1);
        runAdjust(out1, brightness);
      }
      requireRgb32PixelsClose(ref, out1);

      QImage out4 = base.copy();
      {
        ScopedThreadLimit limit4(4);
        runAdjust(out4, brightness);
      }
      requireImageActiveBytesIdentical(out1, out4);

      QImage out4Scoped = base.copy();
      {
        ScopedThreadLimit limit4(4);
        ThreadBudget::TaskScope scope;
        runAdjust(out4Scoped, brightness);
      }
      requireImageActiveBytesIdentical(out1, out4Scoped);

      if (withAlpha) {
        for (int y = 0; y < height; ++y) {
          const auto* srcLine = reinterpret_cast<const uint32_t*>(base.constScanLine(y));
          const auto* dstLine = reinterpret_cast<const uint32_t*>(out4.constScanLine(y));
          for (int x = 0; x < width; ++x) {
            BOOST_REQUIRE_EQUAL(qAlpha(dstLine[x]), qAlpha(srcLine[x]));
          }
        }
      }
    }
  }

  // Small and odd dimensions across the minPerSlice=32 boundary (1 vs 2 slices).
  for (const int w : {1, 3, 17}) {
    for (const int h : {1, 31, 32, 63, 64, 65}) {
      const QImage br = makeDeterministicBrightnessImage(w, h, static_cast<uint32_t>(w * 1000 + h));
      for (const bool withAlpha : {false, true}) {
        const QImage src = makeDeterministicColorImage(w, h, withAlpha, static_cast<uint32_t>(w * 2000 + h));
        QImage ref = src.copy();
        referenceAdjustBrightnessSerial(ref, br, 11.0 / 32.0, 5.0 / 32.0);
        QImage out1 = src.copy();
        QImage out4 = src.copy();
        {
          ScopedThreadLimit limit1(1);
          adjustBrightnessGrayscale(out1, br);
        }
        {
          ScopedThreadLimit limit4(4);
          adjustBrightnessGrayscale(out4, br);
        }
        requireRgb32PixelsClose(ref, out1);
        requireImageActiveBytesIdentical(out1, out4);
      }
    }
  }

  // Shared QImage data must detach before workers so the original copy remains untouched.
  {
    ScopedThreadLimit limit4(4);
    const QImage original = makeDeterministicColorImage(width, height, true, 0x54A8ED01u);
    const QImage snapshot = original.copy();
    QImage sharedCopy = original;
    QImage ref = original.copy();
    referenceAdjustBrightnessSerial(ref, brightness, 11.0 / 32.0, 5.0 / 32.0);
    QImage serialOut = original.copy();
    {
      ScopedThreadLimit limit1(1);
      adjustBrightnessGrayscale(serialOut, brightness);
    }

    adjustBrightnessGrayscale(sharedCopy, brightness);
    requireImageActiveBytesIdentical(snapshot, original);
    requireImageActiveBytesIdentical(serialOut, sharedCopy);
    requireRgb32PixelsClose(ref, sharedCopy);
  }

  // Disjoint externally backed QImages with custom extra row strides.
  {
    ScopedThreadLimit limit4(4);
    const int extW = 73;
    const int extH = 140;
    const int rgbStride = extW * 4 + 16;
    const int brStride = extW + 19;
    std::vector<uint8_t> rgbBuf(static_cast<std::size_t>(rgbStride) * extH, 0xCCu);
    std::vector<uint8_t> brBuf(static_cast<std::size_t>(brStride) * extH, 0xAAu);
    const QImage srcRgb = makeDeterministicColorImage(extW, extH, true, 0xE7100001u);
    const QImage srcBr = makeDeterministicBrightnessImage(extW, extH, 0xE7100002u);
    for (int y = 0; y < extH; ++y) {
      std::memcpy(rgbBuf.data() + static_cast<std::size_t>(y) * rgbStride, srcRgb.constScanLine(y),
                  static_cast<std::size_t>(extW) * 4u);
      std::memcpy(brBuf.data() + static_cast<std::size_t>(y) * brStride, srcBr.constScanLine(y),
                  static_cast<std::size_t>(extW));
    }
    QImage extRgb(rgbBuf.data(), extW, extH, rgbStride, QImage::Format_ARGB32);
    QImage extBr(brBuf.data(), extW, extH, brStride, QImage::Format_Indexed8);
    extBr.setColorTable(createGrayscalePalette());

    QImage ref = srcRgb.copy();
    referenceAdjustBrightnessSerial(ref, srcBr, 0.299, 0.114);
    QImage serialOut = srcRgb.copy();
    {
      ScopedThreadLimit limit1(1);
      adjustBrightnessYUV(serialOut, srcBr);
    }
    adjustBrightnessYUV(extRgb, extBr);
    requireImageActiveBytesIdentical(serialOut, extRgb);
    requireRgb32PixelsClose(ref, extRgb);
  }

  // Overlapping externally backed QImages must fall back to serial and preserve exact row-by-row output.
  {
    ScopedThreadLimit limit4(4);
    const int ovW = 64;
    const int ovH = 140;
    const int rgbStride = ovW * 4;
    const int brStride = ovW;
    std::vector<uint8_t> sharedBuf(static_cast<std::size_t>(rgbStride) * ovH, 0u);
    std::mt19937 rng(0x0A1A9001u);
    for (uint8_t& byte : sharedBuf) {
      byte = static_cast<uint8_t>(rng() & 0xFFu);
    }
    std::vector<uint8_t> serialBuf = sharedBuf;
    std::vector<uint8_t> refBuf = sharedBuf;

    QImage ovRgb(sharedBuf.data(), ovW, ovH, rgbStride, QImage::Format_RGB32);
    QImage ovBr(sharedBuf.data() + static_cast<std::size_t>(rgbStride) * 16u, ovW, ovH, brStride,
                QImage::Format_Indexed8);
    ovBr.setColorTable(createGrayscalePalette());

    QImage serialRgb(serialBuf.data(), ovW, ovH, rgbStride, QImage::Format_RGB32);
    QImage serialBr(serialBuf.data() + static_cast<std::size_t>(rgbStride) * 16u, ovW, ovH, brStride,
                    QImage::Format_Indexed8);
    serialBr.setColorTable(createGrayscalePalette());

    QImage refRgb(refBuf.data(), ovW, ovH, rgbStride, QImage::Format_RGB32);
    QImage refBr(refBuf.data() + static_cast<std::size_t>(rgbStride) * 16u, ovW, ovH, brStride,
                 QImage::Format_Indexed8);
    refBr.setColorTable(createGrayscalePalette());

    referenceAdjustBrightnessSerial(refRgb, refBr, 11.0 / 32.0, 5.0 / 32.0);
    {
      ScopedThreadLimit limit1(1);
      adjustBrightnessGrayscale(serialRgb, serialBr);
    }
    adjustBrightnessGrayscale(ovRgb, ovBr);
    requireImageActiveBytesIdentical(serialRgb, ovRgb);
    requireRgb32PixelsClose(refRgb, ovRgb);
  }

  // Invalid inputs must throw std::invalid_argument even with 4 threads.
  {
    ScopedThreadLimit limit4(4);
    QImage validRgb(8, 8, QImage::Format_RGB32);
    validRgb.fill(qRgb(10, 20, 30));
    QImage validBr(8, 8, QImage::Format_Indexed8);
    validBr.setColorTable(createGrayscalePalette());
    validBr.fill(100);

    QImage nullImg;
    BOOST_CHECK_THROW(adjustBrightnessGrayscale(nullImg, validBr), std::invalid_argument);
    QImage wrongRgbFmt(8, 8, QImage::Format_Indexed8);
    wrongRgbFmt.setColorTable(createGrayscalePalette());
    BOOST_CHECK_THROW(adjustBrightnessGrayscale(wrongRgbFmt, validBr), std::invalid_argument);

    QImage wrongBrFmt(8, 8, QImage::Format_RGB32);
    BOOST_CHECK_THROW(adjustBrightnessGrayscale(validRgb, wrongBrFmt), std::invalid_argument);

    QImage nonGrayBr(8, 8, QImage::Format_Indexed8);
    nonGrayBr.setColorTable({qRgb(255, 0, 0), qRgb(0, 255, 0)});
    BOOST_CHECK_THROW(adjustBrightnessGrayscale(validRgb, nonGrayBr), std::invalid_argument);

    QImage wrongSizeBr(8, 9, QImage::Format_Indexed8);
    wrongSizeBr.setColorTable(createGrayscalePalette());
    BOOST_CHECK_THROW(adjustBrightnessGrayscale(validRgb, wrongSizeBr), std::invalid_argument);

    const double qnan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    BOOST_CHECK_THROW(adjustBrightness(validRgb, validBr, qnan, 0.1), std::invalid_argument);
    BOOST_CHECK_THROW(adjustBrightness(validRgb, validBr, 0.3, inf), std::invalid_argument);
    BOOST_CHECK_THROW(adjustBrightness(validRgb, validBr, 0.5, 0.5), std::invalid_argument);  // wg == 0
    BOOST_CHECK_THROW(adjustBrightness(validRgb, validBr, 0.2, 1.0), std::invalid_argument);  // wu == 0
    BOOST_CHECK_THROW(adjustBrightness(validRgb, validBr, 1.0, 0.2), std::invalid_argument);  // wv == 0
  }
}

BOOST_AUTO_TEST_CASE(test_binary_threshold_otsu_and_peak) {
  QImage gray(40, 20, QImage::Format_Indexed8);
  gray.setColorTable(createGrayscalePalette());
  for (int y = 0; y < 20; ++y) {
    for (int x = 0; x < 40; ++x) {
      gray.setPixel(x, y, (x < 20) ? 30 : 220);
    }
  }

  const int otsu = BinaryThreshold::otsuThreshold(gray);
  const int peak = BinaryThreshold::peakThreshold(gray);
  BOOST_CHECK_GT(otsu, 30);
  BOOST_CHECK_LE(otsu, 220);
  BOOST_CHECK_GT(peak, 30);
  BOOST_CHECK_LE(peak, 220);
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
