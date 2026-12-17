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
#include "OutputGenerator.h"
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
  const RenderParams renderParams(params.colorParams(), params.splittingOptions());

  ImageTransformation newXform(data.xform());
  newXform.postScaleToDpi(params.outputDpi());

  const QFileInfo sourceFileInfo(pageId.imageId().filePath());
  const auto& outDir = options.outFileNameGen.outDir();
  const auto paths = options.outFileNameGen.pathsFor(pageId);
  const bool needPictureEditor = renderParams.mixedOutput() && !batch;
  const bool needSpecklesImage = ((params.despeckleLevel() != .0) && renderParams.needBinarization() && !batch);

  const std::unique_ptr<OutputParams> storedOutputParams(settings->getOutputParams(pageId));
  if (storedOutputParams
      && storedOutputParams->outputImageParams().params().pictureShapeOptions() != params.pictureShapeOptions()) {
    OutputProcessingParams outputProcessingParams = settings->getOutputProcessingParams(pageId);
    outputProcessingParams.setAutoZonesFound(false);
    settings->setOutputProcessingParams(pageId, outputProcessingParams);
  }

  const OutputGenerator generator(newXform, contentRectPhys);
  OutputImageParams newOutputImageParams(generator.outputImageSize(), generator.outputContentRect(), newXform, params,
                                         settings->getOutputProcessingParams(pageId));
  ZoneSet newPictureZones(settings->pictureZonesForPage(pageId));
  const ZoneSet newFillZones(settings->fillZonesForPage(pageId));

  QImage outImg;
  BinaryImage automaskImg;
  BinaryImage specklesImg;
  const bool upToDate
      = storedOutputParams
        && storedOutputParams->isUpToDate(newOutputImageParams, newPictureZones, newFillZones, sourceFileInfo, paths,
                                          renderParams, needPictureEditor, needSpecklesImage);
  const bool needReprocess = !upToDate
                             || (!batch
                                 && !loadCachedOutputs(paths, renderParams, needPictureEditor, needSpecklesImage,
                                                       outImg, automaskImg, specklesImg));

  if (needReprocess) {
    // Even in batch processing mode we should still write automask/speckles for interactive viewing/redespeckling.
    const bool writeAutomask = renderParams.mixedOutput();
    const bool writeSpecklesFile = ((params.despeckleLevel() != .0) && renderParams.needBinarization());

    DistortionModel distortionModel;
    if (params.dewarpingOptions().dewarpingMode() == MANUAL) {
      distortionModel = params.distortionModel();
    }

    OutputImage outputImage = generator.process(
        status, data, newPictureZones, newFillZones, distortionModel, params.depthPerception(),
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
      newOutputImageParams.setDistortionModel(distortionModel);
    }
    newOutputImageParams.setBlackOnWhite(params.isBlackOnWhite());
    newOutputImageParams.setOutputProcessingParams(settings->getOutputProcessingParams(pageId));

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
          pageId, OutputParams(newOutputImageParams, OutputFileParams(sourceFileInfo),
                               OutputFileParams(QFileInfo(paths.mainFile)),
                               optFileParams(renderParams.splitOutput(), paths.foreground),
                               optFileParams(renderParams.splitOutput(), paths.background),
                               optFileParams(renderParams.originalBackground(), paths.originalBackground),
                               optFileParams(writeAutomask, paths.automask),
                               optFileParams(writeSpecklesFile, paths.speckles), newPictureZones, newFillZones));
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
                                      generator.outputContentRect(), pageId, data.origImage(), outImg, automaskImg,
                                      despeckleState, despeckleVisualization, debugActive);
}
}  // namespace output
