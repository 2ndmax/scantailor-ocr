// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Task.h"
#include "TaskResult.h"

#include <ImageLoadErrors.h>
#include <TiffWriter.h>

#include <QCoreApplication>
#include <QDir>
#include <stdexcept>
#include <utility>

#include "DebugImagesImpl.h"
#include "DespeckleState.h"
#include "DespeckleVisualization.h"
#include "FilterData.h"
#include "ImageLoader.h"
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
bool ensureOutputSubdir(const QString& baseOutDir, const QString& subdir) {
  return QDir(baseOutDir).exists() && QDir().mkpath(subdir);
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
                   const QString& maskDir,
                   const QString& filePath,
                   const BinaryImage& maskImg,
                   const TiffCompression& tiffCompression) {
  return ensureOutputSubdir(outDir, maskDir) && TiffWriter::writeImage(filePath, maskImg.toQImage(), tiffCompression);
}

struct OutputPaths {
  QString outDir;
  QFileInfo sourceFileInfo;
  QString outFilePath;
  QFileInfo outFileInfo;
  QString foregroundDir;
  QString backgroundDir;
  QString originalBackgroundDir;
  QString automaskDir;
  QString specklesDir;

  OutputPaths(const PageId& pageId, const OutputFileNameGenerator& gen)
      : outDir(gen.outDir()),
        sourceFileInfo(pageId.imageId().filePath()),
        outFilePath(gen.filePathFor(pageId)),
        outFileInfo(outFilePath),
        foregroundDir(Utils::foregroundDir(outDir)),
        backgroundDir(Utils::backgroundDir(outDir)),
        originalBackgroundDir(Utils::originalBackgroundDir(outDir)),
        automaskDir(Utils::automaskDir(outDir)),
        specklesDir(Utils::specklesDir(outDir)) {}

  QString inDir(const QString& dir) const { return QDir(dir).absoluteFilePath(outFileInfo.fileName()); }
};

bool loadCachedOutputs(const OutputPaths& paths,
                       const RenderParams& renderParams,
                       const bool needPictureEditor,
                       const bool needSpecklesImage,
                       QImage& outImg,
                       BinaryImage& automaskImg,
                       BinaryImage& specklesImg) {
  outImg = loadImageFile(paths.outFilePath);
  if (outImg.isNull() && renderParams.splitOutput()) {
    const QImage fg = loadImageFile(paths.inDir(paths.foregroundDir));
    const QImage bg = loadImageFile(paths.inDir(paths.backgroundDir));
    const QImage origBg
        = renderParams.originalBackground() ? loadImageFile(paths.inDir(paths.originalBackgroundDir)) : QImage();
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
  if (needPictureEditor && !loadBinaryMask(paths.inDir(paths.automaskDir), outImg.size(), automaskImg)) {
    return false;
  }
  // A file of another size (e.g. copied back from an earlier run) would be read outside.
  return !needSpecklesImage || loadBinaryMask(paths.inDir(paths.specklesDir), outImg.size(), specklesImg);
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

  const OutputPaths paths(pageId, options.outFileNameGen);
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
  const bool upToDate = storedOutputParams
                        && storedOutputParams->isUpToDate(newOutputImageParams, newPictureZones, newFillZones,
                                                          paths.sourceFileInfo, paths.outFileInfo, paths.outDir,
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
      const QString fgPath = paths.inDir(paths.foregroundDir);
      const QString bgPath = paths.inDir(paths.backgroundDir);
      const QString origBgPath = paths.inDir(paths.originalBackgroundDir);
      if (!outputImage.hasSplitLayers()) {
        ImageLoadErrorReporter::instance().reportWriteFailure(
            fgPath,
            QStringList(QCoreApplication::translate("output::Task", "The split output layers could not be created.")));
        invalidateParams = true;
      } else if (!ensureOutputSubdir(paths.outDir, paths.foregroundDir)
                 || !ensureOutputSubdir(paths.outDir, paths.backgroundDir)
                 || !TiffWriter::writeImage(fgPath, outputImage.getForegroundImage(), compression)
                 || !TiffWriter::writeImage(bgPath, outputImage.getBackgroundImage(), compression)) {
        invalidateParams = true;
      }
      if (renderParams.originalBackground()) {
        if (!outputImage.hasOriginalBackground()) {
          ImageLoadErrorReporter::instance().reportWriteFailure(
              origBgPath, QStringList(QCoreApplication::translate(
                              "output::Task", "The original background layer could not be created.")));
          invalidateParams = true;
        } else if (!ensureOutputSubdir(paths.outDir, paths.originalBackgroundDir)
                   || !TiffWriter::writeImage(origBgPath, outputImage.getOriginalBackgroundImage(), compression)) {
          invalidateParams = true;
        }
      }
    }

    outImg = outputImage.toImage();
    outputImage = OutputImage();

    if (!renderParams.originalBackground()) {
      QFile::remove(paths.inDir(paths.originalBackgroundDir));
    }
    if (!renderParams.splitOutput()) {
      QFile::remove(paths.inDir(paths.foregroundDir));
      QFile::remove(paths.inDir(paths.backgroundDir));
    }

    if (!TiffWriter::writeImage(paths.outFilePath, outImg, compression)) {
      invalidateParams = true;
    } else {
      Utils::removePageFiles(options.outFileNameGen, {pageId}, thumbnailCache.get(), true);
      if (!batch || thumbnailCache) {
        // Show the stored file rather than the computed image (e.g. with lossy JPEG compression).
        const QImage storedImg = loadImageFile(paths.outFilePath);
        if (!storedImg.isNull() && (storedImg.size() == outImg.size())) {
          outImg = storedImg;
        }
      }
    }

    if (writeSpecklesFile && specklesImg.isNull()) {
      BinaryImage(outImg.size(), WHITE).swap(specklesImg);
    }
    if (writeAutomask
        && !writeMaskFile(paths.outDir, paths.automaskDir, paths.inDir(paths.automaskDir), automaskImg, compression)) {
      invalidateParams = true;
    }
    if (writeSpecklesFile
        && !writeMaskFile(paths.outDir, paths.specklesDir, paths.inDir(paths.specklesDir), specklesImg, compression)) {
      invalidateParams = true;
    }

    if (invalidateParams) {
      settings->removeOutputParams(pageId);
    } else {
      const auto optFileParams = [](bool enabled, const QString& path) {
        return enabled ? OutputFileParams(QFileInfo(path)) : OutputFileParams();
      };
      settings->setOutputParams(
          pageId, OutputParams(
                      newOutputImageParams, OutputFileParams(paths.sourceFileInfo),
                      OutputFileParams(QFileInfo(paths.outFilePath)),
                      optFileParams(renderParams.splitOutput(), paths.inDir(paths.foregroundDir)),
                      optFileParams(renderParams.splitOutput(), paths.inDir(paths.backgroundDir)),
                      optFileParams(renderParams.originalBackground(), paths.inDir(paths.originalBackgroundDir)),
                      optFileParams(writeAutomask, paths.inDir(paths.automaskDir)),
                      optFileParams(writeSpecklesFile, paths.inDir(paths.specklesDir)), newPictureZones, newFillZones));
    }

    if (thumbnailCache) {
      thumbnailCache->recreateThumbnail(ImageId(paths.outFilePath), outImg);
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
