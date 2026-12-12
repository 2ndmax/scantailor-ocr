// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTOPTIONS_H_
#define SCANTAILOR_OUTPUT_OUTPUTOPTIONS_H_

#include <Dpi.h>

#include <QDomDocument>
#include <QDomElement>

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
