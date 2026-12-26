// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ProjectReader.h>
#include <filters/output/BlackWhiteOptions.h>
#include <filters/output/ColorCommonOptions.h>
#include <filters/output/ColorParams.h>
#include <filters/output/DewarpingOptions.h>
#include <filters/output/OutputImageParams.h>
#include <filters/output/OutputOptions.h>
#include <filters/output/Params.h>
#include <filters/output/PhotoAdjustments.h>
#include <filters/output/PictureShapeOptions.h>
#include <filters/output/RenderParams.h>
#include <filters/output/SplittingOptions.h>
#include <filters/page_layout/Guide.h>
#include <filters/select_content/Settings.h>

#include <QDomDocument>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace Tests {
using namespace output;

namespace {
ColorParams makeColorParams(const ColorMode mode, const bool normalizeBw, const bool normalizeColor) {
  ColorParams params;
  params.setColorMode(mode);
  BlackWhiteOptions blackWhiteOptions(params.blackWhiteOptions());
  blackWhiteOptions.setNormalizeIllumination(normalizeBw);
  params.setBlackWhiteOptions(blackWhiteOptions);
  ColorCommonOptions colorCommonOptions(params.colorCommonOptions());
  colorCommonOptions.setNormalizeIllumination(normalizeColor);
  params.setColorCommonOptions(colorCommonOptions);
  return params;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(RenderParamsTestSuite)

BOOST_AUTO_TEST_CASE(test_output_cache_keeps_a_snapshot_and_compares_only_active_options) {
  const ImageTransformation xform(QRectF(0, 0, 100, 100), Dpi(300, 300));
  const auto snapshot = [&](const Params& params) {
    return OutputImageParams(QSize(100, 100), QRect(0, 0, 100, 100), xform, params, OutputProcessingParams());
  };
  for (const ColorMode mode : {BLACK_AND_WHITE, COLOR_GRAYSCALE, MIXED}) {
    Params params;
    params.setColorParams(makeColorParams(mode, false, false));
    const auto saved = snapshot(params);
    QDomDocument doc;
    const OutputImageParams loaded(saved.toXml(doc, "image"));
    BOOST_CHECK(saved.matches(loaded));

    params.setDespeckleLevel(2.5);
    BOOST_CHECK_EQUAL(saved.matches(snapshot(params)), mode == COLOR_GRAYSCALE);
    params = saved.params();
    params.options().splittingOptions.setSplitOutput(!params.splittingOptions().isSplitOutput());
    BOOST_CHECK_EQUAL(saved.matches(snapshot(params)), mode != MIXED);
    params = saved.params();
    params.setBlackOnWhite(false);
    BOOST_CHECK(!saved.matches(snapshot(params)));
  }
}

BOOST_AUTO_TEST_CASE(test_mixed_equalizes_pictures_only_with_text) {
  // In mixed mode the pictures are only equalized together with the text, whatever the stored
  // color setting is.
  const RenderParams off(makeColorParams(MIXED, false, true), SplittingOptions());
  BOOST_CHECK(!off.normalizeIllumination());
  BOOST_CHECK(!off.normalizeIlluminationColor());

  const RenderParams on(makeColorParams(MIXED, true, true), SplittingOptions());
  BOOST_CHECK(on.normalizeIllumination());
  BOOST_CHECK(on.normalizeIlluminationColor());

  const RenderParams textOnly(makeColorParams(MIXED, true, false), SplittingOptions());
  BOOST_CHECK(textOnly.normalizeIllumination());
  BOOST_CHECK(!textOnly.normalizeIlluminationColor());
}

BOOST_AUTO_TEST_CASE(test_mixed_color_foreground_follows_the_same_rule) {
  // There is no binarization with a color foreground, but the color setting still counts only
  // together with the black and white one.
  SplittingOptions splittingOptions;
  splittingOptions.setSplitOutput(true);
  splittingOptions.setSplittingMode(COLOR_FOREGROUND);

  const RenderParams off(makeColorParams(MIXED, false, true), splittingOptions);
  BOOST_CHECK(!off.normalizeIllumination());
  BOOST_CHECK(!off.normalizeIlluminationColor());

  const RenderParams on(makeColorParams(MIXED, true, true), splittingOptions);
  BOOST_CHECK(on.normalizeIllumination());
  BOOST_CHECK(on.normalizeIlluminationColor());

  const RenderParams textOnly(makeColorParams(MIXED, true, false), splittingOptions);
  BOOST_CHECK(!textOnly.normalizeIllumination());
  BOOST_CHECK(!textOnly.normalizeIlluminationColor());
}

BOOST_AUTO_TEST_CASE(test_color_mode_uses_the_color_setting) {
  const RenderParams on(makeColorParams(COLOR_GRAYSCALE, false, true), SplittingOptions());
  BOOST_CHECK(on.normalizeIllumination());
  BOOST_CHECK(on.normalizeIlluminationColor());

  const RenderParams off(makeColorParams(COLOR_GRAYSCALE, true, false), SplittingOptions());
  BOOST_CHECK(!off.normalizeIllumination());
  BOOST_CHECK(!off.normalizeIlluminationColor());
}

// A project file without these attributes (edited by hand or from an older version) gets the
// defaults, not 0: an upper bound of 0 would leave the page almost blank.
BOOST_AUTO_TEST_CASE(missing_output_attributes_get_defaults) {
  QDomDocument doc;
  const QDomElement empty = doc.createElement("options");
  const BlackWhiteOptions defaults;
  const BlackWhiteOptions bw(empty);
  BOOST_CHECK(bw.values() == defaults.values());
  BOOST_CHECK_EQUAL(bw.getLowerBound(), defaults.getLowerBound());
  BOOST_CHECK_EQUAL(bw.getUpperBound(), defaults.getUpperBound());
  BOOST_CHECK_EQUAL(BlackWhiteOptions::ColorSegmenterOptions(empty).noiseReduction,
                    BlackWhiteOptions::ColorSegmenterOptions().noiseReduction);
  BOOST_CHECK_EQUAL(PictureShapeOptions(empty).getSensitivity(), PictureShapeOptions().getSensitivity());
  BOOST_CHECK_EQUAL(ColorCommonOptions::PosterizationOptions(empty).getLevel(),
                    ColorCommonOptions::PosterizationOptions().getLevel());
  BOOST_CHECK_EQUAL(Params(empty).despeckleLevel(), 1.0);
}

// The options panel allows 2 to 255 posterization levels, and the posterizer refuses others, which
// failed the page. A project file can hold any value; one outside gives the default.
BOOST_AUTO_TEST_CASE(posterization_level_out_of_range_gives_the_default) {
  QDomDocument doc;
  QDomElement el = doc.createElement("posterization-options");
  const int defaultLevel = ColorCommonOptions::PosterizationOptions().getLevel();
  for (const char* level : {"0", "1", "256", "-5", "2000000000", "abc"}) {
    el.setAttribute("level", level);
    BOOST_CHECK_MESSAGE(ColorCommonOptions::PosterizationOptions(el).getLevel() == defaultLevel, "level " << level);
  }
  for (const int level : {2, 255}) {
    el.setAttribute("level", level);
    BOOST_CHECK_EQUAL(ColorCommonOptions::PosterizationOptions(el).getLevel(), level);
  }
}

// ScanTailor stored the despeckle level as a word; the number is the same level on the slider.
BOOST_AUTO_TEST_CASE(despeckle_level_as_word) {
  const std::vector<std::pair<QString, double>> cases
      = {{"off", 0.0}, {"cautious", 1.0}, {"normal", 2.0}, {"aggressive", 3.0}, {"2.5", 2.5}};
  for (const auto& [value, expected] : cases) {
    QDomDocument doc;
    QDomElement el = doc.createElement("params");
    el.setAttribute("despeckleLevel", value);
    BOOST_CHECK_MESSAGE(Params(el).despeckleLevel() == expected, value.toStdString());
  }
}

// A damaged or hand-edited project file may hold "nan" or "inf". The range checks of the options let
// NaN through, as does std::clamp(), and NaN strengths ended in undefined casts to bytes.
BOOST_AUTO_TEST_CASE(non_finite_numbers_in_a_project_file_give_finite_values) {
  for (const char* value : {"nan", "inf", "-inf"}) {
    QDomDocument doc;
    QDomElement el = doc.createElement("options");
    for (const char* name :
         {"wienerCoef", "subtractBgCoef", "knnCoef", "sharpenCoef", "sauvolaCoef", "wolfCoef", "coloredDimming",
          "exposure", "postDeskewAngle", "despeckleLevel", "position", "pageDetectionTolerance"}) {
      el.setAttribute(name, value);
    }

    const ColorCommonOptions colorCommon(el);
    BOOST_CHECK_MESSAGE(std::isfinite(colorCommon.wienerCoef()), value);
    BOOST_CHECK_MESSAGE(std::isfinite(colorCommon.subtractBackgroundCoef()), value);
    BOOST_CHECK_MESSAGE(std::isfinite(colorCommon.knnCoef()), value);
    BOOST_CHECK_MESSAGE(std::isfinite(colorCommon.sharpenCoef()), value);
    const BlackWhiteOptions blackWhite(el);
    BOOST_CHECK_MESSAGE(std::isfinite(blackWhite.getColoredDimming()), value);
    for (const char* method : {"sauvola", "wolf"}) {
      el.setAttribute("binarizationMethod", method);
      BOOST_CHECK_MESSAGE(std::isfinite(BlackWhiteOptions(el).values().coef), value);
    }
    BOOST_CHECK_MESSAGE(std::isfinite(PhotoAdjustments(el).exposure()), value);
    BOOST_CHECK_MESSAGE(std::isfinite(DewarpingOptions(el).getPostDeskewAngle()), value);
    BOOST_CHECK_MESSAGE(std::isfinite(OutputImageParams(el).params().despeckleLevel()), value);
    BOOST_CHECK_MESSAGE(std::isfinite(page_layout::Guide(el).getPosition()), value);

    select_content::Settings selectContent;
    selectContent.load(ProjectReader(QDomDocument()), el);
    BOOST_CHECK_MESSAGE(std::isfinite(selectContent.pageDetectionTolerance()), value);
  }
}

// The tolerance has no field; only a damaged or hand-edited file holds one outside 0..1. With 1e300 the
// page finder cast a huge product to int, which is undefined.
BOOST_AUTO_TEST_CASE(a_page_detection_tolerance_outside_0_to_1_is_limited_to_it) {
  for (const char* value : {"1e300", "-1e300", "2", "-1"}) {
    QDomDocument doc;
    QDomElement el = doc.createElement("filter");
    el.setAttribute("pageDetectionTolerance", value);
    select_content::Settings settings;
    settings.load(ProjectReader(QDomDocument()), el);
    const double tolerance = settings.pageDetectionTolerance();
    BOOST_CHECK_MESSAGE((tolerance >= 0.0) && (tolerance <= 1.0), value << " gave " << tolerance);
  }
}

// The fields go from 0 to 255; only a damaged or hand-edited file holds other bounds. Converted to a
// byte they wrapped around to another threshold, and INT_MAX + 1 overflowed.
BOOST_AUTO_TEST_CASE(black_and_white_bounds_outside_0_to_255_are_limited_to_it) {
  for (const char* value : {"256", "1000", "-5", "2147483647", "-2147483648"}) {
    QDomDocument doc;
    QDomElement el = doc.createElement("options");
    el.setAttribute("lowerBound", value);
    el.setAttribute("upperBound", value);
    const BlackWhiteOptions options(el);
    BOOST_CHECK_MESSAGE((options.getLowerBound() >= 0) && (options.getLowerBound() <= 255),
                        value << " gave lower bound " << options.getLowerBound());
    BOOST_CHECK_MESSAGE((options.getUpperBound() >= 0) && (options.getUpperBound() <= 255),
                        value << " gave upper bound " << options.getUpperBound());
  }
  // The names of ScanTailor Advanced are read the same way.
  QDomDocument doc;
  QDomElement el = doc.createElement("options");
  el.setAttribute("wolfLowerBound", "-5");
  el.setAttribute("wolfUpperBound", "1000");
  const BlackWhiteOptions advanced(el);
  BOOST_CHECK_EQUAL(advanced.getLowerBound(), 0);
  BOOST_CHECK_EQUAL(advanced.getUpperBound(), 255);
}

BOOST_AUTO_TEST_CASE(test_dewarping_options_keep_the_trapezoid_method_and_a_missing_model) {
  QDomDocument doc;
  DewarpingOptions options(TRAPEZOID);
  options.setNoModelFound(true);
  const DewarpingOptions read(options.toXml(doc, "dewarping"));
  BOOST_CHECK(read.dewarpingMode() == TRAPEZOID);
  BOOST_TEST(read.noModelFound());
  // It is a result of the processing, so a page differing in it is not processed anew for that.
  BOOST_CHECK(read == DewarpingOptions(TRAPEZOID));
  // Pages it doesn't concern write nothing new into the project file.
  BOOST_TEST(!DewarpingOptions(AUTO).toXml(doc, "dewarping").hasAttribute("noModelFound"));
}

BOOST_AUTO_TEST_CASE(legacy_color_options_keep_missing_flags_off) {
  QDomDocument doc;
  QDomElement el = doc.createElement("options");
  const ColorCommonOptions defaults;
  const ColorCommonOptions legacy(el);
  BOOST_CHECK(defaults.fillMargins() && defaults.fillOffcut());
  BOOST_CHECK(defaults.getPosterizationOptions().isForceBlackAndWhite());
  BOOST_CHECK(!legacy.fillMargins() && !legacy.fillOffcut());
  BOOST_CHECK(!legacy.getPosterizationOptions().isForceBlackAndWhite());
  BOOST_CHECK_EQUAL(legacy.chromaGrayLimit(), 15);
  el.setAttribute("chromaGrayLimit", "invalid");
  BOOST_CHECK_EQUAL(ColorCommonOptions(el).chromaGrayLimit(), 15);
  el.setAttribute("chromaGrayLimit", -1);
  BOOST_CHECK_EQUAL(ColorCommonOptions(el).chromaGrayLimit(), 0);
  el.setAttribute("chromaGrayLimit", 256);
  BOOST_CHECK_EQUAL(ColorCommonOptions(el).chromaGrayLimit(), 255);
}

BOOST_AUTO_TEST_CASE(enhancement_filters_round_trip_only_active_groups_except_wiener) {
  QDomDocument doc;
  ColorCommonOptions options;
  const QDomElement off = options.toXml(doc, "options");
  BOOST_CHECK(off.hasAttribute("wienerCoef") && off.hasAttribute("wienerWinSize"));
  for (const char* key : {"subtractBgCoef", "subtractBgRadius", "subtractBgWhite", "chromaDenoise", "chromaRadius",
                          "chromaGrayLimit", "knnCoef", "knnRadius", "sharpenCoef", "sharpenRadius"}) {
    BOOST_CHECK_MESSAGE(!off.hasAttribute(key), key);
  }
  BOOST_CHECK(ColorCommonOptions(off) == options);
  options.setWienerCoef(0.5);
  options.setWienerWindowSize(9);
  options.setSubtractBackgroundCoef(0.75);
  options.setSubtractBackgroundRadius(100);
  options.setSubtractBackgroundWhite(true);
  options.setChromaDenoise(true);
  options.setChromaRadius(9);
  options.setChromaGrayLimit(0);
  options.setKnnCoef(0.25);
  options.setKnnRadius(12);
  options.setSharpenCoef(2.5);
  options.setSharpenRadius(4);
  BOOST_CHECK(ColorCommonOptions(options.toXml(doc, "options")) == options);
}

// The fields end at these radii, so a larger one is damaged or hand-edited. A huge one made the
// filter run practically forever or overflowed its int arithmetic.
BOOST_AUTO_TEST_CASE(filter_radius_above_its_field_gives_the_default) {
  QDomDocument doc;
  QDomElement el = doc.createElement("options");
  const ColorCommonOptions defaults;
  for (const char* radius : {"100000000", "2147483647"}) {
    for (const char* name : {"wienerWinSize", "subtractBgRadius", "chromaRadius", "knnRadius", "sharpenRadius"}) {
      el.setAttribute(name, radius);
    }
    const ColorCommonOptions options(el);
    BOOST_CHECK_EQUAL(options.wienerWindowSize(), defaults.wienerWindowSize());
    BOOST_CHECK_EQUAL(options.subtractBackgroundRadius(), defaults.subtractBackgroundRadius());
    BOOST_CHECK_EQUAL(options.chromaRadius(), defaults.chromaRadius());
    BOOST_CHECK_EQUAL(options.knnRadius(), defaults.knnRadius());
    BOOST_CHECK_EQUAL(options.sharpenRadius(), defaults.sharpenRadius());
  }

  el.setAttribute("wienerWinSize", 99);
  el.setAttribute("subtractBgRadius", 300);
  el.setAttribute("chromaRadius", 10);
  el.setAttribute("knnRadius", 20);
  el.setAttribute("sharpenRadius", 10);
  const ColorCommonOptions largest(el);
  BOOST_CHECK_EQUAL(largest.wienerWindowSize(), 99);
  BOOST_CHECK_EQUAL(largest.subtractBackgroundRadius(), 300);
  BOOST_CHECK_EQUAL(largest.chromaRadius(), 10);
  BOOST_CHECK_EQUAL(largest.knnRadius(), 20);
  BOOST_CHECK_EQUAL(largest.sharpenRadius(), 10);
}

// A strength just above 0 makes the weight of the denoiser infinite, which ends in NaN.
BOOST_AUTO_TEST_CASE(knn_strength_below_its_field_turns_the_filter_off) {
  QDomDocument doc;
  QDomElement el = doc.createElement("options");
  el.setAttribute("knnCoef", "1e-30");
  BOOST_CHECK_EQUAL(ColorCommonOptions(el).knnCoef(), 0.0);

  el.setAttribute("knnCoef", "0.01");
  BOOST_CHECK_EQUAL(ColorCommonOptions(el).knnCoef(), 0.01);
}

BOOST_AUTO_TEST_CASE(extreme_despeckle_level_is_clamped) {
  QDomDocument doc;
  QDomElement paramsEl = doc.createElement("params");
  paramsEl.setAttribute("despeckleLevel", "54000000");
  BOOST_CHECK_EQUAL(Params(paramsEl).despeckleLevel(), 10.0);

  paramsEl.setAttribute("despeckleLevel", "-5");
  BOOST_CHECK_EQUAL(Params(paramsEl).despeckleLevel(), 0.0);
}

BOOST_AUTO_TEST_CASE(despeckle_ui_validation_accepts_grid_and_rejects_invalid_values) {
  BOOST_CHECK_EQUAL(OutputOptions::DEFAULT_DESPECKLE, 1.0);
  BOOST_CHECK_EQUAL(OutputOptions::MAX_DESPECKLE, 10.0);
  BOOST_CHECK_EQUAL(OutputOptions::DESPECKLE_TENTHS_SCALE, 10);
  BOOST_CHECK_EQUAL(OutputOptions::MIN_UI_DESPECKLE_TENTHS, 5);
  BOOST_CHECK_EQUAL(OutputOptions::MAX_UI_DESPECKLE_TENTHS, 35);
  BOOST_CHECK_EQUAL(OutputOptions::UI_DESPECKLE_STEP_TENTHS, 1);
  BOOST_CHECK_EQUAL(OutputOptions::MIN_UI_DESPECKLE, 0.5);
  BOOST_CHECK_EQUAL(OutputOptions::MAX_UI_DESPECKLE, 3.5);
  BOOST_CHECK_EQUAL(OutputOptions::UI_DESPECKLE_STEP, 0.1);

  for (const auto& [input, expected] : std::vector<std::pair<double, double>>{
           {0.0, 0.0},
           {-0.0, 0.0},
           {0.5, 0.5},
           {0.6, 0.6},
           {0.1 * 6, 0.6},
           {0.1 * 29, 2.9},
           {0.1 * 34, 3.4},
           {0.5 + 1e-7, 0.5},
           {1.2 + 5e-7, 1.2},
           {2.0 - 5e-7, 2.0},
           {3.5 - 1e-7, 3.5},
       }) {
    double normalized = -1.0;
    BOOST_CHECK_MESSAGE(
        OutputOptions::validateUiDespeckleLevel(input, &normalized) == OutputOptions::DespeckleInputStatus::Valid,
        "input " << input);
    BOOST_CHECK_EQUAL(normalized, expected);
    BOOST_CHECK(!std::signbit(normalized));
    const auto opt = OutputOptions::normalizeUiDespeckleLevel(input);
    BOOST_REQUIRE(opt.has_value());
    BOOST_CHECK_EQUAL(*opt, expected);
  }
  for (int tenths = OutputOptions::MIN_UI_DESPECKLE_TENTHS; tenths <= OutputOptions::MAX_UI_DESPECKLE_TENTHS;
       tenths += OutputOptions::UI_DESPECKLE_STEP_TENTHS) {
    const double level = OutputOptions::despeckleLevelFromTenths(tenths);
    const auto opt = OutputOptions::normalizeUiDespeckleLevel(level);
    BOOST_REQUIRE(opt.has_value());
    BOOST_CHECK_EQUAL(*opt, level);
  }

  for (const double invalid : {
           std::numeric_limits<double>::quiet_NaN(),
           std::numeric_limits<double>::infinity(),
           -std::numeric_limits<double>::infinity(),
           -0.1,
           1e-9,
           0.1,
           0.4,
           0.5 - 1e-7,
           3.5 + 1e-7,
           3.55,
           3.6,
           10.0,
       }) {
    BOOST_CHECK_MESSAGE(
        OutputOptions::validateUiDespeckleLevel(invalid) == OutputOptions::DespeckleInputStatus::OutOfRange,
        "out of range " << invalid);
    BOOST_CHECK(!OutputOptions::normalizeUiDespeckleLevel(invalid).has_value());
  }

  for (const double badStep : {0.55, 1.25, 3.45, 1.2 + 1e-5, 2.0 - 1e-5}) {
    BOOST_CHECK_MESSAGE(
        OutputOptions::validateUiDespeckleLevel(badStep) == OutputOptions::DespeckleInputStatus::InvalidStep,
        "bad step " << badStep);
    BOOST_CHECK(!OutputOptions::normalizeUiDespeckleLevel(badStep).has_value());
  }
}

BOOST_AUTO_TEST_CASE(despeckle_xml_preserves_legacy_values_beyond_ui_range) {
  for (const double level : {0.1, 1.25, 3.6, 10.0}) {
    for (const auto format : {OutputOptions::Format::Page, OutputOptions::Format::Profile}) {
      OutputOptions opts;
      opts.despeckleLevel = level;
      QDomDocument doc;
      QDomElement el = doc.createElement("output-params");
      opts.writeXml(doc, el, format);
      const OutputOptions restored = OutputOptions::fromXml(el, format);
      BOOST_CHECK_MESSAGE(restored.despeckleLevel == level, "level " << level);
      if (format == OutputOptions::Format::Page) {
        BOOST_CHECK_MESSAGE(Params(el).despeckleLevel() == level, "page params " << level);
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(render_params_separates_text_and_page_posterize_and_prefers_kmeans) {
  auto makeParams = [](ColorMode mode, bool segEnabled, bool textPosterize, bool kmeans, bool pagePosterize) {
    ColorParams cp;
    cp.setColorMode(mode);
    BlackWhiteOptions bw = cp.blackWhiteOptions();
    auto& seg = bw.segmenter();
    seg.enabled = segEnabled;
    seg.posterize = textPosterize;
    seg.kmeans = kmeans;
    cp.setBlackWhiteOptions(bw);
    ColorCommonOptions cc = cp.colorCommonOptions();
    ColorCommonOptions::PosterizationOptions post = cc.getPosterizationOptions();
    post.setEnabled(pagePosterize);
    cc.setPosterizationOptions(post);
    cp.setColorCommonOptions(cc);
    return cp;
  };

  for (const ColorMode mode : {BLACK_AND_WHITE, MIXED}) {
    const RenderParams disabled(makeParams(mode, false, true, false, true), SplittingOptions());
    BOOST_CHECK(!disabled.needColorSegmentation());
    BOOST_CHECK(!disabled.posterize());

    const RenderParams textPost(makeParams(mode, true, true, false, false), SplittingOptions());
    BOOST_CHECK(textPost.needColorSegmentation());
    BOOST_CHECK(textPost.posterize());

    const RenderParams bothFlags(makeParams(mode, true, true, true, false), SplittingOptions());
    BOOST_CHECK(bothFlags.needColorSegmentation());
    BOOST_CHECK(!bothFlags.posterize());
  }

  const RenderParams colorOff(makeParams(COLOR_GRAYSCALE, true, true, false, false), SplittingOptions());
  BOOST_CHECK(!colorOff.needColorSegmentation());
  BOOST_CHECK(!colorOff.posterize());

  const RenderParams colorOn(makeParams(COLOR_GRAYSCALE, false, false, true, true), SplittingOptions());
  BOOST_CHECK(!colorOn.needColorSegmentation());
  BOOST_CHECK(colorOn.posterize());
}

BOOST_AUTO_TEST_CASE(output_cache_tracks_all_nine_color_segmenter_fields) {
  const ImageTransformation xform(QRectF(0, 0, 100, 100), Dpi(300, 300));
  const auto snapshot = [&](const Params& params) {
    return OutputImageParams(QSize(100, 100), QRect(0, 0, 100, 100), xform, params, OutputProcessingParams());
  };
  for (const ColorMode mode : {BLACK_AND_WHITE, MIXED, COLOR_GRAYSCALE}) {
    Params baseParams;
    ColorParams cp;
    cp.setColorMode(mode);
    baseParams.setColorParams(cp);
    const OutputImageParams base = snapshot(baseParams);

    auto checkMutated = [&](const auto& mutate) {
      Params p = baseParams;
      ColorParams modifiedCp = p.colorParams();
      BlackWhiteOptions bw = modifiedCp.blackWhiteOptions();
      mutate(bw.segmenter());
      modifiedCp.setBlackWhiteOptions(bw);
      p.setColorParams(modifiedCp);
      BOOST_CHECK_EQUAL(base.matches(snapshot(p)), mode == COLOR_GRAYSCALE);
    };

    checkMutated([](auto& s) { s.enabled = true; });
    checkMutated([](auto& s) { s.noiseReduction = 12; });
    checkMutated([](auto& s) { s.redThresholdAdjustment = -15; });
    checkMutated([](auto& s) { s.greenThresholdAdjustment = 22; });
    checkMutated([](auto& s) { s.blueThresholdAdjustment = -35; });
    checkMutated([](auto& s) { s.posterize = true; });
    checkMutated([](auto& s) { s.kmeans = true; });
    checkMutated([](auto& s) { s.kmeansColors = 9; });
    checkMutated([](auto& s) { s.kmeansBlackFixed = false; });
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
