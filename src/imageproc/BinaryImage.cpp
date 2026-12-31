// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "BinaryImage.h"

#include <QAtomicInt>
#include <QImage>
#include <QRect>
#include <QtEndian>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <utility>

#include "BadAllocIfNull.h"
#include "BinarizeRows.h"
#include "BitOps.h"
#include "Grayscale.h"
#include "SimdDispatch.h"

#if SCANTAILOR_X86_64
#include <emmintrin.h>
#endif

namespace imageproc {
class BinaryImage::SharedData {
 private:
  /**
   * Resolves the ambiguity of:
   * \code
   * void SharedData::operator delete(void*, size_t);
   * \endcode
   * Which may be interpreted as both a placement and non-placement delete.
   */
  struct NumWords {
    size_t numWords;

    explicit NumWords(size_t numWords) : numWords(numWords) {}
  };

 public:
  static SharedData* create(size_t numWords) { return new (NumWords(numWords)) SharedData(); }

  uint32_t* data() { return m_data; }

  const uint32_t* data() const { return m_data; }

  bool isShared() const { return m_counter.fetchAndAddRelaxed(0) > 1; }

  void ref() const { m_counter.ref(); }

  void unref() const noexcept;

  static void* operator new(size_t size, NumWords numWords);

  static void operator delete(void* addr, NumWords numWords);

 private:
  SharedData() : m_counter(1) {}

  SharedData& operator=(const SharedData&) = delete;  // forbidden

  mutable QAtomicInt m_counter;
  uint32_t m_data[1]{};  // more data follows
};


BinaryImage::BinaryImage() noexcept : m_data(nullptr), m_width(0), m_height(0), m_wpl(0) {}

BinaryImage::BinaryImage(const int width, const int height)
    : m_width(width), m_height(height), m_wpl((width + 31) / 32) {
  if ((m_width > 0) && (m_height > 0)) {
    m_data = SharedData::create(static_cast<size_t>(m_height) * static_cast<size_t>(m_wpl));
  } else {
    throw std::invalid_argument("BinaryImage dimensions are wrong");
  }
}

BinaryImage::BinaryImage(const QSize size) : BinaryImage(size.width(), size.height()) {}

BinaryImage::BinaryImage(const int width, const int height, const BWColor color) : BinaryImage(width, height) {
  fill(color);
}

BinaryImage::BinaryImage(const QSize size, const BWColor color) : BinaryImage(size.width(), size.height(), color) {}

BinaryImage::BinaryImage(const int width, const int height, SharedData* const data)
    : m_data(data), m_width(width), m_height(height), m_wpl((width + 31) / 32) {}

BinaryImage::BinaryImage(const BinaryImage& other)
    : m_data(other.m_data), m_width(other.m_width), m_height(other.m_height), m_wpl(other.m_wpl) {
  // REVIEW-NOTE (2026-10): the analyzer cannot follow the QAtomicInt reference count and assumes another holder's
  // unref() freed m_data -> it reports a use after free here. Not fixed because every BinaryImage holding m_data
  // owns one reference, so the count stays above zero while 'other' exists.
  if (m_data) {
    m_data->ref();
  }
}

BinaryImage::BinaryImage(BinaryImage&& other) noexcept
    : m_data(std::exchange(other.m_data, nullptr)),
      m_width(std::exchange(other.m_width, 0)),
      m_height(std::exchange(other.m_height, 0)),
      m_wpl(std::exchange(other.m_wpl, 0)) {}

namespace {
BinaryImage convertImage(const QImage& image, const QRect& rect, int threshold, const char* unsupported);
}

BinaryImage::BinaryImage(const QImage& image, const BinaryThreshold threshold)
    : BinaryImage(convertImage(image, image.rect(), threshold, "Unsupported QImage format")) {}

BinaryImage::BinaryImage(const QImage& image, const QRect& rect, const BinaryThreshold threshold) : BinaryImage() {
  if (rect.isEmpty()) {
    return;
  }
  if (!image.rect().contains(rect)) {
    throw std::invalid_argument("BinaryImage: rect exceedes the QImage");
  }
  *this = convertImage(image, rect, threshold, "BinaryImage: Unsupported QImage format");
}

BinaryImage::~BinaryImage() {
  if (m_data) {
    m_data->unref();
  }
}

BinaryImage& BinaryImage::operator=(const BinaryImage& other) {
  BinaryImage(other).swap(*this);
  return *this;
}

BinaryImage& BinaryImage::operator=(BinaryImage&& other) noexcept {
  if (this != &other) {
    if (m_data) {
      m_data->unref();
    }
    m_data = std::exchange(other.m_data, nullptr);
    m_width = std::exchange(other.m_width, 0);
    m_height = std::exchange(other.m_height, 0);
    m_wpl = std::exchange(other.m_wpl, 0);
  }
  return *this;
}

void BinaryImage::swap(BinaryImage& other) noexcept {
  std::swap(m_data, other.m_data);
  std::swap(m_width, other.m_width);
  std::swap(m_height, other.m_height);
  std::swap(m_wpl, other.m_wpl);
}

void BinaryImage::invert() {
  if (isNull()) {
    return;
  }

  const size_t numWords = static_cast<size_t>(m_height) * static_cast<size_t>(m_wpl);

  assert(m_data);
  if (!m_data->isShared()) {
    // In-place operation
    uint32_t* data = this->data();
    for (size_t i = 0; i < numWords; ++i, ++data) {
      *data = ~*data;
    }
  } else {
    SharedData* newData = SharedData::create(numWords);

    const uint32_t* srcData = m_data->data();
    uint32_t* dstData = newData->data();
    for (size_t i = 0; i < numWords; ++i, ++srcData, ++dstData) {
      *dstData = ~*srcData;
    }

    m_data->unref();
    m_data = newData;
  }
}

BinaryImage BinaryImage::inverted() const {
  if (isNull()) {
    return BinaryImage();
  }

  const size_t numWords = static_cast<size_t>(m_height) * static_cast<size_t>(m_wpl);
  SharedData* newData = SharedData::create(numWords);

  const uint32_t* srcData = m_data->data();
  uint32_t* dstData = newData->data();
  for (size_t i = 0; i < numWords; ++i, ++srcData, ++dstData) {
    *dstData = ~*srcData;
  }
  return BinaryImage(m_width, m_height, newData);
}

void BinaryImage::fill(const BWColor color) {
  if (isNull()) {
    throw std::logic_error("Attempt to fill a null BinaryImage!");
  }

  const int pattern = (color == BLACK) ? ~0 : 0;
  memset(data(), pattern, static_cast<size_t>(m_height) * static_cast<size_t>(m_wpl) * sizeof(uint32_t));
}

void BinaryImage::fill(const QRect& rect, const BWColor color) {
  // Note: the other fill*() overloads all reject null images, and so does
  // this one. Without the check, data() below would return null.
  if (isNull()) {
    throw std::logic_error("Attempt to fill a null BinaryImage!");
  }

  if (rect.isEmpty()) {
    return;
  }

  const QRect boundedRect(rect.intersected(this->rect()));
  if (boundedRect.isEmpty()) {
    return;
  }

  fillRectImpl(data(), boundedRect, color);
}

void BinaryImage::fillExcept(const QRect& rect, const BWColor color) {
  if (isNull()) {
    throw std::logic_error("Attempt to fill a null BinaryImage!");
  }

  if (rect.contains(this->rect())) {
    return;
  }

  const QRect boundedRect(rect.intersected(this->rect()));
  if (boundedRect.isEmpty()) {
    fill(color);
    return;
  }

  const int pattern = (color == BLACK) ? ~0 : 0;
  uint32_t* const data = this->data();  // this will call copyIfShared()
  if (boundedRect.top() > 0) {
    memset(data, pattern, static_cast<size_t>(boundedRect.top()) * m_wpl * 4);
  }

  int yTop = boundedRect.top();
  if (boundedRect.left() > 0) {
    const QRect leftRect(0, yTop, boundedRect.left(), boundedRect.height());
    fillRectImpl(data, leftRect, color);
  }

  const int xLeft = boundedRect.left() + boundedRect.width();
  if (xLeft < m_width) {
    const QRect rightRect(xLeft, yTop, m_width - xLeft, boundedRect.height());
    fillRectImpl(data, rightRect, color);
  }

  yTop = boundedRect.top() + boundedRect.height();
  if (yTop < m_height) {
    memset(data + static_cast<ptrdiff_t>(yTop) * m_wpl, pattern, static_cast<size_t>(m_height - yTop) * m_wpl * 4);
  }
}  // BinaryImage::fillExcept

void BinaryImage::fillFrame(const QRect& outerRect, const QRect& innerRect, const BWColor color) {
  if (isNull()) {
    throw std::logic_error("Attempt to fill a null BinaryImage!");
  }

  const QRect boundedOuterRect(outerRect.intersected(this->rect()));
  const QRect boundedInnerRect(innerRect.intersected(boundedOuterRect));
  if (boundedInnerRect == boundedOuterRect) {
    return;
  } else if (boundedInnerRect.isEmpty()) {
    fill(boundedOuterRect, color);
    return;
  }

  uint32_t* const data = this->data();

  QRect topRect(boundedOuterRect);
  topRect.setBottom(boundedInnerRect.top() - 1);
  if (topRect.height() != 0) {
    fillRectImpl(data, topRect, color);
  }

  QRect leftRect(boundedInnerRect);
  leftRect.setLeft(boundedOuterRect.left());
  leftRect.setRight(boundedInnerRect.left() - 1);
  if (leftRect.width() != 0) {
    fillRectImpl(data, leftRect, color);
  }

  QRect rightRect(boundedInnerRect);
  rightRect.setRight(boundedOuterRect.right());
  rightRect.setLeft(boundedInnerRect.right() + 1);
  if (rightRect.width() != 0) {
    fillRectImpl(data, rightRect, color);
  }

  QRect bottomRect(boundedOuterRect);
  bottomRect.setTop(boundedInnerRect.bottom() + 1);
  if (bottomRect.height() != 0) {
    fillRectImpl(data, bottomRect, color);
  }
}  // BinaryImage::fillFrame

int BinaryImage::countBlackPixels() const {
  return countBlackPixels(rect());
}

int BinaryImage::countWhitePixels() const {
  return countWhitePixels(rect());
}

int BinaryImage::countBlackPixels(const QRect& rect) const {
  const QRect r(rect.intersected(this->rect()));
  if (r.isEmpty()) {
    return 0;
  }

  const int top = r.top();
  const int bottom = r.bottom();
  const int firstWordIdx = r.left() >> 5;
  const int lastWordIdx = r.right() >> 5;  // r.right() is within rect
  const uint32_t firstWordMask = ~uint32_t(0) >> (r.left() & 31);
  const int lastWordUnusedBits = (lastWordIdx << 5) + 31 - r.right();
  const uint32_t lastWordMask = ~uint32_t(0) << lastWordUnusedBits;
  const uint32_t* line = data() + top * m_wpl;

  int count = 0;

  if (firstWordIdx == lastWordIdx) {
    if (r.width() == 1) {
      for (int y = top; y <= bottom; ++y, line += m_wpl) {
        count += (line[firstWordIdx] >> lastWordUnusedBits) & 1;
      }
    } else {
      const uint32_t mask = firstWordMask & lastWordMask;
      for (int y = top; y <= bottom; ++y, line += m_wpl) {
        count += countNonZeroBits(line[firstWordIdx] & mask);
      }
    }
  } else {
    for (int y = top; y <= bottom; ++y, line += m_wpl) {
      int idx = firstWordIdx;
      count += countNonZeroBits(line[idx] & firstWordMask);
      for (++idx; idx != lastWordIdx; ++idx) {
        count += countNonZeroBits(line[idx]);
      }
      count += countNonZeroBits(line[idx] & lastWordMask);
    }
  }
  return count;
}  // BinaryImage::countBlackPixels

int BinaryImage::countWhitePixels(const QRect& rect) const {
  const QRect r(rect.intersected(this->rect()));
  if (r.isEmpty()) {
    return 0;
  }
  // An int is enough: ImageSizeLimit keeps an image below 600 million pixels.
  return r.width() * r.height() - countBlackPixels(r);
}

QRect BinaryImage::contentBoundingBox(const BWColor contentColor) const {
  if (isNull()) {
    return QRect();
  }

  const int w = m_width;
  const int h = m_height;
  const int wpl = m_wpl;
  const int lastWordIdx = (w - 1) >> 5;
  const int lastWordBits = w - (lastWordIdx << 5);
  const int lastWordUnusedBits = 32 - lastWordBits;
  const uint32_t lastWordMask = ~uint32_t(0) << lastWordUnusedBits;
  const uint32_t modifier = (contentColor == WHITE) ? ~uint32_t(0) : 0;
  const uint32_t* const data = this->data();

  int bottom = -1;  // inclusive
  const uint32_t* line = data + h * wpl;
  for (int y = h - 1; y >= 0; --y) {
    line -= wpl;
    if (!isLineMonotone(line, lastWordIdx, lastWordMask, modifier)) {
      bottom = y;
      break;
    }
  }

  if (bottom == -1) {
    return QRect();
  }

  int top = bottom;
  line = data;
  for (int y = 0; y < bottom; ++y, line += wpl) {
    if (!isLineMonotone(line, lastWordIdx, lastWordMask, modifier)) {
      top = y;
      break;
    }
  }

  // These are offsets from the corresponding side.
  int left = w;
  int right = w;

  assert(line == data + top * wpl);
  // All lines above top and below bottom are empty.
  for (int y = top; y <= bottom; ++y, line += wpl) {
    if (left != 0) {
      left = leftmostBitOffset(line, left, modifier);
    }
    if (right != 0) {
      const uint32_t word = (line[lastWordIdx] ^ modifier) >> lastWordUnusedBits;
      if (word) {
        const int offset = countLeastSignificantZeroes(word);
        if (offset < right) {
          right = offset;
        }
      } else if (right > lastWordBits) {
        right -= lastWordBits;
        right = rightmostBitOffset(line + lastWordIdx, right, modifier);
        right += lastWordBits;
      }
    }
  }

  // bottom is inclusive, right is a positive offset from width.
  return QRect(left, top, w - right - left, bottom - top + 1);
}  // BinaryImage::contentBoundingBox

void BinaryImage::setPixel(int x, int y, BWColor color) {
  assert(x >= 0 && x < m_width && y >= 0 && y < m_height);
  uint32_t* const line = this->data() + m_wpl * y;
  const uint32_t mask = uint32_t(0x80000000) >> (x & 31);
  if (color == WHITE) {
    line[x >> 5] &= ~mask;
  } else {
    line[x >> 5] |= mask;
  }
}

BWColor BinaryImage::getPixel(int x, int y) const {
  assert(x >= 0 && x < m_width && y >= 0 && y < m_height);
  const uint32_t* line = this->data() + m_wpl * y;
  return (BWColor) ((line[x >> 5] >> (31 - (x & 31))) & 1);
}

uint32_t* BinaryImage::data() {
  if (isNull()) {
    return nullptr;
  }

  copyIfShared();
  return m_data->data();
}

const uint32_t* BinaryImage::data() const {
  if (isNull()) {
    return nullptr;
  }
  return m_data->data();
}

QImage BinaryImage::toQImage() const {
  if (isNull()) {
    return QImage();
  }

  QImage dst(m_width, m_height, QImage::Format_Mono);
  badAllocIfNull(dst);
  assert(dst.bytesPerLine() % 4 == 0);
  dst.setColorCount(2);
  dst.setColor(0, 0xffffffff);
  dst.setColor(1, 0xff000000);
  const qsizetype dstWpl = dst.bytesPerLine() / 4;
  auto* dstLine = (uint32_t*) dst.bits();
  const uint32_t* srcLine = data();
  const int srcWpl = m_wpl;

  for (int i = m_height; i > 0; --i) {
    for (int j = 0; j < srcWpl; ++j) {
      dstLine[j] = qToBigEndian(srcLine[j]);
    }
    srcLine += srcWpl;
    dstLine += dstWpl;
  }
  return dst;
}

QImage BinaryImage::toAlphaMask(const QColor& color) const {
  if (isNull()) {
    return QImage();
  }

  const int alpha = color.alpha();
  const int red = (color.red() * alpha + 128) / 255;
  const int green = (color.green() * alpha + 128) / 255;
  const int blue = (color.blue() * alpha + 128) / 255;
  const uint32_t colors[] = {
      0,                              // replaces white
      qRgba(red, green, blue, alpha)  // replaces black
  };

  const int width = m_width;
  const int height = m_height;

  QImage dst(width, height, QImage::Format_ARGB32_Premultiplied);
  badAllocIfNull(dst);
  assert(dst.bytesPerLine() % 4 == 0);

  const qsizetype dstStride = dst.bytesPerLine() / 4;
  auto* dstLine = (uint32_t*) dst.bits();

  const uint32_t* srcLine = data();
  const int srcStride = m_wpl;

  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; ++x) {
      dstLine[x] = colors[(srcLine[x >> 5] >> (31 - (x & 31))) & 1];
    }
    srcLine += srcStride;
    dstLine += dstStride;
  }
  return dst;
}  // BinaryImage::toAlphaMask

void BinaryImage::copyIfShared() {
  assert(m_data);
  if (!m_data->isShared()) {
    return;
  }

  const size_t numWords = static_cast<size_t>(m_height) * static_cast<size_t>(m_wpl);
  SharedData* newData = SharedData::create(numWords);
  memcpy(newData->data(), m_data->data(), numWords * 4);
  m_data->unref();
  m_data = newData;
}

void BinaryImage::fillRectImpl(uint32_t* const data, const QRect& rect, const BWColor color) {
  const uint32_t pattern = (color == BLACK) ? ~uint32_t(0) : 0;

  if ((rect.x() == 0) && (rect.width() == m_width)) {
    memset(data + static_cast<ptrdiff_t>(rect.y()) * m_wpl, pattern, static_cast<size_t>(rect.height()) * m_wpl * 4);
    return;
  }

  const uint32_t firstWordIdx = rect.left() >> 5;
  // Note: rect.right() == rect.left() + rect.width() - 1
  const uint32_t lastWordIdx = rect.right() >> 5;
  const uint32_t firstWordMask = ~uint32_t(0) >> (rect.left() & 31);
  const uint32_t lastWordMask = ~uint32_t(0) << (31 - (rect.right() & 31));
  uint32_t* line = data + static_cast<ptrdiff_t>(rect.top()) * m_wpl;

  if (firstWordIdx == lastWordIdx) {
    line += firstWordIdx;
    const uint32_t mask = firstWordMask & lastWordMask;
    for (int i = rect.height(); i > 0; --i, line += m_wpl) {
      *line = (*line & ~mask) | (pattern & mask);
    }
    return;
  }

  for (int i = rect.height(); i > 0; --i, line += m_wpl) {
    // First word in a line.
    uint32_t* pword = &line[firstWordIdx];
    *pword = (*pword & ~firstWordMask) | (pattern & firstWordMask);

    uint32_t* lastPword = &line[lastWordIdx];
    for (++pword; pword != lastPword; ++pword) {
      *pword = pattern;
    }
    // Last word in a line.
    *pword = (*pword & ~lastWordMask) | (pattern & lastWordMask);
  }
}  // BinaryImage::fillRectImpl

namespace {
BinaryImage fromMono(const QImage& image, const QRect& rect) {
  const int width = rect.width();
  const int height = rect.height();

  assert(image.bytesPerLine() % 4 == 0);
  const qsizetype srcWpl = image.bytesPerLine() / 4;
  const auto* srcLine = (const uint32_t*) image.bits();
  srcLine += rect.top() * srcWpl;
  srcLine += rect.left() >> 5;
  const int word1UnusedBits = rect.left() & 31;
  const int word2UnusedBits = 32 - word1UnusedBits;

  BinaryImage dst(width, height);
  const int dstWpl = dst.wordsPerLine();
  uint32_t* dstLine = dst.data();
  const int dstLastWordUnusedBits = (dstWpl << 5) - width;

  uint32_t modifier = ~uint32_t(0);
  if (image.colorCount() >= 2) {
    if (qGray(image.color(0)) > qGray(image.color(1))) {
      // if color 0 is lighter than color 1
      modifier = ~modifier;
    }
  }

  const int lastWordIdx = (width - 1) >> 5;
  const uint32_t lastWordMask = ~uint32_t(0) << dstLastWordUnusedBits;

  if (word1UnusedBits == 0) {
    // It's not just an optimization. The code in the other branch
    // is not going to work for this case because uint32_t << 32
    // does not actually clear the word.
    for (int i = height; i > 0; --i) {
      int j = 0;
      for (; j < lastWordIdx; ++j) {
        dstLine[j] = qFromBigEndian(srcLine[j]) ^ modifier;
      }
      dstLine[j] = (qFromBigEndian(srcLine[j]) ^ modifier) & lastWordMask;
      srcLine += srcWpl;
      dstLine += dstWpl;
    }
  } else {
    for (int i = height; i > 0; --i) {
      int j = 0;
      uint32_t nextWord = qFromBigEndian(srcLine[j]);
      for (; j < lastWordIdx; ++j) {
        const uint32_t thisWord = nextWord;
        nextWord = qFromBigEndian(srcLine[j + 1]);
        const uint32_t dstWord = (thisWord << word1UnusedBits) | (nextWord >> word2UnusedBits);
        dstLine[j] = dstWord ^ modifier;
      }
      // The last word needs special attention, because srcLine[j + 1]
      // might be outside of the image buffer. It is read only when the destination word needs bits
      // from it, and then it exists, as the rect lies inside the image.
      uint32_t lastWord = nextWord << word1UnusedBits;
      if (dstLastWordUnusedBits < word1UnusedBits) {
        lastWord |= qFromBigEndian(srcLine[j + 1]) >> word2UnusedBits;
      }
      dstLine[j] = (lastWord ^ modifier) & lastWordMask;

      srcLine += srcWpl;
      dstLine += dstWpl;
    }
  }
  return dst;
}  // fromMono

static inline uint32_t thresholdRgb32(const QRgb c, const int threshold) {
  // gray = (R * 11 + G * 16 + B * 5) / 32;
  // return (gray < threshold) ? 1 : 0;

  const int sum = qRed(c) * 11 + qGreen(c) * 16 + qBlue(c) * 5;
  return (sum < threshold * 32) ? 1 : 0;
}

static inline uint32_t thresholdArgbPM(const QRgb pm, const int threshold) {
  const int alpha = qAlpha(pm);
  if (alpha == 0) {
    return 1;  // black
  }

  // R = R_PM * 255 / alpha;
  // G = G_PM * 255 / alpha;
  // B = B_PM * 255 / alpha;
  // gray = (R * 11 + G * 16 + B * 5) / 32;
  // return (gray < threshold) ? 1 : 0;

  const int sum = qRed(pm) * (255 * 11) + qGreen(pm) * (255 * 16) + qBlue(pm) * (255 * 5);
  return (sum < alpha * threshold * 32) ? 1 : 0;
}

static inline uint32_t thresholdRgb16(const uint16_t c16, const int threshold) {
  const int c = c16;

  // rgb16: RRRRR GGGGGG BBBBB
  // 43210 543210 43210

  // r8 = r5 * 8 + r5 / 4 = RRRRR RRR
  // 43210 432
  const int r8 = ((c >> 8) & 0xF8) | ((c >> 13) & 0x07);

  // g8 = g6 * 4 + g6 / 16 = GGGGGG GG
  // 543210 54
  const int g8 = ((c >> 3) & 0xFC) | ((c >> 9) & 0x03);

  // b8 = b5 * 8 + b5 / 4 = BBBBB BBB
  // 43210 432
  const int b8 = ((c << 3) & 0xF8) | ((c >> 2) & 0x07);

  // gray = (R * 11 + G * 16 + B * 5) / 32;
  // return (gray < threshold) ? 1 : 0;

  const int sum = r8 * 11 + g8 * 16 + b8 * 5;
  return (sum < threshold * 32) ? 1 : 0;
}

#if SCANTAILOR_X86_64
BinaryImage thresholdIdentityGraySse2(const QImage& image, const QRect& rect, const int threshold) {
  if (threshold <= 0) {
    return BinaryImage(rect.size(), WHITE);
  }
  if (threshold >= 256) {
    return BinaryImage(rect.size(), BLACK);
  }
  static constexpr uint8_t kReverseBits[256] = {
      0x00, 0x80, 0x40, 0xc0, 0x20, 0xa0, 0x60, 0xe0, 0x10, 0x90, 0x50, 0xd0, 0x30, 0xb0, 0x70, 0xf0, 0x08, 0x88, 0x48,
      0xc8, 0x28, 0xa8, 0x68, 0xe8, 0x18, 0x98, 0x58, 0xd8, 0x38, 0xb8, 0x78, 0xf8, 0x04, 0x84, 0x44, 0xc4, 0x24, 0xa4,
      0x64, 0xe4, 0x14, 0x94, 0x54, 0xd4, 0x34, 0xb4, 0x74, 0xf4, 0x0c, 0x8c, 0x4c, 0xcc, 0x2c, 0xac, 0x6c, 0xec, 0x1c,
      0x9c, 0x5c, 0xdc, 0x3c, 0xbc, 0x7c, 0xfc, 0x02, 0x82, 0x42, 0xc2, 0x22, 0xa2, 0x62, 0xe2, 0x12, 0x92, 0x52, 0xd2,
      0x32, 0xb2, 0x72, 0xf2, 0x0a, 0x8a, 0x4a, 0xca, 0x2a, 0xaa, 0x6a, 0xea, 0x1a, 0x9a, 0x5a, 0xda, 0x3a, 0xba, 0x7a,
      0xfa, 0x06, 0x86, 0x46, 0xc6, 0x26, 0xa6, 0x66, 0xe6, 0x16, 0x96, 0x56, 0xd6, 0x36, 0xb6, 0x76, 0xf6, 0x0e, 0x8e,
      0x4e, 0xce, 0x2e, 0xae, 0x6e, 0xee, 0x1e, 0x9e, 0x5e, 0xde, 0x3e, 0xbe, 0x7e, 0xfe, 0x01, 0x81, 0x41, 0xc1, 0x21,
      0xa1, 0x61, 0xe1, 0x11, 0x91, 0x51, 0xd1, 0x31, 0xb1, 0x71, 0xf1, 0x09, 0x89, 0x49, 0xc9, 0x29, 0xa9, 0x69, 0xe9,
      0x19, 0x99, 0x59, 0xd9, 0x39, 0xb9, 0x79, 0xf9, 0x05, 0x85, 0x45, 0xc5, 0x25, 0xa5, 0x65, 0xe5, 0x15, 0x95, 0x55,
      0xd5, 0x35, 0xb5, 0x75, 0xf5, 0x0d, 0x8d, 0x4d, 0xcd, 0x2d, 0xad, 0x6d, 0xed, 0x1d, 0x9d, 0x5d, 0xdd, 0x3d, 0xbd,
      0x7d, 0xfd, 0x03, 0x83, 0x43, 0xc3, 0x23, 0xa3, 0x63, 0xe3, 0x13, 0x93, 0x53, 0xd3, 0x33, 0xb3, 0x73, 0xf3, 0x0b,
      0x8b, 0x4b, 0xcb, 0x2b, 0xab, 0x6b, 0xeb, 0x1b, 0x9b, 0x5b, 0xdb, 0x3b, 0xbb, 0x7b, 0xfb, 0x07, 0x87, 0x47, 0xc7,
      0x27, 0xa7, 0x67, 0xe7, 0x17, 0x97, 0x57, 0xd7, 0x37, 0xb7, 0x77, 0xf7, 0x0f, 0x8f, 0x4f, 0xcf, 0x2f, 0xaf, 0x6f,
      0xef, 0x1f, 0x9f, 0x5f, 0xdf, 0x3f, 0xbf, 0x7f, 0xff};

  BinaryImage result(rect.size());
  const int width = rect.width();
  const int height = rect.height();
  const uint8_t* const baseBits = image.constBits();
  const qsizetype bpl = image.bytesPerLine();
  uint32_t* const outputBase = result.data();
  const int wpl = result.wordsPerLine();
  const __m128i vBias = _mm_set1_epi8(static_cast<char>(0x80));
  const __m128i vThresh = _mm_set1_epi8(static_cast<char>(threshold ^ 0x80));

  parallelFor(height, [&](const int yBegin, const int yEnd) {
    for (int y = yBegin; y < yEnd; ++y) {
      const uint8_t* const input = baseBits + static_cast<qsizetype>(rect.top() + y) * bpl + rect.left();
      uint32_t* const output = outputBase + static_cast<size_t>(y) * static_cast<size_t>(wpl);
      int x = 0;
      for (; x <= width - 32; x += 32) {
        const __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(input + x));
        const __m128i v1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(input + x + 16));
        const auto m0 = static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmplt_epi8(_mm_xor_si128(v0, vBias), vThresh)));
        const auto m1 = static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmplt_epi8(_mm_xor_si128(v1, vBias), vThresh)));
        output[x >> 5] = (static_cast<uint32_t>(kReverseBits[m0 & 0xffu]) << 24)
                         | (static_cast<uint32_t>(kReverseBits[(m0 >> 8) & 0xffu]) << 16)
                         | (static_cast<uint32_t>(kReverseBits[m1 & 0xffu]) << 8)
                         | static_cast<uint32_t>(kReverseBits[(m1 >> 8) & 0xffu]);
      }
      if (x < width) {
        uint32_t word = 0;
        const int count = width - x;
        for (int i = 0; i < count; ++i) {
          word = (word << 1) | static_cast<uint32_t>(input[x + i] < threshold);
        }
        output[x >> 5] = word << (32 - count);
      }
    }
  });
  return result;
}
#endif

BinaryImage convertImage(const QImage& image, const QRect& rect, int threshold, const char* unsupported) {
  switch (image.format()) {
    case QImage::Format_Invalid:
      return BinaryImage();
    case QImage::Format_Mono:
      return fromMono(image, rect);
    case QImage::Format_MonoLSB: {
      const QImage mono = image.convertToFormat(QImage::Format_Mono);
      badAllocIfNull(mono);
      return fromMono(mono, rect);
    }
    case QImage::Format_Indexed8: {
#if SCANTAILOR_X86_64
      if (isIdentityGrayscalePalette(image)) {
        return thresholdIdentityGraySse2(image, rect, threshold);
      }
#endif
      // Unlisted palette entries retain the historical gray level of zero.
      int gray[256] = {};
      const int count = std::min(256, image.colorCount());
      for (int i = 0; i < count; ++i) {
        gray[i] = qGray(image.color(i));
      }
      return binarizeRows<uint8_t>(image, rect, [&](uint8_t index, int, int) { return gray[index] < threshold; });
    }
    case QImage::Format_RGB32:
    case QImage::Format_ARGB32:
      return binarizeRows<QRgb>(image, rect, [=](QRgb c, int, int) { return thresholdRgb32(c, threshold); });
    case QImage::Format_ARGB32_Premultiplied:
      return binarizeRows<QRgb>(image, rect, [=](QRgb c, int, int) { return thresholdArgbPM(c, threshold); });
    case QImage::Format_RGB16:
      return binarizeRows<uint16_t>(image, rect, [=](uint16_t c, int, int) { return thresholdRgb16(c, threshold); });
    default:
      throw std::runtime_error(unsupported);
  }
}
}  // namespace

/**
 * \brief Determines if the line is either completely black or completely white.
 *
 * \param line The line.
 * \param lastWordIdx Index of the last (possibly incomplete) word.
 * \param lastWordMask The mask to by applied to the last word.
 * \param modifier If 0, this function check if the line is completely black.
 *        If ~uint32_t(0), this function checks if the line is completely white.
 */
bool BinaryImage::isLineMonotone(const uint32_t* const line,
                                 const int lastWordIdx,
                                 const uint32_t lastWordMask,
                                 const uint32_t modifier) {
  for (int i = 0; i < lastWordIdx; ++i) {
    const uint32_t word = line[i] ^ modifier;
    if (word) {
      return false;
    }
  }
  // The last (possibly incomplete) word.
  const int word = (line[lastWordIdx] ^ modifier) & lastWordMask;
  return word == 0;
}

int BinaryImage::leftmostBitOffset(const uint32_t* const line, const int offsetLimit, const uint32_t modifier) {
  const int numWords = (offsetLimit + 31) >> 5;

  int bitOffset = offsetLimit;

  const uint32_t* pword = line;
  for (int i = 0; i < numWords; ++i, ++pword) {
    const uint32_t word = *pword ^ modifier;
    if (word) {
      bitOffset = (i << 5) + countMostSignificantZeroes(word);
      break;
    }
  }
  return std::min(bitOffset, offsetLimit);
}

int BinaryImage::rightmostBitOffset(const uint32_t* const line, const int offsetLimit, const uint32_t modifier) {
  const int numWords = (offsetLimit + 31) >> 5;

  int bitOffset = offsetLimit;

  const uint32_t* pword = line - 1;  // line points to lastWordIdx, which we skip
  for (int i = 0; i < numWords; ++i, --pword) {
    const uint32_t word = *pword ^ modifier;
    if (word) {
      bitOffset = (i << 5) + countLeastSignificantZeroes(word);
      break;
    }
  }
  return std::min(bitOffset, offsetLimit);
}

bool operator==(const BinaryImage& lhs, const BinaryImage& rhs) {
  if (lhs.data() == rhs.data()) {
    // This will also catch the case when both are null.
    return true;
  }

  if ((lhs.width() != rhs.width()) || (lhs.height() != rhs.height())) {
    // This will also catch the case when one is null while the other is not.
    return false;
  }

  const uint32_t* lhsLine = lhs.data();
  const uint32_t* rhsLine = rhs.data();
  const int lhsWpl = lhs.wordsPerLine();
  const int rhsWpl = rhs.wordsPerLine();
  const int lastBitIdx = lhs.width() - 1;
  const int lastWordIdx = lastBitIdx / 32;
  const uint32_t lastWordMask = ~uint32_t(0) << (31 - lastBitIdx % 32);

  for (int i = lhs.height(); i > 0; --i) {
    int j = 0;
    for (; j < lastWordIdx; ++j) {
      if (lhsLine[j] != rhsLine[j]) {
        return false;
      }
    }
    // Handle the last (possibly incomplete) word.
    if ((lhsLine[j] & lastWordMask) != (rhsLine[j] & lastWordMask)) {
      return false;
    }

    lhsLine += lhsWpl;
    rhsLine += rhsWpl;
  }
  return true;
}  // ==

/*====================== BinaryIamge::SharedData ========================*/

void BinaryImage::SharedData::unref() const noexcept {
  if (!m_counter.deref()) {
    this->~SharedData();
    free((void*) this);
  }
}

// The size can't wrap around on the 64-bit platforms we build for: numWords is at most
// INT_MAX * (INT_MAX / 32 + 1), so the byte count stays below 2^60; a size that large makes
// malloc() fail, which throws.
void* BinaryImage::SharedData::operator new(size_t /*size*/, const NumWords numWords) {
  // Note: offsetof() rather than pointer arithmetic on a null SharedData*,
  // which would be undefined behaviour. calloc() zeroes trailing scanline padding bits
  // so raster/bit operations and writers (e.g. TiffWriter) never read uninitialized memory.
  void* addr = calloc(1, offsetof(SharedData, m_data) + numWords.numWords * sizeof(uint32_t));
  if (!addr) {
    throw std::bad_alloc();
  }
  return addr;
}

void BinaryImage::SharedData::operator delete(void* addr, NumWords /*numWords*/) {
  free(addr);
}
}  // namespace imageproc
