// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTOPTIONS_H_
#define SCANTAILOR_OUTPUT_OUTPUTOPTIONS_H_

#include <Dpi.h>

#include <QDomDocument>
#include <QDomElement>
#include <optional>

#include "ColorParams.h"
#include "DepthPerception.h"
#include "DewarpingOptions.h"
#include "PictureShapeOptions.h"
#include "SplittingOptions.h"

namespace output {
// Shared by profile defaults and individual pages. Detection results belong to the page only.
struct OutputOptions {
  static constexpr int MIN_DPI = 72;
  static constexpr int MAX_UI_DPI = 1200;
  static constexpr int DEFAULT_DPI = 600;
  static constexpr double DEFAULT_DESPECKLE = 1.0;
  static constexpr double MAX_DESPECKLE = 10.0;
  static constexpr int DESPECKLE_TENTHS_SCALE = 10;
  static constexpr int MIN_UI_DESPECKLE_TENTHS = 5;
  static constexpr int MAX_UI_DESPECKLE_TENTHS = 35;
  static constexpr int UI_DESPECKLE_STEP_TENTHS = 1;
  static constexpr double MIN_UI_DESPECKLE = static_cast<double>(MIN_UI_DESPECKLE_TENTHS) / DESPECKLE_TENTHS_SCALE;
  static constexpr double MAX_UI_DESPECKLE = static_cast<double>(MAX_UI_DESPECKLE_TENTHS) / DESPECKLE_TENTHS_SCALE;
  static constexpr double UI_DESPECKLE_STEP = static_cast<double>(UI_DESPECKLE_STEP_TENTHS) / DESPECKLE_TENTHS_SCALE;

  enum class DespeckleInputStatus { Valid, OutOfRange, InvalidStep };
  static constexpr double despeckleLevelFromTenths(const int tenths) {
    return static_cast<double>(tenths) / DESPECKLE_TENTHS_SCALE;
  }
  static DespeckleInputStatus validateUiDespeckleLevel(double level, double* normalized = nullptr);
  static std::optional<double> normalizeUiDespeckleLevel(double level);

  Dpi dpi{DEFAULT_DPI, DEFAULT_DPI};
  ColorParams colorParams;
  SplittingOptions splittingOptions;
  PictureShapeOptions pictureShapeOptions;
  DepthPerception depthPerception;
  DewarpingOptions dewarpingOptions;
  double despeckleLevel = DEFAULT_DESPECKLE;

  enum class Format { Profile, Page };
  static Dpi readDpi(const QDomElement& el);
  static OutputOptions fromXml(const QDomElement& el, Format format);
  void writeXml(QDomDocument& doc, QDomElement& el, Format format) const;
};
}  // namespace output
#endif  // SCANTAILOR_OUTPUT_OUTPUTOPTIONS_H_
