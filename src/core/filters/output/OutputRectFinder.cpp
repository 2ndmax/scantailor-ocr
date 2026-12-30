// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputRectFinder.h"

#include <cstdint>

using namespace imageproc;

namespace output::detail {
namespace {
const int MultiplyDeBruijnBitPosition[32] = {0,  1,  28, 2,  29, 14, 24, 3, 30, 22, 20, 15, 25, 17, 4,  8,
                                             31, 27, 13, 23, 21, 19, 16, 7, 26, 12, 18, 6,  11, 5,  10, 9};

const int MultiplyDeBruijnBitPosition2[32] = {0, 9,  1,  10, 13, 21, 2,  29, 11, 14, 16, 18, 22, 25, 3, 30,
                                              8, 12, 20, 28, 15, 17, 24, 7,  19, 27, 23, 6,  26, 5,  4, 31};

/**
 * aka "Count the consecutive zero bits (trailing) on the right with multiply and lookup"
 * from Bit Twiddling Hacks By Sean Eron Anderson
 *
 * https://graphics.stanford.edu/~seander/bithacks.html#ZerosOnRightMultLookup
 */
inline int countConsecutiveZeroBitsTrailing(uint32_t v) {
  // 0u - v instead of -signed(v): the same bits, but defined also for v = 0x80000000.
  // REVIEW-NOTE (2026-10): no unit test for v = 0x80000000 -> a return to -signed(v) would go
  // unnoticed with MSVC. Not fixed because only UBSan sees the difference: analysis run 08 with
  // trimming_rect_picture_zones_stays_inside_the_area covers it.
  return MultiplyDeBruijnBitPosition[((v & (0u - v)) * 0x077CB531U) >> 27];
}

/**
 * aka "Find the log base 2 of an N-bit integer in O(lg(N)) operations with multiply and lookup"
 * from Bit Twiddling Hacks By Sean Eron Anderson
 *
 * https://graphics.stanford.edu/~seander/bithacks.html#IntegerLogDeBruijn
 */
inline int findPositionOfTheHighestBitSet(uint32_t v) {
  v |= v >> 1;  // first round down to one less than a power of 2
  v |= v >> 2;
  v |= v >> 4;
  v |= v >> 8;
  v |= v >> 16;
  return MultiplyDeBruijnBitPosition2[(uint32_t) (v * 0x07C4ACDDU) >> 27];
}

int countWhitePixelsInRow(const uint32_t* const line, const int left, const int right) {
  const int leftWord = left >> 5;
  const int rightWord = right >> 5;
  const uint32_t headMask = ~uint32_t(0) >> (left & 31);
  const uint32_t tailMask = ~uint32_t(0) << (31 - (right & 31));
  int count = 0;
  for (int k = leftWord; k <= rightWord; ++k) {
    uint32_t whiteBits = ~line[k];
    if (k == leftWord) {
      whiteBits &= headMask;
    }
    if (k == rightWord) {
      whiteBits &= tailMask;
    }
    for (uint32_t b = whiteBits; b != 0; b &= (b - 1)) {
      ++count;
    }
  }
  return count;
}
void appendRowAreas(const uint32_t* line, int y, int lastWordIdx, uint32_t lastWordMask, std::vector<QRect>& areas) {
  QRect area;
  area.setTop(y);
  area.setBottom(y);
  bool areaFound = false;
  for (int i = 0; i <= lastWordIdx; ++i) {
    uint32_t word = ~line[i];  // white pixels are the content
    if (i == lastWordIdx) {
      // The last (possibly incomplete) word.
      word &= lastWordMask;
    }
    if (word) {
      if (!areaFound) {
        area.setLeft((i << 5) + 31 - findPositionOfTheHighestBitSet(~line[i]));
        areaFound = true;
      }
      area.setRight(((i + 1) << 5) - 1);
    } else {
      if (areaFound) {
        uint32_t v = line[i - 1];
        if (v) {
          area.setRight(area.right() - countConsecutiveZeroBitsTrailing(~v));
        }
        areas.emplace_back(area);
        areaFound = false;
      }
    }
  }
  if (areaFound) {
    // The padding bits behind the width may be 0 (white); they must not count as content.
    uint32_t v = line[lastWordIdx] | ~lastWordMask;
    if (v) {
      area.setRight(area.right() - countConsecutiveZeroBitsTrailing(~v));
    }
    areas.emplace_back(area);
  }
}

std::vector<QRect> collectAreas(const BinaryImage& mask) {
  std::vector<QRect> areas;

  const int w = mask.width();
  const int h = mask.height();
  const int wpl = mask.wordsPerLine();
  const int lastWordIdx = (w - 1) >> 5;
  const int lastWordBits = w - (lastWordIdx << 5);
  const int lastWordUnusedBits = 32 - lastWordBits;
  const uint32_t lastWordMask = ~uint32_t(0) << lastWordUnusedBits;
  const uint32_t* const data = mask.data();

  const uint32_t* line = data;
  // create list of filled continuous blocks on each line
  for (int y = 0; y < h; ++y, line += wpl) {
    appendRowAreas(line, y, lastWordIdx, lastWordMask, areas);
  }
  return areas;
}

std::vector<QRect> mergeAreas(const std::vector<QRect>& areas) {
  // Merge adjacent/overlapping blocks into one union rectangle per connected component.
  constexpr int overlap = 16;
  std::vector<QRect> merged;
  merged.reserve(areas.size());
  for (QRect current : areas) {
    bool joinedAny = true;
    while (joinedAny) {
      joinedAny = false;
      const QRect enlCurrent(current.adjusted(-overlap, -overlap, overlap, overlap));
      for (size_t i = 0; i < merged.size();) {
        if (enlCurrent.intersects(merged[i].adjusted(-overlap, -overlap, overlap, overlap))) {
          current = current.united(merged[i]);
          merged[i] = merged.back();
          merged.pop_back();
          joinedAny = true;
        } else {
          ++i;
        }
      }
    }
    merged.push_back(current);
  }
  return merged;
}

// Bounds are inclusive. If no line exceeds the threshold, keep the full range.
template <typename Matches>
void trimRange(int& first, int& last, Matches matches) {
  for (int i = first; i <= last; ++i) {
    if (matches(i)) {
      first = i;
      break;
    }
  }
  for (int i = last; i >= first; --i) {
    if (matches(i)) {
      last = i;
      break;
    }
  }
}

QRect trimArea(const BinaryImage& mask, const QRect& area, float percent) {
  int left = area.left();
  int right = area.right();
  int top = area.top();
  int bottom = area.bottom();
  const int rowThreshold = static_cast<int>(static_cast<float>(area.width()) * percent);
  trimRange(top, bottom, [&](int y) {
    return countWhitePixelsInRow(mask.data() + mask.wordsPerLine() * y, left, right) > rowThreshold;
  });

  // Column density is relative to the remaining rows.
  const int columnThreshold = static_cast<int>(static_cast<float>(bottom - top + 1) * percent);
  trimRange(left, right, [&](int x) {
    int whitePixels = 0;
    for (int y = top; y <= bottom; ++y) {
      if (mask.getPixel(x, y) == WHITE) {
        ++whitePixels;
      }
    }
    return whitePixels > columnThreshold;
  });
  return QRect(QPoint(left, top), QPoint(right, bottom));
}
}  // namespace

std::vector<QRect> findRectAreas(const BinaryImage& mask, const int sensitivity) {
  if (mask.isNull()) {
    return {};
  }
  auto areas = mergeAreas(collectAreas(mask));
  const auto percent = static_cast<float>(sensitivity / 100.);
  for (QRect& area : areas) {
    if (percent < 1.) {
      area = trimArea(mask, area, percent);
    }
    area = area.intersected(mask.rect());
  }
  return areas;
}
}  // namespace output::detail
