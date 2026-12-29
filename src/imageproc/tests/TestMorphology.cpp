// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BWColor.h>
#include <BinaryImage.h>
#include <GrayImage.h>
#include <Morphology.h>
#include <ThreadBudget.h>

#include <QImage>
#include <QPoint>
#include <QSize>
#include <algorithm>
#include <atomic>
#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

BOOST_AUTO_TEST_SUITE(MorphologyTestSuite)

BOOST_AUTO_TEST_CASE(test_dilate_1x1) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  BOOST_CHECK(dilateBrick(img, QSize(1, 1), img.rect()) == img);
}

BOOST_AUTO_TEST_CASE(test_dilate_1x1_gray) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0,
                            0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const GrayImage img(makeGrayImage(inp, 9, 9));
  BOOST_CHECK(dilateGray(img, QSize(1, 1), img.rect()) == img);
}

BOOST_AUTO_TEST_CASE(test_dilate_1x1_shift_black) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1,
                            0, 0, 0, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1,
                            0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(dilateBrick(img, QSize(1, 1), img.rect().translated(2, 2), BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_1x1_shift_gray) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0,
                            0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 5, 5, 0, 0, 0, 0, 0, 0, 0, 5, 5, 6, 5, 0, 0, 0, 0, 0, 5, 5,
                            0, 0, 0, 0, 0, 3, 0, 5, 5, 0, 4, 0, 0, 0, 0, 0, 5, 5, 0, 0, 0, 0, 0, 0, 0, 5, 5,
                            0, 0, 0, 0, 0, 0, 0, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5};

  const GrayImage img(makeGrayImage(inp, 9, 9));
  const GrayImage control(makeGrayImage(out, 9, 9));
  BOOST_CHECK(dilateGray(img, QSize(1, 1), img.rect().translated(2, 2), 5) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_3x1_gray) {
  static const int inp[] = {9, 4, 2, 3, 9, 9, 9, 9, 1, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9,
                            9, 3, 9, 3, 9, 9, 9, 9, 9, 9, 9, 9, 2, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 5, 2, 9,
                            9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};

  static const int out[] = {4, 2, 2, 2, 3, 9, 9, 1, 1, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9,
                            3, 3, 3, 3, 3, 9, 9, 9, 9, 9, 9, 2, 2, 2, 2, 9, 9, 9, 9, 9, 9, 9, 9, 5, 2, 2, 2,
                            9, 9, 9, 9, 9, 2, 2, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};

  const GrayImage img(makeGrayImage(inp, 9, 9));
  const GrayImage control(makeGrayImage(out, 9, 9));
  BOOST_CHECK(dilateGray(img, QSize(3, 1), img.rect()) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_1x3_gray) {
  static const int inp[] = {9, 4, 9, 9, 9, 9, 9, 9, 1, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9,
                            9, 3, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 5, 2, 9,
                            9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};

  static const int out[] = {9, 4, 9, 9, 9, 9, 9, 9, 1, 9, 2, 9, 9, 9, 9, 9, 9, 1, 9, 2, 9, 9, 9, 9, 9, 9, 9,
                            9, 2, 9, 2, 9, 9, 9, 9, 9, 9, 3, 9, 2, 9, 9, 5, 2, 9, 9, 9, 9, 2, 9, 9, 5, 2, 9,
                            9, 9, 9, 2, 9, 9, 5, 2, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};

  const GrayImage img(makeGrayImage(inp, 9, 9));
  const GrayImage control(makeGrayImage(out, 9, 9));
  BOOST_CHECK(dilateGray(img, QSize(1, 3), img.rect()) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_1x20_gray) {
  static const int inp[] = {9, 4, 9, 9, 9, 9, 9, 9, 1, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9,
                            9, 3, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 5, 2, 9,
                            9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};

  static const int out[] = {9, 2, 9, 2, 9, 9, 5, 2, 1, 9, 2, 9, 2, 9, 9, 5, 2, 1, 9, 2, 9, 2, 9, 9, 5, 2, 1,
                            9, 2, 9, 2, 9, 9, 5, 2, 1, 9, 2, 9, 2, 9, 9, 5, 2, 1, 9, 2, 9, 2, 9, 9, 5, 2, 1,
                            9, 2, 9, 2, 9, 9, 5, 2, 1, 9, 2, 9, 2, 9, 9, 5, 2, 1, 9, 2, 9, 2, 9, 9, 5, 2, 1};

  const GrayImage img(makeGrayImage(inp, 9, 9));
  const GrayImage control(makeGrayImage(out, 9, 9));
  BOOST_CHECK(dilateGray(img, QSize(1, 20), img.rect()) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_3x3_white) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0,
                            1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1, 1,
                            0, 0, 1, 1, 1, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(dilateBrick(img, QSize(3, 3), img.rect(), WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_3x3_gray) {
  static const int inp[] = {9, 4, 9, 9, 9, 9, 9, 9, 1, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9,
                            9, 3, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 5, 2, 9,
                            9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};

  static const int out[] = {4, 4, 4, 9, 9, 9, 9, 1, 1, 2, 2, 2, 9, 9, 9, 9, 1, 1, 2, 2, 2, 9, 9, 9, 9, 9, 9,
                            2, 2, 2, 2, 2, 9, 9, 9, 9, 3, 3, 2, 2, 2, 5, 2, 2, 2, 9, 9, 2, 2, 2, 5, 2, 2, 2,
                            9, 9, 2, 2, 2, 5, 2, 2, 2, 9, 9, 2, 2, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};

  const GrayImage img(makeGrayImage(inp, 9, 9));
  const GrayImage control(makeGrayImage(out, 9, 9));
  BOOST_CHECK(dilateGray(img, QSize(3, 3), img.rect()) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_3x3_gray_shrinked) {
  static const int inp[] = {9, 4, 9, 9, 9, 9, 9, 9, 1, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9,
                            9, 3, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 5, 2, 9,
                            9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};

  static const int out[] = {2, 2, 9, 9, 9, 9, 1, 2, 2, 9, 9, 9, 9, 9, 2, 2, 2, 2, 9, 9, 9, 3, 2, 2, 2,
                            5, 2, 2, 9, 2, 2, 2, 5, 2, 2, 9, 2, 2, 2, 5, 2, 2, 9, 2, 2, 2, 9, 9, 9};

  const GrayImage img(makeGrayImage(inp, 9, 9));
  const GrayImage control(makeGrayImage(out, 7, 7));
  const QRect dstArea(img.rect().adjusted(1, 1, -1, -1));
  BOOST_CHECK(dilateGray(img, QSize(3, 3), dstArea) == control);
}

BOOST_AUTO_TEST_CASE(test_open_1x2_gray) {
  static const int inp[] = {9, 4, 9, 9, 9, 9, 9, 9, 1, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9,
                            9, 3, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 5, 2, 9,
                            9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 1, 2, 3, 4, 5, 6, 7, 8, 9};

  static const int out[] = {9, 4, 9, 9, 9, 9, 9, 9, 1, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 3, 9, 9, 9, 9, 9, 9, 9,
                            9, 3, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 2, 9, 9, 9, 9, 9,
                            9, 9, 9, 2, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 1, 2, 3, 4, 5, 6, 7, 8, 9};

  const GrayImage img(makeGrayImage(inp, 9, 9));
  const GrayImage control(makeGrayImage(out, 9, 9));
  BOOST_CHECK(openGray(img, QSize(1, 2), 0x00) == control);
}

BOOST_AUTO_TEST_CASE(test_close_2x1_gray) {
  // A brick of even size is not symmetric around its origin, so the
  // intermediate image has to be extended on the correct side.
  static const int inp[] = {1, 9, 1, 9, 9, 9};
  static const int out[] = {1, 1, 1, 9, 9, 9};

  const GrayImage img(makeGrayImage(inp, 6, 1));
  const GrayImage control(makeGrayImage(out, 6, 1));
  BOOST_CHECK(closeGray(img, QSize(2, 1), 0xff) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_5x5_white) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1,
                            1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1,
                            0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 1, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(dilateBrick(img, QSize(5, 5), img.rect(), WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_3x3_narrowing_white) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[]
      = {0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 4, 9));
  const QRect dstRect(5, 0, 4, 9);

  BOOST_CHECK(dilateBrick(img, QSize(3, 3), dstRect, WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_5x5_narrowing_white) {
  static const int inp[]
      = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {
      // 1, 1, 0, 0, 1, 1,
      1, 1, 0, 0, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 0, 0,
      0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1
      // 0, 0, 0, 1, 1, 1,
      // 0, 0, 0, 1, 1, 1,
      // 0, 0, 0, 1, 1, 1
  };

  const BinaryImage img(makeBinaryImage(inp, 11, 9));
  const BinaryImage control(makeBinaryImage(out, 6, 5));
  const QRect dstRect(4, 1, 6, 5);

  BOOST_CHECK(dilateBrick(img, QSize(5, 5), dstRect, WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_3x3_narrowing_black) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[]
      = {1, 1, 1, 1, 0, 0, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 4, 9));
  const QRect dstRect(QRect(5, 0, 4, 9));

  BOOST_CHECK(dilateBrick(img, QSize(3, 3), dstRect, BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_3x3_widening_white) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {
      0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 1,
      1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 0,
      1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 1, 1,
      1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  };

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 11, 11));
  const QRect dstRect(img.rect().adjusted(-1, -1, 1, 1));

  BOOST_CHECK(dilateBrick(img, QSize(3, 3), dstRect, WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_3x3_widening_black) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1,
      1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0,
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 1,
      1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  };

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 11, 11));
  const QRect dstRect(img.rect().adjusted(-1, -1, 1, 1));

  BOOST_CHECK(dilateBrick(img, QSize(3, 3), dstRect, BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_3x1_out_of_brick_white) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,
                            0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));
  const Brick brick(QSize(3, 1), QPoint(-1, 0));

  BOOST_CHECK(dilateBrick(img, brick, img.rect(), WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_dilate_1x3_out_of_brick_black) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                            0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0,
                            0, 0, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));
  const Brick brick(QSize(1, 3), QPoint(0, -1));

  BOOST_CHECK(dilateBrick(img, brick, img.rect(), BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_large_dilate) {
  BinaryImage img(110, 110);
  img.fill(WHITE);
  const QRect initialRect(img.rect().center(), QSize(1, 1));
  img.fill(initialRect, BLACK);

  const Brick brick(QSize(80, 80));
  const QRect extendedRect(initialRect.adjusted(brick.minX(), brick.minY(), brick.maxX(), brick.maxY()));

  BinaryImage control(img);
  control.fill(extendedRect, BLACK);

  BOOST_CHECK(dilateBrick(img, brick, img.rect(), WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_erode_1x1) {
  static const int inp[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  BOOST_CHECK(erodeBrick(img, QSize(1, 1), img.rect()) == img);
}

BOOST_AUTO_TEST_CASE(test_erode_3x3_assymmetric_black) {
  static const int inp[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1};

  static const int out[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1,
                            1, 1, 1, 1, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0,
                            1, 1, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));
  const Brick brick(QSize(3, 3), QPoint(0, 1));

  BOOST_CHECK(erodeBrick(img, brick, img.rect(), BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_erode_3x3_assymmetric_white) {
  static const int inp[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 0, 1, 1,
                            0, 0, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0,
                            0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));
  const Brick brick(QSize(3, 3), QPoint(0, 1));

  BOOST_CHECK(erodeBrick(img, brick, img.rect(), WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_erode_11x11_white) {
  static const int inp[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));
  const Brick brick(QSize(11, 11));

  BOOST_CHECK(erodeBrick(img, brick, img.rect(), WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_open_2x2_white) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 1};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(openBrick(img, QSize(2, 2), img.rect(), WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_open_2x2_black) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 1};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(openBrick(img, QSize(2, 2), img.rect(), BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_open_2x2_shifted_white) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 1};

  static const int out[] = {// 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0,
                            0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));
  const QRect dstRect(img.rect().translated(2, 1));

  BOOST_CHECK(openBrick(img, QSize(2, 2), dstRect, WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_open_2x2_shifted_black) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 1};

  static const int out[] = {// 0, 0, 0, 0, 0, 0, 1, 1, 1
                            0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1,
                            0, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1,
                            0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));
  const QRect dstRect(img.rect().translated(2, 1));

  BOOST_CHECK(openBrick(img, QSize(2, 2), dstRect, BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_open_2x2_narrowing) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 1};

  static const int out[] = {// 0, 0, 0, 0,
                            // 0, 0, 0, 0
                            0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 4, 4));
  const QRect dstRect(img.rect().adjusted(2, 2, -3, -3));

  BOOST_CHECK(openBrick(img, QSize(2, 2), dstRect, WHITE) == control);
  BOOST_CHECK(openBrick(img, QSize(2, 2), dstRect, BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_close_2x2_white) {
  static const int inp[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1,
                            1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1,
                            0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0};

  static const int out[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1,
                            1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1,
                            0, 1, 0, 0, 1, 1, 1, 1, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(closeBrick(img, QSize(2, 2), img.rect(), WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_close_2x2_black) {
  static const int inp[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1,
                            1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1,
                            0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0};

  static const int out[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1,
                            1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1,
                            1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(closeBrick(img, QSize(2, 2), img.rect(), BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_close_2x2_shifted_white) {
  static const int inp[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1,
                            1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1,
                            0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0};

  static const int out[] = {// 1, 1, 1, 1, 1, 1, 1, 0, 0,
                            1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0,
                            1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0,
                            0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));
  const QRect dstRect(img.rect().translated(2, 1));

  BOOST_CHECK(closeBrick(img, QSize(2, 2), dstRect, WHITE) == control);
}

BOOST_AUTO_TEST_CASE(test_close_2x2_shifted_black) {
  static const int inp[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1,
                            1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1,
                            0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0};

  static const int out[] = {// 1, 1, 1, 1, 1, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1,
                            1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1,
                            0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));
  const QRect dstRect(img.rect().translated(2, 1));

  BOOST_CHECK(closeBrick(img, QSize(2, 2), dstRect, BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_close_2x2_narrowing) {
  static const int inp[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1,
                            1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1,
                            0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0};

  static const int out[] = {// 0, 0, 0, 0,
                            // 0, 0, 0, 0
                            0, 0, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1};

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 4, 4));
  const QRect dstRect(img.rect().adjusted(2, 2, -3, -3));

  BOOST_CHECK(closeBrick(img, QSize(2, 2), dstRect, WHITE) == control);
  BOOST_CHECK(closeBrick(img, QSize(2, 2), dstRect, BLACK) == control);
}

BOOST_AUTO_TEST_CASE(test_hmm_1) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 0, 1, 0,
                            0, 1, 0, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0,
                            0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const char pattern[]
      = "?X?"
        "X X"
        "?X?";
  const QPoint origin(1, 1);

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(hitMissMatch(img, WHITE, pattern, 3, 3, origin) == control);
  BOOST_CHECK(hitMissMatch(img, BLACK, pattern, 3, 3, origin) == control);
}

BOOST_AUTO_TEST_CASE(test_hmm_surroundings_1) {
  static const int inp[] = {0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0,
                            0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0,
                            0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out_white[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out_black[] = {0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const char pattern[]
      = "?X?"
        "X X"
        "?X?";
  const QPoint origin(1, 1);

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage controlW(makeBinaryImage(out_white, 9, 9));
  const BinaryImage controlB(makeBinaryImage(out_black, 9, 9));

  BOOST_CHECK(hitMissMatch(img, WHITE, pattern, 3, 3, origin) == controlW);
  BOOST_CHECK(hitMissMatch(img, BLACK, pattern, 3, 3, origin) == controlB);
}

BOOST_AUTO_TEST_CASE(test_hmm_surroundings_2) {
  static const int inp[] = {0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0,
                            0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0,
                            0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const char pattern[]
      = "?X?"
        "X X"
        "?X?";
  const QPoint origin(1, 0);

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(hitMissMatch(img, WHITE, pattern, 3, 3, origin) == control);
  BOOST_CHECK(hitMissMatch(img, BLACK, pattern, 3, 3, origin) == control);
}

BOOST_AUTO_TEST_CASE(test_hmm_cornercase_1) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 0, 1, 0,
                            0, 1, 0, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const char pattern[]
      = "?X?"
        "X X"
        "?X?";
  const QPoint origin(10, 0);

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(hitMissMatch(img, WHITE, pattern, 3, 3, origin) == control);
  BOOST_CHECK(hitMissMatch(img, BLACK, pattern, 3, 3, origin) == control);
}

BOOST_AUTO_TEST_CASE(test_hmm_cornercase_2) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 0, 1, 0,
                            0, 1, 0, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static const char pattern[]
      = "?X?"
        "X X"
        "?X?";
  const QPoint origin(0, 9);

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(hitMissMatch(img, WHITE, pattern, 3, 3, origin) == control);
  BOOST_CHECK(hitMissMatch(img, BLACK, pattern, 3, 3, origin) == control);
}

BOOST_AUTO_TEST_CASE(test_hmr_1) {
  static const int inp[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 1, 0, 1, 1, 0, 0, 0, 1, 0, 1, 1, 1, 1, 0,
                            0, 0, 1, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0};

  static const int out[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
                            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 0, 1, 1, 1, 1, 0,
                            0, 0, 1, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0};

  static const char pattern[]
      = " - "
        "X+X"
        "XXX";

  const BinaryImage img(makeBinaryImage(inp, 9, 9));
  const BinaryImage control(makeBinaryImage(out, 9, 9));

  BOOST_CHECK(hitMissReplace(img, WHITE, pattern, 3, 3) == control);
  BOOST_CHECK(hitMissReplace(img, BLACK, pattern, 3, 3) == control);
}

BOOST_AUTO_TEST_CASE(test_open_close_brick_empty_and_disjoint_area) {
  const BinaryImage img(10, 10, BLACK);

  BOOST_CHECK_THROW(openBrick(img, QSize(3, 3), QRect(0, 0, 0, 5), WHITE), std::invalid_argument);
  BOOST_CHECK_THROW(closeBrick(img, QSize(3, 3), QRect(0, 0, 5, 0), BLACK), std::invalid_argument);

  const QRect disjoint(50, 50, 4, 4);
  BOOST_CHECK(openBrick(img, QSize(3, 3), disjoint, WHITE) == BinaryImage(4, 4, WHITE));
  BOOST_CHECK(openBrick(img, QSize(3, 3), disjoint, BLACK) == BinaryImage(4, 4, BLACK));
  BOOST_CHECK(closeBrick(img, QSize(3, 3), disjoint, WHITE) == BinaryImage(4, 4, WHITE));
  BOOST_CHECK(closeBrick(img, QSize(3, 3), disjoint, BLACK) == BinaryImage(4, 4, BLACK));
}

BOOST_AUTO_TEST_CASE(test_hit_miss_invalid_pattern) {
  const BinaryImage img(5, 5, WHITE);
  const char validPattern[] = "X X";

  BOOST_CHECK_THROW(hitMissMatch(img, WHITE, nullptr, 3, 1, QPoint(0, 0)), std::invalid_argument);
  BOOST_CHECK_THROW(hitMissMatch(img, WHITE, validPattern, 0, 1, QPoint(0, 0)), std::invalid_argument);
  BOOST_CHECK_THROW(hitMissMatch(img, WHITE, validPattern, 1, -1, QPoint(0, 0)), std::invalid_argument);

  BOOST_CHECK_THROW(hitMissReplace(img, WHITE, nullptr, 3, 1), std::invalid_argument);
  BOOST_CHECK_THROW(hitMissReplace(img, WHITE, validPattern, 0, 1), std::invalid_argument);
  BOOST_CHECK_THROW(hitMissReplace(img, WHITE, validPattern, 1, 0), std::invalid_argument);
}

BOOST_AUTO_TEST_CASE(gray_extrema_match_direct_neighborhood_scan) {
  GrayImage src(QSize(13, 9));
  for (int y = 0; y < src.height(); ++y) {
    for (int x = 0; x < src.width(); ++x) {
      src.data()[y * src.stride() + x] = static_cast<uint8_t>((x * 53 + y * 31) % 256);
    }
  }
  const QRect area(-2, 1, 17, 11);
  const uint8_t outside = 113;
  for (const QSize size : {QSize(4, 1), QSize(1, 6), QSize(4, 6), QSize(21, 13)}) {
    const Brick brick(size);
    const GrayImage dark = dilateGray(src, brick, area, outside);
    const GrayImage light = erodeGray(src, brick, area, outside);
    for (int y = 0; y < area.height(); ++y) {
      for (int x = 0; x < area.width(); ++x) {
        uint8_t low = 255, high = 0;
        for (int dy = brick.minY(); dy <= brick.maxY(); ++dy) {
          for (int dx = brick.minX(); dx <= brick.maxX(); ++dx) {
            const QPoint p = area.topLeft() + QPoint(x - dx, y - dy);
            const uint8_t v = src.rect().contains(p) ? src.data()[p.y() * src.stride() + p.x()] : outside;
            low = std::min(low, v);
            high = std::max(high, v);
          }
        }
        BOOST_CHECK_EQUAL(dark.data()[y * dark.stride() + x], low);
        BOOST_CHECK_EQUAL(light.data()[y * light.stride() + x], high);
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(top_hats_extract_isolated_features_in_cropped_area) {
  const QRect area(2, 1, 5, 5);
  const QSize brick(3, 3);
  BinaryImage dot(area.size(), WHITE);
  dot.setPixel(2, 2, BLACK);
  BinaryImage src(9, 7, WHITE);
  src.setPixel(4, 3, BLACK);
  BOOST_CHECK(whiteTopHatTransform(src, brick, area, WHITE) == dot);
  src.invert();
  BOOST_CHECK(blackTopHatTransform(src, brick, area, BLACK) == dot);
}

namespace {
boost::test_tools::assertion_result hasMultipleThreads(boost::unit_test::test_unit_id /*id*/) {
  if (ThreadBudget::availableThreads() >= 2) {
    return true;
  }
  boost::test_tools::assertion_result result(false);
  result.message() << "only one thread available";
  return result;
}

class ScopedThreadLimit {
 public:
  explicit ScopedThreadLimit(const int maxThreads) : m_saved(ThreadBudget::maxThreads()) {
    ThreadBudget::setMaxThreads(maxThreads);
  }

  ~ScopedThreadLimit() { ThreadBudget::setMaxThreads(m_saved); }

  ScopedThreadLimit(const ScopedThreadLimit&) = delete;
  ScopedThreadLimit& operator=(const ScopedThreadLimit&) = delete;

 private:
  int m_saved;
};

GrayImage makeDeterministicGray(const int width, const int height, const uint32_t seed) {
  GrayImage img(QSize(width, height));
  std::mt19937 rng(seed);
  for (int y = 0; y < height; ++y) {
    uint8_t* const line = img.data() + static_cast<ptrdiff_t>(y) * img.stride();
    for (int x = 0; x < width; ++x) {
      if ((x < 8) && (y < 8)) {
        line[x] = (((x + y) & 1) == 0) ? 0 : 255;
      } else if (((x + y * 3) % 29) == 0) {
        line[x] = 0;
      } else if (((x * 5 + y) % 31) == 0) {
        line[x] = 255;
      } else {
        line[x] = static_cast<uint8_t>(rng() & 0xffu);
      }
    }
  }
  return img;
}

void requireGrayImagesIdentical(const GrayImage& expected, const GrayImage& actual) {
  BOOST_REQUIRE_EQUAL(expected.isNull(), actual.isNull());
  if (expected.isNull()) {
    return;
  }
  BOOST_REQUIRE(expected.size() == actual.size());
  const int w = expected.width();
  const int h = expected.height();
  for (int y = 0; y < h; ++y) {
    const uint8_t* const expLine = expected.data() + static_cast<ptrdiff_t>(y) * expected.stride();
    const uint8_t* const actLine = actual.data() + static_cast<ptrdiff_t>(y) * actual.stride();
    if (std::memcmp(expLine, actLine, static_cast<size_t>(w)) != 0) {
      for (int x = 0; x < w; ++x) {
        BOOST_REQUIRE_MESSAGE(expLine[x] == actLine[x],
                              "mismatch at (" << x << ", " << y << "): expected=" << static_cast<int>(expLine[x])
                                              << " actual=" << static_cast<int>(actLine[x]));
      }
    }
  }
}

GrayImage referenceDirect2D(const GrayImage& src,
                            const Brick& brick,
                            const QRect& dstArea,
                            const uint8_t outside,
                            const bool isErode) {
  GrayImage dst(dstArea.size());
  const int srcW = src.width();
  const int srcH = src.height();
  for (int y = 0; y < dstArea.height(); ++y) {
    uint8_t* const dstLine = dst.data() + static_cast<ptrdiff_t>(y) * dst.stride();
    for (int x = 0; x < dstArea.width(); ++x) {
      uint8_t best = isErode ? 0 : 255;
      for (int dy = brick.minY(); dy <= brick.maxY(); ++dy) {
        const int sy = dstArea.top() + y - dy;
        for (int dx = brick.minX(); dx <= brick.maxX(); ++dx) {
          const int sx = dstArea.left() + x - dx;
          const uint8_t v = ((sx >= 0) && (sx < srcW) && (sy >= 0) && (sy < srcH))
                                ? src.data()[static_cast<ptrdiff_t>(sy) * src.stride() + sx]
                                : outside;
          best = isErode ? std::max(best, v) : std::min(best, v);
        }
      }
      dstLine[x] = best;
    }
  }
  return dst;
}

// Independent naive separable 1D serial reference (O(length * window) per pixel),
// verified against referenceDirect2D below.
GrayImage referenceSeparableSerial(const GrayImage& src,
                                   const Brick& brick,
                                   const QRect& dstArea,
                                   const uint8_t outside,
                                   const bool isErode) {
  const Brick collect = brick.flipped();
  const QRect required = dstArea.adjusted(collect.minX(), collect.minY(), collect.maxX(), collect.maxY());
  const int srcW = src.width();
  const int srcH = src.height();
  const int winW = collect.width();
  const int winH = collect.height();

  GrayImage hor(QSize(dstArea.width(), required.height()));
  for (int ry = 0; ry < required.height(); ++ry) {
    const int sy = required.top() + ry;
    uint8_t* const outLine = hor.data() + static_cast<ptrdiff_t>(ry) * hor.stride();
    const bool rowInSrc = (sy >= 0) && (sy < srcH);
    const uint8_t* const srcLine = rowInSrc ? src.data() + static_cast<ptrdiff_t>(sy) * src.stride() : nullptr;
    for (int x = 0; x < dstArea.width(); ++x) {
      uint8_t best = isErode ? 0 : 255;
      const int sx0 = required.left() + x;
      if (rowInSrc) {
        for (int k = 0; k < winW; ++k) {
          const int sx = sx0 + k;
          const uint8_t v = ((sx >= 0) && (sx < srcW)) ? srcLine[sx] : outside;
          best = isErode ? std::max(best, v) : std::min(best, v);
        }
      } else {
        best = outside;
      }
      outLine[x] = best;
    }
  }

  GrayImage dst(dstArea.size());
  for (int y = 0; y < dstArea.height(); ++y) {
    uint8_t* const dstLine = dst.data() + static_cast<ptrdiff_t>(y) * dst.stride();
    for (int x = 0; x < dstArea.width(); ++x) {
      uint8_t best = isErode ? 0 : 255;
      for (int k = 0; k < winH; ++k) {
        const uint8_t v = hor.data()[static_cast<ptrdiff_t>(y + k) * hor.stride() + x];
        best = isErode ? std::max(best, v) : std::min(best, v);
      }
      dstLine[x] = best;
    }
  }
  return dst;
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_gray_morphology_multithread_matches_serial_reference) {
  // First verify the separable serial reference against direct 2D neighborhood scan.
  {
    const GrayImage small = makeDeterministicGray(27, 23, 0x12345678u);
    const std::vector<Brick> verifyBricks = {
        Brick(QSize(3, 3)),
        Brick(QSize(4, 6)),
        Brick(QSize(5, 7), QPoint(1, 4)),
        Brick(-3, -1, 5, 2),
        Brick(QSize(3, 4), QPoint(-2, 5)),
        Brick(QSize(1, 5)),
        Brick(QSize(5, 1)),
    };
    const QRect area(-2, -1, 31, 25);
    for (const Brick& brick : verifyBricks) {
      for (const bool isErode : {false, true}) {
        const GrayImage d2 = referenceDirect2D(small, brick, area, 113, isErode);
        const GrayImage sep = referenceSeparableSerial(small, brick, area, 113, isErode);
        requireGrayImagesIdentical(d2, sep);
      }
    }
  }

  const std::vector<QSize> sizes = {QSize(173, 193), QSize(259, 257)};
  const std::vector<Brick> bricks = {
      Brick(QSize(1, 1)),
      Brick(QSize(3, 3)),
      Brick(QSize(35, 35)),
      Brick(QSize(1, 3)),
      Brick(QSize(3, 1)),
      Brick(QSize(1, 35)),
      Brick(QSize(35, 1)),
      Brick(QSize(2, 2)),
      Brick(QSize(4, 6)),
      Brick(QSize(6, 4)),
      Brick(QSize(5, 7), QPoint(1, 4)),
      Brick(-3, -1, 5, 2),
      Brick(QSize(3, 4), QPoint(-2, 5)),
  };
  const uint8_t outsides[] = {0x00, 0x7f, 0xff};

  for (const QSize& sz : sizes) {
    const GrayImage src
        = makeDeterministicGray(sz.width(), sz.height(), static_cast<uint32_t>(sz.width() * 97 + sz.height()));
    BOOST_REQUIRE_GT(src.stride(), src.width());
    const GrayImage snapshot(src.toQImage().copy());
    const GrayImage shared = src;

    const std::vector<QRect> areas = {
        src.rect(),
        src.rect().adjusted(5, 7, -6, -4),
        src.rect().adjusted(-4, -3, 5, 6),
        src.rect().translated(3, -5),
        QRect(src.width() + 20, src.height() + 10, 17, 13),  // Completely disjoint.
    };

    for (size_t bi = 0; bi < bricks.size(); ++bi) {
      const Brick& brick = bricks[bi];
      const QRect& area = areas[bi % areas.size()];
      const uint8_t outside = outsides[bi % 3];
      for (const bool isErode : {false, true}) {
        const GrayImage ref = referenceSeparableSerial(src, brick, area, outside, isErode);
        GrayImage out1;
        GrayImage out4;
        {
          const ScopedThreadLimit limit1(1);
          out1 = isErode ? erodeGray(shared, brick, area, outside) : dilateGray(shared, brick, area, outside);
        }
        {
          const ScopedThreadLimit limit4(4);
          out4 = isErode ? erodeGray(shared, brick, area, outside) : dilateGray(shared, brick, area, outside);
        }
        requireGrayImagesIdentical(ref, out1);
        requireGrayImagesIdentical(ref, out4);
      }
    }

    // Shared input image must remain untouched (no detach/write in workers).
    requireGrayImagesIdentical(snapshot, src);

    // Check openGray / closeGray against composed serial references.
    for (const QSize& win : {QSize(3, 3), QSize(4, 6), QSize(1, 5), QSize(5, 1)}) {
      const Brick brick(win);
      const QRect tmpArea = src.rect().adjusted(brick.minX(), brick.minY(), brick.maxX(), brick.maxY());
      const QRect local = src.rect().translated(-tmpArea.topLeft());
      const GrayImage openRef = referenceSeparableSerial(referenceSeparableSerial(src, brick, tmpArea, 0x33, true),
                                                         brick.flipped(), local, 0x33, false);
      const GrayImage closeRef = referenceSeparableSerial(referenceSeparableSerial(src, brick, tmpArea, 0xcc, false),
                                                          brick.flipped(), local, 0xcc, true);
      GrayImage openOut1;
      GrayImage openOut4;
      GrayImage closeOut1;
      GrayImage closeOut4;
      {
        const ScopedThreadLimit limit1(1);
        openOut1 = openGray(src, win, 0x33);
        closeOut1 = closeGray(src, win, 0xcc);
      }
      {
        const ScopedThreadLimit limit4(4);
        openOut4 = openGray(src, win, 0x33);
        closeOut4 = closeGray(src, win, 0xcc);
      }
      requireGrayImagesIdentical(openRef, openOut1);
      requireGrayImagesIdentical(openRef, openOut4);
      requireGrayImagesIdentical(closeRef, closeOut1);
      requireGrayImagesIdentical(closeRef, closeOut4);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_gray_morphology_small_narrow_and_slice_boundaries) {
  const std::vector<QSize> sizes = {
      QSize(1, 1),   QSize(1, 130), QSize(130, 1), QSize(3, 5),   QSize(7, 7),     QSize(31, 31),
      QSize(32, 32), QSize(63, 65), QSize(64, 64), QSize(65, 65), QSize(129, 129),
  };
  const std::vector<Brick> bricks = {
      Brick(QSize(3, 3)),
      Brick(QSize(35, 35)),
      Brick(QSize(1, 7)),
      Brick(QSize(7, 1)),
      Brick(QSize(4, 6), QPoint(1, 2)),
  };

  for (const QSize& sz : sizes) {
    const GrayImage src
        = makeDeterministicGray(sz.width(), sz.height(), static_cast<uint32_t>(sz.width() * 1009 + sz.height() * 17));
    for (const Brick& brick : bricks) {
      for (const bool isErode : {false, true}) {
        const uint8_t outside = isErode ? 0x00 : 0xff;
        const GrayImage ref = referenceSeparableSerial(src, brick, src.rect(), outside, isErode);
        GrayImage out1;
        GrayImage out4;
        {
          const ScopedThreadLimit limit1(1);
          out1 = isErode ? erodeGray(src, brick, src.rect(), outside) : dilateGray(src, brick, src.rect(), outside);
        }
        {
          const ScopedThreadLimit limit4(4);
          out4 = isErode ? erodeGray(src, brick, src.rect(), outside) : dilateGray(src, brick, src.rect(), outside);
        }
        requireGrayImagesIdentical(ref, out1);
        requireGrayImagesIdentical(ref, out4);
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_gray_morphology_repeated_and_concurrent_batch) {
  const GrayImage repeatedSrc = makeDeterministicGray(259, 257, 0x5A76BEEFu);
  const GrayImage repeatedRefErode
      = referenceSeparableSerial(repeatedSrc, QSize(35, 35), repeatedSrc.rect(), 0x00, true);
  const GrayImage repeatedRefDilate
      = referenceSeparableSerial(repeatedSrc, QSize(3, 3), repeatedSrc.rect(), 0xff, false);
  {
    const ScopedThreadLimit limit4(4);
    for (int i = 0; i < 5; ++i) {
      requireGrayImagesIdentical(repeatedRefErode, erodeGray(repeatedSrc, QSize(35, 35), 0x00));
      requireGrayImagesIdentical(repeatedRefDilate, dilateGray(repeatedSrc, QSize(3, 3), 0xff));
    }
  }

  // Simulate 4 concurrent batch pages sharing ThreadBudget (1 thread per page).
  struct BatchJob {
    GrayImage src;
    Brick brick;
    QRect area;
    uint8_t outside;
    bool isErode;
    GrayImage ref;
    GrayImage out;
  };
  std::vector<BatchJob> jobs = {
      {makeDeterministicGray(259, 257, 0xB001u), Brick(QSize(35, 35)), QRect(0, 0, 259, 257), 0x00, true, GrayImage(),
       GrayImage()},
      {makeDeterministicGray(173, 193, 0xB002u), Brick(QSize(3, 3)), QRect(-2, -2, 177, 197), 0xff, false, GrayImage(),
       GrayImage()},
      {makeDeterministicGray(195, 221, 0xB003u), Brick(QSize(4, 6), QPoint(1, 2)), QRect(5, 3, 180, 210), 0x55, true,
       GrayImage(), GrayImage()},
      {makeDeterministicGray(211, 189, 0xB004u), Brick(QSize(1, 35)), QRect(0, 0, 211, 189), 0xaa, false, GrayImage(),
       GrayImage()},
  };
  for (BatchJob& job : jobs) {
    job.ref = referenceSeparableSerial(job.src, job.brick, job.area, job.outside, job.isErode);
  }

  {
    const ScopedThreadLimit limit4(4);
    std::vector<std::thread> workers;
    workers.reserve(jobs.size());
    for (BatchJob& job : jobs) {
      workers.emplace_back([&job] {
        const ThreadBudget::TaskScope scope;
        job.out = job.isErode ? erodeGray(job.src, job.brick, job.area, job.outside)
                              : dilateGray(job.src, job.brick, job.area, job.outside);
      });
    }
    for (std::thread& worker : workers) {
      worker.join();
    }
  }

  for (const BatchJob& job : jobs) {
    requireGrayImagesIdentical(job.ref, job.out);
  }
}

BOOST_AUTO_TEST_CASE(test_gray_morphology_parallel_path_uses_helper_threads,
                     *boost::unit_test::precondition(hasMultipleThreads)) {
  const int targetThreads = std::min(4, ThreadBudget::availableThreads());
  const ScopedThreadLimit limit(targetThreads);
  BOOST_REQUIRE_GE(ThreadBudget::maxThreads(), 2);

  const GrayImage src = makeDeterministicGray(1024, 1024, 0x7A4A11E1u);
  GrayImage serialErode;
  GrayImage serialDilate;
  {
    const ScopedThreadLimit limit1(1);
    serialErode = erodeGray(src, QSize(35, 35), 0x00);
    serialDilate = dilateGray(src, QSize(3, 3), 0xff);
  }

  const int maxThreads = ThreadBudget::maxThreads();
  std::atomic<bool> observerReady{false};
  std::atomic<bool> done{false};
  std::atomic<int> minThreadsSeen{maxThreads};
  std::thread observer([&] {
    const ThreadBudget::TaskScope scope;
    observerReady.store(true, std::memory_order_release);
    while (!done.load(std::memory_order_relaxed)) {
      const int cur = ThreadBudget::threadsForCurrentTask();
      int prev = minThreadsSeen.load(std::memory_order_relaxed);
      while ((cur < prev) && !minThreadsSeen.compare_exchange_weak(prev, cur, std::memory_order_relaxed)) {
      }
      std::this_thread::yield();
    }
  });

  while (!observerReady.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }

  GrayImage parallelErode;
  GrayImage parallelDilate;
  for (int attempt = 0; (attempt < 3) && (minThreadsSeen.load(std::memory_order_relaxed) >= maxThreads); ++attempt) {
    parallelErode = erodeGray(src, QSize(35, 35), 0x00);
    parallelDilate = dilateGray(src, QSize(3, 3), 0xff);
  }
  done.store(true, std::memory_order_relaxed);
  observer.join();

  BOOST_CHECK_LT(minThreadsSeen.load(std::memory_order_relaxed), maxThreads);
  requireGrayImagesIdentical(serialErode, parallelErode);
  requireGrayImagesIdentical(serialDilate, parallelDilate);
}

namespace {
struct SmoothingPatternDef {
  const char* data;
  int w;
  int h;
};

constexpr SmoothingPatternDef kSmoothingPatterns[] = {
    {"XXX -    ", 3, 3},
    {"X ?X  X- X- X  X ?", 3, 6},
    {"X ?X ?X  X- X- X- X  X ?X ?", 3, 9},
    {"XX?XX?XX X+ X+ X+ XX XX?XX?", 3, 9},
    {"XX?XX X+ X+ XX XX?", 3, 6},
    {"   X+XXXX", 3, 3},
};

struct RotatedPattern {
  std::vector<char> chars;
  int w = 0;
  int h = 0;
};

std::vector<RotatedPattern> buildAll24SmoothingPatterns() {
  std::vector<RotatedPattern> out;
  out.reserve(24);
  for (const SmoothingPatternDef& p : kSmoothingPatterns) {
    std::vector<char> cur(p.data, p.data + static_cast<size_t>(p.w) * p.h);
    int curW = p.w;
    int curH = p.h;
    out.push_back({cur, curW, curH});
    std::vector<char> next(cur.size());
    for (int rot = 0; rot < 3; ++rot) {
      const int nextW = curH;
      const int nextH = curW;
      for (int y = 0; y < curH; ++y) {
        for (int x = 0; x < curW; ++x) {
          next[static_cast<size_t>(x) * nextW + (curH - 1 - y)] = cur[static_cast<size_t>(y) * curW + x];
        }
      }
      out.push_back({next, nextW, nextH});
      cur.swap(next);
      curW = nextW;
      curH = nextH;
    }
  }
  return out;
}

BinaryImage referenceHitMissMatch(const BinaryImage& src,
                                  const BWColor srcSurroundings,
                                  const std::vector<QPoint>& hits,
                                  const std::vector<QPoint>& misses) {
  if (src.isNull()) {
    return BinaryImage();
  }
  const int w = src.width();
  const int h = src.height();
  BinaryImage dst(w, h, WHITE);
  if (hits.empty() && misses.empty()) {
    return dst;
  }
  const auto readPx = [&](const int sx, const int sy) {
    if ((sx < 0) || (sx >= w) || (sy < 0) || (sy >= h)) {
      return srcSurroundings;
    }
    return src.getPixel(sx, sy);
  };
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      bool ok = true;
      for (const QPoint& pt : hits) {
        if (readPx(x + pt.x(), y + pt.y()) != BLACK) {
          ok = false;
          break;
        }
      }
      if (ok) {
        for (const QPoint& pt : misses) {
          if (readPx(x + pt.x(), y + pt.y()) != WHITE) {
            ok = false;
            break;
          }
        }
      }
      if (ok) {
        dst.setPixel(x, y, BLACK);
      }
    }
  }
  return dst;
}

BinaryImage referenceHitMissReplace(const BinaryImage& src,
                                    const BWColor srcSurroundings,
                                    const char* const pattern,
                                    const int patternWidth,
                                    const int patternHeight,
                                    BinaryImage* outMatches = nullptr) {
  if ((pattern == nullptr) || (patternWidth <= 0) || (patternHeight <= 0)) {
    throw std::invalid_argument("referenceHitMissReplace: invalid pattern");
  }
  const size_t patternLen = static_cast<size_t>(patternWidth) * static_cast<size_t>(patternHeight);
  const auto* const minusPos = static_cast<const char*>(std::memchr(pattern, '-', patternLen));
  const auto* const plusPos = static_cast<const char*>(std::memchr(pattern, '+', patternLen));
  const char* originPos = nullptr;
  if (minusPos && plusPos) {
    originPos = std::min(minusPos, plusPos);
  } else if (minusPos) {
    originPos = minusPos;
  } else if (plusPos) {
    originPos = plusPos;
  } else {
    if (outMatches) {
      *outMatches = BinaryImage();
    }
    return src;
  }

  const QPoint origin(static_cast<int>((originPos - pattern) % patternWidth),
                      static_cast<int>((originPos - pattern) / patternWidth));
  std::vector<QPoint> hits;
  std::vector<QPoint> misses;
  std::vector<QPoint> w2b;
  std::vector<QPoint> b2w;
  const char* p = pattern;
  for (int y = 0; y < patternHeight; ++y) {
    for (int x = 0; x < patternWidth; ++x, ++p) {
      switch (*p) {
        case '-':
          b2w.push_back(QPoint(x, y) - origin);
          hits.push_back(QPoint(x, y) - origin);
          break;
        case 'X':
          hits.push_back(QPoint(x, y) - origin);
          break;
        case '+':
          w2b.push_back(QPoint(x, y) - origin);
          misses.push_back(QPoint(x, y) - origin);
          break;
        case ' ':
          misses.push_back(QPoint(x, y) - origin);
          break;
        case '?':
          break;
        default:
          throw std::invalid_argument("referenceHitMissReplace: invalid char");
      }
    }
  }

  const BinaryImage matches = referenceHitMissMatch(src, srcSurroundings, hits, misses);
  if (outMatches) {
    *outMatches = matches;
  }
  if (src.isNull()) {
    return src;
  }
  BinaryImage dst(src);
  const int w = src.width();
  const int h = src.height();
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (matches.getPixel(x, y) != BLACK) {
        continue;
      }
      for (const QPoint& off : w2b) {
        const int dx = x + off.x();
        const int dy = y + off.y();
        if ((dx >= 0) && (dx < w) && (dy >= 0) && (dy < h)) {
          dst.setPixel(dx, dy, BLACK);
        }
      }
    }
  }
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (matches.getPixel(x, y) != BLACK) {
        continue;
      }
      for (const QPoint& off : b2w) {
        const int dx = x + off.x();
        const int dy = y + off.y();
        if ((dx >= 0) && (dx < w) && (dy >= 0) && (dy < h)) {
          dst.setPixel(dx, dy, WHITE);
        }
      }
    }
  }
  return dst;
}

void parsePatternToHitsMisses(const char* const pattern,
                              const int w,
                              const int h,
                              const QPoint& origin,
                              std::vector<QPoint>& hits,
                              std::vector<QPoint>& misses) {
  hits.clear();
  misses.clear();
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const char ch = pattern[static_cast<size_t>(y) * w + x];
      if ((ch == 'X') || (ch == '-')) {
        hits.push_back(QPoint(x, y) - origin);
      } else if ((ch == ' ') || (ch == '+')) {
        misses.push_back(QPoint(x, y) - origin);
      }
    }
  }
}

void requireBinaryImagesEqual(const BinaryImage& expected, const BinaryImage& actual, const char* const label) {
  BOOST_REQUIRE_MESSAGE(expected.isNull() == actual.isNull(), label << ": null mismatch");
  if (expected.isNull()) {
    return;
  }
  BOOST_REQUIRE_MESSAGE(expected.size() == actual.size(), label << ": size mismatch");
  BOOST_REQUIRE_MESSAGE(expected == actual,
                        label << ": pixel mismatch (w=" << expected.width() << " h=" << expected.height() << ")");
}

BinaryImage makeRandomBinary(const int width, const int height, const uint32_t seed, const double blackProb) {
  BinaryImage img(width, height, WHITE);
  std::mt19937 rng(seed);
  std::uniform_real_distribution<double> dist(0.0, 1.0);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if (dist(rng) < blackProb) {
        img.setPixel(x, y, BLACK);
      }
    }
  }
  return img;
}

BinaryImage makeFillBitsDirty(const BinaryImage& src, const bool setFillBits) {
  BinaryImage img(src.size(), setFillBits ? BLACK : WHITE);
  for (int y = 0; y < src.height(); ++y) {
    for (int x = 0; x < src.width(); ++x) {
      img.setPixel(x, y, src.getPixel(x, y));
    }
  }
  return img;
}

BinaryImage makeSyntheticTextAndLines(const int width, const int height) {
  BinaryImage img(width, height, WHITE);
  // Thin diagonal, horizontal, vertical lines, plus isolated text dots and stepped edges.
  for (int i = 0; i < std::min(width, height); ++i) {
    img.setPixel(i, i, BLACK);
    if (i + 1 < width) {
      img.setPixel(i + 1, i, BLACK);
    }
    img.setPixel(width - 1 - i, i, BLACK);
  }
  for (int y = 0; y < height; y += 7) {
    for (int x = 0; x < width; ++x) {
      if (((x / 3) + y) % 5 != 0) {
        img.setPixel(x, y, BLACK);
      }
      if ((y + 1 < height) && (x % 4 == 1)) {
        img.setPixel(x, y + 1, BLACK);
      }
    }
  }
  for (int y = 2; y < height; y += 9) {
    for (int x = 2; x < width; x += 11) {
      img.setPixel(x, y, BLACK);
      if ((x + 1 < width) && (y + 1 < height)) {
        img.setPixel(x + 1, y, BLACK);
        img.setPixel(x, y + 1, BLACK);
      }
    }
  }
  // Corners and border pixels.
  img.setPixel(0, 0, BLACK);
  img.setPixel(width - 1, 0, BLACK);
  img.setPixel(0, height - 1, BLACK);
  img.setPixel(width - 1, height - 1, BLACK);
  return img;
}
}  // anonymous namespace

BOOST_AUTO_TEST_CASE(test_hit_miss_24_steps_all_widths_heights_and_fill_bits) {
  const std::vector<RotatedPattern> patterns = buildAll24SmoothingPatterns();
  BOOST_REQUIRE_EQUAL(patterns.size(), 24u);

  const int widths[] = {1, 2, 31, 32, 33, 63, 64, 65, 97, 173};
  const int heights[] = {1, 2, 5, 8, 9, 13, 37};

  auto checkSequence = [&](const BinaryImage& initial, const BWColor surroundings, const char* const label) {
    BinaryImage ref = initial;
    BinaryImage got = initial;
    for (size_t step = 0; step < patterns.size(); ++step) {
      const RotatedPattern& rp = patterns[step];
      const size_t patLen = static_cast<size_t>(rp.w) * rp.h;
      const auto* const minusPos = static_cast<const char*>(std::memchr(rp.chars.data(), '-', patLen));
      const auto* const plusPos = static_cast<const char*>(std::memchr(rp.chars.data(), '+', patLen));
      const char* const originPos = minusPos ? minusPos : plusPos;
      const QPoint origin(static_cast<int>((originPos - rp.chars.data()) % rp.w),
                          static_cast<int>((originPos - rp.chars.data()) / rp.w));

      std::vector<QPoint> hits;
      std::vector<QPoint> misses;
      parsePatternToHitsMisses(rp.chars.data(), rp.w, rp.h, origin, hits, misses);

      // Compare match maps on the exact unmodified input of this step.
      const BinaryImage refMatch = referenceHitMissMatch(ref, surroundings, hits, misses);
      const BinaryImage gotMatch = hitMissMatch(got, surroundings, hits, misses);
      requireBinaryImagesEqual(refMatch, gotMatch, label);

      // Compare replaced image after this step.
      ref = referenceHitMissReplace(ref, surroundings, rp.chars.data(), rp.w, rp.h);
      hitMissReplaceInPlace(got, surroundings, rp.chars.data(), rp.w, rp.h);
      requireBinaryImagesEqual(ref, got, label);
    }
    requireBinaryImagesEqual(ref, got, label);
  };

  for (const int w : widths) {
    for (const int h : heights) {
      const uint32_t seed = static_cast<uint32_t>(w * 1009 + h * 97 + 17);
      const BinaryImage rnd = makeRandomBinary(w, h, seed, 0.5);
      checkSequence(rnd, WHITE, "random_50_white_bg");
      checkSequence(makeFillBitsDirty(rnd, true), BLACK, "random_50_black_bg_dirty_fill");
    }
  }

  // Empty, full, corners/borders, sparse/dense, synthetic text & lines.
  for (const int w : {1, 31, 32, 33, 64, 65, 131}) {
    const int h = (w == 1) ? 1 : 43;
    checkSequence(BinaryImage(w, h, WHITE), WHITE, "all_white_white_bg");
    checkSequence(BinaryImage(w, h, WHITE), BLACK, "all_white_black_bg");
    checkSequence(BinaryImage(w, h, BLACK), WHITE, "all_black_white_bg");
    checkSequence(BinaryImage(w, h, BLACK), BLACK, "all_black_black_bg");
    checkSequence(makeFillBitsDirty(makeSyntheticTextAndLines(w, h), true), WHITE, "text_lines_dirty_fill");
    checkSequence(makeRandomBinary(w, h, static_cast<uint32_t>(w * 37 + 5), 0.1), WHITE, "sparse_10");
    checkSequence(makeRandomBinary(w, h, static_cast<uint32_t>(w * 37 + 9), 0.9), BLACK, "dense_90");
  }
}

BOOST_AUTO_TEST_CASE(test_hit_miss_general_edge_cases_and_shared_input) {
  const BinaryImage base = makeFillBitsDirty(makeRandomBinary(67, 45, 0xC0FFEE11u, 0.45), true);

  // Overlapping replacements with both '+' and '-', multiple replacements, and both surroundings.
  const char mixedPattern[]
      = "X+? X"
        "-+X -"
        "? X+ ";
  for (const BWColor bg : {WHITE, BLACK}) {
    const BinaryImage ref = referenceHitMissReplace(base, bg, mixedPattern, 5, 3);
    BinaryImage sharedCopy(base);
    BinaryImage target(base);
    hitMissReplaceInPlace(target, bg, mixedPattern, 5, 3);
    requireBinaryImagesEqual(ref, target, "mixed_plus_minus");
    requireBinaryImagesEqual(base, sharedCopy, "shared_input_untouched");
  }

  // Non-replacing pattern (no '+' or '-') must leave image untouched.
  {
    BinaryImage target(base);
    hitMissReplaceInPlace(target, WHITE, "X ? X ", 3, 2);
    requireBinaryImagesEqual(base, target, "non_replacing_pattern");
  }

  // Null image must remain null without throwing on valid pattern.
  {
    BinaryImage nullImg;
    BOOST_CHECK(hitMissMatch(nullImg, WHITE, std::vector<QPoint>{QPoint(0, 0)}, std::vector<QPoint>{}).isNull());
    hitMissReplaceInPlace(nullImg, WHITE, "X- ", 3, 1);
    BOOST_CHECK(nullImg.isNull());
  }

  // Empty hits and misses returns all-white image.
  {
    const BinaryImage out = hitMissMatch(base, BLACK, std::vector<QPoint>{}, std::vector<QPoint>{});
    requireBinaryImagesEqual(BinaryImage(base.size(), WHITE), out, "empty_hits_misses");
  }

  // Contradictory offset (same point in hits and misses) returns all-white.
  {
    const std::vector<QPoint> pts = {QPoint(1, 0)};
    const BinaryImage out = hitMissMatch(base, WHITE, pts, pts);
    requireBinaryImagesEqual(BinaryImage(base.size(), WHITE), out, "contradictory_hit_miss");
  }

  // Arbitrary origins (including outside pattern) and large horizontal offsets crossing multiple 32-bit words.
  const char widePattern[]
      = "X?  X"
        "?X ? ";
  for (const QPoint& origin : {QPoint(0, 0), QPoint(2, 1), QPoint(-5, 3), QPoint(40, -10)}) {
    for (const BWColor bg : {WHITE, BLACK}) {
      std::vector<QPoint> hits;
      std::vector<QPoint> misses;
      parsePatternToHitsMisses(widePattern, 5, 2, origin, hits, misses);
      const BinaryImage ref = referenceHitMissMatch(base, bg, hits, misses);
      const BinaryImage got = hitMissMatch(base, bg, widePattern, 5, 2, origin);
      requireBinaryImagesEqual(ref, got, "arbitrary_origin");
    }
  }

  // Large horizontal shift (> 32 pixels) and large vertical shift triggering ring fallback (> 32 rows).
  {
    const std::vector<QPoint> hits = {QPoint(-35, 0), QPoint(33, 0), QPoint(0, -1)};
    const std::vector<QPoint> misses = {QPoint(32, 0), QPoint(-32, 0), QPoint(0, 1)};
    for (const BWColor bg : {WHITE, BLACK}) {
      const BinaryImage ref = referenceHitMissMatch(base, bg, hits, misses);
      const BinaryImage got = hitMissMatch(base, bg, hits, misses);
      requireBinaryImagesEqual(ref, got, "large_horizontal_shift");
    }

    std::string tallPattern(3 * 40, '?');
    tallPattern[1] = 'X';
    tallPattern[3 * 39 + 1] = '-';
    for (const BWColor bg : {WHITE, BLACK}) {
      const BinaryImage ref = referenceHitMissReplace(base, bg, tallPattern.data(), 3, 40);
      BinaryImage got(base);
      hitMissReplaceInPlace(got, bg, tallPattern.data(), 3, 40);
      requireBinaryImagesEqual(ref, got, "tall_ring_fallback");
    }
  }

  // Invalid characters still throw.
  {
    BinaryImage target(base);
    BOOST_CHECK_THROW(hitMissMatch(base, WHITE, "X@ ", 3, 1, QPoint(0, 0)), std::invalid_argument);
    BOOST_CHECK_THROW(hitMissReplaceInPlace(target, WHITE, "X-@ ", 4, 1), std::invalid_argument);
  }
}

BOOST_AUTO_TEST_CASE(test_hit_miss_threads_and_concurrent_pages) {
  const std::vector<RotatedPattern> patterns = buildAll24SmoothingPatterns();
  const auto runAll24 = [&](BinaryImage& img) {
    for (const RotatedPattern& rp : patterns) {
      hitMissReplaceInPlace(img, WHITE, rp.chars.data(), rp.w, rp.h);
    }
  };

  struct Job {
    BinaryImage input;
    BinaryImage ref;
    BinaryImage out1;
    BinaryImage out4;
  };
  std::vector<Job> jobs = {
      {makeFillBitsDirty(makeRandomBinary(257, 193, 0x101u, 0.4), true), BinaryImage(), BinaryImage(), BinaryImage()},
      {makeFillBitsDirty(makeSyntheticTextAndLines(319, 211), false), BinaryImage(), BinaryImage(), BinaryImage()},
      {makeRandomBinary(65, 130, 0x303u, 0.5), BinaryImage(), BinaryImage(), BinaryImage()},
      {makeRandomBinary(129, 7, 0x404u, 0.6), BinaryImage(), BinaryImage(), BinaryImage()},
  };

  for (Job& job : jobs) {
    job.ref = job.input;
    for (const RotatedPattern& rp : patterns) {
      job.ref = referenceHitMissReplace(job.ref, WHITE, rp.chars.data(), rp.w, rp.h);
    }
  }

  {
    const ScopedThreadLimit limit1(1);
    for (Job& job : jobs) {
      job.out1 = job.input;
      runAll24(job.out1);
      requireBinaryImagesEqual(job.ref, job.out1, "1_thread_all24");
    }
  }

  {
    const ScopedThreadLimit limit4(4);
    for (Job& job : jobs) {
      job.out4 = job.input;
      runAll24(job.out4);
      requireBinaryImagesEqual(job.ref, job.out4, "4_threads_all24");
    }

    // Concurrent pages sharing the same ThreadBudget.
    std::vector<BinaryImage> concurrent(jobs.size());
    std::vector<std::thread> workers;
    workers.reserve(jobs.size());
    for (size_t i = 0; i < jobs.size(); ++i) {
      workers.emplace_back([&, i] {
        const ThreadBudget::TaskScope scope;
        concurrent[i] = jobs[i].input;
        runAll24(concurrent[i]);
      });
    }
    for (std::thread& worker : workers) {
      worker.join();
    }
    for (size_t i = 0; i < jobs.size(); ++i) {
      requireBinaryImagesEqual(jobs[i].ref, concurrent[i], "concurrent_pages_all24");
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc