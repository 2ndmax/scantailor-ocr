// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BinaryImage.h>
#include <ReduceThreshold.h>

#include <QImage>
#include <boost/test/unit_test.hpp>
#include <random>
#include <stdexcept>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

BOOST_AUTO_TEST_SUITE(ReduceThresholdTestSuite)

BOOST_AUTO_TEST_CASE(test_null_image) {
  BOOST_CHECK(ReduceThreshold(BinaryImage())(2).image().isNull());
}

BOOST_AUTO_TEST_CASE(test_small_image) {
  const int inp[] = {0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,

                     0, 0, 1, 0, 0, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0,

                     0, 0, 1, 0, 0, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,

                     0, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  const int out1[] = {0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  const int out2[] = {0, 0, 0, 1, 0, 0, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  const int out3[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 1, 1, 1};
  const int out4[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1};

  const BinaryImage img(makeBinaryImage(inp, 10, 8));

  BOOST_CHECK(makeBinaryImage(out1, 5, 4) == ReduceThreshold(img)(1));
  BOOST_CHECK(makeBinaryImage(out2, 5, 4) == ReduceThreshold(img)(2));
  BOOST_CHECK(makeBinaryImage(out3, 5, 4) == ReduceThreshold(img)(3));
  BOOST_CHECK(makeBinaryImage(out4, 5, 4) == ReduceThreshold(img)(4));
}

BOOST_AUTO_TEST_CASE(test_lines) {
  static const int inp[] = {0, 0, 0, 1, 1, 0, 1, 1, 0};
  static const int out1[] = {0, 1, 1, 1};
  static const int out2[] = {0, 1, 1, 1};
  static const int out3[] = {0, 0, 0, 1};
  static const int out4[] = {0, 0, 0, 1};

  BinaryImage img(makeBinaryImage(inp, 9, 1));

  BOOST_CHECK(makeBinaryImage(out1, 4, 1) == ReduceThreshold(img)(1));
  BOOST_CHECK(makeBinaryImage(out2, 4, 1) == ReduceThreshold(img)(2));
  BOOST_CHECK(makeBinaryImage(out3, 4, 1) == ReduceThreshold(img)(3));
  BOOST_CHECK(makeBinaryImage(out4, 4, 1) == ReduceThreshold(img)(4));

  img = makeBinaryImage(inp, 1, 9);

  BOOST_CHECK(makeBinaryImage(out1, 1, 4) == ReduceThreshold(img)(1));
  BOOST_CHECK(makeBinaryImage(out2, 1, 4) == ReduceThreshold(img)(2));
  BOOST_CHECK(makeBinaryImage(out3, 1, 4) == ReduceThreshold(img)(3));
  BOOST_CHECK(makeBinaryImage(out4, 1, 4) == ReduceThreshold(img)(4));
}

BOOST_AUTO_TEST_CASE(test_multiword_and_odd_sizes_against_oracle) {
  std::mt19937 rng(0x5CA1E0A1u);
  for (const int w : {1, 2, 7, 9, 31, 32, 33, 63, 64, 65, 97}) {
    for (const int h : {1, 2, 7, 9}) {
      BinaryImage src(w, h, WHITE);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          if ((rng() & 1u) != 0) {
            src.setPixel(x, y, BLACK);
          }
        }
      }

      const int dstW = (w == 1) ? 1 : (w / 2);
      const int dstH = (h == 1) ? 1 : (h / 2);
      BinaryImage prev;
      for (int threshold = 1; threshold <= 4; ++threshold) {
        const BinaryImage reduced = ReduceThreshold(src)(threshold);
        BOOST_REQUIRE(reduced.size() == QSize(dstW, dstH));

        for (int y = 0; y < dstH; ++y) {
          for (int x = 0; x < dstW; ++x) {
            int blacks = 0;
            if ((w == 1) && (h == 1)) {
              blacks = (src.getPixel(0, 0) == BLACK) ? 4 : 0;
            } else if (h == 1) {
              const int pair = (src.getPixel(2 * x, 0) == BLACK) + (src.getPixel(2 * x + 1, 0) == BLACK);
              blacks = (pair == 2) ? 4 : ((pair == 1) ? 2 : 0);
            } else if (w == 1) {
              const int pair = (src.getPixel(0, 2 * y) == BLACK) + (src.getPixel(0, 2 * y + 1) == BLACK);
              blacks = (pair == 2) ? 4 : ((pair == 1) ? 2 : 0);
            } else {
              blacks = (src.getPixel(2 * x, 2 * y) == BLACK) + (src.getPixel(2 * x + 1, 2 * y) == BLACK)
                       + (src.getPixel(2 * x, 2 * y + 1) == BLACK) + (src.getPixel(2 * x + 1, 2 * y + 1) == BLACK);
            }
            const BWColor expected = (blacks >= threshold) ? BLACK : WHITE;
            BOOST_REQUIRE_MESSAGE(reduced.getPixel(x, y) == expected, "Mismatch at w=" << w << " h=" << h
                                                                                       << " t=" << threshold << " ("
                                                                                       << x << "," << y << ")");
            // Monotonicity invariant: higher threshold can never turn WHITE into BLACK.
            if (!prev.isNull() && (reduced.getPixel(x, y) == BLACK)) {
              BOOST_REQUIRE(prev.getPixel(x, y) == BLACK);
            }
          }
        }
        prev = reduced;
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_constant_and_invalid_threshold_invariants) {
  for (const BWColor color : {WHITE, BLACK}) {
    const BinaryImage solid(65, 19, color);
    for (int t = 1; t <= 4; ++t) {
      const BinaryImage reduced = ReduceThreshold(solid)(t);
      BOOST_REQUIRE(reduced.size() == QSize(32, 9));
      BOOST_CHECK(reduced == BinaryImage(32, 9, color));
    }
  }

  const BinaryImage img(10, 10, WHITE);
  BOOST_CHECK_THROW(ReduceThreshold(img).reduce(0), std::invalid_argument);
  BOOST_CHECK_THROW(ReduceThreshold(img).reduce(5), std::invalid_argument);
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc