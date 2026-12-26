// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// The rules of the Output step, checked on a small synthetic page: a "text" half with black
// strokes and a "picture" half with a gradient. The tests check properties of the result, not
// bytes, so they hold on every platform.

#include <BinaryImage.h>
#include <Constants.h>
#include <DebugImages.h>
#include <DefaultParams.h>
#include <DistortionModel.h>
#include <Dpi.h>
#include <Dpm.h>
#include <FileNameDisambiguator.h>
#include <FilterData.h>
#include <GrayImage.h>
#include <ImageSizeLimit.h>
#include <ImageTransformation.h>
#include <NullTaskStatus.h>
#include <OutputFileNameGenerator.h>
#include <PageId.h>
#include <PictureDetection.h>
#include <PropertySet.h>
#include <ThreadBudget.h>
#include <filters/output/BlackWhiteOptions.h>
#include <filters/output/ColorCommonOptions.h>
#include <filters/output/ColorParams.h>
#include <filters/output/DepthPerception.h>
#include <filters/output/DewarpingOptions.h>
#include <filters/output/FillColorProperty.h>
#include <filters/output/OutputGenerator.h>
#include <filters/output/OutputImage.h>
#include <filters/output/OutputImageOps.h>
#include <filters/output/OutputParams.h>
#include <filters/output/OutputRectFinder.h>
#include <filters/output/OutputRenderPlan.h>
#include <filters/output/OutputZoneOps.h>
#include <filters/output/Params.h>
#include <filters/output/PictureLayerProperty.h>
#include <filters/output/PictureShapeOptions.h>
#include <filters/output/Settings.h>
#include <filters/output/SplittingOptions.h>
#include <filters/output/Task.h>
#include <zones/SerializableSpline.h>
#include <zones/Zone.h>
#include <zones/ZoneSet.h>

#include <QDir>
#include <QDomDocument>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QPolygonF>
#include <QTemporaryDir>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Tests {
using namespace output;

namespace {
const int WIDTH = 400;
const int HEIGHT = 360;
const Dpi DPI(300, 300);
// The picture half, in source image coordinates, with some distance to the text half.
const QRect PICTURE_RECT(220, 20, 160, 260);
// Inside the text half, where only black strokes on white are.
const QRect TEXT_RECT(20, 20, 160, 260);
// Strokes in the stroke color of a run, below the text half.
const QRect COLORED_RECT(20, 300, 160, 40);

// Black strokes on the left half, a gradient on the right half; light gray elsewhere.
QImage syntheticPage(const bool colored, const QRgb strokeColor) {
  QImage image(WIDTH, HEIGHT, QImage::Format_RGB32);
  image.fill(qRgb(250, 250, 250));
  for (int y = TEXT_RECT.top(); y <= TEXT_RECT.bottom(); ++y) {
    if ((y / 6) % 3 != 0) {
      continue;  // Lines of strokes with white between them.
    }
    for (int x = TEXT_RECT.left(); x <= TEXT_RECT.right(); ++x) {
      if ((x / 5) % 2 == 0) {
        image.setPixel(x, y, qRgb(0, 0, 0));
      }
    }
  }
  for (int y = PICTURE_RECT.top(); y <= PICTURE_RECT.bottom(); ++y) {
    for (int x = PICTURE_RECT.left(); x <= PICTURE_RECT.right(); ++x) {
      const int v = 60 + (x - PICTURE_RECT.left()) * 140 / PICTURE_RECT.width();
      image.setPixel(x, y, colored ? qRgb(v, 255 - v, 128) : qRgb(v, v, v));
    }
  }
  for (int y = COLORED_RECT.top(); y <= COLORED_RECT.bottom(); ++y) {
    for (int x = COLORED_RECT.left(); x <= COLORED_RECT.right(); ++x) {
      if (((y / 6) % 3 == 0) && ((x / 5) % 2 == 0)) {
        image.setPixel(x, y, strokeColor);
      }
    }
  }
  const Dpm dpm(DPI);
  image.setDotsPerMeterX(dpm.horizontal());
  image.setDotsPerMeterY(dpm.vertical());
  return image;
}

ZoneSet pictureZone() {
  PropertySet props;
  props.locateOrCreate<PictureLayerProperty>()->setLayer(PictureLayerProperty::ZONEPAINTER2);
  ZoneSet zones;
  zones.add(Zone(SerializableSpline(QPolygonF(QRectF(PICTURE_RECT))), props));
  return zones;
}

ZoneSet fillZone(const QRect& rect, const QRgb color) {
  PropertySet props;
  props.locateOrCreate<FillColorProperty>()->setColor(color);
  ZoneSet zones;
  zones.add(Zone(SerializableSpline(QPolygonF(QRectF(rect))), props));
  return zones;
}

dewarping::DistortionModel undistortedModel(const QRectF& content) {
  dewarping::DistortionModel model;
  model.setTopCurve(dewarping::Curve(std::vector<QPointF>{content.topLeft(), content.topRight()}));
  model.setBottomCurve(dewarping::Curve(std::vector<QPointF>{content.bottomLeft(), content.bottomRight()}));
  BOOST_REQUIRE(model.isValid());
  return model;
}

struct Run {
  ColorMode mode = BLACK_AND_WHITE;
  PhotoAdjustments adjustments;
  bool withPictureZone = false;
  bool colored = false;
  QRgb strokeColor = qRgb(0, 0, 0);
  double coloredDimming = 0.0;
  int lowerBound = 1;
  int upperBound = 254;
  // Color segmentation with K-means, the number of colors; 0 is off.
  int kmeansColors = 0;
  double postScaleFactor = 1.0;
  QRectF content = QRectF(0, 0, WIDTH, HEIGHT);
  // A manual distortion model that is valid, but less than half a pixel wide, so that
  // its model domain is empty.
  bool thinManualDewarping = false;
  // A valid model to use instead: no deformation, but the dewarping path is taken.
  std::optional<dewarping::DistortionModel> manualModel;
  bool trapezoidDewarping = false;
  bool blankPage = false;
  // Replaces the synthetic page, if set.
  QImage page;
  std::optional<DewarpingMode> dewarpingMode;
  bool evenOutLetterWidths = false;
  bool fillMargins = true;
  double postRotation = 0.0;
  // Gets the distortion model after the processing, if set.
  dewarping::DistortionModel* resultingModel = nullptr;
  // Gets whether the dewarping found no model, if set.
  bool* noModelFound = nullptr;
  BinarizationMethod binarization = T_OTSU;
  // Values as read from a project file (attribute values); empty keeps the defaults of the test.
  QString windowSizeAttribute;
  QString outputDpiAttribute;
  // Gets the size the generator announces for the output, if set.
  QSize* announcedSize = nullptr;
  // Fill zones in original image coordinates. Empty by default, like a project without zones.
  ZoneSet fillZones;
  // Split output, despeckling and rectangular picture detection, as in a project file.
  bool splitOutput = false;
  double despeckleLevel = 0.0;
  PictureShape pictureShape = OFF_SHAPE;
  bool higherSearchSensitivity = false;
  // Only set when a test asks, so BlackWhiteOptions and ColorCommonOptions keep their own defaults.
  std::optional<bool> normalizeIlluminationBW;
  std::optional<bool> normalizeIlluminationColor;
  std::optional<bool> morphologicalSmoothing;
  std::optional<FillingColor> fillingColor;
  bool blackOnWhite = true;
  bool takeOverBlackOnWhite = true;
  // Receives the images the generator writes as a side effect, if set.
  imageproc::BinaryImage* autoPictureMask = nullptr;
  imageproc::BinaryImage* specklesImage = nullptr;
  DebugImages* dbg = nullptr;
  ZoneSet* resultingPictureZones = nullptr;
  std::shared_ptr<Settings>* settingsOut = nullptr;
};

OutputImage generate(const Run& run) {
  const PageId pageId(ImageId(QStringLiteral("page.png")), PageId::SINGLE_PAGE);
  auto settings = std::make_shared<Settings>();
  Dpi outputDpi = DPI;
  if (!run.outputDpiAttribute.isEmpty()) {
    QDomDocument doc;
    QDomElement el = doc.createElement(QStringLiteral("dpi"));
    el.setAttribute(QStringLiteral("horizontal"), run.outputDpiAttribute);
    el.setAttribute(QStringLiteral("vertical"), run.outputDpiAttribute);
    outputDpi = Params::outputDpiFromXml(el);
  }
  Params params;
  params.setOutputDpi(outputDpi);
  ColorParams colorParams;
  colorParams.setColorMode(run.mode);
  colorParams.setPhotoAdjustments(run.adjustments);
  BlackWhiteOptions blackWhiteOptions = colorParams.blackWhiteOptions();
  blackWhiteOptions.setColoredDimming(run.coloredDimming);
  blackWhiteOptions.setBinarizationMethod(run.binarization);
  blackWhiteOptions.setLowerBound(run.lowerBound);
  blackWhiteOptions.setUpperBound(run.upperBound);
  if (run.normalizeIlluminationBW) {
    blackWhiteOptions.setNormalizeIllumination(*run.normalizeIlluminationBW);
  }
  if (run.morphologicalSmoothing) {
    blackWhiteOptions.setMorphologicalSmoothingEnabled(*run.morphologicalSmoothing);
  }
  if (run.kmeansColors > 0) {
    auto& segmenterOptions = blackWhiteOptions.segmenter();
    segmenterOptions.enabled = true;
    segmenterOptions.kmeans = true;
    segmenterOptions.kmeansColors = run.kmeansColors;
  }
  if (!run.windowSizeAttribute.isEmpty()) {
    QDomDocument doc;
    QDomElement el = blackWhiteOptions.toXml(doc, QStringLiteral("black-white-options"));
    QDomElement methodEl = el.firstChildElement(QStringLiteral("method"));
    methodEl.setAttribute(QStringLiteral("window"), run.windowSizeAttribute);
    blackWhiteOptions = BlackWhiteOptions(el);
  }
  colorParams.setBlackWhiteOptions(blackWhiteOptions);
  params.setColorParams(colorParams);
  // By default only a manual zone counts as a picture, so the results don't depend on picture
  // detection. Individual tests opt into the automatic shapes.
  PictureShapeOptions shapeOptions;
  shapeOptions.setPictureShape(run.pictureShape);
  shapeOptions.setHigherSearchSensitivity(run.higherSearchSensitivity);
  params.setPictureShapeOptions(shapeOptions);
  SplittingOptions splittingOptions;
  splittingOptions.setSplitOutput(run.splitOutput);
  params.setSplittingOptions(splittingOptions);
  params.setDespeckleLevel(run.despeckleLevel);
  params.setBlackOnWhite(run.blackOnWhite);
  if (run.thinManualDewarping || run.manualModel) {
    params.setDewarpingOptions(DewarpingOptions(MANUAL));
  }
  if (run.trapezoidDewarping) {
    params.setDewarpingOptions(DewarpingOptions(TRAPEZOID));
  }
  if (run.dewarpingMode) {
    DewarpingOptions dewarpingOptions(*run.dewarpingMode);
    dewarpingOptions.setEvenOutLetterWidths(run.evenOutLetterWidths);
    params.setDewarpingOptions(dewarpingOptions);
  }
  ColorCommonOptions colorCommonOptions = params.colorParams().colorCommonOptions();
  colorCommonOptions.setFillMargins(run.fillMargins);
  if (run.normalizeIlluminationColor) {
    colorCommonOptions.setNormalizeIllumination(*run.normalizeIlluminationColor);
  }
  if (run.fillingColor) {
    colorCommonOptions.setFillingColor(*run.fillingColor);
  }
  ColorParams colorParamsWithMargins = params.colorParams();
  colorParamsWithMargins.setColorCommonOptions(colorCommonOptions);
  params.setColorParams(colorParamsWithMargins);
  settings->setParams(pageId, params);

  QImage page = run.page.isNull() ? syntheticPage(run.colored, run.strokeColor) : run.page;
  if (run.blankPage) {
    page.fill(Qt::white);
  }
  const FilterData data(page);
  ImageTransformation xform(data.xform());
  xform.setPostRotation(run.postRotation);
  xform.postScaleToDpi(outputDpi);
  if (run.postScaleFactor != 1.0) {
    xform.setPostScaleFactor(run.postScaleFactor);
  }
  const OutputGenerator generator(xform, QPolygonF(run.content));
  if (run.announcedSize) {
    *run.announcedSize = generator.outputImageSize();
  }

  ZoneSet pictureZones = run.withPictureZone ? pictureZone() : ZoneSet();
  dewarping::DistortionModel distortionModel;
  if (run.manualModel) {
    distortionModel = *run.manualModel;
  } else if (run.thinManualDewarping) {
    distortionModel.setTopCurve(dewarping::Curve(std::vector<QPointF>{QPointF(100, 100), QPointF(100.3, 100)}));
    distortionModel.setBottomCurve(dewarping::Curve(std::vector<QPointF>{QPointF(100, 200), QPointF(100.3, 200)}));
    BOOST_REQUIRE(distortionModel.isValid());
  }
  OutputImage output = generator.process(NullTaskStatus(), data, pictureZones, run.fillZones, distortionModel,
                                         DepthPerception(), run.autoPictureMask, run.specklesImage, run.dbg,
                                         pageForRendering(settings, pageId, run.takeOverBlackOnWhite));
  if (run.noModelFound) {
    *run.noModelFound = settings->getParams(pageId).dewarpingOptions().noModelFound();
  }
  if (run.resultingModel) {
    *run.resultingModel = distortionModel;
  }
  if (run.resultingPictureZones) {
    *run.resultingPictureZones = pictureZones;
  }
  if (run.settingsOut) {
    *run.settingsOut = settings;
  }
  return output;
}

QImage process(const Run& run) {
  const OutputImage output = generate(run);
  BOOST_REQUIRE(!output.isNull());
  return output.toImage().convertToFormat(QImage::Format_RGB32);
}

std::set<int> grayLevels(const QImage& image, const QRect& rect) {
  std::set<int> levels;
  for (int y = rect.top(); y <= rect.bottom(); ++y) {
    for (int x = rect.left(); x <= rect.right(); ++x) {
      levels.insert(qGray(image.pixel(x, y)));
    }
  }
  return levels;
}

double meanGray(const QImage& image, const QRect& rect) {
  double sum = 0;
  for (int y = rect.top(); y <= rect.bottom(); ++y) {
    for (int x = rect.left(); x <= rect.right(); ++x) {
      sum += qGray(image.pixel(x, y));
    }
  }
  return sum / (rect.width() * rect.height());
}

bool samePixels(const QImage& a, const QImage& b, const QRect& rect) {
  for (int y = rect.top(); y <= rect.bottom(); ++y) {
    for (int x = rect.left(); x <= rect.right(); ++x) {
      if (a.pixel(x, y) != b.pixel(x, y)) {
        return false;
      }
    }
  }
  return true;
}

// The inner part of a rect, away from the edges where filters blend neighbors.
QRect inner(const QRect& rect) {
  return rect.adjusted(8, 8, -8, -8);
}

PhotoAdjustments brighter() {
  PhotoAdjustments adjustments;
  adjustments.setExposure(1.0);
  return adjustments;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(OutputGeneratorTestSuite)

BOOST_AUTO_TEST_CASE(shared_output_defaults_preserve_both_xml_formats) {
  QDomDocument doc;
  OutputOptions profile;
  const Params fresh;
  BOOST_CHECK(profile.dpi == fresh.outputDpi());
  BOOST_CHECK_EQUAL(fresh.despeckleLevel(), 1.0);
  profile.dpi = Dpi(450, 600);
  profile.despeckleLevel = 2.5;
  ColorParams colors;
  colors.setColorMode(MIXED);
  profile.colorParams = colors;
  Params page(profile);
  page.setBlackOnWhite(false);
  QDomElement profileXml = doc.createElement("profile");
  profile.writeXml(doc, profileXml, OutputOptions::Format::Profile);
  auto pageXml = page.toXml(doc, "params");
  BOOST_CHECK(!profileXml.firstChildElement("colorParams").isNull());
  BOOST_CHECK(!pageXml.firstChildElement("color-params").isNull());
  BOOST_CHECK(!profileXml.hasAttribute("blackOnWhite"));
  const Params restored(pageXml);
  BOOST_CHECK(!restored.isBlackOnWhite());
  BOOST_CHECK(restored.outputDpi() == Dpi(450, 600));
  BOOST_CHECK(restored.colorParams().colorMode() == MIXED);
  BOOST_CHECK_EQUAL(restored.despeckleLevel(), 2.5);
  pageXml.setAttribute("despeckleLevel", "aggressive");
  profileXml.setAttribute("despeckleLevel", "aggressive");
  BOOST_CHECK_EQUAL(Params(pageXml).despeckleLevel(), 3.0);
  BOOST_CHECK_EQUAL(OutputOptions::fromXml(profileXml, OutputOptions::Format::Profile).despeckleLevel, 1.0);
}

BOOST_AUTO_TEST_CASE(output_has_the_size_of_the_page) {
  const QImage output = process(Run());
  BOOST_CHECK_EQUAL(output.width(), WIDTH);
  BOOST_CHECK_EQUAL(output.height(), HEIGHT);
}

BOOST_AUTO_TEST_CASE(empty_dewarping_model_domain_gives_the_page_size) {
  // The content is smaller than the scan, so the output differs in size from it.
  Run run;
  run.content = QRectF(40, 30, 300, 250);
  const QSize pageSize = process(run).size();
  run.thinManualDewarping = true;
  for (const ColorMode mode : {BLACK_AND_WHITE, COLOR_GRAYSCALE, MIXED}) {
    run.mode = mode;
    run.withPictureZone = (mode == MIXED);
    const QImage output = process(run);
    BOOST_CHECK_EQUAL(output.width(), pageSize.width());
    BOOST_CHECK_EQUAL(output.height(), pageSize.height());
  }
}

BOOST_AUTO_TEST_CASE(black_and_white_output_is_only_black_and_white) {
  const QImage output = process(Run());
  const std::set<int> levels = grayLevels(output, output.rect());
  BOOST_CHECK(levels == (std::set<int>{0, 255}));
}

BOOST_AUTO_TEST_CASE(color_output_keeps_the_tones_of_pictures) {
  Run run;
  run.mode = COLOR_GRAYSCALE;
  const QImage output = process(run);
  BOOST_CHECK_GT(grayLevels(output, inner(PICTURE_RECT)).size(), 50u);
}

BOOST_AUTO_TEST_CASE(mixed_output_has_black_and_white_text_and_toned_pictures) {
  Run run;
  run.mode = MIXED;
  run.withPictureZone = true;
  const QImage output = process(run);
  const std::set<int> textLevels = grayLevels(output, inner(TEXT_RECT));
  BOOST_CHECK(textLevels == (std::set<int>{0, 255}));
  const std::set<int> pictureLevels = grayLevels(output, inner(PICTURE_RECT));
  BOOST_CHECK_GT(pictureLevels.size(), 50u);
  // Pure black and white are reserved for text, so pictures don't contain them.
  BOOST_CHECK_EQUAL(pictureLevels.count(0), 0u);
  BOOST_CHECK_EQUAL(pictureLevels.count(255), 0u);
}

BOOST_AUTO_TEST_CASE(photo_adjustments_change_only_pictures_in_mixed_output) {
  Run run;
  run.mode = MIXED;
  run.withPictureZone = true;
  const QImage plain = process(run);
  run.adjustments = brighter();
  const QImage adjusted = process(run);
  BOOST_CHECK(samePixels(plain, adjusted, inner(TEXT_RECT)));
  BOOST_CHECK_GT(meanGray(adjusted, inner(PICTURE_RECT)), meanGray(plain, inner(PICTURE_RECT)) + 20);
}

BOOST_AUTO_TEST_CASE(photo_adjustments_change_color_output) {
  Run run;
  run.mode = COLOR_GRAYSCALE;
  run.colored = true;
  const QImage plain = process(run);
  run.adjustments = brighter();
  const QImage adjusted = process(run);
  BOOST_CHECK_GT(meanGray(adjusted, inner(PICTURE_RECT)), meanGray(plain, inner(PICTURE_RECT)) + 20);
}

BOOST_AUTO_TEST_CASE(photo_adjustments_dont_change_black_and_white_output) {
  const QImage plain = process(Run());
  Run run;
  run.adjustments = brighter();
  const QImage adjusted = process(run);
  BOOST_CHECK(plain == adjusted);
}

BOOST_AUTO_TEST_CASE(post_scale_factor_scales_the_output) {
  Run run;
  run.postScaleFactor = 1.5;
  const QImage output = process(run);
  BOOST_CHECK_LE(std::abs(output.width() - WIDTH * 3 / 2), 1);
  BOOST_CHECK_LE(std::abs(output.height() - HEIGHT * 3 / 2), 1);
}

// A page that scales to less than half a pixel (e.g. a far too high DPI in the file header) still
// gives an image of at least 1 x 1 pixel, and the generator announces that size.
BOOST_AUTO_TEST_CASE(tiny_output_has_the_announced_size) {
  Run run;
  run.postScaleFactor = 0.001;  // 400 x 300 pixels scale to 0.4 x 0.3.
  QSize announced;
  run.announcedSize = &announced;
  const QImage output = process(run);
  BOOST_CHECK(!announced.isEmpty());
  BOOST_CHECK(output.size() == announced);
}

BOOST_AUTO_TEST_CASE(output_over_the_size_limit_is_refused) {
  // A thin strip, so that the output has few pixels in case it isn't refused.
  Run run;
  run.content = QRectF(0, 0, WIDTH, 2);
  run.postScaleFactor = (ImageSizeLimit::MAX_SIDE + 100.0) / WIDTH;
  try {
    generate(run);
    BOOST_ERROR("No exception for an output over the size limit");
  } catch (const std::runtime_error& e) {
    BOOST_CHECK(QString::fromUtf8(e.what()).contains(QString::number(ImageSizeLimit::MAX_SIDE)));
  }
}

// The options panel keeps the window size between 3 and 9999 pixels; a project file can hold any
// value. Every method that uses a window has to process the page with it.
BOOST_AUTO_TEST_CASE(window_size_out_of_range_in_project_file_is_processed) {
  for (const BinarizationMethod method : {T_SAUVOLA, T_WOLF, T_FOX, T_WINDOW, T_BRADLEY, T_GRAD, T_EDGEPLUS, T_BLURDIV,
                                          T_EDGEDIV, T_GATOS, T_NICK, T_SINGH, T_ROBUST, T_MULTISCALE}) {
    for (const char* windowSize : {"0", "-5", "2000000000"}) {
      BOOST_TEST_CONTEXT("binarization method " << static_cast<int>(method) << ", windowSize " << windowSize) {
        Run run;
        run.binarization = method;
        run.windowSizeAttribute = QString::fromLatin1(windowSize);
        try {
          const QImage output = process(run);
          BOOST_CHECK_EQUAL(output.width(), WIDTH);
          BOOST_CHECK_EQUAL(output.height(), HEIGHT);
        } catch (const std::exception& e) {
          BOOST_ERROR("Exception: " << e.what());
        }
      }
    }
  }
}

// The output resolution of a project file, outside of what the options panel allows: one below
// its minimum gives the default resolution, a huge one makes the output too large.
BOOST_AUTO_TEST_CASE(output_dpi_out_of_range_in_project_file) {
  Run defaultRun;
  defaultRun.outputDpiAttribute = QString::number(Params::DEFAULT_OUTPUT_DPI);
  const QSize defaultSize = process(defaultRun).size();
  for (const char* dpi : {"0", "-300", "1", "abc"}) {
    BOOST_TEST_CONTEXT("dpi " << dpi) {
      Run run;
      run.outputDpiAttribute = QString::fromLatin1(dpi);
      try {
        const QImage output = process(run);
        BOOST_CHECK_EQUAL(output.width(), defaultSize.width());
        BOOST_CHECK_EQUAL(output.height(), defaultSize.height());
      } catch (const std::exception& e) {
        BOOST_ERROR("Exception: " << e.what());
      }
    }
  }
  for (const char* dpi : {"100000", "2000000000"}) {
    BOOST_TEST_CONTEXT("dpi " << dpi) {
      Run run;
      run.outputDpiAttribute = QString::fromLatin1(dpi);
      try {
        generate(run);
        BOOST_ERROR("No exception for an output over the size limit");
      } catch (const std::runtime_error& e) {
        BOOST_CHECK(QString::fromUtf8(e.what()).contains(QString::number(ImageSizeLimit::MAX_SIDE)));
      }
    }
  }
}

// The edges of the fallbacks: the smallest value the options panel allows is kept, one below it
// gives the default. The output resolution of the default parameters is read the same way.
BOOST_AUTO_TEST_CASE(fallbacks_start_just_below_the_smallest_allowed_value) {
  QDomDocument doc;
  auto dpiElement = [&](const char* value) {
    QDomElement el = doc.createElement(QStringLiteral("dpi"));
    el.setAttribute(QStringLiteral("horizontal"), QString::fromLatin1(value));
    el.setAttribute(QStringLiteral("vertical"), QString::fromLatin1(value));
    return el;
  };
  BOOST_REQUIRE_EQUAL(Params::MIN_OUTPUT_DPI, 72);
  BOOST_CHECK(Params::outputDpiFromXml(dpiElement("72")) == Dpi(72, 72));
  BOOST_CHECK(Params::outputDpiFromXml(dpiElement("71"))
              == Dpi(Params::DEFAULT_OUTPUT_DPI, Params::DEFAULT_OUTPUT_DPI));

  for (const char* value : {"71", "0"}) {
    BOOST_TEST_CONTEXT("default parameters, dpi " << value) {
      QDomElement outputEl = doc.createElement(QStringLiteral("output-params"));
      outputEl.appendChild(dpiElement(value));
      const auto outputParams = DefaultParams::OutputParams::fromXml(outputEl, OutputOptions::Format::Profile);
      BOOST_CHECK(outputParams.dpi == Dpi(Params::DEFAULT_OUTPUT_DPI, Params::DEFAULT_OUTPUT_DPI));
    }
  }
  QDomElement outputEl = doc.createElement(QStringLiteral("output-params"));
  outputEl.appendChild(dpiElement("72"));
  BOOST_CHECK(DefaultParams::OutputParams::fromXml(outputEl, OutputOptions::Format::Profile).dpi == Dpi(72, 72));

  BOOST_REQUIRE_EQUAL(BlackWhiteOptions::MIN_WINDOW_SIZE, 3);
  BlackWhiteOptions sauvola;
  sauvola.setBinarizationMethod(T_SAUVOLA);
  QDomElement optionsEl = sauvola.toXml(doc, QStringLiteral("black-white-options"));
  QDomElement methodEl = optionsEl.firstChildElement(QStringLiteral("method"));
  methodEl.setAttribute(QStringLiteral("window"), QStringLiteral("3"));
  BOOST_CHECK_EQUAL(BlackWhiteOptions(optionsEl).values().windowSize, 3);
  methodEl.setAttribute(QStringLiteral("window"), QStringLiteral("2"));
  BOOST_CHECK_EQUAL(BlackWhiteOptions(optionsEl).values().windowSize, BlackWhiteOptions::DEFAULT_WINDOW_SIZE);
}

// In these two tests the content box is the text half only; the picture half lies in the margins.

BOOST_AUTO_TEST_CASE(black_and_white_margins_are_filled_white) {
  Run run;
  run.content = QRectF(TEXT_RECT);
  const QImage output = process(run);
  BOOST_CHECK(grayLevels(output, inner(PICTURE_RECT)) == (std::set<int>{255}));
  BOOST_CHECK_GT(grayLevels(output, inner(TEXT_RECT)).count(0), 0u);
}

BOOST_AUTO_TEST_CASE(color_margins_are_filled_with_the_page_background) {
  Run run;
  run.mode = COLOR_GRAYSCALE;
  run.content = QRectF(TEXT_RECT);
  const QImage output = process(run);
  // One even tone, close to the light gray paper of the synthetic page; the gradient is gone.
  const std::set<int> marginLevels = grayLevels(output, inner(PICTURE_RECT));
  BOOST_REQUIRE_EQUAL(marginLevels.size(), 1u);
  BOOST_CHECK_GE(*marginLevels.begin(), 245);
  BOOST_CHECK_GT(grayLevels(output, inner(TEXT_RECT)).count(0), 0u);
}

// Margin colors for every filling color, polarity and output mode. The picture half lies outside
// the content box, so it shows only the margin color. The scan itself is black on white; with
// blackOnWhite == false the polarity comes from the parameters, not from the scan. Characterized
// as they are today: in black-and-white output the filling color makes no visible difference.
BOOST_AUTO_TEST_CASE(filling_color_decides_the_margins_in_both_paths) {
  struct FillingCase {
    const char* name;
    std::optional<FillingColor> fillingColor;  // Empty keeps the default of ColorCommonOptions.
  };
  const FillingCase cases[] = {{"default", std::nullopt}, {"white", FILL_WHITE}, {"black", FILL_BLACK}};

  for (const ColorMode mode : {BLACK_AND_WHITE, COLOR_GRAYSCALE, MIXED}) {
    for (const bool dewarping : {false, true}) {
      for (const bool blackOnWhite : {true, false}) {
        for (const FillingCase& fillingCase : cases) {
          BOOST_TEST_CONTEXT("mode " << mode << ", dewarping " << dewarping << ", blackOnWhite " << blackOnWhite
                                     << ", filling color " << fillingCase.name) {
            Run run;
            run.mode = mode;
            run.content = QRectF(TEXT_RECT);
            run.takeOverBlackOnWhite = false;
            run.blackOnWhite = blackOnWhite;
            if (dewarping) {
              run.manualModel = undistortedModel(QRectF(0, 0, WIDTH, HEIGHT));
            }
            run.fillingColor = fillingCase.fillingColor;
            run.withPictureZone = (mode == MIXED);
            const QImage output = process(run);
            const std::set<int> textLevels = grayLevels(output, inner(TEXT_RECT));
            BOOST_REQUIRE_GE(textLevels.size(), 2u);
            BOOST_CHECK_LT(*textLevels.begin(), 100);
            BOOST_CHECK_GT(*textLevels.rbegin(), 150);
            const std::set<int> levels = grayLevels(output, inner(PICTURE_RECT));
            BOOST_REQUIRE_EQUAL(levels.size(), 1u);
            const int level = *levels.begin();
            if (mode == BLACK_AND_WHITE) {
              // Binarized margins end up white on black on white and black on white on black,
              // whatever the filling color says.
              BOOST_CHECK_EQUAL(level, blackOnWhite ? 255 : 0);
            } else if (mode == MIXED) {
              // Mixed output also binarizes. The switch maps White and Black to the final polarity;
              // the default starts white and is inverted back with a white-on-black page.
              if (fillingCase.fillingColor && *fillingCase.fillingColor == FILL_WHITE) {
                BOOST_CHECK_EQUAL(level, 255);
              } else if (fillingCase.fillingColor && *fillingCase.fillingColor == FILL_BLACK) {
                BOOST_CHECK_EQUAL(level, 0);
              } else {
                BOOST_CHECK_EQUAL(level, blackOnWhite ? 255 : 0);
              }
            } else if (fillingCase.fillingColor && *fillingCase.fillingColor == FILL_WHITE) {
              BOOST_CHECK_EQUAL(level, 255);
            } else if (fillingCase.fillingColor && *fillingCase.fillingColor == FILL_BLACK) {
              BOOST_CHECK_EQUAL(level, 0);
            } else if (blackOnWhite) {
              BOOST_CHECK_GE(level, 245);  // The paper's own background.
            } else {
              BOOST_CHECK_LE(level, 10);  // That same background, inverted with the page.
            }
          }
        }
      }
    }
  }
}

// Fill zones are painted after binarization and dewarping, over text as well as over pictures.
// Their interior has one color; pixels outside the zones keep the pixels of a run without zones.
BOOST_AUTO_TEST_CASE(fill_zones_cover_text_paper_and_pictures_in_every_mode) {
  const QRect whiteZoneRect(40, 40, 60, 60);     // Over the strokes in the text half.
  const QRect blackZoneRect(250, 290, 60, 40);   // Over the light paper below the picture.
  const QRect pictureZoneRect(240, 60, 60, 60);  // Inside the picture zone of a mixed page.
  const QRect untouchedText(40, 140, 60, 60);
  const QRect untouchedPaper(320, 290, 60, 40);

  for (const ColorMode mode : {BLACK_AND_WHITE, COLOR_GRAYSCALE, MIXED}) {
    for (const bool dewarping : {false, true}) {
      BOOST_TEST_CONTEXT("mode " << mode << ", dewarping " << dewarping) {
        Run run;
        run.mode = mode;
        if (dewarping) {
          run.manualModel = undistortedModel(QRectF(0, 0, WIDTH, HEIGHT));
        }
        run.withPictureZone = (mode == MIXED);
        const QImage withoutZones = process(run);

        run.fillZones = fillZone(whiteZoneRect, qRgb(255, 255, 255));
        const ZoneSet blackZone = fillZone(blackZoneRect, qRgb(0, 0, 0));
        for (const Zone& zone : blackZone) {
          run.fillZones.add(zone);
        }
        if (mode == MIXED) {
          const ZoneSet overPicture = fillZone(pictureZoneRect, qRgb(255, 255, 255));
          for (const Zone& zone : overPicture) {
            run.fillZones.add(zone);
          }
        }
        const QImage withZones = process(run);

        BOOST_CHECK(grayLevels(withZones, inner(whiteZoneRect)) == (std::set<int>{255}));
        BOOST_CHECK(grayLevels(withZones, inner(blackZoneRect)) == (std::set<int>{0}));
        BOOST_CHECK(samePixels(withZones, withoutZones, untouchedText));
        BOOST_CHECK(samePixels(withZones, withoutZones, untouchedPaper));
        if (mode == MIXED) {
          BOOST_CHECK(grayLevels(withZones, inner(pictureZoneRect)) == (std::set<int>{255}));
        }
      }
    }
  }
}

// Light red strokes (gray about 190) come out white, dark red ones (gray about 60) black.
const QRgb LIGHT_RED = qRgb(255, 170, 170);
const QRgb DARK_RED = qRgb(200, 0, 0);

bool hasBlack(const QImage& image, const QRect& rect) {
  return grayLevels(image, rect).count(0) > 0;
}

int blackPixels(const QImage& image, const QRect& rect) {
  int count = 0;
  for (int y = rect.top(); y <= rect.bottom(); ++y) {
    for (int x = rect.left(); x <= rect.right(); ++x) {
      count += (qGray(image.pixel(x, y)) == 0) ? 1 : 0;
    }
  }
  return count;
}

BOOST_AUTO_TEST_CASE(colored_strokes_without_dimming_follow_their_brightness) {
  Run run;
  run.strokeColor = LIGHT_RED;
  BOOST_CHECK(!hasBlack(process(run), inner(COLORED_RECT)));
  run.strokeColor = DARK_RED;
  BOOST_CHECK(hasBlack(process(run), inner(COLORED_RECT)));
}

BOOST_AUTO_TEST_CASE(positive_dimming_makes_colored_text_black) {
  Run run;
  run.strokeColor = LIGHT_RED;
  run.coloredDimming = 2.0;
  BOOST_CHECK(hasBlack(process(run), inner(COLORED_RECT)));
}

BOOST_AUTO_TEST_CASE(negative_dimming_removes_colored_marks) {
  Run run;
  run.strokeColor = DARK_RED;
  run.coloredDimming = -1.0;
  const QImage output = process(run);
  BOOST_CHECK(!hasBlack(output, inner(COLORED_RECT)));
  // Black text isn't colored, so it stays.
  BOOST_CHECK(hasBlack(output, inner(TEXT_RECT)));
}

BOOST_AUTO_TEST_CASE(lower_bound_makes_darker_pixels_black) {
  Run run;
  run.strokeColor = LIGHT_RED;
  run.lowerBound = 200;
  BOOST_CHECK(hasBlack(process(run), inner(COLORED_RECT)));
}

BOOST_AUTO_TEST_CASE(upper_bound_makes_lighter_pixels_white) {
  Run run;
  run.strokeColor = DARK_RED;
  const int before = blackPixels(process(run), inner(COLORED_RECT));
  run.upperBound = 40;
  const QImage output = process(run);
  // Savitzky-Golay smoothing darkens the edges of the strokes a little, so a thin outline stays.
  BOOST_CHECK_LT(blackPixels(output, inner(COLORED_RECT)), before / 3);
  BOOST_CHECK(hasBlack(output, inner(TEXT_RECT)));
}

BOOST_AUTO_TEST_CASE(default_bounds_change_nothing) {
  // 1 and 254 are left out for Otsu, so the result is as without any bounds.
  Run run;
  run.strokeColor = LIGHT_RED;
  const QImage withDefaults = process(run);
  run.lowerBound = 0;
  run.upperBound = 255;
  BOOST_CHECK(withDefaults == process(run));
}

BOOST_AUTO_TEST_CASE(kmeans_keeps_colored_text_in_few_colors) {
  Run run;
  run.strokeColor = DARK_RED;
  run.kmeansColors = 3;
  const QImage output = process(run);
  std::set<QRgb> colors;
  for (int y = 0; y < output.height(); ++y) {
    for (int x = 0; x < output.width(); ++x) {
      colors.insert(output.pixel(x, y) | 0xff000000u);
    }
  }
  // Three colors, a fixed black among them, plus the white paper.
  BOOST_CHECK_LE(colors.size(), 4u);
  BOOST_CHECK(colors.count(qRgb(0, 0, 0)) == 1);
  // The red strokes stay red, the black text black.
  bool red = false;
  for (int y = COLORED_RECT.top(); y <= COLORED_RECT.bottom(); ++y) {
    for (int x = COLORED_RECT.left(); x <= COLORED_RECT.right(); ++x) {
      const QRgb pixel = output.pixel(x, y);
      red = red || ((qRed(pixel) > 120) && (qGreen(pixel) < 80) && (qBlue(pixel) < 80));
    }
  }
  BOOST_CHECK(red);
  BOOST_CHECK(hasBlack(output, inner(TEXT_RECT)));
}

BOOST_AUTO_TEST_CASE(kmeans_settings_are_stored_only_when_set) {
  QDomDocument doc;
  BlackWhiteOptions::ColorSegmenterOptions options;
  QDomElement el = options.toXml(doc, "segmenter");
  BOOST_CHECK(!el.hasAttribute("kmeans") && !el.hasAttribute("kmeansColors") && !el.hasAttribute("kmeansBlackFixed"));

  options.kmeans = true;
  options.kmeansColors = 8;
  options.kmeansBlackFixed = false;
  el = options.toXml(doc, "segmenter");
  const BlackWhiteOptions::ColorSegmenterOptions read(el);
  BOOST_CHECK(read == options);
  BOOST_CHECK(read.kmeans);
  BOOST_CHECK_EQUAL(read.kmeansColors, 8);
  BOOST_CHECK(!read.kmeansBlackFixed);
}

BOOST_AUTO_TEST_CASE(older_projects_posterize_text_when_posterizing_was_on) {
  // Before, one setting posterized both whole color pages and the text colors.
  ColorParams params;
  ColorCommonOptions common = params.colorCommonOptions();
  ColorCommonOptions::PosterizationOptions posterization = common.getPosterizationOptions();
  posterization.setEnabled(true);
  common.setPosterizationOptions(posterization);
  params.setColorCommonOptions(common);
  QDomDocument doc;
  QDomElement el = params.toXml(doc, "color-params");
  el.namedItem("bw").toElement().namedItem("color-segmenter-options").toElement().removeAttribute("posterize");
  BOOST_CHECK(ColorParams(el).blackWhiteOptions().segmenter().posterize);

  // Projects since then keep the two apart.
  el = params.toXml(doc, "color-params");
  BOOST_CHECK(!ColorParams(el).blackWhiteOptions().segmenter().posterize);
  BOOST_CHECK(ColorParams(el).colorCommonOptions().getPosterizationOptions().isEnabled());

  // Explicit posterize="0" is respected even when page posterization is on.
  el.namedItem("bw").toElement().namedItem("color-segmenter-options").toElement().setAttribute("posterize", "0");
  BOOST_CHECK(!ColorParams(el).blackWhiteOptions().segmenter().posterize);

  // Missing color-segmenter-options element also inherits page posterization.
  el.namedItem("bw").toElement().removeChild(el.namedItem("bw").toElement().namedItem("color-segmenter-options"));
  BOOST_CHECK(ColorParams(el).blackWhiteOptions().segmenter().posterize);

  posterization.setEnabled(false);
  common.setPosterizationOptions(posterization);
  params.setColorCommonOptions(common);
  el = params.toXml(doc, "color-params");
  el.namedItem("bw").toElement().removeChild(el.namedItem("bw").toElement().namedItem("color-segmenter-options"));
  BOOST_CHECK(!ColorParams(el).blackWhiteOptions().segmenter().posterize);
}

BOOST_AUTO_TEST_CASE(kmeans_takes_precedence_over_text_posterize_in_renderer) {
  const QImage page = syntheticPage(false, DARK_RED);
  auto renderWith = [&](const bool posterize, const bool kmeans) {
    Params params;
    params.setOutputDpi(DPI);
    ColorParams colorParams;
    colorParams.setColorMode(BLACK_AND_WHITE);
    BlackWhiteOptions bw = colorParams.blackWhiteOptions();
    auto& seg = bw.segmenter();
    seg.enabled = true;
    seg.noiseReduction = 5;
    seg.redThresholdAdjustment = -12;
    seg.greenThresholdAdjustment = 15;
    seg.blueThresholdAdjustment = -18;
    seg.posterize = posterize;
    seg.kmeans = kmeans;
    seg.kmeansColors = 4;
    seg.kmeansBlackFixed = false;
    colorParams.setBlackWhiteOptions(bw);
    params.setColorParams(colorParams);
    OutputGenerator::Page renderPage;
    renderPage.options = params.options();

    const FilterData data(page);
    ImageTransformation xform(data.xform());
    xform.postScaleToDpi(DPI);
    const OutputGenerator generator(xform, QPolygonF(QRectF(0, 0, WIDTH, HEIGHT)));
    ZoneSet pictureZones;
    dewarping::DistortionModel distortionModel;
    const OutputImage out = generator.process(NullTaskStatus(), data, pictureZones, ZoneSet(), distortionModel,
                                              DepthPerception(), nullptr, nullptr, nullptr, renderPage);
    return out.toImage().convertToFormat(QImage::Format_RGB32);
  };

  const QImage bothFlags = renderWith(true, true);
  const QImage kmeansOnly = renderWith(false, true);
  const QImage posterizeOnly = renderWith(true, false);
  BOOST_CHECK(bothFlags == kmeansOnly);
  BOOST_CHECK(bothFlags != posterizeOnly);
}

// A gray image is filled with the gray of the color, not with its blue byte.
BOOST_AUTO_TEST_CASE(gray_image_margins_get_the_gray_of_the_color) {
  QImage image(8, 4, QImage::Format_Indexed8);
  QList<QRgb> table;
  for (int i = 0; i < 256; ++i) {
    table.append(qRgb(i, i, i));
  }
  image.setColorTable(table);
  image.fill(10);
  imageproc::BinaryImage mask(QSize(8, 4), imageproc::WHITE);
  mask.fill(QRect(0, 0, 4, 4), imageproc::BLACK);  // The content is the left half.

  const QColor color(200, 10, 30);
  fillMarginsInPlace(image, mask, color);
  BOOST_CHECK_EQUAL(image.pixelIndex(1, 1), 10);
  BOOST_CHECK_EQUAL(image.pixelIndex(6, 1), qGray(color.rgb()));
}

BOOST_AUTO_TEST_CASE(rect_picture_zones_end_at_the_picture) {
  // A picture reaching into the last, incomplete word of a line: the padding bits behind the
  // width counted as picture, so the zone went on to the end of the word.
  // Filled white, the padding bits are 0 (white), as after BinaryImage::fromIndexed8().
  imageproc::BinaryImage mask(QSize(40, 10), imageproc::WHITE);
  mask.fill(QRect(36, 0, 4, 10), imageproc::BLACK);
  const std::vector<QRect> areas = findRectAreas(mask, 100);
  BOOST_REQUIRE_EQUAL(areas.size(), 1u);
  BOOST_CHECK_EQUAL(areas[0].right(), 35);
  BOOST_CHECK(mask.rect().contains(areas[0]));
}

BOOST_AUTO_TEST_CASE(trimming_rect_picture_zones_stays_inside_the_area) {
  // A picture up to the right edge of a mask 96 pixels wide, its last column mostly not part of
  // it. The trimming read the column behind the area, i.e. the first pixel of the next line,
  // which is white here (a picture of its own, apart from the other one).
  imageproc::BinaryImage mask(QSize(96, 20), imageproc::BLACK);
  mask.fill(QRect(72, 0, 23, 20), imageproc::WHITE);
  mask.setPixel(95, 0, imageproc::WHITE);
  mask.fill(QRect(0, 0, 1, 20), imageproc::WHITE);
  const std::vector<QRect> areas = findRectAreas(mask, 50);
  bool found = false;
  for (const QRect& area : areas) {
    if (area.left() >= 64) {
      found = true;
      BOOST_CHECK_EQUAL(area.right(), 94);
    }
  }
  BOOST_CHECK(found);
}

// The left and right edges are trimmed to the first column the picture fills to the given share
// of the rectangle's height, whatever its shape. A short stub at the left of the picture is joined
// into its rectangle and must be trimmed off.
BOOST_AUTO_TEST_CASE(sensitivity_trims_the_sides_by_the_share_of_the_height) {
  struct Case {
    const char* name;
    QSize maskSize;
    QRect picture;
    QRect stub;  // 20 % of the height for the wide picture, 30 % for the tall one.
  };
  const Case cases[] = {
      {"wide", QSize(300, 100), QRect(40, 20, 200, 50), QRect(30, 20, 4, 10)},
      {"tall", QSize(150, 260), QRect(40, 20, 50, 200), QRect(30, 20, 4, 60)},
  };
  for (const Case& c : cases) {
    BOOST_TEST_CONTEXT(c.name) {
      imageproc::BinaryImage mask(c.maskSize, imageproc::BLACK);
      mask.fill(c.picture, imageproc::WHITE);
      mask.fill(c.stub, imageproc::WHITE);
      const std::vector<QRect> areas = findRectAreas(mask, 50);
      BOOST_REQUIRE_EQUAL(areas.size(), 1u);
      BOOST_CHECK_EQUAL(areas[0].left(), c.picture.left());
      BOOST_CHECK_EQUAL(areas[0].right(), c.picture.right());
    }
  }
}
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

namespace {
const QSize A4_PAGE_SIZE(2480, 3508);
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
