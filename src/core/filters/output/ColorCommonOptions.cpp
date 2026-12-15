// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ColorCommonOptions.h"

#include <QDomDocument>
#include <algorithm>
#include <tuple>

#include "XmlUnmarshaller.h"

namespace output {
namespace {
// A damaged radius can overflow filter arithmetic. Use the field default, not the nearest limit.
template <typename T>
void loadInRange(T& field, T value, T minimum, T maximum) {
  if (value >= minimum && value <= maximum) {
    field = value;
  }
}
}  // namespace

ColorCommonOptions::ColorCommonOptions(const QDomElement& el)
    : m_fillOffcut(el.attribute("fillOffcut") == "1"),
      m_fillOutsidePageBox(el.attribute("fillOutsidePageBox") == "1"),
      m_fillMargins(el.attribute("fillMargins") == "1"),
      m_normalizeIllumination(el.attribute("normalizeIlluminationColor") == "1"),
      // Absent in projects from other versions, which then keep color output.
      m_grayscaleOutput(el.attribute("grayscaleOutput") == "1"),
      m_fillingColor(parseFillingColor(el.attribute("fillingColor"))),
      m_posterizationOptions(el.namedItem("posterization-options").toElement()) {
  loadInRange(m_wienerCoef, XmlUnmarshaller::number(el, "wienerCoef"), 0.0, 1.0);
  loadInRange(m_wienerWindowSize, el.attribute("wienerWinSize").toInt(), 3, 99);
  loadInRange(m_subtractBackgroundCoef, XmlUnmarshaller::number(el, "subtractBgCoef"), 0.0, 1.0);
  loadInRange(m_subtractBackgroundRadius, el.attribute("subtractBgRadius").toInt(), 1, 300);
  m_subtractBackgroundWhite = el.attribute("subtractBgWhite") == "1";
  m_chromaDenoise = el.attribute("chromaDenoise") == "1";
  loadInRange(m_chromaRadius, el.attribute("chromaRadius").toInt(), 1, 10);
  bool ok = false;
  const int limit = el.attribute("chromaGrayLimit").toInt(&ok);
  if (ok) {
    m_chromaGrayLimit = std::clamp(limit, 0, 255);
  }
  // Tiny nonzero strengths make the KNN weights infinite. Zero keeps the filter off.
  loadInRange(m_knnCoef, XmlUnmarshaller::number(el, "knnCoef"), 0.01, 1.0);
  loadInRange(m_knnRadius, el.attribute("knnRadius").toInt(), 1, 20);
  loadInRange(m_sharpenCoef, XmlUnmarshaller::number(el, "sharpenCoef"), 0.0, 3.0);
  loadInRange(m_sharpenRadius, el.attribute("sharpenRadius").toInt(), 1, 10);
}

QDomElement ColorCommonOptions::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.setAttribute("fillMargins", m_fillMargins ? "1" : "0");
  el.setAttribute("fillOffcut", m_fillOffcut ? "1" : "0");
  el.setAttribute("fillOutsidePageBox", m_fillOutsidePageBox ? "1" : "0");
  el.setAttribute("normalizeIlluminationColor", m_normalizeIllumination ? "1" : "0");
  if (m_grayscaleOutput) {
    // Only written when set, so projects not using it contain nothing unknown to other versions.
    el.setAttribute("grayscaleOutput", "1");
  }
  el.setAttribute("fillingColor", formatFillingColor(m_fillingColor));
  el.appendChild(m_posterizationOptions.toXml(doc, "posterization-options"));
  el.setAttribute("wienerCoef", m_wienerCoef);
  el.setAttribute("wienerWinSize", m_wienerWindowSize);
  if (m_subtractBackgroundCoef > 0.0) {
    // Only written when on, like grayscaleOutput.
    el.setAttribute("subtractBgCoef", m_subtractBackgroundCoef);
    el.setAttribute("subtractBgRadius", m_subtractBackgroundRadius);
    if (m_subtractBackgroundWhite) {
      el.setAttribute("subtractBgWhite", "1");
    }
  }
  // The filters below are also only written when on.
  if (m_chromaDenoise) {
    el.setAttribute("chromaDenoise", "1");
    el.setAttribute("chromaRadius", m_chromaRadius);
    el.setAttribute("chromaGrayLimit", m_chromaGrayLimit);
  }
  if (m_knnCoef > 0.0) {
    el.setAttribute("knnCoef", m_knnCoef);
    el.setAttribute("knnRadius", m_knnRadius);
  }
  if (m_sharpenCoef > 0.0) {
    el.setAttribute("sharpenCoef", m_sharpenCoef);
    el.setAttribute("sharpenRadius", m_sharpenRadius);
  }
  return el;
}

bool ColorCommonOptions::operator==(const ColorCommonOptions& other) const {
  const auto fields = [](const ColorCommonOptions& o) {
    return std::tie(o.m_normalizeIllumination, o.m_grayscaleOutput, o.m_fillMargins, o.m_fillOffcut,
                    o.m_fillOutsidePageBox, o.m_fillingColor, o.m_posterizationOptions, o.m_wienerCoef,
                    o.m_wienerWindowSize, o.m_subtractBackgroundCoef, o.m_subtractBackgroundRadius,
                    o.m_subtractBackgroundWhite, o.m_chromaDenoise, o.m_chromaRadius, o.m_chromaGrayLimit, o.m_knnCoef,
                    o.m_knnRadius, o.m_sharpenCoef, o.m_sharpenRadius);
  };
  return fields(*this) == fields(other);
}

FillingColor ColorCommonOptions::parseFillingColor(const QString& str) {
  if (str == "white") {
    return FILL_WHITE;
  } else if (str == "black") {
    return FILL_BLACK;
  } else {
    return FILL_BACKGROUND;
  }
}

QString ColorCommonOptions::formatFillingColor(FillingColor type) {
  switch (type) {
    case FILL_WHITE:
      return "white";
    case FILL_BLACK:
      return "black";
    case FILL_BACKGROUND:
      return "background";
  }
  return {};
}

ColorCommonOptions::PosterizationOptions::PosterizationOptions(const QDomElement& el)
    : m_isEnabled(el.attribute("enabled") == "1"),
      m_isNormalizationEnabled(el.attribute("normalizationEnabled") == "1"),
      m_forceBlackAndWhite(el.attribute("forceBlackAndWhite") == "1") {
  // The posterizer rejects values outside the range allowed by the options panel.
  loadInRange(m_level, el.attribute("level").toInt(), 2, 255);
}

QDomElement ColorCommonOptions::PosterizationOptions::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.setAttribute("enabled", m_isEnabled ? "1" : "0");
  el.setAttribute("level", m_level);
  el.setAttribute("normalizationEnabled", m_isNormalizationEnabled ? "1" : "0");
  el.setAttribute("forceBlackAndWhite", m_forceBlackAndWhite ? "1" : "0");
  return el;
}

bool ColorCommonOptions::PosterizationOptions::operator==(const ColorCommonOptions::PosterizationOptions& other) const {
  return (m_isEnabled == other.m_isEnabled) && (m_level == other.m_level)
         && (m_isNormalizationEnabled == other.m_isNormalizationEnabled)
         && (m_forceBlackAndWhite == other.m_forceBlackAndWhite);
}

}  // namespace output
