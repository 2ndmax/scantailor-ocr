// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ConnectivityMap.h"

#include <QImage>
#include <algorithm>
#include <stdexcept>

#include "BadAllocIfNull.h"
#include "BinaryImage.h"
#include "BitOps.h"
#include "InfluenceMap.h"

namespace imageproc {
namespace {
// Finds the representative root of x in a parent array where parent[i] <= i,
// compressing visited nodes directly to the root.
uint32_t findRoot(std::vector<uint32_t>& parent, uint32_t x) {
  uint32_t root = parent[x];
  if (root == x) {
    return x;
  }
  while (parent[root] != root) {
    root = parent[root];
  }
  while (x != root) {
    const uint32_t next = parent[x];
    parent[x] = root;
    x = next;
  }
  return root;
}

// Merges the tree containing x2 with root r1, always attaching the larger root
// under the smaller one. That keeps parent[i] <= i and makes every component's
// root equal to its minimum provisional label (first pixel in raster order).
uint32_t unionRoots(std::vector<uint32_t>& parent, const uint32_t r1, const uint32_t x2) {
  const uint32_t r2 = findRoot(parent, x2);
  if (r1 == r2) {
    return r1;
  }
  if (r1 < r2) {
    parent[r2] = r1;
    return r1;
  }
  parent[r1] = r2;
  return r2;
}

// Converts parent[] in place into a compact label lookup table 1..maxLabel
// in ascending raster order of each component's first provisional label.
// Precondition: parent[0] == 0 and parent[i] <= i for all i >= 1.
uint32_t compactParents(std::vector<uint32_t>& parent, bool& anyRemapped) {
  const size_t n = parent.size();
  uint32_t nextLabel = 1;
  anyRemapped = false;
  for (size_t i = 1; i < n; ++i) {
    const uint32_t p = parent[i];
    const uint32_t mapped = (p == i) ? nextLabel++ : parent[p];
    parent[i] = mapped;
    if (mapped != i) {
      anyRemapped = true;
    }
  }
  return nextLabel - 1;
}

// Iterates over maximal horizontal foreground runs [xStart, xEnd] (inclusive)
// in one MSB-first 32-bit-word BinaryImage row.
template <typename Fn>
void forEachBinaryRun(const uint32_t* src, const int width, Fn&& fn) {
  const int numWords = (width + 31) >> 5;
  const int lastWord = numWords - 1;
  const int rem = width & 31;
  const uint32_t lastMask = (rem == 0) ? ~uint32_t(0) : (~uint32_t(0) << (32 - rem));

  auto readWord = [src, lastWord, lastMask](const int w) -> uint32_t {
    const uint32_t val = src[w];
    return (w == lastWord) ? (val & lastMask) : val;
  };

  int w = 0;
  while (w < numWords) {
    uint32_t word = readWord(w);
    if (word == 0) {
      ++w;
      continue;
    }
    int bit = 0;
    while (word != 0) {
      const int zeroes = countMostSignificantZeroes(word);
      bit += zeroes;
      word <<= zeroes;
      const int runStart = (w << 5) + bit;
      const int ones = countMostSignificantZeroes(~word);
      if (bit + ones < 32) {
        fn(runStart, runStart + ones - 1);
        bit += ones;
        word <<= ones;
      } else {
        // Run reaches the end of word w; continue across subsequent words.
        int endWord = w + 1;
        while (endWord < numWords) {
          const uint32_t nextWord = readWord(endWord);
          if (nextWord != ~uint32_t(0)) {
            if ((nextWord & (uint32_t(1) << 31)) == 0) {
              fn(runStart, (endWord << 5) - 1);
              w = endWord;
              word = nextWord;
              bit = 0;
            } else {
              const int leadOnes = countMostSignificantZeroes(~nextWord);
              fn(runStart, (endWord << 5) + leadOnes - 1);
              w = endWord;
              word = nextWord << leadOnes;
              bit = leadOnes;
            }
            break;
          }
          ++endWord;
        }
        if (endWord == numWords) {
          fn(runStart, width - 1);
          return;
        }
      }
    }
    ++w;
  }
}
}  // namespace

const uint32_t ConnectivityMap::BACKGROUND = ~uint32_t(0);
const uint32_t ConnectivityMap::UNTAGGED_FG = BACKGROUND - 1;

ConnectivityMap::ConnectivityMap() : m_plainData(nullptr), m_size(), m_stride(0), m_maxLabel(0) {}

ConnectivityMap::ConnectivityMap(const QSize& size) : m_plainData(nullptr), m_size(size), m_stride(0), m_maxLabel(0) {
  if (m_size.isEmpty()) {
    return;
  }

  const detail::PaddedMapSize layout = detail::computePaddedMapSize(m_size.width(), m_size.height());
  m_data.resize(layout.elementCount, 0);
  m_stride = layout.stride;
  m_plainData = &m_data[0] + 1 + m_stride;
}

ConnectivityMap::ConnectivityMap(const BinaryImage& image, const Connectivity conn)
    : m_plainData(nullptr), m_size(image.size()), m_stride(0), m_maxLabel(0) {
  if (m_size.isEmpty()) {
    return;
  }

  const detail::PaddedMapSize layout = detail::computePaddedMapSize(m_size.width(), m_size.height());
  m_data.resize(layout.elementCount, 0);
  m_stride = layout.stride;
  m_plainData = &m_data[0] + 1 + m_stride;

  switch (conn) {
    case CONN4:
      assignIdsFromBinary<CONN4>(image);
      break;
    case CONN8:
      assignIdsFromBinary<CONN8>(image);
      break;
  }
}

ConnectivityMap::ConnectivityMap(const ConnectivityMap& other)
    : m_data(other.m_data),
      m_plainData(nullptr),
      m_size(other.size()),
      m_stride(other.stride()),
      m_maxLabel(other.m_maxLabel) {
  if (!m_size.isEmpty()) {
    m_plainData = &m_data[0] + m_stride + 1;
  }
}

ConnectivityMap::ConnectivityMap(const InfluenceMap& imap)
    : m_plainData(nullptr), m_size(imap.size()), m_stride(0), m_maxLabel(imap.maxLabel()) {
  if (m_size.isEmpty()) {
    return;
  }

  const detail::PaddedMapSize layout = detail::computePaddedMapSize(m_size.width(), m_size.height());
  m_stride = layout.stride;
  m_data.resize(layout.elementCount);
  m_plainData = &m_data[0] + 1 + m_stride;
  copyFromInfluenceMap(imap);
}

ConnectivityMap& ConnectivityMap::operator=(const ConnectivityMap& other) {
  ConnectivityMap(other).swap(*this);
  return *this;
}

ConnectivityMap& ConnectivityMap::operator=(const InfluenceMap& imap) {
  if ((m_size == imap.size()) && !m_size.isEmpty()) {
    // Common case optimization.
    m_maxLabel = imap.maxLabel();
    copyFromInfluenceMap(imap);
  } else {
    ConnectivityMap(imap).swap(*this);
  }
  return *this;
}

void ConnectivityMap::swap(ConnectivityMap& other) {
  m_data.swap(other.m_data);
  std::swap(m_plainData, other.m_plainData);
  std::swap(m_size, other.m_size);
  std::swap(m_stride, other.m_stride);
  std::swap(m_maxLabel, other.m_maxLabel);
}

void ConnectivityMap::addComponent(const BinaryImage& image) {
  if (m_size != image.size()) {
    throw std::invalid_argument("ConnectivityMap::addComponent: sizes do not match");
  }
  if (m_size.isEmpty()) {
    return;
  }

  const int width = m_size.width();
  const int height = m_size.height();

  uint32_t* dst = m_plainData;
  const int dstStride = m_stride;

  const uint32_t* src = image.data();
  const int srcStride = image.wordsPerLine();

  const uint32_t newLabel = m_maxLabel + 1;
  const uint32_t msb = uint32_t(1) << 31;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if (src[x >> 5] & (msb >> (x & 31))) {
        dst[x] = newLabel;
      }
    }
    src += srcStride;
    dst += dstStride;
  }

  m_maxLabel = newLabel;
}  // ConnectivityMap::addComponent

void ConnectivityMap::addComponents(const BinaryImage& image, const Connectivity conn) {
  if (m_size != image.size()) {
    throw std::invalid_argument("ConnectivityMap::addComponents: sizes don't match");
  }
  if (m_size.isEmpty()) {
    return;
  }

  addComponents(ConnectivityMap(image, conn));
}

void ConnectivityMap::addComponents(const ConnectivityMap& other) {
  if (m_size != other.m_size) {
    throw std::invalid_argument("ConnectivityMap::addComponents: sizes don't match");
  }
  if (m_size.isEmpty()) {
    return;
  }

  const int width = m_size.width();
  const int height = m_size.height();

  uint32_t* dstLine = m_plainData;
  const int dstStride = m_stride;

  const uint32_t* srcLine = other.m_plainData;
  const int srcStride = other.m_stride;

  uint32_t newMaxLabel = m_maxLabel;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const uint32_t srcLabel = srcLine[x];
      if (srcLabel == 0) {
        continue;
      }

      const uint32_t dstLabel = m_maxLabel + srcLabel;
      newMaxLabel = std::max(newMaxLabel, dstLabel);

      dstLine[x] = dstLabel;
    }
    srcLine += srcStride;
    dstLine += dstStride;
  }

  m_maxLabel = newMaxLabel;
}

void ConnectivityMap::removeComponents(const std::unordered_set<uint32_t>& labelsSet) {
  if (m_size.isEmpty() || labelsSet.empty()) {
    return;
  }

  std::vector<uint32_t> map(m_maxLabel, 0);
  uint32_t nextLabel = 1;
  for (uint32_t i = 0; i < m_maxLabel; i++) {
    if (labelsSet.find(i + 1) == labelsSet.end()) {
      map[i] = nextLabel;
      nextLabel++;
    }
  }

  for (uint32_t& label : m_data) {
    if (label != 0) {
      label = map[label - 1];
    }
  }

  m_maxLabel = nextLabel - 1;
}

BinaryImage ConnectivityMap::getBinaryMask() const {
  if (m_size.isEmpty()) {
    return BinaryImage();
  }

  BinaryImage dst(m_size, WHITE);

  const int width = m_size.width();
  const int height = m_size.height();

  uint32_t* dstLine = dst.data();
  const int dstStride = dst.wordsPerLine();

  const uint32_t* srcLine = m_plainData;
  const int srcStride = m_stride;

  const uint32_t msb = uint32_t(1) << 31;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if (srcLine[x] != 0) {
        dstLine[x >> 5] |= (msb >> (x & 31));
      }
    }
    srcLine += srcStride;
    dstLine += dstStride;
  }
  return dst;
}

QImage ConnectivityMap::visualized(QColor bgColor) const {
  // Convert to premultiplied RGBA.
  bgColor = bgColor.toRgb();
  bgColor.setRedF(bgColor.redF() * bgColor.alphaF());
  bgColor.setGreenF(bgColor.greenF() * bgColor.alphaF());
  bgColor.setBlueF(bgColor.blueF() * bgColor.alphaF());
  const uint32_t* const src = m_plainData;
  const int stride = m_stride;
  return detail::visualizeLabels(m_size, bgColor.rgba(),
                                 [src, stride](int x, int y) { return src[static_cast<size_t>(y) * stride + x]; });
}  // ConnectivityMap::visualized

void ConnectivityMap::copyFromInfluenceMap(const InfluenceMap& imap) {
  assert(!imap.size().isEmpty());
  assert(imap.size() == m_size);

  const int width = m_size.width() + 2;
  const int height = m_size.height() + 2;

  uint32_t* dst = &m_data[0];
  const InfluenceMap::Cell* src = imap.paddedData();
  for (size_t todo = static_cast<size_t>(width) * static_cast<size_t>(height); todo > 0; --todo) {
    *dst = src->label;
    ++dst;
    ++src;
  }
}

void ConnectivityMap::assignIds(const Connectivity conn) {
  switch (conn) {
    case CONN4:
      assignIdsImpl<CONN4>();
      break;
    case CONN8:
      assignIdsImpl<CONN8>();
      break;
  }
}

template <Connectivity Conn>
void ConnectivityMap::assignIdsFromBinary(const BinaryImage& image) {
  const int width = m_size.width();
  const int height = m_size.height();
  const int stride = m_stride;
  const int srcStride = image.wordsPerLine();
  const uint32_t* srcBase = image.data();

  std::vector<uint32_t> parent;
  parent.reserve(std::min<size_t>(static_cast<size_t>(width) + 64, 16384));
  parent.push_back(0);  // label 0 is background

  // Pass 1: assign provisional run labels and union adjacent runs in the row above.
  // Because m_data is zero-initialized, all 4 border lines and background pixels are already 0.
  const uint32_t* srcLine = srcBase;
  uint32_t* line = m_plainData;
  const uint32_t* prevLine = m_plainData - stride;
  for (int y = 0; y < height; ++y, srcLine += srcStride, prevLine = line, line += stride) {
    forEachBinaryRun(srcLine, width, [&](const int xStart, const int xEnd) {
      const int prevStart = (Conn == CONN4) ? xStart : (xStart - 1);
      const int prevEnd = (Conn == CONN4) ? xEnd : (xEnd + 1);
      uint32_t label = 0;
      uint32_t lastPrev = 0;
      for (int px = prevStart; px <= prevEnd; ++px) {
        const uint32_t p = prevLine[px];
        if (p == 0 || p == lastPrev) {
          continue;
        }
        lastPrev = p;
        if (label == 0) {
          label = findRoot(parent, p);
        } else {
          label = unionRoots(parent, label, p);
        }
      }
      if (label == 0) {
        label = static_cast<uint32_t>(parent.size());
        parent.push_back(label);
      }
      std::fill_n(line + xStart, static_cast<size_t>(xEnd - xStart + 1), label);
    });
  }

  bool anyRemapped = false;
  m_maxLabel = compactParents(parent, anyRemapped);
  if (m_maxLabel == 0 || !anyRemapped) {
    return;
  }

  // Pass 2: remap each run to its final compact label.
  srcLine = srcBase;
  line = m_plainData;
  for (int y = 0; y < height; ++y, srcLine += srcStride, line += stride) {
    forEachBinaryRun(srcLine, width, [&](const int xStart, const int xEnd) {
      const uint32_t oldLabel = line[xStart];
      const uint32_t newLabel = parent[oldLabel];
      if (newLabel != oldLabel) {
        std::fill_n(line + xStart, static_cast<size_t>(xEnd - xStart + 1), newLabel);
      }
    });
  }
}

template <Connectivity Conn>
void ConnectivityMap::assignIdsImpl() {
  const int width = m_size.width();
  const int height = m_size.height();
  const int stride = m_stride;

  // Convert padding lines from BACKGROUND to 0.
  std::fill_n(m_data.data(), static_cast<size_t>(stride), uint32_t(0));
  std::fill_n(m_data.data() + static_cast<size_t>(height + 1) * static_cast<size_t>(stride),
              static_cast<size_t>(stride), uint32_t(0));

  std::vector<uint32_t> parent;
  parent.reserve(std::min<size_t>(static_cast<size_t>(width) + 64, 16384));
  parent.push_back(0);  // label 0 is background

  // Pass 1: convert BACKGROUND to 0, group foreground into runs, and union with row above.
  uint32_t* line = m_plainData;
  const uint32_t* prevLine = m_plainData - stride;
  for (int y = 0; y < height; ++y, prevLine = line, line += stride) {
    line[-1] = 0;
    line[width] = 0;
    int x = 0;
    while (x < width) {
      while (x < width && line[x] == BACKGROUND) {
        line[x] = 0;
        ++x;
      }
      if (x >= width) {
        break;
      }
      const int xStart = x;
      while (x < width && line[x] != BACKGROUND) {
        ++x;
      }
      const int xEnd = x - 1;
      const int prevStart = (Conn == CONN4) ? xStart : (xStart - 1);
      const int prevEnd = (Conn == CONN4) ? xEnd : (xEnd + 1);
      uint32_t label = 0;
      uint32_t lastPrev = 0;
      for (int px = prevStart; px <= prevEnd; ++px) {
        const uint32_t p = prevLine[px];
        if (p == 0 || p == lastPrev) {
          continue;
        }
        lastPrev = p;
        if (label == 0) {
          label = findRoot(parent, p);
        } else {
          label = unionRoots(parent, label, p);
        }
      }
      if (label == 0) {
        label = static_cast<uint32_t>(parent.size());
        parent.push_back(label);
      }
      std::fill_n(line + xStart, static_cast<size_t>(xEnd - xStart + 1), label);
    }
  }

  bool anyRemapped = false;
  m_maxLabel = compactParents(parent, anyRemapped);
  if (m_maxLabel == 0 || !anyRemapped) {
    return;
  }

  // Pass 2: remap every non-zero pixel to its final compact label.
  line = m_plainData;
  for (int y = 0; y < height; ++y, line += stride) {
    for (int x = 0; x < width; ++x) {
      const uint32_t oldLabel = line[x];
      if (oldLabel != 0) {
        line[x] = parent[oldLabel];
      }
    }
  }
}
}  // namespace imageproc
