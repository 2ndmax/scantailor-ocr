// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Copyright (C) 2002,2003  Ricardo Fabbri <rfabbri@if.sc.usp.br>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SEDM.h"

#include <cstdint>
#include <cstring>
#include <utility>

#include "BinaryImage.h"
#include "LocalPeaks.h"

namespace imageproc {
namespace {
uint32_t* sweepColumn(uint32_t* pSqd, const int step, const int height) {
  // (d + 1)^2 = d^2 + 2d + 1
  uint32_t b = 1;  // 2d + 1 in the above formula.
  for (int todo = height - 1; todo > 0; --todo) {
    const uint32_t sqd = *pSqd + b;
    pSqd += step;
    if (*pSqd > sqd) {
      *pSqd = sqd;
      b += 2;
    } else {
      b = 1;
    }
  }
  return pSqd;
}

inline int64_t parabolaIntersection(const uint32_t* line, const int x1, const int x2) {
  // Done in signed 64-bit arithmetic: mixing int with the uint32_t
  // line[] values would make the whole expression unsigned, turning
  // a legitimately negative intermediate result into a huge positive
  // one, and x * x alone overflows an int for very wide images.
  int64_t w = (int64_t(x2) * x2 + int64_t(line[x2])) - (int64_t(x1) * x1 + int64_t(line[x1]));
  w /= int64_t(x2 - x1) << 1;
  return w + 1;
}
}  // namespace

// Note that -1 is an implementation detail.
// It exists to make sure INF_DIST + 1 doesn't overflow.
const uint32_t SEDM::INF_DIST = ~uint32_t(0) - 1;

SEDM::SEDM() noexcept : m_plainData(nullptr), m_size(), m_stride(0) {}

SEDM::SEDM(const BinaryImage& image, const DistType distType, const Borders borders)
    : m_plainData(nullptr), m_size(image.size()), m_stride(0) {
  if (image.isNull()) {
    return;
  }

  const int width = m_size.width();
  const int height = m_size.height();

  // The multiplication is done in size_t to avoid an int overflow for large images.
  m_data.resize(static_cast<size_t>(width + 2) * static_cast<size_t>(height + 2), INF_DIST);
  m_stride = width + 2;
  m_plainData = &m_data[0] + m_stride + 1;

  if (borders & DIST_TO_TOP_BORDER) {
    memset(&m_data[0], 0, m_stride * sizeof(m_data[0]));
  }
  if (borders & DIST_TO_BOTTOM_BORDER) {
    memset(&m_data[m_data.size() - m_stride], 0, m_stride * sizeof(m_data[0]));
  }
  if (borders & (DIST_TO_LEFT_BORDER | DIST_TO_RIGHT_BORDER)) {
    const int last = m_stride - 1;
    uint32_t* line = &m_data[0];
    for (int todo = height + 2; todo > 0; --todo) {
      if (borders & DIST_TO_LEFT_BORDER) {
        line[0] = 0;
      }
      if (borders & DIST_TO_RIGHT_BORDER) {
        line[last] = 0;
      }
      line += m_stride;
    }
  }

  uint32_t initial_distance[2];
  if (distType == DIST_TO_WHITE) {
    initial_distance[0] = 0;         // white
    initial_distance[1] = INF_DIST;  // black
  } else {
    initial_distance[0] = INF_DIST;  // white
    initial_distance[1] = 0;         // black
  }

  uint32_t* pDist = m_plainData;
  const uint32_t* imgLine = image.data();
  const int imgStride = image.wordsPerLine();
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x, ++pDist) {
      uint32_t word = imgLine[x >> 5];
      word >>= 31 - (x & 31);
      *pDist = initial_distance[word & 1];
    }
    pDist += 2;
    imgLine += imgStride;
  }

  processColumns();
  processRows();
}

SEDM::SEDM(const SEDM& other)
    : m_data(other.m_data), m_plainData(nullptr), m_size(other.m_size), m_stride(other.m_stride) {
  if (!m_size.isEmpty()) {
    m_plainData = &m_data[0] + m_stride + 1;
  }
}

SEDM::SEDM(SEDM&& other) noexcept
    : m_data(std::move(other.m_data)),
      m_plainData(std::exchange(other.m_plainData, nullptr)),
      m_size(std::exchange(other.m_size, QSize())),
      m_stride(std::exchange(other.m_stride, 0)) {}

SEDM& SEDM::operator=(const SEDM& other) {
  SEDM(other).swap(*this);
  return *this;
}

SEDM& SEDM::operator=(SEDM&& other) noexcept {
  if (this != &other) {
    m_data = std::move(other.m_data);
    m_plainData = std::exchange(other.m_plainData, nullptr);
    m_size = std::exchange(other.m_size, QSize());
    m_stride = std::exchange(other.m_stride, 0);
  }
  return *this;
}

void SEDM::swap(SEDM& other) noexcept {
  m_data.swap(other.m_data);
  std::swap(m_plainData, other.m_plainData);
  std::swap(m_size, other.m_size);
  std::swap(m_stride, other.m_stride);
}

BinaryImage SEDM::findPeaksDestructive() {
  if (m_size.isEmpty()) {
    return BinaryImage();
  }
  return detail::findLocalPeaks<uint32_t>(m_data.data(), m_size.width(), m_size.height(), 1, 1, 0);
}

inline uint32_t SEDM::distSq(const int x1, const int x2, const uint32_t dySq) {
  if (dySq == INF_DIST) {
    return INF_DIST;
  }
  // Computed in 64 bits: for large images dx * dx alone overflows an int,
  // and the sum overflows a uint32_t. A wrapped-around value would look like
  // a very short distance and silently corrupt the transform, so we saturate
  // to INF_DIST instead.
  const int64_t dx = int64_t(x1) - int64_t(x2);
  const uint64_t sq = uint64_t(dx * dx) + uint64_t(dySq);
  return (sq >= uint64_t(INF_DIST)) ? INF_DIST : static_cast<uint32_t>(sq);
}

void SEDM::processColumns() {
  const int width = m_size.width() + 2;
  const int height = m_size.height() + 2;

  uint32_t* pSqd = &m_data[0];
  for (int x = 0; x < width; ++x, ++pSqd) {
    pSqd = sweepColumn(pSqd, width, height);
    pSqd = sweepColumn(pSqd, -width, height);
  }
}  // SEDM::processColumns

int SEDM::buildRowEnvelope(const uint32_t* line, const int width, int* s, int* t) {
  int q = 0;
  s[0] = 0;
  t[0] = 0;
  for (int x = 1; x < width; ++x) {
    while (q >= 0 && distSq(t[q], s[q], line[s[q]]) > distSq(t[q], x, line[x])) {
      --q;
    }

    if (q < 0) {
      q = 0;
      s[0] = x;
      continue;
    }

    const int x2 = s[q];
    if ((line[x] != INF_DIST) && (line[x2] != INF_DIST)) {
      const int64_t w = parabolaIntersection(line, x2, x);
      // The unsigned comparison also rejects negative values of w.
      if (uint64_t(w) < uint64_t(width)) {
        ++q;
        s[q] = x;
        t[q] = static_cast<int>(w);
      }
    }
  }
  return q;
}

void SEDM::processRows() {
  const int width = m_size.width() + 2;
  const int height = m_size.height() + 2;

  std::vector<int> s(width, 0);
  std::vector<int> t(width, 0);
  std::vector<uint32_t> rowCopy(width, 0);

  uint32_t* line = &m_data[0];
  for (int y = 0; y < height; ++y, line += width) {
    int q = buildRowEnvelope(line, width, &s[0], &t[0]);
    memcpy(&rowCopy[0], line, width * sizeof(*line));

    for (int x = width - 1; x >= 0; --x) {
      const int x2 = s[q];
      line[x] = distSq(x, x2, rowCopy[x2]);
      if (x == t[q]) {
        --q;
      }
    }
  }
}  // SEDM::processRows
}  // namespace imageproc
