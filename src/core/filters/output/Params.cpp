// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Params.h"

namespace output {
Params::Params(const Dpi& dpi,
               const ColorParams& colorParams,
               const SplittingOptions& splittingOptions,
               const PictureShapeOptions& pictureShapeOptions,
               const dewarping::DistortionModel& distortionModel,
               const DepthPerception& depthPerception,
               const DewarpingOptions& dewarpingOptions,
               const double despeckleLevel)
    : m_options{dpi,           colorParams, splittingOptions, pictureShapeOptions, depthPerception, dewarpingOptions,
                despeckleLevel},
      m_distortionModel(distortionModel) {}

Params::Params(const QDomElement& el)
    : m_options(OutputOptions::fromXml(el, OutputOptions::Format::Page)),
      m_distortionModel(el.namedItem("distortion-model").toElement()),
      m_blackOnWhite(el.attribute("blackOnWhite", "1") != "0") {}

QDomElement Params::toXml(QDomDocument& doc, const QString& name) const {
  auto el = doc.createElement(name);
  el.appendChild(m_distortionModel.toXml(doc, "distortion-model"));
  m_options.writeXml(doc, el, OutputOptions::Format::Page);
  el.setAttribute("blackOnWhite", m_blackOnWhite ? "1" : "0");
  return el;
}
}  // namespace output
