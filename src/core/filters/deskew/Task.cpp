// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Task.h"
#include "Params.h"
#include "TaskResult.h"

#include <BinaryImage.h>
#include <BlackOnWhiteEstimator.h>
#include <Morphology.h>
#include <OrthogonalRotation.h>
#include <RasterOp.h>
#include <ReduceThreshold.h>
#include <SeedFill.h>
#include <SkewFinder.h>
#include <UpscaleIntegerTimes.h>
#include <imageproc/Grayscale.h>
#include <imageproc/PolygonRasterizer.h>
#include <imageproc/RotateOrthogonally.h>

#include <QSize>
#include <utility>

#include "DebugImagesImpl.h"
#include "Dpi.h"
#include "Dpm.h"
#include "FilterData.h"
#include "ImageSettings.h"
#include "ObliqueFinder.h"
#include "PageResult.h"
#include "Settings.h"
#include "TaskStatus.h"

namespace deskew {
using namespace imageproc;

namespace {
int from150dpi(int size, int targetDpi) {
  const int newSize = (size * targetDpi + 75) / 150;
  if (newSize < 1) {
    return 1;
  }
  return newSize;
}

QSize from150dpi(const QSize& size, const Dpi& targetDpi) {
  const int width = from150dpi(size.width(), targetDpi.horizontal());
  const int height = from150dpi(size.height(), targetDpi.vertical());
  return QSize(width, height);
}

void updateFilterData(const TaskStatus& status,
                      FilterData& data,
                      const PageId& pageId,
                      ImageSettings& imageSettings,
                      const bool blackOnWhiteDetection,
                      DebugImages* dbg,
                      const bool needUpdate) {
  const std::unique_ptr<ImageSettings::PageParams> params = imageSettings.getPageParams(pageId);
  if (!needUpdate && params) {
    data.updateImageParams(*params);
  } else {
    const GrayImage& img = data.grayImage();
    BinaryImage mask(img.size(), BLACK);
    // The gray image isn't transformed yet.
    PolygonRasterizer::fillExcept(mask, WHITE, data.xform().origPreCropArea(), Qt::WindingFill);
    bool isBlackOnWhite = true;
    if (blackOnWhiteDetection) {
      isBlackOnWhite = BlackOnWhiteEstimator::isBlackOnWhite(data.grayImage(), data.xform(), status, dbg);
    }
    ImageSettings::PageParams newParams(BinaryThreshold::otsuThreshold(GrayscaleHistogram(img, mask)), isBlackOnWhite);

    imageSettings.setPageParams(pageId, newParams);
    data.updateImageParams(newParams);
  }
}

void selectMeasurementParams(Params& current, const Settings::Snapshot& snapshot, const bool defaultAutoOblique) {
  const Params* const previous = snapshot.params.get();
  // A pending page edit takes priority over the stored mode and the project default.
  const bool autoOblique = snapshot.pendingAutoOblique ? snapshot.pendingAutoOblique->enabled
                                                       : (previous ? previous->autoOblique() : defaultAutoOblique);
  current.setObliqueMode(autoOblique ? MODE_AUTO : MODE_MANUAL);

  if (!previous) {
    return;
  }
  // Keep manual angles even for an empty crop. Unmeasurable automatic angles stay at zero.
  current.setDetection(previous->detection());
  if (previous->mode() == MODE_MANUAL) {
    current.setMode(MODE_MANUAL);
    current.setDeskewAngle(previous->deskewAngle());
  }
  if (!autoOblique && !previous->autoOblique()) {
    current.setObliqueAngle(previous->obliqueAngle());
  }
}

Dpm rotatedResolution(const FilterData& data) {
  Dpm rawDpm(data.origImage());
  if (rawDpm.isNull()) {
    const Dpi& origDpi = data.xform().origDpi();
    rawDpm = Dpm(origDpi.isNull() ? Dpi(300, 300) : origDpi);
  }
  return Dpm(data.xform().preRotation().rotate(rawDpm.toSize()));
}

void measureAngles(const TaskStatus& status,
                   const FilterData& data,
                   const QRect& boundedImageArea,
                   DebugImages* dbg,
                   Params& current) {
  if (!boundedImageArea.isValid()) {
    return;
  }

  BinaryImage rotatedImage(
      orthogonalRotation(BinaryImage(data.grayImageBlackOnWhite(), boundedImageArea, data.bwThresholdBlackOnWhite()),
                         data.xform().preRotation().toDegrees()));
  if (dbg) {
    dbg->add(rotatedImage, "bw_rotated");
  }

  const Dpm rotatedDpm = rotatedResolution(data);
  cleanup(status, rotatedImage, Dpi(rotatedDpm));
  if (dbg) {
    dbg->add(rotatedImage, "after_cleanup");
  }

  status.throwIfCancelled();

  SkewFinder skewFinder;
  skewFinder.setResolutionRatio((double) rotatedDpm.horizontal() / rotatedDpm.vertical());
  if (current.mode() == MODE_AUTO) {
    current.setDeskewAngle(findDeskewAngle(skewFinder, rotatedImage, current.detection()).value_or(0));
  }
  if (current.autoOblique()) {
    current.setObliqueAngle(
        findObliqueAngle(status, rotatedImage, current.deskewAngle(), skewFinder.resolutionRatio()).value_or(0));
  }
}

void refreshStoredDeskew(FilterData& data, const Settings& settings, const PageId& pageId) {
  if (const std::unique_ptr<Params> latest = settings.getPageParams(pageId)) {
    ImageTransformation latestXform(data.xform());
    latestXform.setDeskew(latest->deskewAngle(), latest->obliqueAngle());
    data.setXform(latestXform);
  }
}

FilterResultPtr finishDeskew(FilterData& data,
                             const PageId& pageId,
                             const Params& current,
                             std::shared_ptr<AbstractFilter>&& filter,
                             std::unique_ptr<DebugImages>&& dbg,
                             const StepMode mode) {
  ImageTransformation newXform(data.xform());
  newXform.setDeskew(current.deskewAngle(), current.obliqueAngle());

  if (mode == StepMode::CONTINUE) {
    data.setXform(newXform);
    return nullptr;
  }
  if (mode == StepMode::BATCH_END) {
    return std::make_shared<PageResult>(std::move(filter), pageId);
  }
  return std::make_shared<TaskResult>(std::move(filter), std::move(dbg), data.origImage(), pageId, newXform, current);
}
}  // namespace

FilterResultPtr process(const TaskStatus& status,
                        FilterData& data,
                        const PageId& pageId,
                        const std::shared_ptr<Settings>& settings,
                        const std::shared_ptr<ImageSettings>& imageSettings,
                        const Options& options,
                        std::shared_ptr<AbstractFilter> filter,
                        const StepMode mode,
                        const bool debug) {
  status.throwIfCancelled();

  std::unique_ptr<DebugImages> dbg;
  if ((mode == StepMode::INTERACTIVE_END) && debug) {
    dbg = std::make_unique<DebugImagesImpl>();
  }

  const Dependencies deps(data.xform().preCropArea(), data.xform().preRotation());

  const Settings::Snapshot snapshot = settings->snapshot(pageId);
  const Params* const previous = snapshot.params.get();
  updateFilterData(status, data, pageId, *imageSettings, options.blackOnWhiteDetection, dbg.get(),
                   !previous || !deps.matches(previous->dependencies()));

  const bool measure = !previous || previous->needsRemeasure(deps);
  Params current(0, 0, deps, MODE_AUTO, MODE_MANUAL, options.defaultDetection);
  std::optional<uint64_t> pendingGeneration;
  if (!measure) {
    current = *previous;
    current.setDependencies(deps);
  } else {
    const QRectF imageArea(data.xform().transformBack().mapRect(data.xform().resultingRect()));
    const QRect boundedImageArea(imageArea.toRect().intersected(data.origImage().rect()));

    status.throwIfCancelled();

    // Use the snapshotted pending request and only consume it on atomic commit.
    if (snapshot.pendingAutoOblique) {
      pendingGeneration = snapshot.pendingAutoOblique->generation;
    }
    selectMeasurementParams(current, snapshot, options.autoObliqueByDefault);
    measureAngles(status, data, boundedImageArea, dbg.get(), current);
  }

  if (!settings->commitMeasuredParams(pageId, snapshot.revision, current, pendingGeneration)) {
    if (mode == StepMode::CONTINUE) {
      refreshStoredDeskew(data, *settings, pageId);
    }
    return nullptr;
  }
  if (measure) {
    status.throwIfCancelled();
  }

  return finishDeskew(data, pageId, current, std::move(filter), std::move(dbg), mode);
}

void cleanup(const TaskStatus& status, BinaryImage& image, const Dpi& dpi) {
  // We don't have to clean up every piece of garbage.
  // The only concern are the horizontal shadows, which we remove here.

  Dpi reducedDpi(dpi);
  BinaryImage reducedImage;

  {
    ReduceThreshold reductor(image);
    while (reducedDpi.horizontal() >= 200 && reducedDpi.vertical() >= 200) {
      reductor.reduce(2);
      reducedDpi = Dpi(reducedDpi.horizontal() / 2, reducedDpi.vertical() / 2);
    }
    reducedImage = reductor.image();
  }

  status.throwIfCancelled();

  const QSize brick(from150dpi(QSize(200, 14), reducedDpi));
  BinaryImage opened(openBrick(reducedImage, brick, BLACK));
  reducedImage.release();

  status.throwIfCancelled();

  BinaryImage seed(upscaleIntegerTimes(opened, image.size(), WHITE));
  opened.release();

  status.throwIfCancelled();

  BinaryImage garbage(seedFill(seed, image, CONN8));
  seed.release();

  status.throwIfCancelled();

  rasterOp<RopSubtract<RopDst, RopSrc>>(image, garbage);
}

std::optional<double> findDeskewAngle(SkewFinder& skewFinder, const BinaryImage& image, const SkewDetection detection) {
  const Skew skew(detection == DETECT_TOP_EDGE ? skewFinder.findSkewFromTopEdge(image) : skewFinder.findSkew(image));
  if (skew.confidence() < Skew::GOOD_CONFIDENCE) {
    return std::nullopt;
  }
  return -skew.angle();
}

std::optional<double> findObliqueAngle(const TaskStatus& status,
                                       const BinaryImage& image,
                                       const double deskewAngleDeg,
                                       const double resolutionRatio) {
  // The text edges are measured along the lines, so the lines have to be horizontal first.
  return findObliqueFromTextEdges(deskewedMask(image, deskewAngleDeg, resolutionRatio), status, resolutionRatio);
}
}  // namespace deskew
