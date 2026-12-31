// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputGeneratorTestHelpers.h"

#include <CylindricalSurfaceDewarper.h>
#include <Grayscale.h>
#include <RasterDewarper.h>
#include <filters/output/OutputGeneratorProcessor.h>

namespace Tests {
using namespace Tests::output_gen;

namespace {
const int TEXT_LEFT = 300;
const int TEXT_RIGHT = 2180;

QImage whiteA4Page() {
  QImage page(A4_PAGE_SIZE, QImage::Format_RGB32);
  page.fill(Qt::white);
  const Dpm dpm(DPI);
  page.setDotsPerMeterX(dpm.horizontal());
  page.setDotsPerMeterY(dpm.vertical());
  return page;
}

/**
 * Draws a line of dark letters, grouped into words of pseudo-random length, from \p left to exactly \p right.
 */
void drawWords(QPainter& painter, const int left, const int right, const int y) {
  const int letterWidth = 14;
  const int letterHeight = 32;
  const int gapBetweenLetters = 8;
  const int gapBetweenWords = 24;
  unsigned int random = 12345 + static_cast<unsigned int>(y);
  int lettersLeftInWord = 5;
  int x = left;
  while (x + letterWidth < right) {
    painter.fillRect(x, y, letterWidth, letterHeight, Qt::black);
    x += letterWidth + gapBetweenLetters;
    if (--lettersLeftInWord == 0) {
      random = random * 1103515245 + 12345;
      lettersLeftInWord = 3 + (random >> 16) % 7;
      x += gapBetweenWords;
    }
  }
  painter.fillRect(right - letterWidth, y, letterWidth, letterHeight, Qt::black);
}

/** A line of "H" shaped letters that get narrower towards the right edge, as near the spine of a book. */
void drawLettersNarrowingToTheRight(QPainter& painter, const int y) {
  const int narrowingStart = 1400;
  double x = TEXT_LEFT;
  while (x < TEXT_RIGHT) {
    const double scale = (x < narrowingStart) ? 1.0 : 1.0 - 0.25 * (x - narrowingStart) / (TEXT_RIGHT - narrowingStart);
    const int stem = static_cast<int>(std::lround(8 * scale));
    const int width = static_cast<int>(std::lround(40 * scale));
    painter.fillRect(static_cast<int>(x), y, stem, 60, Qt::black);
    painter.fillRect(static_cast<int>(x) + width - stem, y, stem, 60, Qt::black);
    painter.fillRect(static_cast<int>(x), y + 27, width, 6, Qt::black);
    x += 60 * scale;
  }
}

double edgeTiltInDegrees(const QPointF& top, const QPointF& bottom) {
  return std::atan2(bottom.x() - top.x(), bottom.y() - top.y()) * 180.0 / constants::PI;
}

double leftEdgeTilt(const dewarping::DistortionModel& model) {
  return edgeTiltInDegrees(model.topCurve().polyline().front(), model.bottomCurve().polyline().front());
}

double rightEdgeTilt(const dewarping::DistortionModel& model) {
  return edgeTiltInDegrees(model.topCurve().polyline().back(), model.bottomCurve().polyline().back());
}

bool closeTo(const QPointF& a, const QPointF& b) {
  const double tolerance = 3.0;
  return (std::abs(a.x() - b.x()) < tolerance) && (std::abs(a.y() - b.y()) < tolerance);
}

bool sameModel(const dewarping::DistortionModel& a, const dewarping::DistortionModel& b) {
  return closeTo(a.topCurve().polyline().front(), b.topCurve().polyline().front())
         && closeTo(a.topCurve().polyline().back(), b.topCurve().polyline().back())
         && closeTo(a.bottomCurve().polyline().front(), b.bottomCurve().polyline().front())
         && closeTo(a.bottomCurve().polyline().back(), b.bottomCurve().polyline().back());
}
}  // namespace


namespace {
bool narrowingLettersPageFindsNoModel(const DewarpingMode mode,
                                      const int lines,
                                      const int lineStep,
                                      dewarping::DistortionModel& model) {
  QImage page = whiteA4Page();
  {
    QPainter painter(&page);
    for (int line = 0; line < lines; ++line) {
      drawLettersNarrowingToTheRight(painter, 300 + line * lineStep);
    }
  }
  Run run;
  run.page = page;
  run.content = QRectF(QPointF(0, 0), A4_PAGE_SIZE);
  run.dewarpingMode = mode;
  run.evenOutLetterWidths = true;
  bool noModelFound = false;
  run.noModelFound = &noModelFound;
  run.resultingModel = &model;
  generate(run);
  return noModelFound;
}
}  // namespace


BOOST_AUTO_TEST_SUITE(OutputGeneratorDewarpingTestSuite)

BOOST_AUTO_TEST_CASE(test_trapezoid_dewarping_of_a_page_without_lines_reports_no_model) {
  Run run;
  run.trapezoidDewarping = true;
  run.blankPage = true;
  bool noModelFound = false;
  run.noModelFound = &noModelFound;
  const OutputImage output = generate(run);
  BOOST_REQUIRE(!output.isNull());
  BOOST_TEST(noModelFound);
}

BOOST_AUTO_TEST_CASE(test_filling_the_margins_doesnt_decide_how_a_page_is_dewarped) {
  // A block of text and, far below it, a short footnote, inside a content box drawn by hand.
  QImage page = whiteA4Page();
  {
    QPainter painter(&page);
    for (int line = 0; line < 18; ++line) {
      drawWords(painter, TEXT_LEFT, TEXT_RIGHT, 400 + line * 70);
    }
    drawWords(painter, TEXT_LEFT, TEXT_LEFT + 700, 3150);
    drawWords(painter, TEXT_LEFT, TEXT_LEFT + 700, 3236);
  }

  for (const DewarpingMode mode : {AUTO, TRAPEZOID}) {
    Run run;
    run.page = page;
    run.content = QRectF(260, 384, 1960, 2860);
    run.dewarpingMode = mode;

    dewarping::DistortionModel filledModel;
    bool filledNoModel = false;
    run.fillMargins = true;
    run.resultingModel = &filledModel;
    run.noModelFound = &filledNoModel;
    generate(run);

    dewarping::DistortionModel unfilledModel;
    bool unfilledNoModel = false;
    run.fillMargins = false;
    run.resultingModel = &unfilledModel;
    run.noModelFound = &unfilledNoModel;
    generate(run);

    BOOST_TEST(filledNoModel == unfilledNoModel);
    BOOST_TEST(sameModel(filledModel, unfilledModel));
  }
}

BOOST_AUTO_TEST_CASE(test_both_edges_of_a_tilted_text_block_keep_their_tilt) {
  // Horizontal lines whose ends all lie on edges tilted by 3.5 degrees: within what the tracer accepts.
  const double shiftPerRow = std::tan(3.5 * constants::PI / 180.0);
  QImage page = whiteA4Page();
  {
    QPainter painter(&page);
    for (int line = 0; line < 40; ++line) {
      const int y = 300 + line * 70;
      const int shift = static_cast<int>(std::lround((y - 300) * shiftPerRow));
      drawWords(painter, TEXT_LEFT + shift, TEXT_RIGHT + shift - 200, y);
    }
  }
  Run run;
  run.page = page;
  run.content = QRectF(QPointF(-200, -200), A4_PAGE_SIZE + QSize(400, 400));
  run.dewarpingMode = AUTO;
  bool noModelFound = true;
  dewarping::DistortionModel model;
  run.noModelFound = &noModelFound;
  run.resultingModel = &model;
  generate(run);

  BOOST_REQUIRE(!noModelFound);
  BOOST_TEST(std::abs(leftEdgeTilt(model) - rightEdgeTilt(model)) < 1.0);
}

BOOST_AUTO_TEST_CASE(test_both_edges_of_a_crookedly_scanned_page_keep_their_tilt) {
  // Upright text, scanned 3 degrees crooked and turned back by Deskew. In the scan both edges are tilted alike.
  const double scanAngle = 3.0;
  QImage page = whiteA4Page();
  {
    QPainter painter(&page);
    painter.translate(A4_PAGE_SIZE.width() / 2.0, A4_PAGE_SIZE.height() / 2.0);
    painter.rotate(scanAngle);
    painter.translate(-A4_PAGE_SIZE.width() / 2.0, -A4_PAGE_SIZE.height() / 2.0);
    for (int line = 0; line < 40; ++line) {
      drawWords(painter, TEXT_LEFT, TEXT_RIGHT, 300 + line * 70);
    }
  }
  Run run;
  run.page = page;
  run.content = QRectF(QPointF(-200, -200), A4_PAGE_SIZE + QSize(400, 400));
  run.dewarpingMode = AUTO;
  run.postRotation = -scanAngle;
  bool noModelFound = true;
  dewarping::DistortionModel model;
  run.noModelFound = &noModelFound;
  run.resultingModel = &model;
  generate(run);

  BOOST_REQUIRE(!noModelFound);
  BOOST_TEST(std::abs(leftEdgeTilt(model) - rightEdgeTilt(model)) < 1.0);
}

BOOST_AUTO_TEST_CASE(test_letter_widths_are_left_alone_on_a_page_without_a_model) {
  // Seven lines are too few for straight lines, with "Auto" and with "Trapezoid", and a short block of them is
  // too little for curved ones.
  const struct {
    DewarpingMode mode;
    int lines;
    int lineStep;
  } cases[] = {{AUTO, 7, 100}, {TRAPEZOID, 7, 400}};

  for (const auto& pageCase : cases) {
    dewarping::DistortionModel model;
    BOOST_REQUIRE(narrowingLettersPageFindsNoModel(pageCase.mode, pageCase.lines, pageCase.lineStep, model));
    BOOST_TEST(model.widthCorrection().isNull());
  }
}

BOOST_AUTO_TEST_CASE(test_letter_widths_are_evened_out_on_a_page_with_a_model) {
  // Shows that the pages of the test above could get a correction at all.
  dewarping::DistortionModel model;
  BOOST_REQUIRE(!narrowingLettersPageFindsNoModel(AUTO, 27, 100, model));
  BOOST_TEST(!model.widthCorrection().isNull());
}

// Normalization with unfilled margins estimates the background over the whole working area, so
// the uneven light and the dark scan edge below the text are part of the estimate before Auto
// dewarping traces the lines. The resulting model is non-trivial and follows the slanted text
// block. Its edges are checked with a tolerance; see the REVIEW-NOTE in OutputGeneratorDewarping.
BOOST_AUTO_TEST_CASE(unfilled_margins_and_normalized_light_keep_the_traced_model) {
  QImage page = whiteA4Page();
  {
    QPainter painter(&page);
    for (int y = 0; y < page.height(); ++y) {
      const int shade = 250 - y * 170 / page.height();
      painter.fillRect(0, y, page.width(), 1, qRgb(shade, shade, shade));
    }
    painter.fillRect(0, page.height() - 20, page.width(), 20, Qt::black);
    for (int line = 0; line < 24; ++line) {
      const double t = line / 23.0;
      const int left = TEXT_LEFT + static_cast<int>(100 * t);
      const int right = TEXT_RIGHT + static_cast<int>(120 * t);
      drawWords(painter, left, right, 500 + line * 100);
    }
  }

  Run run;
  run.page = page;
  run.content = QRectF(260, 384, 1960, 2860);
  run.dewarpingMode = AUTO;
  run.normalizeIlluminationBW = true;
  run.normalizeIlluminationColor = true;
  run.fillMargins = false;
  bool noModelFound = true;
  dewarping::DistortionModel model;
  run.noModelFound = &noModelFound;
  run.resultingModel = &model;
  generate(run);

  BOOST_REQUIRE(!noModelFound);
  BOOST_REQUIRE(model.isValid());
  const auto& top = model.topCurve().polyline();
  const auto& bottom = model.bottomCurve().polyline();
  BOOST_REQUIRE_EQUAL(top.size(), 2u);
  BOOST_REQUIRE_EQUAL(bottom.size(), 2u);
  // About a millimetre at 300 dpi is 12 pixels. The model follows the text, not the page edges.
  const auto near = [](const QPointF& point, const QPointF& expected) {
    return (std::abs(point.x() - expected.x()) < 12.0) && (std::abs(point.y() - expected.y()) < 12.0);
  };
  BOOST_TEST(near(top.front(), QPointF(296, 515)));
  BOOST_TEST(near(top.back(), QPointF(2206, 515)));
  BOOST_TEST(near(bottom.front(), QPointF(387, 2815)));
  BOOST_TEST(near(bottom.back(), QPointF(2255, 2815)));
}

// With very little text there is nothing for marginal dewarping to trace, so it keeps the trivial
// model even with normalized illumination and unfilled margins. The REVIEW-NOTE in
// OutputGeneratorDewarping.cpp is about the traced Auto/Trapezoid model, which this test does not
// exercise; the test above covers that path with a non-trivial model.
BOOST_AUTO_TEST_CASE(few_text_lines_with_normalized_light_keep_the_trivial_marginal_model) {
  QImage page = whiteA4Page();
  {
    QPainter painter(&page);
    for (int y = 0; y < page.height(); ++y) {
      const int shade = 250 - y * 60 / page.height();
      painter.fillRect(0, y, page.width(), 1, qRgb(shade, shade, shade));
    }
    painter.fillRect(0, page.height() - 20, page.width(), 20, Qt::black);
    for (int line = 0; line < 3; ++line) {
      drawWords(painter, TEXT_LEFT, TEXT_RIGHT, 800 + line * 100);
    }
  }
  Run run;
  run.page = page;
  run.content = QRectF(QPointF(0, 0), A4_PAGE_SIZE);
  run.dewarpingMode = MARGINAL;
  run.normalizeIlluminationBW = true;
  run.normalizeIlluminationColor = true;
  run.fillMargins = false;
  bool noModelFound = true;
  dewarping::DistortionModel model;
  run.noModelFound = &noModelFound;
  run.resultingModel = &model;
  generate(run);
  BOOST_REQUIRE(!noModelFound);
  const auto& top = model.topCurve().polyline();
  const auto& bottom = model.bottomCurve().polyline();
  BOOST_CHECK(model.isValid());
  BOOST_TEST(closeTo(top.front(), QPointF(0, 0)));
  BOOST_TEST(closeTo(top.back(), QPointF(A4_PAGE_SIZE.width(), 0)));
  BOOST_TEST(closeTo(bottom.front(), QPointF(0, A4_PAGE_SIZE.height())));
  BOOST_TEST(closeTo(bottom.back(), QPointF(A4_PAGE_SIZE.width(), A4_PAGE_SIZE.height())));
}

BOOST_AUTO_TEST_CASE(dewarping_normalize_illumination_handles_indexed_color_image) {
  QImage indexed = syntheticPage(true, qRgb(0, 0, 0)).convertToFormat(QImage::Format_Indexed8);
  BOOST_REQUIRE(indexed.format() == QImage::Format_Indexed8);
  BOOST_REQUIRE(!indexed.isGrayscale());
  const Dpm dpm(DPI);
  indexed.setDotsPerMeterX(dpm.horizontal());
  indexed.setDotsPerMeterY(dpm.vertical());

  Run run;
  run.page = indexed;
  run.mode = COLOR_GRAYSCALE;
  run.manualModel = undistortedModel(QRectF(0, 0, WIDTH, HEIGHT));
  run.normalizeIlluminationColor = true;
  const QImage output = process(run);
  BOOST_CHECK(!output.isNull());
  BOOST_CHECK_EQUAL(output.width(), WIDTH);
  BOOST_CHECK_EQUAL(output.height(), HEIGHT);
}

BOOST_AUTO_TEST_CASE(empty_model_domain_honors_bg_color_and_source_format) {
  const QSize srcSize(40, 30);
  const QSize dstSize(80, 60);
  const Dpm dpm(DPI);
  QImage base(srcSize, QImage::Format_RGB32);
  base.fill(qRgb(240, 240, 240));
  base.setDotsPerMeterX(dpm.horizontal());
  base.setDotsPerMeterY(dpm.vertical());
  const FilterData data(base);
  ImageTransformation xform(data.xform());
  xform.postScaleToDpi(Dpi(600, 600));
  const QRect outRect = xform.resultingRect().toRect();
  BOOST_REQUIRE_EQUAL(outRect.size().width(), dstSize.width());
  BOOST_REQUIRE_EQUAL(outRect.size().height(), dstSize.height());

  const OutputGenerator generator(xform, QPolygonF(QRectF(outRect)));
  OutputGenerator::Page page;
  page.options = OutputOptions();
  const NullTaskStatus status;
  const output::detail::Processor processor(generator, page, data, status, nullptr);

  // Valid model whose width after scaling (0.1 * 2 = 0.2) rounds to 0, yielding an empty QRect model domain.
  dewarping::DistortionModel thinModel;
  thinModel.setTopCurve(dewarping::Curve(std::vector<QPointF>{QPointF(10, 10), QPointF(10.1, 10)}));
  thinModel.setBottomCurve(dewarping::Curve(std::vector<QPointF>{QPointF(10, 20), QPointF(10.1, 20)}));
  BOOST_REQUIRE(thinModel.isValid());
  const dewarping::CylindricalSurfaceDewarper thinDewarper(thinModel.topCurve().polyline(),
                                                           thinModel.bottomCurve().polyline(), 2.0);
  BOOST_REQUIRE(thinModel.modelDomain(thinDewarper, xform.transform(), outRect).toRect().isEmpty());

  // RasterDewarper::dewarp() retains its exception contract for an empty model domain.
  BOOST_CHECK_THROW(dewarping::RasterDewarper::dewarp(base, dstSize, thinDewarper, QRectF(), Qt::white),
                    std::invalid_argument);
  const imageproc::BinaryImage thinBin(srcSize, imageproc::WHITE);
  BOOST_CHECK_THROW(dewarping::RasterDewarper::dewarp(thinBin, dstSize, thinDewarper, QRectF(), imageproc::BLACK),
                    std::invalid_argument);

  const DepthPerception depth;

  // BinaryImage overload: BLACK and WHITE.
  for (const imageproc::BWColor bg : {imageproc::BLACK, imageproc::WHITE}) {
    const imageproc::BinaryImage out = processor.dewarp(QTransform(), thinBin, xform.transform(), thinModel, depth, bg);
    BOOST_CHECK(out.size() == dstSize);
    BOOST_CHECK_EQUAL(out.countBlackPixels(), bg == imageproc::BLACK ? dstSize.width() * dstSize.height() : 0);
  }

  const auto checkUniformColor = [&](const QImage& src, const QColor& bg, const QImage::Format expectedFmt,
                                     const QRgb expectedPixel, const char* label) {
    BOOST_TEST_INFO_SCOPE(label);
    const QImage out = processor.dewarp(QTransform(), src, xform.transform(), thinModel, depth, bg);
    BOOST_REQUIRE(!out.isNull());
    BOOST_CHECK(out.size() == dstSize);
    BOOST_CHECK_EQUAL(out.format(), expectedFmt);
    for (int y = 0; y < out.height(); ++y) {
      for (int x = 0; x < out.width(); ++x) {
        BOOST_REQUIRE_EQUAL(out.pixel(x, y), expectedPixel);
      }
    }
  };

  const QColor nonWhiteGray(12, 34, 56);
  const int grayVal = qGray(nonWhiteGray.rgb());
  const QRgb grayRgb = qRgb(grayVal, grayVal, grayVal);
  const QColor coloredBg(12, 80, 200);
  const QColor alphaBg(12, 80, 200, 128);

  QImage indexedGray(srcSize, QImage::Format_Indexed8);
  indexedGray.setColorTable(imageproc::createGrayscalePalette());
  indexedGray.fill(200);
  QImage gray8(srcSize, QImage::Format_Grayscale8);
  gray8.fill(200);
  QImage rgb32(srcSize, QImage::Format_RGB32);
  rgb32.fill(qRgb(200, 200, 200));
  QImage argb32(srcSize, QImage::Format_ARGB32);
  argb32.fill(qRgba(200, 200, 200, 255));
  QImage argb32Premul(srcSize, QImage::Format_ARGB32_Premultiplied);
  argb32Premul.fill(qRgba(200, 200, 200, 255));
  QImage rgb888(srcSize, QImage::Format_RGB888);
  rgb888.fill(qRgb(200, 200, 200));

  checkUniformColor(indexedGray, nonWhiteGray, QImage::Format_Indexed8, grayRgb, "Indexed8 gray non-white");
  checkUniformColor(gray8, nonWhiteGray, QImage::Format_Indexed8, grayRgb, "Grayscale8 non-white");
  checkUniformColor(indexedGray, Qt::white, QImage::Format_Indexed8, qRgb(255, 255, 255), "Indexed8 gray white");
  checkUniformColor(rgb32, coloredBg, QImage::Format_RGB32, coloredBg.rgb(), "RGB32 colored");
  checkUniformColor(rgb32, Qt::white, QImage::Format_RGB32, qRgb(255, 255, 255), "RGB32 white");
  checkUniformColor(argb32, alphaBg, QImage::Format_ARGB32, alphaBg.rgba(), "ARGB32 non-opaque");
  checkUniformColor(argb32, Qt::white, QImage::Format_ARGB32, qRgba(255, 255, 255, 255), "ARGB32 white");
  checkUniformColor(argb32Premul, alphaBg, QImage::Format_ARGB32, alphaBg.rgba(), "ARGB32_Premultiplied non-opaque");
  checkUniformColor(rgb888, coloredBg, QImage::Format_RGB32, coloredBg.rgb(), "RGB888 colored");

  // Non-empty model domain must produce results identical to RasterDewarper::dewarp().
  const dewarping::DistortionModel normalModel = undistortedModel(QRectF(4, 4, 32, 22));
  const dewarping::CylindricalSurfaceDewarper normalDewarper(normalModel.topCurve().polyline(),
                                                             normalModel.bottomCurve().polyline(), depth.value());
  const QRect normalDomain = normalModel.modelDomain(normalDewarper, xform.transform(), outRect).toRect();
  BOOST_REQUIRE(!normalDomain.isEmpty());

  for (const auto& entry :
       {std::make_pair(indexedGray, nonWhiteGray), std::make_pair(rgb32, coloredBg), std::make_pair(argb32, alphaBg)}) {
    const QImage actual
        = processor.dewarp(QTransform(), entry.first, xform.transform(), normalModel, depth, entry.second);
    const QImage expected
        = dewarping::RasterDewarper::dewarp(entry.first, dstSize, normalDewarper, normalDomain, entry.second);
    BOOST_REQUIRE_EQUAL(actual.format(), expected.format());
    BOOST_REQUIRE(actual.size() == expected.size());
    BOOST_CHECK(samePixels(actual, expected, actual.rect()));
  }

  imageproc::BinaryImage pattern(srcSize, imageproc::WHITE);
  pattern.fill(QRect(10, 8, 12, 10), imageproc::BLACK);
  const imageproc::BinaryImage actualBin
      = processor.dewarp(QTransform(), pattern, xform.transform(), normalModel, depth, imageproc::BLACK);
  const imageproc::BinaryImage expectedBin
      = dewarping::RasterDewarper::dewarp(pattern, dstSize, normalDewarper, normalDomain, imageproc::BLACK);
  BOOST_CHECK(actualBin == expectedBin);
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
