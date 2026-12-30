// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BWColor.h>
#include <BinaryImage.h>
#include <SEDM.h>
#include <ThreadBudget.h>

#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstring>
#include <type_traits>
#include <utility>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

BOOST_AUTO_TEST_SUITE(SEDMTestSuite)

bool verifySEDM(const SEDM& sedm, const uint32_t* control) {
  const uint32_t* line = sedm.data();
  for (int y = 0; y < sedm.size().height(); ++y) {
    for (int x = 0; x < sedm.size().width(); ++x) {
      if (line[x] != *control) {
        return false;
      }
      ++control;
    }
    line += sedm.stride();
  }
  return true;
}

BOOST_AUTO_TEST_CASE(test1) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0,
                            0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0,
                            0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const uint32_t out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0,
                                 0, 0, 1, 4, 4, 4, 1, 0, 0, 0, 0, 1, 4, 9, 4, 1, 0, 0, 0, 0, 1, 4, 4, 4, 1, 0, 0,
                                 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const SEDM sedm(img, SEDM::DIST_TO_WHITE, SEDM::DIST_TO_NO_BORDERS);
  BOOST_CHECK(verifySEDM(sedm, out));
}

BOOST_AUTO_TEST_CASE(test_move_semantics) {
  static_assert(std::is_nothrow_move_constructible_v<SEDM>);
  static_assert(std::is_nothrow_move_assignable_v<SEDM>);
  static_assert(std::is_nothrow_swappable_v<SEDM>);

  static const int inp[] = {0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0};
  static const uint32_t expected[] = {0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 1, 4, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0};

  // Move construction transfers the distance buffer without copying.
  SEDM src(makeBinaryImage(inp, 5, 5), SEDM::DIST_TO_WHITE, SEDM::DIST_TO_NO_BORDERS);
  const uint32_t* const origPtr = src.data();
  const QSize origSize = src.size();
  const int origStride = src.stride();
  BOOST_REQUIRE(origPtr != nullptr);
  BOOST_REQUIRE(verifySEDM(src, expected));

  SEDM moved(std::move(src));
  BOOST_CHECK(src.data() == nullptr);
  BOOST_CHECK(src.size().isEmpty());
  BOOST_CHECK_EQUAL(src.stride(), 0);
  BOOST_CHECK(src.findPeaksDestructive().isNull());
  BOOST_CHECK(moved.data() == origPtr);
  BOOST_CHECK(moved.size() == origSize);
  BOOST_CHECK_EQUAL(moved.stride(), origStride);
  BOOST_CHECK(verifySEDM(moved, expected));

  // Move construction from a null map leaves both null.
  SEDM nullSrc;
  SEDM nullMoved(std::move(nullSrc));
  BOOST_CHECK(nullSrc.data() == nullptr);
  BOOST_CHECK(nullSrc.size().isEmpty());
  BOOST_CHECK_EQUAL(nullSrc.stride(), 0);
  BOOST_CHECK(nullMoved.data() == nullptr);
  BOOST_CHECK(nullMoved.size().isEmpty());
  BOOST_CHECK_EQUAL(nullMoved.stride(), 0);

  // Move assignment replaces populated target and adopts source's buffer.
  SEDM target(BinaryImage(3, 3, BLACK), SEDM::DIST_TO_WHITE, SEDM::DIST_TO_ALL_BORDERS);
  const uint32_t* const movedPtr = moved.data();
  target = std::move(moved);
  BOOST_CHECK(moved.data() == nullptr);
  BOOST_CHECK(moved.size().isEmpty());
  BOOST_CHECK_EQUAL(moved.stride(), 0);
  BOOST_CHECK(target.data() == movedPtr);
  BOOST_CHECK(target.size() == origSize);
  BOOST_CHECK_EQUAL(target.stride(), origStride);
  BOOST_CHECK(verifySEDM(target, expected));

  // Self move-assignment preserves buffer and contents.
  SEDM& alias = target;
  target = std::move(alias);
  BOOST_CHECK(target.data() == movedPtr);
  BOOST_CHECK(target.size() == origSize);
  BOOST_CHECK_EQUAL(target.stride(), origStride);
  BOOST_CHECK(verifySEDM(target, expected));

  // Move assignment from a null map leaves target null.
  target = std::move(nullMoved);
  BOOST_CHECK(target.data() == nullptr);
  BOOST_CHECK(target.size().isEmpty());
  BOOST_CHECK_EQUAL(target.stride(), 0);
}

BOOST_AUTO_TEST_CASE(test_sedm_matches_across_thread_counts_and_borders) {
  const int w = 257;
  const int h = 193;
  BinaryImage img(w, h, WHITE);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (((x * 13 + y * 29) % 47 == 0) || ((x >= 40 && x < 180) && (y >= 30 && y < 140))) {
        img.setPixel(x, y, BLACK);
      }
    }
  }

  const int savedThreads = ThreadBudget::maxThreads();
  const int multiThreads = std::min(4, ThreadBudget::availableThreads());
  for (const SEDM::DistType distType : {SEDM::DIST_TO_WHITE, SEDM::DIST_TO_BLACK}) {
    for (const SEDM::Borders borders :
         {SEDM::DIST_TO_NO_BORDERS, SEDM::DIST_TO_ALL_BORDERS, SEDM::DIST_TO_VERT_BORDERS}) {
      ThreadBudget::setMaxThreads(1);
      const SEDM single(img, distType, borders);
      ThreadBudget::setMaxThreads(multiThreads);
      const SEDM multi(img, distType, borders);
      ThreadBudget::setMaxThreads(savedThreads);

      BOOST_REQUIRE(single.size() == multi.size());
      BOOST_REQUIRE_EQUAL(single.stride(), multi.stride());
      for (int y = 0; y < h; ++y) {
        BOOST_REQUIRE_EQUAL(std::memcmp(single.data() + static_cast<size_t>(y) * single.stride(),
                                        multi.data() + static_cast<size_t>(y) * multi.stride(),
                                        static_cast<size_t>(w) * sizeof(uint32_t)),
                            0);
      }
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc