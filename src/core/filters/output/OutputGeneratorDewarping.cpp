// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputGenerator.h"

#include <AdjustBrightness.h>
#include <ColoredDimming.h>
#include <Curve.h>
#include <CylindricalSurfaceDewarper.h>
#include <DewarpingPointMapper.h>
#include <DistortionModel.h>
#include <DistortionModelBuilder.h>
#include <Grayscale.h>
#include <RasterDewarper.h>
#include <RasterOp.h>
#include <TextLineTracer.h>
#include <TopBottomEdgeTracer.h>
#include <Transform.h>
#include <WidthCorrection.h>
#include <WidthProfile.h>
#include <XSpline.h>
#include <imageproc/BackgroundColorCalculator.h>
#include <imageproc/ImageCombination.h>
#include <imageproc/RotateOrthogonally.h>
#include <imageproc/SkewFinder.h>

#include <QLineF>
#include <QPolygonF>
#include <QTransform>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

#include "DebugImages.h"
#include "DepthPerception.h"
#include "OutputGeneratorProcessor.h"
#include "OutputImageOps.h"
#include "OutputZoneOps.h"
#include "TaskStatus.h"
#include "Utils.h"
#include "VecNT.h"

using namespace imageproc;
using namespace dewarping;
namespace output {
OutputImage detail::Processor::processWithDewarping(ZoneSet& pictureZones,
                                                    const ZoneSet& fillZones,
                                                    DistortionModel& distortionModel,
                                                    const DepthPerception& depthPerception,
                                                    BinaryImage* autoPictureMask,
                                                    BinaryImage* specklesImage) {
  // The output we would get if dewarping was turned off, except always grayscale.
  // Used for automatic picture detection and binarization threshold calculation.
  // This image corresponds to the area of workingBoundingRect.
  GrayImage warpedGrayOutput;
  if (!m_renderParams.normalizeIllumination()) {
    warpedGrayOutput
        = transformToGray(m_images.inputGrayImage, m_inputs.xform.transform(), m_geometry.workingBoundingRect,
                          OutsidePixels::assumeWeakColor(outsideBackgroundColor()));
  } else {
    warpedGrayOutput = normalizeIlluminationGray(m_images.inputGrayImage, m_geometry.preCropAreaInOriginalCs,
                                                 m_inputs.xform.transform(), m_geometry.workingBoundingRect);
  }

  // Original image, but:
  // 1. In a format we can handle, that is grayscale, RGB32, ARGB32
  // 2. With illumination normalized over the content area, if required.
  // 3. With margins filled with white, if required.
  QImage normalizedOriginal;
  const QTransform workingToOrig
      = QTransform().translate(m_geometry.workingBoundingRect.left(), m_geometry.workingBoundingRect.top())
        * m_inputs.xform.transformBack();
  if (!m_renderParams.normalizeIllumination()) {
    normalizedOriginal = (m_images.colorOriginal) ? m_images.inputOrigImage : m_images.inputGrayImage;
  } else {
    GrayImage normalizedGray = transformToGray(warpedGrayOutput, workingToOrig, m_images.inputOrigImage.rect(),
                                               OutsidePixels::assumeWeakColor(outsideBackgroundColor()));
    if (!m_images.colorOriginal) {
      normalizedOriginal = normalizedGray;
    } else {
      normalizedOriginal = m_images.inputOrigImage;
      if ((normalizedOriginal.format() != QImage::Format_RGB32)
          && (normalizedOriginal.format() != QImage::Format_ARGB32)) {
        normalizedOriginal = normalizedOriginal.convertToFormat(
            normalizedOriginal.hasAlphaChannel() ? QImage::Format_ARGB32 : QImage::Format_RGB32);
      }
      adjustBrightnessGrayscale(normalizedOriginal, normalizedGray);
      if (m_inputs.dbg) {
        m_inputs.dbg->add(normalizedOriginal, "norm_illum_color");
      }
    }

    m_outsideBackgroundColor = BackgroundColorCalculator::calcDominantBackgroundColor(
        normalizedOriginal, m_geometry.outCropAreaInOriginalCs);
  }

  m_inputs.status.throwIfCancelled();

  // Picture mask (white indicate a picture) in the same coordinates as
  // warpedGrayOutput. Only built for Mixed mode.
  BinaryImage warpedBwMask;
  if (m_renderParams.mixedOutput()) {
    warpedBwMask
        = buildWorkingPictureMask(warpedGrayOutput, nullptr, pictureZones, autoPictureMask, false, "warpedBwMask");
  }

  // REVIEW-NOTE (2026-11): with "Normalize illumination" on, the background is estimated over the working area,
  // which is the whole page when the margins are not filled -> on a page with uneven light and a dark scan edge the
  // gray values cut out for the tracing differ, and an edge of the model can move by about a millimetre. Not fixed
  // because normalizing the traced area once more costs time and the pages measured kept their decision.
  const auto pageToTrace
      = [&] { return GrayImage(warpedGrayOutput.toQImage().copy(m_geometry.tracingRectInWorkingCs)); };
  const QTransform tracingToOrig
      = QTransform::fromTranslate(m_geometry.tracingRectInWorkingCs.left(), m_geometry.tracingRectInWorkingCs.top())
        * workingToOrig;

  m_options.dewarpingOptions.setNoModelFound(false);
  if (m_options.dewarpingOptions.dewarpingMode() == AUTO) {
    distortionModel = buildAutoDistortionModel(pageToTrace(), tracingToOrig);
  } else if (m_options.dewarpingOptions.dewarpingMode() == MARGINAL) {
    distortionModel = buildMarginalDistortionModel();
  } else if (m_options.dewarpingOptions.dewarpingMode() == TRAPEZOID) {
    distortionModel = buildTrapezoidDistortionModel(pageToTrace(), tracingToOrig);
  }
  warpedGrayOutput = GrayImage();  // Save memory.

  QTransform rotateXform;
  QImage dewarped;
  try {
    // A stored width correction comes from an earlier run; it is measured anew below.
    distortionModel.setWidthCorrection(WidthCorrection());
    dewarped = dewarp(QTransform(), normalizedOriginal, m_inputs.xform.transform(), distortionModel, depthPerception,
                      outsideBackgroundColor());
    // A page reported as not dewarped stays as it is, also in its width.
    if (m_options.dewarpingOptions.evenOutLetterWidths() && !m_options.dewarpingOptions.noModelFound()) {
      evenOutLetterWidths(distortionModel, depthPerception, normalizedOriginal, dewarped);
    }

    const double deskewAngle = -findSkew(dewarped);
    rotateXform = Utils::rotate(deskewAngle, m_inputs.outRect);
    m_options.dewarpingOptions.setPostDeskewAngle(deskewAngle);
  } catch (const std::runtime_error&) {
    // Probably an impossible distortion model. Let's fall back to a trivial one.
    setupTrivialDistortionModel(distortionModel);
    // evenOutLetterWidths() may already have stored a correction measured with the failed model.
    distortionModel.setWidthCorrection(WidthCorrection());
    m_options.dewarpingOptions.setPostDeskewAngle(.0);

    dewarped = dewarp(QTransform(), normalizedOriginal, m_inputs.xform.transform(), distortionModel, depthPerception,
                      outsideBackgroundColor());
  }
  normalizedOriginal = QImage();  // Save memory.
  if (m_inputs.page.onDewarping) {
    m_inputs.page.onDewarping(m_options.dewarpingOptions.getPostDeskewAngle(),
                              m_options.dewarpingOptions.noModelFound());
  }
  detail::applyAffineTransform(dewarped, rotateXform, outsideBackgroundColor());
  // As without dewarping, the filters work on the page in output resolution.
  applyEnhancementFilters(dewarped);
  if (m_inputs.dbg) {
    m_inputs.dbg->add(dewarped, "dewarped");
  }
  m_inputs.status.throwIfCancelled();

  // The same model domain as in dewarp(), or the zones land off their place on the dewarped page.
  auto mapper = std::make_shared<DewarpingPointMapper>(distortionModel, depthPerception.value(),
                                                       m_inputs.xform.transform(), m_inputs.outRect, rotateXform);
  const std::function<QPointF(const QPointF&)> origToOutput
      = [mapper](const QPointF& pt) { return mapper->mapToDewarpedSpace(pt); };

  BinaryImage dewarpingContentAreaMask(m_images.inputGrayImage.size(), BLACK);
  {
    detail::fillMarginsInPlace(dewarpingContentAreaMask, m_geometry.contentAreaInOriginalCs, WHITE);
    dewarpingContentAreaMask = dewarp(QTransform(), dewarpingContentAreaMask, m_inputs.xform.transform(),
                                      distortionModel, depthPerception, WHITE);
  }
  detail::applyAffineTransform(dewarpingContentAreaMask, rotateXform, WHITE);

  if (m_renderParams.binaryOutput()) {
    // Don't destroy dewarped as it's needed for color segmentation.
    BinaryImage dewarpedBwContent = binarizeAndSmooth(dewarped, nullptr, &dewarpingContentAreaMask, "dewarpedBwContent",
                                                      m_renderParams.needColorSegmentation() ? nullptr : &dewarped);

    // It's important to keep despeckling the very last operation
    // affecting the binary part of the output. That's because
    // we will be reconstructing the input to this despeckling
    // operation from the final output file.
    maybeDespeckleInPlace(dewarpedBwContent, m_inputs.outRect, m_inputs.outRect, m_options.despeckleLevel,
                          specklesImage, m_options.dpi);

    return produceBinaryOutput(dewarpedBwContent, dewarped, fillZones, origToOutput);
  }

  BinaryImage dewarpedBwMask;
  BinaryImage dewarpedBwContent;
  if (m_renderParams.mixedOutput()) {
    const QTransform origToWorkingCs
        = m_inputs.xform.transform()
          * QTransform().translate(-m_geometry.workingBoundingRect.left(), -m_geometry.workingBoundingRect.top());
    QTransform workingToOutputCs
        = QTransform().translate(m_geometry.workingBoundingRect.left(), m_geometry.workingBoundingRect.top());
    dewarpedBwMask = dewarp(origToWorkingCs, warpedBwMask, workingToOutputCs, distortionModel, depthPerception, BLACK);
    warpedBwMask.release();
    detail::applyAffineTransform(dewarpedBwMask, rotateXform, BLACK);
    detail::fillMarginsInPlace(dewarpedBwMask, dewarpingContentAreaMask, BLACK);
    if (m_inputs.dbg) {
      m_inputs.dbg->add(dewarpedBwMask, "dewarpedBwMask");
    }
    m_inputs.status.throwIfCancelled();

    if (m_renderParams.needBinarization()) {
      BinaryImage dewarpedBwMaskFilled(dewarpedBwMask);
      detail::fillMarginsInPlace(dewarpedBwMaskFilled, dewarpingContentAreaMask, WHITE);
      dewarpedBwContent = binarizeAndSmooth(dewarped, nullptr, &dewarpedBwMaskFilled, "dewarpedBwContent");
      dewarpedBwMaskFilled.release();

      completeMixedBinarization(dewarped, dewarpedBwContent, dewarpedBwMask, m_inputs.outRect, specklesImage, [&] {
        QImage out
            = dewarp(QTransform(), m_images.colorOriginal ? m_images.inputOrigImage : QImage(m_images.inputGrayImage),
                     m_inputs.xform.transform(), distortionModel, depthPerception, outsideBackgroundColor());
        detail::applyAffineTransform(out, rotateXform, outsideBackgroundColor());
        return out;
      });
    }
  }

  applyPhotoAdjustments(dewarped, m_renderParams.mixedOutput() ? &dewarpedBwMask : nullptr);

  decideOutsideBackgroundColor();
  detail::fillMarginsInPlace(dewarped, dewarpingContentAreaMask, outsideBackgroundColor());

  return finalizeNonBinaryOutput(dewarped, m_renderParams.originalBackground() ? &dewarpedBwContent : nullptr,
                                 dewarpedBwMask, fillZones, origToOutput);
}

/**
 * Set up a distortion model corresponding to the content rect,
 * which will result in no distortion correction.
 */
void detail::Processor::setupTrivialDistortionModel(DistortionModel& distortionModel) const {
  QPolygonF poly;
  if (!m_inputs.contentRect.isEmpty()) {
    poly = QRectF(m_inputs.contentRect);
  } else {
    poly << m_inputs.contentRect.topLeft() + QPointF(-0.5, -0.5);
    poly << m_inputs.contentRect.topLeft() + QPointF(0.5, -0.5);
    poly << m_inputs.contentRect.topLeft() + QPointF(0.5, 0.5);
    poly << m_inputs.contentRect.topLeft() + QPointF(-0.5, 0.5);
  }
  poly = m_inputs.xform.transformBack().map(poly);

  std::vector<QPointF> topPolyline, bottomPolyline;
  topPolyline.push_back(poly[0]);     // top-left
  topPolyline.push_back(poly[1]);     // top-right
  bottomPolyline.push_back(poly[3]);  // bottom-left
  bottomPolyline.push_back(poly[2]);  // bottom-right
  distortionModel.setTopCurve(Curve(topPolyline));
  distortionModel.setBottomCurve(Curve(bottomPolyline));
}

CylindricalSurfaceDewarper detail::Processor::createDewarper(const DistortionModel& distortionModel,
                                                             const QTransform& distortionModelToTarget,
                                                             double depthPerception) {
  if (distortionModelToTarget.isIdentity()) {
    return CylindricalSurfaceDewarper(distortionModel.topCurve().polyline(), distortionModel.bottomCurve().polyline(),
                                      depthPerception, distortionModel.widthCorrection());
  }

  std::vector<QPointF> topPolyline(distortionModel.topCurve().polyline());
  std::vector<QPointF> bottomPolyline(distortionModel.bottomCurve().polyline());
  for (QPointF& pt : topPolyline) {
    pt = distortionModelToTarget.map(pt);
  }
  for (QPointF& pt : bottomPolyline) {
    pt = distortionModelToTarget.map(pt);
  }
  return CylindricalSurfaceDewarper(topPolyline, bottomPolyline, depthPerception, distortionModel.widthCorrection());
}

/**
 * \param origToSrc Transformation from the original image coordinates
 *                    to the coordinate system of \p src image.
 * \param srcToOutput Transformation from the \p src image coordinates
 *                      to output image coordinates.
 * \param distortionModel Distortion model.
 * \param depthPerception Depth perception.
 * \param bgColor The color to use for areas outside of \p src.
 */
QImage detail::Processor::dewarp(const QTransform& origToSrc,
                                 const QImage& src,
                                 const QTransform& srcToOutput,
                                 const DistortionModel& distortionModel,
                                 const DepthPerception& depthPerception,
                                 const QColor& bgColor) const {
  const CylindricalSurfaceDewarper dewarper(createDewarper(distortionModel, origToSrc, depthPerception.value()));

  // Model domain is a rectangle in output image coordinates that
  // will be mapped to our curved quadrilateral.
  const QRect modelDomain(distortionModel.modelDomain(dewarper, origToSrc * srcToOutput, m_inputs.outRect).toRect());
  if (modelDomain.isEmpty()) {
    // Same size and format as on the normal path, or the results don't match each other and the masks.
    return RasterDewarper::makeBackgroundImage(src, m_inputs.outRect.size(), bgColor);
  }
  return RasterDewarper::dewarp(src, m_inputs.outRect.size(), dewarper, modelDomain, bgColor);
}

BinaryImage detail::Processor::dewarp(const QTransform& origToSrc,
                                      const BinaryImage& src,
                                      const QTransform& srcToOutput,
                                      const DistortionModel& distortionModel,
                                      const DepthPerception& depthPerception,
                                      const BWColor bgColor) const {
  const CylindricalSurfaceDewarper dewarper(createDewarper(distortionModel, origToSrc, depthPerception.value()));

  const QRect modelDomain(distortionModel.modelDomain(dewarper, origToSrc * srcToOutput, m_inputs.outRect).toRect());
  if (modelDomain.isEmpty()) {
    return BinaryImage(m_inputs.outRect.size(), bgColor);
  }
  return RasterDewarper::dewarp(src, m_inputs.outRect.size(), dewarper, modelDomain, bgColor);
}

void detail::Processor::evenOutLetterWidths(DistortionModel& distortionModel,
                                            const DepthPerception& depthPerception,
                                            const QImage& src,
                                            QImage& dewarped) const {
  const std::vector<WidthProfile::Sample> samples
      = WidthProfile::measure(GrayImage(dewarped), m_geometry.croppedContentRect, m_options.dpi.horizontal());
  // The same model domain as in dewarp(), where output x maps to (x - left) / width, as in RasterDewarper.
  const CylindricalSurfaceDewarper dewarper(createDewarper(distortionModel, QTransform(), depthPerception.value()));
  const QRect modelDomain(distortionModel.modelDomain(dewarper, m_inputs.xform.transform(), m_inputs.outRect).toRect());
  const WidthCorrection correction = WidthProfile::toCorrection(samples, modelDomain.left(), modelDomain.width());
  if (correction.isNull()) {
    return;
  }
  m_inputs.status.throwIfCancelled();

  distortionModel.setWidthCorrection(correction);
  dewarped = dewarp(QTransform(), src, m_inputs.xform.transform(), distortionModel, depthPerception,
                    outsideBackgroundColor());
}

double detail::Processor::findSkew(const QImage& image) const {
  if (m_options.dewarpingOptions.needPostDeskew()
      && ((m_options.dewarpingOptions.dewarpingMode() == MARGINAL)
          || (m_options.dewarpingOptions.dewarpingMode() == MANUAL))) {
    const BinaryImage bwImage(image, BinaryThreshold::otsuThreshold(GrayscaleHistogram(image)));
    const Skew skew = SkewFinder().findSkew(bwImage);
    if ((skew.angle() != .0) && (skew.confidence() >= Skew::GOOD_CONFIDENCE)) {
      return skew.angle();
    }
  }
  return .0;
}

DistortionModel detail::Processor::buildTrapezoidDistortionModel(const GrayImage& warpedGrayOutput,
                                                                 const QTransform& toOriginal) {
  return straightModelInOriginal(
      TextLineTracer::traceTrapezoid(warpedGrayOutput, m_options.dpi, m_geometry.contentBoxInTracingCs, m_inputs.dbg),
      toOriginal);
}

DistortionModel detail::Processor::straightModelInOriginal(DistortionModel distortionModel,
                                                           const QTransform& toOriginal) {
  if (!distortionModel.isValid()) {
    m_options.dewarpingOptions.setNoModelFound(true);
    setupTrivialDistortionModel(distortionModel);
    return distortionModel;
  }

  const auto mappedToOriginal = [&toOriginal](const Curve& curve) {
    std::vector<QPointF> polyline(curve.polyline());
    for (QPointF& pt : polyline) {
      pt = toOriginal.map(pt);
    }
    return Curve(polyline);
  };
  distortionModel.setTopCurve(mappedToOriginal(distortionModel.topCurve()));
  distortionModel.setBottomCurve(mappedToOriginal(distortionModel.bottomCurve()));
  return distortionModel;
}

DistortionModel detail::Processor::buildAutoDistortionModel(const GrayImage& warpedGrayOutput,
                                                            const QTransform& toOriginal) {
  DistortionModelBuilder modelBuilder(Vec2d(0, 1));

  // A flat page gets a model of straight lines: single traced lines are too inexact to be its curves.
  const std::optional<DistortionModel> flatPageModel = TextLineTracer::trace(
      warpedGrayOutput, m_options.dpi, m_geometry.contentBoxInTracingCs, modelBuilder, m_inputs.status, m_inputs.dbg);
  if (flatPageModel) {
    return straightModelInOriginal(*flatPageModel, toOriginal);
  }
  modelBuilder.transform(toOriginal);

  TopBottomEdgeTracer::trace(m_images.inputGrayImage, modelBuilder.verticalBounds(), modelBuilder, m_inputs.status,
                             m_inputs.dbg);

  DistortionModel distortionModel = modelBuilder.tryBuildModel(m_inputs.dbg, &m_images.inputGrayImage.toQImage());
  if (!distortionModel.isValid()) {
    m_options.dewarpingOptions.setNoModelFound(true);
    setupTrivialDistortionModel(distortionModel);
  }
  return distortionModel;
}

DistortionModel detail::Processor::buildMarginalDistortionModel() const {
  BinaryImage bwImage(m_images.inputGrayImage, BinaryThreshold(64));

  const QTransform transform = m_inputs.xform.preRotation().transform(bwImage.size());
  const QTransform invTransform = transform.inverted();

  bwImage = orthogonalRotation(bwImage, m_inputs.xform.preRotation().toDegrees());

  DistortionModel distortionModel;
  setupTrivialDistortionModel(distortionModel);

  constexpr int maxRedPoints = 5;
  const bool rightAnchor = !m_inputs.page.rightPage;
  const auto buildEdgeSpline = [&](const std::vector<QPointF>& polyline, const bool top) {
    XSpline spline;
    const QLineF line(transform.map(polyline.front()), transform.map(polyline.back()));
    spline.appendControlPoint(line.p1(), 0);
    const int begin = rightAnchor ? (29 - maxRedPoints) : 1;
    const int end = rightAnchor ? 29 : (maxRedPoints + 1);
    for (int i = begin; i < end; ++i) {
      spline.appendControlPoint(line.pointAt(static_cast<float>(i) / 29.0f), 1);
    }
    spline.appendControlPoint(line.p2(), 0);
    for (int i = 0; i <= spline.numSegments(); ++i) {
      detail::movePointToMargin(bwImage, spline, i, top);
    }
    for (int i = 0; i <= spline.numSegments(); ++i) {
      spline.moveControlPoint(i, invTransform.map(spline.controlPointPosition(i)));
    }
    return spline;
  };

  const XSpline topSpline = buildEdgeSpline(distortionModel.topCurve().polyline(), true);
  distortionModel.setTopCurve(Curve(topSpline));
  const XSpline bottomSpline = buildEdgeSpline(distortionModel.bottomCurve().polyline(), false);
  distortionModel.setBottomCurve(Curve(bottomSpline));

  if (!distortionModel.isValid()) {
    setupTrivialDistortionModel(distortionModel);
  }

  if (m_inputs.dbg) {
    QImage outImage(bwImage.toQImage().convertToFormat(QImage::Format_RGB32));
    for (const XSpline* spline : {&topSpline, &bottomSpline}) {
      for (int i = 0; i <= spline->numSegments(); ++i) {
        detail::drawPoint(outImage, transform.map(spline->controlPointPosition(i)));
      }
    }
    m_inputs.dbg->add(outImage, "marginal dewarping");
  }
  return distortionModel;
}
}  // namespace output
