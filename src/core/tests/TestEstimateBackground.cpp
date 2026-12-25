// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <EstimateBackground.h>
#include <GrayImage.h>
#include <Grayscale.h>
#include <NullTaskStatus.h>
#include <PolynomialSurface.h>

#include <QPolygonF>
#include <QRectF>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace Tests {
using namespace imageproc;

namespace {
GrayImage uniform(const QSize& size) {
  GrayImage image(size);
  image.fill(200);
  return image;
}

bool activePixelsEqual(const GrayImage& a, const GrayImage& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (int y = 0; y < a.height(); ++y) {
    if (std::memcmp(a.data() + static_cast<ptrdiff_t>(y) * a.stride(),
                    b.data() + static_cast<ptrdiff_t>(y) * b.stride(), static_cast<size_t>(a.width()))
        != 0) {
      return false;
    }
  }
  return true;
}

int maxActiveDeviation(const GrayImage& image, const int target) {
  int deviation = 0;
  for (int y = 0; y < image.height(); ++y) {
    const uint8_t* line = image.data() + static_cast<ptrdiff_t>(y) * image.stride();
    for (int x = 0; x < image.width(); ++x) {
      deviation = std::max(deviation, std::abs(line[x] - target));
    }
  }
  return deviation;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(EstimateBackgroundTestSuite)

BOOST_AUTO_TEST_CASE(test_very_thin_images) {
  // A content area that is just a line, e.g. a separator: scaled to 300 px, the other side
  // became 0 and the framed working image was written outside its memory.
  const PolynomialSurface wide(estimateBackground(uniform(QSize(5000, 15)), QPolygonF(), NullTaskStatus(), nullptr));
  BOOST_CHECK(wide.render(QSize(50, 3)).size() == QSize(50, 3));
  const PolynomialSurface tall(estimateBackground(uniform(QSize(15, 5000)), QPolygonF(), NullTaskStatus(), nullptr));
  BOOST_CHECK(tall.render(QSize(3, 50)).size() == QSize(3, 50));

  // An empty image gives a flat background instead of an exception.
  BOOST_CHECK_NO_THROW(estimateBackground(GrayImage(), QPolygonF(), NullTaskStatus(), nullptr));
}

BOOST_AUTO_TEST_CASE(test_framed_image_without_pixels) {
  BOOST_TEST(createFramedImage(QSize(300, 0), 255, 0).height() == 0);
  BOOST_TEST(createFramedImage(QSize(0, 300), 255, 0).width() == 0);
}

BOOST_AUTO_TEST_CASE(test_small_odd_and_word_boundary_dimensions) {
  const QSize sizes[] = {
      QSize(1, 1),  QSize(1, 17),  QSize(17, 1),  QSize(2, 3),   QSize(3, 2),   QSize(3, 5),   QSize(5, 3),
      QSize(7, 11), QSize(31, 19), QSize(32, 19), QSize(33, 19), QSize(63, 19), QSize(64, 19), QSize(65, 19),
  };
  for (const QSize size : sizes) {
    // Uniform background with a thin dark horizontal stroke so seedFillTopBottomInPlace processes non-uniform columns.
    GrayImage image = uniform(size);
    if (size.width() >= 5 && size.height() >= 5) {
      const int strokeY = size.height() / 2;
      for (int x = 1; x < size.width() - 1; ++x) {
        image.data()[static_cast<ptrdiff_t>(strokeY) * image.stride() + x] = 60;
      }
    }
    const PolynomialSurface surface = estimateBackground(image, QPolygonF(), NullTaskStatus(), nullptr);
    const GrayImage rendered = surface.render(size);
    BOOST_REQUIRE(rendered.size() == size);
    BOOST_CHECK_MESSAGE(maxActiveDeviation(rendered, 200) <= 5, "size " << size.width() << "x" << size.height()
                                                                        << " dev "
                                                                        << maxActiveDeviation(rendered, 200));
  }
}

BOOST_AUTO_TEST_CASE(test_sparse_vertical_columns_are_cleared) {
  const QSize sizes[] = {
      QSize(31, 20), QSize(32, 20), QSize(33, 20), QSize(63, 20),
      QSize(64, 20), QSize(65, 20), QSize(33, 21), QSize(65, 21),
  };
  for (const QSize size : sizes) {
    const int width = size.width();
    const int height = size.height();
    // Keep the left region well above width/4 so clearSparseHorizontalLines preserves the bottom rows.
    const int leftWidth = width >= 60 ? 32 : 24;

    GrayImage image(size);
    for (int y = 0; y < height; ++y) {
      uint8_t* line = image.data() + static_cast<ptrdiff_t>(y) * image.stride();
      for (int x = 0; x < width; ++x) {
        // Constant 200 on the left, rising toward 250 on the right so un-cleared right columns shift the fit.
        line[x] = x < leftWidth ? 200 : static_cast<uint8_t>(200 + 50 * (x - leftWidth + 1) / (width - leftWidth));
      }
    }

    QPolygonF leftOnly;
    leftOnly << QPointF(0, 0) << QPointF(leftWidth, 0) << QPointF(leftWidth, height) << QPointF(0, height);

    // A 3 px band at the bottom edge stays black after 3x3 erosion only on the last 2 rows (< height/4).
    QPolygonF withSparseBand;
    withSparseBand << QPointF(0, 0) << QPointF(leftWidth, 0) << QPointF(leftWidth, height - 3)
                   << QPointF(width, height - 3) << QPointF(width, height) << QPointF(0, height);

    // A taller band survives both erosion and clearSparseVerticalLines and must change the fitted surface.
    QPolygonF withTallBand;
    withTallBand << QPointF(0, 0) << QPointF(leftWidth, 0) << QPointF(leftWidth, height - 8)
                 << QPointF(width, height - 8) << QPointF(width, height) << QPointF(0, height);

    const GrayImage ref = estimateBackground(image, leftOnly, NullTaskStatus(), nullptr).render(size);
    const GrayImage sparse = estimateBackground(image, withSparseBand, NullTaskStatus(), nullptr).render(size);
    const GrayImage tall = estimateBackground(image, withTallBand, NullTaskStatus(), nullptr).render(size);

    BOOST_CHECK_MESSAGE(activePixelsEqual(sparse, ref),
                        "sparse vertical band was not cleared for size " << width << "x" << height);
    BOOST_CHECK_MESSAGE(!activePixelsEqual(tall, ref),
                        "tall vertical band unexpectedly matched left-only fit for size " << width << "x" << height);
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
