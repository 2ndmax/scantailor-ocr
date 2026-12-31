// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BackgroundTask.h>
#include <BlackOnWhiteEstimator.h>
#include <FilterData.h>
#include <ImageSettings.h>
#include <LoadFileTask.h>
#include <imageproc/BinaryImage.h>
#include <imageproc/GrayImage.h>
#include <imageproc/Grayscale.h>

#include <QColor>
#include <QImage>
#include <QSize>
#include <QString>
#include <boost/test/unit_test.hpp>
#include <stdexcept>
#include <string>

#include "filters/output/OutputGenerator.h"

BOOST_AUTO_TEST_SUITE(LoadFileTaskTestSuite)

BOOST_AUTO_TEST_CASE(test_unexpected_error_reason) {
  BOOST_CHECK_EQUAL(LoadFileTask::unexpectedErrorReason(QStringLiteral("sample failure")).toStdString(),
                    "Internal processing error (technical detail: sample failure).");
  BOOST_CHECK_EQUAL(LoadFileTask::unexpectedErrorReason(QStringLiteral("   ")).toStdString(),
                    "Internal processing error.");
}

BOOST_AUTO_TEST_CASE(test_internal_exception_messages_are_clean) {
  bool threwEstimator = false;
  try {
    const imageproc::GrayImage gray(QSize(4, 4));
    const imageproc::BinaryImage mask(QSize(5, 5));
    (void) BlackOnWhiteEstimator::isBlackOnWhite(gray, mask);
  } catch (const std::invalid_argument& e) {
    threwEstimator = true;
    BOOST_CHECK_EQUAL(std::string(e.what()), "BlackOnWhiteEstimator: image and mask have different sizes.");
  }
  BOOST_CHECK(threwEstimator);

  bool threwMargins = false;
  try {
    QImage img(4, 4, QImage::Format_Indexed8);
    const imageproc::BinaryImage mask(QSize(5, 5));
    output::fillMarginsInPlace(img, mask, Qt::white);
  } catch (const std::invalid_argument& e) {
    threwMargins = true;
    BOOST_CHECK_EQUAL(std::string(e.what()), "fillMarginsInPlace: image and mask have different sizes.");
  }
  BOOST_CHECK(threwMargins);

  const BackgroundTask::CancelledException cancelled;
  BOOST_CHECK_EQUAL(std::string(cancelled.what()), "BackgroundTask canceled.");
}

BOOST_AUTO_TEST_CASE(test_filter_data_lazy_shared_gray_image) {
  QImage color(8, 6, QImage::Format_RGB32);
  for (int y = 0; y < color.height(); ++y) {
    for (int x = 0; x < color.width(); ++x) {
      color.setPixel(x, y, qRgb(x * 30, y * 40, (x + y) * 15));
    }
  }

  FilterData data(color);
  const FilterData copy1(data);
  const FilterData copy2(data, data.xform());
  const imageproc::GrayImage expected(imageproc::toGrayscale(color));

  BOOST_CHECK(data.grayImage() == expected);
  BOOST_CHECK_EQUAL(copy1.grayImage().data(), data.grayImage().data());
  BOOST_CHECK_EQUAL(copy2.grayImage().data(), data.grayImage().data());

  BOOST_CHECK(data.grayImageBlackOnWhite() == expected);
  data.updateImageParams(ImageSettings::PageParams(imageproc::BinaryThreshold(128), false));
  BOOST_CHECK(data.grayImageBlackOnWhite() == expected.inverted());

  const FilterData nullData{QImage()};
  BOOST_CHECK(nullData.grayImage().isNull());
}

BOOST_AUTO_TEST_CASE(test_image_settings_get_any_page_params) {
  ImageSettings settings;
  const ImageId img(QStringLiteral("spread.tif"));
  BOOST_CHECK(settings.getAnyPageParams(img) == nullptr);

  settings.setPageParams(PageId(img, PageId::RIGHT_PAGE),
                         ImageSettings::PageParams(imageproc::BinaryThreshold(111), true));
  auto found = settings.getAnyPageParams(img);
  BOOST_REQUIRE(found != nullptr);
  BOOST_CHECK_EQUAL(int(found->getBwThreshold()), 111);

  settings.setPageParams(PageId(img, PageId::LEFT_PAGE),
                         ImageSettings::PageParams(imageproc::BinaryThreshold(122), false));
  found = settings.getAnyPageParams(img);
  BOOST_REQUIRE(found != nullptr);
  BOOST_CHECK_EQUAL(int(found->getBwThreshold()), 122);
  BOOST_CHECK(!found->isBlackOnWhite());

  settings.setPageParams(PageId(img, PageId::SINGLE_PAGE),
                         ImageSettings::PageParams(imageproc::BinaryThreshold(133), true));
  found = settings.getAnyPageParams(img);
  BOOST_REQUIRE(found != nullptr);
  BOOST_CHECK_EQUAL(int(found->getBwThreshold()), 133);
  BOOST_CHECK(found->isBlackOnWhite());
}

BOOST_AUTO_TEST_SUITE_END()
