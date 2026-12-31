// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "RasterDewarper.h"

#include <AreaSampler.h>
#include <BadAllocIfNull.h>
#include <BinaryImage.h>
#include <BitOps.h>
#include <ColorMixer.h>
#include <GrayImage.h>
#include <ParallelFor.h>

#include <QDebug>
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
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

inline bool calcDewarpedCellBounds(const int sw,
                                   const int sh,
                                   const Vec2f& topLeft,
                                   const Vec2f& topRight,
                                   const Vec2f& bottomLeft,
                                   const Vec2f& bottomRight,
                                   int& left,
                                   int& top,
                                   int& right,
                                   int& bottom) {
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
    return false;
  }

  // Round outwards so narrow cells retain their coverage.
  left = static_cast<int>(std::floor(fSrc32Left));
  right = static_cast<int>(std::ceil(fSrc32Right));
  top = static_cast<int>(std::floor(fSrc32Top));
  bottom = static_cast<int>(std::ceil(fSrc32Bottom));
  return right > left && bottom > top;
}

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
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;
  return calcDewarpedCellBounds(sw, sh, topLeft, topRight, bottomLeft, bottomRight, left, top, right, bottom)
             ? sampleArea<ColorMixer>(srcData, srcStride, sw, sh, left, top, right, bottom, bgColor)
             : bgColor;
}

inline uint64_t countBlackInRowRange(const uint32_t* const row, const int xFirst, const int xLast) {
  const int wFirst = xFirst >> 5;
  const int wLast = xLast >> 5;
  const uint32_t firstMask = ~uint32_t(0) >> (xFirst & 31);
  const uint32_t lastMask = ~uint32_t(0) << (31 - (xLast & 31));
  if (wFirst == wLast) {
    return static_cast<uint64_t>(countNonZeroBits(row[wFirst] & firstMask & lastMask));
  }
  uint64_t black = static_cast<uint64_t>(countNonZeroBits(row[wFirst] & firstMask));
  for (int w = wFirst + 1; w < wLast; ++w) {
    black += static_cast<uint64_t>(countNonZeroBits(row[w]));
  }
  black += static_cast<uint64_t>(countNonZeroBits(row[wLast] & lastMask));
  return black;
}

inline bool sampleBinaryAreaIsBlack(const uint32_t* const srcData,
                                    const int srcWpl,
                                    const int sw,
                                    const int sh,
                                    int src32Left,
                                    int src32Top,
                                    int src32Right,
                                    int src32Bottom,
                                    const bool bgIsBlack) {
  const uint64_t footprint = static_cast<uint64_t>(src32Right - src32Left) * (src32Bottom - src32Top);
  int srcLeft = src32Left >> 5;
  int srcRight = (src32Right - 1) >> 5;  // inclusive
  int srcTop = src32Top >> 5;
  int srcBottom = (src32Bottom - 1) >> 5;  // inclusive
  assert(srcBottom >= srcTop);
  assert(srcRight >= srcLeft);

  if ((srcBottom < 0) || (srcRight < 0) || (srcLeft >= sw) || (srcTop >= sh)) {
    return bgIsBlack;
  }

  if (srcTop < 0) {
    srcTop = src32Top = 0;
  }
  if (srcBottom >= sh) {
    srcBottom = sh - 1;
    src32Bottom = sh << 5;
  }
  if (srcLeft < 0) {
    srcLeft = src32Left = 0;
  }
  if (srcRight >= sw) {
    srcRight = sw - 1;
    src32Right = sw << 5;
  }

  const uint64_t width = static_cast<uint64_t>(src32Right - src32Left);
  const uint64_t height = static_cast<uint64_t>(src32Bottom - src32Top);
  const uint64_t srcArea = width * height;
  assert(srcArea > 0 && srcArea <= footprint);
  const uint64_t backgroundArea = footprint - srcArea;

  const auto isBlack
      = [](const uint32_t* const row, const int x) -> bool { return ((row[x >> 5] >> (31 - (x & 31))) & 1u) != 0u; };

  const uint32_t* srcLine = srcData + static_cast<std::ptrdiff_t>(srcTop) * srcWpl;
  if ((srcTop == srcBottom) && (srcLeft == srcRight) && (backgroundArea == 0)) {
    return isBlack(srcLine, srcLeft);
  }

  // Fast uniform check when the clipped horizontal span fits in a single 32-bit word (~97% of near-1:1 pixels).
  if ((backgroundArea == 0) && ((srcLeft >> 5) == (srcRight >> 5)) && (srcBottom - srcTop <= 3)) {
    const int wordIdx = srcLeft >> 5;
    const uint32_t spanMask = (~uint32_t(0) >> (srcLeft & 31)) & (~uint32_t(0) << (31 - (srcRight & 31)));
    uint32_t orBits = 0;
    uint32_t andBits = spanMask;
    for (int y = srcTop; y <= srcBottom; ++y) {
      const uint32_t bits = srcData[static_cast<std::ptrdiff_t>(y) * srcWpl + wordIdx] & spanMask;
      orBits |= bits;
      andBits &= bits;
    }
    if (orBits == 0u) {
      return false;
    }
    if (andBits == spanMask) {
      return true;
    }
  }

  // Matches sampleArea<GrayColorMixer<uint64_t>> followed by BinaryImage threshold 128 exactly:
  // (whiteArea * 255 + (footprint >> 1)) / footprint < 128.
  const uint64_t whiteThreshold = footprint * 128u;
  const uint64_t halfFootprint = footprint >> 1;
  uint64_t whiteArea = bgIsBlack ? 0 : backgroundArea;

  const uint64_t leftWeight = static_cast<uint64_t>(32 - (src32Left & 31));
  const uint64_t rightWeight = static_cast<uint64_t>(src32Right - (srcRight << 5));
  const auto addRow = [&](const uint64_t rowHeight) {
    if (srcLeft == srcRight) {
      if (!isBlack(srcLine, srcLeft)) {
        whiteArea += width * rowHeight;
      }
      return;
    }
    if (!isBlack(srcLine, srcLeft)) {
      whiteArea += leftWeight * rowHeight;
    }
    if (srcLeft + 1 < srcRight) {
      const uint64_t interiorCount = static_cast<uint64_t>(srcRight - srcLeft - 1);
      const uint64_t blackCount = countBlackInRowRange(srcLine, srcLeft + 1, srcRight - 1);
      whiteArea += (interiorCount - blackCount) * (32u * rowHeight);
    }
    if (!isBlack(srcLine, srcRight)) {
      whiteArea += rightWeight * rowHeight;
    }
  };

  if (srcTop == srcBottom) {
    addRow(height);
  } else {
    addRow(static_cast<uint64_t>(32 - (src32Top & 31)));
    for (int y = srcTop + 1; y < srcBottom; ++y) {
      srcLine += srcWpl;
      addRow(32);
    }
    srcLine += srcWpl;
    addRow(static_cast<uint64_t>(src32Bottom - (srcBottom << 5)));
  }

  return (whiteArea * 255u + halfFootprint) < whiteThreshold;
}

inline bool sampleDewarpedBinaryCellIsBlack(const uint32_t* const srcData,
                                            const int srcWpl,
                                            const int sw,
                                            const int sh,
                                            const bool bgIsBlack,
                                            const Vec2f& topLeft,
                                            const Vec2f& topRight,
                                            const Vec2f& bottomLeft,
                                            const Vec2f& bottomRight) {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;
  return calcDewarpedCellBounds(sw, sh, topLeft, topRight, bottomLeft, bottomRight, left, top, right, bottom)
             ? sampleBinaryAreaIsBlack(srcData, srcWpl, sw, sh, left, top, right, bottom, bgIsBlack)
             : bgIsBlack;
}

void dewarpBinaryImpl(const uint32_t* const srcData,
                      const QSize srcSize,
                      const int srcWpl,
                      uint32_t* const dstData,
                      const QSize dstSize,
                      const int dstWpl,
                      const CylindricalSurfaceDewarper& distortionModel,
                      const QRectF& modelDomain,
                      const bool bgIsBlack) {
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
  // Parallelize over 32-bit destination words so every worker writes whole words without races.
  // Each unit is already 32 pixels wide (matching kTileWidth in dewarpGeneric), so minPerSlice = 1.
  parallelFor(
      dstWpl,
      [&](const int wordBegin, const int wordEnd) {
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

        gens[0] = mapColumn(wordBegin * kTileWidth);
        for (int wordIdx = wordBegin; wordIdx < wordEnd; ++wordIdx) {
          const int tileX = wordIdx * kTileWidth;
          const int tileW = std::min(kTileWidth, dstWidth - tileX);
          for (int tx = 1; tx <= tileW; ++tx) {
            gens[tx] = mapColumn(tileX + tx);
          }

          Vec2f* prevRow = rowA.data();
          Vec2f* nextRow = rowB.data();
          const float modelY0 = (0.0f - modelDomainTop) * modelYScale;
          for (int tx = 0; tx <= tileW; ++tx) {
            prevRow[tx] = gens[tx].origin + gens[tx].vec * gens[tx].homog(modelY0);
          }

          uint32_t* dstWord = dstData + wordIdx;
          for (int dstY = 0; dstY < dstHeight; ++dstY, dstWord += dstWpl) {
            const float modelY = (float(dstY + 1) - modelDomainTop) * modelYScale;
            for (int tx = 0; tx <= tileW; ++tx) {
              nextRow[tx] = gens[tx].origin + gens[tx].vec * gens[tx].homog(modelY);
            }
            uint32_t word = 0;
            for (int tx = 0; tx < tileW; ++tx) {
              if (sampleDewarpedBinaryCellIsBlack(srcData, srcWpl, sw, sh, bgIsBlack, prevRow[tx], prevRow[tx + 1],
                                                  nextRow[tx], nextRow[tx + 1])) {
                word |= (uint32_t(1) << (31 - tx));
              }
            }
            *dstWord = word;
            std::swap(prevRow, nextRow);
          }

          gens[0] = gens[tileW];
        }
      },
      1);
}  // dewarpBinaryImpl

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
QImage::Format resolveOutputFormat(const QImage& src) {
  switch (src.format()) {
    case QImage::Format_Invalid:
      return QImage::Format_Invalid;
    case QImage::Format_RGB32:
      return QImage::Format_RGB32;
    case QImage::Format_ARGB32:
      return QImage::Format_ARGB32;
    case QImage::Format_Grayscale8:
      return QImage::Format_Indexed8;
    case QImage::Format_Indexed8:
      if (src.allGray()) {
        return QImage::Format_Indexed8;
      }
      break;
    case QImage::Format_Mono:
    case QImage::Format_MonoLSB:
      if (src.allGray()) {
        return QImage::Format_Indexed8;
      }
      break;
    default:
      break;
  }
  return src.hasAlphaChannel() ? QImage::Format_ARGB32 : QImage::Format_RGB32;
}
}  // namespace

QImage RasterDewarper::makeBackgroundImage(const QImage& src, const QSize& dstSize, const QColor& backgroundColor) {
  if (dstSize.isEmpty()) {
    return QImage();
  }
  switch (resolveOutputFormat(src)) {
    case QImage::Format_Invalid:
      return QImage();
    case QImage::Format_Indexed8: {
      GrayImage out(dstSize);
      out.fill(static_cast<uint8_t>(qGray(backgroundColor.rgb())));
      return out.toQImage();
    }
    case QImage::Format_RGB32: {
      QImage out = badAllocIfNull(QImage(dstSize, QImage::Format_RGB32));
      out.fill(backgroundColor.rgb());
      return out;
    }
    case QImage::Format_ARGB32: {
      QImage out = badAllocIfNull(QImage(dstSize, QImage::Format_ARGB32));
      out.fill(backgroundColor.rgba());
      return out;
    }
    default:
      return QImage();
  }
}

QImage RasterDewarper::dewarp(const QImage& src,
                              const QSize& dstSize,
                              const CylindricalSurfaceDewarper& distortionModel,
                              const QRectF& modelDomain,
                              const QColor& bgColor) {
  if (modelDomain.isEmpty()) {
    throw std::invalid_argument("RasterDewarper: modelDomain is empty.");
  }

  switch (resolveOutputFormat(src)) {
    case QImage::Format_Invalid:
      return QImage();
    case QImage::Format_RGB32:
      if (src.format() == QImage::Format_RGB32) {
        return dewarpRgb(src, dstSize, distortionModel, modelDomain, bgColor);
      }
      return dewarpRgb(badAllocIfNull(src.convertToFormat(QImage::Format_RGB32)), dstSize, distortionModel, modelDomain,
                       bgColor);
    case QImage::Format_ARGB32:
      if (src.format() == QImage::Format_ARGB32) {
        return dewarpArgb(src, dstSize, distortionModel, modelDomain, bgColor);
      }
      return dewarpArgb(badAllocIfNull(src.convertToFormat(QImage::Format_ARGB32)), dstSize, distortionModel,
                        modelDomain, bgColor);
    case QImage::Format_Indexed8:
      if ((src.format() == QImage::Format_Grayscale8)
          || ((src.format() == QImage::Format_Indexed8) && src.isGrayscale())) {
        return dewarpGrayscale(src, dstSize, distortionModel, modelDomain, bgColor);
      }
      return dewarpGrayscale(GrayImage(src).toQImage(), dstSize, distortionModel, modelDomain, bgColor);
    default:
      return QImage();
  }
}  // RasterDewarper::dewarp

BinaryImage RasterDewarper::dewarp(const BinaryImage& src,
                                   const QSize& dstSize,
                                   const CylindricalSurfaceDewarper& distortionModel,
                                   const QRectF& modelDomain,
                                   const BWColor backgroundColor) {
  if (modelDomain.isEmpty()) {
    throw std::invalid_argument("RasterDewarper: modelDomain is empty.");
  }
  if (src.isNull() || dstSize.isEmpty()) {
    return BinaryImage();
  }
  BinaryImage dst(dstSize);
  dewarpBinaryImpl(src.data(), src.size(), src.wordsPerLine(), dst.data(), dstSize, dst.wordsPerLine(), distortionModel,
                   modelDomain, backgroundColor == BLACK);
  return dst;
}  // RasterDewarper::dewarp(BinaryImage)
}  // namespace dewarping
