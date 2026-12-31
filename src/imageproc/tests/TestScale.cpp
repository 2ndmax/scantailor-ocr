// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <GrayImage.h>
#include <Scale.h>
#include <ThreadBudget.h>

#include <QImage>
#include <QSize>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdint>
#include <random>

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

void requireGrayIdentical(const GrayImage& expected, const GrayImage& actual) {
  BOOST_REQUIRE(expected.size() == actual.size());
  for (int y = 0; y < expected.height(); ++y) {
    const uint8_t* e = expected.data() + static_cast<std::ptrdiff_t>(y) * expected.stride();
    const uint8_t* a = actual.data() + static_cast<std::ptrdiff_t>(y) * actual.stride();
    const auto mismatch = std::mismatch(e, e + expected.width(), a);
    if (mismatch.first != e + expected.width()) {
      BOOST_FAIL("Pixel (" << (mismatch.first - e) << ", " << y << ") expected " << int(*mismatch.first) << ", got "
                           << int(*mismatch.second));
    }
  }
}

GrayImage makeDeterministicGray(const int w, const int h, const uint32_t seed) {
  GrayImage img(QSize(w, h));
  std::mt19937 rng(seed);
  for (int y = 0; y < h; ++y) {
    uint8_t* line = img.data() + static_cast<std::ptrdiff_t>(y) * img.stride();
    for (int x = 0; x < w; ++x) {
      line[x] = static_cast<uint8_t>(rng() & 0xFFu);
    }
  }
  return img;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(ScaleTestSuite)

BOOST_AUTO_TEST_CASE(test_null_image) {
  const GrayImage nullImg;
  BOOST_CHECK(scaleToGray(nullImg, QSize(1, 1)).isNull());
}

static bool fuzzyCompare(const QImage& img1, const QImage& img2) {
  BOOST_REQUIRE(img1.size() == img2.size());

  const int width = img1.width();
  const int height = img1.height();
  const uint8_t* line1 = img1.bits();
  const uint8_t* line2 = img2.bits();
  const qsizetype line1Bpl = img1.bytesPerLine();
  const qsizetype line2Bpl = img2.bytesPerLine();

  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if (std::abs(int(line1[x]) - int(line2[x])) > 1) {
        return false;
      }
    }
    line1 += line1Bpl;
    line2 += line2Bpl;
  }
  return true;
}

/**
 * A straightforward, exact implementation of downscaling by area averaging:
 * each destination pixel is the mean of the source area it covers, with
 * partially covered source pixels weighted by the covered fraction.
 *
 * The test used to compare against QImage::scaled() instead, but Qt's smooth
 * scaling algorithm changed between Qt 5 and Qt 6, making that comparison fail
 * although scaleToGray() itself is fine.
 */
static GrayImage referenceDownscale(const GrayImage& src, const QSize& dstSize) {
  GrayImage dst(dstSize);
  const double xRatio = double(src.width()) / dstSize.width();
  const double yRatio = double(src.height()) / dstSize.height();
  const uint8_t* srcData = src.data();
  const int srcStride = src.stride();

  for (int dy = 0; dy < dstSize.height(); ++dy) {
    const double top = dy * yRatio;
    const double bottom = (dy + 1) * yRatio;
    for (int dx = 0; dx < dstSize.width(); ++dx) {
      const double left = dx * xRatio;
      const double right = (dx + 1) * xRatio;
      double sum = 0.0;
      for (auto sy = static_cast<int>(top); sy < bottom && sy < src.height(); ++sy) {
        const double yWeight = std::min<double>(sy + 1, bottom) - std::max<double>(sy, top);
        for (auto sx = static_cast<int>(left); sx < right && sx < src.width(); ++sx) {
          const double xWeight = std::min<double>(sx + 1, right) - std::max<double>(sx, left);
          sum += xWeight * yWeight * srcData[sy * srcStride + sx];
        }
      }
      dst.data()[dy * dst.stride() + dx] = static_cast<uint8_t>(std::lround(sum / (xRatio * yRatio)));
    }
  }
  return dst;
}

static bool checkScale(const GrayImage& img, const QSize& newSize) {
  const GrayImage scaled1(scaleToGray(img, newSize));
  const GrayImage scaled2(referenceDownscale(img, newSize));
  return fuzzyCompare(scaled1, scaled2);
}

BOOST_AUTO_TEST_CASE(test_random_image) {
  GrayImage img(QSize(100, 100));
  uint8_t* line = img.data();
  std::mt19937 rng(0x5CA1E00Au);
  for (int y = 0; y < img.height(); ++y) {
    for (int x = 0; x < img.width(); ++x) {
      line[x] = static_cast<uint8_t>(rng() % 256u);
    }
    line += img.stride();
  }

  // Only downscaling is checked: upscaling interpolates, and there's
  // no single "right" result to compare against. The ratios are chosen to
  // be exactly representable in the 1/32 fixed point arithmetic scaleToGray()
  // uses; others may legitimately be off by a bit more than one gray level.

  BOOST_CHECK(checkScale(img, QSize(50, 50)));
  BOOST_CHECK(checkScale(img, QSize(80, 80)));
  BOOST_CHECK(checkScale(img, QSize(80, 50)));
}

BOOST_AUTO_TEST_CASE(test_integer_upscale_with_different_factors) {
  // Three times as wide and twice as high: each source pixel becomes a 3 x 2 block, down to the
  // last rows.
  GrayImage img(QSize(5, 4));
  for (int y = 0; y < img.height(); ++y) {
    for (int x = 0; x < img.width(); ++x) {
      img.data()[y * img.stride() + x] = static_cast<uint8_t>(10 * y + x + 1);
    }
  }
  const GrayImage scaled(scaleToGray(img, QSize(15, 8)));
  bool same = true;
  for (int y = 0; y < scaled.height(); ++y) {
    for (int x = 0; x < scaled.width(); ++x) {
      same = same && (scaled.data()[y * scaled.stride() + x] == img.data()[(y / 2) * img.stride() + x / 3]);
    }
  }
  BOOST_CHECK(same);
}

BOOST_AUTO_TEST_CASE(test_upscale_of_one_pixel_wide_or_high_images) {
  // The optimized upscaling needs two source pixels in both directions; with one it read rows
  // and columns outside the image.
  for (const QSize srcSize : {QSize(3, 1), QSize(1, 3)}) {
    GrayImage src(srcSize);
    src.fill(77);
    const GrayImage dst(scaleToGray(src, srcSize + QSize(1, 1)));
    for (int y = 0; y < dst.height(); ++y) {
      for (int x = 0; x < dst.width(); ++x) {
        BOOST_TEST(int(dst.data()[y * dst.stride() + x]) == 77);
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_large_downscale_does_not_overflow) {
  {
    GrayImage src(QSize(301, 301));
    src.fill(255);
    const GrayImage dst(scaleToGray(src, QSize(2, 2)));
    for (int y = 0; y < dst.height(); ++y) {
      for (int x = 0; x < dst.width(); ++x) {
        BOOST_REQUIRE_EQUAL(int(dst.data()[y * dst.stride() + x]), 255);
      }
    }
  }
  {
    GrayImage src(QSize(40001, 1));
    src.fill(255);
    const GrayImage dst(scaleToGray(src, QSize(2, 1)));
    for (int x = 0; x < dst.width(); ++x) {
      BOOST_REQUIRE_EQUAL(int(dst.data()[x]), 255);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_extreme_upscale_does_not_underflow) {
  // Scaling by > 32x along one axis while downscaling along the other enters the generic
  // area-averaging path with dx2sx32 < 1.0 (or dy2sy32 < 1.0). Previously this produced
  // sxright = -1 (1-byte heap-buffer-underflow) and totalArea = 0 (division by zero).
  for (const std::pair<QSize, QSize>& sizes :
       {std::pair{QSize(1, 10), QSize(64, 5)}, std::pair{QSize(10, 1), QSize(5, 64)},
        std::pair{QSize(2, 20), QSize(100, 10)}, std::pair{QSize(20, 2), QSize(10, 100)}}) {
    GrayImage src(sizes.first);
    src.fill(123);
    const GrayImage dst(scaleToGray(src, sizes.second));
    BOOST_REQUIRE(dst.size() == sizes.second);
    for (int y = 0; y < dst.height(); ++y) {
      for (int x = 0; x < dst.width(); ++x) {
        BOOST_REQUIRE_EQUAL(int(dst.data()[y * dst.stride() + x]), 123);
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_constant_and_bounds_invariants_across_aspect_ratios) {
  std::mt19937 rng(0x5CA1E0B2u);
  const int dims[] = {1, 2, 3, 5, 17, 33, 65};
  for (const int sw : {1, 3, 17, 65}) {
    for (const int sh : {1, 5, 33}) {
      // Constant-image invariant across all scaling paths.
      for (const uint8_t value : {uint8_t(0), uint8_t(127), uint8_t(255)}) {
        GrayImage solid(QSize(sw, sh));
        solid.fill(value);
        for (const int dw : dims) {
          for (const int dh : {1, 2, 17, 65}) {
            const GrayImage dst(scaleToGray(solid, QSize(dw, dh)));
            BOOST_REQUIRE(dst.size() == QSize(dw, dh));
            for (int y = 0; y < dh; ++y) {
              for (int x = 0; x < dw; ++x) {
                BOOST_REQUIRE_EQUAL(int(dst.data()[y * dst.stride() + x]), int(value));
              }
            }
          }
        }
      }

      // Range-preservation invariant: output pixels stay within [min(src), max(src)].
      GrayImage noisy(QSize(sw, sh));
      for (int y = 0; y < sh; ++y) {
        for (int x = 0; x < sw; ++x) {
          noisy.data()[y * noisy.stride() + x] = static_cast<uint8_t>(40 + (rng() % 161u));
        }
      }
      for (const int dw : {1, 4, 19, 65}) {
        for (const int dh : {1, 4, 19, 65}) {
          const GrayImage dst(scaleToGray(noisy, QSize(dw, dh)));
          BOOST_REQUIRE(dst.size() == QSize(dw, dh));
          for (int y = 0; y < dh; ++y) {
            for (int x = 0; x < dw; ++x) {
              const int px = dst.data()[y * dst.stride() + x];
              BOOST_REQUIRE_GE(px, 40);
              BOOST_REQUIRE_LE(px, 200);
            }
          }
        }
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_multithread_matches_single_thread) {
  struct ScaleCase {
    QSize srcSize;
    QSize dstSize;
  };
  const ScaleCase cases[] = {
      {QSize(342, 344), QSize(171, 172)},  // scaleDownIntGrayToGray (2x2)
      {QSize(171, 172), QSize(342, 344)},  // scaleUpIntGrayToGray (2x2)
      {QSize(171, 173), QSize(257, 259)},  // scaleUpGrayToGray (bilinear)
      {QSize(257, 259), QSize(171, 173)},  // scaleGrayToGray (generic downscale)
      {QSize(171, 323), QSize(257, 163)},  // scaleGrayToGray (mixed axis)
      {QSize(5, 323), QSize(193, 161)},    // scaleGrayToGray (>32x upscale on x, downscale on y)
  };

  for (size_t i = 0; i < std::size(cases); ++i) {
    const ScaleCase& tc = cases[i];
    const GrayImage src = makeDeterministicGray(tc.srcSize.width(), tc.srcSize.height(), 0x5CA1E100u + int(i));
    GrayImage out1;
    GrayImage out4;
    GrayImage out4Scoped;
    {
      const ScopedThreadLimit limit1(1);
      out1 = scaleToGray(src, tc.dstSize);
    }
    {
      const ScopedThreadLimit limit4(4);
      out4 = scaleToGray(src, tc.dstSize);
    }
    {
      const ScopedThreadLimit limit4(4);
      const ThreadBudget::TaskScope scope;
      out4Scoped = scaleToGray(src, tc.dstSize);
    }
    requireGrayIdentical(out1, out4);
    requireGrayIdentical(out1, out4Scoped);
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
