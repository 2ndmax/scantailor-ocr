// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputFiles.h"

#include <ImageLoadErrors.h>
#include <TiffWriter.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <stdexcept>

#include "ImageLoader.h"
#include "OutputRenderPlan.h"
#include "PageId.h"
#include "Utils.h"

using namespace imageproc;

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

}  // namespace

bool OutputFiles::load(const OutputRenderPlan& plan) {
  const auto& paths = plan.paths;
  const auto& renderParams = plan.render;
  image = loadImageFile(paths.mainFile);
  if (image.isNull() && renderParams.splitOutput()) {
    const QImage fg = loadImageFile(paths.foreground);
    const QImage bg = loadImageFile(paths.background);
    const QImage origBg = renderParams.originalBackground() ? loadImageFile(paths.originalBackground) : QImage();
    if (!renderParams.originalBackground() || !origBg.isNull()) {
      try {
        image = OutputImage::composeSplitLayers(fg, bg, origBg);
      } catch (const std::invalid_argument&) {
        // Missing or incompatible layers require reprocessing the page.
        return false;
      }
    }
  }
  if (image.isNull()) {
    return false;
  }
  if (renderParams.mixedOutput() && !loadBinaryMask(paths.automask, image.size(), automask)) {
    return false;
  }
  // A file of another size (e.g. copied back from an earlier run) would be read outside.
  return !plan.writeSpeckles || loadBinaryMask(paths.speckles, image.size(), speckles);
}

bool OutputFiles::write(const OutputRenderPlan& plan,
                        OutputImage outputImage,
                        const PageId& pageId,
                        const OutputFileNameGenerator& names,
                        const TiffCompression& compression,
                        ThumbnailPixmapCache* thumbnails,
                        bool batch) {
  const auto& outDir = names.outDir();
  const auto& paths = plan.paths;
  const auto& renderParams = plan.render;
  bool failed = false;
  if (renderParams.splitOutput()) {
    if (!outputImage.hasSplitLayers()) {
      ImageLoadErrorReporter::instance().reportWriteFailure(
          paths.foreground,
          QStringList(QCoreApplication::translate("output::Task", "The split output layers could not be created.")));
      failed = true;
    } else if (!ensureOutputSubdir(outDir, paths.foreground) || !ensureOutputSubdir(outDir, paths.background)
               || !TiffWriter::writeImage(paths.foreground, outputImage.getForegroundImage(), compression)
               || !TiffWriter::writeImage(paths.background, outputImage.getBackgroundImage(), compression)) {
      failed = true;
    }
    if (renderParams.originalBackground()) {
      if (!outputImage.hasOriginalBackground()) {
        ImageLoadErrorReporter::instance().reportWriteFailure(
            paths.originalBackground, QStringList(QCoreApplication::translate(
                                          "output::Task", "The original background layer could not be created.")));
        failed = true;
      } else if (!ensureOutputSubdir(outDir, paths.originalBackground)
                 || !TiffWriter::writeImage(paths.originalBackground, outputImage.getOriginalBackgroundImage(),
                                            compression)) {
        failed = true;
      }
    }
  }

  image = outputImage.toImage();
  outputImage = OutputImage();

  if (!renderParams.originalBackground()) {
    QFile::remove(paths.originalBackground);
  }
  if (!renderParams.splitOutput()) {
    QFile::remove(paths.foreground);
    QFile::remove(paths.background);
  }

  if (!TiffWriter::writeImage(paths.mainFile, image, compression)) {
    failed = true;
  } else {
    Utils::removePageFiles(names, {pageId}, thumbnails, true);
    if (!batch || thumbnails) {
      // Show the stored file rather than the computed image (e.g. with lossy JPEG compression).
      const QImage storedImg = loadImageFile(paths.mainFile);
      if (!storedImg.isNull() && (storedImg.size() == image.size())) {
        image = storedImg;
      }
    }
  }

  if (plan.writeSpeckles && speckles.isNull()) {
    BinaryImage(image.size(), WHITE).swap(speckles);
  }
  if (renderParams.mixedOutput() && !writeMaskFile(outDir, paths.automask, automask, compression)) {
    failed = true;
  }
  if (plan.writeSpeckles && !writeMaskFile(outDir, paths.speckles, speckles, compression)) {
    failed = true;
  }

  return !failed;
}

OutputParams OutputFiles::fileParams(const OutputRenderPlan& plan) {
  const auto& paths = plan.paths;
  const auto& renderParams = plan.render;
  const auto optFileParams = [](bool enabled, const QString& path) {
    return enabled ? OutputFileParams(QFileInfo(path)) : OutputFileParams();
  };
  return OutputParams(plan.imageParams, OutputFileParams(plan.source), OutputFileParams(QFileInfo(paths.mainFile)),
                      optFileParams(renderParams.splitOutput(), paths.foreground),
                      optFileParams(renderParams.splitOutput(), paths.background),
                      optFileParams(renderParams.originalBackground(), paths.originalBackground),
                      optFileParams(renderParams.mixedOutput(), paths.automask),
                      optFileParams(plan.writeSpeckles, paths.speckles), plan.pictureZones, plan.fillZones);
}
}  // namespace output
