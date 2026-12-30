// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "RasterDewarper.h"

#include <AreaSampler.h>
#include <BadAllocIfNull.h>
#include <ColorMixer.h>
#include <GrayImage.h>
#include <ParallelFor.h>

#include <QDebug>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>

#include "CylindricalSurfaceDewarper.h"

using namespace imageproc;

namespace dewarping {
namespace {
// In 1/32 pixel units, a pixel weighs 1024. 32 bits overflow from about 128 x 128 source pixels
// per output pixel (strong reduction, or near the pole of the homography outside the model).
using MixingWeight = uint64_t;

struct ColumnGeneratrix {
  Vec2f origin;
  Vec2f vec;
  HomographicTransform<1, float> homog{Vec4f(1.0f, 0.0f, 0.0f, 1.0f)};
};

template <typename ColorMixer, typename PixelType>
inline PixelType sampleDewarpedCell(const PixelType* const srcData,
                                    const qsizetype srcStride,
                                    const int sw,
                                    const int sh,
                                    const PixelType bgColor,
                                    const Vec2f& topLeft,
                                    const Vec2f& topRight,
                                    const Vec2f& bottomLeft,
                                    const Vec2f& bottomRight) {
  // Take a mid-point of each edge, pre-multiply by 32. 16 comes from 32 * 0.5.
  const Vec2f quad[4] = {
      16.0f * (topLeft + topRight),
      16.0f * (topRight + bottomRight),
      16.0f * (bottomRight + bottomLeft),
      16.0f * (topLeft + bottomLeft),
  };

  float fSrc32Left = quad[0][0];
  float fSrc32Top = quad[0][1];
  float fSrc32Right = fSrc32Left;
  float fSrc32Bottom = fSrc32Top;

  for (int i = 1; i < 4; ++i) {
    const Vec2f pt(quad[i]);
    if (pt[0] < fSrc32Left) {
      fSrc32Left = pt[0];
    } else if (pt[0] > fSrc32Right) {
      fSrc32Right = pt[0];
    }
    if (pt[1] < fSrc32Top) {
      fSrc32Top = pt[1];
    } else if (pt[1] > fSrc32Bottom) {
      fSrc32Bottom = pt[1];
    }
  }

  // Written so that NaN fails the check, too: it would give undefined integers below.
  const bool withinOverflowLimits = (fSrc32Top >= -32.0f * 10000.0f) && (fSrc32Left >= -32.0f * 10000.0f)
                                    && (fSrc32Bottom <= 32.0f * (float(sh) + 10000.f))
                                    && (fSrc32Right <= 32.0f * (float(sw) + 10000.f));
  if (!withinOverflowLimits) {
    // This helps to prevent integer overflows.
    return bgColor;
  }

  // Round outwards so narrow cells retain their coverage.
  const int left = static_cast<int>(std::floor(fSrc32Left));
  const int right = static_cast<int>(std::ceil(fSrc32Right));
  const int top = static_cast<int>(std::floor(fSrc32Top));
  const int bottom = static_cast<int>(std::ceil(fSrc32Bottom));
  return right > left && bottom > top
             ? sampleArea<ColorMixer>(srcData, srcStride, sw, sh, left, top, right, bottom, bgColor)
             : bgColor;
}

template <typename ColorMixer, typename PixelType>
void dewarpGeneric(const PixelType* const srcData,
                   const QSize srcSize,
                   const qsizetype srcStride,
                   PixelType* const dstData,
                   const QSize dstSize,
                   const qsizetype dstStride,
                   const CylindricalSurfaceDewarper& distortionModel,
                   const QRectF& modelDomain,
                   const PixelType bgColor) {
  const int sw = srcSize.width();
  const int sh = srcSize.height();
  const int dstWidth = dstSize.width();
  const int dstHeight = dstSize.height();
  if ((dstWidth <= 0) || (dstHeight <= 0)) {
    return;
  }

  const double modelDomainLeft = modelDomain.left();
  const double modelXScale = 1.0 / (modelDomain.right() - modelDomain.left());

  const auto modelDomainTop = static_cast<float>(modelDomain.top());
  const auto modelYScale = static_cast<float>(1.0 / (modelDomain.bottom() - modelDomain.top()));

  constexpr int kTileWidth = 32;
  // Each slice writes disjoint column bands row-by-row from precomputed tile generatrices,
  // avoiding column-major destination cache misses and large per-column coordinate buffers.
  parallelFor(
      dstWidth,
      [&](const int xBegin, const int xEnd) {
        CylindricalSurfaceDewarper::State state;
        std::array<ColumnGeneratrix, kTileWidth + 1> gens;
        std::array<Vec2f, kTileWidth + 1> rowA;
        std::array<Vec2f, kTileWidth + 1> rowB;

        const auto mapColumn = [&](const int dstX) {
          const double modelX = (dstX - modelDomainLeft) * modelXScale;
          const CylindricalSurfaceDewarper::Generatrix generatrix(distortionModel.mapGeneratrix(modelX, state));
          return ColumnGeneratrix{Vec2f(generatrix.imgLine.p1()),
                                  Vec2f(generatrix.imgLine.p2() - generatrix.imgLine.p1()),
                                  HomographicTransform<1, float>(generatrix.pln2img.mat())};
        };

        gens[0] = mapColumn(xBegin);
        for (int tileX = xBegin; tileX < xEnd; tileX += kTileWidth) {
          const int tileW = std::min(kTileWidth, xEnd - tileX);
          for (int tx = 1; tx <= tileW; ++tx) {
            gens[tx] = mapColumn(tileX + tx);
          }

          Vec2f* prevRow = rowA.data();
          Vec2f* nextRow = rowB.data();
          const float modelY0 = (0.0f - modelDomainTop) * modelYScale;
          for (int tx = 0; tx <= tileW; ++tx) {
            prevRow[tx] = gens[tx].origin + gens[tx].vec * gens[tx].homog(modelY0);
          }

          PixelType* dstLine = dstData + tileX;
          for (int dstY = 0; dstY < dstHeight; ++dstY, dstLine += dstStride) {
            const float modelY = (float(dstY + 1) - modelDomainTop) * modelYScale;
            for (int tx = 0; tx <= tileW; ++tx) {
              nextRow[tx] = gens[tx].origin + gens[tx].vec * gens[tx].homog(modelY);
            }
            for (int tx = 0; tx < tileW; ++tx) {
              dstLine[tx] = sampleDewarpedCell<ColorMixer>(srcData, srcStride, sw, sh, bgColor, prevRow[tx],
                                                           prevRow[tx + 1], nextRow[tx], nextRow[tx + 1]);
            }
            std::swap(prevRow, nextRow);
          }

          gens[0] = gens[tileW];
        }
      },
      kTileWidth);
}  // dewarpGeneric

QImage dewarpGrayscale(const QImage& src,
                       const QSize& dstSize,
                       const CylindricalSurfaceDewarper& distortionModel,
                       const QRectF& modelDomain,
                       const QColor& bgColor) {
  if (dstSize.isEmpty()) {
    return QImage();
  }
  GrayImage dst(dstSize);
  const auto bgSample = static_cast<uint8_t>(qGray(bgColor.rgb()));
  dewarpGeneric<GrayColorMixer<MixingWeight>, uint8_t>(src.bits(), src.size(), src.bytesPerLine(), dst.data(), dstSize,
                                                       dst.stride(), distortionModel, modelDomain, bgSample);
  return dst.toQImage();
}

QImage dewarpRgb(const QImage& src,
                 const QSize& dstSize,
                 const CylindricalSurfaceDewarper& distortionModel,
                 const QRectF& modelDomain,
                 const QColor& bgColor) {
  if (dstSize.isEmpty()) {
    return QImage();
  }
  QImage dst = badAllocIfNull(QImage(dstSize, QImage::Format_RGB32));
  dewarpGeneric<RgbColorMixer<MixingWeight>, uint32_t>((const uint32_t*) src.bits(), src.size(), src.bytesPerLine() / 4,
                                                       (uint32_t*) dst.bits(), dstSize, dst.bytesPerLine() / 4,
                                                       distortionModel, modelDomain, bgColor.rgb());
  return dst;
}

QImage dewarpArgb(const QImage& src,
                  const QSize& dstSize,
                  const CylindricalSurfaceDewarper& distortionModel,
                  const QRectF& modelDomain,
                  const QColor& bgColor) {
  if (dstSize.isEmpty()) {
    return QImage();
  }
  QImage dst = badAllocIfNull(QImage(dstSize, QImage::Format_ARGB32));
  dewarpGeneric<ArgbColorMixer<MixingWeight>, uint32_t>(
      (const uint32_t*) src.bits(), src.size(), src.bytesPerLine() / 4, (uint32_t*) dst.bits(), dstSize,
      dst.bytesPerLine() / 4, distortionModel, modelDomain, bgColor.rgba());
  return dst;
}
}  // namespace

QImage RasterDewarper::dewarp(const QImage& src,
                              const QSize& dstSize,
                              const CylindricalSurfaceDewarper& distortionModel,
                              const QRectF& modelDomain,
                              const QColor& bgColor) {
  if (modelDomain.isEmpty()) {
    throw std::invalid_argument("RasterDewarper: modelDomain is empty.");
  }

  switch (src.format()) {
    case QImage::Format_Invalid:
      return QImage();
    case QImage::Format_RGB32:
      return dewarpRgb(src, dstSize, distortionModel, modelDomain, bgColor);
    case QImage::Format_ARGB32:
      return dewarpArgb(src, dstSize, distortionModel, modelDomain, bgColor);
    case QImage::Format_Grayscale8:
      return dewarpGrayscale(src, dstSize, distortionModel, modelDomain, bgColor);
    case QImage::Format_Indexed8:
      if (src.isGrayscale()) {
        return dewarpGrayscale(src, dstSize, distortionModel, modelDomain, bgColor);
      } else if (src.allGray()) {
        // Only shades of gray but non-standard palette.
        return dewarpGrayscale(GrayImage(src).toQImage(), dstSize, distortionModel, modelDomain, bgColor);
      }
      break;
    case QImage::Format_Mono:
    case QImage::Format_MonoLSB:
      if (src.allGray()) {
        return dewarpGrayscale(GrayImage(src).toQImage(), dstSize, distortionModel, modelDomain, bgColor);
      }
      break;
    default:;
  }
  // Generic case: convert to either RGB32 or ARGB32.
  if (src.hasAlphaChannel()) {
    return dewarpArgb(badAllocIfNull(src.convertToFormat(QImage::Format_ARGB32)), dstSize, distortionModel, modelDomain,
                      bgColor);
  } else {
    return dewarpRgb(badAllocIfNull(src.convertToFormat(QImage::Format_RGB32)), dstSize, distortionModel, modelDomain,
                     bgColor);
  }
}  // RasterDewarper::dewarp
}  // namespace dewarping
