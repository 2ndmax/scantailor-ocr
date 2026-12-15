// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_DESKEWPARAMS_H_
#define SCANTAILOR_DESKEW_DESKEWPARAMS_H_

#include <AutoManualMode.h>

#include <QDomDocument>
#include <QDomElement>

#include "SkewDetection.h"

namespace deskew {
class DeskewParams {
 public:
  double deskewAngleDeg = 0.0;
  AutoManualMode mode = MODE_AUTO;
  bool autoOblique = false;
  SkewDetection detection = DETECT_CONTENT;

  DeskewParams() = default;

  explicit DeskewParams(double angleDeg, AutoManualMode deskewMode, bool autoObliqueEnabled = false);

  explicit DeskewParams(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;
};
}  // namespace deskew

#endif  // ifndef SCANTAILOR_DESKEW_DESKEWPARAMS_H_
