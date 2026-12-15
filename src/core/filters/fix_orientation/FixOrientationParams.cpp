// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "FixOrientationParams.h"

#include <OrthogonalRotation.h>

fix_orientation::FixOrientationParams::FixOrientationParams(const OrthogonalRotation& rotation)
    : imageRotation(rotation) {}

fix_orientation::FixOrientationParams::FixOrientationParams(const QDomElement& el)
    : imageRotation(el.namedItem("imageRotation").toElement()) {}

QDomElement fix_orientation::FixOrientationParams::toXml(QDomDocument& doc, const QString& name) const {
  QDomElement el(doc.createElement(name));
  el.appendChild(imageRotation.toXml(doc, "imageRotation"));
  return el;
}
