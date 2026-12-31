// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Copyright (C) 2002,2003  Ricardo Fabbri <rfabbri@if.sc.usp.br>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SEDM.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>

#include "BinaryImage.h"
#include "LocalPeaks.h"
#include "ParallelFor.h"

namespace imageproc {
namespace {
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

  const uint32_t* const imgBase = image.data();
  const int imgStride = image.wordsPerLine();
  const int distStride = m_stride;
  uint32_t* const plainData = m_plainData;
  parallelFor(height, [&](const int yBegin, const int yEnd) {
    for (int y = yBegin; y < yEnd; ++y) {
      const uint32_t* const imgLine = imgBase + static_cast<size_t>(y) * static_cast<size_t>(imgStride);
      uint32_t* const pDist = plainData + static_cast<size_t>(y) * static_cast<size_t>(distStride);
      for (int x = 0; x < width; ++x) {
        uint32_t word = imgLine[x >> 5];
        word >>= 31 - (x & 31);
        pDist[x] = initial_distance[word & 1];
      }
    }
  });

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
  if (height <= 1) {
    return;
  }

  constexpr int kTileWidth = 64;
  uint32_t* const data = m_data.data();
  // Sweep horizontal strips row-by-row so memory accesses stay contiguous in cache
  // instead of striding vertically by the full image width on every pixel.
  parallelFor(
      width,
      [&](const int xBegin, const int xEnd) {
        std::array<uint32_t, kTileWidth> b{};
        for (int tileX = xBegin; tileX < xEnd; tileX += kTileWidth) {
          const int tileW = std::min(kTileWidth, xEnd - tileX);

          // Forward pass (top to bottom): (d + 1)^2 = d^2 + 2d + 1.
          std::fill_n(b.data(), tileW, uint32_t(1));
          uint32_t* row = data + tileX;
          for (int y = 0; y < height - 1; ++y, row += width) {
            uint32_t* const nextRow = row + width;
            for (int c = 0; c < tileW; ++c) {
              const uint32_t sqd = row[c] + b[c];
              if (nextRow[c] > sqd) {
                nextRow[c] = sqd;
                b[c] += 2;
              } else {
                b[c] = 1;
              }
            }
          }

          // Backward pass (bottom to top).
          std::fill_n(b.data(), tileW, uint32_t(1));
          for (int y = height - 1; y > 0; --y, row -= width) {
            uint32_t* const prevRow = row - width;
            for (int c = 0; c < tileW; ++c) {
              const uint32_t sqd = row[c] + b[c];
              if (prevRow[c] > sqd) {
                prevRow[c] = sqd;
                b[c] += 2;
              } else {
                b[c] = 1;
              }
            }
          }
        }
      },
      kTileWidth);
}  // SEDM::processColumns

int SEDM::buildRowEnvelope(std::span<const uint32_t> line, std::span<int> s, std::span<int> t) {
  const int width = static_cast<int>(line.size());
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
      const int64_t w = parabolaIntersection(line.data(), x2, x);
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

  uint32_t* const data = m_data.data();
  parallelFor(height, [&](const int yBegin, const int yEnd) {
    std::vector<int> s(static_cast<size_t>(width), 0);
    std::vector<int> t(static_cast<size_t>(width), 0);
    std::vector<uint32_t> rowCopy(static_cast<size_t>(width), 0);

    for (int y = yBegin; y < yEnd; ++y) {
      uint32_t* const line = data + static_cast<size_t>(y) * static_cast<size_t>(width);
      int q = buildRowEnvelope({line, static_cast<size_t>(width)}, s, t);
      memcpy(rowCopy.data(), line, static_cast<size_t>(width) * sizeof(*line));

      for (int x = width - 1; x >= 0; --x) {
        const int x2 = s[q];
        line[x] = distSq(x, x2, rowCopy[x2]);
        if (x == t[q]) {
          --q;
        }
      }
    }
  });
}  // SEDM::processRows
}  // namespace imageproc
