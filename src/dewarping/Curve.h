// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DEWARPING_CURVE_H_
#define SCANTAILOR_DEWARPING_CURVE_H_

#include <QPointF>
#include <span>
#include <vector>

#include "XSpline.h"

class QDomDocument;
class QDomElement;
class QString;

namespace dewarping {
class Curve {
 public:
  Curve();

  explicit Curve(std::span<const QPointF> polyline);

  explicit Curve(const XSpline& xspline);

  explicit Curve(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  bool isValid() const;

  bool matches(const Curve& other) const;

  const XSpline& xspline() const { return m_xspline; }

  const std::vector<QPointF>& polyline() const { return m_polyline; }

  static bool splineHasLoops(const XSpline& spline);

 private:
  struct CloseEnough;

  static std::vector<QPointF> deserializePolyline(const QDomElement& el);

  static QDomElement serializePolyline(std::span<const QPointF> polyline, QDomDocument& doc, const QString& name);

  static XSpline deserializeXSpline(const QDomElement& el);

  static QDomElement serializeXSpline(const XSpline& xspline, QDomDocument& doc, const QString& name);

  static bool approxPolylineMatch(std::span<const QPointF> polyline1, std::span<const QPointF> polyline2);

  XSpline m_xspline;
  std::vector<QPointF> m_polyline;
};
}  // namespace dewarping
#endif  // ifndef SCANTAILOR_DEWARPING_CURVE_H_
