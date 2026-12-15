// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageLayoutParams.h"

#include <Margins.h>

#include <QDomDocument>
#include <QDomElement>

#include "Alignment.h"
#include "OutputSizeOptions.h"

namespace page_layout {
PageLayoutParams::PageLayoutParams(const Margins& margins, const Alignment& align, bool autoMarginsEnabled)
    : hardMargins(margins), alignment(align), autoMargins(autoMarginsEnabled) {}

PageLayoutParams::PageLayoutParams(const QDomElement& el)
    : hardMargins(el.namedItem("hardMargins").toElement()),
      alignment(el.namedItem("alignment").toElement()),
      autoMargins(el.attribute("autoMargins") == "1"),
      outputSizeOptions(el.namedItem("output-size").toElement()) {}

QDomElement PageLayoutParams::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.appendChild(hardMargins.toXml(doc, "hardMargins"));
  el.appendChild(alignment.toXml(doc, "alignment"));
  el.setAttribute("autoMargins", autoMargins ? "1" : "0");
  if (!outputSizeOptions.isDefault()) {
    el.appendChild(outputSizeOptions.toXml(doc, "output-size"));
  }
  return el;
}
}  // namespace page_layout
