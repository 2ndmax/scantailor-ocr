// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DetectionOptions.h"

#include <QDomElement>
#include <QtGlobal>

namespace select_content {
DetectionOptions::DetectionOptions(const QDomElement& el) {
  field_schema::readXml(*this, el, fields);
}

void DetectionOptions::toXml(QDomElement& el) const {
  field_schema::writeXml(*this, el, fields);
}
}  // namespace select_content
