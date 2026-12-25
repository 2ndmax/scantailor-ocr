// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Morphology.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

#include "BinaryImage.h"
#include "GrayImage.h"
#include "Grayscale.h"
#include "ParallelFor.h"
#include "RasterOp.h"

namespace imageproc {
Brick::Brick(const QSize& size) : Brick(size, QPoint(size.width() >> 1, size.height() >> 1)) {}

Brick::Brick(const QSize& size, const QPoint& origin)
    : Brick(-origin.x(), -origin.y(), size.width() - 1 - origin.x(), size.height() - 1 - origin.y()) {}

Brick::Brick(int minX, int minY, int maxX, int maxY) : m_minX(minX), m_maxX(maxX), m_minY(minY), m_maxY(maxY) {}

void Brick::flip() {
  const int newMinX = -m_maxX;
  m_maxX = -m_minX;
  m_minX = newMinX;
  const int newMinY = -m_maxY;
  m_maxY = -m_minY;
  m_minY = newMinY;
}

Brick Brick::flipped() const {
  Brick brick(*this);
  brick.flip();
  return brick;
}

namespace {
class ReusableImages {
 public:
  void store(BinaryImage& img);

  BinaryImage retrieveOrCreate(const QSize& size);

 private:
  std::vector<BinaryImage> m_images;
};


void ReusableImages::store(BinaryImage& img) {
  assert(!img.isNull());

  // Using push_back(null_image) then swap() avoids atomic operations
  // inside BinaryImage.
  m_images.emplace_back();
  m_images.back().swap(img);
}

BinaryImage ReusableImages::retrieveOrCreate(const QSize& size) {
  if (m_images.empty()) {
    return BinaryImage(size);
  } else {
    BinaryImage img;
    m_images.back().swap(img);
    m_images.pop_back();
    return img;
  }
}

class CoordinateSystem {
 public:
  /**
   * \brief Constructs a global coordinate system.
   */
  CoordinateSystem() : m_origin(0, 0) {}

  /**
   * \brief Constructs a coordinate system relative to the global system.
   */
  explicit CoordinateSystem(const QPoint& origin) : m_origin(origin) {}

  const QPoint& origin() const { return m_origin; }

  QRect fromGlobal(const QRect& rect) const { return rect.translated(-m_origin); }

  QRect toGlobal(const QRect& rect) const { return rect.translated(m_origin); }

  QRect mapTo(const QRect& rect, const CoordinateSystem& targetCs) const {
    return rect.translated(m_origin).translated(-targetCs.origin());
  }

 private:
  QPoint m_origin;
};


void adjustToFit(const QRect& fitInto, QRect& fitAndAdjust, QRect& adjustOnly) {
  int adjLeft = fitInto.left() - fitAndAdjust.left();
  if (adjLeft < 0) {
    adjLeft = 0;
  }

  int adjRight = fitInto.right() - fitAndAdjust.right();
  if (adjRight > 0) {
    adjRight = 0;
  }

  int adjTop = fitInto.top() - fitAndAdjust.top();
  if (adjTop < 0) {
    adjTop = 0;
  }

  int adjBottom = fitInto.bottom() - fitAndAdjust.bottom();
  if (adjBottom > 0) {
    adjBottom = 0;
  }

  fitAndAdjust.adjust(adjLeft, adjTop, adjRight, adjBottom);
  adjustOnly.adjust(adjLeft, adjTop, adjRight, adjBottom);
}

inline QRect extendByBrick(const QRect& rect, const Brick& brick) {
  return rect.adjusted(brick.minX(), brick.minY(), brick.maxX(), brick.maxY());
}

inline QRect shrinkByBrick(const QRect& rect, const Brick& brick) {
  return rect.adjusted(brick.maxX(), brick.maxY(), brick.minX(), brick.minY());
}

const int COMPOSITE_THRESHOLD = 8;

void doInitialCopy(BinaryImage& dst,
                   const CoordinateSystem& dstCs,
                   const QRect& dstRelevantRect,
                   const BinaryImage& src,
                   const CoordinateSystem& srcCs,
                   const BWColor initialColor,
                   const int dx,
                   const int dy) {
  QRect srcRect(src.rect());
  QRect dstRect(srcCs.mapTo(srcRect, dstCs));
  dstRect.translate(dx, dy);
  adjustToFit(dstRelevantRect, dstRect, srcRect);

  rasterOp<RopSrc>(dst, dstRect, src, srcRect.topLeft());

  dst.fillFrame(dstRelevantRect, dstRect, initialColor);
}

template <typename Rop>
void spreadInto(BinaryImage& dst,
                const CoordinateSystem& dstCs,
                const QRect& dstRelevantRect,
                const BinaryImage& src,
                const CoordinateSystem& srcCs,
                const int dxMin,
                const int dxStep,
                const int dyMin,
                const int dyStep,
                const int numSteps) {
  assert(dxStep == 0 || dyStep == 0);

  int dx = dxMin;
  int dy = dyMin;
  for (int i = 0; i < numSteps; ++i, dx += dxStep, dy += dyStep) {
    QRect srcRect(src.rect());
    QRect dstRect(srcCs.mapTo(srcRect, dstCs));
    dstRect.translate(dx, dy);

    adjustToFit(dstRelevantRect, dstRect, srcRect);

    rasterOp<Rop>(dst, dstRect, src, srcRect.topLeft());
  }
}

template <typename Rop>
void spreadInDirectionLow(BinaryImage& dst,
                          const CoordinateSystem& dstCs,
                          const QRect& dstRelevantRect,
                          const BinaryImage& src,
                          const CoordinateSystem& srcCs,
                          const int dxMin,
                          const int dxStep,
                          const int dyMin,
                          const int dyStep,
                          const int numSteps,
                          const BWColor initialColor,
                          const bool dstCompositionAllowed) {
  assert(dxStep == 0 || dyStep == 0);

  if (numSteps == 0) {
    return;
  }

  doInitialCopy(dst, dstCs, dstRelevantRect, src, srcCs, initialColor, dxMin, dyMin);

  if (numSteps == 1) {
    return;
  }

  int remainingDxMin = dxMin + dxStep;
  int remainingDyMin = dyMin + dyStep;
  int remainingSteps = numSteps - 1;

  if (dstCompositionAllowed) {
    int dx = dxStep;
    int dy = dyStep;
    int i = 1;
    for (; (i << 1) <= numSteps; i <<= 1, dx <<= 1, dy <<= 1) {
      QRect dstRect(dst.rect());
      QRect srcRect(dstRect);
      dstRect.translate(dx, dy);

      adjustToFit(dstRelevantRect, dstRect, srcRect);

      rasterOp<Rop>(dst, dstRect, dst, srcRect.topLeft());
    }

    remainingDxMin = dxMin + dx;
    remainingDyMin = dyMin + dy;
    remainingSteps = numSteps - i;
  }

  if (remainingSteps > 0) {
    spreadInto<Rop>(dst, dstCs, dstRelevantRect, src, srcCs, remainingDxMin, dxStep, remainingDyMin, dyStep,
                    remainingSteps);
  }
}  // spreadInDirectionLow

template <typename Rop>
void spreadInDirection(BinaryImage& dst,
                       const CoordinateSystem& dstCs,
                       const QRect& dstRelevantRect,
                       const BinaryImage& src,
                       const CoordinateSystem& srcCs,
                       ReusableImages& tmpImages,
                       const CoordinateSystem& tmpCs,
                       const QSize& tmpImageSize,
                       const int dxMin,
                       const int dxStep,
                       const int dyMin,
                       const int dyStep,
                       const int numSteps,
                       const BWColor initialColor,
                       const bool dstCompositionAllowed) {
  assert(dxStep == 0 || dyStep == 0);

  if (numSteps < COMPOSITE_THRESHOLD) {
    spreadInDirectionLow<Rop>(dst, dstCs, dstRelevantRect, src, srcCs, dxMin, dxStep, dyMin, dyStep, numSteps,
                              initialColor, dstCompositionAllowed);
    return;
  }

  const auto firstPhaseSteps = (int) std::sqrt((double) numSteps);

  BinaryImage tmp(tmpImages.retrieveOrCreate(tmpImageSize));

  spreadInDirection<Rop>(tmp, tmpCs, tmp.rect(), src, srcCs, tmpImages, tmpCs, tmpImageSize, dxMin, dxStep, dyMin,
                         dyStep, firstPhaseSteps, initialColor, true);

  const int secondPhaseSteps = numSteps / firstPhaseSteps;

  spreadInDirection<Rop>(dst, dstCs, dstRelevantRect, tmp, tmpCs, tmpImages, tmpCs, tmpImageSize, 0,
                         dxStep * firstPhaseSteps, 0, dyStep * firstPhaseSteps, secondPhaseSteps, initialColor,
                         dstCompositionAllowed);

  const int stepsDone = firstPhaseSteps * secondPhaseSteps;
  const int stepsRemaining = numSteps - stepsDone;

  if (stepsRemaining <= 0) {
    assert(stepsRemaining == 0);
  } else if (stepsRemaining < COMPOSITE_THRESHOLD) {
    spreadInto<Rop>(dst, dstCs, dstRelevantRect, src, srcCs, dxMin + dxStep * stepsDone, dxStep,
                    dyMin + dyStep * stepsDone, dyStep, stepsRemaining);
  } else {
    spreadInDirection<Rop>(tmp, tmpCs, tmp.rect(), src, srcCs, tmpImages, tmpCs, tmpImageSize,
                           dxMin + dxStep * stepsDone, dxStep, dyMin + dyStep * stepsDone, dyStep, stepsRemaining,
                           initialColor, true);

    spreadInto<Rop>(dst, dstCs, dstRelevantRect, tmp, tmpCs, 0, 0, 0, 0, 1);
  }

  tmpImages.store(tmp);
}  // spreadInDirection

template <typename Rop>
void dilateOrErodeBrick(BinaryImage& dst,
                        const BinaryImage& src,
                        const Brick& brick,
                        const QRect& dstArea,
                        const BWColor srcSurroundings,
                        const BWColor spreadingColor) {
  assert(!src.isNull());
  assert(!brick.isEmpty());
  assert(!dstArea.isEmpty());

  if (!extendByBrick(src.rect(), brick).intersects(dstArea)) {
    dst.fill(srcSurroundings);
    return;
  }

  const CoordinateSystem srcCs;  // global coordinate system
  const CoordinateSystem dstCs(dstArea.topLeft());
  const QRect dstImageRect(QPoint(0, 0), dstArea.size());

  // Area in dst coordinates that matters.
  // Everything outside of it will be overwritten.
  QRect dstRelevantRect(dstImageRect);

  if (srcSurroundings == spreadingColor) {
    dstRelevantRect = dstCs.fromGlobal(src.rect());
    dstRelevantRect = shrinkByBrick(dstRelevantRect, brick);
    dstRelevantRect = dstRelevantRect.intersected(dstImageRect);
    if (dstRelevantRect.isEmpty()) {
      dst.fill(srcSurroundings);
      return;
    }
  }

  const QRect tmpArea(
      dstCs.toGlobal(dstRelevantRect).adjusted(-(brick.maxX() - brick.minX()), -(brick.maxY() - brick.minY()), 0, 0));

  CoordinateSystem tmpCs(tmpArea.topLeft());
  const QRect tmpImageRect(QPoint(0, 0), tmpArea.size());

  ReusableImages tmpImages;

  if (brick.minY() == brick.maxY()) {
    spreadInDirection<Rop>(dst, dstCs, dstRelevantRect, src, srcCs, tmpImages, tmpCs, tmpImageRect.size(), brick.minX(),
                           1, brick.minY(), 0, brick.width(), !spreadingColor, false);
  } else if (brick.minX() == brick.maxX()) {
    spreadInDirection<Rop>(dst, dstCs, dstRelevantRect, src, srcCs, tmpImages, tmpCs, tmpImageRect.size(), brick.minX(),
                           0, brick.minY(), 1, brick.height(), !spreadingColor, false);
  } else {
    BinaryImage tmp(tmpArea.size());
    spreadInDirection<Rop>(tmp, tmpCs, tmpImageRect, src, srcCs, tmpImages, tmpCs, tmpImageRect.size(), brick.minX(), 1,
                           brick.minY(), 0, brick.width(), !spreadingColor, true);

    spreadInDirection<Rop>(dst, dstCs, dstRelevantRect, tmp, tmpCs, tmpImages, tmpCs, tmpImageRect.size(), 0, 0, 0, 1,
                           brick.height(), !spreadingColor, false);
  }

  if (srcSurroundings == spreadingColor) {
    dst.fillExcept(dstRelevantRect, srcSurroundings);
  }
}  // dilateOrErodeBrick

class Darker {
 public:
  static uint8_t select(uint8_t v1, uint8_t v2) { return std::min(v1, v2); }
};


class Lighter {
 public:
  static uint8_t select(uint8_t v1, uint8_t v2) { return std::max(v1, v2); }
};


enum class Axis { Horizontal, Vertical };

// The source starts at the first pixel of the first window. Specialize the strides
// at compile time so horizontal passes still use contiguous reads and writes.
template <typename MinOrMax, Axis Direction>
void spreadGray(GrayImage& dst, const GrayImage& src, QPoint start, int window) {
  constexpr bool horizontal = Direction == Axis::Horizontal;
  const int length = horizontal ? dst.width() : dst.height();
  const int lines = horizontal ? dst.height() : dst.width();
  const ptrdiff_t srcStride = src.stride();
  const ptrdiff_t dstStride = dst.stride();
  const uint8_t* const input = src.data() + static_cast<ptrdiff_t>(start.y()) * srcStride + start.x();
  uint8_t* const output = dst.data();

  parallelFor(lines, [=](const int lineBegin, const int lineEnd) {
    const ptrdiff_t srcStep = horizontal ? 1 : srcStride;
    const ptrdiff_t dstStep = horizontal ? 1 : dstStride;
    const ptrdiff_t srcPitch = horizontal ? srcStride : 1;
    const ptrdiff_t dstPitch = horizontal ? dstStride : 1;
    // Each slice reuses its own scratch buffer across all assigned lines.
    std::vector<uint8_t> extrema(static_cast<size_t>(window) * 2 - 1);

    for (int line = lineBegin; line < lineEnd; ++line) {
      const uint8_t* const srcLine = input + static_cast<ptrdiff_t>(line) * srcPitch;
      uint8_t* const dstLine = output + static_cast<ptrdiff_t>(line) * dstPitch;
      for (int first = 0; first < length; first += window) {
        const int count = std::min(window, length - first);
        const uint8_t* const segment = srcLine + static_cast<ptrdiff_t>(first) * srcStep;
        // All windows in this segment share pixel window - 1. Accumulate extrema
        // outward from it, then combine the two ends of each window.
        const int center = window - 1;
        const uint8_t* const middle = segment + static_cast<ptrdiff_t>(center) * srcStep;
        const uint8_t* pixel = middle;
        uint8_t value = *middle;
        extrema[center] = value;
        for (int i = center - 1; i >= 0; --i) {
          pixel -= srcStep;
          value = MinOrMax::select(value, *pixel);
          extrema[i] = value;
        }
        pixel = middle;
        value = extrema[center];
        for (int i = 1; i < count; ++i) {
          pixel += srcStep;
          value = MinOrMax::select(value, *pixel);
          extrema[center + i] = value;
        }
        uint8_t* const target = dstLine + static_cast<ptrdiff_t>(first) * dstStep;
        for (int i = 0; i < count; ++i) {
          target[static_cast<ptrdiff_t>(i) * dstStep] = MinOrMax::select(extrema[i], extrema[center + i]);
        }
      }
    }
  });
}

GrayImage extendGrayImage(const GrayImage& src, const QRect& dstArea, const uint8_t background) {
  GrayImage dst(dstArea.size());

  const CoordinateSystem dstCs(dstArea.topLeft());
  const QRect srcRectInDstCs(dstCs.fromGlobal(src.rect()));
  const QRect boundSrcRectInDstCs(srcRectInDstCs.intersected(dst.rect()));

  if (boundSrcRectInDstCs.isEmpty()) {
    dst.fill(background);
    return dst;
  }

  const uint8_t* srcLine = src.data();
  uint8_t* dstLine = dst.data();
  const int srcStride = src.stride();
  const int dstStride = dst.stride();

  int y = 0;
  for (; y < boundSrcRectInDstCs.top(); ++y, dstLine += dstStride) {
    memset(dstLine, background, dstStride);
  }

  const int frontSpanLen = boundSrcRectInDstCs.left();
  const int dataSpanLen = boundSrcRectInDstCs.width();
  const int backSpanOffset = frontSpanLen + dataSpanLen;
  const int backSpanLen = dstArea.width() - backSpanOffset;

  const QPoint srcOffset(boundSrcRectInDstCs.topLeft() - srcRectInDstCs.topLeft());

  srcLine += srcOffset.x() + srcOffset.y() * srcStride;
  for (; y <= boundSrcRectInDstCs.bottom(); ++y) {
    memset(dstLine, background, frontSpanLen);
    memcpy(dstLine + frontSpanLen, srcLine, dataSpanLen);
    memset(dstLine + backSpanOffset, background, backSpanLen);

    srcLine += srcStride;
    dstLine += dstStride;
  }

  const int height = dstArea.height();
  for (; y < height; ++y, dstLine += dstStride) {
    memset(dstLine, background, dstStride);
  }
  return dst;
}  // extendGrayImage

template <typename MinOrMax>
GrayImage dilateOrErodeGray(const GrayImage& src,
                            const Brick& brick,
                            const QRect& dstArea,
                            const unsigned char srcSurroundings) {
  assert(!src.isNull());
  assert(!brick.isEmpty());
  assert(!dstArea.isEmpty());

  GrayImage dst(dstArea.size());

  if (!extendByBrick(src.rect(), brick).intersects(dstArea)) {
    dst.fill(srcSurroundings);
    return dst;
  }
  const Brick collect = brick.flipped();
  const QRect required = extendByBrick(dstArea, collect);
  const int width = collect.maxX() - collect.minX() + 1;
  const int height = collect.maxY() - collect.minY() + 1;

  // Only allocate a padded source if the neighborhood crosses an image edge.
  const auto firstPass = [&](GrayImage& target) {
    const bool contained = src.rect().contains(required);
    const GrayImage input = contained ? src : extendGrayImage(src, required, srcSurroundings);
    const QPoint start = contained ? required.topLeft() : QPoint();
    if (width == 1 && height > 1) {
      spreadGray<MinOrMax, Axis::Vertical>(target, input, start, height);
    } else {
      spreadGray<MinOrMax, Axis::Horizontal>(target, input, start, width);
    }
  };

  if (width > 1 && height > 1) {
    GrayImage tmp(QSize(dst.width(), required.height()));
    firstPass(tmp);
    spreadGray<MinOrMax, Axis::Vertical>(dst, tmp, QPoint(), height);
  } else {
    firstPass(dst);
  }
  return dst;
}

template <typename Image, typename Shape>
void validate(const char* operation, const Image& src, const Shape& brick, const QRect& dstArea) {
  if (src.isNull()) {
    throw std::invalid_argument(std::string(operation) + ": src image is null");
  }
  if (brick.isEmpty()) {
    throw std::invalid_argument(std::string(operation) + ": brick is empty");
  }
  if (dstArea.isEmpty()) {
    throw std::invalid_argument(std::string(operation) + ": dstArea is empty");
  }
}

enum class Operation { Open, Close };

BinaryImage openOrClose(const BinaryImage& src, const Brick& brick, const QRect& area, BWColor outside, Operation op) {
  const bool opening = op == Operation::Open;
  // Limit the first pass to pixels that can affect the requested output.
  QRect tmpArea
      = outside == (opening ? WHITE : BLACK) ? shrinkByBrick(src.rect(), brick) : extendByBrick(src.rect(), brick);
  if (!tmpArea.isEmpty()) {
    tmpArea = extendByBrick(area, brick).intersected(tmpArea);
  }
  if (tmpArea.isEmpty()) {
    return BinaryImage(area.size(), outside);
  }

  const QRect local = area.translated(-tmpArea.topLeft());
  if (opening) {
    const BinaryImage tmp = erodeBrick(src, brick, tmpArea, outside);
    return dilateBrick(tmp, brick.flipped(), local, outside);
  }
  const BinaryImage tmp = dilateBrick(src, brick, tmpArea, outside);
  return erodeBrick(tmp, brick.flipped(), local, outside);
}

template <typename First, typename Second>
GrayImage openOrCloseGray(const GrayImage& src, const Brick& brick, const QRect& area, uint8_t outside) {
  const QRect tmpArea = extendByBrick(area, brick);
  const GrayImage tmp = dilateOrErodeGray<First>(src, brick, tmpArea, outside);
  return dilateOrErodeGray<Second>(tmp, brick.flipped(), area.translated(-tmpArea.topLeft()), outside);
}

BinaryImage topHatSource(const BinaryImage& src, const QRect& area) {
  if (area == src.rect()) {
    return src;
  }
  BinaryImage dst(area.size());
  rasterOp<RopSrc>(dst, dst.rect(), src, area.topLeft());
  return dst;
}
}  // anonymous namespace

BinaryImage dilateBrick(const BinaryImage& src,
                        const Brick& brick,
                        const QRect& dstArea,
                        const BWColor srcSurroundings) {
  validate("dilateBrick", src, brick, dstArea);
  BinaryImage dst(dstArea.size());
  dilateOrErodeBrick<RopOr<RopSrc, RopDst>>(dst, src, brick, dstArea, srcSurroundings, BLACK);
  return dst;
}

GrayImage dilateGray(const GrayImage& src,
                     const Brick& brick,
                     const QRect& dstArea,
                     const unsigned char srcSurroundings) {
  validate("dilateGray", src, brick, dstArea);
  return dilateOrErodeGray<Darker>(src, brick, dstArea, srcSurroundings);
}

BinaryImage dilateBrick(const BinaryImage& src, const Brick& brick, const BWColor srcSurroundings) {
  return dilateBrick(src, brick, src.rect(), srcSurroundings);
}

GrayImage dilateGray(const GrayImage& src, const Brick& brick, const unsigned char srcSurroundings) {
  return dilateGray(src, brick, src.rect(), srcSurroundings);
}

BinaryImage erodeBrick(const BinaryImage& src,
                       const Brick& brick,
                       const QRect& dstArea,
                       const BWColor srcSurroundings) {
  validate("erodeBrick", src, brick, dstArea);
  BinaryImage dst(dstArea.size());
  dilateOrErodeBrick<RopAnd<RopSrc, RopDst>>(dst, src, brick, dstArea, srcSurroundings, WHITE);
  return dst;
}

GrayImage erodeGray(const GrayImage& src,
                    const Brick& brick,
                    const QRect& dstArea,
                    const unsigned char srcSurroundings) {
  validate("erodeGray", src, brick, dstArea);
  return dilateOrErodeGray<Lighter>(src, brick, dstArea, srcSurroundings);
}

BinaryImage erodeBrick(const BinaryImage& src, const Brick& brick, const BWColor srcSurroundings) {
  return erodeBrick(src, brick, src.rect(), srcSurroundings);
}

GrayImage erodeGray(const GrayImage& src, const Brick& brick, const unsigned char srcSurroundings) {
  return erodeGray(src, brick, src.rect(), srcSurroundings);
}

BinaryImage openBrick(const BinaryImage& src, const QSize& brick, const QRect& dstArea, const BWColor srcSurroundings) {
  validate("openBrick", src, brick, dstArea);
  return openOrClose(src, brick, dstArea, srcSurroundings, Operation::Open);
}  // openBrick

BinaryImage openBrick(const BinaryImage& src, const QSize& brick, const BWColor srcSurroundings) {
  return openBrick(src, brick, src.rect(), srcSurroundings);
}

GrayImage openGray(const GrayImage& src,
                   const QSize& brick,
                   const QRect& dstArea,
                   const unsigned char srcSurroundings) {
  validate("openGray", src, brick, dstArea);
  return openOrCloseGray<Lighter, Darker>(src, brick, dstArea, srcSurroundings);
}

GrayImage openGray(const GrayImage& src, const QSize& brick, const unsigned char srcSurroundings) {
  return openGray(src, brick, src.rect(), srcSurroundings);
}

BinaryImage closeBrick(const BinaryImage& src,
                       const QSize& brick,
                       const QRect& dstArea,
                       const BWColor srcSurroundings) {
  validate("closeBrick", src, brick, dstArea);
  return openOrClose(src, brick, dstArea, srcSurroundings, Operation::Close);
}  // closeBrick

BinaryImage closeBrick(const BinaryImage& src, const QSize& brick, const BWColor srcSurroundings) {
  return closeBrick(src, brick, src.rect(), srcSurroundings);
}

GrayImage closeGray(const GrayImage& src,
                    const QSize& brick,
                    const QRect& dstArea,
                    const unsigned char srcSurroundings) {
  validate("closeGray", src, brick, dstArea);
  return openOrCloseGray<Darker, Lighter>(src, brick, dstArea, srcSurroundings);
}

GrayImage closeGray(const GrayImage& src, const QSize& brick, const unsigned char srcSurroundings) {
  return closeGray(src, brick, src.rect(), srcSurroundings);
}

BinaryImage hitMissMatch(const BinaryImage& src,
                         const BWColor srcSurroundings,
                         const std::vector<QPoint>& hits,
                         const std::vector<QPoint>& misses) {
  if (src.isNull()) {
    return BinaryImage();
  }

  const QRect rect(src.rect());  // same as dst.rect()
  BinaryImage dst(src.size());

  bool first = true;

  for (const QPoint& hit : hits) {
    QRect srcRect(rect);
    QRect dstRect(rect.translated(-hit));
    adjustToFit(rect, dstRect, srcRect);

    if (first) {
      first = false;
      rasterOp<RopSrc>(dst, dstRect, src, srcRect.topLeft());
      if (srcSurroundings == BLACK) {
        dst.fillExcept(dstRect, BLACK);
      }
    } else {
      rasterOp<RopAnd<RopSrc, RopDst>>(dst, dstRect, src, srcRect.topLeft());
    }

    if (srcSurroundings == WHITE) {
      // No hits on white surroundings.
      dst.fillExcept(dstRect, WHITE);
    }
  }

  for (const QPoint& miss : misses) {
    QRect srcRect(rect);
    QRect dstRect(rect.translated(-miss));
    adjustToFit(rect, dstRect, srcRect);

    if (first) {
      first = false;
      rasterOp<RopNot<RopSrc>>(dst, dstRect, src, srcRect.topLeft());
      if (srcSurroundings == WHITE) {
        dst.fillExcept(dstRect, BLACK);
      }
    } else {
      rasterOp<RopAnd<RopNot<RopSrc>, RopDst>>(dst, dstRect, src, srcRect.topLeft());
    }

    if (srcSurroundings == BLACK) {
      // No misses on black surroundings.
      dst.fillExcept(dstRect, WHITE);
    }
  }

  if (first) {
    dst.fill(WHITE);  // No matches.
  }
  return dst;
}  // hitMissMatch

BinaryImage hitMissMatch(const BinaryImage& src,
                         const BWColor srcSurroundings,
                         const char* const pattern,
                         const int patternWidth,
                         const int patternHeight,
                         const QPoint& patternOrigin) {
  if ((pattern == nullptr) || (patternWidth <= 0) || (patternHeight <= 0)) {
    throw std::invalid_argument("hitMissMatch: invalid pattern");
  }

  std::vector<QPoint> hits;
  std::vector<QPoint> misses;

  const char* p = pattern;
  for (int y = 0; y < patternHeight; ++y) {
    for (int x = 0; x < patternWidth; ++x, ++p) {
      switch (*p) {
        case 'X':
          hits.push_back(QPoint(x, y) - patternOrigin);
          break;
        case ' ':
          misses.push_back(QPoint(x, y) - patternOrigin);
          break;
        case '?':
          break;
        default:
          throw std::invalid_argument("hitMissMatch: invalid character in pattern");
      }
    }
  }
  return hitMissMatch(src, srcSurroundings, hits, misses);
}

BinaryImage hitMissReplace(const BinaryImage& src,
                           const BWColor srcSurroundings,
                           const char* const pattern,
                           const int patternWidth,
                           const int patternHeight) {
  BinaryImage dst(src);

  hitMissReplaceInPlace(dst, srcSurroundings, pattern, patternWidth, patternHeight);
  return dst;
}

void hitMissReplaceInPlace(BinaryImage& img,
                           const BWColor srcSurroundings,
                           const char* const pattern,
                           const int patternWidth,
                           const int patternHeight) {
  if ((pattern == nullptr) || (patternWidth <= 0) || (patternHeight <= 0)) {
    throw std::invalid_argument("hitMissReplace: invalid pattern");
  }

  // It's better to have the origin at one of the replacement positions.
  // Otherwise we may miss a partially outside-of-image match because
  // the origin point was outside of the image as well.
  const size_t patternLen = static_cast<size_t>(patternWidth) * static_cast<size_t>(patternHeight);
  const auto* const minusPos = static_cast<const char*>(memchr(pattern, '-', patternLen));
  const auto* const plusPos = static_cast<const char*>(memchr(pattern, '+', patternLen));
  const char* originPos;
  if (minusPos && plusPos) {
    originPos = std::min(minusPos, plusPos);
  } else if (minusPos) {
    originPos = minusPos;
  } else if (plusPos) {
    originPos = plusPos;
  } else {
    // No replacements requested - nothing to do.
    return;
  }

  const QPoint origin(static_cast<int>((originPos - pattern) % patternWidth),
                      static_cast<int>((originPos - pattern) / patternWidth));

  std::vector<QPoint> hits;
  std::vector<QPoint> misses;
  std::vector<QPoint> whiteToBlack;
  std::vector<QPoint> blackToWhite;

  const char* p = pattern;
  for (int y = 0; y < patternHeight; ++y) {
    for (int x = 0; x < patternWidth; ++x, ++p) {
      switch (*p) {
        case '-':
          blackToWhite.push_back(QPoint(x, y) - origin);
          // fall through
        case 'X':
          hits.push_back(QPoint(x, y) - origin);
          break;
        case '+':
          whiteToBlack.push_back(QPoint(x, y) - origin);
          // fall through
        case ' ':
          misses.push_back(QPoint(x, y) - origin);
          break;
        case '?':
          break;
        default:
          throw std::invalid_argument("hitMissReplace: invalid character in pattern");
      }
    }
  }

  const BinaryImage matches(hitMissMatch(img, srcSurroundings, hits, misses));
  const QRect rect(img.rect());

  for (const QPoint& offset : whiteToBlack) {
    QRect srcRect(rect);
    QRect dstRect(rect.translated(offset));
    adjustToFit(rect, dstRect, srcRect);

    rasterOp<RopOr<RopSrc, RopDst>>(img, dstRect, matches, srcRect.topLeft());
  }

  for (const QPoint& offset : blackToWhite) {
    QRect srcRect(rect);
    QRect dstRect(rect.translated(offset));
    adjustToFit(rect, dstRect, srcRect);

    rasterOp<RopSubtract<RopDst, RopSrc>>(img, dstRect, matches, srcRect.topLeft());
  }
}

BinaryImage whiteTopHatTransform(const BinaryImage& src,
                                 const QSize& brick,
                                 const QRect& dstArea,
                                 BWColor srcSurroundings) {
  validate("whiteTopHatTransform", src, brick, dstArea);
  BinaryImage dst = topHatSource(src, dstArea);
  rasterOp<RopSubtract<RopDst, RopSrc>>(dst, openBrick(src, brick, dstArea, srcSurroundings));
  return dst;
}

BinaryImage whiteTopHatTransform(const BinaryImage& src, const QSize& brick, BWColor srcSurroundings) {
  return whiteTopHatTransform(src, brick, src.rect(), srcSurroundings);
}

BinaryImage blackTopHatTransform(const BinaryImage& src,
                                 const QSize& brick,
                                 const QRect& dstArea,
                                 BWColor srcSurroundings) {
  validate("blackTopHatTransform", src, brick, dstArea);
  BinaryImage dst = topHatSource(src, dstArea);
  rasterOp<RopSubtract<RopSrc, RopDst>>(dst, closeBrick(src, brick, dstArea, srcSurroundings));
  return dst;
}

BinaryImage blackTopHatTransform(const BinaryImage& src, const QSize& brick, BWColor srcSurroundings) {
  return blackTopHatTransform(src, brick, src.rect(), srcSurroundings);
}
}  // namespace imageproc
