// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_ZONES_BASICSPLINEVISUALIZER_H_
#define SCANTAILOR_ZONES_BASICSPLINEVISUALIZER_H_

#include <QColor>
#include <QPen>
#include <QPolygonF>

#include "EditableSpline.h"
#include "NonCopyable.h"

class EditableZoneSet;
class QPainter;
class QTransform;

class BasicSplineVisualizer {
  DECLARE_NON_COPYABLE(BasicSplineVisualizer)

 public:
  BasicSplineVisualizer();

  virtual ~BasicSplineVisualizer() = default;

  QRgb solidColor() const { return m_solidColor; }

  QRgb highlightBrightColor() const { return m_highlightBrightColor; }

  QRgb highlightDarkColor() const { return m_highlightDarkColor; }

  void drawVertex(QPainter& painter, const QPointF& pt, const QColor& color);

  /**
   * \brief The outline of a spline without the two edges at \p vertex, in screen coordinates.
   *
   * It runs from the vertex after \p vertex to the one before it.
   */
  static QPolygonF screenPolylineSkipping(const SplineVertex::Ptr& vertex, const QTransform& toScreen);

  /**
   * \brief Highlights \p vertex: its two edges and the vertex itself, in the highlight colors.
   *
   * \p pen gives the line style; its color is replaced by the highlight color.
   */
  void drawHighlightedVertex(QPainter& painter, const QTransform& toScreen, const SplineVertex::Ptr& vertex, QPen pen);

  void drawSplines(QPainter& painter,
                   const QTransform& toScreen,
                   const EditableZoneSet& zones,
                   const EditableSpline::Ptr& skipSpline = {});

  virtual void drawSpline(QPainter& painter, const QTransform& toScreen, const EditableSpline::Ptr& spline);

  virtual void prepareForSpline(QPainter& painter, const EditableSpline::Ptr& spline);

  /** Like prepareForSpline(), for the zone being edited or under the mouse: one line level stronger. */
  void prepareForActiveSpline(QPainter& painter, const EditableSpline::Ptr& spline);

  /** The pen for the edges of the zone being edited or under the mouse. */
  QPen activePen() const;

 protected:
  QRgb m_solidColor;
  QRgb m_highlightBrightColor;
  QRgb m_highlightDarkColor;
  QPen m_pen;
};


#endif  // ifndef SCANTAILOR_ZONES_BASICSPLINEVISUALIZER_H_
