// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SelectContentParams.h"

#include <AutoManualMode.h>
#include <foundation/Utils.h>

#include <QDomDocument>
#include <QDomElement>
#include <QSizeF>
#include <algorithm>
#include <cmath>

#include "DetectionOptions.h"
#include "XmlMarshaller.h"
#include "XmlUnmarshaller.h"

namespace select_content {
namespace {
QSizeF sanitizePageDetectionBox(const QSizeF& size) {
  const double w = std::isfinite(size.width()) ? std::max(0.0, size.width()) : 0.0;
  const double h = std::isfinite(size.height()) ? std::max(0.0, size.height()) : 0.0;
  return QSizeF(w, h);
}

QSizeF pageDetectionBoxFromXml(const QDomElement& el) {
  if (el.isNull()) {
    return QSizeF(0.0, 0.0);
  }
  return sanitizePageDetectionBox(XmlUnmarshaller::sizeF(el));
}
}  // namespace

SelectContentParams::SelectContentParams(const QSizeF& rectSize,
                                         bool contentDetect,
                                         AutoManualMode pageDetect,
                                         bool fineTune)
    : pageRectSize(rectSize),
      contentDetectEnabled(contentDetect),
      pageDetectMode(pageDetect),
      fineTuneCorners(fineTune) {}

SelectContentParams::SelectContentParams(const QDomElement& el)
    : pageRectSize(el.namedItem("pageRectSize").isNull()
                       ? QSizeF(210, 297)
                       : XmlUnmarshaller::sizeF(el.namedItem("pageRectSize").toElement())),
      contentDetectEnabled(el.attribute("contentDetectEnabled", "1") != "0"),
      pageDetectMode(stringToAutoManualMode(el.attribute("pageDetectMode", "disabled"))),
      fineTuneCorners(el.attribute("fineTuneCorners") == "1"),
      detectionOptions(el.namedItem("detection").toElement()),
      m_pageDetectionBox(pageDetectionBoxFromXml(el.namedItem("page-detection-box").toElement())),
      m_pageDetectionTolerance(XmlUnmarshaller::numberInRange(el, "pageDetectionTolerance", 0.0, 1.0, 0.1)) {}

QDomElement SelectContentParams::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.appendChild(XmlMarshaller(doc).sizeF(pageRectSize, "pageRectSize"));
  el.setAttribute("contentDetectEnabled", contentDetectEnabled ? "1" : "0");
  el.setAttribute("pageDetectMode", autoManualModeToString(pageDetectMode));
  el.setAttribute("fineTuneCorners", fineTuneCorners ? "1" : "0");
  el.setAttribute("pageDetectionTolerance", foundation::Utils::doubleToString(m_pageDetectionTolerance));
  QDomElement detectionEl(doc.createElement("detection"));
  detectionOptions.toXml(detectionEl);
  el.appendChild(detectionEl);
  if ((m_pageDetectionBox.width() > 0.0) || (m_pageDetectionBox.height() > 0.0)) {
    el.appendChild(XmlMarshaller(doc).sizeF(m_pageDetectionBox, "page-detection-box"));
  }
  return el;
}

bool SelectContentParams::operator==(const SelectContentParams& other) const {
  return (pageRectSize == other.pageRectSize) && (contentDetectEnabled == other.contentDetectEnabled)
         && (pageDetectMode == other.pageDetectMode) && (fineTuneCorners == other.fineTuneCorners)
         && (detectionOptions == other.detectionOptions) && (m_pageDetectionBox == other.m_pageDetectionBox)
         && (m_pageDetectionTolerance == other.m_pageDetectionTolerance);
}

bool SelectContentParams::operator!=(const SelectContentParams& other) const {
  return !(*this == other);
}

const QSizeF& SelectContentParams::getPageDetectionBox() const {
  return m_pageDetectionBox;
}

void SelectContentParams::setPageDetectionBox(const QSizeF& box) {
  m_pageDetectionBox = sanitizePageDetectionBox(box);
}

double SelectContentParams::getPageDetectionTolerance() const {
  return m_pageDetectionTolerance;
}

void SelectContentParams::setPageDetectionTolerance(double tolerance) {
  if (!std::isfinite(tolerance)) {
    tolerance = 0.1;
  }
  m_pageDetectionTolerance = std::clamp(tolerance, 0.0, 1.0);
}
}  // namespace select_content
