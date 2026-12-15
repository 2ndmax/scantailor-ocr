// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Utils.h"

#include <UnitsConverter.h>
#include "PageLayoutParams.h"
#include "Units.h"

#include <algorithm>
#include <cassert>
#include <cmath>

#include "Alignment.h"
#include "ImageTransformation.h"
#include "Margins.h"
#include "Params.h"

namespace page_layout {
QRectF Utils::adaptContentRect(const ImageTransformation& xform, const QRectF& contentRect) {
  if (!contentRect.isEmpty()) {
    return contentRect;
  }

  const QPointF center(xform.resultingRect().center());
  const QPointF delta(0.01, 0.01);
  return QRectF(center - delta, center + delta);
}

QSizeF Utils::calcRectSizeMM(const ImageTransformation& xform, const QRectF& rect) {
  const QTransform virtToMm(xform.transformBack() * UnitsConverter(xform.origDpi()).transform(PIXELS, MILLIMETRES));

  const QLineF horLine(rect.topLeft(), rect.topRight());
  const QLineF verLine(rect.topLeft(), rect.bottomLeft());

  const double width = virtToMm.map(horLine).length();
  const double height = virtToMm.map(verLine).length();
  return QSizeF(width, height);
}

Margins Utils::marginsDividedBy(const Margins& margins, const double factor) {
  return Margins(margins.left() / factor, margins.top() / factor, margins.right() / factor, margins.bottom() / factor);
}

void Utils::extendPolyRectWithMargins(QPolygonF& polyRect, const Margins& margins) {
  const QPointF downUv(getDownUnitVector(polyRect));
  const QPointF rightUv(getRightUnitVector(polyRect));

  // top-left
  polyRect[0] -= downUv * margins.top();
  polyRect[0] -= rightUv * margins.left();

  // top-right
  polyRect[1] -= downUv * margins.top();
  polyRect[1] += rightUv * margins.right();

  // bottom-right
  polyRect[2] += downUv * margins.bottom();
  polyRect[2] += rightUv * margins.right();

  // bottom-left
  polyRect[3] += downUv * margins.bottom();
  polyRect[3] -= rightUv * margins.left();

  if (polyRect.size() > 4) {
    assert(polyRect.size() == 5);
    // This polygon is closed: its last point repeats the first.
    polyRect[4] = polyRect[0];
  }
}

Margins Utils::calcMarginsMM(const ImageTransformation& xform, const QRectF& pageRect, const QRectF& contentRect) {
  if (contentRect.isEmpty()) {
    return Margins();
  }

  const QSizeF contentSizeMm(Utils::calcRectSizeMM(xform, contentRect));

  const QSizeF pageSizeMm(Utils::calcRectSizeMM(xform, pageRect));

  double widthMM = pageSizeMm.width() - contentSizeMm.width();
  double heightMM = pageSizeMm.height() - contentSizeMm.height();

  auto left = double(contentRect.left() - pageRect.left());
  auto right = double(pageRect.right() - contentRect.right());
  auto top = double(contentRect.top() - pageRect.top());
  auto bottom = double(pageRect.bottom() - contentRect.bottom());
  double hSpace = left + right;
  double vSpace = top + bottom;

  double lMM = (hSpace < 1.0) ? 0.0 : (left * widthMM / hSpace);
  double rMM = (hSpace < 1.0) ? 0.0 : (right * widthMM / hSpace);
  double tMM = (vSpace < 1.0) ? 0.0 : (top * heightMM / vSpace);
  double bMM = (vSpace < 1.0) ? 0.0 : (bottom * heightMM / vSpace);
  return Margins(lMM, tMM, rMM, bMM);
}

namespace {
enum class AxisAlign { START, CENTER, END, AUTO, ORIGINAL };

AxisAlign toAxisAlign(const Alignment::Horizontal h) {
  switch (h) {
    case Alignment::LEFT:
      return AxisAlign::START;
    case Alignment::HCENTER:
      return AxisAlign::CENTER;
    case Alignment::RIGHT:
      return AxisAlign::END;
    case Alignment::HAUTO:
      return AxisAlign::AUTO;
    case Alignment::HORIGINAL:
      return AxisAlign::ORIGINAL;
  }
  return AxisAlign::CENTER;
}

AxisAlign toAxisAlign(const Alignment::Vertical v) {
  switch (v) {
    case Alignment::TOP:
      return AxisAlign::START;
    case Alignment::VCENTER:
      return AxisAlign::CENTER;
    case Alignment::BOTTOM:
      return AxisAlign::END;
    case Alignment::VAUTO:
      return AxisAlign::AUTO;
    case Alignment::VORIGINAL:
      return AxisAlign::ORIGINAL;
  }
  return AxisAlign::CENTER;
}

std::pair<double, double> calcAxisSoftMarginsMM(const double hardLengthMm,
                                                const double aggregateHardLengthMm,
                                                const AxisAlign align,
                                                const double contentCenterOffsetPx,
                                                const double pageLengthPx,
                                                const bool hasOriginalGeometry) {
  const double delta = aggregateHardLengthMm - hardLengthMm;
  if (delta <= 0.0) {
    return {0.0, 0.0};
  }

  double origStart = 0.0;
  double origEnd = delta;
  if (hasOriginalGeometry) {
    origStart = ((contentCenterOffsetPx / pageLengthPx) * aggregateHardLengthMm) - (hardLengthMm / 2.0);
    origStart = qBound(0.0, origStart, delta);
    origEnd = delta - origStart;
  }

  AxisAlign resolved = align;
  if (resolved == AxisAlign::AUTO) {
    if (3 * origStart < origEnd) {
      resolved = AxisAlign::START;
    } else if (3 * origEnd < origStart) {
      resolved = AxisAlign::END;
    } else {
      resolved = AxisAlign::CENTER;
    }
  }

  switch (resolved) {
    case AxisAlign::START:
      return {0.0, delta};
    case AxisAlign::CENTER:
      return {0.5 * delta, 0.5 * delta};
    case AxisAlign::END:
      return {delta, 0.0};
    default:
      return {origStart, origEnd};
  }
}
}  // namespace

Margins Utils::calcSoftMarginsMM(const QSizeF& hardSizeMm,
                                 const QSizeF& aggregateHardSizeMm,
                                 const Alignment& alignment,
                                 const QRectF& contentRect,
                                 const QSizeF& contentSizeMm,
                                 const QRectF& pageRect) {
  if (alignment.isNull()) {
    // This means we are not aligning this page with others.
    return Margins();
  }

  const bool hasOriginalGeometry = !contentSizeMm.isEmpty() && !contentRect.isEmpty() && !pageRect.isEmpty();
  const auto [left, right]
      = calcAxisSoftMarginsMM(hardSizeMm.width(), aggregateHardSizeMm.width(), toAxisAlign(alignment.horizontal()),
                              contentRect.center().x() - pageRect.left(), pageRect.width(), hasOriginalGeometry);
  const auto [top, bottom]
      = calcAxisSoftMarginsMM(hardSizeMm.height(), aggregateHardSizeMm.height(), toAxisAlign(alignment.vertical()),
                              contentRect.center().y() - pageRect.top(), pageRect.height(), hasOriginalGeometry);
  return Margins(left, top, right, bottom);
}  // Utils::calcSoftMarginsMM

double Utils::calcScaleFactor(const OutputSizeOptions& outputSizeOptions,
                              const Params& params,
                              const QSizeF& contentSizeMm,
                              const Margins& hardMarginsMm,
                              const Alignment& alignment,
                              const QSizeF& aggregateHardSizeMm) {
  if (params.contentSizeMM().isEmpty()) {
    return 1.0;
  }
  return outputSizeOptions.scaleFactor(contentSizeMm, hardMarginsMm, alignment, aggregateHardSizeMm);
}

QPolygonF Utils::calcPageRectPhys(const ImageTransformation& xform,
                                  const QPolygonF& contentRectPhys,
                                  const Params& params,
                                  const QSizeF& aggregateHardSizeMm,
                                  const OutputSizeOptions& outputSizeOptions,
                                  double* scaleFactor) {
  const QTransform pixelsToMmTransform(UnitsConverter(xform.origDpi()).transform(PIXELS, MILLIMETRES));

  QPolygonF polyMm(pixelsToMmTransform.map(contentRectPhys));
  const QSizeF contentSizeMm(QLineF(polyMm[0], polyMm[1]).length(), QLineF(polyMm[0], polyMm[3]).length());
  const double factor = calcScaleFactor(outputSizeOptions, params, contentSizeMm, params.hardMarginsMM(),
                                        params.alignment(), aggregateHardSizeMm);
  if (scaleFactor) {
    *scaleFactor = factor;
  }

  if (factor == 1.0) {
    extendPolyRectWithMargins(polyMm, params.hardMarginsMM());

    const QSizeF hardSizeMm(QLineF(polyMm[0], polyMm[1]).length(), QLineF(polyMm[0], polyMm[3]).length());
    Margins softMarginsMm(calcSoftMarginsMM(hardSizeMm, outputSizeOptions.targetSizeMM(aggregateHardSizeMm),
                                            params.alignment(), params.contentRect(), params.contentSizeMM(),
                                            params.pageRect()));

    extendPolyRectWithMargins(polyMm, softMarginsMm);
    return pixelsToMmTransform.inverted().map(polyMm);
  }

  // The output enlarges the page rect by the factor (ImageTransformation::setPostScaleFactor()),
  // so the margins are added divided by it: the content is scaled, the margins keep their size.
  const Margins& hardMarginsMm = params.hardMarginsMM();
  const QSizeF scaledHardSizeMm(contentSizeMm.width() * factor + hardMarginsMm.left() + hardMarginsMm.right(),
                                contentSizeMm.height() * factor + hardMarginsMm.top() + hardMarginsMm.bottom());
  const Margins softMarginsMm(calcSoftMarginsMM(scaledHardSizeMm, outputSizeOptions.targetSizeMM(aggregateHardSizeMm),
                                                params.alignment(), params.contentRect(), params.contentSizeMM(),
                                                params.pageRect()));
  const Margins marginsMm(hardMarginsMm.left() + softMarginsMm.left(), hardMarginsMm.top() + softMarginsMm.top(),
                          hardMarginsMm.right() + softMarginsMm.right(),
                          hardMarginsMm.bottom() + softMarginsMm.bottom());
  extendPolyRectWithMargins(polyMm, marginsDividedBy(marginsMm, factor));
  return pixelsToMmTransform.inverted().map(polyMm);
}

QPolygonF Utils::applyPageLayout(ImageTransformation& xform,
                                 const QRectF& contentRect,
                                 const Params& params,
                                 const QSizeF& aggregateHardSizeMm,
                                 const OutputSizeOptions& outputSizeOptions) {
  const QRectF adaptedContentRect(adaptContentRect(xform, contentRect));
  const QPolygonF contentRectPhys(xform.transformBack().map(adaptedContentRect));
  double scaleFactor = 1.0;
  const QPolygonF pageRectPhys(
      calcPageRectPhys(xform, contentRectPhys, params, aggregateHardSizeMm, outputSizeOptions, &scaleFactor));

  xform.setPostCropArea(shiftToRoundedOrigin(xform.transform().map(pageRectPhys)));
  if (scaleFactor != 1.0) {
    xform.setPostScaleFactor(scaleFactor);
  }
  return contentRectPhys;
}

QPointF Utils::getRightUnitVector(const QPolygonF& polyRect) {
  const QPointF topLeft(polyRect[0]);
  const QPointF topRight(polyRect[1]);
  return QLineF(topLeft, topRight).unitVector().p2() - topLeft;
}

QPointF Utils::getDownUnitVector(const QPolygonF& polyRect) {
  const QPointF topLeft(polyRect[0]);
  const QPointF bottomLeft(polyRect[3]);
  return QLineF(topLeft, bottomLeft).unitVector().p2() - topLeft;
}

QPolygonF Utils::shiftToRoundedOrigin(const QPolygonF& poly) {
  const double x = poly.boundingRect().left();
  const double y = poly.boundingRect().top();
  const double shiftValueX = -(x - std::round(x));
  const double shiftValueY = -(y - std::round(y));
  return poly.translated(shiftValueX, shiftValueY);
}

Params Utils::buildDefaultParams(const Dpi& dpi, const PageLayoutParams& pageLayoutParams, Units units) {
  const UnitsConverter unitsConverter(dpi);

  const Margins& margins = pageLayoutParams.hardMargins;
  double leftMargin = margins.left();
  double topMargin = margins.top();
  double rightMargin = margins.right();
  double bottomMargin = margins.bottom();
  unitsConverter.convert(leftMargin, topMargin, units, MILLIMETRES);
  unitsConverter.convert(rightMargin, bottomMargin, units, MILLIMETRES);

  return Params(Margins(leftMargin, topMargin, rightMargin, bottomMargin), QRectF(), QRectF(), QSizeF(),
                pageLayoutParams.alignment, pageLayoutParams.autoMargins);
}

OutputSizeOptions Utils::buildDefaultOutputSizeOptions(const PageLayoutParams& pageLayoutParams,
                                                       const Dpi& outputDpi,
                                                       Units units) {
  OutputSizeOptions options(pageLayoutParams.outputSizeOptions);

  double width = options.targetSizeMM().width();
  double height = options.targetSizeMM().height();
  UnitsConverter(outputDpi).convert(width, height, units, MILLIMETRES);
  options.setTargetSizeMM(QSizeF(width, height));
  return options;
}
}  // namespace page_layout
