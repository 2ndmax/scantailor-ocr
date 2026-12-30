// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BWColor.h>
#include <BinaryImage.h>
#include <ConnectivityMap.h>
#include <InfluenceMap.h>

#include <QImage>
#include <boost/test/unit_test.hpp>
#include <cstring>
#include <random>
#include <type_traits>
#include <utility>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

BOOST_AUTO_TEST_SUITE(BinaryImageTestSuite)

BOOST_AUTO_TEST_CASE(test_null_image) {
  BOOST_CHECK(BinaryImage().toQImage() == QImage());
  BOOST_CHECK(BinaryImage(QImage()).toQImage() == QImage());
}

BOOST_AUTO_TEST_CASE(test_from_to_qimage) {
  const int w = 50;
  const int h = 64;
  QImage qimgArgb32(w, h, QImage::Format_ARGB32);
  QImage qimgMono(w, h, QImage::Format_Mono);
  std::memset(qimgMono.bits(), 0, static_cast<size_t>(qimgMono.sizeInBytes()));
  qimgMono.setColorCount(2);
  qimgMono.setColor(0, 0xffffffff);
  qimgMono.setColor(1, 0xff000000);
  std::mt19937 rng(0x5CA1E001u);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const unsigned rnd = rng() & 1u;
      qimgArgb32.setPixel(x, y, rnd ? 0x66888888 : 0x66777777);
      qimgMono.setPixel(x, y, rnd ? 0 : 1);
    }
  }

  QImage qimgMonoLsb(qimgMono.convertToFormat(QImage::Format_MonoLSB));
  QImage qimgRgb32(qimgArgb32.convertToFormat(QImage::Format_RGB32));
  QImage qimgArgb32Pm(qimgArgb32.convertToFormat(QImage::Format_ARGB32_Premultiplied));
  QImage qimgIndexed8(qimgRgb32.convertToFormat(QImage::Format_Indexed8));

  BOOST_REQUIRE(BinaryImage(qimgMono).toQImage() == qimgMono);
  BOOST_CHECK(BinaryImage(qimgMonoLsb).toQImage() == qimgMono);
  BOOST_CHECK(BinaryImage(qimgArgb32).toQImage() == qimgMono);
  BOOST_CHECK(BinaryImage(qimgRgb32).toQImage() == qimgMono);
  BOOST_CHECK(BinaryImage(qimgArgb32Pm).toQImage() == qimgMono);
  BOOST_CHECK(BinaryImage(qimgIndexed8).toQImage() == qimgMono);
}

BOOST_AUTO_TEST_CASE(test_full_fill) {
  BinaryImage white(100, 100);
  white.fill(WHITE);

  QImage qWhite(100, 100, QImage::Format_Mono);
  qWhite.setColorCount(2);
  qWhite.setColor(0, 0xff000000);
  qWhite.setColor(1, 0xffffffff);
  qWhite.fill(1);

  BOOST_REQUIRE(BinaryImage(qWhite) == white);

  BinaryImage black(30, 30);
  black.fill(BLACK);

  QImage qBlack(30, 30, QImage::Format_Mono);
  qBlack.setColorCount(2);
  qBlack.setColor(0, 0xff000000);
  qBlack.setColor(1, 0xffffffff);
  qBlack.fill(0);

  BOOST_REQUIRE(BinaryImage(qBlack) == black);
}

BOOST_AUTO_TEST_CASE(test_partial_fill_small) {
  QImage qImage(randomMonoQImage(100, 100));

  const QRect rect(80, 80, 20, 20);
  BinaryImage image(qImage);
  image.fill(rect, WHITE);
  QImage whiteRect(rect.width(), rect.height(), QImage::Format_Mono);
  whiteRect.setColorCount(2);
  whiteRect.setColor(0, 0xffffffff);
  whiteRect.setColor(1, 0xff000000);
  whiteRect.fill(0);
  BOOST_REQUIRE(image.toQImage().copy(rect) == whiteRect);
  BOOST_CHECK(surroundingsIntact(image.toQImage(), qImage, rect));
}

BOOST_AUTO_TEST_CASE(test_partial_fill_large) {
  QImage qImage(randomMonoQImage(100, 100));

  const QRect rect(20, 20, 79, 79);
  BinaryImage image(qImage);
  image.fill(rect, WHITE);
  QImage whiteRect(rect.width(), rect.height(), QImage::Format_Mono);
  whiteRect.setColorCount(2);
  whiteRect.setColor(0, 0xffffffff);
  whiteRect.setColor(1, 0xff000000);
  whiteRect.fill(0);
  BOOST_REQUIRE(image.toQImage().copy(rect) == whiteRect);
  BOOST_CHECK(surroundingsIntact(image.toQImage(), qImage, rect));
}

BOOST_AUTO_TEST_CASE(test_fill_except) {
  QImage qImage(randomMonoQImage(100, 100));

  const QRect rect(20, 20, 79, 79);
  BinaryImage image(qImage);
  image.fillExcept(rect, BLACK);

  QImage blackImage(qImage.width(), qImage.height(), QImage::Format_Mono);
  blackImage.setColorCount(2);
  blackImage.setColor(0, 0xffffffff);
  blackImage.setColor(1, 0xff000000);
  blackImage.fill(1);

  BOOST_REQUIRE(image.toQImage().copy(rect) == qImage.copy(rect));
  BOOST_CHECK(surroundingsIntact(image.toQImage(), blackImage, rect));
}

// A part of a 16 bit image is binarized from its own position, not from the top left corner.
BOOST_AUTO_TEST_CASE(test_part_of_rgb16_image) {
  QImage image(100, 100, QImage::Format_RGB16);
  image.fill(Qt::white);
  for (int y = 50; y < 60; ++y) {
    for (int x = 50; x < 60; ++x) {
      image.setPixel(x, y, qRgb(0, 0, 0));
    }
  }
  const BinaryImage part(image, QRect(50, 50, 10, 10));
  BOOST_REQUIRE(part.size() == QSize(10, 10));
  BOOST_CHECK_EQUAL(part.countBlackPixels(), 100);

  const BinaryImage corner(image, QRect(0, 0, 10, 10));
  BOOST_CHECK_EQUAL(corner.countBlackPixels(), 0);
}

BOOST_AUTO_TEST_CASE(test_content_bounding_box4) {
  static const int inp[]
      = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0,
         0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  const BinaryImage img(makeBinaryImage(inp, 9, 8));
  BOOST_CHECK(img.contentBoundingBox() == QRect(1, 1, 6, 6));
}

BOOST_AUTO_TEST_CASE(test_connectivity_map_from_influence_map) {
  BinaryImage seed(8, 8, WHITE);
  seed.fill(QRect(1, 1, 2, 2), BLACK);
  seed.fill(QRect(5, 5, 2, 2), BLACK);
  const ConnectivityMap initial(seed, CONN4);
  const InfluenceMap imap(initial);

  const ConnectivityMap copied(imap);
  BOOST_REQUIRE(copied.data() != nullptr);
  BOOST_CHECK_EQUAL(copied.stride(), copied.size().width() + 2);
  BOOST_CHECK_EQUAL(copied.maxLabel(), imap.maxLabel());
  BOOST_CHECK_EQUAL(copied.data()[1 * copied.stride() + 1], imap.data()[1 * imap.stride() + 1].label);
  BOOST_CHECK_EQUAL(copied.data()[5 * copied.stride() + 5], imap.data()[5 * imap.stride() + 5].label);

  // Fast-path assignment on matching size must update maxLabel() and pixel labels.
  ConnectivityMap assigned(QSize(8, 8));
  BOOST_REQUIRE_EQUAL(assigned.maxLabel(), 0u);
  assigned = imap;
  BOOST_REQUIRE(assigned.data() != nullptr);
  BOOST_CHECK_EQUAL(assigned.maxLabel(), imap.maxLabel());
  BOOST_CHECK_EQUAL(assigned.data()[5 * assigned.stride() + 5], imap.data()[5 * imap.stride() + 5].label);
}

BOOST_AUTO_TEST_CASE(test_subrect_extraction_and_roundtrip_invariants) {
  std::mt19937 rng(0x5CA1E0D4u);
  for (const int w : {1, 7, 9, 31, 32, 33, 64, 65}) {
    const int h = 7;
    BinaryImage bin(w, h, WHITE);
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        if ((rng() & 1u) != 0) {
          bin.setPixel(x, y, BLACK);
        }
      }
    }

    // Roundtrip to QImage and inversion involution.
    BOOST_REQUIRE(BinaryImage(bin.toQImage()) == bin);
    BOOST_REQUIRE(bin.inverted().inverted() == bin);
    BOOST_REQUIRE_EQUAL(bin.countBlackPixels() + bin.countWhitePixels(), w * h);
  }

  // Sub-rect extraction with unaligned offsets and widths across QImage formats.
  const int fullW = 73;
  const int fullH = 11;
  BinaryImage fullBin(fullW, fullH, WHITE);
  for (int y = 0; y < fullH; ++y) {
    for (int x = 0; x < fullW; ++x) {
      if ((rng() & 1u) != 0) {
        fullBin.setPixel(x, y, BLACK);
      }
    }
  }
  const QImage mono = fullBin.toQImage();
  const QImage monoLsb = mono.convertToFormat(QImage::Format_MonoLSB);
  const QImage rgb32 = mono.convertToFormat(QImage::Format_RGB32);
  const QImage indexed8 = rgb32.convertToFormat(QImage::Format_Indexed8);

  for (const int x0 : {0, 1, 7, 13, 31, 32, 33}) {
    for (const int rw : {1, 7, 9, 31, 32, 33}) {
      if (x0 + rw > fullW) {
        continue;
      }
      const QRect rect(x0, 2, rw, 5);
      for (const QImage& src : {mono, monoLsb, rgb32, indexed8}) {
        const BinaryImage sub(src, rect);
        BOOST_REQUIRE(sub.size() == rect.size());
        for (int y = 0; y < rect.height(); ++y) {
          for (int x = 0; x < rect.width(); ++x) {
            BOOST_REQUIRE_EQUAL(sub.getPixel(x, y), fullBin.getPixel(rect.left() + x, rect.top() + y));
          }
        }
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(color_thresholds_and_padding_at_word_boundaries) {
  QImage source(71, 5, QImage::Format_ARGB32);
  for (int y = 0; y < source.height(); ++y) {
    for (int x = 0; x < source.width(); ++x) {
      source.setPixel(x, y, qRgba(x * 13 % 256, y * 61, x * 37 % 256, x * 17 % 256));
    }
  }
  for (auto format : {QImage::Format_RGB16, QImage::Format_RGB32, QImage::Format_ARGB32,
                      QImage::Format_ARGB32_Premultiplied, QImage::Format_Indexed8}) {
    const QImage image = source.convertToFormat(format);
    for (int threshold : {0, 1, 128, 255, 256}) {
      const BinaryImage full(image, threshold);
      for (int width : {1, 31, 32, 33, 63, 64, 65}) {
        const QRect rect(5, 1, width, 3);
        const BinaryImage crop(image, rect, threshold);
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
          for (int x = rect.left(); x <= rect.right(); ++x) {
            const QRgb c = image.pixel(x, y);
            bool black = qGray(c) < threshold;
            if (format == QImage::Format_ARGB32_Premultiplied) {
              const int graySum = 11 * qRed(c) + 16 * qGreen(c) + 5 * qBlue(c);
              black = qAlpha(c) == 0 || 255 * graySum < 32 * threshold * qAlpha(c);
            }
            BOOST_REQUIRE_EQUAL(full.getPixel(x, y), black ? BLACK : WHITE);
            BOOST_REQUIRE_EQUAL(crop.getPixel(x - rect.left(), y - rect.top()), full.getPixel(x, y));
          }
          if (width % 32) {
            const uint32_t last = crop.data()[(y - rect.top() + 1) * crop.wordsPerLine() - 1];
            BOOST_CHECK_EQUAL(last << (width % 32), 0u);
          }
        }
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_move_semantics) {
  static_assert(std::is_nothrow_move_constructible_v<BinaryImage>);
  static_assert(std::is_nothrow_move_assignable_v<BinaryImage>);
  static_assert(std::is_nothrow_swappable_v<BinaryImage>);

  // Move construction transfers unique ownership without COW detach.
  BinaryImage src(40, 12, WHITE);
  src.setPixel(0, 0, BLACK);
  src.setPixel(39, 11, BLACK);
  const uint32_t* const origPtr = src.data();
  BinaryImage moved(std::move(src));
  BOOST_CHECK(src.isNull());
  BOOST_CHECK_EQUAL(src.width(), 0);
  BOOST_CHECK_EQUAL(src.height(), 0);
  BOOST_CHECK_EQUAL(src.wordsPerLine(), 0);
  BOOST_CHECK(src.data() == nullptr);
  BOOST_CHECK_EQUAL(moved.width(), 40);
  BOOST_CHECK_EQUAL(moved.height(), 12);
  BOOST_CHECK(moved.data() == origPtr);
  BOOST_CHECK_EQUAL(moved.getPixel(0, 0), BLACK);
  BOOST_CHECK_EQUAL(moved.getPixel(39, 11), BLACK);
  BOOST_CHECK_EQUAL(moved.countBlackPixels(), 2);

  // Move construction from a null image leaves both null.
  BinaryImage nullSrc;
  BinaryImage nullMoved(std::move(nullSrc));
  BOOST_CHECK(nullSrc.isNull());
  BOOST_CHECK(nullMoved.isNull());

  // Move assignment replaces populated target and adopts source's unique buffer.
  BinaryImage target(16, 8, BLACK);
  const uint32_t* const movedPtr = moved.data();
  target = std::move(moved);
  BOOST_CHECK(moved.isNull());
  BOOST_CHECK_EQUAL(target.width(), 40);
  BOOST_CHECK_EQUAL(target.height(), 12);
  BOOST_CHECK(target.data() == movedPtr);
  BOOST_CHECK_EQUAL(target.getPixel(0, 0), BLACK);
  BOOST_CHECK_EQUAL(target.getPixel(39, 11), BLACK);
  BOOST_CHECK_EQUAL(target.countBlackPixels(), 2);

  // Self move-assignment preserves buffer and contents.
  BinaryImage& alias = target;
  target = std::move(alias);
  BOOST_CHECK(!target.isNull());
  BOOST_CHECK(target.data() == movedPtr);
  BOOST_CHECK_EQUAL(target.width(), 40);
  BOOST_CHECK_EQUAL(target.height(), 12);
  BOOST_CHECK_EQUAL(target.countBlackPixels(), 2);

  // Move assignment from a null image releases target and makes it null.
  target = std::move(nullMoved);
  BOOST_CHECK(target.isNull());
  BOOST_CHECK(nullMoved.isNull());

  // Move construction from a shared image preserves sharing and COW semantics.
  BinaryImage keep(16, 8, WHITE);
  keep.setPixel(2, 3, BLACK);
  BinaryImage sharedSrc(keep);
  const uint32_t* const sharedPtr = static_cast<const BinaryImage&>(keep).data();
  BinaryImage sharedMoved(std::move(sharedSrc));
  BOOST_CHECK(sharedSrc.isNull());
  BOOST_CHECK(static_cast<const BinaryImage&>(sharedMoved).data() == sharedPtr);
  BOOST_CHECK(static_cast<const BinaryImage&>(keep).data() == sharedPtr);
  sharedMoved.setPixel(4, 5, BLACK);
  BOOST_CHECK(static_cast<const BinaryImage&>(sharedMoved).data() != sharedPtr);
  BOOST_CHECK_EQUAL(keep.getPixel(2, 3), BLACK);
  BOOST_CHECK_EQUAL(keep.getPixel(4, 5), WHITE);
  BOOST_CHECK_EQUAL(sharedMoved.getPixel(2, 3), BLACK);
  BOOST_CHECK_EQUAL(sharedMoved.getPixel(4, 5), BLACK);
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc