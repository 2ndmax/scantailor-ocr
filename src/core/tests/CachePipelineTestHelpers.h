// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_TESTS_CACHEPIPELINETESTHELPERS_H_
#define SCANTAILOR_CORE_TESTS_CACHEPIPELINETESTHELPERS_H_

#include <Dpi.h>
#include <FilterData.h>
#include <ImageFileInfo.h>
#include <ImageMetadata.h>
#include <ImageTransformation.h>
#include <Margins.h>
#include <NullTaskStatus.h>
#include <OutputFileNameGenerator.h>
#include <PageInfo.h>
#include <PageSequence.h>
#include <PageView.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectSession.h>
#include <StageSequence.h>
#include <ThumbnailDataBase.h>
#include <TiffWriter.h>
#include <Zone.h>
#include <ZoneSet.h>
#include <filters/deskew/Params.h>
#include <filters/deskew/Settings.h>
#include <filters/deskew/ThumbnailData.h>
#include <filters/fix_orientation/Filter.h>
#include <filters/fix_orientation/ImageTrim.h>
#include <filters/fix_orientation/Settings.h>
#include <filters/fix_orientation/ThumbnailData.h>
#include <filters/fix_orientation/Utils.h>
#include <filters/output/BlackWhiteOptions.h>
#include <filters/output/ColorModeDetection.h>
#include <filters/output/ColorParams.h>
#include <filters/output/FillColorProperty.h>
#include <filters/output/OutputFileParams.h>
#include <filters/output/OutputFiles.h>
#include <filters/output/OutputGeometry.h>
#include <filters/output/OutputImageCache.h>
#include <filters/output/OutputProcessingParams.h>
#include <filters/output/OutputRenderPlan.h>
#include <filters/output/Params.h>
#include <filters/output/PictureLayerProperty.h>
#include <filters/output/Settings.h>
#include <filters/output/SplittingOptions.h>
#include <filters/output/TaskResult.h>
#include <filters/output/ThumbnailData.h>
#include <filters/page_layout/Alignment.h>
#include <filters/page_layout/Filter.h>
#include <filters/page_layout/OutputSizeOptions.h>
#include <filters/page_layout/Params.h>
#include <filters/page_layout/Settings.h>
#include <filters/page_layout/Task.h>
#include <filters/page_layout/ThumbnailData.h>
#include <filters/page_layout/Utils.h>
#include <filters/page_split/PageLayout.h>
#include <filters/page_split/Params.h>
#include <filters/page_split/Settings.h>
#include <filters/page_split/ThumbnailData.h>
#include <filters/page_split/Utils.h>
#include <filters/select_content/Filter.h>
#include <filters/select_content/Params.h>
#include <filters/select_content/Settings.h>
#include <filters/select_content/ThumbnailData.h>

#include <QDateTime>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <future>
#include <memory>
#include <vector>

#include "TestHelpers.h"

namespace cache_pipeline_test {

std::unique_ptr<ThumbnailDataBase> queryThumb(const StageSequence& stages,
                                              const PageInfo& page,
                                              int filterIdx,
                                              const OutputFileNameGenerator& outGen);

OrthogonalRotation quarterTurns(int turns);

ImageFileInfo saveTwoPageSpread(const QString& path, const Dpi& dpi = Dpi(300, 300));

ImageFileInfo saveBlankPage(const QString& path, const Dpi& dpi = Dpi(300, 300));

void checkClosePolygons(const QPolygonF& a, const QPolygonF& b);

void checkCloseRects(const QRectF& a, const QRectF& b);

void checkSameXform(const ImageTransformation& a, const ImageTransformation& b);

ProjectSession createSession(const QTemporaryDir& dir, const std::vector<ImageFileInfo>& files);

}  // namespace cache_pipeline_test

#endif  // ifndef SCANTAILOR_CORE_TESTS_CACHEPIPELINETESTHELPERS_H_
