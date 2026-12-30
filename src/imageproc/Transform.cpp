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

#include "AreaSampler.h"
#include "BadAllocIfNull.h"
#include "ColorMixer.h"
#include "Grayscale.h"
#include "ParallelFor.h"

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

  // Each slice writes disjoint rows with global dy and read-only source/matrix parameters;
  // callers detach/allocate both buffers before entering transformGeneric().
  parallelFor(dh, [&](const int yBegin, const int yEnd) {
    StorageUnit* dstLine = dstData + static_cast<std::ptrdiff_t>(yBegin) * dstStride;
    for (int dy = yBegin; dy < yEnd; ++dy, dstLine += dstStride) {
      const double fDyCenter = dy + 0.5;
      const double fSx32Base = fDyCenter * m21 + invDx;
      const double fSy32Base = fDyCenter * m22 + invDy;

      for (int dx = 0; dx < dw; ++dx) {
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
          continue;
        }

        const double clampedCenterX = std::clamp(fSx32Center, -kMaxSubpixelCoord, kMaxSubpixelCoord);
        const double clampedCenterY = std::clamp(fSy32Center, -kMaxSubpixelCoord, kMaxSubpixelCoord);
        int src32Left = static_cast<int>(clampedCenterX) - halfSrc32UnitW;
        int src32Top = static_cast<int>(clampedCenterY) - halfSrc32UnitH;
        int src32Right = src32Left + src32UnitW;
        int src32Bottom = src32Top + src32UnitH;
        dstLine[dx] = sampleArea<Mixer>(srcData, srcStride, sw, sh, src32Left, src32Top, src32Right, src32Bottom,
                                        outsideColor, outsideFlags, &footprintDivisor);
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
