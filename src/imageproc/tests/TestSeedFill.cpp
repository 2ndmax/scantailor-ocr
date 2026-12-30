// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BWColor.h>
#include <BinaryImage.h>
#include <Connectivity.h>
#include <Grayscale.h>
#include <SeedFill.h>
#include <SeedFillGeneric.h>

#include <QImage>
#include <QPoint>
#include <QSize>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <vector>

#include "SeedFillSlow.h"
#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

BOOST_AUTO_TEST_SUITE(SeedFillTestSuite)

BOOST_AUTO_TEST_CASE(binary_fill_empty_and_reverse_scan_boundaries) {
  for (const Connectivity conn : {CONN4, CONN8}) {
    BOOST_CHECK(seedFill(BinaryImage(), BinaryImage(), conn).isNull());
    BOOST_CHECK_THROW(seedFill(BinaryImage(), BinaryImage(1, 1, BLACK), conn), std::invalid_argument);
    for (const QSize size : {QSize(1, 1), QSize(33, 1), QSize(70, 2), QSize(5, 5)}) {
      BinaryImage seed(size, WHITE);
      seed.setPixel(size.width() - 1, size.height() - 1, BLACK);
      const BinaryImage mask(size, BLACK);
      BOOST_CHECK(seedFill(seed, mask, conn) == mask);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_regression_1) {
  int seed_data[70 * 2] = {0};
  int mask_data[70 * 2] = {0};

  seed_data[32] = 1;
  seed_data[64] = 1;

  mask_data[32] = 1;
  mask_data[64] = 1;
  mask_data[70 + 31] = 1;
  mask_data[70 + 63] = 1;

  const BinaryImage seed(makeBinaryImage(seed_data, 70, 2));
  const BinaryImage mask(makeBinaryImage(mask_data, 70, 2));
  BOOST_CHECK(seedFill(seed, mask, CONN8) == mask);
}

BOOST_AUTO_TEST_CASE(test_regression_2) {
  int seed_data[70 * 2] = {0};
  int mask_data[70 * 2] = {0};

  seed_data[32] = 1;
  seed_data[64] = 1;

  mask_data[31] = 1;
  mask_data[63] = 1;
  mask_data[70 + 31] = 1;
  mask_data[70 + 63] = 1;

  const BinaryImage seed(makeBinaryImage(seed_data, 70, 2));
  const BinaryImage mask(makeBinaryImage(mask_data, 70, 2));
  BOOST_CHECK(seedFill(seed, mask, CONN8) == BinaryImage(70, 2, WHITE));
}

BOOST_AUTO_TEST_CASE(test_regression_3) {
  static const int seed_data[] = {1, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 1, 1, 0, 0, 0, 0, 1, 1, 1, 0, 0};

  static const int mask_data[] = {0, 1, 0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1};

  static const int fill_data[] = {0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0};

  const BinaryImage seed(makeBinaryImage(seed_data, 5, 5));
  const BinaryImage mask(makeBinaryImage(mask_data, 5, 5));
  const BinaryImage fill(makeBinaryImage(fill_data, 5, 5));

  BOOST_REQUIRE(seedFill(seed, mask, CONN8) == fill);
}

BOOST_AUTO_TEST_CASE(test_regression_4) {
  static const int seed_data[] = {0, 1, 1, 0, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0, 0, 1, 1, 1};

  static const int mask_data[] = {1, 1, 1, 0, 1, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1};

  static const int fill_data[] = {1, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1};

  const BinaryImage seed(makeBinaryImage(seed_data, 5, 5));
  const BinaryImage mask(makeBinaryImage(mask_data, 5, 5));
  const BinaryImage fill(makeBinaryImage(fill_data, 5, 5));
  BOOST_REQUIRE(seedFill(seed, mask, CONN4) == fill);
}

BOOST_AUTO_TEST_CASE(test_gray4_random) {
  for (int i = 0; i < 200; ++i) {
    const GrayImage seed(randomGrayImage(5, 5));
    const GrayImage mask(randomGrayImage(5, 5));
    const GrayImage fillNew(seedFillGray(seed, mask, CONN4));
    const GrayImage fillOld(seedFillGraySlow(seed, mask, CONN4));
    if (fillNew != fillOld) {
      BOOST_ERROR("fillNew != fillOld at iteration " << i);
      dumpGrayImage(seed, "seed");
      dumpGrayImage(mask, "mask");
      dumpGrayImage(fillOld, "fillOld");
      dumpGrayImage(fillNew, "fillNew");
      break;
    }
  }
}

BOOST_AUTO_TEST_CASE(test_gray8_random) {
  for (int i = 0; i < 200; ++i) {
    const GrayImage seed(randomGrayImage(5, 5));
    const GrayImage mask(randomGrayImage(5, 5));
    const GrayImage fillNew(seedFillGray(seed, mask, CONN8));
    const GrayImage fillOld(seedFillGraySlow(seed, mask, CONN8));
    if (fillNew != fillOld) {
      BOOST_ERROR("fillNew != fillOld at iteration " << i);
      dumpGrayImage(seed, "seed");
      dumpGrayImage(mask, "mask");
      dumpGrayImage(fillOld, "fillOld");
      dumpGrayImage(fillNew, "fillNew");
      break;
    }
  }
}

BOOST_AUTO_TEST_CASE(test_gray_vs_binary) {
  for (int i = 0; i < 200; ++i) {
    const BinaryImage binSeed(randomBinaryImage(5, 5));
    const BinaryImage binMask(randomBinaryImage(5, 5));
    const GrayImage graySeed(toGrayscale(binSeed.toQImage()));
    const GrayImage grayMask(toGrayscale(binMask.toQImage()));
    const BinaryImage fillBin4(seedFill(binSeed, binMask, CONN4));
    const BinaryImage fillBin8(seedFill(binSeed, binMask, CONN8));
    const GrayImage fillGray4(seedFillGray(graySeed, grayMask, CONN4));
    const GrayImage fillGray8(seedFillGray(graySeed, grayMask, CONN8));

    if (fillGray4 != GrayImage(fillBin4.toQImage())) {
      BOOST_ERROR("grayscale 4-fill != binary 4-fill at index " << i);
      dumpBinaryImage(binSeed, "seed");
      dumpBinaryImage(binMask, "mask");
      dumpBinaryImage(fillBin4, "bin_fill");
      dumpBinaryImage(BinaryImage(fillGray4), "gray_fill");
      break;
    }

    if (fillGray8 != GrayImage(fillBin8.toQImage())) {
      BOOST_ERROR("grayscale 8-fill != binary 8-fill at index " << i);
      dumpBinaryImage(binSeed, "seed");
      dumpBinaryImage(binMask, "mask");
      dumpBinaryImage(fillBin8, "bin_fill");
      dumpBinaryImage(BinaryImage(fillGray8), "gray_fill");
      break;
    }
  }
}

BOOST_AUTO_TEST_CASE(test_seed_fill_gray_slow_validation) {
  BOOST_CHECK(seedFillGraySlow(GrayImage(), GrayImage(), CONN4).isNull());
  BOOST_CHECK_THROW(seedFillGraySlow(GrayImage(), GrayImage(QSize(4, 4)), CONN4), std::invalid_argument);
  BOOST_CHECK_THROW(seedFillGraySlow(GrayImage(QSize(4, 4)), GrayImage(), CONN8), std::invalid_argument);
  BOOST_CHECK_THROW(seedFillGraySlow(GrayImage(QSize(4, 4)), GrayImage(QSize(5, 4)), CONN4), std::invalid_argument);
}

BOOST_AUTO_TEST_CASE(test_gray_reenqueue_regression) {
  std::mt19937 rng(0x5EED48u);
  std::uniform_int_distribution<int> dist(0, 9);

  for (const Connectivity conn : {CONN4, CONN8}) {
    for (int iter = 0; iter < 1000; ++iter) {
      GrayImage seed(QSize(5, 5));
      GrayImage mask(QSize(5, 5));
      for (int y = 0; y < 5; ++y) {
        uint8_t* seedLine = seed.data() + y * seed.stride();
        uint8_t* maskLine = mask.data() + y * mask.stride();
        for (int x = 0; x < 5; ++x) {
          seedLine[x] = static_cast<uint8_t>(dist(rng));
          maskLine[x] = static_cast<uint8_t>(dist(rng));
        }
      }
      const GrayImage fillNew(seedFillGray(seed, mask, conn));
      const GrayImage fillOld(seedFillGraySlow(seed, mask, conn));
      BOOST_REQUIRE(fillNew == fillOld);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_generic_mask_stride) {
  std::mt19937 rng(0x5721DEu);
  std::uniform_int_distribution<int> dist(0, 255);
  constexpr int w = 5;
  constexpr int h = 5;
  constexpr int paddedStride = 8;

  const auto spreadOp = [](const uint8_t a, const uint8_t b) { return std::min(a, b); };
  const auto maskOp = [](const uint8_t a, const uint8_t b) { return std::max(a, b); };

  for (const Connectivity conn : {CONN4, CONN8}) {
    for (int iter = 0; iter < 200; ++iter) {
      std::vector<uint8_t> seedTight(w * h);
      std::vector<uint8_t> maskTight(w * h);
      std::vector<uint8_t> maskPadded(paddedStride * h, 0xAA);

      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          seedTight[y * w + x] = static_cast<uint8_t>(dist(rng));
          const auto m = static_cast<uint8_t>(dist(rng));
          maskTight[y * w + x] = m;
          maskPadded[y * paddedStride + x] = m;
        }
      }

      std::vector<uint8_t> seedPadded = seedTight;
      seedFillGenericInPlace(spreadOp, maskOp, conn, seedTight.data(), w, QSize(w, h), maskTight.data(), w);
      seedFillGenericInPlace(spreadOp, maskOp, conn, seedPadded.data(), w, QSize(w, h), maskPadded.data(),
                             paddedStride);
      BOOST_REQUIRE(seedTight == seedPadded);
    }
  }
}

namespace {
template <typename T, typename SpreadOp, typename MaskOp>
std::vector<T> seedFillGenericSlowOracle(SpreadOp spreadOp,
                                         MaskOp maskOp,
                                         const Connectivity conn,
                                         std::vector<T> seed,
                                         const QSize size,
                                         const std::vector<T>& mask) {
  const int w = size.width();
  const int h = size.height();
  if (w == 0 || h == 0) {
    return seed;
  }
  for (int i = 0; i < w * h; ++i) {
    seed[i] = maskOp(seed[i], mask[i]);
  }
  bool changed = true;
  while (changed) {
    changed = false;
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        T best = seed[y * w + x];
        for (int dy = -1; dy <= 1; ++dy) {
          const int ny = y + dy;
          if (ny < 0 || ny >= h) {
            continue;
          }
          for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) {
              continue;
            }
            if (conn == CONN4 && dx != 0 && dy != 0) {
              continue;
            }
            const int nx = x + dx;
            if (nx < 0 || nx >= w) {
              continue;
            }
            best = spreadOp(best, seed[ny * w + nx]);
          }
        }
        const T next = maskOp(mask[y * w + x], best);
        if (next != seed[y * w + x]) {
          seed[y * w + x] = next;
          changed = true;
        }
      }
    }
  }
  return seed;
}

GrayImage makeGrayImageFromBytes(const int w, const int h, const std::vector<uint8_t>& pixels) {
  GrayImage img(QSize(w, h));
  for (int y = 0; y < h; ++y) {
    std::copy_n(pixels.data() + y * w, w, img.data() + y * img.stride());
  }
  return img;
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_gray_edge_sizes_and_word_boundaries) {
  std::mt19937 rng(0x050E11A1u);
  std::uniform_int_distribution<int> dist(0, 255);

  const QSize sizes[] = {
      QSize(1, 1),  QSize(1, 17), QSize(1, 65), QSize(17, 1), QSize(65, 1), QSize(2, 2),  QSize(3, 3),
      QSize(31, 1), QSize(32, 1), QSize(33, 1), QSize(63, 1), QSize(64, 1), QSize(65, 1), QSize(31, 2),
      QSize(32, 2), QSize(33, 2), QSize(63, 2), QSize(64, 2), QSize(65, 2), QSize(31, 5), QSize(32, 5),
      QSize(33, 5), QSize(63, 9), QSize(64, 9), QSize(65, 9),
  };

  for (const Connectivity conn : {CONN4, CONN8}) {
    for (const QSize size : sizes) {
      const int w = size.width();
      const int h = size.height();
      // Fixture sizes are bounded positive pairs (max 585 pixels); widen before multiplying.
      const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
      std::vector<uint8_t> seedBytes(pixelCount);
      std::vector<uint8_t> maskBytes(pixelCount);
      for (size_t i = 0; i < pixelCount; ++i) {
        seedBytes[i] = static_cast<uint8_t>(dist(rng));
        maskBytes[i] = static_cast<uint8_t>(dist(rng));
      }
      const GrayImage seed = makeGrayImageFromBytes(w, h, seedBytes);
      const GrayImage mask = makeGrayImageFromBytes(w, h, maskBytes);
      const GrayImage maskCopy = mask;
      GrayImage result = seed;
      seedFillGrayInPlace(result, mask, conn);
      const GrayImage expected = seedFillGraySlow(seed, mask, conn);
      BOOST_REQUIRE(result == expected);
      BOOST_REQUIRE(mask == maskCopy);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_gray_border_diagonal_plateau_and_holes) {
  constexpr int w = 65;
  constexpr int h = 65;

  // 1) Border snake + diagonal bridge distinguishing CONN4 and CONN8.
  {
    std::vector<uint8_t> seed(w * h, 255);
    std::vector<uint8_t> mask(w * h, 240);
    // Border track around all four edges with corners.
    for (int x = 0; x < w; ++x) {
      mask[x] = 20;
      mask[(h - 1) * w + x] = 20;
    }
    for (int y = 0; y < h; ++y) {
      mask[y * w] = 20;
      mask[y * w + (w - 1)] = 20;
    }
    // Diagonal stepping path from corner (1, 1) to (60, 60).
    for (int i = 1; i <= 60; ++i) {
      mask[i * w + i] = static_cast<uint8_t>(30 + i);
    }
    // Seed only at top-left corner (0, 0).
    seed[0] = 0;
    const GrayImage seedImg = makeGrayImageFromBytes(w, h, seed);
    const GrayImage maskImg = makeGrayImageFromBytes(w, h, mask);
    for (const Connectivity conn : {CONN4, CONN8}) {
      BOOST_REQUIRE(seedFillGray(seedImg, maskImg, conn) == seedFillGraySlow(seedImg, maskImg, conn));
    }
  }

  // 2) Multi-level plateaus and terraces.
  {
    std::vector<uint8_t> seed(w * h, 250);
    std::vector<uint8_t> mask(w * h, 220);
    for (int y = 5; y < h - 5; ++y) {
      for (int x = 5; x < w - 5; ++x) {
        const int ring = std::min({x - 5, y - 5, (w - 6) - x, (h - 6) - y});
        mask[y * w + x] = static_cast<uint8_t>(40 + (ring / 4) * 20);
      }
    }
    seed[32 * w + 32] = 10;
    seed[10 * w + 50] = 150;
    const GrayImage seedImg = makeGrayImageFromBytes(w, h, seed);
    const GrayImage maskImg = makeGrayImageFromBytes(w, h, mask);
    for (const Connectivity conn : {CONN4, CONN8}) {
      BOOST_REQUIRE(seedFillGray(seedImg, maskImg, conn) == seedFillGraySlow(seedImg, maskImg, conn));
    }
  }

  // 3) Framed hole-filling pattern matching detectPictures call 2.
  {
    std::vector<uint8_t> seed(w * h, 255);
    std::vector<uint8_t> mask(w * h, 200);
    for (int x = 0; x < w; ++x) {
      seed[x] = 0;
      seed[(h - 1) * w + x] = 0;
    }
    for (int y = 0; y < h; ++y) {
      seed[y * w] = 0;
      seed[y * w + (w - 1)] = 0;
    }
    // Outer wall leaving an enclosed bright hole and a narrow dark channel on one side.
    for (int y = 10; y < 55; ++y) {
      for (int x = 10; x < 55; ++x) {
        const bool isWall = (x == 10 || x == 54 || y == 10 || y == 54);
        mask[y * w + x] = isWall ? 180 : 20;
      }
    }
    mask[32 * w + 10] = 40;
    for (int x = 0; x < 10; ++x) {
      mask[32 * w + x] = 40;
    }
    const GrayImage seedImg = makeGrayImageFromBytes(w, h, seed);
    const GrayImage maskImg = makeGrayImageFromBytes(w, h, mask);
    for (const Connectivity conn : {CONN4, CONN8}) {
      BOOST_REQUIRE(seedFillGray(seedImg, maskImg, conn) == seedFillGraySlow(seedImg, maskImg, conn));
    }
  }
}

BOOST_AUTO_TEST_CASE(test_gray_long_serpentine_propagation_and_reenqueue) {
  // Construct a large 97x97 multi-level serpentine comb that forces > 4000 queue pushes
  // (spanning multiple FastQueue chunks) and repeated wave re-enqueues.
  constexpr int w = 97;
  constexpr int h = 97;
  std::vector<uint8_t> seed(w * h, 255);
  std::vector<uint8_t> mask(w * h, 255);

  int step = 0;
  for (int y = 1; y < h - 1; y += 2) {
    const bool leftToRight = ((y / 2) % 2) == 0;
    for (int k = 1; k < w - 1; ++k) {
      const int x = leftToRight ? k : (w - 1 - k);
      mask[y * w + x] = static_cast<uint8_t>(20 + (step % 17));
      ++step;
    }
    if (y + 2 < h - 1) {
      const int turnX = leftToRight ? (w - 2) : 1;
      mask[(y + 1) * w + turnX] = static_cast<uint8_t>(20 + (step % 17));
      ++step;
    }
  }
  // Place a dark seed at the very end of the serpentine so propagation sweeps backwards through
  // the entire comb during spread().
  seed[(h - 2) * w + (w - 2)] = 10;
  // Add a competing slightly lighter seed halfway to trigger plateau/re-enqueue updates.
  seed[(h / 2) * w + (w / 2)] = 25;

  const GrayImage seedImg = makeGrayImageFromBytes(w, h, seed);
  const GrayImage maskImg = makeGrayImageFromBytes(w, h, mask);
  for (const Connectivity conn : {CONN4, CONN8}) {
    BOOST_REQUIRE(seedFillGray(seedImg, maskImg, conn) == seedFillGraySlow(seedImg, maskImg, conn));
  }
}

BOOST_AUTO_TEST_CASE(test_generic_directions_types_strides_and_coord32) {
  std::mt19937 rng(0xC00D32u);
  std::uniform_int_distribution<int> dist8(0, 255);
  std::uniform_int_distribution<int> dist16(0, 65535);

  const auto minOp = [](const auto a, const auto b) { return a < b ? a : b; };
  const auto maxOp = [](const auto a, const auto b) { return a > b ? a : b; };

  // Test both (min, max) and (max, min), separate strides with sentinels, and Coord32 fallback.
  const QSize sizes[] = {QSize(1, 1), QSize(1, 33), QSize(33, 1), QSize(32, 7), QSize(33, 9), QSize(65, 5)};
  for (const Connectivity conn : {CONN4, CONN8}) {
    for (const QSize size : sizes) {
      const int w = size.width();
      const int h = size.height();
      const int seedStride = w + 5;
      const int maskStride = w + 11;
      constexpr uint8_t kSeedSentinel = 0x5A;
      constexpr uint8_t kMaskSentinel = 0xA5;

      // Fixture sizes are bounded positive pairs (max 325 pixels); widen before multiplying.
      const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
      std::vector<uint8_t> seedTight(pixelCount);
      std::vector<uint8_t> maskTight(pixelCount);
      for (size_t i = 0; i < pixelCount; ++i) {
        seedTight[i] = static_cast<uint8_t>(dist8(rng));
        maskTight[i] = static_cast<uint8_t>(dist8(rng));
      }

      for (const bool invert : {false, true}) {
        const auto runAndCheck = [&](const bool forceCoord32) {
          // Separate strides catch swapped seed/mask row offsets (max 350 and 396 elements).
          const size_t seedCount = static_cast<size_t>(seedStride) * static_cast<size_t>(h);
          const size_t maskCount = static_cast<size_t>(maskStride) * static_cast<size_t>(h);
          std::vector<uint8_t> seedPadded(seedCount, kSeedSentinel);
          std::vector<uint8_t> maskPadded(maskCount, kMaskSentinel);
          for (int y = 0; y < h; ++y) {
            std::copy_n(seedTight.data() + y * w, w, seedPadded.data() + y * seedStride);
            std::copy_n(maskTight.data() + y * w, w, maskPadded.data() + y * maskStride);
          }
          const std::vector<uint8_t> maskRef = maskPadded;

          std::vector<uint8_t> expected;
          if (!invert) {
            expected = seedFillGenericSlowOracle(minOp, maxOp, conn, seedTight, size, maskTight);
            if (forceCoord32) {
              if (conn == CONN4) {
                detail::seed_fill_generic::seedFillImplWithCoord<CONN4, uint8_t, detail::seed_fill_generic::Coord32>(
                    minOp, maxOp, seedPadded.data(), seedStride, size, maskPadded.data(), maskStride);
              } else {
                detail::seed_fill_generic::seedFillImplWithCoord<CONN8, uint8_t, detail::seed_fill_generic::Coord32>(
                    minOp, maxOp, seedPadded.data(), seedStride, size, maskPadded.data(), maskStride);
              }
            } else {
              seedFillGenericInPlace(minOp, maxOp, conn, seedPadded.data(), seedStride, size, maskPadded.data(),
                                     maskStride);
            }
          } else {
            expected = seedFillGenericSlowOracle(maxOp, minOp, conn, seedTight, size, maskTight);
            if (forceCoord32) {
              if (conn == CONN4) {
                detail::seed_fill_generic::seedFillImplWithCoord<CONN4, uint8_t, detail::seed_fill_generic::Coord32>(
                    maxOp, minOp, seedPadded.data(), seedStride, size, maskPadded.data(), maskStride);
              } else {
                detail::seed_fill_generic::seedFillImplWithCoord<CONN8, uint8_t, detail::seed_fill_generic::Coord32>(
                    maxOp, minOp, seedPadded.data(), seedStride, size, maskPadded.data(), maskStride);
              }
            } else {
              seedFillGenericInPlace(maxOp, minOp, conn, seedPadded.data(), seedStride, size, maskPadded.data(),
                                     maskStride);
            }
          }

          BOOST_REQUIRE(maskPadded == maskRef);
          for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
              BOOST_REQUIRE_EQUAL(seedPadded[y * seedStride + x], expected[y * w + x]);
            }
            for (int x = w; x < seedStride; ++x) {
              BOOST_REQUIRE_EQUAL(seedPadded[y * seedStride + x], kSeedSentinel);
            }
          }
        };
        runAndCheck(false);
        runAndCheck(true);
      }
    }

    // Non-uint8_t generic type (uint16_t) with separate strides.
    constexpr int w16 = 35;
    constexpr int h16 = 13;
    constexpr int sStride16 = w16 + 3;
    constexpr int mStride16 = w16 + 7;
    std::vector<uint16_t> seed16Tight(w16 * h16);
    std::vector<uint16_t> mask16Tight(w16 * h16);
    for (int i = 0; i < w16 * h16; ++i) {
      seed16Tight[i] = static_cast<uint16_t>(dist16(rng));
      mask16Tight[i] = static_cast<uint16_t>(dist16(rng));
    }
    std::vector<uint16_t> seed16(sStride16 * h16, 0xBEEFu);
    std::vector<uint16_t> mask16(mStride16 * h16, 0xCAFEu);
    for (int y = 0; y < h16; ++y) {
      std::copy_n(seed16Tight.data() + y * w16, w16, seed16.data() + y * sStride16);
      std::copy_n(mask16Tight.data() + y * w16, w16, mask16.data() + y * mStride16);
    }
    const auto mask16Ref = mask16;
    const auto expected16 = seedFillGenericSlowOracle(maxOp, minOp, conn, seed16Tight, QSize(w16, h16), mask16Tight);
    seedFillGenericInPlace(maxOp, minOp, conn, seed16.data(), sStride16, QSize(w16, h16), mask16.data(), mStride16);
    BOOST_REQUIRE(mask16 == mask16Ref);
    for (int y = 0; y < h16; ++y) {
      for (int x = 0; x < w16; ++x) {
        BOOST_REQUIRE_EQUAL(seed16[y * sStride16 + x], expected16[y * w16 + x]);
      }
      for (int x = w16; x < sStride16; ++x) {
        BOOST_REQUIRE_EQUAL(seed16[y * sStride16 + x], uint16_t(0xBEEFu));
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_gray_shared_buffer) {
  std::mt19937 rng(0x54A2EDu);
  std::uniform_int_distribution<int> dist(0, 255);
  for (const Connectivity conn : {CONN4, CONN8}) {
    for (const QSize size : {QSize(1, 1), QSize(33, 1), QSize(1, 33), QSize(33, 17)}) {
      const int w = size.width();
      const int h = size.height();
      // Fixture sizes are bounded positive pairs (max 561 pixels); widen before multiplying.
      const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
      std::vector<uint8_t> bytes(pixelCount);
      for (size_t i = 0; i < pixelCount; ++i) {
        bytes[i] = static_cast<uint8_t>(dist(rng));
      }
      GrayImage shared = makeGrayImageFromBytes(w, h, bytes);
      const GrayImage expected = seedFillGraySlow(shared, shared, conn);
      // Shared buffer: seed and mask alias the exact same pixel memory.
      seedFillGenericInPlace([](const uint8_t a, const uint8_t b) { return a < b ? a : b; },
                             [](const uint8_t a, const uint8_t b) { return a > b ? a : b; }, conn, shared.data(),
                             shared.stride(), shared.size(), shared.data(), shared.stride());
      BOOST_REQUIRE(shared == expected);
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
