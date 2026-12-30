// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Scale.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <vector>

#include "GrayImage.h"
#include "ParallelFor.h"

namespace imageproc {
namespace {
// Max area where 255 * area + (area >> 1) <= UINT32_MAX (255 * 16777215 + 8388607 = 4286578432).
constexpr uint64_t kMaxFastArea = (uint64_t(1) << 24) - 1;
}  // namespace

/**
 * This is an optimized implementation for the case when every destination
 * pixel maps exactly to a M x N block of source pixels.
 */
static GrayImage scaleDownIntGrayToGray(const GrayImage& src, const QSize& dstSize) {
  const int sw = src.width();
  const int sh = src.height();
  const int dw = dstSize.width();
  const int dh = dstSize.height();

  const int xscale = sw / dw;
  const int yscale = sh / dh;
  const uint64_t totalArea = static_cast<uint64_t>(xscale) * yscale;

  GrayImage dst(dstSize);

  const uint8_t* const srcData = src.data();
  uint8_t* const dstData = dst.data();
  const int srcStride = src.stride();
  const ptrdiff_t srcStrideScaled = static_cast<ptrdiff_t>(srcStride) * yscale;
  const int dstStride = dst.stride();

  const auto run = [&](auto fastAreaTag) {
    constexpr bool kUseFastArea = decltype(fastAreaTag)::value;
    parallelFor(dh, [&](const int yBegin, const int yEnd) {
      const uint8_t* srcLine = srcData + static_cast<ptrdiff_t>(yBegin) * srcStrideScaled;
      uint8_t* dstLine = dstData + static_cast<ptrdiff_t>(yBegin) * dstStride;
      for (int dy = yBegin; dy < yEnd; ++dy) {
        int sx = 0;
        for (int dx = 0; dx < dw; ++dx, sx += xscale) {
          const uint8_t* psrc = srcLine + sx;
          if constexpr (kUseFastArea) {
            const auto area32 = static_cast<uint32_t>(totalArea);
            uint32_t grayLevel = 0;
            for (int i = 0; i < yscale; ++i, psrc += srcStride) {
              for (int j = 0; j < xscale; ++j) {
                grayLevel += psrc[j];
              }
            }
            const uint32_t pixValue = std::min<uint32_t>((grayLevel + (area32 >> 1)) / area32, 255);
            assert(pixValue < 256);
            dstLine[dx] = static_cast<uint8_t>(pixValue);
          } else {
            uint64_t grayLevel = 0;
            for (int i = 0; i < yscale; ++i, psrc += srcStride) {
              for (int j = 0; j < xscale; ++j) {
                grayLevel += psrc[j];
              }
            }
            const uint64_t pixValue = std::min<uint64_t>((grayLevel + (totalArea >> 1)) / totalArea, 255);
            assert(pixValue < 256);
            dstLine[dx] = static_cast<uint8_t>(pixValue);
          }
        }

        srcLine += srcStrideScaled;
        dstLine += dstStride;
      }
    });
  };

  if (totalArea <= kMaxFastArea) {
    run(std::true_type{});
  } else {
    run(std::false_type{});
  }
  return dst;
}  // scaleDownIntGrayToGray

/**
 * This is an optimized implementation for the case when every destination
 * pixel maps to a single source pixel (possibly to a part of it).
 */
static GrayImage scaleUpIntGrayToGray(const GrayImage& src, const QSize& dstSize) {
  const int sw = src.width();
  const int sh = src.height();
  const int dw = dstSize.width();
  const int dh = dstSize.height();

  const int xscale = dw / sw;
  const int yscale = dh / sh;

  GrayImage dst(dstSize);

  const uint8_t* const srcData = src.data();
  uint8_t* const dstData = dst.data();
  const int srcStride = src.stride();
  const int dstStride = dst.stride();
  const ptrdiff_t dstStrideScaled = static_cast<ptrdiff_t>(dstStride) * yscale;

  parallelFor(
      sh,
      [&](const int syBegin, const int syEnd) {
        const uint8_t* srcLine = srcData + static_cast<ptrdiff_t>(syBegin) * srcStride;
        uint8_t* dstLine = dstData + static_cast<ptrdiff_t>(syBegin) * dstStrideScaled;

        for (int sy = syBegin; sy < syEnd; ++sy) {
          uint8_t* pdst = dstLine;
          for (int sx = 0; sx < sw; ++sx, pdst += xscale) {
            std::fill_n(pdst, xscale, srcLine[sx]);
          }
          for (int i = 1; i < yscale; ++i) {
            std::memcpy(dstLine + static_cast<ptrdiff_t>(i) * dstStride, dstLine, static_cast<size_t>(dw));
          }

          srcLine += srcStride;
          dstLine += dstStrideScaled;
        }
      },
      std::max(1, 32 / yscale));
  return dst;
}  // scaleUpIntGrayToGray

/**
 * This function is used to calculate the ratio for going
 * from \p dst to \p src multiplied by 32, so that
 * \code
 * int(ratio * (dst_limit - 1)) / 32 < src_limit - 1
 * \endcode
 */
static double calc32xRatio1(const int dst, const int src) {
  assert(dst > 0);
  assert(src > 0);

  // An int is enough: it would only overflow from 2^26 pixels, and ImageSizeLimit allows 32767 a side.
  int src32 = src << 5;
  double ratio = (double) src32 / dst;
  while ((int(ratio * (dst - 1)) >> 5) + 1 >= src) {
    --src32;
    ratio = (double) src32 / dst;
  }
  return ratio;
}

/**
 * This is an optimized implementation for the case when
 * the destination image is larger than the source image both
 * horizontally and vertically.
 */
static GrayImage scaleUpGrayToGray(const GrayImage& src, const QSize& dstSize) {
  const int sw = src.width();
  const int sh = src.height();
  const int dw = dstSize.width();
  const int dh = dstSize.height();

  const double dx2sx32 = calc32xRatio1(dw, sw);
  const double dy2sy32 = calc32xRatio1(dh, sh);

  struct UpXSpan {
    int sx;
    uint16_t leftFraction;
    uint16_t rightFraction;
  };
  std::vector<UpXSpan> xSpans(static_cast<size_t>(dw));
  for (int dx = 0; dx < dw; ++dx) {
    const auto sx32 = static_cast<int>(dx * dx2sx32);
    const int sx = sx32 >> 5;
    assert(sx + 1 < sw);  // calc32xRatio1() ensures that.
    xSpans[static_cast<size_t>(dx)] = {sx, static_cast<uint16_t>(32 - (sx32 & 31)), static_cast<uint16_t>(sx32 & 31)};
  }

  GrayImage dst(dstSize);

  const uint8_t* const srcData = src.data();
  uint8_t* const dstData = dst.data();
  const int srcStride = src.stride();
  const int dstStride = dst.stride();

  parallelFor(dh, [&](const int yBegin, const int yEnd) {
    uint8_t* dstLine = dstData + static_cast<ptrdiff_t>(yBegin) * dstStride;
    for (int dy = yBegin; dy < yEnd; ++dy, dstLine += dstStride) {
      const auto sy32 = static_cast<int>(dy * dy2sy32);
      const int sy = sy32 >> 5;
      const unsigned topFraction = 32 - (sy32 & 31);
      const unsigned bottomFraction = sy32 & 31;
      assert(sy + 1 < sh);  // calc32xRatio1() ensures that.
      const uint8_t* const srcRow0 = srcData + static_cast<ptrdiff_t>(sy) * srcStride;
      const uint8_t* const srcRow1 = srcRow0 + srcStride;

      for (int dx = 0; dx < dw; ++dx) {
        const UpXSpan& span = xSpans[static_cast<size_t>(dx)];
        const unsigned top = srcRow0[span.sx] * span.leftFraction + srcRow0[span.sx + 1] * span.rightFraction;
        const unsigned bottom = srcRow1[span.sx] * span.leftFraction + srcRow1[span.sx + 1] * span.rightFraction;
        const unsigned grayLevel = top * topFraction + bottom * bottomFraction;
        const unsigned pixValue = (grayLevel + 512u) >> 10;
        assert(pixValue < 256);
        dstLine[dx] = static_cast<uint8_t>(pixValue);
      }
    }
  });
  return dst;
}  // scaleUpGrayToGray

/**
 * This function is used to calculate the ratio for going
 * from \p dst to \p src multiplied by 32, so that
 * \code
 * (int(ratio * dst_limit) - 1) / 32 < src_limit
 * \endcode
 */
static double calc32xRatio2(const int dst, const int src) {
  assert(dst > 0);
  assert(src > 0);

  // An int is enough: it would only overflow from 2^26 pixels, and ImageSizeLimit allows 32767 a side.
  int src32 = src << 5;
  double ratio = (double) src32 / dst;
  while ((int(ratio * dst) - 1) >> 5 >= src) {
    --src32;
    ratio = (double) src32 / dst;
  }
  return ratio;
}

/**
 * This is a generic implementation of the scaling algorithm.
 */
static GrayImage scaleGrayToGray(const GrayImage& src, const QSize& dstSize) {
  const int sw = src.width();
  const int sh = src.height();
  const int dw = dstSize.width();
  const int dh = dstSize.height();

  // Try versions optimized for a particular case.
  if ((sw == dw) && (sh == dh)) {
    return src;
  } else if ((sw % dw == 0) && (sh % dh == 0)) {
    return scaleDownIntGrayToGray(src, dstSize);
  } else if ((dw % sw == 0) && (dh % sh == 0)) {
    return scaleUpIntGrayToGray(src, dstSize);
  } else if ((dw > sw) && (dh > sh) && (sw >= 2) && (sh >= 2)) {
    // It mixes each pixel with its right and lower neighbour, so it needs two source pixels in
    // both directions; the generic version below handles the rest.
    return scaleUpGrayToGray(src, dstSize);
  }

  const double dx2sx32 = calc32xRatio2(dw, sw);
  const double dy2sy32 = calc32xRatio2(dh, sh);

  struct GenericXSpan {
    int sxleft;
    int sxright;
    uint32_t leftFraction;
    uint32_t rightFraction;
    uint32_t sxWidth;
  };
  std::vector<GenericXSpan> xSpans(static_cast<size_t>(dw));
  {
    int sx32right = 0;
    for (int dx = 0; dx < dw; ++dx) {
      const int sx32left = sx32right;
      sx32right = static_cast<int>((dx + 1) * dx2sx32);
      const int sx32end = std::max(sx32right, sx32left + 1);
      const int sxleft = std::min(sx32left >> 5, sw - 1);
      const int sxright = std::min((sx32end - 1) >> 5, sw - 1);
      const auto leftFraction = static_cast<uint32_t>(32 - (sx32left & 31));
      const auto rightFraction = static_cast<uint32_t>(sx32end - (sxright << 5));
      assert(sxleft >= 0 && sxleft <= sxright && sxright < sw);
      xSpans[static_cast<size_t>(dx)]
          = {sxleft, sxright, leftFraction, rightFraction, static_cast<uint32_t>(sx32end - sx32left)};
    }
  }

  GrayImage dst(dstSize);

  const uint8_t* const srcData = src.data();
  uint8_t* const dstData = dst.data();
  const int srcStride = src.stride();
  const int dstStride = dst.stride();

  parallelFor(dh, [&](const int yBegin, const int yEnd) {
    uint8_t* dstLine = dstData + static_cast<ptrdiff_t>(yBegin) * dstStride;
    for (int dy = yBegin; dy < yEnd; ++dy, dstLine += dstStride) {
      const int sy32top = static_cast<int>(dy * dy2sy32);
      const int sy32bottom = static_cast<int>((dy + 1) * dy2sy32);
      // When dh > 32 * sh, dy2sy32 < 1 so sy32bottom can equal sy32top (giving sybottom = -1 on dy = 0
      // and totalArea = 0). Clamp the per-pixel interval end without altering sy32bottom for the next row.
      const int sy32end = std::max(sy32bottom, sy32top + 1);
      const int sytop = std::min(sy32top >> 5, sh - 1);
      const int sybottom = std::min((sy32end - 1) >> 5, sh - 1);
      const uint64_t topFraction = 32 - (sy32top & 31);
      const uint64_t bottomFraction = sy32end - (sybottom << 5);
      assert(sytop >= 0 && sytop <= sybottom && sybottom < sh);
      const uint64_t topArea = topFraction << 5;
      const uint64_t bottomArea = bottomFraction << 5;

      const uint8_t* const srcLineConst = srcData + static_cast<ptrdiff_t>(sytop) * srcStride;

      for (int dx = 0; dx < dw; ++dx) {
        const GenericXSpan& span = xSpans[static_cast<size_t>(dx)];
        const int sxleft = span.sxleft;
        const int sxright = span.sxright;
        const uint64_t leftFraction = span.leftFraction;
        const uint64_t rightFraction = span.rightFraction;
        const uint8_t* srcLine = srcLineConst;
        uint64_t grayLevel = 0;

        if (sytop == sybottom) {
          if (sxleft == sxright) {
            // dst pixel maps to a single src pixel
            dstLine[dx] = srcLine[sxleft];
            continue;
          } else {
            // dst pixel maps to a horizontal line of src pixels
            const uint64_t vertFraction = sy32end - sy32top;
            const uint64_t leftArea = vertFraction * leftFraction;
            const uint64_t middleArea = vertFraction << 5;
            const uint64_t rightArea = vertFraction * rightFraction;

            grayLevel += srcLine[sxleft] * leftArea;

            uint64_t midSum = 0;
            for (int sx = sxleft + 1; sx < sxright; ++sx) {
              midSum += srcLine[sx];
            }
            grayLevel += midSum * middleArea;

            grayLevel += srcLine[sxright] * rightArea;
          }
        } else if (sxleft == sxright) {
          // dst pixel maps to a vertical line of src pixels
          const uint64_t horFraction = span.sxWidth;
          const uint64_t lineTopArea = horFraction * topFraction;
          const uint64_t middleArea = horFraction << 5;
          const uint64_t lineBottomArea = horFraction * bottomFraction;

          grayLevel += srcLine[sxleft] * lineTopArea;

          srcLine += srcStride;

          for (int sy = sytop + 1; sy < sybottom; ++sy) {
            grayLevel += srcLine[sxleft] * middleArea;
            srcLine += srcStride;
          }

          grayLevel += srcLine[sxleft] * lineBottomArea;
        } else {
          // dst pixel maps to a block of src pixels
          const uint64_t leftArea = leftFraction << 5;
          const uint64_t rightArea = rightFraction << 5;
          const uint64_t topleftArea = topFraction * leftFraction;
          const uint64_t toprightArea = topFraction * rightFraction;
          const uint64_t bottomleftArea = bottomFraction * leftFraction;
          const uint64_t bottomrightArea = bottomFraction * rightFraction;

          // process the top-left corner
          grayLevel += srcLine[sxleft] * topleftArea;

          // process the top line (without corners)
          uint64_t topSum = 0;
          for (int sx = sxleft + 1; sx < sxright; ++sx) {
            topSum += srcLine[sx];
          }
          grayLevel += topSum * topArea;

          // process the top-right corner
          grayLevel += srcLine[sxright] * toprightArea;

          srcLine += srcStride;
          // process middle lines
          for (int sy = sytop + 1; sy < sybottom; ++sy) {
            grayLevel += srcLine[sxleft] * leftArea;

            uint32_t midSum = 0;
            for (int sx = sxleft + 1; sx < sxright; ++sx) {
              midSum += srcLine[sx];
            }
            grayLevel += static_cast<uint64_t>(midSum) << 10;

            grayLevel += srcLine[sxright] * rightArea;

            srcLine += srcStride;
          }

          // process bottom-left corner
          grayLevel += srcLine[sxleft] * bottomleftArea;

          // process the bottom line (without corners)
          uint64_t bottomSum = 0;
          for (int sx = sxleft + 1; sx < sxright; ++sx) {
            bottomSum += srcLine[sx];
          }
          grayLevel += bottomSum * bottomArea;
          // process the bottom-right corner
          grayLevel += srcLine[sxright] * bottomrightArea;
        }

        const uint64_t totalArea = static_cast<uint64_t>(sy32end - sy32top) * span.sxWidth;
        uint64_t pixValue;
        if (totalArea <= kMaxFastArea) {
          assert(grayLevel <= uint64_t(255) * totalArea);
          const auto area32 = static_cast<uint32_t>(totalArea);
          pixValue = (static_cast<uint32_t>(grayLevel) + (area32 >> 1)) / area32;
        } else {
          pixValue = (grayLevel + (totalArea >> 1)) / totalArea;
        }
        dstLine[dx] = static_cast<uint8_t>(std::min<uint64_t>(pixValue, 255));
      }
    }
  });
  return dst;
}  // scaleGrayToGray

GrayImage scaleToGray(const GrayImage& src, const QSize& dstSize) {
  if (src.isNull()) {
    return src;
  }

  if (!dstSize.isValid()) {
    throw std::invalid_argument("scaleToGray: dstSize is invalid");
  }

  if (dstSize.isEmpty()) {
    return GrayImage();
  }
  return scaleGrayToGray(src, dstSize);
}
}  // namespace imageproc
