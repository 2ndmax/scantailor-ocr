// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Shear.h"

#include <cassert>
#include <cmath>
#include <stdexcept>

#include "RasterOp.h"

namespace imageproc {
namespace {
int clampShift(const double shift, const int limit) {
  if (shift <= -double(limit)) {
    return -limit;
  }
  if (shift >= double(limit)) {
    return limit;
  }
  return static_cast<int>(shift);
}

void shearFromToImpl(const BinaryImage& src,
                     BinaryImage& dst,
                     const double shear,
                     const double origin,
                     const BWColor backgroundColor,
                     const bool horizontal) {
  if (src.isNull() || dst.isNull()) {
    throw std::invalid_argument("Can't shear a null image");
  }
  if (src.size() != dst.size()) {
    throw std::invalid_argument("Can't shear when dst.size() != src.size()");
  }
  if (!std::isfinite(shear) || !std::isfinite(origin)) {
    throw std::invalid_argument("Can't shear with non-finite shear parameters");
  }

  const int alongSize = horizontal ? src.height() : src.width();
  const int acrossSize = horizontal ? src.width() : src.height();
  const auto rectFor = [horizontal](int aPos, int bPos, int aLen, int bLen) {
    return horizontal ? QRect(bPos, aPos, bLen, aLen) : QRect(aPos, bPos, aLen, bLen);
  };
  const auto pointFor
      = [horizontal](int aPos, int bPos) { return horizontal ? QPoint(bPos, aPos) : QPoint(aPos, bPos); };

  const double floorStart = std::floor(0.5 + shear * (0.5 - origin));
  const double floorEnd = std::floor(0.5 + shear * (alongSize - 0.5 - origin));
  if ((floorStart == 0.0) && (floorEnd == 0.0)) {
    dst = src;
    return;
  }

  int shift1 = clampShift(floorStart, acrossSize);
  int i1 = 0;
  for (int i2 = 1;; ++i2) {
    const double nextFloor = (i2 == alongSize) ? floorEnd : std::floor(0.5 + shear * (i2 + 0.5 - origin));
    const int shift2 = clampShift(nextFloor, acrossSize);
    if ((shift1 == shift2) && (i2 != alongSize)) {
      continue;
    }
    const int blockLen = i2 - i1;
    if (std::abs(shift1) >= acrossSize) {
      dst.fill(rectFor(i1, 0, blockLen, acrossSize), backgroundColor);
    } else if (shift1 < 0) {
      rasterOp<RopSrc>(dst, rectFor(i1, 0, blockLen, acrossSize + shift1), src, pointFor(i1, -shift1));
      dst.fill(rectFor(i1, acrossSize + shift1, blockLen, -shift1), backgroundColor);
    } else if (shift1 > 0) {
      rasterOp<RopSrc>(dst, rectFor(i1, shift1, blockLen, acrossSize - shift1), src, pointFor(i1, 0));
      dst.fill(rectFor(i1, 0, blockLen, shift1), backgroundColor);
    } else {
      rasterOp<RopSrc>(dst, rectFor(i1, 0, blockLen, acrossSize), src, pointFor(i1, 0));
    }
    if (i2 == alongSize) {
      break;
    }
    i1 = i2;
    shift1 = shift2;
  }
}
}  // namespace

void hShearFromTo(const BinaryImage& src,
                  BinaryImage& dst,
                  const double shear,
                  const double yOrigin,
                  const BWColor backgroundColor) {
  shearFromToImpl(src, dst, shear, yOrigin, backgroundColor, true);
}

void vShearFromTo(const BinaryImage& src,
                  BinaryImage& dst,
                  const double shear,
                  const double xOrigin,
                  const BWColor backgroundColor) {
  shearFromToImpl(src, dst, shear, xOrigin, backgroundColor, false);
}

BinaryImage hShear(const BinaryImage& src, const double shear, const double yOrigin, const BWColor backgroundColor) {
  BinaryImage dst(src.width(), src.height());
  hShearFromTo(src, dst, shear, yOrigin, backgroundColor);
  return dst;
}

BinaryImage vShear(const BinaryImage& src, const double shear, const double xOrigin, const BWColor backgroundColor) {
  BinaryImage dst(src.width(), src.height());
  vShearFromTo(src, dst, shear, xOrigin, backgroundColor);
  return dst;
}

void hShearInPlace(BinaryImage& image, const double shear, const double yOrigin, const BWColor backgroundColor) {
  hShearFromTo(image, image, shear, yOrigin, backgroundColor);
}

void vShearInPlace(BinaryImage& image, const double shear, const double xOrigin, const BWColor backgroundColor) {
  vShearFromTo(image, image, shear, xOrigin, backgroundColor);
}
}  // namespace imageproc
