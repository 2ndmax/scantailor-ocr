// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <Grayscale.h>
#include <ThreadBudget.h>
#include <Transform.h>

#include <QImage>
#include <QSize>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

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

GrayImage makeDeterministicGray(const int width, const int height) {
  GrayImage img(QSize(width, height));
  std::mt19937 rng(0x5A0F1234u);
  for (int y = 0; y < height; ++y) {
    uint8_t* line = img.data() + static_cast<std::ptrdiff_t>(y) * img.stride();
    for (int x = 0; x < width; ++x) {
      line[x] = static_cast<uint8_t>((rng() + x * 3u + y * 5u) & 0xFFu);
    }
  }
  img.setDotsPerMeterX(11811);
  img.setDotsPerMeterY(11811);
  return img;
}

QImage makeDeterministicIndexedGray(const int width, const int height) {
  QImage img(width, height, QImage::Format_Indexed8);
  QList<QRgb> table(256);
  for (int i = 0; i < 256; ++i) {
    table[i] = qRgb(i, i, i);
  }
  img.setColorTable(table);
  img.setDotsPerMeterX(11811);
  img.setDotsPerMeterY(11811);
  std::mt19937 rng(0x5A0F5678u);
  for (int y = 0; y < height; ++y) {
    auto* line = img.scanLine(y);
    for (int x = 0; x < width; ++x) {
      line[x] = static_cast<uchar>((rng() + x * 7u + y * 3u) & 0xFFu);
    }
  }
  return img;
}

QImage makeDeterministicColor(const int width, const int height, const bool withAlpha) {
  QImage img(width, height, withAlpha ? QImage::Format_ARGB32 : QImage::Format_RGB32);
  img.setDotsPerMeterX(11811);
  img.setDotsPerMeterY(11811);
  std::mt19937 rng(withAlpha ? 0xA1FA1234u : 0xC0105678u);
  for (int y = 0; y < height; ++y) {
    auto* line = reinterpret_cast<uint32_t*>(img.scanLine(y));
    for (int x = 0; x < width; ++x) {
      const int r = static_cast<int>((rng() + x) & 0xFFu);
      const int g = static_cast<int>((rng() + y) & 0xFFu);
      const int b = static_cast<int>(rng() & 0xFFu);
      int a = 0xFF;
      if (withAlpha) {
        const int selector = (x + y * 3) % 7;
        a = (selector == 0) ? 0 : ((selector == 1) ? 0xFF : static_cast<int>(1u + (rng() % 254u)));
      }
      line[x] = qRgba(r, g, b, a);
    }
  }
  return img;
}

void requireImagesIdentical(const QImage& a, const QImage& b) {
  BOOST_REQUIRE_EQUAL(a.format(), b.format());
  BOOST_REQUIRE(a.size() == b.size());
  BOOST_REQUIRE_EQUAL(a.dotsPerMeterX(), b.dotsPerMeterX());
  BOOST_REQUIRE_EQUAL(a.dotsPerMeterY(), b.dotsPerMeterY());
  const int rowBytes = (a.width() * a.depth() + 7) / 8;
  for (int y = 0; y < a.height(); ++y) {
    BOOST_REQUIRE_EQUAL(std::memcmp(a.constScanLine(y), b.constScanLine(y), static_cast<std::size_t>(rowBytes)), 0);
  }
}

void requireGrayIdentical(const GrayImage& a, const GrayImage& b) {
  BOOST_REQUIRE(a.size() == b.size());
  BOOST_REQUIRE_EQUAL(a.dotsPerMeterX(), b.dotsPerMeterX());
  BOOST_REQUIRE_EQUAL(a.dotsPerMeterY(), b.dotsPerMeterY());
  for (int y = 0; y < a.height(); ++y) {
    const uint8_t* lineA = a.data() + static_cast<std::ptrdiff_t>(y) * a.stride();
    const uint8_t* lineB = b.data() + static_cast<std::ptrdiff_t>(y) * b.stride();
    BOOST_REQUIRE_EQUAL(std::memcmp(lineA, lineB, static_cast<std::size_t>(a.width())), 0);
  }
}
}  // namespace

BOOST_AUTO_TEST_SUITE(TransformTestSuite)

BOOST_AUTO_TEST_CASE(test_null_image) {
  const QImage nullImg;
  const QTransform nullXform;
  const QRect unitRect(0, 0, 1, 1);
  const QColor bgcolor(0xff, 0xff, 0xff);
  const OutsidePixels outsidePixels(OutsidePixels::assumeColor(bgcolor));
  BOOST_CHECK(transformToGray(nullImg, nullXform, unitRect, outsidePixels).isNull());
}

BOOST_AUTO_TEST_CASE(test_fractional_clipping_preserves_coverage) {
  QImage src(2, 2, QImage::Format_RGB32);
  src.fill(qRgb(160, 80, 40));
  const auto shift = QTransform::fromTranslate(0.5, 0.5);
  const QRect bounds(0, 0, 3, 3);
  const QImage blended = transform(src, shift, bounds, OutsidePixels::assumeColor(Qt::black));
  const QImage weak = transform(src, shift, bounds, OutsidePixels::assumeWeakColor(Qt::black));
  for (int y = 0; y < 3; ++y) {
    for (int x = 0; x < 3; ++x) {
      const int divisor = (x == 1 ? 1 : 2) * (y == 1 ? 1 : 2);
      BOOST_CHECK_EQUAL(blended.pixel(x, y), qRgb(160 / divisor, 80 / divisor, 40 / divisor));
      BOOST_CHECK_EQUAL(weak.pixel(x, y), src.pixel(0, 0));
    }
  }
}

BOOST_AUTO_TEST_CASE(test_footprint_touching_the_image_boundary_is_outside) {
  QImage src(2, 2, QImage::Format_RGB32);
  src.fill(Qt::white);
  const QRect bounds(-1, -1, 4, 4);
  const auto solid = transform(src, QTransform(), bounds, OutsidePixels::assumeColor(Qt::red));
  const auto nearest = transform(src, QTransform(), bounds, OutsidePixels::assumeWeakNearest());
  for (int y = 0; y < bounds.height(); ++y) {
    for (int x = 0; x < bounds.width(); ++x) {
      const bool inside = src.rect().contains(bounds.topLeft() + QPoint(x, y));
      BOOST_CHECK_EQUAL(solid.pixel(x, y), QColor(inside ? Qt::white : Qt::red).rgb());
      BOOST_CHECK_EQUAL(nearest.pixel(x, y), QColor(Qt::white).rgb());
    }
  }
}

BOOST_AUTO_TEST_CASE(test_random_image) {
  GrayImage img(QSize(100, 100));
  uint8_t* line = img.data();
  std::mt19937 rng(0x5CA1E006u);
  for (int y = 0; y < img.height(); ++y) {
    for (int x = 0; x < img.width(); ++x) {
      line[x] = static_cast<uint8_t>(rng() % 256u);
    }
    line += img.stride();
  }

  const QColor bgcolor(0xff, 0xff, 0xff);
  const OutsidePixels outsidePixels(OutsidePixels::assumeColor(bgcolor));

  const QTransform nullXform;
  BOOST_CHECK(transformToGray(img, nullXform, img.rect(), outsidePixels) == img);
}

BOOST_AUTO_TEST_CASE(test_transparent_gray_palette_keeps_alpha) {
  // A gray palette with a transparent entry: allGray() is true, but the alpha must not get lost.
  QImage img(2, 1, QImage::Format_Indexed8);
  img.setColorTable({qRgba(0, 0, 0, 0), qRgb(255, 255, 255)});
  img.setPixel(0, 0, 0);
  img.setPixel(1, 0, 1);

  const OutsidePixels outsidePixels(OutsidePixels::assumeColor(QColor(0xff, 0xff, 0xff)));
  const QImage dst(transform(img, QTransform(), img.rect(), outsidePixels));

  BOOST_REQUIRE(dst.hasAlphaChannel());
  BOOST_CHECK_EQUAL(qAlpha(dst.pixel(0, 0)), 0);
  BOOST_CHECK_EQUAL(qAlpha(dst.pixel(1, 0)), 0xff);
  BOOST_CHECK_EQUAL(qGray(dst.pixel(1, 0)), 0xff);
}

BOOST_AUTO_TEST_CASE(test_large_downscale_does_not_overflow) {
  const OutsidePixels outsidePixels(OutsidePixels::assumeColor(QColor(255, 255, 255)));
  const QTransform scaleXform(QTransform::fromScale(1.0 / 150.0, 1.0 / 150.0));
  const QRect dstRect(0, 0, 2, 2);

  GrayImage graySrc(QSize(300, 300));
  graySrc.fill(255);
  const GrayImage grayDst(transformToGray(graySrc, scaleXform, dstRect, outsidePixels));
  for (int y = 0; y < grayDst.height(); ++y) {
    for (int x = 0; x < grayDst.width(); ++x) {
      BOOST_REQUIRE_EQUAL(int(grayDst.data()[y * grayDst.stride() + x]), 255);
    }
  }

  QImage rgbSrc(300, 300, QImage::Format_RGB32);
  rgbSrc.fill(qRgb(255, 255, 255));
  const QImage rgbDst(transform(rgbSrc, scaleXform, dstRect, outsidePixels));
  for (int y = 0; y < rgbDst.height(); ++y) {
    for (int x = 0; x < rgbDst.width(); ++x) {
      BOOST_REQUIRE_EQUAL(rgbDst.pixel(x, y), qRgb(255, 255, 255));
    }
  }
}

BOOST_AUTO_TEST_CASE(test_transform_rejects_singular_and_handles_extreme_zoom) {
  GrayImage src(QSize(16, 16));
  src.fill(200);
  const OutsidePixels outsidePixels(OutsidePixels::assumeColor(QColor(255, 255, 255)));

  const QTransform singular(0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
  BOOST_CHECK_THROW(transformToGray(src, singular, QRect(0, 0, 8, 8), outsidePixels), std::invalid_argument);
  BOOST_CHECK_THROW(transform(src.toQImage(), singular, QRect(0, 0, 8, 8), outsidePixels), std::invalid_argument);

  const GrayImage zoomedOut = transformToGray(src, QTransform::fromScale(1e-9, 1e-9), QRect(0, 0, 4, 4), outsidePixels);
  BOOST_CHECK(zoomedOut.size() == QSize(4, 4));

  const GrayImage farTranslated
      = transformToGray(src, QTransform::fromTranslate(1e9, 1e9), QRect(0, 0, 4, 4), outsidePixels);
  BOOST_CHECK(farTranslated.size() == QSize(4, 4));
  BOOST_CHECK_EQUAL(int(farTranslated.data()[0]), 255);
}

BOOST_AUTO_TEST_CASE(test_geometric_translation_rotation_and_scale) {
  QImage src(4, 4, QImage::Format_RGB32);
  src.fill(qRgb(20, 40, 60));
  src.setPixel(1, 0, qRgb(200, 10, 10));

  const QImage translated = transform(src, QTransform::fromTranslate(2.0, 1.0), QRect(0, 0, 6, 5),
                                      OutsidePixels::assumeColor(QColor(255, 255, 255)));
  BOOST_CHECK_EQUAL(translated.pixel(3, 1), qRgb(200, 10, 10));
  BOOST_CHECK_EQUAL(translated.pixel(0, 0), qRgb(255, 255, 255));

  const QImage nearestTranslated
      = transform(src, QTransform::fromTranslate(2.0, 1.0), QRect(0, 0, 6, 5), OutsidePixels::assumeWeakNearest());
  BOOST_CHECK_EQUAL(nearestTranslated.pixel(0, 0), qRgb(20, 40, 60));

  // 90 deg clockwise around origin maps (1, 0) -> (0, 1); shift by +3 in y into [0, 4)x[0, 4).
  GrayImage graySrc(QSize(4, 4));
  graySrc.fill(50);
  graySrc.data()[0 * graySrc.stride() + 1] = 220;
  const GrayImage rotated = transformToGray(graySrc, QTransform().rotate(90.0), QRect(-3, 0, 4, 4),
                                            OutsidePixels::assumeColor(QColor(0, 0, 0)));
  BOOST_CHECK_EQUAL(int(rotated.data()[1 * rotated.stride() + 2]), 220);

  const GrayImage upscaled = transformToGray(graySrc, QTransform::fromScale(2.0, 2.0), QRect(0, 0, 8, 8),
                                             OutsidePixels::assumeWeakNearest(), QSizeF(0.1, 0.1));
  BOOST_CHECK_EQUAL(int(upscaled.data()[0 * upscaled.stride() + 2]), 220);
  BOOST_CHECK_EQUAL(int(upscaled.data()[1 * upscaled.stride() + 3]), 220);
  BOOST_CHECK_EQUAL(int(upscaled.data()[4 * upscaled.stride() + 4]), 50);
}

BOOST_AUTO_TEST_CASE(test_multithread_identity_gray_rgb_alpha) {
  const int expectedSlices = std::min(std::min(4, ThreadBudget::availableThreads()), 161 / 32);
  BOOST_REQUIRE_GE(expectedSlices, ThreadBudget::availableThreads() >= 2 ? 2 : 1);

  const GrayImage graySrc = makeDeterministicGray(259, 317);
  BOOST_REQUIRE_GT(graySrc.stride(), graySrc.width());
  const QImage indexedSrc = makeDeterministicIndexedGray(259, 317);
  BOOST_REQUIRE_GT(indexedSrc.bytesPerLine(), indexedSrc.width());
  const QImage rgbSrc = makeDeterministicColor(257, 313, false);
  const QImage argbSrc = makeDeterministicColor(257, 313, true);

  const std::vector<QTransform> xforms{
      QTransform().translate(17.3, -11.7).rotate(7.25),
      QTransform().scale(0.41, 0.37).rotate(-3.5).translate(5.2, 8.4),
  };
  const std::vector<QRect> dstRects{
      QRect(-13, -19, 131, 193),
      QRect(-7, -9, 133, 161),
  };
  const std::vector<OutsidePixels> opaqueOutside{
      OutsidePixels::assumeColor(QColor(210, 210, 210)),
      OutsidePixels::assumeWeakColor(QColor(30, 30, 30)),
      OutsidePixels::assumeWeakNearest(),
  };
  const std::vector<OutsidePixels> alphaOutside{
      OutsidePixels::assumeColor(QColor(180, 90, 40, 128)),
      OutsidePixels::assumeWeakColor(QColor(20, 60, 200, 96)),
      OutsidePixels::assumeWeakNearest(),
  };

  for (size_t i = 0; i < xforms.size(); ++i) {
    const QTransform& xform = xforms[i];
    const QRect& dstRect = dstRects[i];
    // Confirm the height is large enough for parallelFor(..., minPerSlice = 32) to split into multiple slices.
    BOOST_REQUIRE_GE(dstRect.height() / 32, 4);

    for (const OutsidePixels& outside : opaqueOutside) {
      GrayImage gray1, gray4, gray4InScope;
      QImage idx1, idx4, rgb1, rgb4, rgb4InScope;
      {
        const ScopedThreadLimit one(1);
        gray1 = transformToGray(graySrc, xform, dstRect, outside);
        idx1 = transform(indexedSrc, xform, dstRect, outside);
        rgb1 = transform(rgbSrc, xform, dstRect, outside);
      }
      {
        const ScopedThreadLimit four(4);
        gray4 = transformToGray(graySrc, xform, dstRect, outside);
        idx4 = transform(indexedSrc, xform, dstRect, outside);
        rgb4 = transform(rgbSrc, xform, dstRect, outside);
        const ThreadBudget::TaskScope scope;
        gray4InScope = transformToGray(graySrc, xform, dstRect, outside);
        rgb4InScope = transform(rgbSrc, xform, dstRect, outside);
      }

      BOOST_REQUIRE_GT(gray1.stride(), gray1.width());
      BOOST_REQUIRE_GT(idx1.bytesPerLine(), idx1.width());
      requireGrayIdentical(gray1, gray4);
      requireGrayIdentical(gray1, gray4InScope);
      requireImagesIdentical(idx1, idx4);
      requireImagesIdentical(rgb1, rgb4);
      requireImagesIdentical(rgb1, rgb4InScope);
    }

    for (const OutsidePixels& outside : alphaOutside) {
      QImage argb1, argb4, argb4InScope;
      {
        const ScopedThreadLimit one(1);
        argb1 = transform(argbSrc, xform, dstRect, outside);
      }
      {
        const ScopedThreadLimit four(4);
        argb4 = transform(argbSrc, xform, dstRect, outside);
        const ThreadBudget::TaskScope scope;
        argb4InScope = transform(argbSrc, xform, dstRect, outside);
      }
      requireImagesIdentical(argb1, argb4);
      requireImagesIdentical(argb1, argb4InScope);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_transform_preserves_source_resolution_on_invalid_axes) {
  QImage src = makeDeterministicColor(8, 8, false);
  src.setDotsPerMeterY(9000);
  const auto outside = OutsidePixels::assumeColor(Qt::white);
  const QTransform invalidTranslation(1.0, 0.0, 0.0, 1.0, std::numeric_limits<double>::quiet_NaN(), 0.0);
  const GrayImage gray = transformToGray(src, invalidTranslation, src.rect(), outside);
  BOOST_CHECK_EQUAL(gray.dotsPerMeterX(), src.dotsPerMeterX());
  BOOST_CHECK_EQUAL(gray.dotsPerMeterY(), src.dotsPerMeterY());

  const QImage rgb = transform(src, QTransform::fromScale(200000.0, 1.5), src.rect(), outside);
  BOOST_CHECK_EQUAL(rgb.dotsPerMeterX(), src.dotsPerMeterX());
  BOOST_CHECK_EQUAL(rgb.dotsPerMeterY(), 13500);
}

BOOST_AUTO_TEST_CASE(test_small_heights_and_non_finite_matrix_with_four_threads) {
  const GrayImage graySrc = makeDeterministicGray(97, 83);
  const QImage rgbSrc = makeDeterministicColor(97, 83, false);
  const QImage argbSrc = makeDeterministicColor(97, 83, true);
  const QTransform xform = QTransform().translate(3.25, -2.75).rotate(4.5);
  const OutsidePixels outside = OutsidePixels::assumeColor(QColor(255, 255, 255));
  const OutsidePixels alphaOut = OutsidePixels::assumeColor(QColor(120, 40, 200, 140));

  for (const int dh : {1, 31, 32, 63, 64, 65}) {
    const QRect dstRect(-5, -3, 73, dh);
    GrayImage gray1, gray4;
    QImage rgb1, rgb4, argb1, argb4;
    {
      const ScopedThreadLimit one(1);
      gray1 = transformToGray(graySrc, xform, dstRect, outside);
      rgb1 = transform(rgbSrc, xform, dstRect, outside);
      argb1 = transform(argbSrc, xform, dstRect, alphaOut);
    }
    {
      const ScopedThreadLimit four(4);
      gray4 = transformToGray(graySrc, xform, dstRect, outside);
      rgb4 = transform(rgbSrc, xform, dstRect, outside);
      argb4 = transform(argbSrc, xform, dstRect, alphaOut);
    }
    requireGrayIdentical(gray1, gray4);
    requireImagesIdentical(rgb1, rgb4);
    requireImagesIdentical(argb1, argb4);
  }

  const ScopedThreadLimit four(4);
  const QTransform singular(0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
  BOOST_CHECK_THROW(transformToGray(graySrc, singular, QRect(0, 0, 73, 193), outside), std::invalid_argument);
  BOOST_CHECK_THROW(transform(rgbSrc, singular, QRect(0, 0, 73, 193), outside), std::invalid_argument);

  // Non-finite linear scale after inversion/32x scaling throws; NaN translation fills outsideColor safely.
  const QTransform overflowScale(1e-308, 0.0, 0.0, 1.0, 0.0, 0.0);
  BOOST_CHECK_THROW(transformToGray(graySrc, overflowScale, QRect(0, 0, 73, 193), outside), std::invalid_argument);
  BOOST_CHECK_THROW(transform(rgbSrc, overflowScale, QRect(0, 0, 73, 193), outside), std::invalid_argument);

  const double nan = std::numeric_limits<double>::quiet_NaN();
  const QTransform nanTranslation(1.0, 0.0, 0.0, 1.0, nan, 0.0);
  const GrayImage nanGray = transformToGray(graySrc, nanTranslation, QRect(0, 0, 73, 193), outside);
  const QImage nanRgb = transform(rgbSrc, nanTranslation, QRect(0, 0, 73, 193), outside);
  for (int y = 0; y < nanGray.height(); ++y) {
    const uint8_t* gLine = nanGray.data() + static_cast<std::ptrdiff_t>(y) * nanGray.stride();
    const auto* cLine = reinterpret_cast<const uint32_t*>(nanRgb.constScanLine(y));
    for (int x = 0; x < nanGray.width(); ++x) {
      BOOST_REQUIRE_EQUAL(gLine[x], outside.grayLevel());
      BOOST_REQUIRE_EQUAL(cLine[x], outside.rgb());
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
