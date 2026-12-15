// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <Dpi.h>
#include <ImageTransformation.h>
#include <Margins.h>
#include <OrthogonalRotation.h>
#include <filters/page_layout/Alignment.h>
#include <filters/page_layout/OutputSizeOptions.h>
#include <filters/page_layout/Params.h>
#include <filters/page_layout/Utils.h>

#include <QDomDocument>
#include <QPolygonF>
#include <boost/test/unit_test.hpp>
#include <cmath>

namespace Tests {
using namespace page_layout;

namespace {
// Content 100 x 150 mm with 10 mm margins all around: 120 x 170 mm.
const QSizeF CONTENT_MM(100, 150);
const Margins MARGINS_MM(10, 10, 10, 10);

Alignment filling() {
  return Alignment(Alignment::VCENTER, Alignment::HCENTER);
}

Alignment scaling() {
  Alignment alignment(Alignment::VCENTER, Alignment::HCENTER);
  alignment.setScaleToFit(true);
  return alignment;
}

OutputSizeOptions ownTarget(const QSizeF& sizeMm) {
  OutputSizeOptions options;
  options.setOwnTargetSize(true);
  options.setTargetSizeMM(sizeMm);
  return options;
}

double factor(const Alignment& alignment, const QSizeF& commonMm, const OutputSizeOptions& options) {
  return options.scaleFactor(CONTENT_MM, MARGINS_MM, alignment, commonMm);
}
}  // namespace

BOOST_AUTO_TEST_SUITE(OutputSizeTestSuite)

BOOST_AUTO_TEST_CASE(pages_not_matched_are_never_scaled) {
  Alignment off;
  off.setNull(true);
  BOOST_CHECK_EQUAL(factor(off, QSizeF(300, 400), OutputSizeOptions()), 1.0);
  BOOST_CHECK_EQUAL(factor(off, QSizeF(60, 80), ownTarget(QSizeF(60, 80))), 1.0);
}

BOOST_AUTO_TEST_CASE(filling_without_own_target_is_as_before) {
  // The common size is never smaller than a matched page; and even if it were, nothing is scaled.
  BOOST_CHECK_EQUAL(factor(filling(), QSizeF(200, 300), OutputSizeOptions()), 1.0);
  BOOST_CHECK_EQUAL(factor(filling(), QSizeF(110, 160), OutputSizeOptions()), 1.0);
}

BOOST_AUTO_TEST_CASE(filling_reduces_to_a_smaller_own_target_only) {
  BOOST_CHECK_EQUAL(factor(filling(), QSizeF(120, 170), ownTarget(QSizeF(200, 300))), 1.0);
  // 90 / 100 and 140 / 150: the smaller one.
  BOOST_CHECK_CLOSE(factor(filling(), QSizeF(120, 170), ownTarget(QSizeF(110, 160))), 0.9, 1e-9);
  // Not below the limit (50 %).
  BOOST_CHECK_CLOSE(factor(filling(), QSizeF(120, 170), ownTarget(QSizeF(40, 60))), 0.5, 1e-9);
}

BOOST_AUTO_TEST_CASE(scaling_enlarges_and_reduces_within_the_limits) {
  // 140 / 100 and 210 / 150.
  BOOST_CHECK_CLOSE(factor(scaling(), QSizeF(160, 230), OutputSizeOptions()), 1.4, 1e-9);
  // 200 / 100 and 300 / 150: limited to 150 %.
  BOOST_CHECK_CLOSE(factor(scaling(), QSizeF(220, 320), OutputSizeOptions()), 1.5, 1e-9);
  BOOST_CHECK_CLOSE(factor(scaling(), QSizeF(120, 170), ownTarget(QSizeF(110, 160))), 0.9, 1e-9);

  OutputSizeOptions limits;
  limits.setMaxEnlargePercent(120);
  BOOST_CHECK_CLOSE(factor(scaling(), QSizeF(160, 230), limits), 1.2, 1e-9);
}

BOOST_AUTO_TEST_CASE(the_largest_page_is_not_scaled_by_a_rounding_error) {
  BOOST_CHECK_EQUAL(factor(scaling(), QSizeF(120 + 1e-9, 170), OutputSizeOptions()), 1.0);
}

BOOST_AUTO_TEST_CASE(scaled_page_has_the_target_size_and_unchanged_margins) {
  // 254 dpi: 10 pixels per millimeter.
  const Dpi dpi(254, 254);
  const ImageTransformation xform(QRectF(0, 0, 3000, 4000), dpi);
  const QPolygonF contentRectPhys(QRectF(500, 500, 1000, 1500));
  const Params params(MARGINS_MM, QRectF(), QRectF(), CONTENT_MM, scaling(), false);

  double scale = 0;
  const QPolygonF pageRectPhys(
      Utils::calcPageRectPhys(xform, contentRectPhys, params, QSizeF(160, 230), OutputSizeOptions(), &scale));
  BOOST_REQUIRE_CLOSE(scale, 1.4, 1e-9);

  ImageTransformation newXform(xform);
  newXform.setPostCropArea(newXform.transform().map(pageRectPhys));
  newXform.setPostScaleFactor(scale);
  newXform.postScaleToDpi(dpi);

  // The output page is 160 x 230 mm, the content 140 x 210 mm: the margins stay 10 mm.
  BOOST_CHECK_CLOSE(newXform.resultingRect().width(), 1600.0, 1e-6);
  BOOST_CHECK_CLOSE(newXform.resultingRect().height(), 2300.0, 1e-6);
  const QRectF contentOut(newXform.transform().map(contentRectPhys).boundingRect());
  BOOST_CHECK_CLOSE(contentOut.width(), 1400.0, 1e-6);
  BOOST_CHECK_CLOSE(contentOut.left() - newXform.resultingRect().left(), 100.0, 1e-6);
}

BOOST_AUTO_TEST_CASE(margins_divided_by_the_scale_factor) {
  const Margins divided = Utils::marginsDividedBy(Margins(10, 20, 30, 40), 2.0);
  BOOST_CHECK_EQUAL(divided.left(), 5.0);
  BOOST_CHECK_EQUAL(divided.top(), 10.0);
  BOOST_CHECK_EQUAL(divided.right(), 15.0);
  BOOST_CHECK_EQUAL(divided.bottom(), 20.0);
}

BOOST_AUTO_TEST_CASE(page_without_content_is_not_scaled) {
  const Dpi dpi(254, 254);
  const ImageTransformation xform(QRectF(0, 0, 3000, 4000), dpi);
  // The stand-in rect of Utils::adaptContentRect() for a page without content.
  const QPolygonF contentRectPhys(QRectF(1499.99, 1999.99, 0.02, 0.02));
  const Params params(MARGINS_MM, QRectF(), QRectF(), QSizeF(0, 0), scaling(), false);

  double scale = 0;
  const QPolygonF pageRectPhys(
      Utils::calcPageRectPhys(xform, contentRectPhys, params, QSizeF(160, 230), OutputSizeOptions(), &scale));
  BOOST_CHECK_EQUAL(scale, 1.0);
  // The page still has the common size.
  const QRectF pageRect(pageRectPhys.boundingRect());
  BOOST_CHECK_CLOSE(pageRect.width(), 1600.0, 1e-6);
  BOOST_CHECK_CLOSE(pageRect.height(), 2300.0, 1e-6);
}

BOOST_AUTO_TEST_CASE(only_the_stored_content_size_decides_whether_a_page_has_content) {
  // The view and the options panel pass other sizes than the output; the rule is the same for all.
  const QSizeF standInMm(0.002, 0.002);
  const Params noContent(MARGINS_MM, QRectF(), QRectF(), QSizeF(0, 0), scaling(), false);
  BOOST_CHECK_EQUAL(
      Utils::calcScaleFactor(OutputSizeOptions(), noContent, standInMm, MARGINS_MM, scaling(), QSizeF(160, 230)), 1.0);

  // Tiny content is still content: scaled up to the maximum enlargement, as in the output.
  const Params tinyContent(MARGINS_MM, QRectF(), QRectF(), standInMm, scaling(), false);
  BOOST_CHECK_GT(
      Utils::calcScaleFactor(OutputSizeOptions(), tinyContent, standInMm, MARGINS_MM, scaling(), QSizeF(160, 230)),
      1.0);
}

BOOST_AUTO_TEST_CASE(options_and_alignment_are_stored_only_when_used) {
  QDomDocument doc;
  BOOST_CHECK(OutputSizeOptions().isDefault());
  BOOST_CHECK(!filling().toXml(doc, "alignment").hasAttribute("scale"));

  OutputSizeOptions options = ownTarget(QSizeF(148.5, 210));
  options.setMaxEnlargePercent(130);
  options.setMinReducePercent(70);
  BOOST_CHECK(OutputSizeOptions(options.toXml(doc, "output-size")) == options);
  BOOST_CHECK(OutputSizeOptions(QDomElement()) == OutputSizeOptions());

  const Alignment restored(scaling().toXml(doc, "alignment"));
  BOOST_CHECK(restored == scaling());
  BOOST_CHECK(restored.isScaleToFit());
}

// A target size from a damaged project file: NaN passed the check for an empty size and became
// the scale factor of the page (found by fuzz_project_geometry). It is read within the range of
// the Margins step, 0 to 99999 mm.
BOOST_AUTO_TEST_CASE(invalid_target_sizes_from_xml_are_limited) {
  QDomDocument doc;
  QDomElement el = doc.createElement("output-size");
  el.setAttribute("ownTarget", "1");
  el.setAttribute("width", "nan");
  el.setAttribute("height", "1e308");
  BOOST_CHECK(OutputSizeOptions(el).targetSizeMM() == QSizeF(0, 99999));
  el.setAttribute("width", "-inf");
  el.setAttribute("height", "-3");
  BOOST_CHECK(OutputSizeOptions(el).targetSizeMM() == QSizeF(0, 0));
  // An empty own target size means the common size, as for a page without one.
  BOOST_CHECK_EQUAL(factor(scaling(), QSizeF(210, 297), OutputSizeOptions(el)),
                    factor(scaling(), QSizeF(210, 297), OutputSizeOptions()));
}

BOOST_AUTO_TEST_CASE(margins_keep_a_closed_polygon_closed) {
  QPolygonF poly(QRectF(0, 0, 100, 150));  // Five points, the last one repeats the first.
  BOOST_REQUIRE_EQUAL(poly.size(), 5);

  Utils::extendPolyRectWithMargins(poly, MARGINS_MM);

  BOOST_CHECK(poly.isClosed());
  BOOST_CHECK(poly[0] == QPointF(-10, -10));
}

BOOST_AUTO_TEST_CASE(apply_page_layout_handles_scaling_empty_and_non_axis_aligned_transforms) {
  // 1. Axis-aligned cases at 254 DPI (10 px/mm): factor 1.0 with asymmetric margins,
  //    enlargement 1.4, reduction 0.9, and empty content rect.
  const Dpi dpi254(254, 254);
  const ImageTransformation baseXform(QRectF(0, 0, 3000, 4000), dpi254);
  const QRectF contentRect(500, 500, 1000, 1500);

  // (a) Factor 1.0, asymmetric margins (12, 7, 18, 13) -> 1300 x 1700 px
  {
    ImageTransformation xform(baseXform);
    const Params params(Margins(12, 7, 18, 13), QRectF(), QRectF(), CONTENT_MM, filling(), false);
    const QPolygonF contentPhys
        = Utils::applyPageLayout(xform, contentRect, params, QSizeF(130, 170), OutputSizeOptions());

    BOOST_CHECK_EQUAL(xform.postScaleFactor(), 1.0);
    BOOST_CHECK(xform.preScaledDpi() == dpi254);
    BOOST_REQUIRE_EQUAL(contentPhys.size(), 5);
    BOOST_CHECK(contentPhys.isClosed());
    BOOST_CHECK(contentPhys == QPolygonF(contentRect));
    BOOST_CHECK_EQUAL(xform.resultingRect().width(), 1300.0);
    BOOST_CHECK_EQUAL(xform.resultingRect().height(), 1700.0);
    const QRectF mappedContent = xform.transform().map(contentPhys).boundingRect();
    BOOST_CHECK_EQUAL(mappedContent.left(), 120.0);
    BOOST_CHECK_EQUAL(mappedContent.top(), 70.0);
    BOOST_CHECK_EQUAL(mappedContent.width(), 1000.0);
    BOOST_CHECK_EQUAL(mappedContent.height(), 1500.0);
  }

  // (b) Enlargement factor 1.4 -> 1600 x 2300 px after DPI, content 1400 x 2100 px with 100 px margins
  {
    ImageTransformation xform(baseXform);
    const Params params(MARGINS_MM, QRectF(), QRectF(), CONTENT_MM, scaling(), false);
    const QPolygonF contentPhys
        = Utils::applyPageLayout(xform, contentRect, params, QSizeF(160, 230), OutputSizeOptions());

    BOOST_CHECK_CLOSE(xform.postScaleFactor(), 1.4, 1e-9);
    xform.postScaleToDpi(dpi254);
    BOOST_CHECK_CLOSE(xform.resultingRect().width(), 1600.0, 1e-6);
    BOOST_CHECK_CLOSE(xform.resultingRect().height(), 2300.0, 1e-6);
    // shiftToRoundedOrigin runs before post-scale (step 4 -> 5):
    // 500 - (100 / 1.4) = 428.5714... rounds to 429, so mapped content starts at (500 - 429) * 1.4 = 99.4.
    const QRectF mappedContent = xform.transform().map(contentPhys).boundingRect();
    BOOST_CHECK_CLOSE(mappedContent.width(), 1400.0, 1e-6);
    BOOST_CHECK_CLOSE(mappedContent.height(), 2100.0, 1e-6);
    BOOST_CHECK_CLOSE(mappedContent.left(), 99.4, 1e-6);
    BOOST_CHECK_CLOSE(mappedContent.top(), 99.4, 1e-6);
  }

  // (c) Reduction factor 0.9 with ownTarget (110, 160) -> 1100 x 1600 px, content 900 x 1350 px
  {
    ImageTransformation xform(baseXform);
    const Params params(MARGINS_MM, QRectF(), QRectF(), CONTENT_MM, scaling(), false);
    const QPolygonF contentPhys
        = Utils::applyPageLayout(xform, contentRect, params, QSizeF(200, 300), ownTarget(QSizeF(110, 160)));

    BOOST_CHECK_CLOSE(xform.postScaleFactor(), 0.9, 1e-9);
    xform.postScaleToDpi(dpi254);
    BOOST_CHECK_CLOSE(xform.resultingRect().width(), 1100.0, 1e-6);
    BOOST_CHECK_CLOSE(xform.resultingRect().height(), 1600.0, 1e-6);
    const QRectF mappedContent = xform.transform().map(contentPhys).boundingRect();
    BOOST_CHECK_CLOSE(mappedContent.width(), 900.0, 1e-6);
    BOOST_CHECK_CLOSE(mappedContent.height(), 1350.0, 1e-6);
  }

  // (d) Empty content rect -> stand-in 0.02x0.02 centered physical polygon, factor 1.0, outer 1600 x 2300 px
  {
    ImageTransformation xform(baseXform);
    const Params params(MARGINS_MM, QRectF(), QRectF(), QSizeF(0.0, 0.0), scaling(), false);
    const QPolygonF contentPhys
        = Utils::applyPageLayout(xform, QRectF(), params, QSizeF(160, 230), OutputSizeOptions());

    BOOST_CHECK_EQUAL(xform.postScaleFactor(), 1.0);
    BOOST_REQUIRE_EQUAL(contentPhys.size(), 5);
    BOOST_CHECK_CLOSE(contentPhys.boundingRect().width(), 0.02, 1e-9);
    BOOST_CHECK_CLOSE(contentPhys.boundingRect().height(), 0.02, 1e-9);
    BOOST_CHECK_CLOSE(contentPhys.boundingRect().center().x(), 1500.0, 1e-9);
    BOOST_CHECK_CLOSE(contentPhys.boundingRect().center().y(), 2000.0, 1e-9);
    BOOST_CHECK_CLOSE(xform.resultingRect().width(), 1600.0, 1e-6);
    BOOST_CHECK_CLOSE(xform.resultingRect().height(), 2300.0, 1e-6);
  }

  // 2. Non-axis-aligned transform with fractional pre-crop origin: preRotation 90°, postRotation 3.25°, oblique -1.1°.
  {
    ImageTransformation preXform(QRectF(0, 0, 2000, 3000), Dpi(300, 300));
    OrthogonalRotation rot90;
    rot90.nextClockwiseDirection();
    preXform.setPreRotation(rot90);
    preXform.setPreCropArea(QPolygonF(QRectF(10.35, 20.65, 2100.75, 1450.25)));
    preXform.setPostRotation(3.25);
    preXform.setPostOblique(-1.1);

    const QRectF skewedContent(120.4, 85.7, 1400.0, 1050.0);
    const QSizeF contentMm = Utils::calcRectSizeMM(preXform, skewedContent);
    const Margins asymMargins(12.5, 6.25, 17.75, 9.5);
    const Params params(asymMargins, skewedContent, preXform.resultingRect(), contentMm, scaling(), false);
    const QSizeF targetMm(contentMm.width() * 1.15 + asymMargins.left() + asymMargins.right(),
                          contentMm.height() * 1.15 + asymMargins.top() + asymMargins.bottom());

    ImageTransformation xform(preXform);
    const QPolygonF contentPhys = Utils::applyPageLayout(xform, skewedContent, params, targetMm, ownTarget(targetMm));

    BOOST_CHECK_CLOSE(xform.postScaleFactor(), 1.15, 1e-9);
    BOOST_REQUIRE_EQUAL(contentPhys.size(), 5);
    BOOST_CHECK(contentPhys.isClosed());
    const QPolygonF expectedPhys = preXform.transformBack().map(QPolygonF(skewedContent));
    for (int i = 0; i < contentPhys.size(); ++i) {
      BOOST_CHECK_SMALL(contentPhys[i].x() - expectedPhys[i].x(), 1e-9);
      BOOST_CHECK_SMALL(contentPhys[i].y() - expectedPhys[i].y(), 1e-9);
    }

    const QRectF postCropBounds = xform.resultingPostCropArea().boundingRect();
    BOOST_CHECK_SMALL(postCropBounds.left() - std::round(postCropBounds.left()), 1e-9);
    BOOST_CHECK_SMALL(postCropBounds.top() - std::round(postCropBounds.top()), 1e-9);
    BOOST_CHECK_SMALL(xform.resultingRect().left(), 1e-9);
    BOOST_CHECK_SMALL(xform.resultingRect().top(), 1e-9);

    const QRectF mappedContentBounds = xform.transform().map(contentPhys).boundingRect();
    BOOST_CHECK(xform.resultingRect().contains(mappedContentBounds));
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
