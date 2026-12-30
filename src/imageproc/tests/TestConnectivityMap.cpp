// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BWColor.h>
#include <BinaryImage.h>
#include <ConnectivityMap.h>

#include <QImage>
#include <QRect>
#include <QSize>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstdint>
#include <deque>
#include <limits>
#include <random>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace imageproc {
namespace tests {
namespace {

struct RefMap {
  int width = 0;
  int height = 0;
  int stride = 0;
  uint32_t maxLabel = 0;
  std::vector<uint32_t> data;  // padded with 1-px border of 0

  uint32_t at(int x, int y) const { return data[static_cast<size_t>(y + 1) * stride + (x + 1)]; }
};

template <typename IsFg>
RefMap referenceLabel(int width, int height, Connectivity conn, IsFg isFg) {
  RefMap ref;
  ref.width = width;
  ref.height = height;
  if (width <= 0 || height <= 0) {
    return ref;
  }
  ref.stride = width + 2;
  ref.data.assign(static_cast<size_t>(ref.stride) * static_cast<size_t>(height + 2), 0);

  const int dx4[4] = {0, 1, 0, -1};
  const int dy4[4] = {-1, 0, 1, 0};
  const int dx8[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
  const int dy8[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
  const int* dx = (conn == CONN4) ? dx4 : dx8;
  const int* dy = (conn == CONN4) ? dy4 : dy8;
  const int nDirs = (conn == CONN4) ? 4 : 8;

  std::deque<std::pair<int, int>> queue;
  uint32_t nextLabel = 1;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if (!isFg(x, y)) {
        continue;
      }
      const size_t idx = static_cast<size_t>(y + 1) * ref.stride + (x + 1);
      if (ref.data[idx] != 0) {
        continue;
      }
      ref.data[idx] = nextLabel;
      queue.emplace_back(x, y);
      while (!queue.empty()) {
        const auto [cx, cy] = queue.front();
        queue.pop_front();
        for (int d = 0; d < nDirs; ++d) {
          const int nx = cx + dx[d];
          const int ny = cy + dy[d];
          if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
            continue;
          }
          if (!isFg(nx, ny)) {
            continue;
          }
          const size_t nIdx = static_cast<size_t>(ny + 1) * ref.stride + (nx + 1);
          if (ref.data[nIdx] == 0) {
            ref.data[nIdx] = nextLabel;
            queue.emplace_back(nx, ny);
          }
        }
      }
      ++nextLabel;
    }
  }
  ref.maxLabel = nextLabel - 1;
  return ref;
}

void checkPaddingZero(const ConnectivityMap& actual) {
  const int w = actual.size().width();
  const int h = actual.size().height();
  const int s = actual.stride();
  const uint32_t* p = actual.paddedData();
  if (w <= 0 || h <= 0) {
    BOOST_CHECK(p == nullptr);
    return;
  }
  BOOST_REQUIRE(p != nullptr);
  for (int x = 0; x < s; ++x) {
    BOOST_REQUIRE_EQUAL(p[x], 0u);
    BOOST_REQUIRE_EQUAL(p[static_cast<size_t>(h + 1) * s + x], 0u);
  }
  for (int y = 0; y < h + 2; ++y) {
    BOOST_REQUIRE_EQUAL(p[static_cast<size_t>(y) * s], 0u);
    BOOST_REQUIRE_EQUAL(p[static_cast<size_t>(y) * s + (w + 1)], 0u);
  }
}

void checkExactMatch(const ConnectivityMap& actual, const RefMap& ref, const BinaryImage* expectedMask = nullptr) {
  if (ref.width <= 0 || ref.height <= 0) {
    BOOST_CHECK(actual.size().isEmpty());
    BOOST_CHECK_EQUAL(actual.maxLabel(), 0u);
    BOOST_CHECK(actual.data() == nullptr);
    BOOST_CHECK(actual.paddedData() == nullptr);
    return;
  }
  BOOST_REQUIRE(actual.size() == QSize(ref.width, ref.height));
  BOOST_REQUIRE_EQUAL(actual.stride(), ref.width + 2);
  BOOST_REQUIRE_EQUAL(actual.maxLabel(), ref.maxLabel);
  checkPaddingZero(actual);

  const uint32_t* data = actual.data();
  const int stride = actual.stride();
  for (int y = 0; y < ref.height; ++y) {
    const uint32_t* line = data + static_cast<size_t>(y) * stride;
    for (int x = 0; x < ref.width; ++x) {
      if (line[x] != ref.at(x, y)) {
        BOOST_FAIL("Label mismatch at (" << x << ", " << y << ") for " << ref.width << "x" << ref.height
                                         << ": actual=" << line[x] << " expected=" << ref.at(x, y));
      }
    }
  }
  if (expectedMask) {
    BOOST_CHECK(actual.getBinaryMask() == *expectedMask);
  }
}

void checkBothConnectivities(const BinaryImage& img) {
  for (const Connectivity conn : {CONN4, CONN8}) {
    const ConnectivityMap actual(img, conn);
    const RefMap ref
        = referenceLabel(img.width(), img.height(), conn, [&img](int x, int y) { return img.getPixel(x, y) == BLACK; });
    checkExactMatch(actual, ref, img.isNull() ? nullptr : &img);
  }
}

BinaryImage makeRandomBinary(int w, int h, double density, uint32_t seed, bool dirtyTail = false) {
  BinaryImage img(w, h, dirtyTail ? BLACK : WHITE);
  std::mt19937 rng(seed);
  std::uniform_real_distribution<double> dist(0.0, 1.0);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      img.setPixel(x, y, dist(rng) < density ? BLACK : WHITE);
    }
  }
  return img;
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ConnectivityMapTestSuite)

BOOST_AUTO_TEST_CASE(null_empty_full_and_narrow) {
  checkBothConnectivities(BinaryImage());
  const ConnectivityMap defaultMap;
  BOOST_CHECK(defaultMap.size().isEmpty());
  BOOST_CHECK(defaultMap.data() == nullptr);
  BOOST_CHECK(defaultMap.paddedData() == nullptr);
  BOOST_CHECK_EQUAL(defaultMap.maxLabel(), 0u);

  const int sizes[][2] = {{1, 1}, {1, 2}, {2, 1}, {1, 37}, {37, 1}, {2, 2}, {3, 5}, {32, 1}, {33, 1}, {64, 1}, {65, 1}};
  for (const auto& sz : sizes) {
    checkBothConnectivities(BinaryImage(sz[0], sz[1], WHITE));
    checkBothConnectivities(BinaryImage(sz[0], sz[1], BLACK));
  }
}

BOOST_AUTO_TEST_CASE(diagonals_bridges_corners_and_borders) {
  const int w = 67;
  const int h = 41;
  BinaryImage diag(w, h, WHITE);
  for (int i = 0; i < h; ++i) {
    diag.setPixel(i, i, BLACK);
    diag.setPixel(w - 1 - i, i, BLACK);
  }
  const ConnectivityMap c4(diag, CONN4);
  const ConnectivityMap c8(diag, CONN8);
  BOOST_CHECK_GT(c4.maxLabel(), c8.maxLabel());
  BOOST_CHECK_EQUAL(c8.maxLabel(), 1u);
  checkBothConnectivities(diag);

  // Corners and full borders with thin 1-pixel interior bridges.
  BinaryImage borders(w, h, WHITE);
  borders.setPixel(0, 0, BLACK);
  borders.setPixel(w - 1, 0, BLACK);
  borders.setPixel(0, h - 1, BLACK);
  borders.setPixel(w - 1, h - 1, BLACK);
  borders.fill(QRect(5, 0, w - 10, 1), BLACK);
  borders.fill(QRect(5, h - 1, w - 10, 1), BLACK);
  borders.fill(QRect(0, 5, 1, h - 10), BLACK);
  borders.fill(QRect(w - 1, 5, 1, h - 10), BLACK);
  // Thin bridge connecting top border to bottom border across a 32-bit word boundary.
  borders.fill(QRect(31, 0, 1, h / 2), BLACK);
  borders.fill(QRect(32, h / 2, 1, h - h / 2), BLACK);
  checkBothConnectivities(borders);
}

BOOST_AUTO_TEST_CASE(converging_regions_u_shapes_combs_spirals_and_checkerboards) {
  // Multiple U-shapes whose left arms start higher than right arms or vice versa,
  // testing union ordering and exact raster-order compaction.
  BinaryImage u(100, 40, WHITE);
  // Standard U (equal tops)
  u.fill(QRect(2, 2, 2, 15), BLACK);
  u.fill(QRect(12, 2, 2, 15), BLACK);
  u.fill(QRect(2, 15, 12, 2), BLACK);
  // Right arm starts higher than left arm (forces root from right to override left)
  u.fill(QRect(22, 6, 2, 15), BLACK);
  u.fill(QRect(34, 1, 2, 20), BLACK);
  u.fill(QRect(22, 19, 14, 2), BLACK);
  // Comb with many teeth merged at the bottom spanning 32/64 boundaries
  for (int x = 40; x < 98; x += 4) {
    const int topY = 2 + ((x / 4) % 5) * 2;
    u.fill(QRect(x, topY, 2, 26 - topY), BLACK);
  }
  u.fill(QRect(40, 26, 58, 2), BLACK);
  // Zigzag snake connecting top-right to bottom-left via bottom bridge
  for (int y = 30; y < 38; y += 2) {
    u.fill(QRect(4, y, 88, 1), BLACK);
    const int bridgeX = ((y / 2) % 2 == 0) ? 91 : 4;
    u.setPixel(bridgeX, y + 1, BLACK);
  }
  checkBothConnectivities(u);

  // Nested spiral.
  BinaryImage spiral(73, 73, WHITE);
  int left = 1;
  int top = 1;
  int right = 71;
  int bottom = 71;
  while (left <= right && top <= bottom) {
    for (int x = left; x <= right; ++x)
      spiral.setPixel(x, top, BLACK);
    for (int y = top; y <= bottom; ++y)
      spiral.setPixel(right, y, BLACK);
    if (bottom > top) {
      for (int x = right; x >= left + 2; --x)
        spiral.setPixel(x, bottom, BLACK);
    }
    if (left + 2 <= right && bottom - 2 > top) {
      for (int y = bottom; y >= top + 2; --y)
        spiral.setPixel(left + 2, y, BLACK);
    }
    left += 4;
    top += 4;
    right -= 4;
    bottom -= 4;
  }
  checkBothConnectivities(spiral);

  // Checkerboards (both phases, odd and even dimensions).
  for (const auto& sz : {QSize(31, 31), QSize(32, 32), QSize(33, 35), QSize(64, 65)}) {
    for (int phase : {0, 1}) {
      BinaryImage cb(sz, WHITE);
      for (int y = 0; y < sz.height(); ++y) {
        for (int x = 0; x < sz.width(); ++x) {
          if (((x + y) & 1) == phase) {
            cb.setPixel(x, y, BLACK);
          }
        }
      }
      checkBothConnectivities(cb);
    }
  }
}

BOOST_AUTO_TEST_CASE(widths_around_32_and_64_dirty_tail_and_random_densities) {
  const int widths[] = {1, 2, 3, 31, 32, 33, 63, 64, 65, 95, 96, 97, 127, 128, 129};
  const double densities[] = {0.05, 0.25, 0.5, 0.75, 0.95};
  uint32_t seed = 0xC0991100u;
  for (const int w : widths) {
    for (size_t di = 0; di < std::size(densities); ++di) {
      const bool dirtyTail = (di & 1) != 0;
      const BinaryImage img = makeRandomBinary(w, 29, densities[di], seed++, dirtyTail);
      checkBothConnectivities(img);
    }
  }
  // Explicitly leave garbage bits in the unused tail of the last word of a non-multiple-of-32 image.
  BinaryImage dirty(37, 13, WHITE);
  dirty.fill(QRect(0, 0, 3, 5), BLACK);
  dirty.fill(QRect(35, 7, 2, 4), BLACK);
  uint32_t* row0 = dirty.data();
  for (int y = 0; y < dirty.height(); ++y) {
    row0[y * dirty.wordsPerLine() + 1] |= 0x07ffffffu;  // bits 5..31 are unused tail
  }
  checkBothConnectivities(dirty);
}

BOOST_AUTO_TEST_CASE(large_page_and_many_components) {
  // Large page with scattered blocks and noise.
  BinaryImage large = makeRandomBinary(2048, 1024, 0.30, 0x51A6E001u);
  checkBothConnectivities(large);

  // Checkerboard 512x512 under CONN4 produces 131,072 (> 65,535) components.
  constexpr int kSide = 512;
  BinaryImage many(kSide, kSide, WHITE);
  for (int y = 0; y < kSide; ++y) {
    for (int x = y & 1; x < kSide; x += 2) {
      many.setPixel(x, y, BLACK);
    }
  }
  const ConnectivityMap c4(many, CONN4);
  BOOST_CHECK_EQUAL(c4.maxLabel(), static_cast<uint32_t>(kSide * kSide / 2));
  checkPaddingZero(c4);
  const ConnectivityMap c8(many, CONN8);
  BOOST_CHECK_EQUAL(c8.maxLabel(), 1u);
  checkPaddingZero(c8);
}

BOOST_AUTO_TEST_CASE(template_constructor_and_public_contract) {
  const int w = 39;
  const int h = 23;
  const int srcStride = 47;  // > width
  BinaryImage packed(w, h, WHITE);
  std::vector<uint8_t> buf8(static_cast<size_t>(h) * srcStride, 0);
  std::vector<int> bufInt(static_cast<size_t>(h) * srcStride, 0);
  std::mt19937 rng(0x7E491A7Eu);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const bool fg = (rng() % 100) < 42;
      if (fg) {
        packed.setPixel(x, y, BLACK);
        buf8[static_cast<size_t>(y) * srcStride + x] = static_cast<uint8_t>(1 + (rng() % 200));
        bufInt[static_cast<size_t>(y) * srcStride + x] = (rng() & 1) ? 7 : -3;
      }
    }
  }
  for (const Connectivity conn : {CONN4, CONN8}) {
    const RefMap ref
        = referenceLabel(w, h, conn, [&](int x, int y) { return buf8[static_cast<size_t>(y) * srcStride + x] != 0; });
    const ConnectivityMap m8(QSize(w, h), buf8.data(), srcStride, conn);
    const ConnectivityMap mInt(QSize(w, h), bufInt.data(), srcStride, conn);
    checkExactMatch(ConnectivityMap(packed, conn), ref);
    checkExactMatch(m8, ref);
    checkExactMatch(mInt, ref);
  }

  // Public contract: empty size constructor, copy, assign, swap, add/remove components.
  ConnectivityMap empty(QSize(10, 8));
  BOOST_CHECK_EQUAL(empty.maxLabel(), 0u);
  checkPaddingZero(empty);

  BinaryImage a(10, 8, WHITE);
  a.fill(QRect(1, 1, 2, 2), BLACK);
  a.fill(QRect(6, 5, 2, 2), BLACK);
  empty.addComponents(a, CONN8);
  BOOST_CHECK_EQUAL(empty.maxLabel(), 2u);

  ConnectivityMap copy(empty);
  BOOST_CHECK_EQUAL(copy.maxLabel(), 2u);
  ConnectivityMap assigned;
  assigned = copy;
  BOOST_CHECK_EQUAL(assigned.maxLabel(), 2u);

  BinaryImage single(10, 8, WHITE);
  single.setPixel(0, 7, BLACK);
  single.setPixel(9, 0, BLACK);
  assigned.addComponent(single);
  BOOST_CHECK_EQUAL(assigned.maxLabel(), 3u);

  assigned.removeComponents(std::unordered_set<uint32_t>{2u});
  BOOST_CHECK_EQUAL(assigned.maxLabel(), 2u);
  BOOST_CHECK_EQUAL(assigned.data()[7 * assigned.stride() + 0], 2u);
  BOOST_CHECK_EQUAL(assigned.data()[0 * assigned.stride() + 9], 2u);
  BOOST_CHECK_EQUAL(assigned.data()[5 * assigned.stride() + 6], 0u);

  ConnectivityMap other(QSize(10, 8));
  other.addComponent(single);
  assigned.addComponents(other);
  BOOST_CHECK_EQUAL(assigned.maxLabel(), 3u);

  BOOST_CHECK_THROW(assigned.addComponent(BinaryImage(3, 3, WHITE)), std::invalid_argument);
  BOOST_CHECK_THROW(assigned.addComponents(BinaryImage(3, 3, WHITE), CONN4), std::invalid_argument);
  BOOST_CHECK_THROW(assigned.addComponents(ConnectivityMap(QSize(3, 3))), std::invalid_argument);

  swap(assigned, empty);
  BOOST_CHECK_EQUAL(assigned.maxLabel(), 2u);
  BOOST_CHECK_EQUAL(empty.maxLabel(), 3u);
}

BOOST_AUTO_TEST_CASE(padded_size_bounds_and_overflow_rejection) {
  constexpr int kMaxInt = std::numeric_limits<int>::max();
  constexpr int kMinInt = std::numeric_limits<int>::min();

  struct ValidCase {
    int width;
    int height;
    int expectedStride;
    int expectedPaddedHeight;
    size_t expectedCount;
  };
  const ValidCase validCases[] = {
      {1, 1, 3, 3, 9},
      {39, 23, 41, 25, 1025},
      {715827880, 1, 715827882, 3, 2147483646u},
      {1, 715827880, 3, 715827882, 2147483646u},
      {46338, 46338, 46340, 46340, 2147395600u},
      {46339, 46338, 46341, 46340, 2147441940u},
      {46340, 46337, 46342, 46339, 2147441938u},
  };
  for (const auto& c : validCases) {
    const detail::PaddedMapSize layout = detail::computePaddedMapSize(c.width, c.height);
    BOOST_CHECK_EQUAL(layout.stride, c.expectedStride);
    BOOST_CHECK_EQUAL(layout.paddedHeight, c.expectedPaddedHeight);
    BOOST_CHECK_EQUAL(layout.elementCount, c.expectedCount);
  }

  // Raw products of 46340x46338 and 46339x46339 fit in int, while padding pushes
  // (width + 2) * (height + 2) past INT_MAX.
  BOOST_CHECK_LE(static_cast<int64_t>(46340) * 46338, static_cast<int64_t>(kMaxInt));
  BOOST_CHECK_LE(static_cast<int64_t>(46339) * 46339, static_cast<int64_t>(kMaxInt));

  const QSize invalidSizes[] = {
      QSize(0, 1),
      QSize(1, 0),
      QSize(-1, 5),
      QSize(5, -1),
      QSize(kMinInt, 1),
      QSize(1, kMinInt),
      QSize(kMaxInt, 1),
      QSize(kMaxInt - 1, 1),
      QSize(kMaxInt - 2, 1),
      QSize(1, kMaxInt),
      QSize(1, kMaxInt - 1),
      QSize(1, kMaxInt - 2),
      QSize(kMaxInt, kMaxInt),
      QSize(715827881, 1),
      QSize(1, 715827881),
      QSize(46340, 46338),
      QSize(46339, 46339),
      QSize(65535, 65535),
  };
  for (const QSize& sz : invalidSizes) {
    BOOST_CHECK_THROW(detail::computePaddedMapSize(sz.width(), sz.height()), std::invalid_argument);
    if (!sz.isEmpty()) {
      BOOST_CHECK_THROW(ConnectivityMap(sz, static_cast<const uint8_t*>(nullptr), 1, CONN4), std::invalid_argument);
      BOOST_CHECK_THROW(ConnectivityMap(sz, static_cast<const uint8_t*>(nullptr), 1, CONN8), std::invalid_argument);
      BOOST_CHECK_THROW(ConnectivityMap(sz, static_cast<const int*>(nullptr), 1, CONN4), std::invalid_argument);
      BOOST_CHECK_THROW(static_cast<void>(ConnectivityMap(sz)), std::invalid_argument);
    }
  }

  // Empty sizes return a null map without allocating or dereferencing src.
  for (const QSize& sz : {QSize(), QSize(0, 5), QSize(5, 0), QSize(-3, 4), QSize(kMinInt, 1)}) {
    const ConnectivityMap m(sz, static_cast<const uint8_t*>(nullptr), 1, CONN4);
    BOOST_CHECK(m.size().isEmpty());
    BOOST_CHECK_EQUAL(m.stride(), 0);
    BOOST_CHECK_EQUAL(m.maxLabel(), 0u);
    BOOST_CHECK(m.data() == nullptr);
    BOOST_CHECK(m.paddedData() == nullptr);
  }

  // Small valid images (1x1 and non-packed rows with srcStride > width).
  const uint8_t bgPixel = 0;
  const uint8_t fgPixel = 1;
  for (const Connectivity conn : {CONN4, CONN8}) {
    const ConnectivityMap mBg(QSize(1, 1), &bgPixel, 1, conn);
    checkExactMatch(mBg, referenceLabel(1, 1, conn, [](int, int) { return false; }));
    const ConnectivityMap mFg(QSize(1, 1), &fgPixel, 1, conn);
    checkExactMatch(mFg, referenceLabel(1, 1, conn, [](int, int) { return true; }));
  }

  constexpr int kSmallW = 5;
  constexpr int kSmallH = 3;
  constexpr int kSmallStride = 9;
  // Only the gaps between rows are padded. The last row ends at the end of the buffer.
  const uint8_t smallBuf[(kSmallH - 1) * kSmallStride + kSmallW] = {
      1, 0, 0, 0, 1, 9, 9, 9, 9, 0, 1, 0, 1, 0, 9, 9, 9, 9, 0, 0, 1, 0, 0,
  };
  for (const Connectivity conn : {CONN4, CONN8}) {
    const RefMap ref
        = referenceLabel(kSmallW, kSmallH, conn, [&](int x, int y) { return smallBuf[y * kSmallStride + x] != 0; });
    const ConnectivityMap m(QSize(kSmallW, kSmallH), smallBuf, kSmallStride, conn);
    checkExactMatch(m, ref);
  }
}

BOOST_AUTO_TEST_SUITE_END()

}  // namespace tests
}  // namespace imageproc
