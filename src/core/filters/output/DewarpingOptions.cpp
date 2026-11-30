// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DewarpingOptions.h"

#include <foundation/Utils.h>

#include <cassert>

#include "XmlUnmarshaller.h"

using namespace foundation;

namespace output {
DewarpingOptions::DewarpingOptions(DewarpingMode mode, bool needPostDeskew)
    : m_mode(mode),
      m_needPostDeskew(needPostDeskew),
      m_postDeskewAngle(0.0),
      m_evenOutLetterWidths(false),
      m_noModelFound(false) {}

DewarpingOptions::DewarpingOptions(const QDomElement& el)
    : m_mode(parseDewarpingMode(el.attribute("mode"))),
      m_needPostDeskew(el.attribute("postDeskew", "1") == "1"),
      m_postDeskewAngle(XmlUnmarshaller::number(el, "postDeskewAngle")),
      // Absent in projects from other versions, where it is then off.
      m_evenOutLetterWidths(el.attribute("evenOutLetterWidths") == "1"),
      m_noModelFound(el.attribute("noModelFound") == "1") {}

QDomElement DewarpingOptions::toXml(QDomDocument& doc, const QString& name, const bool includeResults) const {
  QDomElement el(doc.createElement(name));
  el.setAttribute("mode", formatDewarpingMode(m_mode));
  el.setAttribute("postDeskew", m_needPostDeskew ? "1" : "0");
  if (includeResults) {
    el.setAttribute("postDeskewAngle", Utils::doubleToString(m_postDeskewAngle));
  }
  if (m_evenOutLetterWidths) {
    // Only written when on, so projects not using it contain nothing unknown to other versions.
    el.setAttribute("evenOutLetterWidths", "1");
  }
  if (includeResults && m_noModelFound) {
    // Only written for such pages, for the same reason.
    el.setAttribute("noModelFound", "1");
  }
  return el;
}

bool DewarpingOptions::operator==(const DewarpingOptions& other) const {
  return (m_mode == other.m_mode) && (m_needPostDeskew == other.m_needPostDeskew)
         && (m_evenOutLetterWidths == other.m_evenOutLetterWidths);
}

bool DewarpingOptions::operator!=(const DewarpingOptions& other) const {
  return !(*this == other);
}

DewarpingMode DewarpingOptions::parseDewarpingMode(const QString& str) {
  if (str == "auto") {
    return AUTO;
  } else if (str == "manual") {
    return MANUAL;
  } else if (str == "marginal") {
    return MARGINAL;
  } else if (str == "trapezoid") {
    return TRAPEZOID;
  } else {
    return OFF;
  }
}

QString DewarpingOptions::formatDewarpingMode(DewarpingMode mode) {
  switch (mode) {
    case OFF:
      return "off";
    case AUTO:
      return "auto";
    case MANUAL:
      return "manual";
    case MARGINAL:
      return "marginal";
    case TRAPEZOID:
      return "trapezoid";
  }

  assert(!"Unreachable");
  return QString();
}
}  // namespace output
