// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Task.h"
#include "TaskResult.h"

#include <ImageLoadErrors.h>
#include <TiffWriter.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <stdexcept>
#include <utility>

#include "DebugImagesImpl.h"
#include "DespeckleState.h"
#include "DespeckleVisualization.h"
#include "FilterData.h"
#include "ImageLoader.h"
#include "OutputFileNameGenerator.h"
#include "OutputRenderPlan.h"
#include "OutputImage.h"
#include "PageResult.h"
#include "RenderParams.h"
#include "Settings.h"
#include "TaskStatus.h"
#include "ThumbnailPixmapCache.h"
#include "Utils.h"

using namespace imageproc;
using namespace dewarping;

namespace output {
namespace {
bool ensureOutputSubdir(const QString& baseOutDir, const QString& filePath) {
  return QDir(baseOutDir).exists() && QDir().mkpath(QFileInfo(filePath).absolutePath());
}

QImage loadImageFile(const QString& filePath) {
  QFile file(filePath);
  return file.open(QIODevice::ReadOnly) ? ImageLoader::load(file, 0) : QImage();
}

bool loadBinaryMask(const QString& filePath, const QSize& expectedSize, BinaryImage& img) {
  img = BinaryImage(loadImageFile(filePath));
  return !img.isNull() && img.size() == expectedSize;
}

bool writeMaskFile(const QString& outDir,
                   const QString& filePath,
                   const BinaryImage& maskImg,
                   const TiffCompression& tiffCompression) {
  return ensureOutputSubdir(outDir, filePath) && TiffWriter::writeImage(filePath, maskImg.toQImage(), tiffCompression);
}

bool loadCachedOutputs(const OutputPaths& paths,
                       const RenderParams& renderParams,
                       const bool needPictureEditor,
                       const bool needSpecklesImage,
                       QImage& outImg,
                       BinaryImage& automaskImg,
                       BinaryImage& specklesImg) {
  outImg = loadImageFile(paths.mainFile);
  if (outImg.isNull() && renderParams.splitOutput()) {
    const QImage fg = loadImageFile(paths.foreground);
    const QImage bg = loadImageFile(paths.background);
    const QImage origBg = renderParams.originalBackground() ? loadImageFile(paths.originalBackground) : QImage();
    if (!renderParams.originalBackground() || !origBg.isNull()) {
      try {
        outImg = OutputImage::composeSplitLayers(fg, bg, origBg);
      } catch (const std::invalid_argument&) {
        // A layer file couldn't be read: outImg stays null, so the page is processed anew.
      }
    }
  }
  if (outImg.isNull()) {
    return false;
  }
  if (needPictureEditor && !loadBinaryMask(paths.automask, outImg.size(), automaskImg)) {
    return false;
  }
  // A file of another size (e.g. copied back from an earlier run) would be read outside.
  return !needSpecklesImage || loadBinaryMask(paths.speckles, outImg.size(), specklesImg);
}
}  // namespace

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
  const auto& paths = plan.paths;
  const auto& renderParams = plan.render;
  QImage outImg;
  BinaryImage automaskImg;
  BinaryImage specklesImg;
  const bool upToDate = storedOutputParams && plan.isUpToDate(*storedOutputParams, !batch);
  const bool needReprocess = !upToDate || (!batch && !loadCachedOutputs(paths, renderParams, renderParams.mixedOutput(),
                                                                        plan.writeSpeckles, outImg, automaskImg,
                                                                        specklesImg));

  if (needReprocess) {
    const auto& outDir = options.outFileNameGen.outDir();
    const bool writeAutomask = renderParams.mixedOutput();
    const bool writeSpecklesFile = plan.writeSpeckles;

    DistortionModel distortionModel;
    if (params.dewarpingOptions().dewarpingMode() == MANUAL) {
      distortionModel = params.distortionModel();
    }

    OutputImage outputImage = plan.generator.process(
        status, data, plan.pictureZones, plan.fillZones, distortionModel, params.depthPerception(),
        writeAutomask ? &automaskImg : nullptr, writeSpecklesFile ? &specklesImg : nullptr, dbg.get(), pageId, settings,
        options.processingOptions.blackOnWhiteDetection && options.processingOptions.blackOnWhiteAtOutput);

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

    const auto& compression = options.processingOptions.tiffCompression;
    bool invalidateParams = false;
    if (renderParams.splitOutput()) {
      if (!outputImage.hasSplitLayers()) {
        ImageLoadErrorReporter::instance().reportWriteFailure(
            paths.foreground,
            QStringList(QCoreApplication::translate("output::Task", "The split output layers could not be created.")));
        invalidateParams = true;
      } else if (!ensureOutputSubdir(outDir, paths.foreground) || !ensureOutputSubdir(outDir, paths.background)
                 || !TiffWriter::writeImage(paths.foreground, outputImage.getForegroundImage(), compression)
                 || !TiffWriter::writeImage(paths.background, outputImage.getBackgroundImage(), compression)) {
        invalidateParams = true;
      }
      if (renderParams.originalBackground()) {
        if (!outputImage.hasOriginalBackground()) {
          ImageLoadErrorReporter::instance().reportWriteFailure(
              paths.originalBackground, QStringList(QCoreApplication::translate(
                                            "output::Task", "The original background layer could not be created.")));
          invalidateParams = true;
        } else if (!ensureOutputSubdir(outDir, paths.originalBackground)
                   || !TiffWriter::writeImage(paths.originalBackground, outputImage.getOriginalBackgroundImage(),
                                              compression)) {
          invalidateParams = true;
        }
      }
    }

    outImg = outputImage.toImage();
    outputImage = OutputImage();

    if (!renderParams.originalBackground()) {
      QFile::remove(paths.originalBackground);
    }
    if (!renderParams.splitOutput()) {
      QFile::remove(paths.foreground);
      QFile::remove(paths.background);
    }

    if (!TiffWriter::writeImage(paths.mainFile, outImg, compression)) {
      invalidateParams = true;
    } else {
      Utils::removePageFiles(options.outFileNameGen, {pageId}, thumbnailCache.get(), true);
      if (!batch || thumbnailCache) {
        // Show the stored file rather than the computed image (e.g. with lossy JPEG compression).
        const QImage storedImg = loadImageFile(paths.mainFile);
        if (!storedImg.isNull() && (storedImg.size() == outImg.size())) {
          outImg = storedImg;
        }
      }
    }

    if (writeSpecklesFile && specklesImg.isNull()) {
      BinaryImage(outImg.size(), WHITE).swap(specklesImg);
    }
    if (writeAutomask && !writeMaskFile(outDir, paths.automask, automaskImg, compression)) {
      invalidateParams = true;
    }
    if (writeSpecklesFile && !writeMaskFile(outDir, paths.speckles, specklesImg, compression)) {
      invalidateParams = true;
    }

    if (invalidateParams) {
      settings->removeOutputParams(pageId);
    } else {
      const auto optFileParams = [](bool enabled, const QString& path) {
        return enabled ? OutputFileParams(QFileInfo(path)) : OutputFileParams();
      };
      settings->setOutputParams(
          pageId, OutputParams(plan.imageParams, OutputFileParams(plan.source),
                               OutputFileParams(QFileInfo(paths.mainFile)),
                               optFileParams(renderParams.splitOutput(), paths.foreground),
                               optFileParams(renderParams.splitOutput(), paths.background),
                               optFileParams(renderParams.originalBackground(), paths.originalBackground),
                               optFileParams(writeAutomask, paths.automask),
                               optFileParams(writeSpecklesFile, paths.speckles), plan.pictureZones, plan.fillZones));
    }

    if (thumbnailCache) {
      thumbnailCache->recreateThumbnail(ImageId(paths.mainFile), outImg);
    }
  }

  if (batch) {
    return std::make_shared<PageResult>(std::move(filter), pageId);
  }

  const DespeckleState despeckleState(outImg, specklesImg, params.despeckleLevel(), params.outputDpi());
  DespeckleVisualization despeckleVisualization;
  if (options.lastTab == TAB_DESPECKLING) {
    // Constructing DespeckleVisualization takes noticeable time, so only build it eagerly if shown.
    despeckleVisualization = despeckleState.visualize();
  }
  return std::make_shared<TaskResult>(std::move(filter), settings, std::move(dbg), params, newXform,
                                      plan.generator.outputContentRect(), pageId, data.origImage(), outImg, automaskImg,
                                      despeckleState, despeckleVisualization, debugActive);
}
}  // namespace output
