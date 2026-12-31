// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Transform.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <type_traits>

#include "AreaSampler.h"
#include "BadAllocIfNull.h"
#include "ColorMixer.h"
#include "Grayscale.h"
#include "ParallelFor.h"
#include "SimdDispatch.h"

#if SCANTAILOR_X86_64
#include <emmintrin.h>
#endif

namespace imageproc {
namespace {
QSizeF calcSrcUnitSize(const QTransform& xform, const QSizeF& min) {
  // Imagine a rectangle of (0, 0, 1, 1), except we take
  // centers of its edges instead of its vertices.
  const QPolygonF centres{{0.5, 0.0}, {1.0, 0.5}, {0.5, 1.0}, {0.0, 0.5}};
  const QSizeF bounds = xform.map(centres).boundingRect().size();
  const QSizeF min32 = min * 32.0;
  return QSizeF(std::max(min32.width(), bounds.width()), std::max(min32.height(), bounds.height()));
}

// Intersects the open-ended linear inequality lo <= base + (dx + 0.5) * slope <= hi with [xBegin, xEnd).
inline bool clipInteriorSpan(const double base,
                             const double slope,
                             const double lo,
                             const double hi,
                             const int dw,
                             int& xBegin,
                             int& xEnd) {
  if (!std::isfinite(base) || !std::isfinite(slope) || !std::isfinite(lo) || !std::isfinite(hi) || (lo > hi)) {
    return false;
  }
  if (slope == 0.0) {
    return (base >= lo) && (base <= hi);
  }
  double t0 = (lo - base) / slope - 0.5;
  double t1 = (hi - base) / slope - 0.5;
  if (slope < 0.0) {
    std::swap(t0, t1);
  }
  if (!std::isfinite(t0) || !std::isfinite(t1)) {
    return false;
  }
  const int loIdx = (t0 <= 0.0) ? 0 : ((t0 >= dw) ? dw : static_cast<int>(std::ceil(t0)));
  const int hiIdx = (t1 < 0.0) ? 0 : ((t1 >= dw - 1) ? dw : (static_cast<int>(std::floor(t1)) + 1));
  xBegin = std::max(xBegin, loIdx);
  xEnd = std::min(xEnd, hiIdx);
  return xBegin < xEnd;
}

template <typename StorageUnit>
inline StorageUnit sampleInterior2x2(const StorageUnit* const srcData,
                                     const qsizetype srcStride,
                                     const int srcLeft,
                                     const int srcTop,
                                     const int wLeft,
                                     const int wRight,
                                     const int hTop,
                                     const int hBottom,
                                     const uint32_t fpHalf,
                                     const uint32_t fpMult30) {
  const uint32_t w00 = static_cast<uint32_t>(wLeft * hTop);
  const uint32_t w01 = static_cast<uint32_t>(wRight * hTop);
  const uint32_t w10 = static_cast<uint32_t>(wLeft * hBottom);
  const uint32_t w11 = static_cast<uint32_t>(wRight * hBottom);
  const StorageUnit* const r0 = srcData + static_cast<std::ptrdiff_t>(srcTop) * srcStride + srcLeft;
  const StorageUnit* const r1 = r0 + srcStride;
  if constexpr (sizeof(StorageUnit) == 1) {
    const uint32_t sum = r0[0] * w00 + r0[1] * w01 + r1[0] * w10 + r1[1] * w11;
    return static_cast<StorageUnit>((static_cast<uint64_t>(sum + fpHalf) * fpMult30) >> 30);
  } else {
#if SCANTAILOR_X86_64
    const __m128i zero = _mm_setzero_si128();
    const __m128i pRow0 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(r0));
    const __m128i pRow1 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(r1));
    const __m128i b0 = _mm_unpacklo_epi8(_mm_unpacklo_epi8(pRow0, _mm_srli_si128(pRow0, 4)), zero);
    const __m128i b1 = _mm_unpacklo_epi8(_mm_unpacklo_epi8(pRow1, _mm_srli_si128(pRow1, 4)), zero);
    const int16_t k00 = static_cast<int16_t>(w00);
    const int16_t k01 = static_cast<int16_t>(w01);
    const int16_t k10 = static_cast<int16_t>(w10);
    const int16_t k11 = static_cast<int16_t>(w11);
    const __m128i wt0 = _mm_setr_epi16(k00, k01, k00, k01, k00, k01, 0, 0);
    const __m128i wt1 = _mm_setr_epi16(k10, k11, k10, k11, k10, k11, 0, 0);
    const __m128i sum = _mm_add_epi32(_mm_add_epi32(_mm_madd_epi16(b0, wt0), _mm_madd_epi16(b1, wt1)),
                                      _mm_set1_epi32(static_cast<int32_t>(fpHalf)));
    const __m128i vMult = _mm_set1_epi32(static_cast<int32_t>(fpMult30));
    const __m128i br = _mm_srli_epi64(_mm_mul_epu32(sum, vMult), 30);
    const __m128i g = _mm_srli_epi64(_mm_mul_epu32(_mm_srli_si128(sum, 4), vMult), 30);
    const uint32_t bVal = static_cast<uint32_t>(_mm_cvtsi128_si32(br));
    const uint32_t rVal = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_srli_si128(br, 8)));
    const uint32_t gVal = static_cast<uint32_t>(_mm_cvtsi128_si32(g));
    return uint32_t(0xff000000) | (rVal << 16) | (gVal << 8) | bVal;
#else
    const uint32_t p00 = r0[0];
    const uint32_t p01 = r0[1];
    const uint32_t p10 = r1[0];
    const uint32_t p11 = r1[1];
    const uint32_t rSum = ((p00 >> 16) & 0xffu) * w00 + ((p01 >> 16) & 0xffu) * w01 + ((p10 >> 16) & 0xffu) * w10
                          + ((p11 >> 16) & 0xffu) * w11;
    const uint32_t gSum = ((p00 >> 8) & 0xffu) * w00 + ((p01 >> 8) & 0xffu) * w01 + ((p10 >> 8) & 0xffu) * w10
                          + ((p11 >> 8) & 0xffu) * w11;
    const uint32_t bSum = (p00 & 0xffu) * w00 + (p01 & 0xffu) * w01 + (p10 & 0xffu) * w10 + (p11 & 0xffu) * w11;
    const uint32_t r = static_cast<uint32_t>((static_cast<uint64_t>(rSum + fpHalf) * fpMult30) >> 30);
    const uint32_t g = static_cast<uint32_t>((static_cast<uint64_t>(gSum + fpHalf) * fpMult30) >> 30);
    const uint32_t b = static_cast<uint32_t>((static_cast<uint64_t>(bSum + fpHalf) * fpMult30) >> 30);
    return uint32_t(0xff000000) | (r << 16) | (g << 8) | b;
#endif
  }
}

template <typename StorageUnit, typename Mixer>
static void transformGeneric(const StorageUnit* const srcData,
                             const qsizetype srcStride,
                             const QSize srcSize,
                             StorageUnit* const dstData,
                             const qsizetype dstStride,
                             const QTransform& xform,
                             const QRect& dstRect,
                             const StorageUnit outsideColor,
                             const int outsideFlags,
                             const QSizeF& minMappingArea) {
  const int sw = srcSize.width();
  const int sh = srcSize.height();
  const int dw = dstRect.width();
  const int dh = dstRect.height();

  QTransform invXform;
  invXform.translate(dstRect.x(), dstRect.y());
  bool invertible = false;
  const QTransform inv = xform.inverted(&invertible);
  if (!invertible) {
    throw std::invalid_argument("transform: singular transformation matrix");
  }
  invXform *= inv;
  invXform *= QTransform().scale(32.0, 32.0);

  // sx32 = dx*invXform.m11() + dy*invXform.m21() + invXform.dx();
  // sy32 = dy*invXform.m22() + dx*invXform.m12() + invXform.dy();

  const QSizeF src32UnitSize(calcSrcUnitSize(invXform, minMappingArea));
  if (!std::isfinite(src32UnitSize.width()) || !std::isfinite(src32UnitSize.height())) {
    throw std::invalid_argument("transform: non-finite transformation matrix");
  }
  const double unitW = std::max(1.0, std::round(src32UnitSize.width()));
  const double unitH = std::max(1.0, std::round(src32UnitSize.height()));
  constexpr double kMaxSubpixelCoord = 1e7;
  const int src32UnitW = static_cast<int>(std::clamp(unitW, 1.0, kMaxSubpixelCoord));
  const int src32UnitH = static_cast<int>(std::clamp(unitH, 1.0, kMaxSubpixelCoord));
  const double m11 = invXform.m11();
  const double m12 = invXform.m12();
  const double m21 = invXform.m21();
  const double m22 = invXform.m22();
  const double invDx = invXform.dx();
  const double invDy = invXform.dy();
  const double sw32 = static_cast<double>(sw) * 32.0;
  const double sh32 = static_cast<double>(sh) * 32.0;
  const double halfUnitW = 0.5 * unitW;
  const double halfUnitH = 0.5 * unitH;
  const int halfSrc32UnitW = src32UnitW >> 1;
  const int halfSrc32UnitH = src32UnitH >> 1;
  const ExactWeightDivisor footprintDivisor(static_cast<uint64_t>(src32UnitW) * static_cast<uint64_t>(src32UnitH));
  const bool canUseInterior2x2 = std::is_integral_v<typename Mixer::accumType> && (src32UnitW <= 32)
                                 && (src32UnitH <= 32) && (sw >= 2) && (sh >= 2);
  const uint32_t fp = canUseInterior2x2 ? static_cast<uint32_t>(src32UnitW * src32UnitH) : 0;
  const uint32_t fpHalf = fp >> 1;
  // Exact for all accum <= 255 * fp when fp <= 1024.
  const uint32_t fpMult30 = canUseInterior2x2 ? static_cast<uint32_t>(((uint64_t(1) << 30) + fp - 1) / fp) : 0;
  const double safeLoX = std::max(static_cast<double>(halfSrc32UnitW) + 64.0, -kMaxSubpixelCoord + 64.0);
  const double safeHiX = std::min(static_cast<double>(sw - 2) * 32.0 - 64.0, kMaxSubpixelCoord - 64.0);
  const double safeLoY = std::max(static_cast<double>(halfSrc32UnitH) + 64.0, -kMaxSubpixelCoord + 64.0);
  const double safeHiY = std::min(static_cast<double>(sh - 2) * 32.0 - 64.0, kMaxSubpixelCoord - 64.0);

  // Each slice writes disjoint rows with global dy and read-only source/matrix parameters;
  // callers detach/allocate both buffers before entering transformGeneric().
  parallelFor(dh, [&](const int yBegin, const int yEnd) {
    StorageUnit* dstLine = dstData + static_cast<std::ptrdiff_t>(yBegin) * dstStride;
    for (int dy = yBegin; dy < yEnd; ++dy, dstLine += dstStride) {
      const double fDyCenter = dy + 0.5;
      const double fSx32Base = fDyCenter * m21 + invDx;
      const double fSy32Base = fDyCenter * m22 + invDy;

      const auto evalGeneral = [&](const int dx) {
        const double fDxCenter = dx + 0.5;
        const double fSx32Center = fSx32Base + fDxCenter * m11;
        const double fSy32Center = fSy32Base + fDxCenter * m12;
        const double fSrc32Left = fSx32Center - halfUnitW;
        const double fSrc32Top = fSy32Center - halfUnitH;
        const double fSrc32Right = fSrc32Left + unitW;
        const double fSrc32Bottom = fSrc32Top + unitH;

        // Positive comparisons also reject a footprint with a NaN coordinate.
        const bool intersectsSource
            = (fSrc32Right > 0.0) && (fSrc32Left < sw32) && (fSrc32Bottom > 0.0) && (fSrc32Top < sh32);
        if (!intersectsSource) {
          if ((outsideFlags & OutsidePixels::COLOR) || !std::isfinite(fSx32Center) || !std::isfinite(fSy32Center)) {
            dstLine[dx] = outsideColor;
          } else {
            const double fSrcX = std::floor(fSx32Center / 32.0);
            const double fSrcY = std::floor(fSy32Center / 32.0);
            const int srcX = (fSrcX <= 0.0) ? 0 : ((fSrcX >= sw - 1) ? (sw - 1) : static_cast<int>(fSrcX));
            const int srcY = (fSrcY <= 0.0) ? 0 : ((fSrcY >= sh - 1) ? (sh - 1) : static_cast<int>(fSrcY));
            dstLine[dx] = srcData[static_cast<std::ptrdiff_t>(srcY) * srcStride + srcX];
          }
          return;
        }

        const double clampedCenterX = std::clamp(fSx32Center, -kMaxSubpixelCoord, kMaxSubpixelCoord);
        const double clampedCenterY = std::clamp(fSy32Center, -kMaxSubpixelCoord, kMaxSubpixelCoord);
        const int src32Left = static_cast<int>(clampedCenterX) - halfSrc32UnitW;
        const int src32Top = static_cast<int>(clampedCenterY) - halfSrc32UnitH;
        const int src32Right = src32Left + src32UnitW;
        const int src32Bottom = src32Top + src32UnitH;
        dstLine[dx] = sampleArea<Mixer>(srcData, srcStride, sw, sh, src32Left, src32Top, src32Right, src32Bottom,
                                        outsideColor, outsideFlags, &footprintDivisor);
      };

      int xIntBegin = 0;
      int xIntEnd = 0;
      if (canUseInterior2x2) {
        xIntBegin = 0;
        xIntEnd = dw;
        if (!clipInteriorSpan(fSx32Base, m11, safeLoX, safeHiX, dw, xIntBegin, xIntEnd)
            || !clipInteriorSpan(fSy32Base, m12, safeLoY, safeHiY, dw, xIntBegin, xIntEnd)) {
          xIntBegin = 0;
          xIntEnd = 0;
        }
      }

      for (int dx = 0; dx < xIntBegin; ++dx) {
        evalGeneral(dx);
      }
      if constexpr (std::is_integral_v<typename Mixer::accumType>) {
        for (int dx = xIntBegin; dx < xIntEnd; ++dx) {
          const double fDxCenter = dx + 0.5;
          const int src32Left = static_cast<int>(fSx32Base + fDxCenter * m11) - halfSrc32UnitW;
          const int src32Top = static_cast<int>(fSy32Base + fDxCenter * m12) - halfSrc32UnitH;
          const int wLeft = std::min(src32UnitW, 32 - (src32Left & 31));
          const int wRight = src32UnitW - wLeft;
          const int hTop = std::min(src32UnitH, 32 - (src32Top & 31));
          const int hBottom = src32UnitH - hTop;
          dstLine[dx] = sampleInterior2x2(srcData, srcStride, src32Left >> 5, src32Top >> 5, wLeft, wRight, hTop,
                                          hBottom, fpHalf, fpMult30);
        }
      }
      for (int dx = xIntEnd; dx < dw; ++dx) {
        evalGeneral(dx);
      }
    }
  });
}  // transformGeneric

int mappedResolution(const QTransform& xform, const QLineF& axis, int sourceDpm) {
  const double dpm = std::round(xform.map(axis).length());
  // Keep the source resolution if the mapped length cannot be stored as an int.
  return std::isfinite(dpm) && dpm <= std::numeric_limits<int>::max() ? static_cast<int>(dpm) : sourceDpm;
}

template <typename ImageT>
void fixDpiInPlace(ImageT& dst, const QImage& src, const QTransform& xform) {
  const int x = src.dotsPerMeterX();
  const int y = src.dotsPerMeterY();
  dst.setDotsPerMeterX(mappedResolution(xform, QLineF(0, 0, x, 0), x));
  dst.setDotsPerMeterY(mappedResolution(xform, QLineF(0, 0, 0, y), y));
}
}  // namespace

QImage transform(const QImage& src,
                 const QTransform& xform,
                 const QRect& dstRect,
                 const OutsidePixels outsidePixels,
                 const QSizeF& minMappingArea) {
  if (src.isNull() || dstRect.isEmpty()) {
    return QImage();
  }
  if (!xform.isAffine()) {
    throw std::invalid_argument("transform: only affine transformations are supported");
  }

  auto isOpaqueGray
      = [](QRgb rgba) { return qAlpha(rgba) == 0xff && qRed(rgba) == qBlue(rgba) && qRed(rgba) == qGreen(rgba); };
  switch (src.format()) {
    case QImage::Format_Invalid:
      return QImage();
    case QImage::Format_Indexed8:
    case QImage::Format_Mono:
    case QImage::Format_MonoLSB:
      // allGray() ignores the alpha of the palette, so a transparent gray palette takes the 32-bit path.
      if (src.allGray() && !src.hasAlphaChannel() && isOpaqueGray(outsidePixels.rgba())) {
        return transformToGray(src, xform, dstRect, outsidePixels, minMappingArea);
      }
      [[fallthrough]];
    default:
      break;
  }

  const bool alpha = src.hasAlphaChannel() || qAlpha(outsidePixels.rgba()) != 0xff;
  const auto format = alpha ? QImage::Format_ARGB32 : QImage::Format_RGB32;
  const QImage input(src.convertToFormat(format));
  badAllocIfNull(input);
  QImage dst(dstRect.size(), format);
  badAllocIfNull(dst);
  const auto* pixels = reinterpret_cast<const uint32_t*>(input.constBits());
  auto* output = reinterpret_cast<uint32_t*>(dst.bits());
  if (alpha) {
    transformGeneric<uint32_t, ArgbColorMixer<float>>(pixels, input.bytesPerLine() / 4, input.size(), output,
                                                      dst.bytesPerLine() / 4, xform, dstRect, outsidePixels.rgba(),
                                                      outsidePixels.flags(), minMappingArea);
  } else {
    transformGeneric<uint32_t, RgbColorMixer<uint64_t>>(pixels, input.bytesPerLine() / 4, input.size(), output,
                                                        dst.bytesPerLine() / 4, xform, dstRect, outsidePixels.rgb(),
                                                        outsidePixels.flags(), minMappingArea);
  }
  fixDpiInPlace(dst, src, xform);
  return dst;
}  // transform

GrayImage transformToGray(const QImage& src,
                          const QTransform& xform,
                          const QRect& dstRect,
                          const OutsidePixels outsidePixels,
                          const QSizeF& minMappingArea) {
  if (src.isNull() || dstRect.isEmpty()) {
    return GrayImage();
  }
  if (!xform.isAffine()) {
    throw std::invalid_argument("transformToGray: only affine transformations are supported");
  }

  const GrayImage graySrc(src);
  GrayImage dst(dstRect.size());

  using AccumType = uint64_t;
  transformGeneric<uint8_t, GrayColorMixer<AccumType>>(graySrc.data(), graySrc.stride(), graySrc.size(), dst.data(),
                                                       dst.stride(), xform, dstRect, outsidePixels.grayLevel(),
                                                       outsidePixels.flags(), minMappingArea);

  fixDpiInPlace(dst, src, xform);
  return dst;
}
}  // namespace imageproc
