// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Despeckle.h"

#include <BinaryImage.h>
#include <ConnectivityMap.h>
#include <SimdDispatch.h>

#include <QImage>
#include <QRect>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <type_traits>
#include <vector>

#if SCANTAILOR_X86_64
#include <emmintrin.h>
#include <xmmintrin.h>
#endif

#include "DebugImages.h"
#include "Dpi.h"
#include "FastQueue.h"
#include "ImageSizeLimit.h"
#include "TaskStatus.h"

/**
 * \file
 * Despeckling removes small connected components (8-connected) that are not near text:
 * \li A component at least \c bigSize wide or high is kept for sure.
 * \li A component of fewer than \c minArea pixels is removed for sure.
 * \li Any other component c is kept if it is near a kept component n: their gap, the distance
 *     between their nearest pixels, is at most reach(c) = min(k * sqrt(area(c)), maxReach), and
 *     area(n) >= minParentRatio * area(c). This spreads from the big components over neighbouring
 *     components, so chains such as dot leaders are kept as a whole.
 * \li Next to a big component outside the area of the text lines and on no line itself, such as a
 *     clump of dirt at the edge of the page, the reach is shorter.
 * \li If n is a letter on a line of text, c must also sit where marks of text sit relative to that
 *     line: on the baseline, above the letter, or the like (see sitsLikeAMark()). This removes
 *     specks right next to letters, which are as near as any dot of an i.
 *
 * Neighbours are components whose Voronoi regions touch. A component that is cut off from kept ones
 * by others (e.g. by a row of specks) looks up the nearest pixel of a big and of any kept component
 * instead; from what that keeps, the spreading goes on.
 *
 * The sizes are in millimetres; only the factors k and minParentRatio are without unit. The values
 * of the levels were chosen with the benchmark of the dev tool despeckle_compare ("bench").
 */

using namespace imageproc;

namespace {
struct Settings {
  int bigSize;              // px
  uint32_t minArea;         // px
  double reachPerSqrtArea;  // k
  double maxReach;          // px
  double minParentRatio;

  static Settings get(double level, const Dpi& dpi);
};

// The meaning of the levels, in millimetres: CAUTIOUS, NORMAL and AGGRESSIVE are 1, 2 and 3; the
// level slider goes from 0.5 to 3.5. Between and beyond the rows the values are linear in the level.
struct LevelRow {
  double level;
  double bigSizeMm;
  double minAreaMm2;
  double reachPerSqrtArea;
  double maxReachMm;
  double minParentRatio;
};

const LevelRow kLevelTable[] = {
    {1, 0.593, 0.008, 10, 4.5, 0.125},
    {2, 1.016, 0.015, 8, 3.5, 0.35},
    {3, 1.439, 0.02, 7, 3.0, 0.4},
};

Settings Settings::get(const double level, const Dpi& dpi) {
  const double safeLevel = std::isfinite(level) ? std::clamp(level, 0.0, 10.0) : 1.0;
  // The pair of rows to interpolate between (or extrapolate beyond).
  const LevelRow& a = (safeLevel < kLevelTable[1].level) ? kLevelTable[0] : kLevelTable[1];
  const LevelRow& b = (safeLevel < kLevelTable[1].level) ? kLevelTable[1] : kLevelTable[2];
  const double t = (safeLevel - a.level) / (b.level - a.level);
  const auto lerp = [t](const double from, const double to) { return std::max(0.0, from + t * (to - from)); };

  const double pxPerMm = std::clamp(std::min(dpi.horizontal(), dpi.vertical()) / 25.4, 0.0,
                                    static_cast<double>(ImageSizeLimit::MAX_SIDE));
  Settings settings{};
  const double bigSize
      = std::clamp(lerp(a.bigSizeMm, b.bigSizeMm) * pxPerMm, 1.0, static_cast<double>(ImageSizeLimit::MAX_SIDE));
  const double minArea = std::clamp(lerp(a.minAreaMm2, b.minAreaMm2) * pxPerMm * pxPerMm, 0.0,
                                    static_cast<double>(ImageSizeLimit::MAX_PIXELS));
  settings.bigSize = std::max(1, static_cast<int>(std::lround(bigSize)));
  settings.minArea = static_cast<uint32_t>(std::lround(minArea));
  settings.reachPerSqrtArea = lerp(a.reachPerSqrtArea, b.reachPerSqrtArea);
  settings.maxReach = lerp(a.maxReachMm, b.maxReachMm) * pxPerMm;
  settings.minParentRatio = lerp(a.minParentRatio, b.minParentRatio);
  return settings;
}

double levelValue(const Despeckle::Level level) {
  switch (level) {
    case Despeckle::CAUTIOUS:
      return 1;
    case Despeckle::NORMAL:
      return 2;
    case Despeckle::AGGRESSIVE:
      return 3;
  }
  return 2;
}

struct Component {
  enum State : uint8_t { CANDIDATE, KEPT, REMOVED };

  uint32_t area = 0;
  int left = std::numeric_limits<int>::max();
  int top = std::numeric_limits<int>::max();
  int right = std::numeric_limits<int>::min();
  int bottom = std::numeric_limits<int>::min();
  State state = CANDIDATE;

  void addRun(const int xStart, const int xEnd, const int y) {
    area += static_cast<uint32_t>(xEnd - xStart + 1);
    left = std::min(left, xStart);
    top = std::min(top, y);
    right = std::max(right, xEnd);
    bottom = std::max(bottom, y);
  }

  int width() const { return right - left + 1; }

  int height() const { return bottom - top + 1; }

  bool isBig(const int bigSize) const { return (width() >= bigSize) || (height() >= bigSize); }
};

// Iterates over maximal horizontal black runs [xStart, xEnd] (inclusive) in one MSB-first 32-bit-word row.
template <typename Fn>
void forEachBinaryRun(const uint32_t* const src, const int width, Fn&& fn) {
  const int numWords = (width + 31) >> 5;
  const int lastWord = numWords - 1;
  const int rem = width & 31;
  const uint32_t lastMask = (rem == 0) ? ~uint32_t(0) : (~uint32_t(0) << (32 - rem));

  const auto readWord = [src, lastWord, lastMask](const int w) -> uint32_t {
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
      const int zeroes = std::countl_zero(word);
      bit += zeroes;
      word <<= zeroes;
      const int runStart = (w << 5) + bit;
      const int ones = std::countl_zero(~word);
      if (bit + ones < 32) {
        fn(runStart, runStart + ones - 1);
        bit += ones;
        word <<= ones;
      } else {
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
              const int leadOnes = std::countl_zero(~nextWord);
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

// Compact open-addressing hash map for (lesserLabel, greaterLabel) -> min squared Voronoi gap.
// Valid component labels are >= 1, so key == 0 marks empty slots.
class VoronoiGapMap {
 public:
  struct Entry {
    uint64_t key = 0;
    uint32_t gapSq = 0;
  };

  VoronoiGapMap() {
    m_entries.resize(1024);
    m_mask = m_entries.size() - 1;
  }

  void updateMin(const uint64_t key, const uint32_t gapSq) {
    if ((m_size + 1) * 10 >= m_entries.size() * 7) {
      grow();
    }
    size_t idx = hash(key) & m_mask;
    while (true) {
      Entry& e = m_entries[idx];
      if (e.key == 0) {
        e.key = key;
        e.gapSq = gapSq;
        ++m_size;
        return;
      }
      if (e.key == key) {
        if (gapSq < e.gapSq) {
          e.gapSq = gapSq;
        }
        return;
      }
      idx = (idx + 1) & m_mask;
    }
  }

  const std::vector<Entry>& entries() const { return m_entries; }

 private:
  static size_t hash(const uint64_t key) { return static_cast<size_t>((key * 11400714819323198485ULL) >> 32); }

  void grow() {
    std::vector<Entry> old;
    old.swap(m_entries);
    m_entries.resize(old.size() * 2);
    m_mask = m_entries.size() - 1;
    for (const Entry& e : old) {
      if (e.key != 0) {
        size_t idx = hash(e.key) & m_mask;
        while (m_entries[idx].key != 0) {
          idx = (idx + 1) & m_mask;
        }
        m_entries[idx] = e;
      }
    }
  }

  std::vector<Entry> m_entries;
  size_t m_mask = 0;
  size_t m_size = 0;
};

/**
 * For every pixel, the nearest pixel of a component in a label map (its seed): the seed's label and
 * the vector to it. Two passes over the image, each scanning every line both ways (8SSEDT after
 * Danielsson): nearly exact; in rare configurations a pixel gets a seed a fraction of a pixel
 * farther than the nearest one.
 *
 * The vectors fit in int16_t: pages are at most ImageSizeLimit::MAX_SIDE pixels wide and high, so a
 * seed is at most MAX_SIDE - 1 pixels away.
 */
class NearestSeedMap {
  static_assert(ImageSizeLimit::MAX_SIDE - 1 <= std::numeric_limits<int16_t>::max(), "the vectors need a larger type");

 public:
  // 8 bytes, as there is one per pixel of the page: the squared distance is computed when needed.
  // Trivially default-constructible so allocating the reusable buffer does not zero the interior
  // before build() overwrites every cell.
  struct Cell {
    uint32_t label;  // 0: no seed found
    int16_t dx;      // seed minus pixel
    int16_t dy;

    static constexpr Cell empty() { return Cell{0, 0, 0}; }

    uint32_t distSq() const { return uint32_t(dx * dx) + uint32_t(dy * dy); }
  };
  static_assert(sizeof(Cell) == 8, "Cell must stay compact (8 bytes per pixel)");
  static_assert(std::is_trivially_default_constructible_v<Cell>, "Cell must stay trivially default-constructible");

  NearestSeedMap() = default;

  // The pixels of 'labels' inside 'roi' whose label passes 'isSeed' are the seeds. A padding of one
  // pixel around the ROI, without seeds, saves border checks. Every cell is overwritten on build().
  template <typename IsSeed>
  void build(const ConnectivityMap& labels, const QRect& roi, const IsSeed& isSeed) {
    m_width = roi.width();
    m_height = roi.height();
    m_stride = m_width + 2;
    if ((m_width <= 0) || (m_height <= 0)) {
      return;
    }
    const size_t total = size_t(m_stride) * size_t(m_height + 2);
    if (!m_cells || (m_capacity < total)) {
      m_cells.reset();
      m_capacity = 0;
      m_cells.reset(new Cell[total]);
      m_capacity = total;
    }

    const int s = m_stride;
    if (m_rowSq.size() < static_cast<size_t>(s)) {
      m_rowSq.resize(static_cast<size_t>(s));
      m_vertSq.resize(static_cast<size_t>(s));
    }
    // Explicitly initialize the top and bottom 1-pixel borders on every build so no stale seed
    // can survive buffer reuse. Left and right borders are initialized per row inside the sweep.
    std::fill_n(m_cells.get(), size_t(s), Cell::empty());
    std::fill_n(m_cells.get() + size_t(m_height + 1) * size_t(s), size_t(s), Cell::empty());
    const int maxSeedY = sweepForward(labels, roi, isSeed);
    if (maxSeedY >= 0) {
      sweepBackward(maxSeedY);
    }
  }

  template <typename IsSeed>
  void build(const ConnectivityMap& labels, const IsSeed& isSeed) {
    build(labels, QRect(QPoint(0, 0), labels.size()), isSeed);
  }

  void clear() {
    m_cells.reset();
    m_rowSq.clear();
    m_vertSq.clear();
    m_bestVert.clear();
    m_bestVertSq.clear();
    m_capacity = 0;
    m_width = 0;
    m_height = 0;
    m_stride = 0;
  }

  int width() const { return m_width; }

  int height() const { return m_height; }

  const Cell& at(const int x, const int y) const { return m_cells[size_t(y + 1) * m_stride + x + 1]; }

  const Cell* row(const int y) const { return m_cells.get() + size_t(y + 1) * size_t(m_stride) + 1; }

  QImage visualized() const {
    QImage image(m_width, m_height, QImage::Format_RGB32);
    for (int y = 0; y < m_height; ++y) {
      for (int x = 0; x < m_width; ++x) {
        const uint32_t label = at(x, y).label;
        image.setPixel(x, y, (label == 0) ? 0xffffffu : (0xff000000u | (label * 2654435761u >> 8)));
      }
    }
    return image;
  }

 private:
  // Greater than max valid squared distance 2 * 32767^2 = 0x7FFE0002, and small enough that
  // adding +-2 * dx + 1 never wraps around uint32_t.
  static constexpr uint32_t kNoSeed = 0xC0000000u;

  Cell* origin() { return m_cells.get() + m_stride + 1; }

  template <typename IsSeed>
  int sweepForward(const ConnectivityMap& labels, const QRect& roi, const IsSeed& isSeed) {
    const int s = m_stride;
    uint32_t* const curRowSq = m_rowSq.data();
    uint32_t* const vertSq = m_vertSq.data();
    std::fill_n(vertSq, static_cast<size_t>(s), kNoSeed);

    const uint32_t* labelLine = labels.data() + static_cast<ptrdiff_t>(roi.top()) * labels.stride() + roi.left();
    const int labelStride = labels.stride();

    // Pass 1 (top to bottom): precompute best-of-3 from the row above (no multiplies), overlay seeds,
    // then run L->R and R->L horizontal sweeps. Exact tie-break order: left > upLeft > upMid > upRight.
    bool prevRowHasSeed = false;
    int maxSeedY = -1;
    for (int y = 0; y < m_height; ++y, labelLine += labelStride) {
      Cell* const cells = origin() + size_t(y) * size_t(s);
      cells[-1] = Cell::empty();
      cells[m_width] = Cell::empty();

      if (!prevRowHasSeed) {
        bool rowHasSeed = false;
        for (int x = 0; x < m_width; ++x) {
          const uint32_t label = labelLine[x];
          if ((label != 0) && isSeed(label)) {
            rowHasSeed = true;
            maxSeedY = y;
            cells[x] = Cell{label, 0, 0};
            curRowSq[x] = 0;
          } else {
            cells[x] = Cell::empty();
            curRowSq[x] = kNoSeed;
          }
        }
        if (!rowHasSeed) {
          std::fill_n(vertSq + 1, static_cast<size_t>(m_width), kNoSeed);
          continue;
        }
        prevRowHasSeed = true;
      } else {
        computeBestVerticalRow<-1>(cells, cells - s, vertSq, curRowSq, m_width);
        for (int x = 0; x < m_width; ++x) {
          const uint32_t label = labelLine[x];
          if ((label != 0) && isSeed(label)) {
            maxSeedY = y;
            cells[x] = Cell{label, 0, 0};
            curRowSq[x] = 0;
          }
        }
      }
      propagateForwardRow(cells, curRowSq, vertSq);
    }
    return maxSeedY;
  }

  void propagateForwardRow(Cell* cells, uint32_t* curRowSq, uint32_t* vertSq) const {
    uint32_t lLabel = 0;
    int32_t lDx = 0;
    int32_t lDy = 0;
    uint32_t lSq = kNoSeed;
    for (int x = 0; x < m_width; ++x) {
      const uint32_t cSq = curRowSq[x];
      if (cSq == 0) {
        lLabel = cells[x].label;
        lDx = 0;
        lDy = 0;
        lSq = 0;
        continue;
      }
      if (lLabel != 0) {
        const uint32_t offerSq = lSq + uint32_t(1 - 2 * lDx);
        if (offerSq <= cSq) {
          --lDx;
          lSq = offerSq;
          cells[x] = Cell{lLabel, int16_t(lDx), int16_t(lDy)};
          curRowSq[x] = lSq;
          continue;
        }
      }
      lLabel = cells[x].label;
      lDx = cells[x].dx;
      lDy = cells[x].dy;
      lSq = cSq;
    }

    uint32_t rLabel = 0;
    int32_t rDx = 0;
    int32_t rDy = 0;
    uint32_t rSq = kNoSeed;
    for (int x = m_width - 1; x >= 0; --x) {
      uint32_t cLabel = cells[x].label;
      int32_t cDx = cells[x].dx;
      int32_t cDy = cells[x].dy;
      uint32_t cSq = curRowSq[x];
      if (rLabel != 0) {
        const uint32_t offerSq = rSq + uint32_t(2 * rDx + 1);
        if (offerSq < cSq) {
          cLabel = rLabel;
          cDx = rDx + 1;
          cDy = rDy;
          cSq = offerSq;
          cells[x] = Cell{cLabel, int16_t(cDx), int16_t(cDy)};
        }
      }
      vertSq[x + 1] = (cLabel != 0) ? (cSq + uint32_t(1 - 2 * cDy)) : kNoSeed;
      rLabel = cLabel;
      rDx = cDx;
      rDy = cDy;
      rSq = cSq;
    }
  }

  void sweepBackward(const int maxSeedY) {
    const int s = m_stride;
    uint32_t* const curRowSq = m_rowSq.data();
    uint32_t* const vertSq = m_vertSq.data();
    // Pass 2 (bottom to top): rows strictly below maxSeedY have no seeds at or below them, so
    // Pass 2 cannot improve them. Exact tie-break order: cur > right > downRight > downMid > downLeft, then left.
    std::fill_n(vertSq, static_cast<size_t>(s), kNoSeed);
    const Cell* const lowest = row(maxSeedY);
    for (int x = 0; x < m_width; ++x) {
      const Cell& c = lowest[x];
      if (c.label != 0) {
        const int32_t dx = c.dx;
        const int32_t dy = c.dy;
        const uint32_t sq = uint32_t(dx * dx + dy * dy);
        vertSq[x + 1] = sq + uint32_t(2 * dy + 1);
      } else {
        vertSq[x + 1] = kNoSeed;
      }
    }
    for (int y = maxSeedY - 1; y >= 0; --y) {
      Cell* const cells = origin() + size_t(y) * size_t(s);
      const Cell* const nextRow = cells + s;
      // Store best-of-3 from nextRow in m_bestVert cells & m_bestVertSq (separate from cells).
      if (m_bestVert.size() < static_cast<size_t>(m_width)) {
        m_bestVert.resize(static_cast<size_t>(m_width));
        m_bestVertSq.resize(static_cast<size_t>(m_width));
      }
      computeBestVerticalRow<1>(m_bestVert.data(), nextRow, vertSq, m_bestVertSq.data(), m_width);
      computeOrigSqRow(cells, curRowSq, m_width);
      propagateBackwardRow(cells, curRowSq, vertSq);
    }
  }

  void propagateBackwardRow(Cell* cells, uint32_t* curRowSq, uint32_t* vertSq) const {
    uint32_t rLabel = 0;
    int32_t rDx = 0;
    int32_t rDy = 0;
    uint32_t rSq = kNoSeed;
    for (int x = m_width - 1; x >= 0; --x) {
      const uint32_t origSq = curRowSq[x];
      uint32_t bestLabel = cells[x].label;
      int32_t bestDx = cells[x].dx;
      int32_t bestDy = cells[x].dy;
      uint32_t bestSq = origSq;
      if (origSq != 0) {
        if (rLabel != 0) {
          const uint32_t offerSq = rSq + uint32_t(2 * rDx + 1);
          if (offerSq < bestSq) {
            bestLabel = rLabel;
            bestDx = rDx + 1;
            bestDy = rDy;
            bestSq = offerSq;
          }
        }
        const uint32_t downSq = m_bestVertSq[x];
        if (downSq < bestSq) {
          const Cell& d = m_bestVert[x];
          bestLabel = d.label;
          bestDx = d.dx;
          bestDy = d.dy;
          bestSq = downSq;
        }
        if (bestSq < origSq) {
          cells[x] = Cell{bestLabel, int16_t(bestDx), int16_t(bestDy)};
          curRowSq[x] = bestSq;
        }
      }
      rLabel = bestLabel;
      rDx = bestDx;
      rDy = bestDy;
      rSq = bestSq;
    }

    uint32_t lLabel = 0;
    int32_t lDx = 0;
    int32_t lDy = 0;
    uint32_t lSq = kNoSeed;
    for (int x = 0; x < m_width; ++x) {
      uint32_t cLabel = cells[x].label;
      int32_t cDx = cells[x].dx;
      int32_t cDy = cells[x].dy;
      uint32_t cSq = curRowSq[x];
      if (lLabel != 0) {
        const uint32_t offerSq = lSq + uint32_t(1 - 2 * lDx);
        if (offerSq < cSq) {
          cLabel = lLabel;
          cDx = lDx - 1;
          cDy = lDy;
          cSq = offerSq;
          cells[x] = Cell{cLabel, int16_t(cDx), int16_t(cDy)};
        }
      }
      vertSq[x + 1] = (cLabel != 0) ? (cSq + uint32_t(2 * cDy + 1)) : kNoSeed;
      lLabel = cLabel;
      lDx = cDx;
      lDy = cDy;
      lSq = cSq;
    }
  }

  static void computeOrigSqRow(const Cell* const cells, uint32_t* const outSq, const int width) {
    int x = 0;
#if SCANTAILOR_X86_64
    const __m128i zero = _mm_setzero_si128();
    const __m128i noSeed = _mm_set1_epi32(static_cast<int32_t>(kNoSeed));
    for (; x <= width - 4; x += 4) {
      const __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(cells + x));
      const __m128i v1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(cells + x + 2));
      const __m128i labels = _mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(v0), _mm_castsi128_ps(v1), 0x88));
      const __m128i dxdy = _mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(v0), _mm_castsi128_ps(v1), 0xDD));
      const __m128i sq = _mm_madd_epi16(dxdy, dxdy);
      const __m128i empty = _mm_cmpeq_epi32(labels, zero);
      const __m128i res = _mm_or_si128(_mm_and_si128(empty, noSeed), _mm_andnot_si128(empty, sq));
      _mm_storeu_si128(reinterpret_cast<__m128i*>(outSq + x), res);
    }
#endif
    for (; x < width; ++x) {
      const uint32_t lbl = cells[x].label;
      const int32_t dx = cells[x].dx;
      const int32_t dy = cells[x].dy;
      outSq[x] = (lbl != 0) ? uint32_t(dx * dx + dy * dy) : kNoSeed;
    }
  }

  // Computes best-of-3 vertical candidates from 'srcRow' at offset Oy (-1 or +1) into 'dstCells' / 'dstSq'.
  // Tie-breaking matches original offer order:
  //   Oy == -1: upLeft  > upMid   > upRight
  //   Oy == +1: downRight > downMid > downLeft
  template <int Oy>
  static void computeBestVerticalRow(Cell* const dstCells,
                                     const Cell* const srcRow,
                                     const uint32_t* const vertSq,
                                     uint32_t* const dstSq,
                                     const int width) {
    constexpr int kFirstOx = (Oy < 0) ? -1 : 1;
    constexpr int kThirdOx = -kFirstOx;

    int x = 0;
#if SCANTAILOR_X86_64
    const __m128i one = _mm_set1_epi32(1);
    const __m128i signBit = _mm_set1_epi32(static_cast<int32_t>(0x80000000u));
    const __m128i noSeed = _mm_set1_epi32(static_cast<int32_t>(kNoSeed));
    const __m128i vFirstOx = _mm_set1_epi32(kFirstOx);
    const __m128i vThirdOx = _mm_set1_epi32(kThirdOx);
    const __m128i vOy = _mm_set1_epi32(Oy);
    const __m128i low16 = _mm_set1_epi32(0xFFFF);

    const auto load4 = [](const Cell* const ptr, __m128i& labels, __m128i& dx, __m128i& dy) {
      const __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ptr));
      const __m128i v1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ptr + 2));
      labels = _mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(v0), _mm_castsi128_ps(v1), 0x88));
      const __m128i dxdy = _mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(v0), _mm_castsi128_ps(v1), 0xDD));
      dx = _mm_srai_epi32(_mm_slli_epi32(dxdy, 16), 16);
      dy = _mm_srai_epi32(dxdy, 16);
    };
    const auto selectMasked = [](const __m128i mask, const __m128i a, const __m128i b) {
      return _mm_or_si128(_mm_and_si128(mask, a), _mm_andnot_si128(mask, b));
    };

    for (; x <= width - 4; x += 4) {
      __m128i lbl0, dx0, dy0;
      __m128i lbl1, dx1, dy1;
      __m128i lbl2, dx2, dy2;
      load4(srcRow + x + kFirstOx, lbl0, dx0, dy0);
      load4(srcRow + x, lbl1, dx1, dy1);
      load4(srcRow + x + kThirdOx, lbl2, dx2, dy2);

      const __m128i vsq0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(vertSq + x + 1 + kFirstOx));
      const __m128i vsq1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(vertSq + x + 1));
      const __m128i vsq2 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(vertSq + x + 1 + kThirdOx));

      const __m128i delta0
          = (kFirstOx < 0) ? _mm_sub_epi32(one, _mm_slli_epi32(dx0, 1)) : _mm_add_epi32(_mm_slli_epi32(dx0, 1), one);
      const __m128i delta2
          = (kThirdOx < 0) ? _mm_sub_epi32(one, _mm_slli_epi32(dx2, 1)) : _mm_add_epi32(_mm_slli_epi32(dx2, 1), one);

      // Mask empty cells back to kNoSeed so they never beat another empty cell after +1.
      const __m128i zero = _mm_setzero_si128();
      const __m128i sq0 = selectMasked(_mm_cmpeq_epi32(lbl0, zero), noSeed, _mm_add_epi32(vsq0, delta0));
      const __m128i sq1 = vsq1;
      const __m128i sq2 = selectMasked(_mm_cmpeq_epi32(lbl2, zero), noSeed, _mm_add_epi32(vsq2, delta2));

      __m128i bestSq = sq0;
      __m128i bestLbl = lbl0;
      __m128i bestDx = _mm_add_epi32(dx0, vFirstOx);
      __m128i bestDy = dy0;

      const __m128i m1 = _mm_cmpgt_epi32(_mm_xor_si128(bestSq, signBit), _mm_xor_si128(sq1, signBit));
      bestSq = selectMasked(m1, sq1, bestSq);
      bestLbl = selectMasked(m1, lbl1, bestLbl);
      bestDx = selectMasked(m1, dx1, bestDx);
      bestDy = selectMasked(m1, dy1, bestDy);

      const __m128i m2 = _mm_cmpgt_epi32(_mm_xor_si128(bestSq, signBit), _mm_xor_si128(sq2, signBit));
      bestSq = selectMasked(m2, sq2, bestSq);
      bestLbl = selectMasked(m2, lbl2, bestLbl);
      bestDx = selectMasked(m2, _mm_add_epi32(dx2, vThirdOx), bestDx);
      bestDy = selectMasked(m2, dy2, bestDy);

      const __m128i valid = _mm_xor_si128(_mm_cmpeq_epi32(bestLbl, zero), _mm_set1_epi32(-1));
      bestDx = _mm_and_si128(bestDx, valid);
      bestDy = _mm_and_si128(_mm_add_epi32(bestDy, vOy), valid);
      const __m128i dxdy = _mm_or_si128(_mm_and_si128(bestDx, low16), _mm_slli_epi32(bestDy, 16));

      _mm_storeu_si128(reinterpret_cast<__m128i*>(dstCells + x), _mm_unpacklo_epi32(bestLbl, dxdy));
      _mm_storeu_si128(reinterpret_cast<__m128i*>(dstCells + x + 2), _mm_unpackhi_epi32(bestLbl, dxdy));
      _mm_storeu_si128(reinterpret_cast<__m128i*>(dstSq + x), bestSq);
    }
#endif
    for (; x < width; ++x) {
      uint32_t bestLabel = 0;
      int32_t bestDx = 0;
      int32_t bestDy = 0;
      uint32_t bestSq = kNoSeed;

      const auto offer = [&](const int ox) {
        const Cell& c = srcRow[x + ox];
        if (c.label == 0) {
          return;
        }
        const uint32_t base = vertSq[x + 1 + ox];
        const uint32_t sq = (ox == 0) ? base : (base + uint32_t(1 + 2 * ox * int32_t(c.dx)));
        if (sq < bestSq) {
          bestLabel = c.label;
          bestDx = int32_t(c.dx) + ox;
          bestDy = int32_t(c.dy) + Oy;
          bestSq = sq;
        }
      };

      offer(kFirstOx);
      offer(0);
      offer(kThirdOx);
      dstCells[x] = Cell{bestLabel, int16_t(bestDx), int16_t(bestDy)};
      dstSq[x] = bestSq;
    }
  }

  int m_width = 0;
  int m_height = 0;
  int m_stride = 0;
  size_t m_capacity = 0;
  std::unique_ptr<Cell[]> m_cells;
  std::vector<uint32_t> m_rowSq;
  std::vector<uint32_t> m_vertSq;
  std::vector<Cell> m_bestVert;
  std::vector<uint32_t> m_bestVertSq;
};

class Despeckler {
 public:
  Despeckler(const Settings& settings, const TaskStatus& status, DebugImages* dbg)
      : m_settings(settings), m_status(status), m_dbg(dbg) {}

  void run(BinaryImage& image);

 private:
  struct Edge {
    uint32_t neighbour;
    uint32_t gapSq;
  };

  void measureComponents(const BinaryImage& image);

  void sortOutBigAndTiny(const BinaryImage& image);

  void findNeighbours();

  void recordVoronoiGap(const NearestSeedMap::Cell& cell,
                        const NearestSeedMap::Cell& other,
                        int dx,
                        int dy,
                        VoronoiGapMap& gaps) const;

  VoronoiGapMap collectVoronoiGaps();

  void buildAdjacencyList(const VoronoiGapMap& gaps);

  // The line of text a letter stands on: its baseline and x-height. xHeight == 0: unknown.
  struct TextLine {
    int baseline = 0;
    int xHeight = 0;
  };

  bool isLetterLike(const Component& component) const;

  void buildLetterGrid();

  void findTextArea();

  bool isOffText(uint32_t label);

  const TextLine& lineOf(uint32_t letter);

  bool sitsLikeAMark(uint32_t label, uint32_t parent);

  bool hasPixelsBelow(uint32_t letter, const Component& component, int depth) const;

  bool hasDotBelow(uint32_t label, const TextLine& line) const;

  bool mayKeep(uint32_t label, uint32_t parent, uint64_t gapSq);

  void keep(uint32_t label);

  void spread();

  struct Nearest {
    uint32_t label = 0;
    uint32_t distSq = std::numeric_limits<uint32_t>::max();
  };

  bool preferCandidateBoxes(const QRect& roi) const;
  void scanCandidateBoxes(const QRect& roi, std::span<Nearest> nearest) const;
  void scanSeedRegion(const QRect& roi, std::span<Nearest> nearest) const;

  bool keepNearestToKept(bool onlyBig);

  bool collectReachableCandidates(std::span<const uint8_t> isSeedLabel, QRect& roi);

  bool hasKeptNonBigComponent() const;

  void removeUnkept(BinaryImage& image) const;

  const Settings& m_settings;
  const TaskStatus& m_status;
  DebugImages* m_dbg;
  ConnectivityMap m_cmap;
  NearestSeedMap m_seedMap;
  std::vector<Component> m_components;
  // The neighbours of each component: those of label l are m_edges[m_firstEdge[l] .. m_firstEdge[l + 1]).
  std::vector<size_t> m_firstEdge;
  std::vector<Edge> m_edges;
  FastQueue<uint32_t> m_newlyKept;
  // Letter-like components by the cell of a coarse grid their centre falls in.
  int m_gridCell = 1;
  int m_gridColumns = 0;
  std::vector<std::vector<uint32_t>> m_letterGrid;
  // Per letter-like component, once estimated.
  std::vector<TextLine> m_lines;
  std::vector<bool> m_lineEstimated;
  // Where the lines of text are; empty if there are too few.
  QRect m_textArea;
};

void Despeckler::run(BinaryImage& image) {
  m_cmap = ConnectivityMap(image, CONN8);
  if (m_cmap.maxLabel() == 0) {
    return;
  }
  m_status.throwIfCancelled();

  measureComponents(image);
  sortOutBigAndTiny(image);
  buildLetterGrid();
  findTextArea();
  m_status.throwIfCancelled();

  findNeighbours();
  m_status.throwIfCancelled();

  spread();
  m_status.throwIfCancelled();
  if (keepNearestToKept(true)) {
    spread();
  } else if (!hasKeptNonBigComponent()) {
    // When every kept component is big, onlyBig=false has the exact same seed set.
    m_seedMap.clear();
    m_status.throwIfCancelled();
    removeUnkept(image);
    if (m_dbg) {
      m_dbg->add(image, "despeckled");
    }
    return;
  }
  // Each round costs a distance map of the page; a chain cut off more than three times is rare.
  for (int round = 0; (round < 3) && keepNearestToKept(false); ++round) {
    m_status.throwIfCancelled();
    spread();
  }
  m_seedMap.clear();
  m_status.throwIfCancelled();

  removeUnkept(image);
  if (m_dbg) {
    m_dbg->add(image, "despeckled");
  }
}

void Despeckler::measureComponents(const BinaryImage& image) {
  m_components.assign(m_cmap.maxLabel() + 1, Component());
  const int width = m_cmap.size().width();
  const int height = m_cmap.size().height();
  const uint32_t* line = m_cmap.data();
  const int cmapStride = m_cmap.stride();
  const uint32_t* srcLine = image.data();
  const int srcStride = image.wordsPerLine();
  for (int y = 0; y < height; ++y, line += cmapStride, srcLine += srcStride) {
    forEachBinaryRun(srcLine, width, [&](const int xStart, const int xEnd) {
      const uint32_t lbl = line[xStart];
      if (lbl != 0) {
        m_components[lbl].addRun(xStart, xEnd, y);
      }
    });
  }
}

// Big components are kept, tiny ones removed. The tiny ones also leave the map, so that they don't
// stand between other components when looking for neighbours.
void Despeckler::sortOutBigAndTiny(const BinaryImage& image) {
  bool anyRemoved = false;
  for (uint32_t label = 1; label < m_components.size(); ++label) {
    Component& component = m_components[label];
    if (component.isBig(m_settings.bigSize)) {
      keep(label);
    } else if (component.area < m_settings.minArea) {
      component.state = Component::REMOVED;
      anyRemoved = true;
    }
  }
  if (anyRemoved) {
    const int width = m_cmap.size().width();
    const int height = m_cmap.size().height();
    uint32_t* line = m_cmap.data();
    const int cmapStride = m_cmap.stride();
    const uint32_t* srcLine = image.data();
    const int srcStride = image.wordsPerLine();
    for (int y = 0; y < height; ++y, line += cmapStride, srcLine += srcStride) {
      forEachBinaryRun(srcLine, width, [&](const int xStart, const int xEnd) {
        const uint32_t lbl = line[xStart];
        if ((lbl != 0) && (m_components[lbl].state == Component::REMOVED)) {
          std::fill(line + xStart, line + xEnd + 1, uint32_t(0));
        }
      });
    }
  }
  if (m_dbg) {
    m_dbg->add(m_cmap.visualized(), "components");
  }
}

void Despeckler::recordVoronoiGap(const NearestSeedMap::Cell& cell,
                                  const NearestSeedMap::Cell& other,
                                  const int dx,
                                  const int dy,
                                  VoronoiGapMap& gaps) const {
  if ((cell.label == other.label) || (cell.label == 0) || (other.label == 0)) {
    return;
  }
  const bool bothKept
      = (m_components[cell.label].state == Component::KEPT) && (m_components[other.label].state == Component::KEPT);
  if (bothKept) {
    return;
  }
  const int64_t seedDx = int64_t(cell.dx) - (dx + other.dx);
  const int64_t seedDy = int64_t(cell.dy) - (dy + other.dy);
  const auto gapSq
      = uint32_t(std::min<int64_t>(seedDx * seedDx + seedDy * seedDy, std::numeric_limits<uint32_t>::max()));
  const uint64_t key = (uint64_t(std::min(cell.label, other.label)) << 32) | std::max(cell.label, other.label);
  gaps.updateMin(key, gapSq);
}

VoronoiGapMap Despeckler::collectVoronoiGaps() {
  VoronoiGapMap gaps;  // (lesser label, greater label) -> squared gap
  m_seedMap.build(m_cmap, [](uint32_t) { return true; });
  if (m_dbg) {
    m_dbg->add(m_seedMap.visualized(), "voronoi");
  }
  const int width = m_seedMap.width();
  const int height = m_seedMap.height();
  if ((width <= 0) || (height <= 0)) {
    return gaps;
  }
  const int rightLimit = width - 1;
  // The right and the lower neighbour; the other two see this cell as theirs.
  for (int y = 0; y < height - 1; ++y) {
    const NearestSeedMap::Cell* curRow = m_seedMap.row(y);
    const NearestSeedMap::Cell* nextRow = m_seedMap.row(y + 1);
    for (int x = 0; x < rightLimit; ++x) {
      const NearestSeedMap::Cell& cell = curRow[x];
      if (cell.label == 0) {
        continue;
      }
      const NearestSeedMap::Cell& right = curRow[x + 1];
      if ((cell.label != right.label) && (right.label != 0)) {
        recordVoronoiGap(cell, right, 1, 0, gaps);
      }
      const NearestSeedMap::Cell& down = nextRow[x];
      if ((cell.label != down.label) && (down.label != 0)) {
        recordVoronoiGap(cell, down, 0, 1, gaps);
      }
    }
    const NearestSeedMap::Cell& lastCell = curRow[rightLimit];
    const NearestSeedMap::Cell& lastDown = nextRow[rightLimit];
    if ((lastCell.label != lastDown.label) && (lastCell.label != 0) && (lastDown.label != 0)) {
      recordVoronoiGap(lastCell, lastDown, 0, 1, gaps);
    }
  }
  const NearestSeedMap::Cell* lastRow = m_seedMap.row(height - 1);
  for (int x = 0; x < rightLimit; ++x) {
    const NearestSeedMap::Cell& cell = lastRow[x];
    const NearestSeedMap::Cell& right = lastRow[x + 1];
    if ((cell.label != right.label) && (cell.label != 0) && (right.label != 0)) {
      recordVoronoiGap(cell, right, 1, 0, gaps);
    }
  }
  return gaps;
}

void Despeckler::buildAdjacencyList(const VoronoiGapMap& gaps) {
  // Into adjacency lists, both directions.
  m_firstEdge.assign(m_components.size() + 1, 0);
  for (const auto& e : gaps.entries()) {
    if (e.key != 0) {
      ++m_firstEdge[e.key >> 32];
      ++m_firstEdge[e.key & 0xffffffffu];
    }
  }
  size_t total = 0;
  for (size_t& first : m_firstEdge) {
    const size_t count = first;
    first = total;
    total += count;
  }
  m_edges.resize(total);
  std::vector<size_t> next(m_firstEdge.begin(), m_firstEdge.end() - 1);
  for (const auto& e : gaps.entries()) {
    if (e.key != 0) {
      const auto a = uint32_t(e.key >> 32);
      const auto b = uint32_t(e.key & 0xffffffffu);
      m_edges[next[a]++] = {b, e.gapSq};
      m_edges[next[b]++] = {a, e.gapSq};
    }
  }
}

// Neighbours are components whose Voronoi regions touch. The gap between them is the smallest
// distance between the seeds (nearest component pixels) of two touching cells of their regions.
void Despeckler::findNeighbours() {
  buildAdjacencyList(collectVoronoiGaps());
}

// A big component outside the text and on no line of text, such as a clump of dirt at the edge of
// the page, keeps specks only up to this part of the usual reach.
const double kOffTextReach = 0.4;

bool Despeckler::isOffText(const uint32_t label) {
  const Component& component = m_components[label];
  return component.isBig(m_settings.bigSize) && !m_textArea.isEmpty()
         && !m_textArea.contains((component.left + component.right) / 2, (component.top + component.bottom) / 2)
         && (lineOf(label).xHeight == 0);
}

// Whether a candidate may be kept for being near the kept component 'parent'.
bool Despeckler::mayKeep(const uint32_t label, const uint32_t parent, const uint64_t gapSq) {
  const Component& component = m_components[label];
  const Component& parentComponent = m_components[parent];
  double reachPerSqrtArea = m_settings.reachPerSqrtArea;
  if (isOffText(parent)) {
    reachPerSqrtArea *= kOffTextReach;
  }
  const double reach = std::min(reachPerSqrtArea * std::sqrt(double(component.area)), m_settings.maxReach);
  if (double(gapSq) > reach * reach) {
    return false;
  }
  // Big components count as large enough for anything.
  const bool largeEnoughParent = parentComponent.isBig(m_settings.bigSize)
                                 || (parentComponent.area >= m_settings.minParentRatio * component.area);
  return largeEnoughParent && sitsLikeAMark(label, parent);
}

// Letters as far as the line estimate goes: a component of about the height of letters, from the
// x-height of small print up to a few big ones.
bool Despeckler::isLetterLike(const Component& component) const {
  const int bigSize = m_settings.bigSize;
  return (component.state != Component::REMOVED) && (component.height() * 5 >= bigSize * 3)
         && (component.height() <= 8 * bigSize) && (component.width() <= 8 * bigSize);
}

void Despeckler::buildLetterGrid() {
  m_gridCell = std::max(1, 4 * m_settings.bigSize);
  m_gridColumns = m_cmap.size().width() / m_gridCell + 1;
  const int rows = m_cmap.size().height() / m_gridCell + 1;
  m_letterGrid.assign(size_t(m_gridColumns) * rows, {});
  for (uint32_t label = 1; label < m_components.size(); ++label) {
    const Component& component = m_components[label];
    if (isLetterLike(component)) {
      const int column = (component.left + component.right) / 2 / m_gridCell;
      const int row = (component.top + component.bottom) / 2 / m_gridCell;
      m_letterGrid[size_t(row) * m_gridColumns + column].push_back(label);
    }
  }
  m_lines.assign(m_components.size(), TextLine());
  m_lineEstimated.assign(m_components.size(), false);
}

// The area of the lines of text: the letters on lines, without the outermost percent on each side
// (a few specks may line up by chance), widened by a little.
void Despeckler::findTextArea() {
  std::vector<int> lefts;
  std::vector<int> rights;
  std::vector<int> tops;
  std::vector<int> bottoms;
  for (uint32_t label = 1; label < m_components.size(); ++label) {
    const Component& component = m_components[label];
    if (isLetterLike(component) && (lineOf(label).xHeight > 0)) {
      lefts.push_back(component.left);
      rights.push_back(component.right);
      tops.push_back(component.top);
      bottoms.push_back(component.bottom);
    }
  }
  if (lefts.size() < 20) {
    return;
  }
  const auto percentile = [](std::vector<int>& values, const double fraction) {
    const auto nth = values.begin() + static_cast<ptrdiff_t>(fraction * static_cast<double>(values.size() - 1));
    std::nth_element(values.begin(), nth, values.end());
    return *nth;
  };
  const int margin = 3 * m_settings.bigSize;
  m_textArea = QRect(QPoint(percentile(lefts, 0.01) - margin, percentile(tops, 0.01) - margin),
                     QPoint(percentile(rights, 0.99) + margin, percentile(bottoms, 0.99) + margin));
}

// The line a letter-like component stands on, from the letter-like components within about a
// centimetre to the left and right and a few millimetres up and down: grouped by their bottoms, a
// group of at least three with nearly the same bottom is a line. Its baseline is their median
// bottom, its x-height a low percentile of their heights, as more letters have the x-height than
// ascenders or descenders. The letter's line is the largest one whose baseline runs through the
// letter or along its bottom (so a j or p finds it too).
const Despeckler::TextLine& Despeckler::lineOf(const uint32_t letter) {
  TextLine& result = m_lines[letter];
  if (m_lineEstimated[letter]) {
    return result;
  }
  m_lineEstimated[letter] = true;
  const Component& anchor = m_components[letter];
  if (!isLetterLike(anchor)) {
    return result;
  }

  const int reachX = 10 * m_settings.bigSize;
  const int reachY = 4 * m_settings.bigSize;
  const QRect window(QPoint(anchor.left - reachX, anchor.top - reachY),
                     QPoint(anchor.right + reachX, anchor.bottom + reachY));
  const int rows = int(m_letterGrid.size()) / m_gridColumns;
  std::vector<uint32_t> letters;
  for (int row = std::max(0, window.top() / m_gridCell); row <= std::min(rows - 1, window.bottom() / m_gridCell);
       ++row) {
    for (int column = std::max(0, window.left() / m_gridCell);
         column <= std::min(m_gridColumns - 1, window.right() / m_gridCell); ++column) {
      for (const uint32_t label : m_letterGrid[size_t(row) * m_gridColumns + column]) {
        const Component& other = m_components[label];
        if (window.contains((other.left + other.right) / 2, (other.top + other.bottom) / 2)) {
          letters.push_back(label);
        }
      }
    }
  }
  if (letters.size() < 3) {
    return result;
  }

  std::sort(letters.begin(), letters.end(),
            [this](uint32_t a, uint32_t b) { return m_components[a].bottom < m_components[b].bottom; });
  std::vector<int> heights;
  heights.reserve(letters.size());
  for (const uint32_t label : letters) {
    heights.push_back(m_components[label].height());
  }
  std::nth_element(heights.begin(), heights.begin() + heights.size() / 2, heights.end());
  const int tolerance = std::max(1, heights[heights.size() / 2] / 5);

  size_t bestSize = 0;
  for (size_t first = 0; first < letters.size();) {
    size_t end = first + 1;
    while ((end < letters.size())
           && (m_components[letters[end]].bottom - m_components[letters[first]].bottom <= tolerance)) {
      ++end;
    }
    const size_t size = end - first;
    const int baseline = m_components[letters[first + size / 2]].bottom;
    if ((size >= 3) && (size > bestSize) && (anchor.top < baseline) && (baseline <= anchor.bottom + tolerance)) {
      bestSize = size;
      std::vector<int> lineHeights;
      for (size_t i = first; i < end; ++i) {
        lineHeights.push_back(m_components[letters[i]].height());
      }
      std::sort(lineHeights.begin(), lineHeights.end());
      result.baseline = baseline;
      result.xHeight = lineHeights[lineHeights.size() * 2 / 5];
    }
    first = end;
  }
  return result;
}

// Whether a small component sits where marks of the text sit next to the letter 'parent':
// \li on the baseline (period, dot leader) or across it (comma, low quote);
// \li above it, if wide (hyphen, dash) or over a dot on the baseline (colon, semicolon);
// \li higher than mid-height, also above the letter or beside its upper part (dot of an i or j,
//     umlaut, quote, superscript).
// A speck at mid-height beside the letter, below its line or far above it does not. Without a line
// (the parent is no letter, e.g. the dot before in a leader) or for a component of about the size
// of a letter, there is nothing to judge by.
bool Despeckler::sitsLikeAMark(const uint32_t label, const uint32_t parent) {
  const TextLine& line = lineOf(parent);
  const Component& component = m_components[label];
  const double base = line.baseline;
  const double xHeight = line.xHeight;
  if ((xHeight == 0) || (component.height() >= 0.5 * xHeight)) {
    return true;
  }
  if ((component.bottom > base + 0.6 * xHeight) || (component.top < base - 1.9 * xHeight)) {
    return false;
  }
  const bool onBaseline = component.bottom <= base + 0.1 * xHeight + 1;
  const bool acrossBaseline = component.top <= base + 1;
  if (component.bottom >= base - 0.15 * xHeight - 1) {
    return onBaseline || acrossBaseline;
  }
  if ((2 * component.width() >= 3 * component.height()) || hasDotBelow(label, line)) {
    return true;
  }
  if (component.bottom > base - 0.55 * xHeight) {
    return false;
  }
  // Above the letter: the letter itself, not just its bounding box, lies below (letters may touch,
  // such as f and ä). Beside it: the letter does not reach higher.
  const Component& letter = m_components[parent];
  const int centre = (component.left + component.right) / 2;
  const int margin = int(0.5 * xHeight) + component.width();
  const bool beside = (centre >= letter.left - margin) && (centre <= letter.right + margin)
                      && ((centre < letter.left) || (centre > letter.right)) && (letter.top > component.top);
  return beside || hasPixelsBelow(parent, component, int(xHeight));
}

// Whether the component 'letter' has pixels right below 'component', at most 'depth' pixels down.
// The columns are widened by the width of the component, as the dots of an ü sit about over the
// stems, not exactly.
bool Despeckler::hasPixelsBelow(const uint32_t letter, const Component& component, const int depth) const {
  const int left = std::max(0, component.left - component.width());
  const int right = std::min(m_cmap.size().width() - 1, component.right + component.width());
  const int bottom = std::min(m_cmap.size().height() - 1, component.bottom + depth);
  for (int y = component.bottom + 1; y <= bottom; ++y) {
    const uint32_t* line = m_cmap.data() + size_t(y) * m_cmap.stride();
    for (int x = left; x <= right; ++x) {
      if (line[x] == letter) {
        return true;
      }
    }
  }
  return false;
}

// Whether a dot of a similar size sits on the baseline right below the component, as the lower dot
// of a colon or the comma of a semicolon.
bool Despeckler::hasDotBelow(const uint32_t label, const TextLine& line) const {
  const Component& component = m_components[label];
  for (size_t i = m_firstEdge[label]; i < m_firstEdge[label + 1]; ++i) {
    const Component& other = m_components[m_edges[i].neighbour];
    const bool similar = (other.area * 3 >= component.area) && (other.area <= 3 * component.area);
    const bool below = (other.left <= component.right) && (other.right >= component.left)
                       && (other.top > component.bottom) && (other.top - component.bottom <= line.xHeight);
    const bool onBaseline
        = (other.bottom >= line.baseline - 0.3 * line.xHeight) && (other.bottom <= line.baseline + 0.6 * line.xHeight);
    if ((other.state != Component::REMOVED) && similar && below && onBaseline) {
      return true;
    }
  }
  return false;
}

void Despeckler::keep(const uint32_t label) {
  m_components[label].state = Component::KEPT;
  m_newlyKept.push(label);
}

// Breadth first from the newly kept components over their neighbours.
void Despeckler::spread() {
  while (!m_newlyKept.empty()) {
    const uint32_t label = m_newlyKept.front();
    m_newlyKept.pop();
    for (size_t i = m_firstEdge[label]; i < m_firstEdge[label + 1]; ++i) {
      const Edge& edge = m_edges[i];
      if ((m_components[edge.neighbour].state == Component::CANDIDATE) && mayKeep(edge.neighbour, label, edge.gapSq)) {
        keep(edge.neighbour);
      }
    }
  }
}

bool Despeckler::preferCandidateBoxes(const QRect& roi) const {
  const size_t roiArea = size_t(roi.width()) * size_t(roi.height());
  size_t candidateBoxArea = 0;
  for (uint32_t label = 1; label < m_components.size(); ++label) {
    const Component& c = m_components[label];
    if ((c.state == Component::CANDIDATE) && roi.intersects(QRect(QPoint(c.left, c.top), QPoint(c.right, c.bottom)))) {
      candidateBoxArea += size_t(c.width()) * size_t(c.height());
      if (candidateBoxArea >= roiArea / 4) {
        break;
      }
    }
  }
  return candidateBoxArea < roiArea / 4;
}

void Despeckler::scanCandidateBoxes(const QRect& roi, std::span<Nearest> nearest) const {
  const int roiLeft = roi.left();
  const int roiTop = roi.top();
  const int labelStride = m_cmap.stride();
  // Visit each candidate's bounding box in ascending (y, x) order (same tie-breaking as a full scan).
  for (uint32_t label = 1; label < m_components.size(); ++label) {
    const Component& c = m_components[label];
    if (c.state != Component::CANDIDATE) {
      continue;
    }
    const QRect box = QRect(QPoint(c.left, c.top), QPoint(c.right, c.bottom)).intersected(roi);
    if (box.isEmpty()) {
      continue;
    }
    Nearest best = nearest[label];
    for (int y = box.top(); y <= box.bottom(); ++y) {
      const uint32_t* labels = m_cmap.data() + size_t(y) * size_t(labelStride);
      const NearestSeedMap::Cell* cells = m_seedMap.row(y - roiTop) - roiLeft;
      for (int x = box.left(); x <= box.right(); ++x) {
        const NearestSeedMap::Cell& cell = cells[x];
        if ((labels[x] == label) && (cell.label != 0)) {
          const uint32_t d = cell.distSq();
          if (d < best.distSq) {
            best = {cell.label, d};
          }
        }
      }
    }
    nearest[label] = best;
  }
}

void Despeckler::scanSeedRegion(const QRect& roi, std::span<Nearest> nearest) const {
  const int roiLeft = roi.left();
  const int roiTop = roi.top();
  const int width = m_seedMap.width();
  const int height = m_seedMap.height();
  const int labelStride = m_cmap.stride();
  const uint32_t* labels = m_cmap.data() + size_t(roiTop) * size_t(labelStride) + roiLeft;
  for (int y = 0; y < height; ++y, labels += labelStride) {
    const NearestSeedMap::Cell* cells = m_seedMap.row(y);
    for (int x = 0; x < width; ++x) {
      const uint32_t label = labels[x];
      const NearestSeedMap::Cell& cell = cells[x];
      if ((label == 0) || (m_components[label].state != Component::CANDIDATE) || (cell.label == 0)) {
        continue;
      }
      const uint32_t d = cell.distSq();
      if (d < nearest[label].distSq) {
        nearest[label] = {cell.label, d};
      }
    }
  }
}

// Candidates whose way to a kept component is blocked by others: looks up, for each, the nearest
// pixel of a kept component (of a big one with 'onlyBig') and keeps the candidate if that is near
// enough. Returns whether any was kept.
//
// Both lookups are needed: the nearest kept component may be a speck too small to keep the
// candidate, while a big one is a bit farther; and a dot of a leader may be cut off from the kept
// dots next to it, with no big component in reach.
bool Despeckler::keepNearestToKept(const bool onlyBig) {
  // Every candidate still has its pixels in the map; only the removed ones left it.
  const bool anyCandidate = std::any_of(m_components.begin() + 1, m_components.end(), [](const Component& component) {
    return component.state == Component::CANDIDATE;
  });
  if (!anyCandidate) {
    return false;
  }

  // Compact 1-byte lookup table for the seed predicate so build() stays in L1 cache.
  std::vector<uint8_t> isSeedLabel(m_components.size(), 0);
  bool anySeed = false;
  for (uint32_t label = 1; label < m_components.size(); ++label) {
    const Component& component = m_components[label];
    if ((component.state == Component::KEPT) && (!onlyBig || component.isBig(m_settings.bigSize))) {
      isSeedLabel[label] = 1;
      anySeed = true;
    }
  }
  if (!anySeed) {
    return false;
  }

  // Conservative prefilter: collect the bounding ROI covering all reachable (candidate, seed) pairs.
  // If no pair can satisfy mayKeep() even at bounding-box lower bound distance, skip NearestSeedMap.
  QRect roi;
  if (!collectReachableCandidates(isSeedLabel, roi)) {
    return false;
  }

  std::vector<Nearest> nearest(m_components.size());
  m_seedMap.build(m_cmap, roi, [&isSeedLabel](const uint32_t label) { return isSeedLabel[label] != 0; });
  if (preferCandidateBoxes(roi)) {
    scanCandidateBoxes(roi, nearest);
  } else {
    scanSeedRegion(roi, nearest);
  }

  bool anyKept = false;
  for (uint32_t label = 1; label < m_components.size(); ++label) {
    if ((m_components[label].state == Component::CANDIDATE) && (nearest[label].label != 0)
        && mayKeep(label, nearest[label].label, nearest[label].distSq)) {
      keep(label);
      anyKept = true;
    }
  }
  return anyKept;
}

struct ReachCandidate {
  uint32_t label;
  QRect bounds;
  int radius;
  double reachSq;
};

struct CandidateSet {
  std::vector<ReachCandidate> items;
  QRect bounds;
  int maxReach = 0;

  bool collect(std::span<const Component> components, const Settings& settings, QSize size) {
    const int maxDim = std::max(size.width(), size.height());
    for (uint32_t label = 1; label < components.size(); ++label) {
      const Component& c = components[label];
      if (c.state != Component::CANDIDATE) {
        continue;
      }
      const double reach = std::min(settings.reachPerSqrtArea * std::sqrt(double(c.area)), settings.maxReach);
      const double reachSq = reach * reach;
      if (!std::isfinite(reach) || reach < 0.0 || !std::isfinite(reachSq)) {
        return false;
      }
      const int radius = reach >= double(maxDim) ? maxDim : static_cast<int>(std::ceil(reach));
      const QPoint first(std::max(0, c.left - radius), std::max(0, c.top - radius));
      const QPoint last(c.right + std::min(radius, size.width() - 1 - c.right),
                        c.bottom + std::min(radius, size.height() - 1 - c.bottom));
      const QRect box(first, last);
      items.push_back({label, box, radius, reachSq});
      bounds = bounds.united(box);
      maxReach = std::max(maxReach, radius);
    }
    return true;
  }

  bool overlaps(const Component& seed) const {
    return seed.right >= bounds.left() && seed.left <= bounds.right() && seed.bottom >= bounds.top()
           && seed.top <= bounds.bottom();
  }
};

uint64_t bboxDistSq(const Component& a, const Component& b) {
  const int64_t gx
      = (b.right < a.left) ? int64_t(a.left) - b.right : ((a.right < b.left) ? int64_t(b.left) - a.right : 0);
  const int64_t gy
      = (b.bottom < a.top) ? int64_t(a.top) - b.bottom : ((a.bottom < b.top) ? int64_t(b.top) - a.bottom : 0);
  return static_cast<uint64_t>(gx * gx + gy * gy);
}

// Store the seed labels in a flat array, grouped by cell. Seeds spanning many
// cells are checked once per candidate instead of being repeated in the grid.
class SeedGrid {
 public:
  SeedGrid(QSize size,
           const CandidateSet& candidates,
           std::span<const Component> components,
           std::span<const uint8_t> isSeedLabel) {
    const int maxDim = std::max(size.width(), size.height());
    m_cellSize = std::max({32, maxDim / 128, candidates.maxReach});
    m_columns = (size.width() - 1) / m_cellSize + 1;
    const int rows = (size.height() - 1) / m_cellSize + 1;
    m_start.resize(static_cast<size_t>(m_columns) * static_cast<size_t>(rows) + 1);

    // Counting and filling must visit exactly the same cells in label order.
    const auto visitSeeds = [&](auto visitSmall, auto visitLarge) {
      for (uint32_t s = 1; s < components.size(); ++s) {
        const Component& seed = components[s];
        if (!isSeedLabel[s] || !candidates.overlaps(seed)) {
          continue;
        }
        const QRect cells = cellRange(QRect(QPoint(seed.left, seed.top), QPoint(seed.right, seed.bottom)));
        if (cells.width() * cells.height() > 16) {
          visitLarge(s);
        } else {
          visitSmall(s, cells);
        }
      }
    };
    visitSeeds([&](uint32_t, const QRect& cells) { forEachCell(cells, [&](size_t cell) { ++m_start[cell + 1]; }); },
               [&](uint32_t label) { m_largeSeeds.push_back(label); });
    for (size_t i = 1; i < m_start.size(); ++i) {
      m_start[i] += m_start[i - 1];
    }
    m_labels.resize(m_start.back());
    std::vector<uint32_t> next(m_start.begin(), m_start.end() - 1);
    visitSeeds([&](uint32_t label,
                   const QRect& cells) { forEachCell(cells, [&](size_t cell) { m_labels[next[cell]++] = label; }); },
               [](uint32_t) {});
  }

  template <typename Matches>
  bool anyMatch(const QRect& bounds, Matches matches) const {
    for (uint32_t seed : m_largeSeeds) {
      if (matches(seed)) {
        return true;
      }
    }
    const QRect cells = cellRange(bounds);
    for (int row = cells.top(); row <= cells.bottom(); ++row) {
      for (int col = cells.left(); col <= cells.right(); ++col) {
        const size_t cell = index(row, col);
        for (uint32_t i = m_start[cell]; i < m_start[cell + 1]; ++i) {
          if (matches(m_labels[i])) {
            return true;
          }
        }
      }
    }
    return false;
  }

 private:
  // Both seed and candidate bounds are inclusive and already clipped to the image.
  QRect cellRange(const QRect& box) const {
    return QRect(QPoint(box.left() / m_cellSize, box.top() / m_cellSize),
                 QPoint(box.right() / m_cellSize, box.bottom() / m_cellSize));
  }

  size_t index(int row, int col) const {
    return static_cast<size_t>(row) * static_cast<size_t>(m_columns) + static_cast<size_t>(col);
  }

  template <typename Visit>
  void forEachCell(const QRect& cells, Visit visit) const {
    for (int row = cells.top(); row <= cells.bottom(); ++row) {
      for (int col = cells.left(); col <= cells.right(); ++col) {
        visit(index(row, col));
      }
    }
  }

  int m_cellSize;
  int m_columns;
  std::vector<uint32_t> m_largeSeeds;
  std::vector<uint32_t> m_start;
  std::vector<uint32_t> m_labels;
};

bool Despeckler::hasKeptNonBigComponent() const {
  for (uint32_t label = 1; label < m_components.size(); ++label) {
    const Component& c = m_components[label];
    if ((c.state == Component::KEPT) && !c.isBig(m_settings.bigSize)) {
      return true;
    }
  }
  return false;
}

bool Despeckler::collectReachableCandidates(std::span<const uint8_t> isSeedLabel, QRect& roi) {
  const QSize size = m_cmap.size();
  const QRect fullRect(QPoint(0, 0), size);
  roi = QRect();
  if (size.isEmpty()) {
    return false;
  }
  CandidateSet candidates;
  // This is a conservative prefilter. Uncertain ranges or an exhausted
  // comparison budget must leave the exact full-image nearest-seed search enabled.
  if (!candidates.collect(m_components, m_settings, size)) {
    roi = fullRect;
    return true;
  }
  if (candidates.items.empty()) {
    return false;
  }

  constexpr size_t kMaxPairChecks = 200000;
  size_t checks = 0;
  bool budgetExhausted = false;
  auto needsSearch = [&](const ReachCandidate& candidate, uint32_t seedLabel) {
    const Component& seed = m_components[seedLabel];
    const Component& component = m_components[candidate.label];
    const uint64_t distance = bboxDistSq(component, seed);
    if (double(distance) <= candidate.reachSq
        && (seed.isBig(m_settings.bigSize) || double(seed.area) >= m_settings.minParentRatio * double(component.area))
        && mayKeep(candidate.label, seedLabel, distance)) {
      return true;
    }
    if (++checks >= kMaxPairChecks) {
      budgetExhausted = true;
      return true;
    }
    return false;
  };

  auto includeCandidateRoi = [&](const ReachCandidate& candidate) {
    const Component& c = m_components[candidate.label];
    // Pad by 2 * radius so no seed outside 'roi' can beat a seed within 'radius' on any
    // monotonic 8SSEDT path reaching this candidate.
    const int64_t pad = 2LL * candidate.radius;
    const int left = static_cast<int>(std::max<int64_t>(0, int64_t(c.left) - pad));
    const int top = static_cast<int>(std::max<int64_t>(0, int64_t(c.top) - pad));
    const int right = static_cast<int>(std::min<int64_t>(size.width() - 1, int64_t(c.right) + pad));
    const int bottom = static_cast<int>(std::min<int64_t>(size.height() - 1, int64_t(c.bottom) + pad));
    roi = roi.united(QRect(QPoint(left, top), QPoint(right, bottom)));
  };

  if (candidates.items.size() <= 16) {
    for (const auto& candidate : candidates.items) {
      for (uint32_t s = 1; s < m_components.size(); ++s) {
        if (!isSeedLabel[s] || !candidates.overlaps(m_components[s])) {
          continue;
        }
        if (needsSearch(candidate, s)) {
          if (budgetExhausted) {
            roi = fullRect;
            return true;
          }
          includeCandidateRoi(candidate);
          break;
        }
      }
    }
    return !roi.isEmpty();
  }

  const SeedGrid grid(size, candidates, m_components, isSeedLabel);
  for (const auto& candidate : candidates.items) {
    if (grid.anyMatch(candidate.bounds, [&](uint32_t s) { return needsSearch(candidate, s); })) {
      if (budgetExhausted) {
        roi = fullRect;
        return true;
      }
      includeCandidateRoi(candidate);
    }
  }
  return !roi.isEmpty();
}

void Despeckler::removeUnkept(BinaryImage& image) const {
  const int width = image.width();
  const int height = image.height();
  const int numWords = (width + 31) >> 5;
  const int lastWord = numWords - 1;
  const int rem = width & 31;
  const uint32_t lastMask = (rem == 0) ? ~uint32_t(0) : (~uint32_t(0) << (32 - rem));
  uint32_t* imageLine = image.data();
  const uint32_t* line = m_cmap.data();
  const int imgStride = image.wordsPerLine();
  const int cmapStride = m_cmap.stride();
  for (int y = 0; y < height; ++y, imageLine += imgStride, line += cmapStride) {
    for (int w = 0; w < numWords; ++w) {
      uint32_t word = imageLine[w];
      if (w == lastWord) {
        word &= lastMask;
      }
      if (word == 0) {
        continue;
      }
      uint32_t clearMask = 0;
      const int xBase = w << 5;
      while (word != 0) {
        const int bit = std::countl_zero(word);
        const uint32_t lbl = line[xBase + bit];
        const uint32_t bitMask = uint32_t(0x80000000u) >> bit;
        if ((lbl == 0) || (m_components[lbl].state != Component::KEPT)) {
          clearMask |= bitMask;
        }
        word ^= bitMask;
      }
      if (clearMask != 0) {
        imageLine[w] &= ~clearMask;
      }
    }
  }
}

void despeckleImpl(BinaryImage& image, const double level, const Dpi& dpi, const TaskStatus& status, DebugImages* dbg) {
  if ((dpi.horizontal() <= 0) || (dpi.vertical() <= 0)) {
    // Without a resolution there are no physical sizes to judge by.
    return;
  }
  if (image.isNull() || (image.width() > ImageSizeLimit::MAX_SIDE) || (image.height() > ImageSizeLimit::MAX_SIDE)) {
    return;
  }
  const Settings settings = Settings::get(level, dpi);
  Despeckler(settings, status, dbg).run(image);
}
}  // namespace

BinaryImage Despeckle::despeckle(const BinaryImage& src,
                                 const Dpi& dpi,
                                 const Level level,
                                 const TaskStatus& status,
                                 DebugImages* const dbg) {
  BinaryImage dst(src);
  despeckleInPlace(dst, dpi, level, status, dbg);
  return dst;
}

void Despeckle::despeckleInPlace(BinaryImage& image,
                                 const Dpi& dpi,
                                 const Level level,
                                 const TaskStatus& status,
                                 DebugImages* const dbg) {
  despeckleImpl(image, levelValue(level), dpi, status, dbg);
}

imageproc::BinaryImage Despeckle::despeckle(const imageproc::BinaryImage& src,
                                            const Dpi& dpi,
                                            const double level,
                                            const TaskStatus& status,
                                            DebugImages* dbg) {
  BinaryImage dst(src);
  despeckleInPlace(dst, dpi, level, status, dbg);
  return dst;
}

void Despeckle::despeckleInPlace(imageproc::BinaryImage& image,
                                 const Dpi& dpi,
                                 const double level,
                                 const TaskStatus& status,
                                 DebugImages* dbg) {
  despeckleImpl(image, level, dpi, status, dbg);
}
