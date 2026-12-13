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

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
