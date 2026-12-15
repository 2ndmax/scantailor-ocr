// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_UTILS_H_
#define SCANTAILOR_PAGE_LAYOUT_UTILS_H_

#include "OutputSizeOptions.h"
#include "Units.h"

namespace page_layout {
class PageLayoutParams;
}
class QPolygonF;
class QPointF;
class QSizeF;
class QRectF;
class Margins;
class ImageTransformation;
class Dpi;

namespace page_layout {
class Alignment;
class Params;

class Utils {
 public:
  Utils() = delete;

  /**
   * \brief Replace an empty content rectangle with a tiny centered one.
   *
   * If the content rectangle is empty (no content on the page), it
   * creates various problems for us. So, we replace it with a tiny
   * non-empty rectangle centered in the page's crop area, which
   * is retrieved from the ImageTransformation.
   */
  static QRectF adaptContentRect(const ImageTransformation& xform, const QRectF& contentRect);

  /**
   * \brief Calculates the physical size of a rectangle in a transformed space.
   */
  static QSizeF calcRectSizeMM(const ImageTransformation& xform, const QRectF& rect);

  /**
   * \brief Extend a rectangle transformed into a polygon with margins.
   *
   * The first edge of the polygon is considered to be the top edge, the
   * next one is right, and so on. The polygon must have 4 or 5 vertices
   * (unclosed vs closed polygon). It must have 90 degree angles and
   * must not be empty.
   */
  static void extendPolyRectWithMargins(QPolygonF& polyRect, const Margins& margins);

  /**
   * \brief Each margin divided by \p factor.
   *
   * The output enlarges the page rect by the scale factor, so margins that must keep their size
   * in the output are added divided by it.
   */
  static Margins marginsDividedBy(const Margins& margins, double factor);

  /**
   * \brief Calculates margins to extend hardSizeMm to aggregateHardSizeMm.
   *
   * \param hardSizeMm Source size in millimeters.
   * \param aggregateHardSizeMm Target size in millimeters.
   * \param alignment Determines how exactly to grow the size.
   * \return Non-negative margins that extend \p hardSizeMm to
   *         \p aggregateHardSizeMm.
   */
  static Margins calcSoftMarginsMM(const QSizeF& hardSizeMm,
                                   const QSizeF& aggregateHardSizeMm,
                                   const Alignment& alignment,
                                   const QRectF& contentRect,
                                   const QSizeF& contentSizeMm,
                                   const QRectF& pageRect);

  static Margins calcMarginsMM(const ImageTransformation& xform, const QRectF& pageRect, const QRectF& contentRect);

  /**
   * \brief Calculates the page rect (content + hard margins + soft margins)
   *
   * \param xform Transformations applied to image.
   * \param contentRectPhys Content rectangle in transformed coordinates.
   * \param params Margins, aligment and other parameters.
   * \param aggregateHardSizeMm Maximum width and height across all pages.
   * \return Page rectangle (as a polygon) in physical image coordinates.
   */
  static QPolygonF calcPageRectPhys(const ImageTransformation& xform,
                                    const QPolygonF& contentRectPhys,
                                    const Params& params,
                                    const QSizeF& aggregateHardSizeMm,
                                    const OutputSizeOptions& outputSizeOptions = OutputSizeOptions(),
                                    double* scaleFactor = nullptr);

  /**
   * \brief Applies the finalized page layout to \p xform before downstream output DPI scaling.
   *
   * \param xform Transformation in pre-layout virtual space; updated in place with the rounded
   *              post-crop area (in pixels) and, when different from 1.0, the post-scale factor.
   * \param contentRect Content rectangle in pre-layout virtual image coordinates.
   * \param params Finalized per-page layout parameters (margins and alignment in millimeters).
   * \param aggregateHardSizeMm Common page hard size across matched pages, in millimeters.
   * \param outputSizeOptions Project-wide target size and scaling limits.
   * \return The possibly adapted content polygon in physical image coordinates.
   */
  static QPolygonF applyPageLayout(ImageTransformation& xform,
                                   const QRectF& contentRect,
                                   const Params& params,
                                   const QSizeF& aggregateHardSizeMm,
                                   const OutputSizeOptions& outputSizeOptions);

  /**
   * \brief The factor the content of a page is scaled by to fit the output size.
   *
   * The one rule for the output (calcPageRectPhys()), the view and the options panel: a page
   * without content, that is an empty content size in \p params, is not scaled. Its content rect
   * is only a tiny stand-in (adaptContentRect()) that would be scaled up to the maximum.
   *
   * \param contentSizeMm The size of the content rect the page is laid out with.
   * \param hardMarginsMm, alignment The ones of \p params, or the ones being edited.
   */
  static double calcScaleFactor(const OutputSizeOptions& outputSizeOptions,
                                const Params& params,
                                const QSizeF& contentSizeMm,
                                const Margins& hardMarginsMm,
                                const Alignment& alignment,
                                const QSizeF& aggregateHardSizeMm);

  static QPolygonF shiftToRoundedOrigin(const QPolygonF& poly);

  static Params buildDefaultParams(const Dpi& dpi, const PageLayoutParams& defaultParams, Units units);

  /**
   * \brief The output size for a new project, from its start values.
   *
   * The target size is converted from the units of the start values to millimeters;
   * pixels refer to their output resolution.
   */
  static OutputSizeOptions buildDefaultOutputSizeOptions(const PageLayoutParams& defaultParams,
                                                         const Dpi& outputDpi,
                                                         Units units);

 private:
  static QPointF getRightUnitVector(const QPolygonF& polyRect);

  static QPointF getDownUnitVector(const QPolygonF& polyRect);
};
}  // namespace page_layout
#endif  // ifndef SCANTAILOR_PAGE_LAYOUT_UTILS_H_
