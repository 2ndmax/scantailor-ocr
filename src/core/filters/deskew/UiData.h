// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_UIDATA_H_
#define SCANTAILOR_DESKEW_UIDATA_H_

#include "AutoManualMode.h"
#include "Dependencies.h"
#include "SkewDetection.h"

namespace deskew {
/**
 * What processing a page found, for the options panel to show.
 */
class UiData {
  // Member-wise copying is OK.
 public:
  UiData() = default;

  ~UiData() = default;

  void setEffectiveDeskewAngle(const double degrees) { m_effDeskewAngle = degrees; }

  double effectiveDeskewAngle() const { return m_effDeskewAngle; }

  void setEffectiveObliqueAngle(const double degrees) { m_effObliqueAngle = degrees; }

  double effectiveObliqueAngle() const { return m_effObliqueAngle; }

  void setDependencies(const Dependencies& deps) { m_deps = deps; }

  const Dependencies& dependencies() const { return m_deps; }

  void setMode(const AutoManualMode mode) { m_mode = mode; }

  AutoManualMode mode() const { return m_mode; }

  void setObliqueMode(const AutoManualMode mode) { m_obliqueMode = mode; }

  AutoManualMode obliqueMode() const { return m_obliqueMode; }

  void setDetection(const SkewDetection detection) { m_detection = detection; }

  SkewDetection detection() const { return m_detection; }

 private:
  double m_effDeskewAngle = 0.0;
  double m_effObliqueAngle = 0.0;
  Dependencies m_deps;
  AutoManualMode m_mode = MODE_AUTO;
  AutoManualMode m_obliqueMode = MODE_MANUAL;
  SkewDetection m_detection = DETECT_CONTENT;
};
}  // namespace deskew
#endif  // SCANTAILOR_DESKEW_UIDATA_H_
