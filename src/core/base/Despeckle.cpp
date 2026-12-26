// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Despeckle.h"

#include <BinaryImage.h>
#include <ConnectivityMap.h>

#include <QImage>
#include <QRect>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <type_traits>
#include <unordered_map>
#include <vector>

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

  void add(const int x, const int y) {
    ++area;
    left = std::min(left, x);
    top = std::min(top, y);
    right = std::max(right, x);
    bottom = std::max(bottom, y);
  }

  int width() const { return right - left + 1; }

  int height() const { return bottom - top + 1; }

  bool isBig(const int bigSize) const { return (width() >= bigSize) || (height() >= bigSize); }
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

    // Without a seed, farther than any.
    uint32_t distSqOrMax() const { return (label == 0) ? std::numeric_limits<uint32_t>::max() : distSq(); }
  };
  static_assert(sizeof(Cell) == 8, "Cell must stay compact (8 bytes per pixel)");
  static_assert(std::is_trivially_default_constructible_v<Cell>, "Cell must stay trivially default-constructible");

  NearestSeedMap() = default;

  // The pixels of 'labels' whose label passes 'isSeed' are the seeds; taking them from the map
  // directly saves a copy of it. A padding of one pixel around the image, without seeds, saves
  // checks for the image borders. Every border and interior cell is overwritten on each build().
  template <typename IsSeed>
  void build(const ConnectivityMap& labels, const IsSeed& isSeed) {
    m_width = labels.size().width();
    m_height = labels.size().height();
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

    // Explicitly initialize the top and bottom 1-pixel borders on every build so no stale seed
    // can survive buffer reuse. Left and right borders are initialized per row inside the sweep.
    const int s = m_stride;
    std::fill_n(m_cells.get(), size_t(s), Cell::empty());
    std::fill_n(m_cells.get() + size_t(m_height + 1) * size_t(s), size_t(s), Cell::empty());

    constexpr uint32_t kNoSeed = std::numeric_limits<uint32_t>::max();
    const uint32_t* labelLine = labels.data();
    const int labelStride = labels.stride();

    // Forward pass (top to bottom): seed insertion is fused into L->R so every interior cell is
    // written fresh from the current round without reading stale data from a previous build().
    // Scalar registers avoid MSVC x64 struct-by-value packing and store-to-load forwarding stalls.
    // Tie-breaking matches the original offer order: left > upLeft > upMid > upRight.
    for (int y = 0; y < m_height; ++y, labelLine += labelStride) {
      Cell* cells = origin() + size_t(y) * size_t(s);
      const Cell* prevRow = cells - s;
      cells[-1] = Cell::empty();
      cells[m_width] = Cell::empty();

      uint32_t curLabel = 0;
      int32_t curDx = 0;
      int32_t curDy = 0;
      uint32_t curSq = kNoSeed;
      for (int x = 0; x < m_width; ++x) {
        const uint32_t label = labelLine[x];
        if ((label != 0) && isSeed(label)) {
          curLabel = label;
          curDx = 0;
          curDy = 0;
          curSq = 0;
          cells[x] = Cell{label, 0, 0};
          continue;
        }
        if (curLabel != 0) {
          curSq += uint32_t(1 - 2 * curDx);
          --curDx;
        } else {
          curSq = kNoSeed;
        }
        offerScalar(curLabel, curDx, curDy, curSq, prevRow[x - 1], -1, -1);
        offerScalar(curLabel, curDx, curDy, curSq, prevRow[x], 0, -1);
        offerScalar(curLabel, curDx, curDy, curSq, prevRow[x + 1], 1, -1);
        cells[x] = Cell{curLabel, int16_t(curDx), int16_t(curDy)};
      }

      uint32_t rLabel = 0;
      int32_t rDx = 0;
      int32_t rDy = 0;
      uint32_t rSq = kNoSeed;
      for (int x = m_width - 1; x >= 0; --x) {
        const uint32_t cLabel = cells[x].label;
        const int32_t cDx = cells[x].dx;
        const int32_t cDy = cells[x].dy;
        const uint32_t cSq = (cLabel != 0) ? (uint32_t(cDx * cDx) + uint32_t(cDy * cDy)) : kNoSeed;
        if (rLabel != 0) {
          const uint32_t offerSq = rSq + uint32_t(2 * rDx + 1);
          if (offerSq < cSq) {
            ++rDx;
            rSq = offerSq;
            cells[x] = Cell{rLabel, int16_t(rDx), int16_t(rDy)};
            continue;
          }
        }
        rLabel = cLabel;
        rDx = cDx;
        rDy = cDy;
        rSq = cSq;
      }
    }

    // Backward pass (bottom to top).
    // Tie-breaking matches the original offer order: cur > right > downRight > downMid > downLeft.
    for (int y = m_height - 1; y >= 0; --y) {
      Cell* cells = origin() + size_t(y) * size_t(s);
      const Cell* nextRow = cells + s;

      uint32_t rLabel = 0;
      int32_t rDx = 0;
      int32_t rDy = 0;
      uint32_t rSq = kNoSeed;
      for (int x = m_width - 1; x >= 0; --x) {
        uint32_t bestLabel = cells[x].label;
        int32_t bestDx = cells[x].dx;
        int32_t bestDy = cells[x].dy;
        const uint32_t origSq = (bestLabel != 0) ? (uint32_t(bestDx * bestDx) + uint32_t(bestDy * bestDy)) : kNoSeed;
        uint32_t bestSq = origSq;
        if (bestSq != 0) {
          if (rLabel != 0) {
            const uint32_t offerSq = rSq + uint32_t(2 * rDx + 1);
            if (offerSq < bestSq) {
              bestLabel = rLabel;
              bestDx = rDx + 1;
              bestDy = rDy;
              bestSq = offerSq;
            }
          }
          offerScalar(bestLabel, bestDx, bestDy, bestSq, nextRow[x + 1], 1, 1);
          offerScalar(bestLabel, bestDx, bestDy, bestSq, nextRow[x], 0, 1);
          offerScalar(bestLabel, bestDx, bestDy, bestSq, nextRow[x - 1], -1, 1);
          if (bestSq < origSq) {
            cells[x] = Cell{bestLabel, int16_t(bestDx), int16_t(bestDy)};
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
        const uint32_t cLabel = cells[x].label;
        const int32_t cDx = cells[x].dx;
        const int32_t cDy = cells[x].dy;
        const uint32_t cSq = (cLabel != 0) ? (uint32_t(cDx * cDx) + uint32_t(cDy * cDy)) : kNoSeed;
        if (lLabel != 0) {
          const uint32_t offerSq = lSq + uint32_t(1 - 2 * lDx);
          if (offerSq < cSq) {
            --lDx;
            lSq = offerSq;
            cells[x] = Cell{lLabel, int16_t(lDx), int16_t(lDy)};
            continue;
          }
        }
        lLabel = cLabel;
        lDx = cDx;
        lDy = cDy;
        lSq = cSq;
      }
    }
  }

  void clear() {
    m_cells.reset();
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
  Cell* origin() { return m_cells.get() + m_stride + 1; }

  static void offerScalar(uint32_t& bestLabel,
                          int32_t& bestDx,
                          int32_t& bestDy,
                          uint32_t& bestSq,
                          const Cell& from,
                          const int32_t ox,
                          const int32_t oy) {
    const uint32_t lbl = from.label;
    if (lbl == 0) {
      return;
    }
    const int32_t dx = int32_t(from.dx) + ox;
    const int32_t dy = int32_t(from.dy) + oy;
    const uint32_t sq = uint32_t(dx * dx) + uint32_t(dy * dy);
    if (sq < bestSq) {
      bestLabel = lbl;
      bestDx = dx;
      bestDy = dy;
      bestSq = sq;
    }
  }

  int m_width = 0;
  int m_height = 0;
  int m_stride = 0;
  size_t m_capacity = 0;
  std::unique_ptr<Cell[]> m_cells;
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

  void measureComponents();

  void sortOutBigAndTiny();

  void findNeighbours();

  void recordVoronoiGap(const NearestSeedMap::Cell& cell,
                        const NearestSeedMap::Cell& other,
                        int dx,
                        int dy,
                        std::unordered_map<uint64_t, uint32_t>& gaps) const;

  std::unordered_map<uint64_t, uint32_t> collectVoronoiGaps();

  void buildAdjacencyList(const std::unordered_map<uint64_t, uint32_t>& gaps);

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

  bool keepNearestToKept(bool onlyBig);

  bool hasCandidateInReach(const std::vector<uint8_t>& isSeedLabel);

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

  measureComponents();
  sortOutBigAndTiny();
  buildLetterGrid();
  findTextArea();
  m_status.throwIfCancelled();

  findNeighbours();
  m_status.throwIfCancelled();

  spread();
  m_status.throwIfCancelled();
  if (keepNearestToKept(true)) {
    spread();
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

void Despeckler::measureComponents() {
  m_components.assign(m_cmap.maxLabel() + 1, Component());
  const uint32_t* line = m_cmap.data();
  for (int y = 0; y < m_cmap.size().height(); ++y, line += m_cmap.stride()) {
    for (int x = 0; x < m_cmap.size().width(); ++x) {
      if (line[x] != 0) {
        m_components[line[x]].add(x, y);
      }
    }
  }
}

// Big components are kept, tiny ones removed. The tiny ones also leave the map, so that they don't
// stand between other components when looking for neighbours.
void Despeckler::sortOutBigAndTiny() {
  for (uint32_t label = 1; label < m_components.size(); ++label) {
    Component& component = m_components[label];
    if (component.isBig(m_settings.bigSize)) {
      keep(label);
    } else if (component.area < m_settings.minArea) {
      component.state = Component::REMOVED;
    }
  }
  uint32_t* line = m_cmap.data();
  for (int y = 0; y < m_cmap.size().height(); ++y, line += m_cmap.stride()) {
    for (int x = 0; x < m_cmap.size().width(); ++x) {
      if ((line[x] != 0) && (m_components[line[x]].state == Component::REMOVED)) {
        line[x] = 0;
      }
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
                                  std::unordered_map<uint64_t, uint32_t>& gaps) const {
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
  const auto [it, inserted] = gaps.emplace(key, gapSq);
  if (!inserted && (gapSq < it->second)) {
    it->second = gapSq;
  }
}

std::unordered_map<uint64_t, uint32_t> Despeckler::collectVoronoiGaps() {
  std::unordered_map<uint64_t, uint32_t> gaps;  // (lesser label, greater label) -> squared gap
  m_seedMap.build(m_cmap, [](uint32_t) { return true; });
  if (m_dbg) {
    m_dbg->add(m_seedMap.visualized(), "voronoi");
  }
  const int width = m_seedMap.width();
  const int height = m_seedMap.height();
  for (int y = 0; y < height; ++y) {
    const NearestSeedMap::Cell* curRow = m_seedMap.row(y);
    const bool hasNextRow = (y + 1 < height);
    const NearestSeedMap::Cell* nextRow = hasNextRow ? m_seedMap.row(y + 1) : nullptr;
    const int rightLimit = width - 1;
    // The right and the lower neighbour; the other two see this cell as theirs.
    for (int x = 0; x < rightLimit; ++x) {
      const NearestSeedMap::Cell& cell = curRow[x];
      const NearestSeedMap::Cell& right = curRow[x + 1];
      if ((cell.label != right.label) && (cell.label != 0) && (right.label != 0)) {
        recordVoronoiGap(cell, right, 1, 0, gaps);
      }
      if (hasNextRow) {
        const NearestSeedMap::Cell& down = nextRow[x];
        if ((cell.label != down.label) && (cell.label != 0) && (down.label != 0)) {
          recordVoronoiGap(cell, down, 0, 1, gaps);
        }
      }
    }
    if (hasNextRow && (width > 0)) {
      const int lastX = width - 1;
      const NearestSeedMap::Cell& cell = curRow[lastX];
      const NearestSeedMap::Cell& down = nextRow[lastX];
      if ((cell.label != down.label) && (cell.label != 0) && (down.label != 0)) {
        recordVoronoiGap(cell, down, 0, 1, gaps);
      }
    }
  }
  return gaps;
}

void Despeckler::buildAdjacencyList(const std::unordered_map<uint64_t, uint32_t>& gaps) {
  // Into adjacency lists, both directions.
  m_firstEdge.assign(m_components.size() + 1, 0);
  for (const auto& [key, gapSq] : gaps) {
    ++m_firstEdge[key >> 32];
    ++m_firstEdge[key & 0xffffffffu];
  }
  size_t total = 0;
  for (size_t& first : m_firstEdge) {
    const size_t count = first;
    first = total;
    total += count;
  }
  m_edges.resize(total);
  std::vector<size_t> next(m_firstEdge.begin(), m_firstEdge.end() - 1);
  for (const auto& [key, gapSq] : gaps) {
    const auto a = uint32_t(key >> 32);
    const auto b = uint32_t(key & 0xffffffffu);
    m_edges[next[a]++] = {b, gapSq};
    m_edges[next[b]++] = {a, gapSq};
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
    const auto nth = values.begin() + static_cast<ptrdiff_t>(fraction * (values.size() - 1));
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

  // Conservative prefilter: if no (candidate, seed) pair can satisfy mayKeep() even at the
  // bounding-box lower bound distance (<= exact Euclidean <= 8SSEDT), skip NearestSeedMap.
  if (!hasCandidateInReach(isSeedLabel)) {
    return false;
  }

  struct Nearest {
    uint32_t label = 0;
    uint32_t distSq = std::numeric_limits<uint32_t>::max();
  };
  std::vector<Nearest> nearest(m_components.size());
  {
    m_seedMap.build(m_cmap, [&isSeedLabel](const uint32_t label) { return isSeedLabel[label] != 0; });
    const int width = m_seedMap.width();
    const int height = m_seedMap.height();
    const size_t imageArea = size_t(width) * size_t(height);
    size_t candidateBoxArea = 0;
    for (uint32_t label = 1; label < m_components.size(); ++label) {
      const Component& c = m_components[label];
      if (c.state == Component::CANDIDATE) {
        candidateBoxArea += size_t(c.width()) * size_t(c.height());
        if (candidateBoxArea >= imageArea / 4) {
          break;
        }
      }
    }
    const int labelStride = m_cmap.stride();
    if (candidateBoxArea < imageArea / 4) {
      // Visit each candidate's bounding box in ascending (y, x) order (same tie-breaking as a full scan).
      for (uint32_t label = 1; label < m_components.size(); ++label) {
        const Component& c = m_components[label];
        if (c.state != Component::CANDIDATE) {
          continue;
        }
        Nearest best = nearest[label];
        for (int y = c.top; y <= c.bottom; ++y) {
          const uint32_t* labels = m_cmap.data() + size_t(y) * size_t(labelStride);
          const NearestSeedMap::Cell* cells = m_seedMap.row(y);
          for (int x = c.left; x <= c.right; ++x) {
            if ((labels[x] == label) && (cells[x].label != 0)) {
              const uint32_t d = cells[x].distSq();
              if (d < best.distSq) {
                best = {cells[x].label, d};
              }
            }
          }
        }
        nearest[label] = best;
      }
    } else {
      const uint32_t* labels = m_cmap.data();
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

bool Despeckler::hasCandidateInReach(const std::vector<uint8_t>& isSeedLabel) {
  const int width = m_cmap.size().width();
  const int height = m_cmap.size().height();
  if ((width <= 0) || (height <= 0)) {
    return false;
  }
  const int maxDim = std::max(width, height);

  struct CandInfo {
    uint32_t label;
    int left;
    int top;
    int right;
    int bottom;
    double reachMaxSq;
    int intReach;
  };

  std::vector<CandInfo> candidates;
  int unionLeft = width;
  int unionTop = height;
  int unionRight = -1;
  int unionBottom = -1;
  int maxIntReach = 0;

  for (uint32_t label = 1; label < m_components.size(); ++label) {
    const Component& c = m_components[label];
    if (c.state != Component::CANDIDATE) {
      continue;
    }
    const double reachMax = std::min(m_settings.reachPerSqrtArea * std::sqrt(double(c.area)), m_settings.maxReach);
    if (!std::isfinite(reachMax) || (reachMax < 0.0)) {
      return true;
    }
    const int intReach = (reachMax >= double(maxDim)) ? maxDim : static_cast<int>(std::ceil(reachMax));
    const double reachMaxSq = reachMax * reachMax;
    if (!std::isfinite(reachMaxSq)) {
      return true;
    }
    candidates.push_back(CandInfo{label, c.left, c.top, c.right, c.bottom, reachMaxSq, intReach});
    unionLeft = std::min(unionLeft, std::max(0, c.left - intReach));
    unionTop = std::min(unionTop, std::max(0, c.top - intReach));
    unionRight = std::max(unionRight, std::min(width - 1, c.right + intReach));
    unionBottom = std::max(unionBottom, std::min(height - 1, c.bottom + intReach));
    maxIntReach = std::max(maxIntReach, intReach);
  }
  if (candidates.empty()) {
    return false;
  }

  auto bboxDistSq = [](const Component& a, const Component& b) -> uint64_t {
    const int64_t gx
        = (b.right < a.left) ? int64_t(a.left) - b.right : ((a.right < b.left) ? int64_t(b.left) - a.right : 0);
    const int64_t gy
        = (b.bottom < a.top) ? int64_t(a.top) - b.bottom : ((a.bottom < b.top) ? int64_t(b.top) - a.bottom : 0);
    return static_cast<uint64_t>(gx * gx + gy * gy);
  };

  auto pairCouldKeep = [&](const CandInfo& ci, const uint32_t seedLabel, const Component& sc) -> bool {
    const Component& cc = m_components[ci.label];
    const uint64_t dBbox = bboxDistSq(cc, sc);
    // Reject cheaply before calling isOffText()/sitsLikeAMark().
    if (double(dBbox) > ci.reachMaxSq) {
      return false;
    }
    if (!sc.isBig(m_settings.bigSize) && (double(sc.area) < m_settings.minParentRatio * double(cc.area))) {
      return false;
    }
    return mayKeep(ci.label, seedLabel, dBbox);
  };

  constexpr size_t kMaxPairChecks = 200000;
  size_t checks = 0;

  // Fast path for few candidates (e.g. a handful of isolated specks left after spread()):
  // single linear pass over seeds with a union-box guard avoids building any spatial grid.
  if (candidates.size() <= 16) {
    for (uint32_t s = 1; s < m_components.size(); ++s) {
      if (isSeedLabel[s] == 0) {
        continue;
      }
      const Component& sc = m_components[s];
      if ((sc.right < unionLeft) || (sc.left > unionRight) || (sc.bottom < unionTop) || (sc.top > unionBottom)) {
        continue;
      }
      for (const CandInfo& ci : candidates) {
        if (pairCouldKeep(ci, s, sc)) {
          return true;
        }
        if (++checks >= kMaxPairChecks) {
          return true;
        }
      }
    }
    return false;
  }

  // General path: coarse flat spatial grid so dense candidate sets fail fast without O(C * S).
  const int minCell = std::max(1, maxDim / 128);
  const int cellSize = std::max({32, minCell, std::min(maxDim, maxIntReach)});
  const int gridCols = (width - 1) / cellSize + 1;
  const int gridRows = (height - 1) / cellSize + 1;
  const size_t numCells = static_cast<size_t>(gridCols) * static_cast<size_t>(gridRows);

  std::vector<uint32_t> largeSeeds;
  std::vector<uint32_t> cellCounts(numCells, 0);
  auto cellRange = [cellSize, gridCols, gridRows](const int left, const int top, const int right, const int bottom,
                                                  int& c0, int& r0, int& c1, int& r1) {
    c0 = std::clamp(left / cellSize, 0, gridCols - 1);
    r0 = std::clamp(top / cellSize, 0, gridRows - 1);
    c1 = std::clamp(right / cellSize, 0, gridCols - 1);
    r1 = std::clamp(bottom / cellSize, 0, gridRows - 1);
  };

  for (uint32_t s = 1; s < m_components.size(); ++s) {
    if (isSeedLabel[s] == 0) {
      continue;
    }
    const Component& sc = m_components[s];
    if ((sc.right < unionLeft) || (sc.left > unionRight) || (sc.bottom < unionTop) || (sc.top > unionBottom)) {
      continue;
    }
    int c0 = 0;
    int r0 = 0;
    int c1 = 0;
    int r1 = 0;
    cellRange(sc.left, sc.top, sc.right, sc.bottom, c0, r0, c1, r1);
    const size_t span = static_cast<size_t>(c1 - c0 + 1) * static_cast<size_t>(r1 - r0 + 1);
    if (span > 16) {
      largeSeeds.push_back(s);
    } else {
      for (int r = r0; r <= r1; ++r) {
        const size_t rowOffset = static_cast<size_t>(r) * static_cast<size_t>(gridCols);
        for (int c = c0; c <= c1; ++c) {
          ++cellCounts[rowOffset + static_cast<size_t>(c)];
        }
      }
    }
  }

  std::vector<uint32_t> cellStart(numCells + 1, 0);
  for (size_t i = 0; i < numCells; ++i) {
    cellStart[i + 1] = cellStart[i] + cellCounts[i];
  }
  std::vector<uint32_t> cellSeeds(cellStart[numCells]);
  std::vector<uint32_t> writePos(cellStart.begin(), cellStart.end() - 1);
  for (uint32_t s = 1; s < m_components.size(); ++s) {
    if (isSeedLabel[s] == 0) {
      continue;
    }
    const Component& sc = m_components[s];
    if ((sc.right < unionLeft) || (sc.left > unionRight) || (sc.bottom < unionTop) || (sc.top > unionBottom)) {
      continue;
    }
    int c0 = 0;
    int r0 = 0;
    int c1 = 0;
    int r1 = 0;
    cellRange(sc.left, sc.top, sc.right, sc.bottom, c0, r0, c1, r1);
    const size_t span = static_cast<size_t>(c1 - c0 + 1) * static_cast<size_t>(r1 - r0 + 1);
    if (span <= 16) {
      for (int r = r0; r <= r1; ++r) {
        const size_t rowOffset = static_cast<size_t>(r) * static_cast<size_t>(gridCols);
        for (int c = c0; c <= c1; ++c) {
          cellSeeds[writePos[rowOffset + static_cast<size_t>(c)]++] = s;
        }
      }
    }
  }

  for (const CandInfo& ci : candidates) {
    for (const uint32_t s : largeSeeds) {
      if (pairCouldKeep(ci, s, m_components[s])) {
        return true;
      }
      if (++checks >= kMaxPairChecks) {
        return true;
      }
    }
    int c0 = 0;
    int r0 = 0;
    int c1 = 0;
    int r1 = 0;
    cellRange(std::max(0, ci.left - ci.intReach), std::max(0, ci.top - ci.intReach),
              std::min(width - 1, ci.right + ci.intReach), std::min(height - 1, ci.bottom + ci.intReach), c0, r0, c1,
              r1);
    for (int r = r0; r <= r1; ++r) {
      const size_t rowOffset = static_cast<size_t>(r) * static_cast<size_t>(gridCols);
      for (int c = c0; c <= c1; ++c) {
        const size_t cell = rowOffset + static_cast<size_t>(c);
        for (uint32_t idx = cellStart[cell]; idx < cellStart[cell + 1]; ++idx) {
          const uint32_t s = cellSeeds[idx];
          if (pairCouldKeep(ci, s, m_components[s])) {
            return true;
          }
          if (++checks >= kMaxPairChecks) {
            return true;
          }
        }
      }
    }
  }
  return false;
}

void Despeckler::removeUnkept(BinaryImage& image) const {
  const uint32_t msb = uint32_t(1) << 31;
  uint32_t* imageLine = image.data();
  const uint32_t* line = m_cmap.data();
  for (int y = 0; y < image.height(); ++y, imageLine += image.wordsPerLine(), line += m_cmap.stride()) {
    for (int x = 0; x < image.width(); ++x) {
      // Tiny components already left the map, as label 0.
      const bool isBlack = imageLine[x >> 5] & (msb >> (x & 31));
      if (isBlack && ((line[x] == 0) || (m_components[line[x]].state != Component::KEPT))) {
        imageLine[x >> 5] &= ~(msb >> (x & 31));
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
