// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputGeneratorTestHelpers.h"

namespace Tests {
using namespace Tests::output_gen;

namespace {
// A large mark that despeckling keeps, and a tiny isolated one that it removes. Both are far
// enough apart that the removed one cannot be kept as a neighbour of the large one.
const QRect MARK_RECT(40, 40, 60, 60);
const QRect SPECKLE_RECT(350, 320, 3, 3);

QImage pageWithMarkAndSpeckle() {
  QImage page(WIDTH, HEIGHT, QImage::Format_RGB32);
  page.fill(qRgb(255, 255, 255));
  const Dpm dpm(DPI);
  page.setDotsPerMeterX(dpm.horizontal());
  page.setDotsPerMeterY(dpm.vertical());
  QPainter painter(&page);
  painter.fillRect(MARK_RECT, Qt::black);
  painter.fillRect(SPECKLE_RECT, Qt::black);
  return page;
}

QImage pageWithMarkSpeckleAndPicture() {
  QImage page = pageWithMarkAndSpeckle();
  for (int y = PICTURE_RECT.top(); y <= PICTURE_RECT.bottom(); ++y) {
    for (int x = PICTURE_RECT.left(); x <= PICTURE_RECT.right(); ++x) {
      const int v = 60 + (x - PICTURE_RECT.left()) * 140 / PICTURE_RECT.width();
      page.setPixel(x, y, qRgb(v, v, v));
    }
  }
  return page;
}

void checkBinaryPixels(const imageproc::BinaryImage& image, const QImage& expected) {
  BOOST_REQUIRE(image.size() == expected.size());
  for (int y = 0; y < expected.height(); ++y) {
    for (int x = 0; x < expected.width(); ++x) {
      const bool expectedBlack = qGray(expected.pixel(x, y)) < 128;
      BOOST_TEST_CONTEXT("x=" << x << " y=" << y) {
        BOOST_CHECK_EQUAL(image.getPixel(x, y) == imageproc::BLACK, expectedBlack);
      }
    }
  }
}

void checkImagePixels(const QImage& image, const QImage& expected) {
  BOOST_REQUIRE(image.size() == expected.size());
  for (int y = 0; y < expected.height(); ++y) {
    for (int x = 0; x < expected.width(); ++x) {
      BOOST_TEST_CONTEXT("x=" << x << " y=" << y) {
        BOOST_CHECK(image.pixel(x, y) == expected.pixel(x, y));
      }
    }
  }
}
}  // namespace


namespace {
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

class RecordingDebugImages : public DebugImages {
 public:
  void add(const QImage& image,
           const QString& label,
           const std::function<QWidget*(const QImage&)>& /*imageViewFactory*/ = {}) override {
    images.emplace_back(label, image.copy());
  }

  void add(const imageproc::BinaryImage& image,
           const QString& label,
           const std::function<QWidget*(const QImage&)>& /*imageViewFactory*/ = {}) override {
    images.emplace_back(label, image.toQImage().copy());
  }

  bool empty() const override { return images.empty(); }

  AutoRemovingFile retrieveNext(QString* /*label*/ = nullptr,
                                std::function<QWidget*(const QImage&)>* /*imageViewFactory*/ = nullptr) override {
    return AutoRemovingFile();
  }

  std::vector<std::pair<QString, QImage>> images;
};

void requireActivePixelsEqual(const QImage& expected, const QImage& actual, const char* context) {
  BOOST_REQUIRE_MESSAGE(expected.size() == actual.size(), context << ": size mismatch");
  BOOST_REQUIRE_MESSAGE(expected.format() == actual.format(), context << ": format mismatch");
  if (expected.isNull()) {
    return;
  }
  const int rowBytes
      = (expected.format() == QImage::Format_Indexed8)
            ? expected.width()
            : (expected.format() == QImage::Format_Mono ? (expected.width() + 7) / 8 : expected.width() * 4);
  for (int y = 0; y < expected.height(); ++y) {
    const uchar* const expLine = expected.constScanLine(y);
    const uchar* const actLine = actual.constScanLine(y);
    if (expected.format() == QImage::Format_Mono) {
      const int fullBytes = expected.width() / 8;
      BOOST_REQUIRE_MESSAGE(std::memcmp(expLine, actLine, static_cast<size_t>(fullBytes)) == 0,
                            context << ": mono row mismatch at y=" << y);
      const int remBits = expected.width() & 7;
      if (remBits > 0) {
        const uint8_t mask = static_cast<uint8_t>(0xffu << (8 - remBits));
        BOOST_REQUIRE_MESSAGE((expLine[fullBytes] & mask) == (actLine[fullBytes] & mask),
                              context << ": mono tail mismatch at y=" << y);
      }
    } else if (std::memcmp(expLine, actLine, static_cast<size_t>(rowBytes)) != 0) {
      BOOST_FAIL(context << ": pixel mismatch at y=" << y);
    }
  }
}

QImage makePictureAndTextPage(const int width, const int height) {
  QImage page(width, height, QImage::Format_RGB32);
  page.fill(qRgb(248, 248, 245));
  uint32_t state = 0x9e3779b9u;
  auto next = [&state](int range) {
    state = state * 1664525u + 1013904223u;
    return static_cast<int>((state >> 8) % static_cast<uint32_t>(range));
  };

  // Text-like dark strokes across the upper portion.
  QPainter painter(&page);
  for (int y = 30; y + 20 < 230; y += 36) {
    for (int x = 40; x < width - 50;) {
      const int lw = 7 + next(11);
      painter.fillRect(x, y + next(3), lw, 16 + next(5), QColor(20, 20, 20));
      x += lw + 4 + ((next(6) == 0) ? 14 : 0);
    }
  }
  painter.end();

  // Textured continuous-tone photo region in the middle so detectPictures finds real content.
  const QRect photoRect(50, 260, width - 100, height - 340);
  for (int y = photoRect.top(); y <= photoRect.bottom(); ++y) {
    auto* const line = reinterpret_cast<QRgb*>(page.scanLine(y));
    for (int x = photoRect.left(); x <= photoRect.right(); ++x) {
      const double base = 110.0 + 65.0 * std::sin(x / 31.0) * std::cos(y / 23.0) + 28.0 * std::sin((x + y) / 73.0);
      const int v = qBound(0, static_cast<int>(base) + next(41) - 20, 255);
      line[x] = qRgb(v, qBound(0, v - 10, 255), qBound(0, v + 5, 255));
    }
  }

  const Dpm dpm(DPI);
  page.setDotsPerMeterX(dpm.horizontal());
  page.setDotsPerMeterY(dpm.vertical());
  return page;
}

std::vector<QPolygonF> zonePolygons(const ZoneSet& zones) {
  std::vector<QPolygonF> polys;
  for (const Zone& zone : zones) {
    polys.push_back(zone.spline().toPolygon());
  }
  return polys;
}
}  // namespace


BOOST_AUTO_TEST_SUITE(OutputGeneratorPipelineTestSuite)

BOOST_AUTO_TEST_CASE(split_output_and_speckles_image_keep_their_pixels) {
  Run run;
  run.page = pageWithMarkAndSpeckle();
  // Split output is only enabled for mixed pages; its foreground is the black-and-white layer.
  run.mode = MIXED;
  run.splitOutput = true;
  run.despeckleLevel = 2.0;
  imageproc::BinaryImage speckles(QSize(1, 1), imageproc::WHITE);
  run.specklesImage = &speckles;
  const OutputImage output = generate(run);
  BOOST_REQUIRE(!output.isNull());

  BOOST_REQUIRE(output.hasSplitLayers());
  BOOST_CHECK(output.getForegroundImage().size() == QSize(WIDTH, HEIGHT));
  BOOST_CHECK(output.getBackgroundImage().size() == QSize(WIDTH, HEIGHT));

  QImage expectedForeground(WIDTH, HEIGHT, QImage::Format_RGB32);
  expectedForeground.fill(qRgb(255, 255, 255));
  {
    QPainter painter(&expectedForeground);
    painter.fillRect(MARK_RECT, Qt::black);
  }
  QImage expectedBackground(WIDTH, HEIGHT, QImage::Format_RGB32);
  expectedBackground.fill(qRgb(255, 255, 255));
  checkImagePixels(output.getForegroundImage(), expectedForeground);
  checkImagePixels(output.getBackgroundImage(), expectedBackground);

  QImage expectedSpeckles(WIDTH, HEIGHT, QImage::Format_RGB32);
  expectedSpeckles.fill(qRgb(255, 255, 255));
  {
    QPainter painter(&expectedSpeckles);
    painter.fillRect(SPECKLE_RECT, Qt::black);
  }
  checkBinaryPixels(speckles, expectedSpeckles);

  Run withoutDespeckling = run;
  withoutDespeckling.despeckleLevel = 0.0;
  withoutDespeckling.specklesImage = nullptr;
  const QImage withSpeckle = process(withoutDespeckling);
  const QImage withoutSpeckle = output.toImage().convertToFormat(QImage::Format_RGB32);
  for (int y = 0; y < HEIGHT; ++y) {
    for (int x = 0; x < WIDTH; ++x) {
      BOOST_TEST_CONTEXT("x=" << x << " y=" << y) {
        if (SPECKLE_RECT.contains(x, y)) {
          BOOST_CHECK_EQUAL(qGray(withoutSpeckle.pixel(x, y)), 255);
        } else {
          BOOST_CHECK_EQUAL(withoutSpeckle.pixel(x, y), withSpeckle.pixel(x, y));
        }
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(automatic_picture_mask_and_speckles_keep_their_pixels) {
  Run run;
  run.page = pageWithMarkSpeckleAndPicture();
  run.mode = MIXED;
  run.pictureShape = FREE_SHAPE;
  run.despeckleLevel = 2.0;
  imageproc::BinaryImage mask(QSize(1, 1), imageproc::WHITE);
  imageproc::BinaryImage speckles(QSize(1, 1), imageproc::WHITE);
  run.autoPictureMask = &mask;
  run.specklesImage = &speckles;
  generate(run);

  QImage expectedSpeckles(WIDTH, HEIGHT, QImage::Format_RGB32);
  expectedSpeckles.fill(qRgb(255, 255, 255));
  {
    QPainter painter(&expectedSpeckles);
    painter.fillRect(SPECKLE_RECT, Qt::black);
  }
  checkBinaryPixels(speckles, expectedSpeckles);

  // Automatic detection sees the gradient as the only picture. In the current mask the detected
  // area is white and everything else, including the black mark, is black. The detector's output
  // is scaled back with one pixel of overflow on each side.
  QImage expectedMask(WIDTH, HEIGHT, QImage::Format_RGB32);
  expectedMask.fill(qRgb(0, 0, 0));
  {
    QPainter painter(&expectedMask);
    painter.fillRect(PICTURE_RECT.adjusted(-1, -1, 1, 1), Qt::white);
  }
  checkBinaryPixels(mask, expectedMask);
}

BOOST_AUTO_TEST_CASE(taking_over_black_on_white_only_changes_that_field) {
  const PageId pageId(ImageId(QStringLiteral("page.png")), PageId::SINGLE_PAGE);
  Run run;
  run.blackOnWhite = false;

  // The run without take-over gives us the parameters exactly as the generator received them.
  Run withoutTakeOver = run;
  withoutTakeOver.takeOverBlackOnWhite = false;
  std::shared_ptr<Settings> beforeSettings;
  withoutTakeOver.settingsOut = &beforeSettings;
  generate(withoutTakeOver);
  BOOST_REQUIRE(beforeSettings);
  const Params before = beforeSettings->getParams(pageId);
  BOOST_REQUIRE(!before.isBlackOnWhite());

  std::shared_ptr<Settings> afterSettings;
  run.settingsOut = &afterSettings;
  generate(run);
  BOOST_REQUIRE(afterSettings);
  const Params after = afterSettings->getParams(pageId);
  BOOST_CHECK(after.isBlackOnWhite());
  QDomDocument beforeDoc;
  QDomDocument afterDoc;
  QDomElement beforeEl = before.toXml(beforeDoc, QStringLiteral("params"));
  beforeDoc.appendChild(beforeEl);
  beforeEl.setAttribute(QStringLiteral("blackOnWhite"), QStringLiteral("1"));
  afterDoc.appendChild(after.toXml(afterDoc, QStringLiteral("params")));
  BOOST_CHECK(beforeDoc.toString() == afterDoc.toString());
}

BOOST_AUTO_TEST_CASE(rectangular_picture_detection_runs_through_process) {
  Run off;
  off.mode = MIXED;
  const QImage withoutDetection = process(off);
  BOOST_CHECK_LT(grayLevels(withoutDetection, inner(PICTURE_RECT)).size(), 3u);

  Run rectangular = off;
  rectangular.pictureShape = RECTANGULAR_SHAPE;
  const QImage withDetection = process(rectangular);
  BOOST_CHECK_GT(grayLevels(withDetection, inner(PICTURE_RECT)).size(), 50u);
}

BOOST_AUTO_TEST_CASE(fill_margins_preserves_border_aligned_content_and_colored_formats) {
  // PR 197: rounding content polygon before rect intersection keeps border-aligned boxes non-empty.
  QImage borderImg(100, 100, QImage::Format_RGB32);
  borderImg.fill(Qt::black);
  QPolygonF borderPoly;
  borderPoly << QPointF(-0.2, -0.2) << QPointF(100.2, -0.2) << QPointF(100.2, 100.2) << QPointF(-0.2, 100.2);
  output::detail::fillMarginsInPlace(borderImg, borderPoly, Qt::white);
  BOOST_CHECK(borderImg.pixel(50, 50) == qRgb(0, 0, 0));

  // P8-03: non-grayscale Indexed8 and RGB888 formats work cleanly without hitting assert or buffer UB.
  for (const bool maskOverload : {false, true}) {
    QImage indexed(40, 40, QImage::Format_Indexed8);
    indexed.setColorTable({qRgb(200, 10, 10), qRgb(10, 10, 200)});
    indexed.fill(0);
    if (!maskOverload) {
      output::detail::fillMarginsInPlace(indexed, QPolygonF(QRectF(10, 10, 20, 20)), Qt::white);
    } else {
      imageproc::BinaryImage mask(QSize(40, 40), imageproc::WHITE);
      mask.fill(QRect(10, 10, 20, 20), imageproc::BLACK);
      output::detail::fillMarginsInPlace(indexed, mask, Qt::white);
    }
    BOOST_CHECK(indexed.pixel(20, 20) == qRgb(200, 10, 10));
    BOOST_CHECK(indexed.pixel(0, 0) == qRgb(255, 255, 255));

    QImage rgb888(40, 40, QImage::Format_RGB888);
    rgb888.fill(QColor(20, 180, 40));
    if (!maskOverload) {
      output::detail::fillMarginsInPlace(rgb888, QPolygonF(QRectF(10, 10, 20, 20)), Qt::white);
    } else {
      imageproc::BinaryImage mask(QSize(40, 40), imageproc::WHITE);
      mask.fill(QRect(10, 10, 20, 20), imageproc::BLACK);
      output::detail::fillMarginsInPlace(rgb888, mask, Qt::white);
    }
    BOOST_CHECK(rgb888.pixel(20, 20) == qRgb(20, 180, 40));
    BOOST_CHECK(rgb888.pixel(0, 0) == qRgb(255, 255, 255));
  }
}

BOOST_AUTO_TEST_CASE(draw_point_ignores_pixels_outside_image_bounds) {
  QImage image(40, 40, QImage::Format_RGB32);
  image.fill(Qt::black);
  output::detail::drawPoint(image, QPointF(-5.0, -5.0));
  output::detail::drawPoint(image, QPointF(42.0, 42.0));
  BOOST_CHECK(image.pixel(0, 0) == qRgb(255, 0, 0));
  BOOST_CHECK(image.pixel(39, 39) == qRgb(255, 0, 0));
  BOOST_CHECK(image.pixel(20, 20) == qRgb(0, 0, 0));
}

BOOST_AUTO_TEST_CASE(output_rect_finder_merges_unions_once_and_trims_narrow_areas) {
  // 1) Two adjacent blocks bridged by a middle strip must collapse into a single exact union.
  {
    imageproc::BinaryImage mask(120, 80, imageproc::BLACK);
    mask.fill(QRect(10, 10, 20, 20), imageproc::WHITE);
    mask.fill(QRect(50, 10, 20, 20), imageproc::WHITE);
    mask.fill(QRect(25, 22, 30, 10), imageproc::WHITE);
    const std::vector<QRect> rects = output::detail::findRectAreas(mask, 100);
    BOOST_REQUIRE_EQUAL(rects.size(), size_t(1));
    BOOST_CHECK(rects[0] == QRect(10, 10, 60, 22));
  }

  // 2) Narrow (< 32 px) white region with a dirty top band (which must be trimmed away before column trimming
  //    measures column density, and with black pixels in the same 32-bit word outside [left, right]).
  {
    imageproc::BinaryImage mask(64, 40, imageproc::BLACK);
    // Thin white trigger on the dirty top band [y=4..7] across [x=10..27], mostly black (> 50%),
    // plus a solid white block at [x=12..25, y=8..35] (14 px wide < 32 px, with black outside x=12..25).
    mask.fill(QRect(10, 4, 2, 4), imageproc::WHITE);
    mask.fill(QRect(26, 4, 2, 4), imageproc::WHITE);
    mask.fill(QRect(12, 8, 14, 28), imageproc::WHITE);
    const std::vector<QRect> rects = output::detail::findRectAreas(mask, 70);
    BOOST_REQUIRE_EQUAL(rects.size(), size_t(1));
    BOOST_CHECK_EQUAL(rects[0].x(), 12);
    BOOST_CHECK_EQUAL(rects[0].y(), 8);
    BOOST_CHECK_EQUAL(rects[0].width(), 14);
    BOOST_CHECK_EQUAL(rects[0].height(), 28);
  }
}

BOOST_AUTO_TEST_CASE(output_task_creates_cache_subdirs_in_mixed_mode) {
  QTemporaryDir srcDir;
  QTemporaryDir outDir;
  BOOST_REQUIRE(srcDir.isValid());
  BOOST_REQUIRE(outDir.isValid());

  const QImage srcImage = syntheticPage(false, qRgb(0, 0, 0));
  const QString srcPath = srcDir.filePath(QStringLiteral("page.png"));
  BOOST_REQUIRE(srcImage.save(srcPath));

  const PageId pageId(ImageId(srcPath), PageId::SINGLE_PAGE);
  auto settings = std::make_shared<Settings>();
  Params params = settings->getParams(pageId);
  params.setOutputDpi(DPI);
  ColorParams colorParams = params.colorParams();
  colorParams.setColorMode(MIXED);
  params.setColorParams(colorParams);
  settings->setParams(pageId, params);

  const OutputFileNameGenerator outFileNameGen(std::make_shared<FileNameDisambiguator>(), outDir.path(),
                                               Qt::LeftToRight);
  // Precondition: cache/ directory does not exist under outDir yet.
  const QString automaskPath = outFileNameGen.pathsFor(pageId).automask;
  BOOST_REQUIRE(!QFileInfo::exists(automaskPath));

  const FilterData data(srcImage);
  ImageTransformation xform(data.xform());
  xform.postScaleToDpi(DPI);
  const QPolygonF contentRectPhys(xform.transformBack().map(QRectF(QPointF(0, 0), A4_PAGE_SIZE)));

  const output::Options opts{settings, outFileNameGen, TAB_OUTPUT, ProcessingOptions(), nullptr};
  output::process(NullTaskStatus(), data, contentRectPhys, pageId, opts, nullptr, nullptr, false, false);

  BOOST_CHECK(QFileInfo::exists(outFileNameGen.filePathFor(pageId)));
  BOOST_CHECK(QFileInfo::exists(automaskPath));
  BOOST_CHECK(settings->getOutputParams(pageId) != nullptr);
}

BOOST_AUTO_TEST_CASE(fine_grained_output_setters_preserve_concurrent_gui_edits) {
  const PageId pageId(ImageId(QStringLiteral("concurrent.png")), PageId::SINGLE_PAGE);
  Settings settings;

  // Worker starts with AUTO dewarping, needPostDeskew=true, evenOutLetterWidths=false.
  // Meanwhile GUI toggles needPostDeskew=false and evenOutLetterWidths=true.
  Params guiParams = settings.getParams(pageId);
  DewarpingOptions guiDewarp(AUTO);
  guiDewarp.setPostDeskew(false);
  guiDewarp.setEvenOutLetterWidths(true);
  guiParams.setDewarpingOptions(guiDewarp);
  settings.setParams(pageId, guiParams);

  settings.setDewarpingResult(pageId, 1.75, true);
  const DewarpingOptions afterDewarp = settings.getParams(pageId).dewarpingOptions();
  BOOST_CHECK(!afterDewarp.needPostDeskew());
  BOOST_CHECK(afterDewarp.evenOutLetterWidths());
  BOOST_CHECK_CLOSE(afterDewarp.getPostDeskewAngle(), 1.75, 1e-9);
  BOOST_CHECK(afterDewarp.noModelFound());

  // Meanwhile GUI adds a manual picture zone while worker replaces auto zones.
  ZoneSet guiZones = pictureZone();
  guiZones.add(output::detail::createPictureZoneFromPoly(QRectF(10, 10, 20, 20)));
  settings.setPictureZones(pageId, guiZones);

  ZoneSet newAutoZones;
  newAutoZones.add(output::detail::createPictureZoneFromPoly(QRectF(40, 40, 30, 30)));
  const ZoneSet merged = settings.replaceAutoPictureZones(pageId, newAutoZones);
  int count = 0;
  for (const Zone& z : merged) {
    Q_UNUSED(z);
    ++count;
  }
  BOOST_CHECK_EQUAL(count, 2);

  settings.setAutoZonesFound(pageId, true);
  settings.setManualBlackOnWhite(pageId, false);
  BOOST_CHECK(settings.getOutputProcessingParams(pageId).isAutoZonesFound());
  BOOST_CHECK(!settings.applyDetectedBlackOnWhite(pageId, true));
  settings.setAutoZonesFound(pageId, false);
  BOOST_CHECK(settings.getOutputProcessingParams(pageId).isBlackOnWhiteSetManually());
  BOOST_CHECK(!settings.getParams(pageId).isBlackOnWhite());
}

BOOST_AUTO_TEST_CASE(mixed_mode_restores_initial_background_color_for_unnormalized_image) {
  // With BW illumination normalization enabled and color normalization disabled, the intermediate
  // pass overwrites m_outsideBackgroundColor with the normalized background (near white).
  // Rotating the page exposes pixels outside the original image bounds inside a corner picture
  // zone, so completeMixedBinarization() must restore the original dominant background color before
  // calling unnormalizedImage().
  const QRectF cornerZoneRect(-200, -200, 280, 280);
  const QRectF wideContent(-200, -200, WIDTH + 400, HEIGHT + 400);

  const auto makeTintedPage = [](const QRgb bgColor) {
    QImage page(WIDTH, HEIGHT, QImage::Format_RGB32);
    page.fill(bgColor);
    for (int y = TEXT_RECT.top(); y <= TEXT_RECT.bottom(); ++y) {
      if ((y / 6) % 3 != 0) {
        continue;
      }
      for (int x = TEXT_RECT.left(); x <= TEXT_RECT.right(); ++x) {
        if ((x / 5) % 2 == 0) {
          page.setPixel(x, y, qRgb(0, 0, 0));
        }
      }
    }
    for (int y = PICTURE_RECT.top(); y <= PICTURE_RECT.bottom(); ++y) {
      for (int x = PICTURE_RECT.left(); x <= PICTURE_RECT.right(); ++x) {
        const int v = 60 + (x - PICTURE_RECT.left()) * 140 / PICTURE_RECT.width();
        page.setPixel(x, y, qRgb(v, v, v));
      }
    }
    const Dpm dpm(DPI);
    page.setDotsPerMeterX(dpm.horizontal());
    page.setDotsPerMeterY(dpm.vertical());
    return page;
  };

  for (const bool colorSource : {true, false}) {
    const QRgb bgColor = colorSource ? qRgb(170, 140, 110) : qRgb(170, 170, 170);
    const QImage page = makeTintedPage(bgColor);
    for (const bool dewarping : {false, true}) {
      for (const bool normalizeColor : {false, true}) {
        BOOST_TEST_CONTEXT("colorSource=" << colorSource << " dewarping=" << dewarping
                                          << " normalizeColor=" << normalizeColor) {
          // Use a page-local Settings setup with a corner picture zone covering the rotated edge.
          const PageId pageId(ImageId(QStringLiteral("tinted.png")), PageId::SINGLE_PAGE);
          auto settings = std::make_shared<Settings>();
          Params params;
          params.setOutputDpi(DPI);
          ColorParams colorParams;
          colorParams.setColorMode(MIXED);
          BlackWhiteOptions bw = colorParams.blackWhiteOptions();
          bw.setNormalizeIllumination(true);
          colorParams.setBlackWhiteOptions(bw);
          ColorCommonOptions common = colorParams.colorCommonOptions();
          common.setNormalizeIllumination(normalizeColor);
          common.setFillMargins(false);
          common.setFillOffcut(true);
          common.setFillOutsidePageBox(true);
          common.setFillingColor(FILL_BACKGROUND);
          colorParams.setColorCommonOptions(common);
          params.setColorParams(colorParams);
          PictureShapeOptions shapeOptions;
          shapeOptions.setPictureShape(OFF_SHAPE);
          params.setPictureShapeOptions(shapeOptions);
          if (dewarping) {
            params.setDewarpingOptions(DewarpingOptions(MANUAL));
          }
          settings->setParams(pageId, params);

          const FilterData data(page);
          ImageTransformation xform(data.xform());
          xform.setPostRotation(15.0);
          xform.postScaleToDpi(DPI);
          const OutputGenerator generator(xform, QPolygonF(wideContent));

          PropertySet props;
          props.locateOrCreate<PictureLayerProperty>()->setLayer(PictureLayerProperty::ZONEPAINTER2);
          ZoneSet pictureZones;
          pictureZones.add(Zone(SerializableSpline(QPolygonF(cornerZoneRect)), props));

          dewarping::DistortionModel model;
          if (dewarping) {
            model = undistortedModel(QRectF(0, 0, WIDTH, HEIGHT));
          }

          const OutputImage output
              = generator.process(NullTaskStatus(), data, pictureZones, ZoneSet(), model, DepthPerception(), nullptr,
                                  nullptr, nullptr, pageForRendering(settings, pageId, true));
          BOOST_REQUIRE(!output.isNull());
          const QImage img = output.toImage().convertToFormat(QImage::Format_RGB32);

          // The top-left corner of the rotated output is outside the original image bounds.
          const QRgb corner = img.pixel(10, 10);
          if (!normalizeColor) {
            // Must keep the original tinted background (around 170/140/110 or 170), not the
            // near-white intermediate normalized background (~250+).
            BOOST_CHECK_LE(qRed(corner), qRed(bgColor) + 15);
            BOOST_CHECK_GE(qRed(corner), qRed(bgColor) - 15);
            BOOST_CHECK_LE(qGreen(corner), qGreen(bgColor) + 15);
            BOOST_CHECK_GE(qGreen(corner), qGreen(bgColor) - 15);
            BOOST_CHECK_LE(qBlue(corner), qBlue(bgColor) + 15);
            BOOST_CHECK_GE(qBlue(corner), qBlue(bgColor) - 15);
          } else {
            // With color normalization enabled, the corner uses the normalized background.
            BOOST_CHECK_GE(qGray(corner), 220);
          }
        }
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(detect_pictures_and_mixed_output_match_across_threads) {
  const QImage page = makePictureAndTextPage(600, 800);
  const imageproc::GrayImage gray300(page);

  for (const bool higherSens : {false, true}) {
    RecordingDebugImages dbg1;
    RecordingDebugImages dbg4;
    imageproc::GrayImage out1;
    imageproc::GrayImage out4;
    {
      const ScopedThreadLimit limit1(1);
      out1 = detectPictures(gray300, higherSens, NullTaskStatus(), &dbg1);
    }
    {
      const ScopedThreadLimit limit4(4);
      out4 = detectPictures(gray300, higherSens, NullTaskStatus(), &dbg4);
    }

    int picturePixels = 0;
    for (int y = 0; y < out1.height(); ++y) {
      const uint8_t* const line = out1.data() + static_cast<ptrdiff_t>(y) * out1.stride();
      for (int x = 0; x < out1.width(); ++x) {
        if (line[x] >= 48) {
          ++picturePixels;
        }
      }
    }
    BOOST_CHECK_GT(picturePixels, 10000);

    const size_t expectedDebugCount = higherSens ? 9u : 8u;
    BOOST_REQUIRE_EQUAL(dbg1.images.size(), expectedDebugCount);
    BOOST_REQUIRE_EQUAL(dbg4.images.size(), expectedDebugCount);
    for (size_t i = 0; i < dbg1.images.size(); ++i) {
      BOOST_CHECK_EQUAL(dbg1.images[i].first.toStdString(), dbg4.images[i].first.toStdString());
      requireActivePixelsEqual(dbg1.images[i].second, dbg4.images[i].second, dbg1.images[i].first.toUtf8().constData());
    }
    requireActivePixelsEqual(out1.toQImage(), out4.toQImage(), "detectPictures_final");
  }

  for (const PictureShape shape : {FREE_SHAPE, RECTANGULAR_SHAPE}) {
    for (const bool higherSens : {false, true}) {
      imageproc::BinaryImage mask1;
      imageproc::BinaryImage mask4;
      ZoneSet zones1;
      ZoneSet zones4;
      Run run;
      run.mode = MIXED;
      run.page = page;
      run.content = QRectF(0, 0, page.width(), page.height());
      run.pictureShape = shape;
      run.higherSearchSensitivity = higherSens;

      OutputImage out1;
      OutputImage out4;
      {
        const ScopedThreadLimit limit1(1);
        run.autoPictureMask = &mask1;
        run.resultingPictureZones = &zones1;
        out1 = generate(run);
      }
      {
        const ScopedThreadLimit limit4(4);
        run.autoPictureMask = &mask4;
        run.resultingPictureZones = &zones4;
        out4 = generate(run);
      }

      BOOST_REQUIRE(mask1 == mask4);
      requireActivePixelsEqual(out1.toImage(), out4.toImage(), "mixed_output");
      const auto polys1 = zonePolygons(zones1);
      const auto polys4 = zonePolygons(zones4);
      BOOST_REQUIRE_EQUAL(polys1.size(), polys4.size());
      for (size_t i = 0; i < polys1.size(); ++i) {
        BOOST_CHECK(polys1[i] == polys4[i]);
      }
      if (shape == FREE_SHAPE) {
        BOOST_CHECK_GT(mask1.countWhitePixels(), 10000);
      } else {
        BOOST_CHECK(!polys1.empty());
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(no_dewarping_background_color_paths_match_expected_colors) {
  // Exercises every consumer/overwrite path of the normalized outside background color in
  // processWithoutDewarping() on tinted pages whose original and normalized background colors
  // differ strongly (170/140/110 or 170 vs. near-white ~250+).
  const QRectF cornerZoneRect(-200, -200, 280, 280);
  const QRectF wideContent(-200, -200, WIDTH + 400, HEIGHT + 400);

  const auto makePage = [](const QRgb bgColor, const bool colorSource) {
    QImage page(WIDTH, HEIGHT, QImage::Format_RGB32);
    page.fill(bgColor);
    for (int y = TEXT_RECT.top(); y <= TEXT_RECT.bottom(); ++y) {
      if ((y / 6) % 3 != 0) {
        continue;
      }
      for (int x = TEXT_RECT.left(); x <= TEXT_RECT.right(); ++x) {
        if ((x / 5) % 2 == 0) {
          page.setPixel(x, y, qRgb(0, 0, 0));
        }
      }
    }
    for (int y = COLORED_RECT.top(); y <= COLORED_RECT.bottom(); ++y) {
      if ((y / 6) % 3 != 0) {
        continue;
      }
      for (int x = COLORED_RECT.left(); x <= COLORED_RECT.right(); ++x) {
        if ((x / 5) % 2 == 0) {
          page.setPixel(x, y, colorSource ? qRgb(190, 20, 20) : qRgb(50, 50, 50));
        }
      }
    }
    for (int y = PICTURE_RECT.top(); y <= PICTURE_RECT.bottom(); ++y) {
      for (int x = PICTURE_RECT.left(); x <= PICTURE_RECT.right(); ++x) {
        const int v = 60 + (x - PICTURE_RECT.left()) * 140 / PICTURE_RECT.width();
        page.setPixel(x, y, colorSource ? qRgb(v, 255 - v, 128) : qRgb(v, v, v));
      }
    }
    // Isolated speckle inside the page for despeckle coverage.
    for (int y = 320; y < 323; ++y) {
      for (int x = 350; x < 353; ++x) {
        page.setPixel(x, y, qRgb(0, 0, 0));
      }
    }
    const Dpm dpm(DPI);
    page.setDotsPerMeterX(dpm.horizontal());
    page.setDotsPerMeterY(dpm.vertical());
    return page;
  };

  struct BgCase {
    const char* name;
    ColorMode mode;
    bool colorSource;
    bool normBW;
    bool normColor;
    bool blackOnWhite;
    FillingColor fillingColor;
    bool segEnabled;
    bool segPosterize;
    bool segKmeans;
    bool pagePosterize;
    bool splitOutput;
    SplittingMode splittingMode;
    bool originalBackground;
    double despeckleLevel;
  };

  const auto runCase = [&](const BgCase& c, imageproc::BinaryImage* autoMask, imageproc::BinaryImage* speckles) {
    const QRgb rawBg = c.colorSource ? qRgb(170, 140, 110) : qRgb(170, 170, 170);
    QImage page = makePage(rawBg, c.colorSource);
    if (!c.blackOnWhite) {
      // Simulate a real white-on-black scan so that after initFilterData() inverts it,
      // the working page still has the tinted paper background and dark text.
      page.invertPixels();
    }
    const PageId pageId(ImageId(QStringLiteral("bgpath.png")), PageId::SINGLE_PAGE);
    auto settings = std::make_shared<Settings>();
    Params params;
    params.setOutputDpi(DPI);
    params.setDespeckleLevel(c.despeckleLevel);
    params.setBlackOnWhite(c.blackOnWhite);

    ColorParams colorParams;
    colorParams.setColorMode(c.mode);
    BlackWhiteOptions bw = colorParams.blackWhiteOptions();
    bw.setNormalizeIllumination(c.normBW);
    auto& seg = bw.segmenter();
    seg.enabled = c.segEnabled;
    seg.posterize = c.segPosterize;
    seg.kmeans = c.segKmeans;
    seg.kmeansColors = 4;
    seg.kmeansBlackFixed = true;
    colorParams.setBlackWhiteOptions(bw);

    const bool testMarginFill = (c.fillingColor != FILL_BACKGROUND)
                                || (c.mode == MIXED && c.normBW && c.normColor && !c.originalBackground
                                    && !(c.splitOutput && c.splittingMode == COLOR_FOREGROUND));

    ColorCommonOptions common = colorParams.colorCommonOptions();
    common.setNormalizeIllumination(c.normColor);
    common.setFillingColor(c.fillingColor);
    common.setFillMargins(testMarginFill);
    common.setFillOffcut(true);
    common.setFillOutsidePageBox(true);
    ColorCommonOptions::PosterizationOptions post = common.getPosterizationOptions();
    post.setEnabled(c.pagePosterize);
    post.setLevel(4);
    post.setNormalizationEnabled(true);
    post.setForceBlackAndWhite(false);
    common.setPosterizationOptions(post);
    colorParams.setColorCommonOptions(common);
    params.setColorParams(colorParams);

    SplittingOptions split;
    split.setSplitOutput(c.splitOutput);
    split.setSplittingMode(c.splittingMode);
    split.setOriginalBackgroundEnabled(c.originalBackground);
    params.setSplittingOptions(split);

    PictureShapeOptions shape;
    shape.setPictureShape(OFF_SHAPE);
    params.setPictureShapeOptions(shape);
    settings->setParams(pageId, params);

    const FilterData data(page);
    ImageTransformation xform(data.xform());
    xform.setPostRotation(15.0);
    xform.postScaleToDpi(DPI);
    const QRectF contentBox = testMarginFill ? QRectF(40, 40, WIDTH - 80, HEIGHT - 80) : wideContent;
    const OutputGenerator generator(xform, QPolygonF(contentBox));

    ZoneSet pictureZones;
    if (c.mode == MIXED) {
      PropertySet props;
      props.locateOrCreate<PictureLayerProperty>()->setLayer(PictureLayerProperty::ZONEPAINTER2);
      pictureZones.add(Zone(SerializableSpline(QPolygonF(cornerZoneRect)), props));
    }

    dewarping::DistortionModel model;
    return generator.process(NullTaskStatus(), data, pictureZones, ZoneSet(), model, DepthPerception(), autoMask,
                             speckles, nullptr, pageForRendering(settings, pageId, false));
  };

  const auto checkNearColor = [](const QRgb actual, const QRgb expected, const int tol) {
    BOOST_CHECK_LE(std::abs(qRed(actual) - qRed(expected)), tol);
    BOOST_CHECK_LE(std::abs(qGreen(actual) - qGreen(expected)), tol);
    BOOST_CHECK_LE(std::abs(qBlue(actual) - qBlue(expected)), tol);
  };

  const BgCase cases[] = {
      // BW without color segmentation (exercises A skip + B early release before despeckle)
      {"bw_plain_norm_color", BLACK_AND_WHITE, true, true, false, true, FILL_BACKGROUND, false, false, false, false,
       false, BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"bw_plain_norm_gray", BLACK_AND_WHITE, false, true, false, true, FILL_BACKGROUND, false, false, false, false,
       false, BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"bw_plain_norm_inv", BLACK_AND_WHITE, true, true, false, false, FILL_WHITE, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"bw_plain_nonorm", BLACK_AND_WHITE, true, false, false, true, FILL_BLACK, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      // BW with color segmentation (B must NOT release maybeNormalized early)
      {"bw_seg_norm_color", BLACK_AND_WHITE, true, true, false, true, FILL_BACKGROUND, true, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"bw_seg_norm_gray", BLACK_AND_WHITE, false, true, false, true, FILL_BACKGROUND, true, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      // BW with posterized color segmentation (A MUST keep normalized bg calculation)
      {"bw_seg_post_norm_color", BLACK_AND_WHITE, true, true, false, true, FILL_BACKGROUND, true, true, false, true,
       false, BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"bw_seg_post_norm_gray", BLACK_AND_WHITE, false, true, false, true, FILL_BACKGROUND, true, true, false, true,
       false, BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"bw_seg_post_norm_inv", BLACK_AND_WHITE, true, true, false, false, FILL_BACKGROUND, true, true, false, true,
       false, BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      // BW with K-means (posterize ignored in RenderParams -> A skips, B keeps maybeNormalized)
      {"bw_seg_kmeans_norm_color", BLACK_AND_WHITE, true, true, false, true, FILL_BACKGROUND, true, true, true, true,
       false, BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"bw_seg_kmeans_norm_gray", BLACK_AND_WHITE, false, true, false, true, FILL_BACKGROUND, true, true, true, true,
       false, BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      // Mixed without original background (normColor=false skips A; normColor=true keeps normalized bg)
      {"mixed_normbw_only_color", MIXED, true, true, false, true, FILL_BACKGROUND, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"mixed_normbw_only_gray", MIXED, false, true, false, true, FILL_BACKGROUND, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"mixed_normbw_only_inv", MIXED, true, true, false, false, FILL_BACKGROUND, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"mixed_normboth_bg_color", MIXED, true, true, true, true, FILL_BACKGROUND, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"mixed_normboth_white", MIXED, true, true, true, true, FILL_WHITE, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"mixed_normboth_black", MIXED, true, true, true, true, FILL_BLACK, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"mixed_normboth_seg_post", MIXED, true, true, true, true, FILL_BACKGROUND, true, true, false, true, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      {"mixed_normbw_only_seg_post", MIXED, true, true, false, true, FILL_BACKGROUND, true, true, false, true, false,
       BLACK_AND_WHITE_FOREGROUND, false, 2.0},
      // Mixed with original background (split output)
      {"mixed_origbg_normbw_only", MIXED, true, true, false, true, FILL_BACKGROUND, false, false, false, false, true,
       BLACK_AND_WHITE_FOREGROUND, true, 2.0},
      {"mixed_origbg_normboth_bg", MIXED, true, true, true, true, FILL_BACKGROUND, false, false, false, false, true,
       BLACK_AND_WHITE_FOREGROUND, true, 2.0},
      {"mixed_origbg_normboth_bg_gray", MIXED, false, true, true, true, FILL_BACKGROUND, false, false, false, false,
       true, BLACK_AND_WHITE_FOREGROUND, true, 2.0},
      {"mixed_origbg_normboth_white", MIXED, true, true, true, true, FILL_WHITE, false, false, false, false, true,
       BLACK_AND_WHITE_FOREGROUND, true, 2.0},
      {"mixed_origbg_normboth_black", MIXED, true, true, true, true, FILL_BLACK, false, false, false, false, true,
       BLACK_AND_WHITE_FOREGROUND, true, 2.0},
      {"mixed_origbg_normboth_inv", MIXED, true, true, true, false, FILL_BACKGROUND, false, false, false, false, true,
       BLACK_AND_WHITE_FOREGROUND, true, 2.0},
      // Mixed COLOR_FOREGROUND split output (!needBinarization())
      // RenderParams enables normalizeIlluminationColor in MIXED mode only when normBW is also true.
      {"mixed_colorfg_norm_bg", MIXED, true, true, true, true, FILL_BACKGROUND, false, false, false, false, true,
       COLOR_FOREGROUND, false, 0.0},
      {"mixed_colorfg_nonorm_bg", MIXED, true, false, false, true, FILL_BACKGROUND, false, false, false, false, true,
       COLOR_FOREGROUND, false, 0.0},
      {"mixed_colorfg_norm_white", MIXED, true, true, true, true, FILL_WHITE, false, false, false, false, true,
       COLOR_FOREGROUND, false, 0.0},
      // Color mode (COLOR_GRAYSCALE)
      {"color_norm_bg_color", COLOR_GRAYSCALE, true, false, true, true, FILL_BACKGROUND, false, false, false, false,
       false, BLACK_AND_WHITE_FOREGROUND, false, 0.0},
      {"color_norm_bg_gray", COLOR_GRAYSCALE, false, false, true, true, FILL_BACKGROUND, false, false, false, false,
       false, BLACK_AND_WHITE_FOREGROUND, false, 0.0},
      {"color_nonorm_bg_color", COLOR_GRAYSCALE, true, false, false, true, FILL_BACKGROUND, false, false, false, false,
       false, BLACK_AND_WHITE_FOREGROUND, false, 0.0},
      {"color_norm_white", COLOR_GRAYSCALE, true, false, true, true, FILL_WHITE, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 0.0},
      {"color_norm_black", COLOR_GRAYSCALE, true, false, true, true, FILL_BLACK, false, false, false, false, false,
       BLACK_AND_WHITE_FOREGROUND, false, 0.0},
      {"color_norm_inv_bg", COLOR_GRAYSCALE, true, false, true, false, FILL_BACKGROUND, false, false, false, false,
       false, BLACK_AND_WHITE_FOREGROUND, false, 0.0},
      {"color_norm_post_bg", COLOR_GRAYSCALE, true, false, true, true, FILL_BACKGROUND, false, false, false, true,
       false, BLACK_AND_WHITE_FOREGROUND, false, 0.0},
  };

  for (const BgCase& c : cases) {
    BOOST_TEST_CONTEXT(c.name) {
      imageproc::BinaryImage autoMask;
      imageproc::BinaryImage speckles;
      const OutputImage out
          = runCase(c, c.mode == MIXED ? &autoMask : nullptr, c.despeckleLevel > 0.0 ? &speckles : nullptr);
      BOOST_REQUIRE(!out.isNull());
      const QImage img = out.toImage().convertToFormat(QImage::Format_RGB32);
      const QRgb origBg = c.colorSource ? qRgb(170, 140, 110) : qRgb(170, 170, 170);
      const QRgb corner = img.pixel(10, 10);

      if (c.mode == BLACK_AND_WHITE) {
        BOOST_CHECK_EQUAL(qGray(corner), c.blackOnWhite ? 255 : 0);
        if (c.despeckleLevel > 0.0) {
          BOOST_CHECK(!speckles.isNull());
        }
      } else if (c.mode == COLOR_GRAYSCALE) {
        if (c.fillingColor == FILL_WHITE) {
          BOOST_CHECK_EQUAL(qGray(corner), 255);
        } else if (c.fillingColor == FILL_BLACK) {
          BOOST_CHECK_EQUAL(qGray(corner), 0);
        } else if (c.normColor) {
          if (c.blackOnWhite) {
            BOOST_CHECK_GE(qGray(corner), 220);
          } else {
            BOOST_CHECK_LE(qGray(corner), 35);
          }
        } else {
          checkNearColor(corner, origBg, 15);
        }
      } else {
        // MIXED
        BOOST_CHECK(!autoMask.isNull());
        if (c.splitOutput) {
          BOOST_REQUIRE(out.hasSplitLayers());
          BOOST_CHECK(!out.getForegroundImage().isNull());
          BOOST_CHECK(!out.getBackgroundImage().isNull());
        }
        const bool needBinarization = !(c.splitOutput && c.splittingMode == COLOR_FOREGROUND);
        if (c.fillingColor == FILL_WHITE) {
          BOOST_CHECK_EQUAL(qGray(corner), 255);
        } else if (c.fillingColor == FILL_BLACK) {
          BOOST_CHECK_EQUAL(qGray(corner), 0);
        } else if (!needBinarization) {
          if (c.normColor) {
            BOOST_CHECK_GE(qGray(corner), 220);
          } else {
            checkNearColor(corner, origBg, 15);
          }
        } else if (!c.normColor) {
          // Restored original background color from m_initialOutsideBackgroundColor (05m).
          const QRgb expected
              = c.blackOnWhite ? origBg : qRgb(255 - qRed(origBg), 255 - qGreen(origBg), 255 - qBlue(origBg));
          checkNearColor(corner, expected, 15);
        } else if (c.originalBackground) {
          if (c.blackOnWhite) {
            BOOST_CHECK_GE(qGray(corner), 220);
          } else {
            BOOST_CHECK_LE(qGray(corner), 35);
          }
        } else {
          // Without original background, decideOutsideBackgroundColor() forces white (inverted back if !bow).
          BOOST_CHECK_EQUAL(qGray(corner), c.blackOnWhite ? 255 : 0);
        }
      }
    }
  }

  // K-means must override seg.posterize in BW mode (producing identical output to posterize=false).
  {
    const BgCase withPost = {"km_post",
                             BLACK_AND_WHITE,
                             true,
                             true,
                             false,
                             true,
                             FILL_BACKGROUND,
                             true,
                             true,
                             true,
                             true,
                             false,
                             BLACK_AND_WHITE_FOREGROUND,
                             false,
                             2.0};
    const BgCase withoutPost = {"km_nopost",
                                BLACK_AND_WHITE,
                                true,
                                true,
                                false,
                                true,
                                FILL_BACKGROUND,
                                true,
                                false,
                                true,
                                true,
                                false,
                                BLACK_AND_WHITE_FOREGROUND,
                                false,
                                2.0};
    const QImage a = runCase(withPost, nullptr, nullptr).toImage();
    const QImage b = runCase(withoutPost, nullptr, nullptr).toImage();
    requireActivePixelsEqual(a, b, "bw_seg_kmeans_overrides_posterize");
  }
  // Posterized BW color segmentation must actually depend on the normalized background color:
  // with normBW=true (near-white bg) the posterized output differs from normBW=false (dark tinted bg).
  {
    const BgCase normCase = {"post_norm",
                             BLACK_AND_WHITE,
                             true,
                             true,
                             false,
                             true,
                             FILL_BACKGROUND,
                             true,
                             true,
                             false,
                             true,
                             false,
                             BLACK_AND_WHITE_FOREGROUND,
                             false,
                             0.0};
    const BgCase noNormCase = {"post_nonorm",
                               BLACK_AND_WHITE,
                               true,
                               false,
                               false,
                               true,
                               FILL_BACKGROUND,
                               true,
                               true,
                               false,
                               true,
                               false,
                               BLACK_AND_WHITE_FOREGROUND,
                               false,
                               0.0};
    const QImage normImg = runCase(normCase, nullptr, nullptr).toImage();
    const QImage noNormImg = runCase(noNormCase, nullptr, nullptr).toImage();
    BOOST_CHECK(normImg != noNormImg);
  }
}

BOOST_AUTO_TEST_CASE(morphological_smoothing_matches_across_threads_and_disables_cleanly) {
  const auto findDebugImage = [](const RecordingDebugImages& dbg, const char* const name) -> const QImage* {
    for (const auto& entry : dbg.images) {
      if (entry.first == QLatin1String(name)) {
        return &entry.second;
      }
    }
    return nullptr;
  };

  for (const ColorMode mode : {BLACK_AND_WHITE, MIXED}) {
    const QImage page = makePictureAndTextPage(600, 800);
    RecordingDebugImages dbg1;
    RecordingDebugImages dbg4;
    RecordingDebugImages dbgOff;
    imageproc::BinaryImage mask1;
    imageproc::BinaryImage mask4;
    imageproc::BinaryImage maskOff;

    Run run;
    run.mode = mode;
    run.page = page;
    run.content = QRectF(0, 0, page.width(), page.height());
    run.pictureShape = (mode == MIXED) ? FREE_SHAPE : OFF_SHAPE;
    run.morphologicalSmoothing = true;

    OutputImage out1;
    OutputImage out4;
    OutputImage outOff;
    {
      const ScopedThreadLimit limit1(1);
      run.autoPictureMask = (mode == MIXED) ? &mask1 : nullptr;
      run.dbg = &dbg1;
      out1 = generate(run);
    }
    {
      const ScopedThreadLimit limit4(4);
      run.autoPictureMask = (mode == MIXED) ? &mask4 : nullptr;
      run.dbg = &dbg4;
      out4 = generate(run);
    }
    {
      const ScopedThreadLimit limit4(4);
      run.morphologicalSmoothing = false;
      run.autoPictureMask = (mode == MIXED) ? &maskOff : nullptr;
      run.dbg = &dbgOff;
      outOff = generate(run);
    }

    const QImage* const smoothed1 = findDebugImage(dbg1, "edges_smoothed");
    const QImage* const smoothed4 = findDebugImage(dbg4, "edges_smoothed");
    const QImage* const raw1 = findDebugImage(dbg1, "binarized_and_cropped");
    BOOST_REQUIRE(smoothed1 != nullptr);
    BOOST_REQUIRE(smoothed4 != nullptr);
    BOOST_REQUIRE(raw1 != nullptr);
    BOOST_CHECK(findDebugImage(dbgOff, "edges_smoothed") == nullptr);

    requireActivePixelsEqual(*smoothed1, *smoothed4, "edges_smoothed_1_vs_4");
    requireActivePixelsEqual(out1.toImage(), out4.toImage(), "output_1_vs_4");
    BOOST_CHECK(*smoothed1 != *raw1);
    if (mode == MIXED) {
      BOOST_REQUIRE(mask1 == mask4);
      BOOST_CHECK_GT(mask1.countWhitePixels(), 10000);
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
