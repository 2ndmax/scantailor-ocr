// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_RASTEROP_H_
#define SCANTAILOR_IMAGEPROC_RASTEROP_H_

#include <QPoint>
#include <QRect>
#include <QSize>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include "BinaryImage.h"

namespace imageproc {
/**
 * \brief Perform pixel-wise logical operations on portions of images.
 *
 * \param dst The destination image. Changes will be written there.
 * \param dr The rectangle within the destination image to process.
 * \param src The source image. May be the same as the destination image.
 * \param sp The top-left corner of the rectangle within the source image
 *           to process. The rectangle itself is assumed to be the same
 *           as the destination rectangle.
 *
 * The template argument is the operation to perform. This is generally
 * a combination of several Rop* class templates, such as RopXor\<RopSrc, RopDst\>.
 */
template <typename Rop>
void rasterOp(BinaryImage& dst, const QRect& dr, const BinaryImage& src, const QPoint& sp);

/**
 * \brief Perform pixel-wise logical operations on whole images.
 *
 * \param dst The destination image. Changes will be written there.
 * \param src The source image. May be the same as the destination image,
 *        otherwise it must have the same dimensions.
 *
 * The template argument is the operation to perform. This is generally
 * a combination of several Rop* class templates, such as RopXor\<RopSrc, RopDst\>.
 */
template <typename Rop>
void rasterOp(BinaryImage& dst, const BinaryImage& src);

/**
 * \brief Raster operation that takes source pixels as they are.
 * \see rasterOp()
 */
class RopSrc {
 public:
  static uint32_t transform(uint32_t src, uint32_t /*dst*/) { return src; }
};


/**
 * \brief Raster operation that takes destination pixels as they are.
 * \see rasterOp()
 */
class RopDst {
 public:
  static uint32_t transform(uint32_t /*src*/, uint32_t dst) { return dst; }
};


/**
 * \brief Raster operation that performs a logical NOT operation.
 * \see rasterOp()
 */
template <typename Arg>
class RopNot {
 public:
  static uint32_t transform(uint32_t src, uint32_t dst) { return ~Arg::transform(src, dst); }
};


/**
 * \brief Raster operation that performs a logical AND operation.
 * \see rasterOp()
 */
template <typename Arg1, typename Arg2>
class RopAnd {
 public:
  static uint32_t transform(uint32_t src, uint32_t dst) {
    return Arg1::transform(src, dst) & Arg2::transform(src, dst);
  }
};


/**
 * \brief Raster operation that performs a logical OR operation.
 * \see rasterOp()
 */
template <typename Arg1, typename Arg2>
class RopOr {
 public:
  static uint32_t transform(uint32_t src, uint32_t dst) {
    return Arg1::transform(src, dst) | Arg2::transform(src, dst);
  }
};


/**
 * \brief Raster operation that performs a logical XOR operation.
 * \see rasterOp()
 */
template <typename Arg1, typename Arg2>
class RopXor {
 public:
  static uint32_t transform(uint32_t src, uint32_t dst) {
    return Arg1::transform(src, dst) ^ Arg2::transform(src, dst);
  }
};


/**
 * \brief Raster operation that subtracts black pixels of Arg2 from Arg1.
 * \see rasterOp()
 */
template <typename Arg1, typename Arg2>
class RopSubtract {
 public:
  static uint32_t transform(uint32_t src, uint32_t dst) {
    uint32_t lhs = Arg1::transform(src, dst);
    uint32_t rhs = Arg2::transform(src, dst);
    return lhs & (lhs ^ rhs);
  }
};

namespace detail {
template <typename SrcPtr>
inline uint32_t assembleSrcWord(SrcPtr srcLine,
                                const int srcWordIdx,
                                const int srcWord1Shift,
                                const int srcWord2Shift,
                                const uint32_t canWord1,
                                const uint32_t canWord2) {
  uint32_t srcWord = 0;
  if (canWord1) {
    srcWord |= srcLine[srcWordIdx] << srcWord1Shift;
  }
  if (canWord2) {
    srcWord |= srcLine[srcWordIdx + 1] >> srcWord2Shift;
  }
  return srcWord;
}

template <typename Rop, typename DstPtr, typename SrcPtr>
void rasterOpAligned(DstPtr dstSpan,
                     SrcPtr srcSpan,
                     const std::ptrdiff_t dstSpanDelta,
                     const std::ptrdiff_t srcSpanDelta,
                     const int height,
                     const int dx,
                     const int firstDstWord,
                     const int lastDstWord,
                     const uint32_t firstDstMask,
                     const uint32_t lastDstMask) {
  assert(height > 0);
  if (firstDstWord == lastDstWord) {
    assert(firstDstWord == 0);
    const uint32_t mask = firstDstMask & lastDstMask;

    for (int i = height;;) {
      const uint32_t srcWord = srcSpan[0];
      const uint32_t dstWord = dstSpan[0];
      const uint32_t newDstWord = Rop::transform(srcWord, dstWord);
      dstSpan[0] = (dstWord & ~mask) | (newDstWord & mask);
      if (--i == 0) {
        break;
      }
      srcSpan += srcSpanDelta;
      dstSpan += dstSpanDelta;
    }
    return;
  }

  for (int i = height;;) {
    int widx = firstDstWord;
    // Handle the first (possibly incomplete) dst word in the line.
    uint32_t srcWord = srcSpan[widx];
    uint32_t dstWord = dstSpan[widx];
    uint32_t newDstWord = Rop::transform(srcWord, dstWord);
    dstSpan[widx] = (dstWord & ~firstDstMask) | (newDstWord & firstDstMask);

    while ((widx += dx) != lastDstWord) {
      srcWord = srcSpan[widx];
      dstWord = dstSpan[widx];
      dstSpan[widx] = Rop::transform(srcWord, dstWord);
    }

    // Handle the last (possibly incomplete) dst word in the line.
    srcWord = srcSpan[widx];
    dstWord = dstSpan[widx];
    newDstWord = Rop::transform(srcWord, dstWord);
    dstSpan[widx] = (dstWord & ~lastDstMask) | (newDstWord & lastDstMask);
    if (--i == 0) {
      break;
    }
    srcSpan += srcSpanDelta;
    dstSpan += dstSpanDelta;
  }
}

template <typename Rop, typename DstPtr, typename SrcPtr>
void rasterOpUnalignedSingleWord(DstPtr dstSpan,
                                 SrcPtr srcLine,
                                 const std::ptrdiff_t dstSpanDelta,
                                 const std::ptrdiff_t srcLineDelta,
                                 const int height,
                                 const int srcWordOffset,
                                 const int srcWord1Shift,
                                 const int srcWord2Shift,
                                 const uint32_t firstDstMask,
                                 const uint32_t lastDstMask) {
  assert(height > 0);
  const uint32_t mask = firstDstMask & lastDstMask;
  const uint32_t canWord1 = (~uint32_t(0) << srcWord1Shift) & mask;
  const uint32_t canWord2 = (~uint32_t(0) >> srcWord2Shift) & mask;

  for (int i = height;;) {
    const uint32_t srcWord = assembleSrcWord(srcLine, srcWordOffset, srcWord1Shift, srcWord2Shift, canWord1, canWord2);
    const uint32_t dstWord = dstSpan[0];
    const uint32_t newDstWord = Rop::transform(srcWord, dstWord);
    dstSpan[0] = (dstWord & ~mask) | (newDstWord & mask);
    if (--i == 0) {
      break;
    }
    srcLine += srcLineDelta;
    dstSpan += dstSpanDelta;
  }
}

template <typename Rop, typename DstPtr, typename SrcPtr>
void rasterOpUnalignedMultiWord(DstPtr dstSpan,
                                SrcPtr srcLine,
                                const std::ptrdiff_t dstSpanDelta,
                                const std::ptrdiff_t srcLineDelta,
                                const int height,
                                const int dx,
                                const int firstDstWord,
                                const int lastDstWord,
                                const int srcWordOffset,
                                const int srcWord1Shift,
                                const int srcWord2Shift,
                                const uint32_t firstDstMask,
                                const uint32_t lastDstMask) {
  assert(height > 0);
  const uint32_t canFirstWord1 = (~uint32_t(0) << srcWord1Shift) & firstDstMask;
  const uint32_t canFirstWord2 = (~uint32_t(0) >> srcWord2Shift) & firstDstMask;
  const uint32_t canLastWord1 = (~uint32_t(0) << srcWord1Shift) & lastDstMask;
  const uint32_t canLastWord2 = (~uint32_t(0) >> srcWord2Shift) & lastDstMask;

  for (int i = height;;) {
    int widx = firstDstWord;
    // Handle the first (possibly incomplete) dst word in the line.
    uint32_t srcWord
        = assembleSrcWord(srcLine, srcWordOffset + widx, srcWord1Shift, srcWord2Shift, canFirstWord1, canFirstWord2);
    uint32_t dstWord = dstSpan[widx];
    uint32_t newDstWord = Rop::transform(srcWord, dstWord);
    newDstWord = (dstWord & ~firstDstMask) | (newDstWord & firstDstMask);

    while ((widx += dx) != lastDstWord) {
      const int srcWordIdx = srcWordOffset + widx;
      const uint32_t srcWord1 = srcLine[srcWordIdx];
      const uint32_t srcWord2 = srcLine[srcWordIdx + 1];

      dstWord = dstSpan[widx];
      dstSpan[widx - dx] = newDstWord;

      newDstWord = Rop::transform((srcWord1 << srcWord1Shift) | (srcWord2 >> srcWord2Shift), dstWord);
    }

    // Handle the last (possibly incomplete) dst word in the line.
    srcWord = assembleSrcWord(srcLine, srcWordOffset + widx, srcWord1Shift, srcWord2Shift, canLastWord1, canLastWord2);

    dstWord = dstSpan[widx];
    dstSpan[widx - dx] = newDstWord;

    newDstWord = Rop::transform(srcWord, dstWord);
    newDstWord = (dstWord & ~lastDstMask) | (newDstWord & lastDstMask);
    dstSpan[widx] = newDstWord;
    if (--i == 0) {
      break;
    }
    srcLine += srcLineDelta;
    dstSpan += dstSpanDelta;
  }
}

template <typename Rop, typename DstPtr, typename SrcPtr>
void rasterOpBuffersInDirection(DstPtr dstData,
                                const int dstWordsPerLine,
                                const QRect& dr,
                                SrcPtr srcData,
                                const int srcWordsPerLine,
                                const QPoint& sp,
                                const int dy,
                                const int dx) {
  const int srcStartBit = sp.x() % 32;
  const int dstStartBit = dr.x() % 32;
  const int rightmostDstBit = dr.right();  // == dr.x() + dr.width() - 1;
  const int rightmostDstWord = rightmostDstBit / 32 - dr.x() / 32;
  const uint32_t leftmostDstMask = ~uint32_t(0) >> dstStartBit;
  const uint32_t rightmostDstMask = ~uint32_t(0) << (31 - rightmostDstBit % 32);

  int firstDstWord;
  int lastDstWord;
  uint32_t firstDstMask;
  uint32_t lastDstMask;
  if (dx == 1) {
    firstDstWord = 0;
    lastDstWord = rightmostDstWord;
    firstDstMask = leftmostDstMask;
    lastDstMask = rightmostDstMask;
  } else {
    assert(dx == -1);
    firstDstWord = rightmostDstWord;
    lastDstWord = 0;
    firstDstMask = rightmostDstMask;
    lastDstMask = leftmostDstMask;
  }

  const std::ptrdiff_t srcWpl = srcWordsPerLine;
  const std::ptrdiff_t dstWpl = dstWordsPerLine;
  assert((dy == 1) || (dy == -1));
  assert(dr.bottom() == dr.y() + dr.height() - 1);
  const std::ptrdiff_t srcLineDelta = (dy == 1) ? srcWpl : -srcWpl;
  const std::ptrdiff_t dstLineDelta = (dy == 1) ? dstWpl : -dstWpl;
  const std::ptrdiff_t firstDstRow = (dy == 1) ? dr.y() : dr.bottom();
  const std::ptrdiff_t firstSrcRow = (dy == 1) ? sp.y() : (sp.y() + dr.height() - 1);
  const int dstXWord = dr.x() / 32;
  const int srcXWord = sp.x() / 32;
  DstPtr dstSpan = dstData + firstDstRow * dstWpl + dstXWord;
  SrcPtr srcLine = srcData + firstSrcRow * srcWpl;

  if (srcStartBit == dstStartBit) {
    // Here we have a simple case of dst_x % 32 == src_x % 32.
    // Note that the rest of the code doesn't work with such
    // a case because of hardcoded srcWordIdx + 1.
    rasterOpAligned<Rop>(dstSpan, srcLine + srcXWord, dstLineDelta, srcLineDelta, dr.height(), dx, firstDstWord,
                         lastDstWord, firstDstMask, lastDstMask);
    return;
  }

  int srcWord1Shift;
  int srcWord2Shift;
  int srcWordOffset = srcXWord;
  if (srcStartBit > dstStartBit) {
    srcWord1Shift = srcStartBit - dstStartBit;
    srcWord2Shift = 32 - srcWord1Shift;
  } else {
    srcWord2Shift = dstStartBit - srcStartBit;
    srcWord1Shift = 32 - srcWord2Shift;
    // Track the word offset as an integer so srcWordOffset == -1 never forms a pointer before srcLine.
    --srcWordOffset;
  }

  if (firstDstWord == lastDstWord) {
    assert(firstDstWord == 0);
    rasterOpUnalignedSingleWord<Rop>(dstSpan, srcLine, dstLineDelta, srcLineDelta, dr.height(), srcWordOffset,
                                     srcWord1Shift, srcWord2Shift, firstDstMask, lastDstMask);
  } else {
    rasterOpUnalignedMultiWord<Rop>(dstSpan, srcLine, dstLineDelta, srcLineDelta, dr.height(), dx, firstDstWord,
                                    lastDstWord, srcWordOffset, srcWord1Shift, srcWord2Shift, firstDstMask,
                                    lastDstMask);
  }
}  // rasterOpBuffersInDirection

template <typename Rop>
void rasterOpInDirection(BinaryImage& dst,
                         const QRect& dr,
                         const BinaryImage& src,
                         const QPoint& sp,
                         const int dy,
                         const int dx) {
  // Detach dst before reading src.data() when both share a buffer.
  uint32_t* const dstData = dst.data();
  const uint32_t* const srcData = src.data();
  rasterOpBuffersInDirection<Rop>(dstData, dst.wordsPerLine(), dr, srcData, src.wordsPerLine(), sp, dy, dx);
}  // rasterOpInDirection
}  // namespace detail

template <typename Rop>
void rasterOp(BinaryImage& dst, const QRect& dr, const BinaryImage& src, const QPoint& sp) {
  using namespace detail;

  if (dr.isEmpty()) {
    return;
  }

  if (dst.isNull() || src.isNull()) {
    throw std::invalid_argument("rasterOp: can't operate on null images");
  }

  if (!dst.rect().contains(dr)) {
    throw std::invalid_argument("rasterOp: raster area exceedes the dst image");
  }

  if (!src.rect().contains(QRect(sp, dr.size()))) {
    throw std::invalid_argument("rasterOp: raster area exceedes the src image");
  }

  // We need to avoid a situation where we write some output
  // and then read it as input. This can happen if src and dst
  // are the same images.

  if (&dst == &src) {
    // Note that if src and dst are different objects sharing
    // the same data, dst will get a private copy when
    // dst.data() is called.

    if (dr.y() > sp.y()) {
      rasterOpInDirection<Rop>(dst, dr, src, sp, -1, 1);
      return;
    }

    if ((dr.y() == sp.y()) && (dr.x() > sp.x())) {
      rasterOpInDirection<Rop>(dst, dr, src, sp, 1, -1);
      return;
    }
  }

  rasterOpInDirection<Rop>(dst, dr, src, sp, 1, 1);
}  // rasterOp

template <typename Rop>
void rasterOp(BinaryImage& dst, const BinaryImage& src) {
  using namespace detail;

  if (dst.isNull() || src.isNull()) {
    throw std::invalid_argument("rasterOp: can't operate on null images");
  }

  if (dst.size() != src.size()) {
    throw std::invalid_argument("rasterOp: images have different sizes");
  }

  rasterOpInDirection<Rop>(dst, dst.rect(), src, QPoint(0, 0), 1, 1);
}
}  // namespace imageproc
#endif  // ifndef SCANTAILOR_IMAGEPROC_RASTEROP_H_
