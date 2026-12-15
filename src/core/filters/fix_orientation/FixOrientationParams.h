// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FIX_ORIENTATION_FIXORIENTATIONPARAMS_H_
#define SCANTAILOR_FIX_ORIENTATION_FIXORIENTATIONPARAMS_H_

#include <OrthogonalRotation.h>

#include <QDomDocument>
#include <QDomElement>

namespace fix_orientation {
class FixOrientationParams {
 public:
  OrthogonalRotation imageRotation;

  FixOrientationParams() = default;

  explicit FixOrientationParams(const OrthogonalRotation& rotation);

  explicit FixOrientationParams(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;
};
}  // namespace fix_orientation

#endif  // ifndef SCANTAILOR_FIX_ORIENTATION_FIXORIENTATIONPARAMS_H_
