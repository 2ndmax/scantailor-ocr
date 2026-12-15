// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_LOCALPEAKS_H_
#define SCANTAILOR_IMAGEPROC_LOCALPEAKS_H_

#include <QPoint>
#include <QRect>
#include <QSize>
#include <algorithm>
#include <cstdint>
#include <vector>

#include "BWColor.h"
#include "BinaryImage.h"
#include "Connectivity.h"
#include "Morphology.h"
#include "RasterOp.h"
#include "SeedFill.h"

namespace imageproc::detail {

template <typename T>
void max3x1(const T* src, T* dst, const int width, const int height) {
  if (width == 1) {
    std::copy_n(src, static_cast<size_t>(width) * height, dst);
    return;
  }
  for (int y = 0; y < height; ++y, src += width, dst += width) {
    dst[0] = (std::max) (src[0], src[1]);
    for (int x = 1; x < width - 1; ++x) {
      dst[x] = (std::max) (src[x - 1], (std::max) (src[x], src[x + 1]));
    }
    dst[width - 1] = (std::max) (src[width - 1], src[width - 2]);
  }
}

template <typename T>
void max1x3(const T* src, T* dst, const int width, const int height) {
  if (height == 1) {
    std::copy_n(src, static_cast<size_t>(width) * height, dst);
    return;
  }
  for (int x = 0; x < width; ++x) {
    dst[x] = (std::max) (src[x], src[x + width]);
  }
  const T* pSrc = src + width;
  T* pDst = dst + width;
  for (int y = 1; y < height - 1; ++y, pSrc += width, pDst += width) {
    for (int x = 0; x < width; ++x) {
      pDst[x] = (std::max) (pSrc[x - width], (std::max) (pSrc[x], pSrc[x + width]));
    }
  }
  for (int x = 0; x < width; ++x) {
    pDst[x] = (std::max) (pSrc[x], pSrc[x - width]);
  }
}

template <typename T>
BinaryImage findPeakCandidates(const T* src,
                               const int width,
                               const int height,
                               const int pad,
                               const int passes,
                               const T lowerBound) {
  const int totalW = width + 2 * pad;
  const int totalH = height + 2 * pad;
  const size_t totalSize = static_cast<size_t>(totalW) * totalH;
  std::vector<T> bufA(totalSize, 0);
  std::vector<T> bufB(totalSize, 0);

  const T* cur = src;
  for (int p = 0; p < passes; ++p) {
    max3x1(cur, bufA.data(), totalW, totalH);
    cur = bufA.data();
  }
  for (int p = 0; p < passes; ++p) {
    max1x3(cur, (p & 1) ? bufA.data() : bufB.data(), totalW, totalH);
    cur = (p & 1) ? bufA.data() : bufB.data();
  }

  BinaryImage dst(width, height, WHITE);
  uint32_t* dstLine = dst.data();
  const int dstWpl = dst.wordsPerLine();
  const T* srcLine = src + static_cast<size_t>(pad) * totalW + pad;
  const T* maxLine = cur + static_cast<size_t>(pad) * totalW + pad;
  const uint32_t msb = uint32_t(1) << 31;

  for (int y = 0; y < height; ++y, dstLine += dstWpl, srcLine += totalW, maxLine += totalW) {
    for (int x = 0; x < width; ++x) {
      if ((srcLine[x] >= lowerBound) && (srcLine[x] == maxLine[x])) {
        dstLine[x >> 5] |= msb >> (x & 31);
      }
    }
  }
  return dst;
}

template <typename T>
BinaryImage findLocalPeaks(T* data,
                           const int width,
                           const int height,
                           const int pad,
                           const int passes,
                           const T lowerBound) {
  BinaryImage peakCandidates(findPeakCandidates(data, width, height, pad, passes, lowerBound));

  const int k = 2 * passes + 1;
  BinaryImage neighborhoodMask(
      dilateBrick(peakCandidates, QSize(k, k), peakCandidates.rect().adjusted(-pad, -pad, pad, pad)));
  rasterOp<RopXor<RopSrc, RopDst>>(neighborhoodMask, neighborhoodMask.rect().adjusted(pad, pad, -pad, -pad),
                                   peakCandidates, QPoint(0, 0));

  const int totalW = width + 2 * pad;
  const int totalH = height + 2 * pad;
  const uint32_t* maskLine = neighborhoodMask.data();
  const int maskWpl = neighborhoodMask.wordsPerLine();
  const uint32_t msb = uint32_t(1) << 31;
  T* dataLine = data;
  for (int y = 0; y < totalH; ++y, dataLine += totalW, maskLine += maskWpl) {
    for (int x = 0; x < totalW; ++x) {
      if (maskLine[x >> 5] & (msb >> (x & 31))) {
        ++dataLine[x];
      }
    }
  }
  neighborhoodMask.release();

  BinaryImage diff(findPeakCandidates(data, width, height, pad, passes, lowerBound));
  rasterOp<RopXor<RopSrc, RopDst>>(diff, peakCandidates);
  const BinaryImage notPeaks(seedFill(diff, peakCandidates, CONN8));
  diff.release();

  rasterOp<RopXor<RopSrc, RopDst>>(peakCandidates, notPeaks);
  return peakCandidates;
}

}  // namespace imageproc::detail
#endif  // ifndef SCANTAILOR_IMAGEPROC_LOCALPEAKS_H_
