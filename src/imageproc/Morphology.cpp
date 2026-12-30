// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Morphology.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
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

struct HitMissTerm {
  int dy;
  int wordShift;        // floor(dx / 32)
  int bitShift;         // dx - 32 * wordShift, always in [0, 31]
  uint32_t invertMask;  // 0 for hit (black = 1), ~0 for miss (white = 0)
  bool isHit;
};

struct HitMissOffsetShift {
  int dy;
  int wordShift;  // floor(dx / 32)
  int bitShift;   // dx - 32 * wordShift, always in [0, 31]
};

inline void decomposeShift32(const int dx, int& wordShift, int& bitShift) {
  // Compute floor division by 32 via unsigned masking so exact negative multiples (e.g. -32)
  // never trigger a wrong quotient adjustment under MSVC 19.51.
  const int64_t x = static_cast<int64_t>(dx);
  bitShift = static_cast<int>(static_cast<uint64_t>(x) & uint64_t(31));
  wordShift = static_cast<int>((x - bitShift) / 32);
}

inline uint32_t lastWordValidMask(const int width) {
  const int rem = width & 31;
  return (rem == 0) ? ~uint32_t(0) : (~uint32_t(0) << (32 - rem));
}

inline uint32_t readWordSafe(const uint32_t* const line,
                             const int64_t wordIdx,
                             const int numWords,
                             const uint32_t lastWordMask,
                             const uint32_t fillWord) {
  if ((wordIdx < 0) || (wordIdx >= numWords)) {
    return fillWord;
  }
  if (wordIdx == numWords - 1) {
    return (line[wordIdx] & lastWordMask) | (fillWord & ~lastWordMask);
  }
  return line[wordIdx];
}

struct HitMissShiftedInterior {
  ptrdiff_t offset;
  int lshift;
  int rshift;
};

struct HitMissCompiledInterior {
  std::vector<ptrdiff_t> alignedHits;
  std::vector<ptrdiff_t> alignedMisses;
  std::vector<HitMissShiftedInterior> shiftedHits;
  std::vector<HitMissShiftedInterior> shiftedMisses;
};

struct HitMissPlan {
  std::vector<HitMissTerm> terms;
  uint32_t fillWord = 0;
  bool surroundingsHit = false;  // true iff srcSurroundings == BLACK
  int64_t minDy = 0;
  int64_t maxDy = 0;
  int64_t minWordOffset = 0;
  int64_t maxWordOffset = 0;
  bool hasTerms = false;

  void init(const BWColor srcSurroundings, const std::vector<QPoint>& hits, const std::vector<QPoint>& misses) {
    surroundingsHit = (srcSurroundings == BLACK);
    fillWord = surroundingsHit ? ~uint32_t(0) : uint32_t(0);
    if (hits.empty() && misses.empty()) {
      hasTerms = false;
      return;
    }
    hasTerms = true;
    std::vector<HitMissTerm> hitTerms;
    std::vector<HitMissTerm> missTerms;
    hitTerms.reserve(hits.size());
    missTerms.reserve(misses.size());

    minDy = std::numeric_limits<int64_t>::max();
    maxDy = std::numeric_limits<int64_t>::min();
    minWordOffset = std::numeric_limits<int64_t>::max();
    maxWordOffset = std::numeric_limits<int64_t>::min();

    const auto addTerm = [&](const QPoint& pt, const bool isHit) {
      int wordShift = 0;
      int bitShift = 0;
      decomposeShift32(pt.x(), wordShift, bitShift);
      HitMissTerm term{pt.y(), wordShift, bitShift, isHit ? uint32_t(0) : ~uint32_t(0), isHit};
      minDy = std::min<int64_t>(minDy, term.dy);
      maxDy = std::max<int64_t>(maxDy, term.dy);
      minWordOffset = std::min<int64_t>(minWordOffset, term.wordShift);
      maxWordOffset = std::max<int64_t>(maxWordOffset, static_cast<int64_t>(term.wordShift) + (bitShift > 0 ? 1 : 0));
      if (isHit) {
        hitTerms.push_back(term);
      } else {
        missTerms.push_back(term);
      }
    };

    for (const QPoint& pt : hits) {
      addTerm(pt, true);
    }
    for (const QPoint& pt : misses) {
      addTerm(pt, false);
    }

    // Prefer word-aligned terms close to the origin first, and alternate hit/miss so
    // solid white words exit on term 0 and solid black words exit on term 1.
    const auto termLess = [](const HitMissTerm& a, const HitMissTerm& b) {
      const bool aAligned = (a.bitShift == 0);
      const bool bAligned = (b.bitShift == 0);
      if (aAligned != bAligned) {
        return aAligned;
      }
      const int64_t aDy = std::llabs(static_cast<int64_t>(a.dy));
      const int64_t bDy = std::llabs(static_cast<int64_t>(b.dy));
      if (aDy != bDy) {
        return aDy < bDy;
      }
      const int64_t aWx = std::llabs(static_cast<int64_t>(a.wordShift));
      const int64_t bWx = std::llabs(static_cast<int64_t>(b.wordShift));
      if (aWx != bWx) {
        return aWx < bWx;
      }
      return a.bitShift < b.bitShift;
    };
    std::sort(hitTerms.begin(), hitTerms.end(), termLess);
    std::sort(missTerms.begin(), missTerms.end(), termLess);

    terms.reserve(hitTerms.size() + missTerms.size());
    size_t hi = 0;
    size_t mi = 0;
    while ((hi < hitTerms.size()) || (mi < missTerms.size())) {
      if (hi < hitTerms.size()) {
        terms.push_back(hitTerms[hi++]);
      }
      if (mi < missTerms.size()) {
        terms.push_back(missTerms[mi++]);
      }
    }
  }

  HitMissCompiledInterior compileInterior(const int srcWpl) const {
    HitMissCompiledInterior out;
    for (const HitMissTerm& t : terms) {
      const ptrdiff_t offset = static_cast<ptrdiff_t>(t.dy) * srcWpl + t.wordShift;
      if (t.bitShift == 0) {
        if (t.isHit) {
          out.alignedHits.push_back(offset);
        } else {
          out.alignedMisses.push_back(offset);
        }
      } else {
        const HitMissShiftedInterior st{offset, t.bitShift, 32 - t.bitShift};
        if (t.isHit) {
          out.shiftedHits.push_back(st);
        } else {
          out.shiftedMisses.push_back(st);
        }
      }
    }
    return out;
  }

  bool isRowAlwaysEmpty(const int y, const int height) const {
    for (const HitMissTerm& term : terms) {
      const int64_t sy = static_cast<int64_t>(y) + term.dy;
      if (((sy < 0) || (sy >= height)) && (term.isHit != surroundingsHit)) {
        return true;
      }
    }
    return false;
  }
};

inline uint32_t evalHitMissWordInterior(const uint32_t* const p, const HitMissCompiledInterior& c) {
  uint32_t match = ~uint32_t(0);
  const ptrdiff_t* const ah = c.alignedHits.data();
  const size_t ahCount = c.alignedHits.size();
  const ptrdiff_t* const am = c.alignedMisses.data();
  const size_t amCount = c.alignedMisses.size();

  if ((ahCount > 0) && (amCount > 0)) {
    match = p[ah[0]] & ~p[am[0]];
    if (match == 0) {
      return 0;
    }
    for (size_t i = 1; i < ahCount; ++i) {
      match &= p[ah[i]];
    }
    for (size_t i = 1; i < amCount; ++i) {
      match &= ~p[am[i]];
    }
    if (match == 0) {
      return 0;
    }
  } else {
    for (size_t i = 0; i < ahCount; ++i) {
      match &= p[ah[i]];
    }
    for (size_t i = 0; i < amCount; ++i) {
      match &= ~p[am[i]];
    }
    if (match == 0) {
      return 0;
    }
  }

  const HitMissShiftedInterior* const sh = c.shiftedHits.data();
  const size_t shCount = c.shiftedHits.size();
  for (size_t i = 0; i < shCount; ++i) {
    const HitMissShiftedInterior& t = sh[i];
    match &= (p[t.offset] << t.lshift) | (p[t.offset + 1] >> t.rshift);
    if (match == 0) {
      return 0;
    }
  }

  const HitMissShiftedInterior* const sm = c.shiftedMisses.data();
  const size_t smCount = c.shiftedMisses.size();
  for (size_t i = 0; i < smCount; ++i) {
    const HitMissShiftedInterior& t = sm[i];
    match &= ~((p[t.offset] << t.lshift) | (p[t.offset + 1] >> t.rshift));
    if (match == 0) {
      return 0;
    }
  }

  return match;
}

template <typename RowGetter>
inline uint32_t evalHitMissWordSafe(const RowGetter& getRow,
                                    const int height,
                                    const int numWords,
                                    const uint32_t lastWordMask,
                                    const HitMissPlan& plan,
                                    const int y,
                                    const int w,
                                    const uint32_t initialMask) {
  uint32_t match = initialMask;
  if (match == 0) {
    return 0;
  }
  for (const HitMissTerm& t : plan.terms) {
    const int64_t sy = static_cast<int64_t>(y) + t.dy;
    uint32_t word;
    if ((sy < 0) || (sy >= height)) {
      word = plan.fillWord;
    } else {
      const uint32_t* const line = getRow(sy);
      const int64_t sw = static_cast<int64_t>(w) + t.wordShift;
      const uint32_t w0 = readWordSafe(line, sw, numWords, lastWordMask, plan.fillWord);
      if (t.bitShift == 0) {
        word = w0;
      } else {
        const uint32_t w1 = readWordSafe(line, sw + 1, numWords, lastWordMask, plan.fillWord);
        word = (w0 << t.bitShift) | (w1 >> (32 - t.bitShift));
      }
    }
    match &= (word ^ t.invertMask);
    if (match == 0) {
      return 0;
    }
  }
  return match;
}

inline void scatterMatchWord(uint32_t* const dstRow,
                             const int numWords,
                             const int w,
                             const uint32_t match,
                             const HitMissOffsetShift& rep) {
  const int64_t dw = static_cast<int64_t>(w) + rep.wordShift;
  if (rep.bitShift == 0) {
    if ((dw >= 0) && (dw < numWords)) {
      dstRow[dw] |= match;
    }
  } else {
    if ((dw >= 0) && (dw < numWords)) {
      dstRow[dw] |= (match >> rep.bitShift);
    }
    const int64_t dw1 = dw + 1;
    if ((dw1 >= 0) && (dw1 < numWords)) {
      dstRow[dw1] |= (match << (32 - rep.bitShift));
    }
  }
}

struct HitMissRowContext {
  const uint32_t* srcData;
  int srcWpl;
  int height;
  int numWords;
  uint32_t lastWordMask;
  int safeBeginWord;
  int safeEndWord;
  const HitMissPlan* plan;
  const HitMissCompiledInterior* interior;
};

template <bool CheckLastWord, typename RowGetter, typename EmitWord>
inline void evalHitMissSafeWordRange(const HitMissRowContext& ctx,
                                     const RowGetter& getSrcRow,
                                     const int y,
                                     const int wBegin,
                                     const int wEnd,
                                     const EmitWord& emitWord) {
  for (int w = wBegin; w < wEnd; ++w) {
    uint32_t validMask = ~uint32_t(0);
    if constexpr (CheckLastWord) {
      if (w == ctx.numWords - 1) {
        validMask = ctx.lastWordMask;
      }
    }
    emitWord(w, evalHitMissWordSafe(getSrcRow, ctx.height, ctx.numWords, ctx.lastWordMask, *ctx.plan, y, w, validMask));
  }
}

template <typename RowGetter, typename EmitWord>
inline void evalHitMissRowWords(const HitMissRowContext& ctx,
                                const RowGetter& getSrcRow,
                                const int y,
                                const bool interiorY,
                                const EmitWord& emitWord) {
  if (!interiorY || (ctx.safeBeginWord >= ctx.safeEndWord)) {
    evalHitMissSafeWordRange<true>(ctx, getSrcRow, y, 0, ctx.numWords, emitWord);
    return;
  }

  evalHitMissSafeWordRange<false>(ctx, getSrcRow, y, 0, ctx.safeBeginWord, emitWord);

  const uint32_t* const srcLine = ctx.srcData + static_cast<ptrdiff_t>(y) * ctx.srcWpl;
  for (int w = ctx.safeBeginWord; w < ctx.safeEndWord; ++w) {
    emitWord(w, evalHitMissWordInterior(srcLine + w, *ctx.interior));
  }

  evalHitMissSafeWordRange<true>(ctx, getSrcRow, y, ctx.safeEndWord, ctx.numWords, emitWord);
}

BinaryImage hitMissMatch(const BinaryImage& src,
                         const BWColor srcSurroundings,
                         const std::vector<QPoint>& hits,
                         const std::vector<QPoint>& misses) {
  if (src.isNull()) {
    return BinaryImage();
  }

  const int width = src.width();
  const int height = src.height();
  const int srcWpl = src.wordsPerLine();
  const int numWords = (width + 31) / 32;
  const uint32_t lastWordMask = lastWordValidMask(width);

  BinaryImage dst(src.size());
  HitMissPlan plan;
  plan.init(srcSurroundings, hits, misses);
  if (!plan.hasTerms) {
    dst.fill(WHITE);  // No matches.
    return dst;
  }

  const uint32_t* const srcData = src.data();
  uint32_t* const dstData = dst.data();
  const int dstWpl = dst.wordsPerLine();
  const HitMissCompiledInterior interior = plan.compileInterior(srcWpl);
  const auto getSrcRow = [&](const int64_t sy) { return srcData + static_cast<ptrdiff_t>(sy) * srcWpl; };

  const int64_t safeBeginY = std::clamp<int64_t>(-plan.minDy, 0, height);
  const int64_t safeEndY = std::clamp<int64_t>(static_cast<int64_t>(height) - plan.maxDy, 0, height);
  const int safeBeginWord = static_cast<int>(std::clamp<int64_t>(-plan.minWordOffset, 0, numWords));
  const int safeEndWord
      = static_cast<int>(std::clamp<int64_t>(static_cast<int64_t>(numWords) - 1 - plan.maxWordOffset, 0, numWords - 1));
  const HitMissRowContext rowCtx{
      srcData, srcWpl, height, numWords, lastWordMask, safeBeginWord, safeEndWord, &plan, &interior,
  };

  // Keep tiny images serial to avoid thread-creation overhead.
  parallelFor(
      height,
      [&](const int yBegin, const int yEnd) {
        for (int y = yBegin; y < yEnd; ++y) {
          uint32_t* const dstLine = dstData + static_cast<ptrdiff_t>(y) * dstWpl;
          if (plan.isRowAlwaysEmpty(y, height)) {
            std::memset(dstLine, 0, static_cast<size_t>(numWords) * sizeof(uint32_t));
            continue;
          }

          const bool interiorY = (y >= safeBeginY) && (y < safeEndY);
          evalHitMissRowWords(rowCtx, getSrcRow, y, interiorY,
                              [dstLine](const int w, const uint32_t match) { dstLine[w] = match; });
        }
      },
      64);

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

  if (img.isNull()) {
    return;
  }

  const int width = img.width();
  const int height = img.height();
  const int imgWpl = img.wordsPerLine();
  const int numWords = (width + 31) / 32;
  const uint32_t lastWordMask = lastWordValidMask(width);

  HitMissPlan plan;
  plan.init(srcSurroundings, hits, misses);
  if (!plan.hasTerms) {
    return;
  }

  std::vector<HitMissOffsetShift> setOffsets;
  std::vector<HitMissOffsetShift> clearOffsets;
  setOffsets.reserve(whiteToBlack.size());
  clearOffsets.reserve(blackToWhite.size());
  int64_t minRepY = std::numeric_limits<int64_t>::max();
  int64_t maxRepY = std::numeric_limits<int64_t>::min();
  const auto addRep = [&](const QPoint& offset, std::vector<HitMissOffsetShift>& dst) {
    int wordShift = 0;
    int bitShift = 0;
    decomposeShift32(offset.x(), wordShift, bitShift);
    dst.push_back({offset.y(), wordShift, bitShift});
    minRepY = std::min<int64_t>(minRepY, offset.y());
    maxRepY = std::max<int64_t>(maxRepY, offset.y());
  };
  for (const QPoint& offset : whiteToBlack) {
    addRep(offset, setOffsets);
  }
  for (const QPoint& offset : blackToWhite) {
    addRep(offset, clearOffsets);
  }

  const int64_t lagY = std::min(plan.minDy, minRepY);
  const int64_t ringSize = maxRepY - lagY + 1;

  // For huge-offset patterns, keep the general match-then-apply path to bound temporary row buffers.
  constexpr int64_t kMaxRingRows = 32;
  if ((ringSize <= 0) || (ringSize > kMaxRingRows)) {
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
    return;
  }

  // Detach once before reading and writing through raw pointers.
  uint32_t* const imgData = img.data();
  const HitMissCompiledInterior interior = plan.compileInterior(imgWpl);

  const int safeBeginWord = static_cast<int>(std::clamp<int64_t>(-plan.minWordOffset, 0, numWords));
  const int safeEndWord
      = static_cast<int>(std::clamp<int64_t>(static_cast<int64_t>(numWords) - 1 - plan.maxWordOffset, 0, numWords - 1));

  // Single contiguous buffer for pending OR (set) and AND-NOT (clear) words across ringSize rows.
  const size_t planeWords = static_cast<size_t>(numWords);
  const size_t slotStride = 2 * planeWords;

  struct SliceHalo {
    int64_t dstBeginY = 0;
    int64_t dstEndY = 0;
    int64_t matchBeginY = 0;
    int64_t matchEndY = 0;
    int64_t topBeginY = 0;
    int64_t bottomBeginY = 0;
    std::vector<uint32_t> topHalo;
    std::vector<uint32_t> bottomHalo;
  };

  const int threads = ThreadBudget::threadsForCurrentTask();
  constexpr int kMinRowsPerSlice = 64;
  const int slices = std::clamp(std::min(threads, height / kMinRowsPerSlice), 1, 64);

  const auto runSlice = [&](const SliceHalo& slice) {
    const int64_t dstBeginY = slice.dstBeginY;
    const int64_t dstEndY = slice.dstEndY;
    const int64_t matchBeginY = slice.matchBeginY;
    const int64_t matchEndY = slice.matchEndY;
    if ((dstBeginY >= dstEndY) || (matchBeginY >= matchEndY)) {
      return;
    }

    const auto getSrcRow = [&](const int64_t sy) -> const uint32_t* {
      if (sy < dstBeginY) {
        return slice.topHalo.data() + static_cast<ptrdiff_t>(sy - slice.topBeginY) * numWords;
      }
      if (sy >= dstEndY) {
        return slice.bottomHalo.data() + static_cast<ptrdiff_t>(sy - slice.bottomBeginY) * numWords;
      }
      return imgData + static_cast<ptrdiff_t>(sy) * imgWpl;
    };

    const int64_t safeBeginY = std::clamp<int64_t>(dstBeginY - plan.minDy, matchBeginY, matchEndY);
    const int64_t safeEndY = std::clamp<int64_t>(dstEndY - plan.maxDy, matchBeginY, matchEndY);

    std::vector<uint32_t> ringStorage(static_cast<size_t>(ringSize) * slotStride, 0);
    std::vector<uint8_t> dirty(static_cast<size_t>(ringSize), 0);

    const auto flushRow = [&](const int64_t dstY) {
      const size_t slot = static_cast<size_t>((dstY - dstBeginY) % ringSize);
      if (!dirty[slot]) {
        return;
      }
      uint32_t* const setRow = ringStorage.data() + slot * slotStride;
      uint32_t* const clearRow = setRow + planeWords;
      uint32_t* const dstLine = imgData + static_cast<ptrdiff_t>(dstY) * imgWpl;
      for (int w = 0; w < numWords; ++w) {
        const uint32_t s = setRow[w];
        const uint32_t c = clearRow[w];
        if (s | c) {
          const uint32_t validMask = (w == numWords - 1) ? lastWordMask : ~uint32_t(0);
          const uint32_t oldWord = dstLine[w];
          // Apply whiteToBlack (OR) first and blackToWhite (AND NOT) second to preserve original precedence.
          const uint32_t newWord = ((oldWord | s) & ~c) & validMask;
          dstLine[w] = (oldWord & ~validMask) | newWord;
          setRow[w] = 0;
          clearRow[w] = 0;
        }
      }
      dirty[slot] = 0;
    };

    const auto recordMatch = [&](const int64_t y, const int w, const uint32_t match) {
      for (const HitMissOffsetShift& rep : setOffsets) {
        const int64_t dstY = y + rep.dy;
        if ((dstY >= dstBeginY) && (dstY < dstEndY)) {
          const size_t slot = static_cast<size_t>((dstY - dstBeginY) % ringSize);
          dirty[slot] = 1;
          scatterMatchWord(ringStorage.data() + slot * slotStride, numWords, w, match, rep);
        }
      }
      for (const HitMissOffsetShift& rep : clearOffsets) {
        const int64_t dstY = y + rep.dy;
        if ((dstY >= dstBeginY) && (dstY < dstEndY)) {
          const size_t slot = static_cast<size_t>((dstY - dstBeginY) % ringSize);
          dirty[slot] = 1;
          scatterMatchWord(ringStorage.data() + slot * slotStride + planeWords, numWords, w, match, rep);
        }
      }
    };

    const HitMissRowContext rowCtx{
        imgData, imgWpl, height, numWords, lastWordMask, safeBeginWord, safeEndWord, &plan, &interior,
    };

    int64_t nextFlushY = dstBeginY;
    for (int64_t y = matchBeginY; y < matchEndY; ++y) {
      const int yi = static_cast<int>(y);
      if (!plan.isRowAlwaysEmpty(yi, height)) {
        const bool interiorY = (y >= safeBeginY) && (y < safeEndY);
        evalHitMissRowWords(rowCtx, getSrcRow, yi, interiorY, [&](const int w, const uint32_t match) {
          if (match != 0) {
            recordMatch(y, w, match);
          }
        });
      }

      // Flush destination rows that can no longer be read or written by future match rows.
      const int64_t flushEnd = std::min<int64_t>(dstEndY - 1, y + lagY);
      while (nextFlushY <= flushEnd) {
        flushRow(nextFlushY++);
      }
    }
    while (nextFlushY < dstEndY) {
      flushRow(nextFlushY++);
    }
  };

  if (slices <= 1) {
    SliceHalo full;
    full.dstBeginY = 0;
    full.dstEndY = height;
    full.matchBeginY = 0;
    full.matchEndY = height;
    runSlice(full);
    return;
  }

  // Copy boundary halo rows once before workers start so every slice reads unmodified input
  // while writing exclusively to its own disjoint destination rows [dstBeginY, dstEndY).
  std::vector<SliceHalo> sliceHalos(static_cast<size_t>(slices));
  const auto bound = [&](const int s) { return static_cast<int64_t>(height) * s / slices; };
  for (int s = 0; s < slices; ++s) {
    SliceHalo& sh = sliceHalos[static_cast<size_t>(s)];
    sh.dstBeginY = bound(s);
    sh.dstEndY = bound(s + 1);
    sh.matchBeginY = std::clamp<int64_t>(sh.dstBeginY - maxRepY, 0, height);
    sh.matchEndY = std::clamp<int64_t>(sh.dstEndY - minRepY, 0, height);
    if (sh.matchBeginY >= sh.matchEndY) {
      continue;
    }
    const int64_t readBeginY = std::clamp<int64_t>(sh.matchBeginY + plan.minDy, 0, height);
    const int64_t readEndY = std::clamp<int64_t>(sh.matchEndY - 1 + plan.maxDy + 1, 0, height);

    const int64_t topEndY = std::min(readEndY, sh.dstBeginY);
    if (readBeginY < topEndY) {
      sh.topBeginY = readBeginY;
      const int64_t count = topEndY - readBeginY;
      sh.topHalo.resize(static_cast<size_t>(count) * planeWords);
      for (int64_t r = 0; r < count; ++r) {
        std::memcpy(sh.topHalo.data() + static_cast<size_t>(r) * planeWords,
                    imgData + static_cast<ptrdiff_t>(readBeginY + r) * imgWpl, planeWords * sizeof(uint32_t));
      }
    }

    const int64_t bottomBeginY = std::max(readBeginY, sh.dstEndY);
    if (bottomBeginY < readEndY) {
      sh.bottomBeginY = bottomBeginY;
      const int64_t count = readEndY - bottomBeginY;
      sh.bottomHalo.resize(static_cast<size_t>(count) * planeWords);
      for (int64_t r = 0; r < count; ++r) {
        std::memcpy(sh.bottomHalo.data() + static_cast<size_t>(r) * planeWords,
                    imgData + static_cast<ptrdiff_t>(bottomBeginY + r) * imgWpl, planeWords * sizeof(uint32_t));
      }
    }
  }

  parallelFor(
      slices,
      [&](const int sBegin, const int sEnd) {
        for (int s = sBegin; s < sEnd; ++s) {
          runSlice(sliceHalos[static_cast<size_t>(s)]);
        }
      },
      1);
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
