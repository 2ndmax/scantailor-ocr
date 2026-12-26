// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BinaryImage.h>
#include <RasterOp.h>

#include <QImage>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

BOOST_AUTO_TEST_SUITE(RasterOpTestSuite)

template <typename Rop>
static bool checkSubimageRop(QImage& dst, const QRect& dstRect, const QImage& src, const QPoint& srcPt) {
  BinaryImage dstBi(dst);
  const BinaryImage srcBi(src);
  rasterOp<Rop>(dstBi, dstRect, srcBi, srcPt);
  // Here we assume that full-image raster operations work correctly.
  BinaryImage dstSubimage(dst.copy(dstRect));
  const QRect srcRect(srcPt, dstRect.size());
  const BinaryImage srcSubimage(src.copy(srcRect));
  rasterOp<Rop>(dstSubimage, dstSubimage.rect(), srcSubimage, QPoint(0, 0));
  dst = dstBi.toQImage();
  return dstSubimage.toQImage() == dst.copy(dstRect);
}

BOOST_AUTO_TEST_CASE(test_small_image) {
  static const int inp[]
      = {0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 1, 0, 1, 0, 0,
         0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0};

  static const int mask[]
      = {0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0,
         0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0};

  static const int out[]
      = {0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0,
         0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0};

  BinaryImage img(makeBinaryImage(inp, 9, 8));
  const BinaryImage maskImg(makeBinaryImage(mask, 9, 8));

  using Rop = RopAnd<RopDst, RopSrc>;

  rasterOp<Rop>(img, img.rect(), maskImg, QPoint(0, 0));
  BOOST_CHECK(img == makeBinaryImage(out, 9, 8));
}

namespace {
class Tester1 {
 public:
  Tester1();

  bool testFullImage() const;

  bool testSubImage(const QRect& dstRect, const QPoint& srcPt) const;

 private:
  using Rop = RopXor<RopDst, RopSrc>;

  BinaryImage m_src;
  BinaryImage m_dstBefore;
  BinaryImage m_dstAfter;
};


Tester1::Tester1() {
  const int w = 400;
  const int h = 300;

  std::mt19937 rng(0x5CA1E004u);
  std::vector<int> src(w * h);
  for (int& i : src) {
    i = static_cast<int>(rng() & 1u);
  }

  std::vector<int> dst(w * h);
  for (int& i : dst) {
    i = static_cast<int>(rng() & 1u);
  }

  std::vector<int> res(w * h);
  for (size_t i = 0; i < res.size(); ++i) {
    res[i] = Rop::transform(src[i], dst[i]) & 1;
  }

  m_src = makeBinaryImage(&src[0], w, h);
  m_dstBefore = makeBinaryImage(&dst[0], w, h);
  m_dstAfter = makeBinaryImage(&res[0], w, h);
}

bool Tester1::testFullImage() const {
  BinaryImage dst(m_dstBefore);
  rasterOp<Rop>(dst, dst.rect(), m_src, QPoint(0, 0));
  return dst == m_dstAfter;
}

bool Tester1::testSubImage(const QRect& dstRect, const QPoint& srcPt) const {
  const QImage dstBefore(m_dstBefore.toQImage());
  QImage dst(dstBefore);
  const QImage src(m_src.toQImage());

  if (!checkSubimageRop<Rop>(dst, dstRect, src, srcPt)) {
    return false;
  }
  return surroundingsIntact(dst, dstBefore, dstRect);
}
}  // namespace
BOOST_AUTO_TEST_CASE(test_large_image) {
  Tester1 tester;
  BOOST_REQUIRE(tester.testFullImage());
  BOOST_REQUIRE(tester.testSubImage(QRect(101, 32, 211, 151), QPoint(101, 41)));
  BOOST_REQUIRE(tester.testSubImage(QRect(101, 32, 211, 151), QPoint(99, 99)));
  BOOST_REQUIRE(tester.testSubImage(QRect(101, 32, 211, 151), QPoint(104, 64)));
}

BOOST_AUTO_TEST_CASE(test_surroundings_intact_detects_right_edge_change) {
  QImage img1(20, 10, QImage::Format_Mono);
  img1.setColorCount(2);
  img1.setColor(0, 0xffffffff);
  img1.setColor(1, 0xff000000);
  img1.fill(0);
  QImage img2(img1);
  img2.setPixel(15, 5, 1);
  BOOST_CHECK(!surroundingsIntact(img1, img2, QRect(2, 2, 5, 5)));
}

namespace {
class Tester2 {
 public:
  Tester2();

  bool testBlockMove(const QRect& rect, int dx, int dy);

 private:
  BinaryImage m_image;
};


Tester2::Tester2() {
  m_image = randomBinaryImage(400, 300);
}

bool Tester2::testBlockMove(const QRect& rect, const int dx, const int dy) {
  BinaryImage dst(m_image);
  const QRect dstRect(rect.translated(dx, dy));
  rasterOp<RopSrc>(dst, dstRect, dst, rect.topLeft());
  QImage qSrc(m_image.toQImage());
  QImage qDst(dst.toQImage());
  if (qSrc.copy(rect) != qDst.copy(dstRect)) {
    return false;
  }
  return surroundingsIntact(qDst, qSrc, dstRect);
}
}  // namespace
BOOST_AUTO_TEST_CASE(test_move_blocks) {
  Tester2 tester;
  BOOST_REQUIRE(tester.testBlockMove(QRect(0, 0, 97, 150), 1, 0));
  BOOST_REQUIRE(tester.testBlockMove(QRect(100, 50, 15, 100), -1, 0));
  BOOST_REQUIRE(tester.testBlockMove(QRect(200, 200, 200, 100), -1, -1));
  BOOST_REQUIRE(tester.testBlockMove(QRect(51, 35, 199, 200), 0, 1));
  BOOST_REQUIRE(tester.testBlockMove(QRect(51, 35, 199, 200), 1, 1));
}

namespace {
std::vector<int> extractPixels(const BinaryImage& img) {
  const int w = img.width();
  const int h = img.height();
  std::vector<int> pixels(static_cast<size_t>(w) * static_cast<size_t>(h));
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      pixels[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]
          = (img.getPixel(x, y) == BLACK) ? 1 : 0;
    }
  }
  return pixels;
}

std::vector<uint32_t> extractPaddingBits(const BinaryImage& img) {
  const int w = img.width();
  const int h = img.height();
  const int wpl = img.wordsPerLine();
  const int validBitsInLastWord = w % 32;
  const uint32_t paddingMask = (validBitsInLastWord == 0) ? uint32_t(0) : (~uint32_t(0) >> validBitsInLastWord);
  std::vector<uint32_t> padding(static_cast<size_t>(h));
  const uint32_t* line = img.data();
  for (int y = 0; y < h; ++y, line += wpl) {
    padding[static_cast<size_t>(y)] = line[wpl - 1] & paddingMask;
  }
  return padding;
}

BinaryImage makePatternImage(const int width, const int height, const uint32_t seed, const bool fillPaddingOnes) {
  BinaryImage img(width, height);
  const int wpl = img.wordsPerLine();
  std::mt19937 rng(seed);
  uint32_t* line = img.data();
  const int validBitsInLastWord = width % 32;
  const uint32_t paddingMask = (validBitsInLastWord == 0) ? uint32_t(0) : (~uint32_t(0) >> validBitsInLastWord);
  for (int y = 0; y < height; ++y, line += wpl) {
    for (int w = 0; w < wpl; ++w) {
      line[w] = rng();
    }
    if (fillPaddingOnes) {
      line[wpl - 1] |= paddingMask;
    } else {
      line[wpl - 1] &= ~paddingMask;
    }
  }
  return img;
}

template <typename Rop>
std::vector<int> expectedRasterOpPixels(const std::vector<int>& dstBefore,
                                        const int dstW,
                                        const int dstH,
                                        const QRect& dr,
                                        const std::vector<int>& srcBefore,
                                        const int srcW,
                                        const QPoint& sp) {
  std::vector<int> expected(dstBefore);
  for (int dy = 0; dy < dr.height(); ++dy) {
    for (int dx = 0; dx < dr.width(); ++dx) {
      const int dstX = dr.x() + dx;
      const int dstY = dr.y() + dy;
      const int srcX = sp.x() + dx;
      const int srcY = sp.y() + dy;
      const size_t dstIdx = static_cast<size_t>(dstY) * static_cast<size_t>(dstW) + static_cast<size_t>(dstX);
      const size_t srcIdx = static_cast<size_t>(srcY) * static_cast<size_t>(srcW) + static_cast<size_t>(srcX);
      const uint32_t srcBit = static_cast<uint32_t>(srcBefore[srcIdx]);
      const uint32_t dstBit = static_cast<uint32_t>(dstBefore[dstIdx]);
      expected[dstIdx] = static_cast<int>(Rop::transform(srcBit, dstBit) & uint32_t(1));
    }
  }
  (void) dstH;
  return expected;
}

template <typename Rop>
void verifyRasterOp(BinaryImage& dst, const QRect& dr, const BinaryImage& src, const QPoint& sp) {
  const std::vector<int> dstBefore = extractPixels(dst);
  const std::vector<int> srcBefore = extractPixels(src);
  const std::vector<uint32_t> paddingBefore = extractPaddingBits(dst);
  const std::vector<int> expected
      = expectedRasterOpPixels<Rop>(dstBefore, dst.width(), dst.height(), dr, srcBefore, src.width(), sp);
  rasterOp<Rop>(dst, dr, src, sp);
  const std::vector<int> actual = extractPixels(dst);
  BOOST_CHECK_EQUAL_COLLECTIONS(actual.begin(), actual.end(), expected.begin(), expected.end());
  const std::vector<uint32_t> paddingAfter = extractPaddingBits(dst);
  BOOST_CHECK_EQUAL_COLLECTIONS(paddingAfter.begin(), paddingAfter.end(), paddingBefore.begin(), paddingBefore.end());
}

template <typename Rop>
void verifySelfRasterOp(BinaryImage& img, const QRect& dr, const QPoint& sp) {
  const std::vector<int> before = extractPixels(img);
  const std::vector<uint32_t> paddingBefore = extractPaddingBits(img);
  const std::vector<int> expected
      = expectedRasterOpPixels<Rop>(before, img.width(), img.height(), dr, before, img.width(), sp);
  rasterOp<Rop>(img, dr, img, sp);
  const std::vector<int> actual = extractPixels(img);
  BOOST_CHECK_EQUAL_COLLECTIONS(actual.begin(), actual.end(), expected.begin(), expected.end());
  const std::vector<uint32_t> paddingAfter = extractPaddingBits(img);
  BOOST_CHECK_EQUAL_COLLECTIONS(paddingAfter.begin(), paddingAfter.end(), paddingBefore.begin(), paddingBefore.end());
}

template <typename Rop>
void check32x1ShiftRightBy1(const uint32_t seedBase) {
  BinaryImage dst = makePatternImage(32, 1, seedBase, false);
  const BinaryImage src = makePatternImage(32, 1, seedBase + 1u, false);
  verifyRasterOp<Rop>(dst, QRect(1, 0, 31, 1), src, QPoint(0, 0));
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_boundary_32x1_and_32x2_cases) {
  // Separate 32x1 images: srcStartBit (0) < dstStartBit (1) at word 0, row 0.
  check32x1ShiftRightBy1<RopSrc>(0x1001u);
  check32x1ShiftRightBy1<RopXor<RopDst, RopSrc>>(0x1003u);
  check32x1ShiftRightBy1<RopAnd<RopDst, RopSrc>>(0x1005u);
  check32x1ShiftRightBy1<RopOr<RopDst, RopSrc>>(0x1007u);
  check32x1ShiftRightBy1<RopNot<RopSrc>>(0x1009u);
  check32x1ShiftRightBy1<RopSubtract<RopDst, RopSrc>>(0x100Bu);

  // Self-overlapping 32x2 images: row 0 -> row 1 (dy = -1) and row 1 -> row 0 (dy = +1).
  {
    BinaryImage img = makePatternImage(32, 2, 0x2001u, false);
    verifySelfRasterOp<RopSrc>(img, QRect(0, 1, 32, 1), QPoint(0, 0));
  }
  {
    BinaryImage img = makePatternImage(32, 2, 0x2002u, false);
    verifySelfRasterOp<RopSrc>(img, QRect(0, 0, 32, 1), QPoint(0, 1));
  }
  {
    BinaryImage img = makePatternImage(32, 2, 0x2003u, false);
    verifySelfRasterOp<RopXor<RopDst, RopSrc>>(img, QRect(1, 1, 31, 1), QPoint(0, 0));
  }
  {
    BinaryImage img = makePatternImage(32, 2, 0x2004u, false);
    verifySelfRasterOp<RopXor<RopDst, RopSrc>>(img, QRect(0, 1, 31, 1), QPoint(1, 0));
  }
  {
    BinaryImage img = makePatternImage(32, 2, 0x2005u, false);
    verifySelfRasterOp<RopSrc>(img, QRect(1, 0, 31, 1), QPoint(0, 1));
  }
  {
    BinaryImage img = makePatternImage(32, 2, 0x2006u, false);
    verifySelfRasterOp<RopSrc>(img, QRect(0, 0, 31, 1), QPoint(1, 1));
  }

  // Separate 64x1 images: lateral word offset on the last row (dy = +1).
  {
    BinaryImage dst = makePatternImage(64, 1, 0x3001u, false);
    const BinaryImage src = makePatternImage(64, 1, 0x3002u, false);
    verifyRasterOp<RopXor<RopDst, RopSrc>>(dst, QRect(32, 0, 32, 1), src, QPoint(0, 0));
  }
  {
    BinaryImage dst = makePatternImage(64, 1, 0x3003u, false);
    const BinaryImage src = makePatternImage(64, 1, 0x3004u, false);
    verifyRasterOp<RopXor<RopDst, RopSrc>>(dst, QRect(0, 0, 32, 1), src, QPoint(32, 0));
  }
  {
    BinaryImage dst = makePatternImage(64, 1, 0x3005u, false);
    const BinaryImage src = makePatternImage(64, 1, 0x3006u, false);
    verifyRasterOp<RopXor<RopDst, RopSrc>>(dst, QRect(33, 0, 31, 1), src, QPoint(32, 0));
  }
}

BOOST_AUTO_TEST_CASE(test_overlapping_word_boundaries) {
  // Overlapping horizontal and vertical self-copies across widths around word boundaries,
  // with padding bits set to 1 to detect any unmasked padding reads or writes.
  const int widths[] = {31, 32, 33, 63, 64, 65, 96, 97};
  uint32_t seed = 0x4000u;

  for (const int w : widths) {
    const int h = 5;

    // Horizontal shifts on rows 0..h-1 (aligned +/-32 when possible, unaligned both ways).
    const int xOffsets[] = {1, 7, 31, 32};
    for (const int shift : xOffsets) {
      if (w - shift <= 0) {
        continue;
      }
      // dx = -1 (dr.x() > sp.x()), single-word and multi-word.
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopSrc>(img, QRect(shift, 0, w - shift, h), QPoint(0, 0));
      }
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopXor<RopDst, RopSrc>>(img, QRect(shift, 1, w - shift, 2), QPoint(0, 1));
      }
      // dx = +1 (dr.x() < sp.x()), single-word and multi-word.
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopSrc>(img, QRect(0, 0, w - shift, h), QPoint(shift, 0));
      }
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopOr<RopDst, RopSrc>>(img, QRect(0, h - 2, w - shift, 2), QPoint(shift, h - 2));
      }
    }

    // Vertical shifts: dy = -1 (dr.y() > sp.y()) and dy = +1 (dr.y() < sp.y()).
    for (const int dyShift : {1, 2}) {
      const int copyH = h - dyShift;
      // Aligned vertical shifts including row 0 and last row.
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopSrc>(img, QRect(0, dyShift, w, copyH), QPoint(0, 0));
      }
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopSrc>(img, QRect(0, 0, w, copyH), QPoint(0, dyShift));
      }
      // Unaligned vertical shifts: srcStartBit < dstStartBit and srcStartBit > dstStartBit.
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopXor<RopDst, RopSrc>>(img, QRect(1, dyShift, w - 1, copyH), QPoint(0, 0));
      }
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopSubtract<RopDst, RopSrc>>(img, QRect(0, dyShift, w - 1, copyH), QPoint(1, 0));
      }
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopXor<RopDst, RopSrc>>(img, QRect(1, 0, w - 1, copyH), QPoint(0, dyShift));
      }
      {
        BinaryImage img = makePatternImage(w, h, seed++, true);
        verifySelfRasterOp<RopAnd<RopDst, RopSrc>>(img, QRect(0, 0, w - 1, copyH), QPoint(1, dyShift));
      }
    }
  }

  // Cross-image edge cases where first or last destination word uses only one source word.
  {
    BinaryImage dst = makePatternImage(64, 1, 0x5001u, false);
    const BinaryImage src = makePatternImage(32, 1, 0x5002u, false);
    // First dst word needs only word 2 (srcWordIdx = -1); last dst word needs only word 1 (srcWordIdx + 1 == srcWpl).
    verifyRasterOp<RopSrc>(dst, QRect(1, 0, 32, 1), src, QPoint(0, 0));
  }
  {
    BinaryImage dst = makePatternImage(64, 1, 0x5003u, false);
    const BinaryImage src = makePatternImage(64, 1, 0x5004u, false);
    // srcStartBit (1) > dstStartBit (0): last dst word needs only word 1 (srcWordIdx + 1 == srcWpl).
    verifyRasterOp<RopXor<RopDst, RopSrc>>(dst, QRect(0, 0, 63, 1), src, QPoint(1, 0));
  }

  // 1-pixel-wide operations at word-boundary bit positions.
  const int bitPositions[] = {0, 15, 31, 32, 63};
  for (const int dstX : bitPositions) {
    for (const int srcX : bitPositions) {
      BinaryImage dst = makePatternImage(64, 2, seed++, false);
      const BinaryImage src = makePatternImage(64, 2, seed++, false);
      verifyRasterOp<RopXor<RopDst, RopSrc>>(dst, QRect(dstX, 0, 1, 1), src, QPoint(srcX, 1));
    }
  }

  // Shared-buffer copy-on-write: dst detaches before reading src, leaving src untouched.
  {
    const BinaryImage src = makePatternImage(97, 4, 0x6001u, true);
    const std::vector<int> srcPixelsBefore = extractPixels(src);
    BinaryImage dst(src);
    verifyRasterOp<RopXor<RopDst, RopSrc>>(dst, QRect(1, 1, 96, 3), src, QPoint(0, 0));
    const std::vector<int> srcPixelsAfter = extractPixels(src);
    BOOST_CHECK_EQUAL_COLLECTIONS(srcPixelsAfter.begin(), srcPixelsAfter.end(), srcPixelsBefore.begin(),
                                  srcPixelsBefore.end());
  }
}

namespace {
struct BoundsStats {
  std::ptrdiff_t minAccessedRow = std::numeric_limits<std::ptrdiff_t>::max();
  std::ptrdiff_t maxAccessedRow = std::numeric_limits<std::ptrdiff_t>::min();
  std::ptrdiff_t minAccessedCol = std::numeric_limits<std::ptrdiff_t>::max();
  std::ptrdiff_t maxAccessedCol = std::numeric_limits<std::ptrdiff_t>::min();
  size_t accesses = 0;
  size_t pointerOps = 0;
  bool invalidPointer = false;
  bool invalidAccess = false;
  bool crossRowAccess = false;

  void recordAccess(const std::ptrdiff_t row, const std::ptrdiff_t col) {
    ++accesses;
    minAccessedRow = std::min(minAccessedRow, row);
    maxAccessedRow = std::max(maxAccessedRow, row);
    minAccessedCol = std::min(minAccessedCol, col);
    maxAccessedCol = std::max(maxAccessedCol, col);
  }
};

template <typename WordT>
class BoundedWordPtr {
 public:
  BoundedWordPtr(WordT* base,
                 const std::ptrdiff_t totalWords,
                 const std::ptrdiff_t wordsPerLine,
                 BoundsStats* stats,
                 const std::ptrdiff_t offset = 0)
      : m_base(base), m_totalWords(totalWords), m_wpl(wordsPerLine), m_stats(stats), m_offset(offset) {
    checkPointer(m_offset);
  }

  BoundedWordPtr operator+(const std::ptrdiff_t delta) const {
    ++m_stats->pointerOps;
    return BoundedWordPtr(m_base, m_totalWords, m_wpl, m_stats, m_offset + delta);
  }

  BoundedWordPtr operator-(const std::ptrdiff_t delta) const {
    ++m_stats->pointerOps;
    return BoundedWordPtr(m_base, m_totalWords, m_wpl, m_stats, m_offset - delta);
  }

  BoundedWordPtr& operator+=(const std::ptrdiff_t delta) {
    ++m_stats->pointerOps;
    m_offset += delta;
    checkPointer(m_offset);
    return *this;
  }

  BoundedWordPtr& operator-=(const std::ptrdiff_t delta) {
    ++m_stats->pointerOps;
    m_offset -= delta;
    checkPointer(m_offset);
    return *this;
  }

  BoundedWordPtr& operator++() { return (*this += 1); }

  BoundedWordPtr& operator--() { return (*this -= 1); }

  WordT& operator[](const std::ptrdiff_t idx) const {
    const std::ptrdiff_t target = m_offset + idx;
    if ((target < 0) || (target >= m_totalWords)) {
      m_stats->invalidAccess = true;
      BOOST_FAIL("Out-of-bounds word access at offset " << target << " (totalWords=" << m_totalWords << ")");
    }
    const std::ptrdiff_t baseRow = m_offset / m_wpl;
    const std::ptrdiff_t targetRow = target / m_wpl;
    const std::ptrdiff_t targetCol = target % m_wpl;
    if (targetRow != baseRow) {
      m_stats->crossRowAccess = true;
      BOOST_FAIL("Cross-row word access: baseRow=" << baseRow << ", targetRow=" << targetRow);
    }
    m_stats->recordAccess(targetRow, targetCol);
    return m_base[target];
  }

 private:
  void checkPointer(const std::ptrdiff_t offset) const {
    if ((offset < 0) || (offset >= m_totalWords)) {
      m_stats->invalidPointer = true;
      BOOST_FAIL("Invalid intermediate pointer offset " << offset << " (totalWords=" << m_totalWords << ")");
    }
  }

  WordT* m_base;
  std::ptrdiff_t m_totalWords;
  std::ptrdiff_t m_wpl;
  BoundsStats* m_stats;
  std::ptrdiff_t m_offset;
};

std::vector<int> pixelsFromWordBuffer(const std::vector<uint32_t>& buf, const int w, const int h, const int wpl) {
  std::vector<int> pixels(static_cast<size_t>(w) * static_cast<size_t>(h));
  for (int y = 0; y < h; ++y) {
    const uint32_t* line = buf.data() + static_cast<std::ptrdiff_t>(y) * wpl;
    for (int x = 0; x < w; ++x) {
      pixels[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]
          = isBlackPixel(line, static_cast<unsigned int>(x)) ? 1 : 0;
    }
  }
  return pixels;
}

std::vector<uint32_t> makeWordBuffer(const int width,
                                     const int height,
                                     const int wpl,
                                     const uint32_t seed,
                                     const bool fillPaddingOnes) {
  std::vector<uint32_t> buf(static_cast<size_t>(height) * static_cast<size_t>(wpl));
  std::mt19937 rng(seed);
  const int usedWords = (width + 31) / 32;
  const int validBitsInLastWord = width % 32;
  const uint32_t paddingMask = (validBitsInLastWord == 0) ? uint32_t(0) : (~uint32_t(0) >> validBitsInLastWord);
  for (int y = 0; y < height; ++y) {
    uint32_t* line = buf.data() + static_cast<std::ptrdiff_t>(y) * wpl;
    for (int w = 0; w < wpl; ++w) {
      line[w] = rng();
    }
    if (fillPaddingOnes) {
      line[usedWords - 1] |= paddingMask;
    } else {
      line[usedWords - 1] &= ~paddingMask;
    }
  }
  return buf;
}

template <typename Rop>
void checkBoundedBuffersCase(const char* label,
                             const int dstW,
                             const int dstH,
                             const int dstWpl,
                             const QRect& dr,
                             const int srcW,
                             const int srcH,
                             const int srcWpl,
                             const QPoint& sp,
                             const int dy,
                             const int dx,
                             const uint32_t seed,
                             const bool selfCopy = false) {
  BOOST_TEST_CONTEXT(label) {
    const std::ptrdiff_t dstTotal = static_cast<std::ptrdiff_t>(dstH) * dstWpl;
    const std::ptrdiff_t srcTotal = static_cast<std::ptrdiff_t>(srcH) * srcWpl;
    std::vector<uint32_t> dstBuf = makeWordBuffer(dstW, dstH, dstWpl, seed, true);
    const std::vector<uint32_t> srcBufSeparate
        = selfCopy ? std::vector<uint32_t>() : makeWordBuffer(srcW, srcH, srcWpl, seed + 1u, true);
    const std::vector<uint32_t>& srcBufRef = selfCopy ? dstBuf : srcBufSeparate;

    const std::vector<int> dstBefore = pixelsFromWordBuffer(dstBuf, dstW, dstH, dstWpl);
    const std::vector<int> srcBefore = pixelsFromWordBuffer(srcBufRef, srcW, srcH, srcWpl);
    const std::vector<uint32_t> dstBufBefore(dstBuf);
    const std::vector<int> expected = expectedRasterOpPixels<Rop>(dstBefore, dstW, dstH, dr, srcBefore, srcW, sp);

    BoundsStats dstStats;
    BoundsStats srcStats;
    BoundedWordPtr<uint32_t> dstPtr(dstBuf.data(), dstTotal, dstWpl, &dstStats);
    BoundedWordPtr<const uint32_t> srcPtr(srcBufRef.data(), srcTotal, srcWpl, &srcStats);

    detail::rasterOpBuffersInDirection<Rop>(dstPtr, dstWpl, dr, srcPtr, srcWpl, sp, dy, dx);

    BOOST_CHECK(!dstStats.invalidPointer);
    BOOST_CHECK(!dstStats.invalidAccess);
    BOOST_CHECK(!dstStats.crossRowAccess);
    BOOST_CHECK(!srcStats.invalidPointer);
    BOOST_CHECK(!srcStats.invalidAccess);
    BOOST_CHECK(!srcStats.crossRowAccess);

    BOOST_CHECK_GT(dstStats.accesses, size_t(0));
    BOOST_CHECK_GT(srcStats.accesses, size_t(0));

    BOOST_CHECK_EQUAL(dstStats.minAccessedRow, dr.y());
    BOOST_CHECK_EQUAL(dstStats.maxAccessedRow, dr.bottom());
    BOOST_CHECK_EQUAL(dstStats.minAccessedCol, dr.x() / 32);
    BOOST_CHECK_EQUAL(dstStats.maxAccessedCol, dr.right() / 32);

    BOOST_CHECK_EQUAL(srcStats.minAccessedRow, sp.y());
    BOOST_CHECK_EQUAL(srcStats.maxAccessedRow, sp.y() + dr.height() - 1);
    BOOST_CHECK_EQUAL(srcStats.minAccessedCol, sp.x() / 32);
    BOOST_CHECK_EQUAL(srcStats.maxAccessedCol, (sp.x() + dr.width() - 1) / 32);

    const std::vector<int> actual = pixelsFromWordBuffer(dstBuf, dstW, dstH, dstWpl);
    BOOST_CHECK_EQUAL_COLLECTIONS(actual.begin(), actual.end(), expected.begin(), expected.end());

    // Check that unused trailing words (when dstWpl > usedWords) and word padding bits remain untouched.
    const int usedDstWords = (dstW + 31) / 32;
    const int validBitsInLastWord = dstW % 32;
    const uint32_t paddingMask = (validBitsInLastWord == 0) ? uint32_t(0) : (~uint32_t(0) >> validBitsInLastWord);
    for (int y = 0; y < dstH; ++y) {
      const std::ptrdiff_t rowBase = static_cast<std::ptrdiff_t>(y) * dstWpl;
      BOOST_CHECK_EQUAL(dstBuf[rowBase + usedDstWords - 1] & paddingMask,
                        dstBufBefore[rowBase + usedDstWords - 1] & paddingMask);
      for (int w = usedDstWords; w < dstWpl; ++w) {
        BOOST_CHECK_EQUAL(dstBuf[rowBase + w], dstBufBefore[rowBase + w]);
      }
    }
  }
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_pointer_and_word_bounds_all_paths) {
  using Rop = RopXor<RopDst, RopSrc>;

  // 1. Aligned single-word path.
  checkBoundedBuffersCase<Rop>("aligned_single_dy_pos_last_row_lateral", 64, 1, 2, QRect(32, 0, 32, 1), 64, 1, 2,
                               QPoint(0, 0), 1, 1, 0x7001u);
  checkBoundedBuffersCase<Rop>("aligned_single_dy_pos_src_lateral", 64, 1, 2, QRect(0, 0, 32, 1), 64, 1, 2,
                               QPoint(32, 0), 1, 1, 0x7002u);
  checkBoundedBuffersCase<RopSrc>("aligned_single_dy_neg_32x2_row0_to_row1", 32, 2, 1, QRect(0, 1, 32, 1), 32, 2, 1,
                                  QPoint(0, 0), -1, 1, 0x7003u, true);
  checkBoundedBuffersCase<RopSrc>("aligned_single_dy_neg_multi_row_to_row0", 32, 4, 1, QRect(0, 1, 32, 3), 32, 4, 1,
                                  QPoint(0, 0), -1, 1, 0x7004u, true);

  // 2. Aligned multi-word path (2 words and 3 words, dx = +/-1, dy = +/-1).
  checkBoundedBuffersCase<Rop>("aligned_multi_2w_dx_pos_dy_pos", 96, 2, 3, QRect(0, 0, 64, 2), 96, 2, 3, QPoint(32, 0),
                               1, 1, 0x7010u, true);
  checkBoundedBuffersCase<Rop>("aligned_multi_2w_dx_neg_dy_pos", 96, 2, 3, QRect(32, 0, 64, 2), 96, 2, 3, QPoint(0, 0),
                               1, -1, 0x7011u, true);
  checkBoundedBuffersCase<Rop>("aligned_multi_3w_dx_pos_dy_pos", 128, 3, 4, QRect(0, 0, 96, 3), 128, 3, 4,
                               QPoint(32, 0), 1, 1, 0x7012u, true);
  checkBoundedBuffersCase<Rop>("aligned_multi_3w_dx_neg_dy_pos", 128, 3, 4, QRect(32, 0, 96, 3), 128, 3, 4,
                               QPoint(0, 0), 1, -1, 0x7013u, true);
  checkBoundedBuffersCase<Rop>("aligned_multi_3w_dx_pos_dy_neg", 128, 4, 4, QRect(32, 1, 96, 3), 128, 4, 4,
                               QPoint(0, 0), -1, 1, 0x7014u, true);

  // 3. Unaligned single-word path: both srcStartBit < dstStartBit and srcStartBit > dstStartBit.
  // For srcStartBit < dstStartBit in a single dst word, leftmostDstMask starts at dstStartBit while
  // canWord1 covers [0, dstStartBit - srcStartBit - 1], so only source word 2 is read.
  checkBoundedBuffersCase<Rop>("unaligned_single_lt_32x1_only_word2", 32, 1, 1, QRect(1, 0, 31, 1), 32, 1, 1,
                               QPoint(0, 0), 1, 1, 0x7020u);
  checkBoundedBuffersCase<Rop>("unaligned_single_lt_32x2_dy_neg", 32, 2, 1, QRect(1, 1, 31, 1), 32, 2, 1, QPoint(0, 0),
                               -1, 1, 0x7021u, true);
  checkBoundedBuffersCase<Rop>("unaligned_single_lt_64x2_lateral_last_row", 64, 2, 2, QRect(48, 1, 16, 1), 64, 2, 2,
                               QPoint(32, 1), 1, 1, 0x7022u);
  checkBoundedBuffersCase<Rop>("unaligned_single_gt_64x2_dy_neg_both_words_lateral", 64, 2, 2, QRect(40, 1, 24, 1), 64,
                               2, 2, QPoint(31, 0), -1, 1, 0x7023u, true);
  checkBoundedBuffersCase<Rop>("unaligned_single_gt_32x1_only_word1", 32, 1, 1, QRect(0, 0, 31, 1), 32, 1, 1,
                               QPoint(1, 0), 1, 1, 0x7024u);
  checkBoundedBuffersCase<Rop>("unaligned_single_gt_64x1_both_words", 64, 1, 2, QRect(0, 0, 32, 1), 64, 1, 2,
                               QPoint(16, 0), 1, 1, 0x7025u);
  checkBoundedBuffersCase<Rop>("unaligned_single_gt_64x2_dy_neg_both_words", 64, 2, 2, QRect(0, 1, 32, 1), 64, 2, 2,
                               QPoint(16, 0), -1, 1, 0x7026u, true);

  // 4. Unaligned multi-word path: both shift directions, dx = +/-1, dy = +/-1, first/last single-word edges
  // and full both-source-words cases with middle loop.
  checkBoundedBuffersCase<RopSrc>("unaligned_multi_lt_32to64_single_edges", 64, 1, 2, QRect(1, 0, 32, 1), 32, 1, 1,
                                  QPoint(0, 0), 1, 1, 0x7030u);
  checkBoundedBuffersCase<Rop>("unaligned_multi_lt_64x2_dx_pos_dy_pos", 64, 2, 2, QRect(1, 0, 63, 2), 64, 2, 2,
                               QPoint(0, 0), 1, 1, 0x7031u);
  checkBoundedBuffersCase<Rop>("unaligned_multi_lt_64x2_dx_neg_dy_pos", 64, 2, 2, QRect(1, 0, 63, 2), 64, 2, 2,
                               QPoint(0, 0), 1, -1, 0x7032u, true);
  checkBoundedBuffersCase<Rop>("unaligned_multi_lt_96x3_dx_pos_dy_pos_both_words", 128, 3, 4, QRect(16, 0, 96, 3), 128,
                               3, 4, QPoint(32, 0), 1, 1, 0x7033u);
  checkBoundedBuffersCase<Rop>("unaligned_multi_lt_96x3_dx_neg_dy_pos_both_words", 128, 3, 4, QRect(48, 0, 80, 3), 128,
                               3, 4, QPoint(32, 0), 1, -1, 0x7034u, true);
  checkBoundedBuffersCase<Rop>("unaligned_multi_lt_96x3_dx_pos_dy_neg_both_words", 128, 4, 4, QRect(16, 1, 96, 3), 128,
                               4, 4, QPoint(8, 0), -1, 1, 0x7035u, true);
  checkBoundedBuffersCase<Rop>("unaligned_multi_lt_96x3_dx_pos_dy_neg_full_last_mask", 128, 4, 4, QRect(40, 1, 88, 3),
                               128, 4, 4, QPoint(32, 0), -1, 1, 0x7036u, true);

  checkBoundedBuffersCase<Rop>("unaligned_multi_gt_64x1_last_word_only_word1", 64, 1, 2, QRect(0, 0, 63, 1), 64, 1, 2,
                               QPoint(1, 0), 1, 1, 0x7040u);
  checkBoundedBuffersCase<Rop>("unaligned_multi_gt_96x3_dx_pos_dy_pos_both_words", 128, 3, 4, QRect(0, 0, 96, 3), 128,
                               3, 4, QPoint(16, 0), 1, 1, 0x7041u, true);
  checkBoundedBuffersCase<Rop>("unaligned_multi_gt_96x3_dx_neg_dy_pos_both_words", 128, 3, 4, QRect(32, 0, 80, 3), 128,
                               3, 4, QPoint(16, 0), 1, -1, 0x7042u);
  checkBoundedBuffersCase<Rop>("unaligned_multi_gt_96x3_dx_pos_dy_neg_both_words", 128, 4, 4, QRect(0, 1, 96, 3), 128,
                               4, 4, QPoint(16, 0), -1, 1, 0x7043u, true);

  // 5. Larger stride than minimum (wordsPerLine > (width + 31) / 32).
  checkBoundedBuffersCase<Rop>("stride_padding_aligned_multi_dy_neg", 65, 4, 5, QRect(0, 1, 65, 3), 65, 4, 5,
                               QPoint(0, 0), -1, 1, 0x7050u, true);
  checkBoundedBuffersCase<Rop>("stride_padding_unaligned_single_lt", 31, 3, 4, QRect(1, 1, 30, 2), 31, 3, 4,
                               QPoint(0, 0), -1, 1, 0x7051u, true);
  checkBoundedBuffersCase<Rop>("stride_padding_unaligned_multi_gt", 65, 3, 5, QRect(0, 0, 64, 3), 65, 3, 5,
                               QPoint(1, 0), 1, 1, 0x7052u, true);
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc