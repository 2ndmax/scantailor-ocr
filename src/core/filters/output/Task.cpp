// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Task.h"
#include "TaskResult.h"

#include <utility>

#include "DebugImagesImpl.h"
#include "DespeckleState.h"
#include "DespeckleVisualization.h"
#include "FilterData.h"
#include "OutputFiles.h"
#include "OutputImageCache.h"
#include "OutputRenderPlan.h"
#include "PageResult.h"
#include "Settings.h"
#include "TaskStatus.h"
#include "ThumbnailPixmapCache.h"

using namespace dewarping;

namespace output {
bool isUpToDate(const ImageTransformation& xform,
                const QPolygonF& contentRectPhys,
                const PageId& pageId,
                const Options& options) {
  const auto& settings = options.settings;
  const Params params = settings->getParams(pageId);
  ImageTransformation newXform(xform);
  newXform.postScaleToDpi(params.outputDpi());
  const std::unique_ptr<OutputParams> storedOutputParams(settings->getOutputParams(pageId));
  if (!storedOutputParams) {
    return false;
  }
  const OutputRenderPlan plan(*settings, pageId, params, newXform, contentRectPhys, options.outFileNameGen);
  return plan.isUpToDate(*storedOutputParams, /*interactive=*/false);
}

FilterResultPtr process(const TaskStatus& status,
                        const FilterData& data,
                        const QPolygonF& contentRectPhys,
                        const PageId& pageId,
                        const Options& options,
                        const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                        std::shared_ptr<AbstractFilter> filter,
                        const bool batch,
                        const bool debug) {
  status.throwIfCancelled();

  const bool debugActive = !batch && debug;
  std::unique_ptr<DebugImages> dbg;
  if (debugActive) {
    dbg = std::make_unique<DebugImagesImpl>();
  }

  const auto& settings = options.settings;
  Params params = settings->getParams(pageId);

  ImageTransformation newXform(data.xform());
  newXform.postScaleToDpi(params.outputDpi());

  const std::unique_ptr<OutputParams> storedOutputParams(settings->getOutputParams(pageId));
  if (storedOutputParams
      && storedOutputParams->outputImageParams().params().pictureShapeOptions() != params.pictureShapeOptions()) {
    settings->setAutoZonesFound(pageId, false);
  }

  OutputRenderPlan plan(*settings, pageId, params, newXform, contentRectPhys, options.outFileNameGen);
  OutputFiles files;
  const bool upToDate = storedOutputParams && plan.isUpToDate(*storedOutputParams, !batch);
  bool loadedFromCache = false;
  bool fromRamCache = false;
  bool wroteOutput = false;
  QImage cachedDownscaledOutput;
  if (upToDate && !batch) {
    if (options.imageCache) {
      const OutputImageCache::Key ramKey = OutputImageCache::Key::build(plan);
      OutputImageCache::Value cached;
      if (options.imageCache->find(pageId, ramKey, cached)) {
        files.image = std::move(cached.outputImage);
        files.automask = cached.automask;
        files.speckles = cached.speckles;
        cachedDownscaledOutput = std::move(cached.downscaledOutputImage);
        loadedFromCache = true;
        fromRamCache = true;
      }
    }
    if (!loadedFromCache) {
      loadedFromCache = files.load(plan);
      if (!loadedFromCache && options.imageCache) {
        options.imageCache->invalidate(pageId);
      }
    }
  }

  if (!upToDate || (!batch && !loadedFromCache)) {
    DistortionModel distortionModel;
    if (params.dewarpingOptions().dewarpingMode() == MANUAL) {
      distortionModel = params.distortionModel();
    }

    OutputImage outputImage
        = plan.generator.process(status, data, plan.pictureZones, plan.fillZones, distortionModel,
                                 params.depthPerception(), plan.render.mixedOutput() ? &files.automask : nullptr,
                                 plan.writeSpeckles ? &files.speckles : nullptr, dbg.get(),
                                 pageForRendering(settings, pageId,
                                                  options.processingOptions.blackOnWhiteDetection
                                                      && options.processingOptions.blackOnWhiteAtOutput));

    params = settings->getParams(pageId);
    const DewarpingMode dewarpingMode = params.dewarpingOptions().dewarpingMode();
    const bool widthCorrectionChanged
        = (dewarpingMode == MANUAL)
          && !distortionModel.widthCorrection().matches(params.distortionModel().widthCorrection());
    if ((params.dewarpingOptions().findsCurvesItself() || widthCorrectionChanged) && distortionModel.isValid()) {
      // Only this field: writing back all of params would undo concurrent GUI edits.
      settings->setDistortionModel(pageId, distortionModel);
      params = settings->getParams(pageId);
      plan.imageParams.setDistortionModel(distortionModel);
    }
    plan.imageParams.setBlackOnWhite(params.isBlackOnWhite());
    plan.imageParams.setOutputProcessingParams(settings->getOutputProcessingParams(pageId));

    if (files.write(plan, std::move(outputImage), pageId, options.outFileNameGen,
                    options.processingOptions.tiffCompression, thumbnailCache.get(), batch)) {
      settings->setOutputParams(pageId, OutputFiles::fileParams(plan));
      wroteOutput = true;
    } else {
      settings->removeOutputParams(pageId);
      if (options.imageCache) {
        options.imageCache->invalidate(pageId);
      }
    }

    if (thumbnailCache) {
      thumbnailCache->recreateThumbnail(ImageId(plan.paths.mainFile), files.image);
    }
  }

  if (batch) {
    return std::make_shared<PageResult>(std::move(filter), pageId);
  }

  DespeckleState despeckleState;
  DespeckleVisualization despeckleVisualization;
  if (options.lastTab == TAB_DESPECKLING) {
    // Constructing DespeckleState and DespeckleVisualization takes noticeable time,
    // so only build them eagerly when the despeckling tab is the active view.
    despeckleState = DespeckleState(files.image, files.speckles, params.despeckleLevel(), params.outputDpi());
    despeckleVisualization = despeckleState.visualize();
  }
  const bool buildDownscaledOrig = (options.lastTab == TAB_DEWARPING) || (options.lastTab == TAB_PICTURE_ZONES);
  auto taskResult = std::make_shared<TaskResult>(
      std::move(filter), settings, std::move(dbg), params, newXform, plan.generator.outputContentRect(), pageId,
      data.origImage(), files.image, files.automask, files.speckles, despeckleState, despeckleVisualization,
      buildDownscaledOrig, debugActive, cachedDownscaledOutput);
  if (options.imageCache && (loadedFromCache || wroteOutput) && !fromRamCache && !files.image.isNull()
      && !taskResult->downscaledOutputImage().isNull()) {
    const OutputImageCache::Key ramKey = OutputImageCache::Key::build(plan);
    options.imageCache->store(
        pageId, ramKey,
        OutputImageCache::Value{files.image, taskResult->downscaledOutputImage(), files.automask, files.speckles});
  }
  return taskResult;
}
}  // namespace output
