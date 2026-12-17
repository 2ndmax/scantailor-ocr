// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTJSONFIELDS_H_
#define SCANTAILOR_CORE_PROJECTJSONFIELDS_H_

#include <functional>
#include "ProjectJsonValues.h"
#include "filters/fix_orientation/ImageTrim.h"
#include "filters/output/OutputOptions.h"
#include "filters/select_content/DetectionOptions.h"

namespace project_json {
// A field is either a data member or a getter/setter pair. Both visitors use the same
// group structure, including nested settings exposed as flat JSON fields.
template <typename Getter, typename Setter>
struct Property {
  Getter get;
  Setter set;
  template <typename T>
  decltype(auto) operator()(const T& object) const {
    return std::invoke(get, object);
  }
};

template <typename Getter, typename Setter>
auto property(Getter get, Setter set) {
  return Property<Getter, Setter>{get, set};
}

inline constexpr auto trimFields = [](auto& f) {
  using Trim = fix_orientation::ImageTrim;
  f("enabled", &Trim::enabled);
  f("left", &Trim::left, 0);
  f("top", &Trim::top, 0);
  f("right", &Trim::right, 0);
  f("bottom", &Trim::bottom, 0);
};

inline constexpr auto detectionFields = [](auto& f) {
  using D = select_content::DetectionOptions;
  f("fillFactor", property(&D::fillFactor, &D::setFillFactor), D::MIN_FILL_FACTOR, D::MAX_FILL_FACTOR);
  f("borderTolerance", property(&D::borderTolerance, &D::setBorderTolerance), 0, D::MAX_BORDER_TOLERANCE);
  f("ignorePageBox", property(&D::ignorePageBox, &D::setIgnorePageBox));
};

template <typename Visit>
void processingFields(Visit& v) {
  using O = ProcessingOptions;
  v.group("pdf", &O::pdf, [](auto& f) {
    using P = O::Pdf;
    using C = PdfCompression;
    const auto color = {C::NONE, C::DEFLATE, C::JPEG, C::JPEG2000};
    const auto bitonal = {C::NONE, C::DEFLATE, C::CCITT_G4, C::JBIG2};
    f.choice("colorCompression", &P::colorCompression, pdf, "none", color);
    f("colorQuality", &P::colorQuality, 10, 100);
    f("backgroundScale", &P::backgroundScale, 1, 3);
    f.choice("paletteCompression", &P::paletteCompression, pdf, "none", color);
    f("paletteQuality", &P::paletteQuality, 10, 100);
    f.choice("bitonalCompression", &P::bitonalCompression, pdf, "none", bitonal);
    f("pdfA", &P::pdfA);
    f("textLayer", &P::textLayer);
  });
  v.group("tiffCompression", &O::tiffCompression, [](auto& f) {
    using T = TiffCompression;
    f.choice("bw", &T::bw, tiff, "none",
             {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA, COMPRESSION_CCITTFAX4});
    f.choice("color", &T::color, tiff, "none",
             {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA, COMPRESSION_JPEG});
    f("jpegQuality", &T::jpegQuality, T::MIN_JPEG_QUALITY, T::MAX_JPEG_QUALITY);
    f.choice("palette", &T::palette, tiff, "none",
             {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA});
  });
  v("blackOnWhiteDetection", &O::blackOnWhiteDetection);
  v("blackOnWhiteAtOutput", &O::blackOnWhiteAtOutput);
}

struct KnnCoefficient {};

// Keep the declaration order of --apply v1. The parser handles aliases and
// page-only fields between these sections.
template <typename Visit>
void fillingFields(Visit& v) {
  using CP = output::ColorParams;
  using CC = output::ColorCommonOptions;
  using BW = output::BlackWhiteOptions;
  v.nested(&output::OutputOptions::colorParams, [](auto& color) {
    const auto common = property(&CP::colorCommonOptions, &CP::setColorCommonOptions);
    color.nested(common, [](auto& f) {
      f("fillOffcut", property(&CC::fillOffcut, &CC::setFillOffcut));
      f("fillOutsidePageBox", property(&CC::fillOutsidePageBox, &CC::setFillOutsidePageBox));
      f("fillMargins", property(&CC::fillMargins, &CC::setFillMargins));
      f.choice("fillingColor", property(&CC::getFillingColor, &CC::setFillingColor), fills, "background");
    });
    color.nested(property(&CP::blackWhiteOptions, &CP::setBlackWhiteOptions), [](auto& f) {
      f("normalizeIlluminationBW", property(&BW::normalizeIllumination, &BW::setNormalizeIllumination));
    });
    color.nested(common, [](auto& f) {
      f("normalizeIlluminationColor", property(&CC::normalizeIllumination, &CC::setNormalizeIllumination));
      f("grayscaleOutput", property(&CC::isGrayscaleOutput, &CC::setGrayscaleOutput));
    });
  });
}

template <typename Visit>
void dewarpingFields(Visit& v) {
  using O = output::OutputOptions;
  using D = output::DewarpingOptions;
  v.nested(&O::dewarpingOptions, [](auto& f) {
    f("dewarpingPostDeskew", property(&D::needPostDeskew, &D::setPostDeskew));
    f("dewarpingEvenOutLetterWidths", property(&D::evenOutLetterWidths, &D::setEvenOutLetterWidths));
  });
  v("depthPerception",
    property([](const O& o) { return o.depthPerception.value(); },
             [](O& o, double value) { o.depthPerception = output::DepthPerception(value); }),
    output::DepthPerception::minValue(), output::DepthPerception::maxValue());
}

template <typename Visit>
void outputDetailFields(Visit& v) {
  using O = output::OutputOptions;
  using PS = output::PictureShapeOptions;
  using Sp = output::SplittingOptions;
  using CP = output::ColorParams;
  using CC = output::ColorCommonOptions;
  using BW = output::BlackWhiteOptions;

  v.group("pictureShape", &O::pictureShapeOptions, [](auto& f) {
    f.choice("shape", property(&PS::getPictureShape, &PS::setPictureShape), shapes, "free");
    f("sensitivity", property(&PS::getSensitivity, &PS::setSensitivity), 0, 100);
    f("higherSearchSensitivity", property(&PS::isHigherSearchSensitivity, &PS::setHigherSearchSensitivity));
  });
  v.group("splitting", &O::splittingOptions, [](auto& f) {
    f("splitOutput", property(&Sp::isSplitOutput, &Sp::setSplitOutput));
    f.choice("mode", property(&Sp::getSplittingMode, &Sp::setSplittingMode), splitting, "bw");
    f("originalBackground", property(&Sp::isOriginalBackgroundEnabled, &Sp::setOriginalBackgroundEnabled));
  });

  v.nested(&O::colorParams, [](auto& color) {
    color.group("photoAdjustments", property(&CP::photoAdjustments, &CP::setPhotoAdjustments), [](auto& f) {
      using PA = output::PhotoAdjustments;
      f("temperature", property(&PA::temperature, &PA::setTemperature), PA::MIN_VALUE, PA::MAX_VALUE);
      f("tint", property(&PA::tint, &PA::setTint), PA::MIN_VALUE, PA::MAX_VALUE);
      f("exposure", property(&PA::exposure, &PA::setExposure), PA::MIN_EXPOSURE, PA::MAX_EXPOSURE);
      f("contrast", property(&PA::contrast, &PA::setContrast), PA::MIN_VALUE, PA::MAX_VALUE);
      f("highlights", property(&PA::highlights, &PA::setHighlights), PA::MIN_VALUE, PA::MAX_VALUE);
      f("shadows", property(&PA::shadows, &PA::setShadows), PA::MIN_VALUE, PA::MAX_VALUE);
      f("whites", property(&PA::whites, &PA::setWhites), PA::MIN_VALUE, PA::MAX_VALUE);
      f("blacks", property(&PA::blacks, &PA::setBlacks), PA::MIN_VALUE, PA::MAX_VALUE);
      f("keepWhite", property(&PA::keepWhite, &PA::setKeepWhite));
    });
    color.nested(property(&CP::colorCommonOptions, &CP::setColorCommonOptions), [](auto& common) {
      common.group("wiener", [](auto& f) {
        f("coef", property(&CC::wienerCoef, &CC::setWienerCoef), 0.0, 1.0);
        f("windowSize", property(&CC::wienerWindowSize, &CC::setWienerWindowSize), 3, 99);
      });
      common.group("subtractBackground", [](auto& f) {
        f("coef", property(&CC::subtractBackgroundCoef, &CC::setSubtractBackgroundCoef), 0.0, 1.0);
        f("radius", property(&CC::subtractBackgroundRadius, &CC::setSubtractBackgroundRadius), 1, 300);
        f("white", property(&CC::subtractBackgroundWhite, &CC::setSubtractBackgroundWhite));
      });
      common.group("chromaDenoise", [](auto& f) {
        f("enabled", property(&CC::chromaDenoise, &CC::setChromaDenoise));
        f("radius", property(&CC::chromaRadius, &CC::setChromaRadius), 1, 10);
        f("grayLimit", property(&CC::chromaGrayLimit, &CC::setChromaGrayLimit), 0, 255);
      });
      common.group("knn", [](auto& f) {
        f("coef", property(&CC::knnCoef, &CC::setKnnCoef), KnnCoefficient{});
        f("radius", property(&CC::knnRadius, &CC::setKnnRadius), 1, 20);
      });
      common.group("sharpen", [](auto& f) {
        f("coef", property(&CC::sharpenCoef, &CC::setSharpenCoef), 0.0, 3.0);
        f("radius", property(&CC::sharpenRadius, &CC::setSharpenRadius), 1, 10);
      });
      common.group("posterization", property(&CC::getPosterizationOptions, &CC::setPosterizationOptions), [](auto& f) {
        using P = CC::PosterizationOptions;
        f("enabled", property(&P::isEnabled, &P::setEnabled));
        f("level", property(&P::getLevel, &P::setLevel), 2, 255);
        f("normalizationEnabled", property(&P::isNormalizationEnabled, &P::setNormalizationEnabled));
        f("forceBlackAndWhite", property(&P::isForceBlackAndWhite, &P::setForceBlackAndWhite));
      });
    });
    color.nested(property(&CP::blackWhiteOptions, &CP::setBlackWhiteOptions), [](auto& bw) {
      bw("savitzkyGolaySmoothing",
         property(&BW::isSavitzkyGolaySmoothingEnabled, &BW::setSavitzkyGolaySmoothingEnabled));
      bw("morphologicalSmoothing",
         property(&BW::isMorphologicalSmoothingEnabled, &BW::setMorphologicalSmoothingEnabled));
      // Read the active method at application time, after a possible binarizationMethod change.
      bw.nested(property([](const BW& b) { return b.values(); },
                         [](BW& b, const BW::MethodValues& values) { b.setValues(b.getBinarizationMethod(), values); }),
                [](auto& f) {
                  f("methodCoef", &BW::MethodValues::coef, -1000.0, 1000.0);
                  f("methodWindowSize", &BW::MethodValues::windowSize, BW::MIN_WINDOW_SIZE);
                });
      bw("lowerBound", property(&BW::getLowerBound, &BW::setLowerBound), 0, 255);
      bw("upperBound", property(&BW::getUpperBound, &BW::setUpperBound), 0, 255);
      bw("coloredDimming", property(&BW::getColoredDimming, &BW::setColoredDimming), BW::MIN_COLORED_DIMMING,
         BW::MAX_COLORED_DIMMING);
      bw.group("colorSegmenter",
               property([](const BW& b) -> const auto& { return b.segmenter(); },
                        [](BW& b, const BW::ColorSegmenterOptions& segmenter) { b.segmenter() = segmenter; }),
               [](auto& f) {
                 using S = output::BlackWhiteOptions::ColorSegmenterOptions;
                 f("enabled", &S::enabled);
                 f("noiseReduction", &S::noiseReduction, 0, 999);
                 f("redThresholdAdjustment", &S::redThresholdAdjustment, -99, 99);
                 f("greenThresholdAdjustment", &S::greenThresholdAdjustment, -99, 99);
                 f("blueThresholdAdjustment", &S::blueThresholdAdjustment, -99, 99);
                 f("posterize", &S::posterize);
                 f("kmeans", &S::kmeans);
                 f("kmeansColors", &S::kmeansColors, S::MIN_KMEANS_COLORS, S::MAX_KMEANS_COLORS);
                 f("kmeansBlackFixed", &S::kmeansBlackFixed);
               });
    });
  });
}
}  // namespace project_json
#endif
