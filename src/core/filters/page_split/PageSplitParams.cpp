// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageSplitParams.h"

#include <Qt>

#include <QDomDocument>
#include <QDomElement>

#include "LayoutType.h"
#include "SplitDetectionMethod.h"

namespace page_split {
PageSplitParams::PageSplitParams(LayoutType type) : layoutType(type) {}

PageSplitParams::PageSplitParams(const QDomElement& el)
    : layoutType(layoutTypeFromString(el.attribute("layoutType"))),
      pageOrder(el.attribute("pageOrder") == "RTL" ? Qt::RightToLeft : Qt::LeftToRight),
      detectionMethod(el.hasAttribute("detectionMethod")
                          ? splitDetectionMethodFromString(el.attribute("detectionMethod"))
                          : SPINE_LINE_DETECTION) {}

QDomElement PageSplitParams::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.setAttribute("layoutType", layoutTypeToString(layoutType));
  el.setAttribute("pageOrder", pageOrder == Qt::RightToLeft ? "RTL" : "LTR");
  el.setAttribute("detectionMethod", splitDetectionMethodToString(detectionMethod));
  return el;
}
}  // namespace page_split
