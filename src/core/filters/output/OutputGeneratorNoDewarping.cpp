// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputGenerator.h"

#include <ColoredDimming.h>
#include <DrawOver.h>
#include <RasterOp.h>
#include <imageproc/BackgroundColorCalculator.h>
#include <imageproc/ImageCombination.h>

#include <QColor>
#include <QImage>
#include <new>

#include "DebugImages.h"
#include "OutputGeneratorProcessor.h"
#include "OutputImageOps.h"
#include "OutputZoneOps.h"
#include "TaskStatus.h"

using namespace imageproc;
namespace output {
OutputImage detail::Processor::processWithoutDewarping(ZoneSet& pictureZones,
                                                       const ZoneSet& fillZones,
                                                       BinaryImage* autoPictureMask,
                                                       BinaryImage* specklesImage) {
  QImage maybeNormalized;
  BinaryImage bwContent, bwContentMaskOutput, bwContentOutput;
  const std::function<QPointF(const QPointF&)> origToOutput(
      [xform = m_inputs.xform.transform()](const QPointF& pt) { return xform.map(pt); });

  maybeNormalized = transformToWorkingCs(m_renderParams.normalizeIllumination());
  if (m_inputs.dbg) {
    m_inputs.dbg->add(maybeNormalized, "maybeNormalized");
  }

  applyEnhancementFilters(maybeNormalized);

  // Skip the normalized background estimate when nothing after this point can read it:
  // - binary output only reads it for posterized color segmentation (colorText -> posterizeImage);
  // - mixed output with binarization and without color normalization restores
  //   m_initialOutsideBackgroundColor in completeMixedBinarization() before reading it.
  const bool normalizedBackgroundUnused
      = (m_renderParams.binaryOutput() && !(m_renderParams.needColorSegmentation() && m_renderParams.posterize()))
        || (m_renderParams.mixedOutput() && m_renderParams.needBinarization()
            && !m_renderParams.normalizeIlluminationColor());
  if (m_renderParams.normalizeIllumination() && !normalizedBackgroundUnused) {
    m_outsideBackgroundColor
        = BackgroundColorCalculator::calcDominantBackgroundColor(maybeNormalized, m_geometry.outCropAreaInWorkingCs);
  }

  m_inputs.status.throwIfCancelled();

  if (m_renderParams.binaryOutput() || m_renderParams.mixedOutput()) {
    bwContent
        = binarizeAndSmooth(maybeNormalized, &m_geometry.contentAreaInWorkingCs, nullptr, "binarized_and_cropped");
  }

  // (BW only / Color segment) begin
  if (m_renderParams.binaryOutput()) {
    if (!m_renderParams.needColorSegmentation()) {
      // Save memory before allocating dst and despeckling; color segmentation still reads maybeNormalized below.
      maybeNormalized = QImage();
    }
    BinaryImage dst(m_geometry.targetSize, WHITE);
    rasterOp<RopSrc>(dst, m_geometry.croppedContentRect, bwContent, m_geometry.contentRectInWorkingCs.topLeft());
    bwContent.release();  // Save memory.

    // It's important to keep despeckling the very last operation
    // affecting the binary part of the output. That's because
    // we will be reconstructing the input to this despeckling
    // operation from the final output file.
    maybeDespeckleInPlace(dst, m_inputs.outRect, m_inputs.outRect, m_options.despeckleLevel, specklesImage,
                          m_options.dpi);

    QImage colorImage;
    if (m_renderParams.needColorSegmentation()) {
      colorImage = QImage(m_geometry.targetSize, maybeNormalized.format());
      if (maybeNormalized.format() == QImage::Format_Indexed8) {
        colorImage.setColorTable(maybeNormalized.colorTable());
      }
      colorImage.fill(Qt::white);
      drawOver(colorImage, m_geometry.croppedContentRect, maybeNormalized, m_geometry.contentRectInWorkingCs);
    }
    maybeNormalized = QImage();
    return produceBinaryOutput(dst, colorImage, fillZones, origToOutput);
  }
  // (BW only / Color segment) end

  // Mixed begin
  if (m_renderParams.mixedOutput()) {
    const BinaryImage bwMask = buildWorkingPictureMask(GrayImage(maybeNormalized), &bwContent, pictureZones,
                                                       autoPictureMask, true, "bwMask");

    if (m_renderParams.needBinarization()) {
      completeMixedBinarization(maybeNormalized, bwContent, bwMask, m_geometry.workingBoundingRect, specklesImage,
                                [this] { return transformToWorkingCs(false); });

      if (m_renderParams.originalBackground()) {
        bwContentOutput = BinaryImage(m_geometry.targetSize, WHITE);
        rasterOp<RopSrc>(bwContentOutput, m_geometry.croppedContentRect, bwContent,
                         m_geometry.contentRectInWorkingCs.topLeft());
      }
      // Release only now: the original background branches above still read bwContent.
      bwContent.release();  // Save memory.
    }

    applyPhotoAdjustments(maybeNormalized, &bwMask);

    bwContentMaskOutput = BinaryImage(m_geometry.targetSize, BLACK);
    rasterOp<RopSrc>(bwContentMaskOutput, m_geometry.croppedContentRect, bwMask,
                     m_geometry.contentRectInWorkingCs.topLeft());
  }
  // Mixed end

  if (!m_renderParams.mixedOutput()) {
    applyPhotoAdjustments(maybeNormalized, nullptr);
  }

  assert(!m_geometry.targetSize.isEmpty());
  QImage dst(m_geometry.targetSize, maybeNormalized.format());
  if (maybeNormalized.format() == QImage::Format_Indexed8) {
    dst.setColorTable(maybeNormalized.colorTable());
  }

  if (dst.isNull()) {
    // Both the constructor and setColorTable() above can leave the image null.
    throw std::bad_alloc();
  }

  decideOutsideBackgroundColor();

  detail::fillMarginsInPlace(maybeNormalized, m_geometry.contentAreaInWorkingCs, m_outsideBackgroundColor);
  dst.fill(m_outsideBackgroundColor);

  drawOver(dst, m_geometry.croppedContentRect, maybeNormalized, m_geometry.contentRectInWorkingCs);
  maybeNormalized = QImage();

  return finalizeNonBinaryOutput(dst, m_renderParams.originalBackground() ? &bwContentOutput : nullptr,
                                 bwContentMaskOutput, fillZones, origToOutput);
}
}  // namespace output
