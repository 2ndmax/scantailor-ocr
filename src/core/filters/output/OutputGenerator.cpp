// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputGenerator.h"

#include <AdjustBrightness.h>
#include <ColoredDimming.h>
#include <ConnectivityMap.h>
#include <DistortionModel.h>
#include <Grayscale.h>
#include <Morphology.h>
#include <PictureDetection.h>
#include <PolygonRasterizer.h>
#include <PolynomialSurface.h>
#include <RasterOp.h>
#include <RasterOpGeneric.h>
#include <Scale.h>
#include <Transform.h>
#include <imageproc/BackgroundColorCalculator.h>
#include <imageproc/ChromaDenoiser.h>
#include <imageproc/ColorKMeans.h>
#include <imageproc/ColorSegmenter.h>
#include <imageproc/ImageCombination.h>
#include <imageproc/KnnDenoiser.h>
#include <imageproc/PolygonUtils.h>
#include <imageproc/Posterizer.h>
#include <imageproc/Sharpen.h>
#include <imageproc/SubtractBackground.h>
#include <imageproc/WienerFilter.h>

#include <QColor>
#include <QPainterPath>
#include <QPointF>
#include <QPolygonF>
#include <QSize>
#include <QTransform>
#include <algorithm>
#include <limits>
#include <new>
#include <vector>

#include "BlackWhiteBinarization.h"
#include "DebugImages.h"
#include "Despeckle.h"
#include "Dpm.h"
#include "EstimateBackground.h"
#include "FilterData.h"
#include "ImageSizeLimit.h"
#include "OutputGeneratorProcessor.h"
#include "OutputImageOps.h"
#include "OutputRectFinder.h"
#include "OutputZoneOps.h"
#include "Params.h"
#include "PictureLayerProperty.h"
#include "Settings.h"
#include "TaskStatus.h"

using namespace imageproc;
using namespace dewarping;
namespace output {
namespace {
// Coordinates for which QRectF::toRect() can't overflow int. A huge output resolution in a
// project file gives larger ones; cut to this range, the output still exceeds ImageSizeLimit by
// far, so calcAreas() refuses it as before.
const QRectF INT_SAFE_RANGE(-(1 << 29), -(1 << 29), 1 << 30, 1 << 30);

QRect toRectInIntRange(const QRectF& rect) {
  return rect.intersected(INT_SAFE_RANGE).toRect();
}

// The size of the output image. At least 1 x 1 pixel, as there are no empty images, also for a
// page that scales to less than half a pixel.
QSize outputSizeOf(const QRect& outRect) {
  return outRect.size().expandedTo(QSize(1, 1));
}
}  // namespace

OutputGenerator::OutputGenerator(const ImageTransformation& xform, const QPolygonF& contentRectPhys)
    : m_xform(xform),
      m_outRect(toRectInIntRange(xform.resultingRect())),
      m_contentRect(toRectInIntRange(xform.transform().map(contentRectPhys).boundingRect())) {
  assert(m_outRect.topLeft() == QPoint(0, 0));

  if (!m_contentRect.isEmpty()) {
    // prevents a crash due to round error on transforming virtual coordinates to output image coordinates
    // when m_contentRect coordinates could exceed m_outRect ones by 1 px
    m_contentRect = m_contentRect.intersected(m_outRect);
    // Note that QRect::contains(<empty rect>) always returns false, so we don't use it here.
    assert(m_outRect.contains(m_contentRect.topLeft()) && m_outRect.contains(m_contentRect.bottomRight()));
  }
}

QSize OutputGenerator::outputImageSize() const {
  return outputSizeOf(m_outRect);
}

OutputImage OutputGenerator::process(const TaskStatus& status,
                                     const FilterData& input,
                                     ZoneSet& pictureZones,
                                     const ZoneSet& fillZones,
                                     DistortionModel& distortionModel,
                                     const DepthPerception& depthPerception,
                                     BinaryImage* autoPictureMask,
                                     BinaryImage* specklesImage,
                                     DebugImages* dbg,
                                     const PageId& pageId,
                                     const std::shared_ptr<Settings>& settings,
                                     const bool takeOverBlackOnWhite) const {
  return detail::Processor(*this, pageId, settings, takeOverBlackOnWhite, input, status, dbg)
      .process(pictureZones, fillZones, distortionModel, depthPerception, autoPictureMask, specklesImage);
}

detail::Processor::Processor(const OutputGenerator& generator,
                             const PageId& pageId,
                             const std::shared_ptr<Settings>& settings,
                             const bool takeOverBlackOnWhite,
                             const FilterData& input,
                             const TaskStatus& status,
                             DebugImages* dbg)
    : m_inputs{generator.m_xform,
               generator.m_outRect,
               generator.m_contentRect,
               pageId,
               settings,
               takeOverBlackOnWhite,
               status,
               dbg},
      m_images{false, true, QImage(), GrayImage(QSize()), false} {
  initParams();
  calcAreas();
  if (!m_images.blank) {
    initFilterData(input);
  }
}

OutputImage detail::Processor::process(ZoneSet& pictureZones,
                                       const ZoneSet& fillZones,
                                       DistortionModel& distortionModel,
                                       const DepthPerception& depthPerception,
                                       BinaryImage* autoPictureMask,
                                       BinaryImage* specklesImage) {
  OutputImage image
      = processImpl(pictureZones, fillZones, distortionModel, depthPerception, autoPictureMask, specklesImage);
  image.setDpm(m_options.dpi);
  return image;
}

void detail::Processor::initParams() {
  m_options = m_inputs.settings->getParams(m_inputs.pageId).options();
  m_outputProcessingParams = m_inputs.settings->getOutputProcessingParams(m_inputs.pageId);
  m_renderParams = RenderParams(m_options.colorParams, m_options.splittingOptions);
}

void detail::Processor::calcAreas() {
  m_geometry.targetSize = outputSizeOf(m_inputs.outRect);
  // The limit for images also holds for the output, as it is processed the same way. Without it,
  // a high output resolution or a too low DPI of the image could make the output arbitrarily large.
  if (ImageSizeLimit::exceeds(m_geometry.targetSize)) {
    throw OutputTooLargeError(m_geometry.targetSize);
  }

  if (m_renderParams.fillOutsidePageBox()) {
    m_geometry.preCropArea = QRectF(m_inputs.outRect);
  } else if (m_renderParams.fillOffcut()) {
    m_geometry.preCropArea = m_inputs.xform.resultingPreCropArea();
  } else {
    const QPolygonF imageRectInOutputCs = m_inputs.xform.transform().map(m_inputs.xform.origRect());
    m_geometry.preCropArea = imageRectInOutputCs.intersected(QRectF(m_inputs.outRect));
  }

  m_geometry.croppedContentArea = m_geometry.preCropArea.intersected(
      QRectF(m_renderParams.fillMargins() ? m_inputs.contentRect : m_inputs.outRect));
  m_geometry.croppedContentRect = m_geometry.croppedContentArea.boundingRect().toRect();
  m_geometry.croppedContentArea
      = PolygonUtils::round(m_geometry.croppedContentArea.intersected(QRectF(m_geometry.croppedContentRect)));
  if (m_geometry.croppedContentRect.isEmpty()) {
    m_images.blank = true;
    return;
  }

  m_geometry.outCropArea = m_geometry.preCropArea.intersected(QRectF(m_inputs.outRect));

  // For various reasons, we need some whitespace around the content
  // area. This is the number of pixels of such whitespace.
  const int contentMargin = static_cast<int>(
      std::min<qint64>(static_cast<qint64>(m_options.dpi.vertical()) * 20 / 300, ImageSizeLimit::MAX_SIDE));
  // The content area (in output image coordinates) extended
  // with contentMargin. Note that we prevent that extension
  // from reaching the neighboring page.
  // This is the area we are going to pass to estimateBackground().
  // estimateBackground() needs some margins around content, and
  // generally smaller margins are better, except when there is
  // some garbage that connects the content to the edge of the
  // image area.
  m_geometry.workingBoundingRect = m_geometry.preCropArea
                                       .intersected(QRectF(m_geometry.croppedContentRect.adjusted(
                                           -contentMargin, -contentMargin, contentMargin, contentMargin)))
                                       .boundingRect()
                                       .toRect();
  m_geometry.contentRectInWorkingCs
      = m_geometry.croppedContentRect.translated(-m_geometry.workingBoundingRect.topLeft());
  // Whether and how a page is dewarped must not depend on "Fill margins". So the text lines are always traced in
  // the content box and its margin, which is the working area when the margins are filled. Without a content box
  // there is only the whole page to trace.
  const QRect contentBox = m_geometry.preCropArea.intersected(QRectF(m_inputs.contentRect)).boundingRect().toRect();
  const QRect tracedBox = contentBox.isEmpty() ? m_geometry.croppedContentRect : contentBox;
  const QRect tracingRect
      = m_geometry.preCropArea
            .intersected(QRectF(tracedBox.adjusted(-contentMargin, -contentMargin, contentMargin, contentMargin)))
            .boundingRect()
            .toRect()
        & m_geometry.workingBoundingRect;
  m_geometry.tracingRectInWorkingCs = tracingRect.translated(-m_geometry.workingBoundingRect.topLeft());
  m_geometry.contentBoxInTracingCs = tracedBox.translated(-tracingRect.topLeft());
  m_geometry.contentAreaInWorkingCs
      = m_geometry.croppedContentArea.translated(-m_geometry.workingBoundingRect.topLeft());
  m_geometry.outCropAreaInWorkingCs = m_geometry.outCropArea.translated(-m_geometry.workingBoundingRect.topLeft());
  m_geometry.preCropAreaInOriginalCs = m_inputs.xform.transformBack().map(m_geometry.preCropArea);
  m_geometry.contentAreaInOriginalCs = m_inputs.xform.transformBack().map(m_geometry.croppedContentArea);
  m_geometry.outCropAreaInOriginalCs = m_inputs.xform.transformBack().map(m_geometry.outCropArea);
}


void fillMarginsInPlace(QImage& image, const BinaryImage& contentMask, const QColor& color) {
  detail::fillMarginsInPlace(image, contentMask, color);
}

std::vector<QRect> findRectAreas(const BinaryImage& mask, int sensitivity) {
  return detail::findRectAreas(mask, sensitivity);
}


OutputImage detail::Processor::buildEmptyImage() const {
  BinaryImage emptyImage(m_geometry.targetSize, WHITE);
  if (!m_renderParams.splitOutput()) {
    return OutputImage(emptyImage.toQImage());
  }
  // The split layers are cut out with applyMask(), which rejects 1-bit images,
  // so use a white 8-bit grayscale image here.
  GrayImage whiteImage(m_geometry.targetSize);
  whiteImage.fill(0xff);
  if (m_renderParams.originalBackground()) {
    return OutputImage(whiteImage.toQImage(), emptyImage, getForegroundType(), emptyImage);
  }
  return OutputImage(whiteImage.toQImage(), emptyImage, getForegroundType());
}

void detail::Processor::updateBlackOnWhite(const FilterData& input) {
  bool blackOnWhite = m_inputs.settings->getParams(m_inputs.pageId).isBlackOnWhite();
  if (m_inputs.takeOverBlackOnWhite
      && !m_inputs.settings->getOutputProcessingParams(m_inputs.pageId).isBlackOnWhiteSetManually()) {
    if (blackOnWhite != input.isBlackOnWhite()) {
      blackOnWhite = input.isBlackOnWhite();
      // Only this field: writing back all of the params would undo changes the user made to the
      // page meanwhile in the GUI thread.
      m_inputs.settings->setBlackOnWhite(m_inputs.pageId, blackOnWhite);
    }
  }
  m_images.blackOnWhite = blackOnWhite;
}

void detail::Processor::initFilterData(const FilterData& input) {
  updateBlackOnWhite(input);

  m_images.inputGrayImage = m_images.blackOnWhite ? input.grayImage() : input.grayImage().inverted();
  m_images.inputOrigImage = input.origImage();
  if ((m_images.inputOrigImage.format() != QImage::Format_RGB32)
      && (m_images.inputOrigImage.format() != QImage::Format_ARGB32)
      && ((m_images.inputOrigImage.format() != QImage::Format_Indexed8) || !m_images.inputOrigImage.isGrayscale())) {
    m_images.inputOrigImage = m_images.inputOrigImage.convertToFormat(
        m_images.inputOrigImage.hasAlphaChannel() ? QImage::Format_ARGB32 : QImage::Format_RGB32);
  }
  if (!m_images.blackOnWhite) {
    m_images.inputOrigImage.invertPixels();
  }
  // With grayscale output, a color source is processed like a grayscale scan. Black and white
  // mode is left alone, as its color segmentation keeps colored text on purpose.
  const bool grayscaleOutput = m_options.colorParams.colorCommonOptions().isGrayscaleOutput()
                               && (m_options.colorParams.colorMode() != BLACK_AND_WHITE);
  m_images.colorOriginal = !grayscaleOutput && !m_images.inputOrigImage.allGray();
}

OutputImage detail::Processor::processImpl(ZoneSet& pictureZones,
                                           const ZoneSet& fillZones,
                                           DistortionModel& distortionModel,
                                           const DepthPerception& depthPerception,
                                           BinaryImage* autoPictureMask,
                                           BinaryImage* specklesImage) {
  if (m_images.blank) {
    if (autoPictureMask) {
      // A blank page has no picture areas. The mask is still needed for the picture zones tab.
      BinaryImage(m_geometry.targetSize, BLACK).swap(*autoPictureMask);
    }
    return buildEmptyImage();
  }

  m_outsideBackgroundColor = BackgroundColorCalculator::calcDominantBackgroundColor(
      m_images.colorOriginal ? m_images.inputOrigImage : m_images.inputGrayImage, m_geometry.outCropAreaInOriginalCs);

  if (m_options.dewarpingOptions.findsCurvesItself()
      || ((m_options.dewarpingOptions.dewarpingMode() == MANUAL) && distortionModel.isValid())) {
    return processWithDewarping(pictureZones, fillZones, distortionModel, depthPerception, autoPictureMask,
                                specklesImage);
  } else {
    return processWithoutDewarping(pictureZones, fillZones, autoPictureMask, specklesImage);
  }
}


GrayImage detail::Processor::normalizeIlluminationGray(const QImage& input,
                                                       const QPolygonF& areaToConsider,
                                                       const QTransform& xform,
                                                       const QRect& targetRect,
                                                       GrayImage* background) const {
  GrayImage toBeNormalized = transformToGray(input, xform, targetRect, OutsidePixels::assumeWeakNearest());
  if (m_inputs.dbg) {
    m_inputs.dbg->add(toBeNormalized, "toBeNormalized");
  }

  m_inputs.status.throwIfCancelled();

  QPolygonF transformedConsiderationArea = xform.map(areaToConsider);
  transformedConsiderationArea.translate(-targetRect.topLeft());

  const PolynomialSurface bgPs
      = estimateBackground(toBeNormalized, transformedConsiderationArea, m_inputs.status, m_inputs.dbg);
  m_inputs.status.throwIfCancelled();

  GrayImage bgImg(bgPs.render(toBeNormalized.size()));
  if (m_inputs.dbg) {
    m_inputs.dbg->add(bgImg, "background");
  }
  if (background) {
    *background = bgImg;
  }
  m_inputs.status.throwIfCancelled();

  rasterOpGeneric(bgImg.data(), bgImg.stride(), bgImg.size(), toBeNormalized.data(), toBeNormalized.stride(),
                  [](uint8_t& dst, const uint8_t src) { dst = detail::RaiseAboveBackground::transform(src, dst); });
  if (m_inputs.dbg) {
    m_inputs.dbg->add(bgImg, "normalized_illumination");
  }
  m_inputs.status.throwIfCancelled();
  return bgImg;
}

BinaryImage detail::Processor::estimateBinarizationMask(const GrayImage& graySource, const QRect& sourceRect) const {
  const QSize downscaledSize(detail::to300dpi(graySource.size(), m_options.dpi));

  // A 300dpi version of graySource.
  GrayImage downscaledInput(scaleToGray(graySource, downscaledSize));
  m_inputs.status.throwIfCancelled();

  // Light areas indicate pictures.
  GrayImage pictureAreas(detectPictures(downscaledInput));
  downscaledInput = GrayImage();  // Save memory.
  m_inputs.status.throwIfCancelled();

  const BinaryThreshold threshold(48);
  // Scale back to original size.
  pictureAreas = scaleToGray(pictureAreas, sourceRect.size());
  return BinaryImage(pictureAreas, threshold);
}

void detail::Processor::modifyBinarizationMask(BinaryImage& bwMask,
                                               BinaryImage& bwContent,
                                               const QRect& maskRect,
                                               const ZoneSet& zones) const {
  QTransform xform = m_inputs.xform.transform();
  xform *= QTransform().translate(-maskRect.x(), -maskRect.y());
  BinaryImage bwContentBG(bwContent);

  using PLP = PictureLayerProperty;
  const auto fillLayer = [&](const PLP::Layer layer, const BWColor color, BinaryImage* const extra = nullptr) {
    for (const Zone& zone : zones) {
      if (zone.properties().locateOrDefault<PLP>()->layer() == layer) {
        const QPolygonF poly = xform.map(zone.spline().toPolygon());
        PolygonRasterizer::fill(bwMask, color, poly, Qt::WindingFill);
        if (extra) {
          PolygonRasterizer::fill(*extra, color, poly, Qt::WindingFill);
        }
      }
    }
  };

  fillLayer(PLP::ZONEERASER1, BLACK);

  rasterOp<RopNot<RopXor<RopDst, RopSrc>>>(bwMask, bwContent);
  fillLayer(PLP::ZONEFG, WHITE, &bwContentBG);
  rasterOp<RopNot<RopXor<RopDst, RopSrc>>>(bwMask, bwContent);

  rasterOp<RopXor<RopDst, RopSrc>>(bwMask, bwContentBG);
  fillLayer(PLP::ZONEBG, WHITE);
  rasterOp<RopXor<RopDst, RopSrc>>(bwMask, bwContentBG);

  fillLayer(PLP::ZONEPAINTER2, WHITE);
  fillLayer(PLP::ZONEERASER3, BLACK);

  rasterOp<RopNot<RopXor<RopDst, RopSrc>>>(bwContent, bwMask);
}

GrayImage detail::Processor::detectPictures(const GrayImage& input300dpi) const {
  return ::detectPictures(input300dpi, m_options.pictureShapeOptions.isHigherSearchSensitivity(), m_inputs.status,
                          m_inputs.dbg);
}

void detail::Processor::morphologicalSmoothInPlace(BinaryImage& binImg) const {
  const auto hitMissAllDirections = [&](const char* pattern, const int w, const int h) {
    hitMissReplaceInPlace(binImg, WHITE, pattern, w, h);
    std::vector<char> cur(pattern, pattern + static_cast<size_t>(w) * h);
    std::vector<char> next(cur.size());
    int curW = w;
    int curH = h;
    for (int rot = 0; rot < 3; ++rot) {
      const int nextW = curH;
      const int nextH = curW;
      for (int y = 0; y < curH; ++y) {
        for (int x = 0; x < curW; ++x) {
          next[x * nextW + (curH - 1 - y)] = cur[y * curW + x];
        }
      }
      hitMissReplaceInPlace(binImg, WHITE, next.data(), nextW, nextH);
      cur.swap(next);
      curW = nextW;
      curH = nextH;
    }
  };

  struct Pattern {
    const char* data;
    int w;
    int h;
  };
  // When removing black noise, remove small ones first.
  static constexpr Pattern kPatterns[] = {
      {"XXX -    ", 3, 3},
      {"X ?X  X- X- X  X ?", 3, 6},
      {"X ?X ?X  X- X- X- X  X ?X ?", 3, 9},
      {"XX?XX?XX X+ X+ X+ XX XX?XX?", 3, 9},
      {"XX?XX X+ X+ XX XX?", 3, 6},
      {"   X+XXXX", 3, 3},
  };
  for (const Pattern& p : kPatterns) {
    hitMissAllDirections(p.data, p.w, p.h);
    m_inputs.status.throwIfCancelled();
  }

  if (m_inputs.dbg) {
    m_inputs.dbg->add(binImg, "edges_smoothed");
  }
}

BinaryImage detail::Processor::binarize(const QImage& image) const {
  return binarizeBlackWhite(image, m_options.colorParams.blackWhiteOptions());
}

BinaryImage detail::Processor::binarize(const QImage& image, const BinaryImage& mask) const {
  BinaryImage binarized = binarizeBlackWhite(image, m_options.colorParams.blackWhiteOptions(), &mask);

  rasterOp<RopAnd<RopSrc, RopDst>>(binarized, mask);
  return binarized;
}

BinaryImage detail::Processor::binarize(const QImage& image, const QPolygonF& cropArea, const BinaryImage* mask) const {
  QPainterPath path;
  path.addPolygon(cropArea);

  if (path.contains(image.rect()) && !mask) {
    return binarize(image);
  } else {
    BinaryImage modifiedMask(image.size(), BLACK);
    PolygonRasterizer::fillExcept(modifiedMask, WHITE, cropArea, Qt::WindingFill);
    modifiedMask = erodeBrick(modifiedMask, QSize(3, 3), WHITE);

    if (mask) {
      rasterOp<RopAnd<RopSrc, RopDst>>(modifiedMask, *mask);
    }
    return binarize(image, modifiedMask);
  }
}

BinaryImage detail::Processor::binarizeAndSmooth(const QImage& image,
                                                 const QPolygonF* const cropArea,
                                                 const BinaryImage* const mask,
                                                 const char* const dbgName,
                                                 QImage* const releaseAfterPrepare) const {
  QImage maybeSmoothed = prepareForBinarization(image);
  if (releaseAfterPrepare) {
    *releaseAfterPrepare = QImage();
  }
  BinaryImage bwContent = mask ? binarize(maybeSmoothed, *mask) : binarize(maybeSmoothed, *cropArea);
  maybeSmoothed = QImage();  // Save memory.
  if (m_inputs.dbg) {
    m_inputs.dbg->add(bwContent, dbgName);
  }
  m_inputs.status.throwIfCancelled();

  if (m_renderParams.needMorphologicalSmoothing()) {
    morphologicalSmoothInPlace(bwContent);
    m_inputs.status.throwIfCancelled();
  }
  return bwContent;
}

BinaryImage detail::Processor::buildWorkingPictureMask(const GrayImage& graySource,
                                                       BinaryImage* bwContent,
                                                       ZoneSet& pictureZones,
                                                       BinaryImage* const autoPictureMask,
                                                       const bool fillWorkingMargins,
                                                       const char* const dbgPrefix) {
  BinaryImage bwMask(m_geometry.workingBoundingRect.size(), BLACK);
  processPictureZones(bwMask, pictureZones, graySource);
  if (m_inputs.dbg) {
    m_inputs.dbg->add(bwMask, dbgPrefix);
  }
  m_inputs.status.throwIfCancelled();

  if (autoPictureMask) {
    if (autoPictureMask->size() != m_geometry.targetSize) {
      BinaryImage(m_geometry.targetSize).swap(*autoPictureMask);
    }
    autoPictureMask->fill(BLACK);
    rasterOp<RopSrc>(*autoPictureMask, m_geometry.croppedContentRect, bwMask,
                     m_geometry.contentRectInWorkingCs.topLeft());
  }
  m_inputs.status.throwIfCancelled();

  BinaryImage localBwContent;
  if (!bwContent) {
    localBwContent
        = binarizeAndSmooth(graySource, &m_geometry.contentAreaInWorkingCs, nullptr, "binarized_and_cropped");
    bwContent = &localBwContent;
  }

  modifyBinarizationMask(bwMask, *bwContent, m_geometry.workingBoundingRect, pictureZones);
  if (fillWorkingMargins) {
    detail::fillMarginsInPlace(bwMask, m_geometry.contentAreaInWorkingCs, BLACK);
  }
  if (m_inputs.dbg) {
    m_inputs.dbg->add(bwMask, QByteArray(dbgPrefix) + " with zones");
  }
  m_inputs.status.throwIfCancelled();
  return bwMask;
}

void detail::Processor::completeMixedBinarization(QImage& image,
                                                  BinaryImage& bwContent,
                                                  const BinaryImage& bwMask,
                                                  const QRect& imageRect,
                                                  BinaryImage* const specklesImage,
                                                  const std::function<QImage()>& unnormalizedImage) {
  // It's important to keep despeckling the very last operation
  // affecting the binary part of the output. That's because
  // we will be reconstructing the input to this despeckling
  // operation from the final output file.
  maybeDespeckleInPlace(bwContent, imageRect, m_geometry.croppedContentRect, m_options.despeckleLevel, specklesImage,
                        m_options.dpi);

  if (m_renderParams.originalBackground()) {
    // Keep the binarized content out of picture areas, as this path combines without a mask.
    rasterOp<RopAnd<RopSrc, RopDst>>(bwContent, bwMask);
  }

  if (!m_renderParams.normalizeIlluminationColor()) {
    m_outsideBackgroundColor = BackgroundColorCalculator::calcDominantBackgroundColor(
        m_images.colorOriginal ? m_images.inputOrigImage : m_images.inputGrayImage, m_geometry.outCropAreaInOriginalCs);
    image = unnormalizedImage();
    applyEnhancementFilters(image);
    m_inputs.status.throwIfCancelled();
  }

  combineMixedOutput(image, bwContent, bwMask);
}

/**
 * \brief Remove small connected components that are considered to be garbage.
 *
 * Both the size and the distance to other components are taken into account.
 *
 * \param[in,out] image The image to despeckle.
 * \param imageRect The rectangle corresponding to \p image in the same
 *        coordinate system where m_inputs.contentRect and m_cropRect are defined.
 * \param maskRect The area within the image to consider. Defined not
 *        relative to \p image, but in the same coordinate system where
 *        m_inputs.contentRect and m_cropRect are defined. This only affects
 *        \p specklesImg, if provided.
 * \param level Despeckling aggressiveness.
 * \param specklesImg If provided, the removed black speckles will be written
 *        there. The speckles image is always considered to correspond
 *        to m_cropRect, so it will have the size of m_cropRect.size().
 *        Only the area within \p maskRect will be copied to \p specklesImg.
 *        The rest will be filled with white.
 * \param dpi The DPI of the input image. See the note below.
 * \param status Task status.
 * \param dbg An optional sink for debugging images.
 *
 * \note This function only works effectively when the DPI is symmetric,
 * that is, its horizontal and vertical components are equal.
 */
void detail::Processor::maybeDespeckleInPlace(BinaryImage& image,
                                              const QRect& imageRect,
                                              const QRect& maskRect,
                                              double level,
                                              BinaryImage* specklesImg,
                                              const Dpi& dpi) const {
  const QRect srcRect(maskRect.translated(-imageRect.topLeft()));
  const QRect dstRect(maskRect);

  if (specklesImg) {
    BinaryImage(m_inputs.outRect.size(), WHITE).swap(*specklesImg);
    if (!maskRect.isEmpty()) {
      rasterOp<RopSrc>(*specklesImg, dstRect, image, srcRect.topLeft());
    }
  }

  if (level != 0) {
    Despeckle::despeckleInPlace(image, dpi, level, m_inputs.status, m_inputs.dbg);

    if (m_inputs.dbg) {
      m_inputs.dbg->add(image, "despeckled");
    }
  }

  if (specklesImg) {
    if (!maskRect.isEmpty()) {
      rasterOp<RopSubtract<RopDst, RopSrc>>(*specklesImg, dstRect, image, srcRect.topLeft());
    }
  }

  m_inputs.status.throwIfCancelled();
}


QImage detail::Processor::segmentImage(const BinaryImage& image, const QImage& colorImage) const {
  const BlackWhiteOptions::ColorSegmenterOptions& segmenterOptions
      = m_options.colorParams.blackWhiteOptions().segmenter();
  ColorSegmenter segmenter(m_options.dpi, segmenterOptions.noiseReduction, segmenterOptions.redThresholdAdjustment,
                           segmenterOptions.greenThresholdAdjustment, segmenterOptions.blueThresholdAdjustment);

  QImage segmented;
  {
    if (m_images.colorOriginal) {
      segmented = segmenter.segment(image, colorImage);
    } else {
      segmented = segmenter.segment(image, GrayImage(colorImage));
    }
  }

  if (m_inputs.dbg) {
    m_inputs.dbg->add(segmented, "segmented");
  }
  m_inputs.status.throwIfCancelled();
  return segmented;
}

QImage detail::Processor::posterizeImage(const QImage& image, const QColor& backgroundColor) const {
  const ColorCommonOptions::PosterizationOptions& posterizationOptions
      = m_options.colorParams.colorCommonOptions().getPosterizationOptions();
  Posterizer posterizer(posterizationOptions.getLevel(), posterizationOptions.isNormalizationEnabled(),
                        posterizationOptions.isForceBlackAndWhite(), 0, qRound(backgroundColor.lightnessF() * 255));

  QImage posterized = posterizer.posterize(image);

  if (m_inputs.dbg) {
    m_inputs.dbg->add(posterized, "posterized");
  }
  m_inputs.status.throwIfCancelled();
  return posterized;
}

QImage detail::Processor::colorText(const BinaryImage& text, const QImage& colorImage) const {
  const BlackWhiteOptions::ColorSegmenterOptions& options = m_options.colorParams.blackWhiteOptions().segmenter();
  if (options.kmeans) {
    // Letters up to a filled square of a quarter inch get one color for each of their segments, so
    // the red, green and blue thresholds and the noise reduction apply to them; larger areas keep
    // their shading. An indexed image, as after posterizing, keeps the files small.
    const ConnectivityMap segments
        = m_images.colorOriginal ? ColorSegmenter(m_options.dpi, options.noiseReduction, options.redThresholdAdjustment,
                                                  options.greenThresholdAdjustment, options.blueThresholdAdjustment)
                                       .segmentMap(text, colorImage)
                                 : ConnectivityMap(text, CONN8);
    m_inputs.status.throwIfCancelled();
    const qint64 quarterInch = (static_cast<qint64>(m_options.dpi.horizontal()) + m_options.dpi.vertical()) / 8;
    const int maxLetterPixels
        = static_cast<int>(std::min<qint64>(quarterInch * quarterInch, std::numeric_limits<int>::max()));
    QImage colored = Posterizer::convertToIndexed(reduceTextColorsKMeans(
        colorImage, text, segments, options.kmeansColors, options.kmeansBlackFixed, maxLetterPixels));
    if (m_inputs.dbg) {
      m_inputs.dbg->add(colored, "k-means");
    }
    m_inputs.status.throwIfCancelled();
    return colored;
  }
  QImage segmented = segmentImage(text, colorImage);
  if (m_renderParams.posterize()) {
    segmented = posterizeImage(segmented, m_outsideBackgroundColor);
  }
  return segmented;
}

void detail::Processor::processPictureZones(BinaryImage& mask, ZoneSet& pictureZones, const GrayImage& image) {
  if ((m_options.pictureShapeOptions.getPictureShape() != RECTANGULAR_SHAPE)
      || !m_outputProcessingParams.isAutoZonesFound()) {
    if (m_options.pictureShapeOptions.getPictureShape() != OFF_SHAPE) {
      mask = estimateBinarizationMask(image, m_geometry.workingBoundingRect);
    }

    detail::removeAutoPictureZones(pictureZones);
    m_inputs.settings->replaceAutoPictureZones(m_inputs.pageId, ZoneSet());
    m_outputProcessingParams.setAutoZonesFound(false);
    m_inputs.settings->setAutoZonesFound(m_inputs.pageId, false);
  }
  if ((m_options.pictureShapeOptions.getPictureShape() == RECTANGULAR_SHAPE)
      && !m_outputProcessingParams.isAutoZonesFound()) {
    std::vector<QRect> areas = detail::findRectAreas(mask, m_options.pictureShapeOptions.getSensitivity());

    const QTransform fromWorkingCs = [this]() {
      QTransform toWorkingCs = m_inputs.xform.transform();
      toWorkingCs *= QTransform().translate(-m_geometry.workingBoundingRect.x(), -m_geometry.workingBoundingRect.y());
      return toWorkingCs.inverted();
    }();

    ZoneSet autoZones;
    for (const QRect& area : areas) {
      const Zone zone = detail::createPictureZoneFromPoly(fromWorkingCs.map(QRectF(area)));
      autoZones.add(zone);
      pictureZones.add(zone);
    }
    m_inputs.settings->replaceAutoPictureZones(m_inputs.pageId, autoZones);
    m_outputProcessingParams.setAutoZonesFound(true);
    m_inputs.settings->setAutoZonesFound(m_inputs.pageId, true);

    mask.fill(BLACK);
  }
}

ForegroundType detail::Processor::getForegroundType() const {
  if (m_renderParams.needBinarization()) {
    if (m_renderParams.needColorSegmentation()) {
      return ForegroundType::INDEXED;
    } else {
      return ForegroundType::BINARY;
    }
  } else {
    return ForegroundType::COLOR;
  }
}

void detail::Processor::applyEnhancementFilters(QImage& image) const {
  const ColorCommonOptions& colorCommonOptions = m_options.colorParams.colorCommonOptions();
  if (colorCommonOptions.chromaDenoise()) {
    chromaDenoiseInPlace(image, colorCommonOptions.chromaRadius(), colorCommonOptions.chromaGrayLimit());
  }
  subtractBackgroundColorInPlace(image, colorCommonOptions.subtractBackgroundRadius(),
                                 colorCommonOptions.subtractBackgroundCoef(),
                                 colorCommonOptions.subtractBackgroundWhite());
  knnDenoiseColorInPlace(image, colorCommonOptions.knnRadius(), colorCommonOptions.knnCoef());
  wienerColorFilterInPlace(image, QSize(colorCommonOptions.wienerWindowSize(), colorCommonOptions.wienerWindowSize()),
                           colorCommonOptions.wienerCoef());
  sharpenColorInPlace(image, colorCommonOptions.sharpenRadius(), colorCommonOptions.sharpenCoef());
}

void detail::Processor::applyPhotoAdjustments(QImage& image, const BinaryImage* pictureMask) const {
  const PhotoAdjustments& adjustments = m_options.colorParams.photoAdjustments();
  if (adjustments.isNeutral()) {
    return;
  }
  // Pages with white text on black are processed inverted.
  adjustments.applyInPlace(image, pictureMask, !m_images.blackOnWhite);
  if (pictureMask && m_renderParams.needBinarization()) {
    // Pure black and white mark the text of mixed output; the adjusted pictures must not use them.
    detail::reserveBlackAndWhite(image, pictureMask->inverted());
  }
  m_inputs.status.throwIfCancelled();
}

void detail::Processor::decideOutsideBackgroundColor() {
  // Both paths fill their margins before the image is inverted back for white-on-black pages.
  switch (m_options.colorParams.colorCommonOptions().getFillingColor()) {
    case FILL_WHITE:
      m_outsideBackgroundColor = m_images.blackOnWhite ? Qt::white : Qt::black;
      break;
    case FILL_BLACK:
      m_outsideBackgroundColor = m_images.blackOnWhite ? Qt::black : Qt::white;
      break;
    default:
      if (m_renderParams.needBinarization() && !m_renderParams.originalBackground()) {
        m_outsideBackgroundColor = Qt::white;
      }
      break;
  }
}

QImage detail::Processor::transformToWorkingCs(bool normalize) const {
  QImage dst;
  if (normalize) {
    dst = normalizeIlluminationGray(m_images.inputGrayImage, m_geometry.preCropAreaInOriginalCs,
                                    m_inputs.xform.transform(), m_geometry.workingBoundingRect);
    if (m_images.colorOriginal) {
      assert(dst.format() == QImage::Format_Indexed8);
      QImage colorImg = transform(m_images.inputOrigImage, m_inputs.xform.transform(), m_geometry.workingBoundingRect,
                                  OutsidePixels::assumeColor(m_outsideBackgroundColor));
      adjustBrightnessGrayscale(colorImg, dst);
      dst = colorImg;
    }
  } else {
    if (!m_images.colorOriginal) {
      dst = transformToGray(m_images.inputGrayImage, m_inputs.xform.transform(), m_geometry.workingBoundingRect,
                            OutsidePixels::assumeColor(m_outsideBackgroundColor));
    } else {
      dst = transform(m_images.inputOrigImage, m_inputs.xform.transform(), m_geometry.workingBoundingRect,
                      OutsidePixels::assumeColor(m_outsideBackgroundColor));
    }
  }
  m_inputs.status.throwIfCancelled();
  return dst;
}

QImage detail::Processor::prepareForBinarization(const QImage& image) const {
  QImage prepared = dimColoredPixels(image, m_options.colorParams.blackWhiteOptions().getColoredDimming());
  if (!m_renderParams.needSavitzkyGolaySmoothing()) {
    return prepared;
  }
  prepared = detail::smoothToGrayscale(prepared, m_options.dpi);
  if (m_inputs.dbg) {
    m_inputs.dbg->add(prepared, "smoothed");
  }
  m_inputs.status.throwIfCancelled();
  return prepared;
}

OutputImage detail::Processor::produceBinaryOutput(BinaryImage bwContent,
                                                   const QImage& colorImage,
                                                   const ZoneSet& fillZones,
                                                   const std::function<QPointF(const QPointF&)>& origToOutput) const {
  if (!m_renderParams.needColorSegmentation()) {
    if (!m_images.blackOnWhite) {
      bwContent.invert();
    }

    detail::applyFillZonesInPlace(bwContent, fillZones, origToOutput);

    return OutputImage(bwContent.toQImage());
  }
  QImage segmentedImage = colorText(bwContent, colorImage);
  bwContent.release();

  if (!m_images.blackOnWhite) {
    segmentedImage.invertPixels();
  }

  detail::applyFillZonesInPlace(segmentedImage, fillZones, origToOutput, false);
  if (m_inputs.dbg) {
    m_inputs.dbg->add(segmentedImage, "segmented_with_fill_zones");
  }
  m_inputs.status.throwIfCancelled();

  return OutputImage(segmentedImage);
}

void detail::Processor::combineMixedOutput(QImage& image,
                                           const BinaryImage& bwContent,
                                           const BinaryImage& bwMask) const {
  if (!m_renderParams.needColorSegmentation()) {
    if (m_renderParams.originalBackground()) {
      combineImages(image, bwContent);
    } else {
      combineImages(image, bwContent, bwMask);
    }
  } else {
    QImage segmentedImage = colorText(bwContent, image);

    if (m_renderParams.originalBackground()) {
      combineImages(image, segmentedImage);
    } else {
      combineImages(image, segmentedImage, bwMask);
    }
  }

  if (m_inputs.dbg) {
    m_inputs.dbg->add(image, "combined");
  }

  if (m_renderParams.originalBackground()) {
    detail::reserveBlackAndWhite(image, bwContent.inverted());
  } else {
    detail::reserveBlackAndWhite(image, bwMask.inverted());
  }
  m_inputs.status.throwIfCancelled();
}

OutputImage detail::Processor::finalizeNonBinaryOutput(
    QImage& image,
    BinaryImage* bwContentOutput,
    const BinaryImage& bwContentMaskOutput,
    const ZoneSet& fillZones,
    const std::function<QPointF(const QPointF&)>& origToOutput) const {
  if (!m_images.blackOnWhite) {
    image.invertPixels();
  }

  // applyFillZonesToMixedInPlace() re-binarizes the non-picture areas, which would
  // wipe out the original background, so paint fill zones directly in that mode.
  if (m_renderParams.mixedOutput() && m_renderParams.needBinarization() && !m_renderParams.originalBackground()) {
    detail::applyFillZonesToMixedInPlace(image, fillZones, origToOutput, bwContentMaskOutput,
                                         !m_renderParams.needColorSegmentation());
  } else {
    detail::applyFillZonesInPlace(image, fillZones, origToOutput);
  }
  if (m_renderParams.originalBackground()) {
    assert(bwContentOutput != nullptr);
    detail::applyFillZonesToMask(*bwContentOutput, fillZones, origToOutput);
    rasterOp<RopAnd<RopSrc, RopDst>>(*bwContentOutput, bwContentMaskOutput);
  }
  if (m_inputs.dbg) {
    m_inputs.dbg->add(image, "fillZones");
  }
  m_inputs.status.throwIfCancelled();

  if (m_renderParams.posterize() && !m_renderParams.needBinarization()) {
    image = posterizeImage(image);
  }

  if (m_renderParams.splitOutput()) {
    if (!m_renderParams.originalBackground()) {
      return OutputImage(image, bwContentMaskOutput, getForegroundType());
    }
    assert(bwContentOutput != nullptr);
    return OutputImage(image, *bwContentOutput, getForegroundType(), bwContentMaskOutput.inverted());
  }
  return OutputImage(image);
}

}  // namespace output
