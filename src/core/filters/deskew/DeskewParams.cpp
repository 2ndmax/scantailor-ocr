// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DeskewParams.h"

#include <AutoManualMode.h>

#include <foundation/Utils.h>

#include <QDomDocument>
#include <QDomElement>

#include "Params.h"
#include "SkewDetection.h"
#include "Utils.h"

using namespace foundation;

namespace deskew {
DeskewParams::DeskewParams(const double angleDeg, const AutoManualMode deskewMode, const bool autoObliqueEnabled)
    : deskewAngleDeg(angleDeg), mode(deskewMode), autoOblique(autoObliqueEnabled) {}

DeskewParams::DeskewParams(const QDomElement& el)
    : deskewAngleDeg(angleFromXml(el, "deskewAngleDeg", MAX_DESKEW_ANGLE_DEG)),
      mode(stringToAutoManualMode(el.attribute("mode"))),
      autoOblique(el.attribute("autoOblique", "0") != "0"),
      detection(skewDetectionFromString(el.attribute("detection"), DETECT_CONTENT)) {}

QDomElement DeskewParams::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.setAttribute("deskewAngleDeg", foundation::Utils::doubleToString(deskewAngleDeg));
  el.setAttribute("mode", autoManualModeToString(mode));
  el.setAttribute("autoOblique", autoOblique ? "1" : "0");
  el.setAttribute("detection", skewDetectionToString(detection));
  return el;
}
}  // namespace deskew
