// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_AREASAMPLER_H_
#define SCANTAILOR_IMAGEPROC_AREASAMPLER_H_

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "ColorMixer.h"
#include "Transform.h"

namespace imageproc {
// The caller rounds its source footprint to a non-empty half-open box in units of 1/32 pixel.
// Keep 64-bit weights: a single output pixel can cover hundreds of source rows and columns.
template <typename Mixer, typename StorageUnit>
inline StorageUnit sampleArea(const StorageUnit* srcData,
                              qsizetype srcStride,
                              int sw,
                              int sh,
                              int src32Left,
                              int src32Top,
                              int src32Right,
                              int src32Bottom,
                              StorageUnit outsideColor,
                              int outsideFlags = OutsidePixels::COLOR,
                              const ExactWeightDivisor* fixedDivisor = nullptr) {
  using MixingWeight = uint64_t;
  using AccumType = typename Mixer::accumType;
  const MixingWeight footprint = static_cast<MixingWeight>(src32Right - src32Left) * (src32Bottom - src32Top);
  int srcLeft = src32Left >> 5;
  int srcRight = (src32Right - 1) >> 5;  // inclusive
  int srcTop = src32Top >> 5;
  int srcBottom = (src32Bottom - 1) >> 5;  // inclusive
  assert(srcBottom >= srcTop);
  assert(srcRight >= srcLeft);

  const auto finishMix = [&](const Mixer& mixer, const MixingWeight totalWeight) -> StorageUnit {
    if constexpr (std::is_integral_v<AccumType>) {
      if (fixedDivisor && totalWeight == fixedDivisor->weight()) {
        return mixer.mix(*fixedDivisor);
      }
    }
    return mixer.mix(static_cast<AccumType>(totalWeight));
  };

  if ((srcLeft >= 0) && (srcRight < sw) && (srcTop >= 0) && (srcBottom < sh)) {
    const StorageUnit* srcLine = &srcData[static_cast<std::ptrdiff_t>(srcTop) * srcStride];
    if ((srcTop == srcBottom) && (srcLeft == srcRight)) {
      return srcLine[srcLeft];
    }
    if ((srcLeft + 1 == srcRight) && (srcTop + 1 == srcBottom)) {
      const MixingWeight left = 32 - (src32Left & 31);
      const MixingWeight right = src32Right - (srcRight << 5);
      const MixingWeight top = 32 - (src32Top & 31);
      const MixingWeight bottom = src32Bottom - (srcBottom << 5);
      Mixer mixer;
      mixer.add(srcLine[srcLeft], static_cast<AccumType>(left * top));
      mixer.add(srcLine[srcRight], static_cast<AccumType>(right * top));
      srcLine += srcStride;
      mixer.add(srcLine[srcLeft], static_cast<AccumType>(left * bottom));
      mixer.add(srcLine[srcRight], static_cast<AccumType>(right * bottom));
      return finishMix(mixer, footprint);
    }

    // General unclipped interior block (exact same row-major order, no clipping/background checks).
    Mixer mixer;
    const MixingWeight width = src32Right - src32Left;
    const MixingWeight height = src32Bottom - src32Top;
    const MixingWeight left = 32 - (src32Left & 31);
    const MixingWeight right = src32Right - (srcRight << 5);
    const auto addRow = [&](MixingWeight rowHeight) {
      if (srcLeft == srcRight) {
        mixer.add(srcLine[srcLeft], static_cast<AccumType>(width * rowHeight));
        return;
      }
      mixer.add(srcLine[srcLeft], static_cast<AccumType>(left * rowHeight));
      const MixingWeight midWeight = 32 * rowHeight;
      for (int x = srcLeft + 1; x < srcRight; ++x) {
        mixer.add(srcLine[x], static_cast<AccumType>(midWeight));
      }
      mixer.add(srcLine[srcRight], static_cast<AccumType>(right * rowHeight));
    };
    if (srcTop == srcBottom) {
      addRow(height);
    } else {
      addRow(32 - (src32Top & 31));
      for (int y = srcTop + 1; y < srcBottom; ++y) {
        srcLine += srcStride;
        addRow(32);
      }
      srcLine += srcStride;
      addRow(src32Bottom - (srcBottom << 5));
    }
    return finishMix(mixer, footprint);
  }

  if ((srcBottom < 0) || (srcRight < 0) || (srcLeft >= sw) || (srcTop >= sh)) {
    if (outsideFlags & OutsidePixels::COLOR) {
      return outsideColor;
    }
    const int x = std::clamp((srcLeft + srcRight) >> 1, 0, sw - 1);
    const int y = std::clamp((srcTop + srcBottom) >> 1, 0, sh - 1);
    return srcData[static_cast<std::ptrdiff_t>(y) * srcStride + x];
  }

  // Clip the half-open rectangle in 1/32-pixel units. The outside area is the
  // difference, counting corners only once. The intersection above is non-empty.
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
  const MixingWeight width = src32Right - src32Left;
  const MixingWeight height = src32Bottom - src32Top;
  const MixingWeight srcArea = width * height;
  assert(srcArea > 0 && srcArea <= footprint);
  const MixingWeight backgroundArea = (outsideFlags & OutsidePixels::WEAK) ? 0 : footprint - srcArea;
  Mixer mixer;
  if (backgroundArea) {
    mixer.add(outsideColor, static_cast<AccumType>(backgroundArea));
  }

  const StorageUnit* srcLine = &srcData[static_cast<std::ptrdiff_t>(srcTop) * srcStride];

  if (srcTop == srcBottom && srcLeft == srcRight && !backgroundArea) {
    return srcLine[srcLeft];
  }

  // Keep row-major accumulation order, including for floating-point alpha.
  const MixingWeight left = 32 - (src32Left & 31);
  const MixingWeight right = src32Right - (srcRight << 5);
  const auto addRow = [&](MixingWeight rowHeight) {
    if (srcLeft == srcRight) {
      mixer.add(srcLine[srcLeft], static_cast<AccumType>(width * rowHeight));
      return;
    }
    mixer.add(srcLine[srcLeft], static_cast<AccumType>(left * rowHeight));
    const MixingWeight midWeight = 32 * rowHeight;
    for (int x = srcLeft + 1; x < srcRight; ++x) {
      mixer.add(srcLine[x], static_cast<AccumType>(midWeight));
    }
    mixer.add(srcLine[srcRight], static_cast<AccumType>(right * rowHeight));
  };
  if (srcTop == srcBottom) {
    addRow(height);
  } else {
    addRow(32 - (src32Top & 31));
    for (int y = srcTop + 1; y < srcBottom; ++y) {
      srcLine += srcStride;
      addRow(32);
    }
    srcLine += srcStride;
    addRow(src32Bottom - (srcBottom << 5));
  }

  return finishMix(mixer, srcArea + backgroundArea);
}
}  // namespace imageproc

#endif
