// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "RasterDewarper.h"

#include <AreaSampler.h>
#include <BadAllocIfNull.h>
#include <ColorMixer.h>
#include <GrayImage.h>

#include <QDebug>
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

template <typename ColorMixer, typename PixelType>
void areaMapGeneratrix(const PixelType* const srcData,
                       const QSize srcSize,
                       const qsizetype srcStride,
                       PixelType* pDst,
                       const QSize dstSize,
                       const qsizetype dstStride,
                       const PixelType bgColor,
                       const std::vector<Vec2f>& prevGridColumn,
                       const std::vector<Vec2f>& nextGridColumn) {
  const int sw = srcSize.width();
  const int sh = srcSize.height();
  const int dstHeight = dstSize.height();

  const Vec2f* srcLeftPoints = &prevGridColumn[0];
  const Vec2f* srcRightPoints = &nextGridColumn[0];

  Vec2f f_src32_quad[4];

  for (int dstY = 0; dstY < dstHeight; ++dstY) {
    // Take a mid-point of each edge, pre-multiply by 32,
    // write the result to f_src32_quad. 16 comes from 32*0.5
    f_src32_quad[0] = 16.0f * (srcLeftPoints[0] + srcRightPoints[0]);
    f_src32_quad[1] = 16.0f * (srcRightPoints[0] + srcRightPoints[1]);
    f_src32_quad[2] = 16.0f * (srcRightPoints[1] + srcLeftPoints[1]);
    f_src32_quad[3] = 16.0f * (srcLeftPoints[0] + srcLeftPoints[1]);
    ++srcLeftPoints;
    ++srcRightPoints;

    // Calculate the bounding box of src_quad.

    float fSrc32Left = f_src32_quad[0][0];
    float fSrc32Top = f_src32_quad[0][1];
    float fSrc32Right = fSrc32Left;
    float fSrc32Bottom = fSrc32Top;

    for (int i = 1; i < 4; ++i) {
      const Vec2f pt(f_src32_quad[i]);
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
      *pDst = bgColor;
      pDst += dstStride;
      continue;
    }

    // Round outwards so narrow cells retain their coverage.
    const int left = static_cast<int>(std::floor(fSrc32Left));
    const int right = static_cast<int>(std::ceil(fSrc32Right));
    const int top = static_cast<int>(std::floor(fSrc32Top));
    const int bottom = static_cast<int>(std::ceil(fSrc32Bottom));
    *pDst = right > left && bottom > top
                ? sampleArea<ColorMixer>(srcData, srcStride, sw, sh, left, top, right, bottom, bgColor)
                : bgColor;
    pDst += dstStride;
  }
}  // areaMapGeneratrix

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
  const int dstWidth = dstSize.width();
  const int dstHeight = dstSize.height();

  CylindricalSurfaceDewarper::State state;

  const double modelDomainLeft = modelDomain.left();
  const double modelXScale = 1.0 / (modelDomain.right() - modelDomain.left());

  const auto modelDomainTop = static_cast<float>(modelDomain.top());
  const auto modelYScale = static_cast<float>(1.0 / (modelDomain.bottom() - modelDomain.top()));

  std::vector<Vec2f> prevGridColumn(dstHeight + 1);
  std::vector<Vec2f> nextGridColumn(dstHeight + 1);

  for (int dstX = 0; dstX <= dstWidth; ++dstX) {
    const double modelX = (dstX - modelDomainLeft) * modelXScale;
    const CylindricalSurfaceDewarper::Generatrix generatrix(distortionModel.mapGeneratrix(modelX, state));

    const HomographicTransform<1, float> homog(generatrix.pln2img.mat());
    const Vec2f origin(generatrix.imgLine.p1());
    const Vec2f vec(generatrix.imgLine.p2() - generatrix.imgLine.p1());
    for (int dstY = 0; dstY <= dstHeight; ++dstY) {
      const float modelY = (float(dstY) - modelDomainTop) * modelYScale;
      nextGridColumn[dstY] = origin + vec * homog(modelY);
    }

    if (dstX != 0) {
      areaMapGeneratrix<ColorMixer, PixelType>(srcData, srcSize, srcStride, dstData + dstX - 1, dstSize, dstStride,
                                               bgColor, prevGridColumn, nextGridColumn);
    }

    prevGridColumn.swap(nextGridColumn);
  }
}  // dewarpGeneric

QImage dewarpGrayscale(const QImage& src,
                       const QSize& dstSize,
                       const CylindricalSurfaceDewarper& distortionModel,
                       const QRectF& modelDomain,
                       const QColor& bgColor) {
  GrayImage dst(dstSize);
  const auto bgSample = static_cast<uint8_t>(qGray(bgColor.rgb()));
  dst.fill(bgSample);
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
  dst.fill(bgColor.rgb());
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
  dst.fill(bgColor.rgba());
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
