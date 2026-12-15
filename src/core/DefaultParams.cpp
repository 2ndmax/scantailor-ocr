// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DefaultParams.h"

#include "Dpi.h"
#include "UnitsConverter.h"

DefaultParams::DefaultParams(const FixOrientationParams& fixOrientationParams,
                             const DeskewParams& deskewParams,
                             const PageSplitParams& pageSplitParams,
                             const SelectContentParams& selectContentParams,
                             const PageLayoutParams& pageLayoutParams,
                             const OutputParams& output)
    : fixOrientation(fixOrientationParams),
      deskew(deskewParams),
      pageSplit(pageSplitParams),
      selectContent(selectContentParams),
      pageLayout(pageLayoutParams),
      outputOptions(output) {}

DefaultParams::DefaultParams(const QDomElement& el)
    : fixOrientation(el.namedItem("fix-orientation-params").toElement()),
      deskew(el.namedItem("deskew-params").toElement()),
      pageSplit(el.namedItem("page-split-params").toElement()),
      selectContent(el.namedItem("select-content-params").toElement()),
      pageLayout(el.namedItem("page-layout-params").toElement()),
      outputOptions(output::OutputOptions::fromXml(el.namedItem("output-params").toElement(),
                                                   output::OutputOptions::Format::Profile)),
      units(unitsFromString(el.attribute("units"))),
      // Profiles from before these settings have none: the built-in defaults.
      processingOptions(el.namedItem("processing-options").toElement(), ProcessingOptions()) {}

QDomElement DefaultParams::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.appendChild(fixOrientation.toXml(doc, "fix-orientation-params"));
  el.appendChild(deskew.toXml(doc, "deskew-params"));
  el.appendChild(pageSplit.toXml(doc, "page-split-params"));
  el.appendChild(selectContent.toXml(doc, "select-content-params"));
  el.appendChild(pageLayout.toXml(doc, "page-layout-params"));
  QDomElement outputEl(doc.createElement("output-params"));
  outputOptions.writeXml(doc, outputEl, output::OutputOptions::Format::Profile);
  el.appendChild(outputEl);
  el.appendChild(processingOptions.toXml(doc, "processing-options"));
  el.setAttribute("units", unitsToString(units));
  return el;
}

Units DefaultParams::displayUnits(const Units profileUnits, const Units programUnits) {
  return ((profileUnits == PIXELS) || (programUnits == PIXELS)) ? profileUnits : programUnits;
}

DefaultParams DefaultParams::inUnits(const Units targetUnits) const {
  DefaultParams converted(*this);
  if ((targetUnits == units) || (units == PIXELS) || (targetUnits == PIXELS)) {
    return converted;
  }

  // Millimeters, centimeters and inches convert without a resolution.
  const UnitsConverter converter((Dpi()));
  const auto convert = [&](QSizeF size) {
    double width = size.width();
    double height = size.height();
    converter.convert(width, height, units, targetUnits);
    return QSizeF(width, height);
  };

  converted.selectContent.pageRectSize = convert(converted.selectContent.pageRectSize);
  const QSizeF& detectionBox = converted.selectContent.getPageDetectionBox();
  if ((detectionBox.width() > 0.0) || (detectionBox.height() > 0.0)) {
    converted.selectContent.setPageDetectionBox(convert(detectionBox));
  }

  const Margins& margins = converted.pageLayout.hardMargins;
  const QSizeF leftTop = convert(QSizeF(margins.left(), margins.top()));
  const QSizeF rightBottom = convert(QSizeF(margins.right(), margins.bottom()));
  converted.pageLayout.hardMargins
      = Margins(leftTop.width(), leftTop.height(), rightBottom.width(), rightBottom.height());
  converted.pageLayout.outputSizeOptions.setTargetSizeMM(
      convert(converted.pageLayout.outputSizeOptions.targetSizeMM()));

  converted.units = targetUnits;
  return converted;
}
