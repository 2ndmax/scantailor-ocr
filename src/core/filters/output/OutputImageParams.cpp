// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputImageParams.h"

#include <foundation/Utils.h>

#include <cmath>

#include "XmlMarshaller.h"
#include "XmlUnmarshaller.h"

using namespace foundation;

namespace output {
OutputImageParams::OutputImageParams(const QSize& outImageSize,
                                     const QRect& contentRect,
                                     ImageTransformation xform,
                                     const Params& params,
                                     const OutputProcessingParams& processing)
    : m_size(outImageSize),
      m_contentRect(contentRect),
      m_cropArea(xform.resultingPreCropArea()),
      m_params(params),
      m_outputProcessingParams(processing) {
  // For historical reasons, we disregard post-cropping and post-scaling here.
  xform.setPostCropArea(QPolygonF());  // Resets post-scale as well.
  m_partialXform = xform.transform();
}

OutputImageParams::OutputImageParams(const QDomElement& el)
    : m_size(XmlUnmarshaller::size(el.namedItem("size").toElement())),
      m_contentRect(XmlUnmarshaller::rect(el.namedItem("content-rect").toElement())),
      m_cropArea(XmlUnmarshaller::polygonF(el.namedItem("crop-area").toElement())),
      m_partialXform(el.namedItem("partial-xform").toElement()),
      // Cache entries describe what was rendered. Keep raw DPI and level instead of
      // substituting the defaults used when loading editable page settings.
      m_params(Dpi(el.namedItem("dpi").toElement()),
               ColorParams(el.namedItem("color-params").toElement()),
               SplittingOptions(el.namedItem("splitting").toElement()),
               PictureShapeOptions(el.namedItem("picture-shape-options").toElement()),
               dewarping::DistortionModel(el.namedItem("distortion-model").toElement()),
               DepthPerception(el.attribute("depthPerception")),
               DewarpingOptions(el.namedItem("dewarping-options").toElement()),
               XmlUnmarshaller::number(el, "despeckleLevel")),
      m_outputProcessingParams(el.namedItem("processing-params").toElement()) {
  m_params.setBlackOnWhite(el.attribute("blackOnWhite", "1") != "0");
}

QDomElement OutputImageParams::toXml(QDomDocument& doc, const QString& name) const {
  XmlMarshaller marshaller(doc);

  QDomElement el(doc.createElement(name));
  el.appendChild(marshaller.size(m_size, "size"));
  el.appendChild(marshaller.rect(m_contentRect, "content-rect"));
  el.appendChild(marshaller.polygonF(m_cropArea, "crop-area"));
  el.appendChild(m_partialXform.toXml(doc, "partial-xform"));
  el.appendChild(m_params.outputDpi().toXml(doc, "dpi"));
  el.appendChild(m_params.colorParams().toXml(doc, "color-params"));
  el.appendChild(m_params.splittingOptions().toXml(doc, "splitting"));
  el.appendChild(m_params.pictureShapeOptions().toXml(doc, "picture-shape-options"));
  el.appendChild(m_params.distortionModel().toXml(doc, "distortion-model"));
  el.setAttribute("depthPerception", m_params.depthPerception().toString());
  el.appendChild(m_params.dewarpingOptions().toXml(doc, "dewarping-options"));
  el.setAttribute("despeckleLevel", Utils::doubleToString(m_params.despeckleLevel()));
  el.appendChild(m_outputProcessingParams.toXml(doc, "processing-params"));
  el.setAttribute("blackOnWhite", m_params.isBlackOnWhite() ? "1" : "0");
  return el;
}

namespace {
bool colorParamsMatch(const OutputOptions& a, const OutputOptions& b) {
  const ColorParams& first = a.colorParams;
  const ColorParams& second = b.colorParams;
  const ColorMode mode = first.colorMode();
  if (mode != second.colorMode() || first.colorCommonOptions() != second.colorCommonOptions()) {
    return false;
  }
  if (mode != BLACK_AND_WHITE && first.photoAdjustments() != second.photoAdjustments()) {
    return false;
  }
  if (mode == MIXED && a.splittingOptions != b.splittingOptions) {
    return false;
  }
  return mode == COLOR_GRAYSCALE
         || (a.despeckleLevel == b.despeckleLevel && first.blackWhiteOptions() == second.blackWhiteOptions());
}
}  // namespace

bool OutputImageParams::matches(const OutputImageParams& other) const {
  if (m_size != other.m_size || m_contentRect != other.m_contentRect || m_cropArea != other.m_cropArea
      || !m_partialXform.matches(other.m_partialXform)) {
    return false;
  }
  const OutputOptions& a = m_params.options();
  const OutputOptions& b = other.m_params.options();
  if (a.dpi != b.dpi || !colorParamsMatch(a, b) || a.pictureShapeOptions != b.pictureShapeOptions
      || a.dewarpingOptions != b.dewarpingOptions) {
    return false;
  }
  if (a.dewarpingOptions.dewarpingMode() != OFF
      && (!m_params.distortionModel().matches(other.m_params.distortionModel())
          || a.depthPerception.value() != b.depthPerception.value())) {
    return false;
  }
  return m_outputProcessingParams == other.m_outputProcessingParams
         && m_params.isBlackOnWhite() == other.m_params.isBlackOnWhite();
}

/*=============================== PartialXform =============================*/

OutputImageParams::PartialXform::PartialXform() : m_11(), m_12(), m_21(), m_22() {}

OutputImageParams::PartialXform::PartialXform(const QTransform& xform)
    : m_11(xform.m11()), m_12(xform.m12()), m_21(xform.m21()), m_22(xform.m22()) {}

OutputImageParams::PartialXform::PartialXform(const QDomElement& el)
    : m_11(el.namedItem("m11").toElement().text().toDouble()),
      m_12(el.namedItem("m12").toElement().text().toDouble()),
      m_21(el.namedItem("m21").toElement().text().toDouble()),
      m_22(el.namedItem("m22").toElement().text().toDouble()) {}

QDomElement OutputImageParams::PartialXform::toXml(QDomDocument& doc, const QString& name) const {
  XmlMarshaller marshaller(doc);

  QDomElement el(doc.createElement(name));
  el.appendChild(marshaller.string(Utils::doubleToString(m_11), "m11"));
  el.appendChild(marshaller.string(Utils::doubleToString(m_12), "m12"));
  el.appendChild(marshaller.string(Utils::doubleToString(m_21), "m21"));
  el.appendChild(marshaller.string(Utils::doubleToString(m_22), "m22"));
  return el;
}

bool OutputImageParams::PartialXform::matches(const PartialXform& other) const {
  return closeEnough(m_11, other.m_11) && closeEnough(m_12, other.m_12) && closeEnough(m_21, other.m_21)
         && closeEnough(m_22, other.m_22);
}

bool OutputImageParams::PartialXform::closeEnough(double v1, double v2) {
  return std::fabs(v1 - v2) < 0.0001;
}
}  // namespace output
