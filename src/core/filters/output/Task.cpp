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
#include "Filter.h"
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

Task::Task(std::shared_ptr<Filter> filter,
           std::shared_ptr<Settings> settings,
           std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
           const PageId& pageId,
           const OutputFileNameGenerator& outFileNameGen,
           const ImageViewTab lastTab,
           const ProcessingOptions& processingOptions,
           const bool batch,
           const bool debug)
    : m_filter(std::move(filter)),
      m_settings(std::move(settings)),
      m_thumbnailCache(std::move(thumbnailCache)),
      m_pageId(pageId),
      m_outFileNameGen(outFileNameGen),
      m_lastTab(lastTab),
      m_processingOptions(processingOptions),
      m_batchProcessing(batch),
      m_debug(debug) {
  if (debug) {
    m_dbg = std::make_unique<DebugImagesImpl>();
  }
}

Task::~Task() = default;

FilterResultPtr Task::process(const TaskStatus& status, const FilterData& data, const QPolygonF& contentRectPhys) {
  status.throwIfCancelled();

  Params params = m_settings->getParams(m_pageId);
  const RenderParams renderParams(params.colorParams(), params.splittingOptions());

  ImageTransformation newXform(data.xform());
  newXform.postScaleToDpi(params.outputDpi());

  const OutputPaths paths(m_pageId, m_outFileNameGen);
  const bool needPictureEditor = renderParams.mixedOutput() && !m_batchProcessing;
  const bool needSpecklesImage
      = ((params.despeckleLevel() != .0) && renderParams.needBinarization() && !m_batchProcessing);

  const std::unique_ptr<OutputParams> storedOutputParams(m_settings->getOutputParams(m_pageId));
  if (storedOutputParams
      && storedOutputParams->outputImageParams().params().pictureShapeOptions() != params.pictureShapeOptions()) {
    OutputProcessingParams outputProcessingParams = m_settings->getOutputProcessingParams(m_pageId);
    outputProcessingParams.setAutoZonesFound(false);
    m_settings->setOutputProcessingParams(m_pageId, outputProcessingParams);
  }

  const OutputGenerator generator(newXform, contentRectPhys);
  OutputImageParams newOutputImageParams(generator.outputImageSize(), generator.outputContentRect(), newXform, params,
                                         m_settings->getOutputProcessingParams(m_pageId));
  ZoneSet newPictureZones(m_settings->pictureZonesForPage(m_pageId));
  const ZoneSet newFillZones(m_settings->fillZonesForPage(m_pageId));

  QImage outImg;
  BinaryImage automaskImg;
  BinaryImage specklesImg;
  const bool upToDate = storedOutputParams
                        && storedOutputParams->isUpToDate(newOutputImageParams, newPictureZones, newFillZones,
                                                          paths.sourceFileInfo, paths.outFileInfo, paths.outDir,
                                                          renderParams, needPictureEditor, needSpecklesImage);
  const bool needReprocess
      = !upToDate
        || (!m_batchProcessing
            && !loadCachedOutputs(paths, renderParams, needPictureEditor, needSpecklesImage, outImg, automaskImg,
                                  specklesImg));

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
        writeAutomask ? &automaskImg : nullptr, writeSpecklesFile ? &specklesImg : nullptr, m_dbg.get(), m_pageId,
        m_settings,
        m_processingOptions.blackOnWhiteDetection && m_processingOptions.blackOnWhiteAtOutput);

    params = m_settings->getParams(m_pageId);
    const DewarpingMode dewarpingMode = params.dewarpingOptions().dewarpingMode();
    const bool widthCorrectionChanged
        = (dewarpingMode == MANUAL)
          && !distortionModel.widthCorrection().matches(params.distortionModel().widthCorrection());
    if ((params.dewarpingOptions().findsCurvesItself() || widthCorrectionChanged) && distortionModel.isValid()) {
      // Only this field: writing back all of params would undo concurrent GUI edits.
      m_settings->setDistortionModel(m_pageId, distortionModel);
      params = m_settings->getParams(m_pageId);
      newOutputImageParams.setDistortionModel(distortionModel);
    }
    newOutputImageParams.setBlackOnWhite(params.isBlackOnWhite());
    newOutputImageParams.setOutputProcessingParams(m_settings->getOutputProcessingParams(m_pageId));

    const auto& compression = m_processingOptions.tiffCompression;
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
      Utils::removePageFiles(m_outFileNameGen, {m_pageId}, m_thumbnailCache.get(), true);
      if (!m_batchProcessing || m_thumbnailCache) {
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
      m_settings->removeOutputParams(m_pageId);
    } else {
      const auto optFileParams = [](bool enabled, const QString& path) {
        return enabled ? OutputFileParams(QFileInfo(path)) : OutputFileParams();
      };
      m_settings->setOutputParams(
          m_pageId,
          OutputParams(newOutputImageParams, OutputFileParams(paths.sourceFileInfo),
                       OutputFileParams(QFileInfo(paths.outFilePath)),
                       optFileParams(renderParams.splitOutput(), paths.inDir(paths.foregroundDir)),
                       optFileParams(renderParams.splitOutput(), paths.inDir(paths.backgroundDir)),
                       optFileParams(renderParams.originalBackground(), paths.inDir(paths.originalBackgroundDir)),
                       optFileParams(writeAutomask, paths.inDir(paths.automaskDir)),
                       optFileParams(writeSpecklesFile, paths.inDir(paths.specklesDir)), newPictureZones, newFillZones));
    }

    if (m_thumbnailCache) {
      m_thumbnailCache->recreateThumbnail(ImageId(paths.outFilePath), outImg);
    }
  }

  if (m_batchProcessing) {
    return std::make_shared<PageResult>(m_filter, m_pageId);
  }

  const DespeckleState despeckleState(outImg, specklesImg, params.despeckleLevel(), params.outputDpi());
  DespeckleVisualization despeckleVisualization;
  if (m_lastTab == TAB_DESPECKLING) {
    // Constructing DespeckleVisualization takes noticeable time, so only build it eagerly if shown.
    despeckleVisualization = despeckleState.visualize();
  }
  return std::make_shared<TaskResult>(m_filter, m_settings, std::move(m_dbg), params, newXform,
                                      generator.outputContentRect(), m_pageId, data.origImage(), outImg, automaskImg,
                                      despeckleState, despeckleVisualization, m_debug);
}
}  // namespace output
