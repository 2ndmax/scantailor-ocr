// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DefaultOutputParams.h"

namespace output {
DefaultOutputParams::DefaultOutputParams(const Dpi& dpi,
                                         const ColorParams& colorParams,
                                         const SplittingOptions& splittingOptions,
                                         const PictureShapeOptions& pictureShapeOptions,
                                         const DepthPerception& depthPerception,
                                         const DewarpingOptions& dewarpingOptions,
                                         double despeckleLevel)
    : m_options{dpi, colorParams, splittingOptions, pictureShapeOptions, depthPerception, dewarpingOptions,
                despeckleLevel} {}

DefaultOutputParams::DefaultOutputParams(const QDomElement& el)
    : m_options(OutputOptions::fromXml(el, OutputOptions::Format::Profile)) {}

QDomElement DefaultOutputParams::toXml(QDomDocument& doc, const QString& name) const {
  auto el = doc.createElement(name);
  m_options.writeXml(doc, el, OutputOptions::Format::Profile);
  return el;
}
}  // namespace output
