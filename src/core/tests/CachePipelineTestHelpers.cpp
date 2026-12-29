// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CachePipelineTestHelpers.h"

namespace cache_pipeline_test {

std::unique_ptr<ThumbnailDataBase> queryThumb(const StageSequence& stages,
                                              const PageInfo& page,
                                              const int filterIdx,
                                              const OutputFileNameGenerator& outGen) {
  return stages.cachedThumbnail(page, filterIdx, outGen);
}

OrthogonalRotation quarterTurns(const int turns) {
  OrthogonalRotation rot;
  for (int i = 0; i < turns; ++i) {
    rot.nextClockwiseDirection();
  }
  return rot;
}

ImageFileInfo saveTwoPageSpread(const QString& path, const Dpi& dpi) {
  QImage img(1600, 1000, QImage::Format_RGB32);
  img.fill(Qt::white);
  {
    QPainter p(&img);
    for (int y = 180; y < 820; y += 50) {
      p.fillRect(QRect(120, y, 520, 22), Qt::black);
      p.fillRect(QRect(960, y, 520, 22), Qt::black);
    }
  }
  if (!img.save(path)) {
    return ImageFileInfo(QFileInfo(path), {});
  }
  return ImageFileInfo(QFileInfo(path), {ImageMetadata(img.size(), dpi)});
}

ImageFileInfo saveBlankPage(const QString& path, const Dpi& dpi) {
  QImage img(900, 1200, QImage::Format_RGB32);
  img.fill(Qt::white);
  if (!img.save(path)) {
    return ImageFileInfo(QFileInfo(path), {});
  }
  return ImageFileInfo(QFileInfo(path), {ImageMetadata(img.size(), dpi)});
}

void checkClosePolygons(const QPolygonF& a, const QPolygonF& b) {
  BOOST_REQUIRE_EQUAL(a.size(), b.size());
  for (int i = 0; i < a.size(); ++i) {
    BOOST_CHECK_SMALL(a[i].x() - b[i].x(), 1e-6);
    BOOST_CHECK_SMALL(a[i].y() - b[i].y(), 1e-6);
  }
}

void checkCloseRects(const QRectF& a, const QRectF& b) {
  BOOST_CHECK_SMALL(a.x() - b.x(), 1e-6);
  BOOST_CHECK_SMALL(a.y() - b.y(), 1e-6);
  BOOST_CHECK_SMALL(a.width() - b.width(), 1e-6);
  BOOST_CHECK_SMALL(a.height() - b.height(), 1e-6);
}

void checkSameXform(const ImageTransformation& a, const ImageTransformation& b) {
  checkCloseRects(a.origRect(), b.origRect());
  BOOST_CHECK(a.origDpi() == b.origDpi());
  BOOST_CHECK(a.preScaledDpi() == b.preScaledDpi());
  BOOST_CHECK(a.preRotation() == b.preRotation());
  checkClosePolygons(a.origPreCropArea(), b.origPreCropArea());
  checkClosePolygons(a.preCropArea(), b.preCropArea());
  checkClosePolygons(a.resultingPreCropArea(), b.resultingPreCropArea());
  BOOST_CHECK_SMALL(a.postRotation() - b.postRotation(), 1e-6);
  BOOST_CHECK_SMALL(a.postOblique() - b.postOblique(), 1e-6);
  BOOST_CHECK_SMALL(a.postScaleFactor() - b.postScaleFactor(), 1e-6);
  checkClosePolygons(a.resultingPostCropArea(), b.resultingPostCropArea());
  checkCloseRects(a.resultingRect(), b.resultingRect());
  BOOST_CHECK(a.transform() == b.transform());
}

ProjectSession createSession(const QTemporaryDir& dir, const std::vector<ImageFileInfo>& files) {
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  const ProjectProfile profile;
  return ProjectSession::fromFiles(files, outDir, QString(), profile);
}

}  // namespace cache_pipeline_test
