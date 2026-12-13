// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.
//
// Split Params (Issue #1): refactor into RotationParams and ObliqueParams as requested by Zvezdochiot;
// in the dev branch this is implemented (single <params> XML preserved for compatibility).

#ifndef SCANTAILOR_DESKEW_PARAMS_H_
#define SCANTAILOR_DESKEW_PARAMS_H_

#include <QString>
#include <algorithm>
#include <cmath>

#include "AutoManualMode.h"
#include "Dependencies.h"
#include "SkewDetection.h"

class QDomDocument;
class QDomElement;

namespace deskew {

/** The ranges of the Deskew panel; angles read from a project file are kept within them. */
inline constexpr double MAX_DESKEW_ANGLE_DEG = 45.0;
inline constexpr double MAX_OBLIQUE_ANGLE_DEG = 5.0;

/**
 * The angle in the attribute \p name of \p el, within -\p maxDeg..\p maxDeg; NaN and infinity become 0.
 * A damaged or hand-edited project file or profile may hold anything.
 */
double angleFromXml(const QDomElement& el, const QString& name, double maxDeg);

/**
 * The angle as a spin box shows it: in a usual geometric way, with positive angles going
 * counter-clockwise. Internally, angles go clockwise, because the Y axis points downwards in
 * computer graphics.
 */
inline double degreesToSpinBox(const double degrees) {
  return -degrees;
}

/** The internal angle of a value shown in a spin box; see degreesToSpinBox(). */
inline double spinBoxToDegrees(const double sbValue) {
  return -sbValue;
}

/** Rotation (deskew) angle, auto/manual mode and how the angle is found in auto mode. */
struct RotationParams {
  double angle = 0.0;
  AutoManualMode mode = MODE_AUTO;
  SkewDetection detection = DETECT_CONTENT;
};

/** Oblique (shear) angle in degrees and its own auto/manual mode (issue #117). */
struct ObliqueParams {
  double obliqueAngle = 0.0;
  AutoManualMode mode = MODE_AUTO;
};

class Params {
 public:
  void setDeskewAngle(double angle) { m_rotation.angle = angle; }
  void setObliqueAngle(double angle) { m_oblique.obliqueAngle = angle; }
  void setDependencies(const Dependencies& deps) { m_deps = deps; }
  void setMode(AutoManualMode mode) { m_rotation.mode = mode; }
  void setObliqueMode(AutoManualMode mode) { m_oblique.mode = mode; }
  void setDetection(SkewDetection detection) { m_rotation.detection = detection; }

  Params(double deskewAngleDeg,
         double obliqueDeg,
         const Dependencies& deps,
         AutoManualMode deskewMode,
         AutoManualMode obliqueMode,
         SkewDetection detection = DETECT_CONTENT);

  /**
   * \p legacyDetection is used when the element has no "detection" attribute. Projects saved
   * before it existed had one detection method for the whole project.
   */
  explicit Params(const QDomElement& deskewEl, SkewDetection legacyDetection = DETECT_CONTENT);

  ~Params();

  double deskewAngle() const { return m_rotation.angle; }

  double obliqueAngle() const { return m_oblique.obliqueAngle; }

  const Dependencies& dependencies() const { return m_deps; }

  AutoManualMode mode() const { return m_rotation.mode; }

  AutoManualMode obliqueMode() const { return m_oblique.mode; }

  SkewDetection detection() const { return m_rotation.detection; }

  /** Legacy (#114): true when oblique runs in automatic mode. */
  bool autoOblique() const { return m_oblique.mode == MODE_AUTO; }

  /**
   * Whether the page has to be measured again: the parameters were found on a different image
   * than \p deps describes, and at least one of the angles is automatic.
   */
  bool needsRemeasure(const Dependencies& deps) const;

  /**
   * \brief The parameters of a page after "Apply to..." from the current page.
   *
   * \param existing The parameters the page has, or null if it has none yet.
   * \param current The parameters of the current page; its dependencies are not used.
   * \param applyDeskew, applyOblique Which of the two angles (with mode) are applied.
   * \param isCurrentPage Whether the page is the current page itself.
   * \param defaultDetection The detection method of a page without parameters when only
   *        the oblique angle is applied.
   * \param defaultAutoOblique The oblique mode of a page without parameters when only
   *        the deskew angle is applied.
   */
  static Params mergedForApply(const Params* existing,
                               const Params& current,
                               bool applyDeskew,
                               bool applyOblique,
                               bool isCurrentPage,
                               SkewDetection defaultDetection,
                               bool defaultAutoOblique = true);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

 private:
  RotationParams m_rotation;
  ObliqueParams m_oblique;
  Dependencies m_deps;
};
}  // namespace deskew

#endif  // ifndef SCANTAILOR_DESKEW_PARAMS_H_
