// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputGeneratorTestHelpers.h"

namespace Tests {
using namespace Tests::output_gen;

namespace {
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

BOOST_AUTO_TEST_CASE(rect_picture_zones_merge_at_inclusive_padding_boundary) {
  imageproc::BinaryImage mask(QSize(131, 80), imageproc::BLACK);
  mask.setPixel(0, 0, imageproc::WHITE);
  mask.setPixel(32, 32, imageproc::WHITE);
  mask.setPixel(65, 65, imageproc::WHITE);
  mask.setPixel(130, 79, imageproc::WHITE);
  const auto areas = findRectAreas(mask, 100);
  BOOST_REQUIRE_EQUAL(areas.size(), 3u);
  BOOST_CHECK(areas[0] == QRect(0, 0, 33, 33));
  BOOST_CHECK(areas[1] == QRect(65, 65, 1, 1));
  BOOST_CHECK(areas[2] == QRect(130, 79, 1, 1));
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

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
