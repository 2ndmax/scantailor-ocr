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

SelectContentParams::SelectContentParams()
    : m_pageRectSize(QSizeF(210, 297)),
      m_contentDetectEnabled(true),
      m_pageDetectMode(MODE_DISABLED),
      m_fineTuneCorners(false) {}

SelectContentParams::SelectContentParams(const QSizeF& pageRectSize,
                                         bool contentDetectEnabled,
                                         AutoManualMode pageDetectMode,
                                         bool fineTuneCorners)
    : m_pageRectSize(pageRectSize),
      m_contentDetectEnabled(contentDetectEnabled),
      m_pageDetectMode(pageDetectMode),
      m_fineTuneCorners(fineTuneCorners) {}

SelectContentParams::SelectContentParams(const QDomElement& el)
    : m_pageRectSize(el.namedItem("pageRectSize").isNull()
                         ? QSizeF(210, 297)
                         : XmlUnmarshaller::sizeF(el.namedItem("pageRectSize").toElement())),
      m_contentDetectEnabled(el.attribute("contentDetectEnabled", "1") != "0"),
      m_pageDetectMode(stringToAutoManualMode(el.attribute("pageDetectMode", "disabled"))),
      m_fineTuneCorners(el.attribute("fineTuneCorners") == "1"),
      m_detectionOptions(el.namedItem("detection").toElement()),
      m_pageDetectionBox(pageDetectionBoxFromXml(el.namedItem("page-detection-box").toElement())),
      m_pageDetectionTolerance(XmlUnmarshaller::numberInRange(el, "pageDetectionTolerance", 0.0, 1.0, 0.1)) {}

QDomElement SelectContentParams::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.appendChild(XmlMarshaller(doc).sizeF(m_pageRectSize, "pageRectSize"));
  el.setAttribute("contentDetectEnabled", m_contentDetectEnabled ? "1" : "0");
  el.setAttribute("pageDetectMode", autoManualModeToString(m_pageDetectMode));
  el.setAttribute("fineTuneCorners", m_fineTuneCorners ? "1" : "0");
  el.setAttribute("pageDetectionTolerance", foundation::Utils::doubleToString(m_pageDetectionTolerance));
  QDomElement detectionEl(doc.createElement("detection"));
  m_detectionOptions.toXml(detectionEl);
  el.appendChild(detectionEl);
  if ((m_pageDetectionBox.width() > 0.0) || (m_pageDetectionBox.height() > 0.0)) {
    el.appendChild(XmlMarshaller(doc).sizeF(m_pageDetectionBox, "page-detection-box"));
  }
  return el;
}

bool SelectContentParams::operator==(const SelectContentParams& other) const {
  return (m_pageRectSize == other.m_pageRectSize) && (m_contentDetectEnabled == other.m_contentDetectEnabled)
         && (m_pageDetectMode == other.m_pageDetectMode) && (m_fineTuneCorners == other.m_fineTuneCorners)
         && (m_detectionOptions == other.m_detectionOptions) && (m_pageDetectionBox == other.m_pageDetectionBox)
         && (m_pageDetectionTolerance == other.m_pageDetectionTolerance);
}

bool SelectContentParams::operator!=(const SelectContentParams& other) const {
  return !(*this == other);
}

const QSizeF& SelectContentParams::getPageRectSize() const {
  return m_pageRectSize;
}

void SelectContentParams::setPageRectSize(const QSizeF& pageRectSize) {
  m_pageRectSize = pageRectSize;
}

bool SelectContentParams::isContentDetectEnabled() const {
  return m_contentDetectEnabled;
}

void SelectContentParams::setContentDetectEnabled(bool contentDetectEnabled) {
  m_contentDetectEnabled = contentDetectEnabled;
}

bool SelectContentParams::isFineTuneCorners() const {
  return m_fineTuneCorners;
}

void SelectContentParams::setFineTuneCorners(bool fineTuneCorners) {
  m_fineTuneCorners = fineTuneCorners;
}

AutoManualMode SelectContentParams::getPageDetectMode() const {
  return m_pageDetectMode;
}

void SelectContentParams::setPageDetectMode(AutoManualMode pageDetectMode) {
  m_pageDetectMode = pageDetectMode;
}

const DetectionOptions& SelectContentParams::getDetectionOptions() const {
  return m_detectionOptions;
}

void SelectContentParams::setDetectionOptions(const DetectionOptions& options) {
  m_detectionOptions = options;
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
