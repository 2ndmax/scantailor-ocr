// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BinaryImage.h>
#include <ImageCombination.h>

#include <QImage>
#include <boost/test/unit_test.hpp>
#include <stdexcept>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

BOOST_AUTO_TEST_SUITE(ImageCombinationTestSuite)

BOOST_AUTO_TEST_CASE(test_gray_foreground_white_is_transparent) {
  static const int mixedData[] = {100, 100, 100, 100};
  static const int foregroundData[] = {0, 50, 255, 255};
  QImage mixed(makeGrayImage(mixedData, 4, 1));

  combineImages(mixed, makeGrayImage(foregroundData, 4, 1));

  BOOST_CHECK_EQUAL(qGray(mixed.pixel(0, 0)), 0);
  BOOST_CHECK_EQUAL(qGray(mixed.pixel(1, 0)), 50);
  BOOST_CHECK_EQUAL(qGray(mixed.pixel(2, 0)), 100);
  BOOST_CHECK_EQUAL(qGray(mixed.pixel(3, 0)), 100);
}

BOOST_AUTO_TEST_CASE(test_gray_foreground_with_own_palette) {
  // A posterized foreground has a short gray palette of its own, so its indices are not grays.
  static const int mixedData[] = {100, 100, 100};
  QImage mixed(makeGrayImage(mixedData, 3, 1));

  QImage foreground(3, 1, QImage::Format_Indexed8);
  foreground.setColorTable({qRgb(0, 0, 0), qRgb(128, 128, 128), qRgb(255, 255, 255)});
  for (int x = 0; x < 3; ++x) {
    foreground.setPixel(x, 0, x);
  }

  combineImages(mixed, foreground);

  BOOST_CHECK_EQUAL(qGray(mixed.pixel(0, 0)), 0);
  BOOST_CHECK_EQUAL(qGray(mixed.pixel(1, 0)), 128);
  BOOST_CHECK_EQUAL(qGray(mixed.pixel(2, 0)), 100);
}

BOOST_AUTO_TEST_CASE(test_color_beyond_full_palette_gets_nearest_color) {
  // The gray palette of the mixed image is already full, so the red of the foreground can't be added.
  static const int mixedData[] = {100, 100};
  QImage mixed(makeGrayImage(mixedData, 2, 1));

  QImage foreground(2, 1, QImage::Format_Indexed8);
  foreground.setColorTable({qRgb(255, 255, 255), qRgb(200, 0, 0)});
  foreground.setPixel(0, 0, 1);
  foreground.setPixel(1, 0, 1);
  BinaryImage mask(2, 1, WHITE);
  mask.setPixel(1, 0, BLACK);

  QImage masked(mixed);
  combineImages(mixed, foreground);
  combineImages(masked, foreground, mask);

  // The gray nearest to (200, 0, 0) is 67, not black.
  BOOST_CHECK_EQUAL(mixed.pixel(0, 0), qRgb(67, 67, 67));
  BOOST_CHECK_EQUAL(masked.pixel(1, 0), qRgb(67, 67, 67));
}

BOOST_AUTO_TEST_CASE(test_mask_size_is_checked) {
  static const int mixedData[] = {100, 100, 100, 100};
  QImage mixed(makeGrayImage(mixedData, 4, 1));
  const BinaryImage foreground(4, 1, BLACK);
  const BinaryImage mask(2, 1, BLACK);

  BOOST_CHECK_THROW(combineImages(mixed, foreground, mask), std::invalid_argument);
}

BOOST_AUTO_TEST_CASE(test_apply_mask_black_is_opaque) {
  // Black filling must be opaque black in an image with alpha, not transparent black.
  QImage image(2, 1, QImage::Format_ARGB32);
  image.fill(0xffffffff);
  BinaryImage mask(2, 1, WHITE);
  mask.setPixel(0, 0, BLACK);  // Kept; the white pixel is filled.

  applyMask(image, mask, BLACK);

  BOOST_CHECK_EQUAL(image.pixel(0, 0), 0xffffffffu);
  BOOST_CHECK_EQUAL(image.pixel(1, 0), 0xff000000u);
}

BOOST_AUTO_TEST_CASE(test_unsupported_foreground_format_throws) {
  QImage mixed(4, 1, QImage::Format_RGB32);
  mixed.fill(Qt::white);
  const QImage rgb888(4, 1, QImage::Format_RGB888);
  const QImage gray8(4, 1, QImage::Format_Grayscale8);
  const BinaryImage mask(4, 1, BLACK);

  BOOST_CHECK_THROW(combineImages(mixed, rgb888), std::invalid_argument);
  BOOST_CHECK_THROW(combineImages(mixed, rgb888, mask), std::invalid_argument);
  BOOST_CHECK_THROW(combineImages(mixed, gray8), std::invalid_argument);
  BOOST_CHECK_THROW(combineImages(mixed, gray8, mask), std::invalid_argument);
}

BOOST_AUTO_TEST_CASE(test_indexed8_mixed_with_rgb32_foreground) {
  QImage mixed(4, 1, QImage::Format_Indexed8);
  mixed.setColorTable({qRgb(100, 100, 100)});
  mixed.fill(0);
  QImage foreground(4, 1, QImage::Format_RGB32);
  foreground.fill(qRgb(255, 255, 255));
  foreground.setPixel(1, 0, qRgb(200, 0, 0));
  foreground.setPixel(2, 0, qRgb(0, 180, 0));

  BinaryImage mask(4, 1, WHITE);
  mask.setPixel(1, 0, BLACK);

  QImage masked(mixed);
  combineImages(mixed, foreground);
  combineImages(masked, foreground, mask);

  BOOST_CHECK_EQUAL(mixed.pixel(0, 0), qRgb(100, 100, 100));
  BOOST_CHECK_EQUAL(mixed.pixel(1, 0), qRgb(200, 0, 0));
  BOOST_CHECK_EQUAL(mixed.pixel(2, 0), qRgb(0, 180, 0));
  BOOST_CHECK_EQUAL(masked.pixel(0, 0), qRgb(100, 100, 100));
  BOOST_CHECK_EQUAL(masked.pixel(1, 0), qRgb(200, 0, 0));
  BOOST_CHECK_EQUAL(masked.pixel(2, 0), qRgb(100, 100, 100));

  // With a full 256-entry palette, RGB32 foreground colors fall back to the nearest existing color.
  static const int fullPaletteData[] = {100, 100, 100, 100};
  QImage fullMixed(makeGrayImage(fullPaletteData, 4, 1));
  combineImages(fullMixed, foreground);
  BOOST_CHECK_EQUAL(fullMixed.pixel(1, 0), qRgb(67, 67, 67));
  BOOST_CHECK_EQUAL(fullMixed.pixel(2, 0), qRgb(60, 60, 60));
}

BOOST_AUTO_TEST_CASE(mask_selects_white_and_crosses_word_and_row_boundaries) {
  const QSize size(35, 2);
  const QRgb gray = qRgb(90, 90, 90);
  const QRgb black = qRgb(0, 0, 0);
  const QRgb white = qRgb(255, 255, 255);
  BinaryImage mask(size, WHITE);
  mask.setPixel(31, 1, BLACK);
  mask.setPixel(32, 1, BLACK);
  BinaryImage mono(size, WHITE);
  mono.setPixel(31, 1, BLACK);
  mono.setPixel(33, 1, BLACK);

  QImage indexed(size, QImage::Format_Indexed8);
  indexed.setColorTable({gray, white, black});
  indexed.fill(1);
  indexed.setPixel(31, 1, 2);
  indexed.setPixel(33, 1, 2);
  const QImage rgb = indexed.convertToFormat(QImage::Format_ARGB32);
  int pixels[70]{};
  for (int i = 0; i < 70; ++i) {
    pixels[i] = (i == 66 || i == 68) ? 0 : 255;
  }
  const QImage grayImage = makeGrayImage(pixels, 35, 2);
  for (auto background : {indexed, rgb, grayImage}) {
    background.fill(background.depth() == 8 ? (background.colorCount() == 256 ? 90u : 0u) : gray);
    const QRgb original = background.pixel(0, 0);
    for (bool masked : {false, true}) {
      auto check = [&](const auto& foreground) {
        QImage result = background;
        if (masked) {
          combineImages(result, foreground, mask);
        } else {
          combineImages(result, foreground);
        }
        BOOST_CHECK_EQUAL(result.pixel(31, 0), original);
        BOOST_CHECK_EQUAL(result.pixel(31, 1), black);
        BOOST_CHECK_EQUAL(result.pixel(32, 1), masked ? white : original);
        BOOST_CHECK_EQUAL(result.pixel(33, 1), masked ? original : black);
      };
      check(mono);
      check(indexed);
      check(rgb);
      check(grayImage);
    }
    applyMask(background, mask, WHITE);
    BOOST_CHECK_EQUAL(background.pixel(31, 1), original);
    BOOST_CHECK_EQUAL(background.pixel(33, 1), white);
  }
}

BOOST_AUTO_TEST_CASE(mask_skips_invalid_palette_entries) {
  QImage source(2, 1, QImage::Format_Indexed8);
  source.setColorTable({qRgb(1, 2, 3)});
  source.fill(1);
  QImage target(2, 1, QImage::Format_RGB32);
  target.fill(Qt::white);
  BinaryImage mask(2, 1, WHITE);
  BOOST_CHECK_NO_THROW(combineImages(target, source, mask));
  mask.setPixel(1, 0, BLACK);
  BOOST_CHECK_THROW(combineImages(target, source, mask), std::invalid_argument);
  BOOST_CHECK_THROW(combineImages(target, source), std::invalid_argument);
}

BOOST_AUTO_TEST_CASE(mask_preserves_palette_order_across_empty_partial_and_full_words) {
  QImage image(99, 1, QImage::Format_Indexed8);
  image.setColorTable({qRgb(0, 0, 0)});
  image.fill(0);
  QImage source(image.size(), QImage::Format_RGB32);
  BinaryImage mask(image.size(), BLACK);
  for (int x = 0; x < image.width(); ++x) {
    source.setPixel(x, 0, qRgb(x + 1, 0, 0));
    if (x < 64 && x != 33 && x != 60) {
      mask.setPixel(x, 0, WHITE);
    }
  }
  combineImages(image, source, mask);
  int index = 0;
  for (int x = 0; x < image.width(); ++x) {
    const bool selected = x == 33 || x == 60 || x >= 64;
    BOOST_CHECK_EQUAL(image.pixelIndex(x, 0), selected ? ++index : 0);
    BOOST_CHECK_EQUAL(image.pixel(x, 0), selected ? source.pixel(x, 0) : qRgb(0, 0, 0));
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
