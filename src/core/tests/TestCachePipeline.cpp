// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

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

#include <Zone.h>
#include <ZoneSet.h>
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

namespace {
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

ImageFileInfo saveTwoPageSpread(const QString& path, const Dpi& dpi = Dpi(300, 300)) {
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

ImageFileInfo saveBlankPage(const QString& path, const Dpi& dpi = Dpi(300, 300)) {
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
}  // namespace

BOOST_AUTO_TEST_SUITE(CachePipelineTestSuite)

BOOST_AUTO_TEST_CASE(parallel_output_timestamps_preserve_epoch_units) {
  QTemporaryFile file;
  BOOST_REQUIRE(file.open());
  file.close();
  const QString path = file.fileName();
  const QDateTime expected = QFileInfo(path).lastModified();
  BOOST_REQUIRE(expected.isValid());

  const qint64 ms = expected.toMSecsSinceEpoch();
  const QString seconds = QString::number(expected.toSecsSinceEpoch());
  const auto checkTimes = [path, ms, seconds] {
    for (int i = 0; i < 32; ++i) {
      const output::OutputFileParams params{QFileInfo(path)};
      QDomDocument doc;
      const auto xml = params.toXml(doc, "file");
      const auto stamp = output::OutputImageCache::FileStamp::fromPath(path);
      if (!stamp || stamp->mtimeMs != ms || xml.attribute("mtime") != seconds) {
        return false;
      }
    }
    return true;
  };
  auto worker = std::async(std::launch::async, checkTimes);
  BOOST_CHECK(checkTimes());
  BOOST_CHECK(worker.get());
}

BOOST_AUTO_TEST_CASE(all_six_stages_valid_thumbnails_and_transforms) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const ImageFileInfo singleFile = Tests::saveTextPage(dir.filePath(QStringLiteral("single.png")), 0, 300);
  const ImageFileInfo asymFile(singleFile.fileInfo(),
                               {ImageMetadata(singleFile.imageInfo().front().size(), Dpi(600, 300))});
  const ImageFileInfo spreadFile = saveTwoPageSpread(dir.filePath(QStringLiteral("spread.png")));
  BOOST_REQUIRE(!asymFile.imageInfo().empty());
  BOOST_REQUIRE(!spreadFile.imageInfo().empty());

  const ProjectSession session = createSession(dir, {asymFile, spreadFile});
  StageSequence& stages = *session.stages;

  // Configure non-trivial fix_orientation: 90 deg CW + trim on first image; keep it uncut despite landscape aspect.
  const ImageId img0(asymFile.fileInfo().absoluteFilePath());
  stages.fixOrientationFilter()->settings()->applyRotation(img0, quarterTurns(1));
  stages.fixOrientationFilter()->settings()->setTrim(img0, fix_orientation::ImageTrim{true, 10, 20, 30, 40});
  {
    page_split::Settings::UpdateAction act;
    act.setLayoutType(page_split::SINGLE_PAGE_UNCUT);
    stages.pageSplitFilter()->settings()->updatePage(img0, act);
  }

  // Enable scale-to-fit target size to exercise postScaleFactor != 1.0 in page_layout.
  page_layout::OutputSizeOptions sizeOpts;
  sizeOpts.setOwnTargetSize(true);
  sizeOpts.setTargetSizeMM(QSizeF(320.0, 420.0));
  sizeOpts.setMaxEnlargePercent(250);
  stages.pageLayoutFilter()->settings()->setOutputSizeOptions(sizeOpts);

  // Run full pipeline so all 6 stages store real parameters and output files exist.
  const StageSequence::ProcessAllResult res
      = stages.processAll(nullptr, session.outFileNameGen, stages.outputFilterIdx());
  BOOST_REQUIRE(res.failures.empty());
  BOOST_REQUIRE(res.output);

  // Set asymmetric scale-to-fit alignment on first page, and manual skew + oblique + manual page rect.
  const PageSequence pages = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_GE(pages.numPages(), 2);
  const PageInfo page0 = pages.pageAt(0);
  {
    auto dParams = stages.deskewFilter()->settings()->getPageParams(page0.id());
    BOOST_REQUIRE(dParams);
    dParams->setMode(MODE_MANUAL);
    dParams->setObliqueMode(MODE_MANUAL);
    dParams->setDeskewAngle(1.5);
    dParams->setObliqueAngle(-0.75);
    stages.deskewFilter()->settings()->setPageParams(page0.id(), *dParams);

    page_layout::Alignment align = stages.pageLayoutFilter()->settings()->getPageAlignment(page0.id());
    align.setNull(false);
    align.setScaleToFit(true);
    stages.pageLayoutFilter()->settings()->setPageAlignment(page0.id(), align);
  }
  // Re-run output so stored output params match the modified deskew/alignment.
  BOOST_REQUIRE(stages.processAll(nullptr, session.outFileNameGen, stages.outputFilterIdx()).output);

  // Also test MODE_DISABLED pageRect on second page (and remove right half of spread to check flags if 3 pages).
  const PageSequence updatedPages = session.pages->toPageSequence(PAGE_VIEW);
  const PageInfo imgPage = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0);

  // Stage 0: FIX_ORIENTATION -> fix_orientation::ThumbnailData
  {
    const auto t1 = queryThumb(stages, imgPage, StageSequence::fixOrientationFilterIdx(), session.outFileNameGen);
    const auto t2 = queryThumb(stages, imgPage, StageSequence::fixOrientationFilterIdx(), session.outFileNameGen);
    auto* d1 = dynamic_cast<fix_orientation::ThumbnailData*>(t1.get());
    auto* d2 = dynamic_cast<fix_orientation::ThumbnailData*>(t2.get());
    BOOST_REQUIRE(d1 != nullptr);
    BOOST_REQUIRE(d2 != nullptr);
    BOOST_CHECK(d1->imageId() == img0);
    BOOST_CHECK(d1->xform().preRotation() == quarterTurns(1));
    BOOST_CHECK(d1->xform().origDpi() == Dpi(600, 300));
    BOOST_CHECK(d1->xform().preScaledDpi() == Dpi(300, 300));
    checkSameXform(d1->xform(), d2->xform());
  }

  // Stage 1: SPLIT_PAGES -> page_split::ThumbnailData (xform BEFORE sub-page crop!)
  {
    const PageInfo spreadImgPage = session.pages->toPageSequence(IMAGE_VIEW).pageAt(1);
    const auto t = queryThumb(stages, spreadImgPage, StageSequence::pageSplitFilterIdx(), session.outFileNameGen);
    auto* d = dynamic_cast<page_split::ThumbnailData*>(t.get());
    BOOST_REQUIRE(d != nullptr);
    BOOST_CHECK(d->imageId() == spreadImgPage.imageId());
    BOOST_CHECK(d->layout().toLayoutType() == page_split::TWO_PAGES);
    BOOST_CHECK_EQUAL(d->leftHalfRemoved(), spreadImgPage.leftHalfRemoved());
    BOOST_CHECK_EQUAL(d->rightHalfRemoved(), spreadImgPage.rightHalfRemoved());
    BOOST_CHECK_CLOSE(d->xform().resultingRect().width(), 1600.0, 1e-6);
  }

  // Stage 2: DESKEW -> deskew::ThumbnailData (sub-page crop + postRotation + postOblique)
  {
    const auto t = queryThumb(stages, page0, StageSequence::deskewFilterIdx(), session.outFileNameGen);
    auto* d = dynamic_cast<deskew::ThumbnailData*>(t.get());
    BOOST_REQUIRE(d != nullptr);
    BOOST_CHECK(d->imageId() == page0.imageId());
    BOOST_CHECK_CLOSE(d->xform().postRotation(), 1.5, 1e-6);
    BOOST_CHECK_CLOSE(d->xform().postOblique(), -0.75, 1e-6);
    // The full single-page layout must preserve the original trim even with unequal DPI and rotation.
    const QSize size = page0.metadata().size();
    checkCloseRects(d->xform().origPreCropArea().boundingRect(), QRectF(10, 20, size.width() - 40, size.height() - 60));
  }

  // Stage 3: SELECT_CONTENT -> select_content::ThumbnailData
  {
    const auto scParams = stages.selectContentFilter()->settings()->getPageParams(page0.id());
    BOOST_REQUIRE(scParams);
    const auto t = queryThumb(stages, page0, StageSequence::selectContentFilterIdx(), session.outFileNameGen);
    auto* d = dynamic_cast<select_content::ThumbnailData*>(t.get());
    BOOST_REQUIRE(d != nullptr);
    checkCloseRects(d->contentRect(), scParams->contentRect());
    checkCloseRects(d->pageRect(), scParams->pageRect());
    BOOST_CHECK_EQUAL(d->pageRectEnabled(), scParams->pageDetectionMode() != MODE_DISABLED);
  }

  // Stage 4: MARGINS -> page_layout::ThumbnailData with postScaleFactor != 1.0
  {
    const auto t = queryThumb(stages, page0, StageSequence::pageLayoutFilterIdx(), session.outFileNameGen);
    auto* d = dynamic_cast<page_layout::ThumbnailData*>(t.get());
    BOOST_REQUIRE(d != nullptr);
    BOOST_CHECK(d->imageId() == page0.imageId());
    BOOST_REQUIRE(!d->params().contentSizeMM().isEmpty());
    BOOST_CHECK_NE(d->xform().postScaleFactor(), 1.0);
    BOOST_CHECK(!d->physContentRect().isEmpty());
  }

  // Stage 5: OUTPUT -> output::ThumbnailData referencing output file path and output DPI
  {
    const auto t = queryThumb(stages, page0, StageSequence::outputFilterIdx(), session.outFileNameGen);
    auto* d = dynamic_cast<output::ThumbnailData*>(t.get());
    BOOST_REQUIRE(d != nullptr);
    const QString expectedOutPath = session.outFileNameGen.filePathFor(page0.id());
    BOOST_CHECK(d->imageId() == ImageId(expectedOutPath));
    BOOST_CHECK(d->xform().preScaledDpi() == stages.outputFilter()->settings()->getParams(page0.id()).outputDpi());
  }
}

BOOST_AUTO_TEST_CASE(abort_points_and_no_downstream_writes) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ImageFileInfo file = Tests::saveTextPageScan(dir.filePath(QStringLiteral("page.png")), 300);
  BOOST_REQUIRE(!file.imageInfo().empty());
  const ProjectSession session = createSession(dir, {file});
  StageSequence& stages = *session.stages;

  const PageInfo imgPage = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0);
  const PageInfo page0 = session.pages->toPageSequence(PAGE_VIEW).pageAt(0);

  // 1. Fresh project without any split params -> fix_orientation is COMPLETE, later stages INCOMPLETE at
  // fix_orientation xform.
  {
    const auto fixT = queryThumb(stages, imgPage, StageSequence::fixOrientationFilterIdx(), session.outFileNameGen);
    BOOST_CHECK(dynamic_cast<fix_orientation::ThumbnailData*>(fixT.get()) != nullptr);

    const auto splitT = queryThumb(stages, imgPage, StageSequence::pageSplitFilterIdx(), session.outFileNameGen);
    auto* inc = dynamic_cast<IncompleteThumbnailData*>(splitT.get());
    BOOST_REQUIRE(inc != nullptr);
    BOOST_CHECK(inc->imageId() == imgPage.imageId());
    checkSameXform(inc->xform(), fixT->xform());
  }

  // Process everything once to establish valid params at every stage.
  BOOST_REQUIRE(stages.processAll(nullptr, session.outFileNameGen, stages.outputFilterIdx()).output);
  const auto fullFix = queryThumb(stages, page0, StageSequence::fixOrientationFilterIdx(), session.outFileNameGen);
  const auto fullDeskew = queryThumb(stages, page0, StageSequence::deskewFilterIdx(), session.outFileNameGen);
  BOOST_REQUIRE(dynamic_cast<deskew::ThumbnailData*>(fullDeskew.get()) != nullptr);

  // 2. Output missing OutputParams -> output thumbnail is IncompleteThumbnailData WITH xform scaled to output DPI.
  {
    stages.outputFilter()->settings()->removeOutputParams(page0.id());
    const auto outT = queryThumb(stages, page0, StageSequence::outputFilterIdx(), session.outFileNameGen);
    auto* inc = dynamic_cast<IncompleteThumbnailData*>(outT.get());
    BOOST_REQUIRE(inc != nullptr);
    BOOST_CHECK(inc->imageId() == page0.imageId());
    // Must be after postScaleToDpi(outputDpi): at 600 DPI default output vs 300 DPI source, size is larger than layout.
    const auto layoutT = queryThumb(stages, page0, StageSequence::pageLayoutFilterIdx(), session.outFileNameGen);
    BOOST_REQUIRE(layoutT != nullptr);
    BOOST_CHECK(inc->xform().resultingRect().width() > layoutT->xform().resultingRect().width() * 1.5);
  }

  // 3. Page Layout missing params -> MARGINS and OUTPUT return IncompleteThumbnailData with post-deskew xform.
  {
    const QSizeF oldAgg = stages.pageLayoutFilter()->settings()->getAggregateHardSizeMM();
    // Clear page_layout by creating a fake missing page id? Better: invalidate via empty content size on non-empty
    // contentRect!
    stages.pageLayoutFilter()->invalidateContentBox(page0.id());
    const auto scParams = stages.selectContentFilter()->settings()->getPageParams(page0.id());
    BOOST_REQUIRE(scParams && !scParams->contentRect().isEmpty());

    const auto layoutT = queryThumb(stages, page0, StageSequence::pageLayoutFilterIdx(), session.outFileNameGen);
    auto* incLayout = dynamic_cast<IncompleteThumbnailData*>(layoutT.get());
    BOOST_REQUIRE(incLayout != nullptr);
    checkSameXform(incLayout->xform(), fullDeskew->xform());

    const auto outT = queryThumb(stages, page0, StageSequence::outputFilterIdx(), session.outFileNameGen);
    auto* incOut = dynamic_cast<IncompleteThumbnailData*>(outT.get());
    BOOST_REQUIRE(incOut != nullptr);
    checkSameXform(incOut->xform(), fullDeskew->xform());
    BOOST_CHECK(stages.pageLayoutFilter()->settings()->getAggregateHardSizeMM() != oldAgg
                || !stages.pageLayoutFilter()->settings()->getAggregateHardSizeMM().isValid());
  }

  // 4. Select Content incompatible dependencies -> SELECT_CONTENT, MARGINS, OUTPUT stop cleanly with post-deskew xform.
  {
    auto scParams = stages.selectContentFilter()->settings()->getPageParams(page0.id());
    BOOST_REQUIRE(scParams);
    scParams->setDependencies(select_content::Dependencies(QPolygonF(QRectF(0, 0, 10, 10))));
    stages.selectContentFilter()->settings()->setPageParams(page0.id(), *scParams);

    const auto scT = queryThumb(stages, page0, StageSequence::selectContentFilterIdx(), session.outFileNameGen);
    auto* incSc = dynamic_cast<IncompleteThumbnailData*>(scT.get());
    BOOST_REQUIRE(incSc != nullptr);
    checkSameXform(incSc->xform(), fullDeskew->xform());
    // Downstream page_layout params were not overwritten/recomputed.
    const auto plParams = stages.pageLayoutFilter()->settings()->getPageParams(page0.id());
    BOOST_REQUIRE(plParams);
    BOOST_CHECK(plParams->contentSizeMM().isEmpty());
  }

  // 5. Deskew needsRemeasure (rotate image 90 deg after split+deskew, keep split compatible via re-split or modify
  // deskew deps):
  {
    auto dParams = stages.deskewFilter()->settings()->getPageParams(page0.id());
    BOOST_REQUIRE(dParams);
    dParams->setMode(MODE_AUTO);
    dParams->setDependencies(deskew::Dependencies(QPolygonF(QRectF(0, 0, 50, 50)), quarterTurns(2)));
    stages.deskewFilter()->settings()->setPageParams(page0.id(), *dParams);

    const auto dT = queryThumb(stages, page0, StageSequence::deskewFilterIdx(), session.outFileNameGen);
    auto* incD = dynamic_cast<IncompleteThumbnailData*>(dT.get());
    BOOST_REQUIRE(incD != nullptr);
    // Aborted BEFORE deskew postRotation / postOblique, AFTER split preCropArea.
    BOOST_CHECK_EQUAL(incD->xform().postRotation(), 0.0);
    BOOST_CHECK_EQUAL(incD->xform().postOblique(), 0.0);
  }

  // 6. Split incompatible -> rotate 90 deg without updating split params -> stops at fix_orientation xform,
  // ProjectPages untouched.
  {
    const auto pagesBefore = session.pages->toPageSequence(PAGE_VIEW).numPages();
    stages.fixOrientationFilter()->settings()->applyRotation(page0.imageId(), quarterTurns(1));
    const auto sT = queryThumb(stages, imgPage, StageSequence::pageSplitFilterIdx(), session.outFileNameGen);
    auto* incS = dynamic_cast<IncompleteThumbnailData*>(sT.get());
    BOOST_REQUIRE(incS != nullptr);
    BOOST_CHECK(incS->xform().preRotation() == quarterTurns(1));
    BOOST_CHECK_EQUAL(session.pages->toPageSequence(PAGE_VIEW).numPages(), pagesBefore);
  }
}

BOOST_AUTO_TEST_CASE(split_updates_project_pages_after_apply_without_task) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ImageFileInfo spreadFile = saveTwoPageSpread(dir.filePath(QStringLiteral("spread.png")));
  BOOST_REQUIRE(!spreadFile.imageInfo().empty());
  const ProjectSession session = createSession(dir, {spreadFile});
  StageSequence& stages = *session.stages;

  // Run up to page_split -> detects TWO_PAGES -> 2 logical pages in ProjectPages.
  BOOST_REQUIRE(!stages.processAll(nullptr, session.outFileNameGen, stages.pageSplitFilterIdx()).cancelled);
  BOOST_REQUIRE_EQUAL(session.pages->toPageSequence(PAGE_VIEW).numPages(), 2);

  // Simulate "Apply To -> Single Page Uncut" in page_split::Settings directly WITHOUT running Task::process
  // and WITHOUT calling ProjectPages::setLayoutTypeFor ahead of the cache query.
  const ImageId imgId(spreadFile.fileInfo().absoluteFilePath());
  const page_split::Dependencies deps(QSize(1600, 1000), OrthogonalRotation(), QPolygonF(QRectF(0, 0, 1600, 1000)),
                                      page_split::SINGLE_PAGE_UNCUT);
  const page_split::PageLayout singleLayout(QRectF(0, 0, 1600, 1000));
  page_split::Settings::UpdateAction act;
  act.setLayoutType(page_split::SINGLE_PAGE_UNCUT);
  act.setParams(page_split::Params(singleLayout, deps, MODE_MANUAL));
  stages.pageSplitFilter()->settings()->updatePage(imgId, act);
  BOOST_REQUIRE_EQUAL(session.pages->toPageSequence(PAGE_VIEW).numPages(), 2);

  // Cache query on SPLIT_PAGES must call ProjectPages::setLayoutTypeFor and collapse 2 pages -> 1 SINGLE_PAGE.
  const PageInfo imgPage = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0);
  const auto thumb = queryThumb(stages, imgPage, StageSequence::pageSplitFilterIdx(), session.outFileNameGen);
  BOOST_REQUIRE(dynamic_cast<page_split::ThumbnailData*>(thumb.get()) != nullptr);

  const PageSequence after = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(after.numPages(), 1);
  BOOST_CHECK(after.pageAt(0).id().subPage() == PageId::SINGLE_PAGE);
}

BOOST_AUTO_TEST_CASE(content_box_propagation_valid_empty_and_invalidation) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ImageFileInfo f0 = Tests::saveTextPageScan(dir.filePath(QStringLiteral("p0.png")), 300);
  const ImageFileInfo f1 = saveBlankPage(dir.filePath(QStringLiteral("p1.png")));
  const ImageFileInfo f2 = Tests::saveTextPageScan(dir.filePath(QStringLiteral("p2.png")), 300);
  BOOST_REQUIRE(!f0.imageInfo().empty() && !f1.imageInfo().empty() && !f2.imageInfo().empty());

  const ProjectSession session = createSession(dir, {f0, f1, f2});
  StageSequence& stages = *session.stages;
  BOOST_REQUIRE(!stages.processAll(nullptr, session.outFileNameGen, stages.pageLayoutFilterIdx()).cancelled);

  const PageSequence pages = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(pages.numPages(), 3);
  const PageId p0 = pages.pageAt(0).id();
  const PageId p1 = pages.pageAt(1).id();
  const PageId p2 = pages.pageAt(2).id();

  // Case (a) p0: alter content rect so propagation updates contentSizeMM.
  {
    auto sc = stages.selectContentFilter()->settings()->getPageParams(p0);
    BOOST_REQUIRE(sc);
    sc->setContentRect(QRectF(150, 200, 600, 900));
    stages.selectContentFilter()->settings()->setPageParams(p0, *sc);
  }
  // Case (b) p1: set valid empty contentRect on compatible page -> must stay VALID in page_layout with QSizeF(0,0).
  {
    auto sc = stages.selectContentFilter()->settings()->getPageParams(p1);
    BOOST_REQUIRE(sc);
    sc->setContentRect(QRectF());
    sc->setContentSizeMM(QSizeF(0.0, 0.0));
    stages.selectContentFilter()->settings()->setPageParams(p1, *sc);
  }
  // Case (c) p2: clear select_content params -> propagation must call invalidateContentBox(p2).
  stages.selectContentFilter()->settings()->clearPageParams(p2);

  stages.propagateContentBoxes();

  // p0 updated & complete
  {
    const auto pl0 = stages.pageLayoutFilter()->settings()->getPageParams(p0);
    BOOST_REQUIRE(pl0);
    BOOST_CHECK(!pl0->contentSizeMM().isEmpty());
    const auto t0 = queryThumb(stages, pages.pageAt(0), StageSequence::pageLayoutFilterIdx(), session.outFileNameGen);
    BOOST_CHECK(dynamic_cast<page_layout::ThumbnailData*>(t0.get()) != nullptr);
  }
  // p1 valid empty contentRect -> stored contentSizeMM is empty (0,0), page_layout still complete & geometry available!
  {
    const auto pl1 = stages.pageLayoutFilter()->settings()->getPageParams(p1);
    BOOST_REQUIRE(pl1);
    BOOST_CHECK(pl1->contentSizeMM().isEmpty());
    const auto t1 = queryThumb(stages, pages.pageAt(1), StageSequence::pageLayoutFilterIdx(), session.outFileNameGen);
    BOOST_CHECK(dynamic_cast<page_layout::ThumbnailData*>(t1.get()) != nullptr);
    BOOST_CHECK(stages.cachedOutputGeometry(pages.pageAt(1)).has_value());
  }
  // p2 invalidated -> incomplete & no output geometry
  {
    const auto pl2 = stages.pageLayoutFilter()->settings()->getPageParams(p2);
    BOOST_REQUIRE(pl2);
    BOOST_CHECK(pl2->contentSizeMM().isEmpty());
    const auto t2 = queryThumb(stages, pages.pageAt(2), StageSequence::pageLayoutFilterIdx(), session.outFileNameGen);
    BOOST_CHECK(dynamic_cast<IncompleteThumbnailData*>(t2.get()) != nullptr);
    BOOST_CHECK(!stages.cachedOutputGeometry(pages.pageAt(2)).has_value());
  }
}

BOOST_AUTO_TEST_CASE(output_geometry_before_dpi_scaling_and_without_output_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ImageFileInfo fText = Tests::saveTextPageScan(dir.filePath(QStringLiteral("text.png")), 300);
  const ImageFileInfo fBlank = saveBlankPage(dir.filePath(QStringLiteral("blank.png")), Dpi(300, 300));
  BOOST_REQUIRE(!fText.imageInfo().empty() && !fBlank.imageInfo().empty());

  const ProjectSession session = createSession(dir, {fText, fBlank});
  StageSequence& stages = *session.stages;
  // Run ONLY up to page_layout: NO output TIFF files exist at all!
  BOOST_REQUIRE(!stages.processAll(nullptr, session.outFileNameGen, stages.pageLayoutFilterIdx()).cancelled);
  BOOST_REQUIRE(QDir(session.outFileNameGen.outDir()).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty());

  const PageSequence pages = session.pages->toPageSequence(PAGE_VIEW);
  const PageInfo textPage = pages.pageAt(0);
  const PageInfo blankPage = pages.pageAt(1);

  // Output geometry at 600 DPI must NOT scale to 600 DPI; only output thumbnail scales to 600 DPI.
  stages.outputFilter()->settings()->setDpi(textPage.id(), Dpi(600, 600));
  const auto geom600 = stages.cachedOutputGeometry(textPage);
  BOOST_REQUIRE(geom600.has_value());
  const auto layoutThumb = queryThumb(stages, textPage, StageSequence::pageLayoutFilterIdx(), session.outFileNameGen);
  BOOST_REQUIRE(dynamic_cast<page_layout::ThumbnailData*>(layoutThumb.get()) != nullptr);
  checkSameXform(geom600->xform, layoutThumb->xform());

  const auto outInc600 = queryThumb(stages, textPage, StageSequence::outputFilterIdx(), session.outFileNameGen);
  BOOST_REQUIRE(dynamic_cast<IncompleteThumbnailData*>(outInc600.get()) != nullptr);
  BOOST_CHECK_CLOSE(outInc600->xform().resultingRect().width(), geom600->xform.resultingRect().width() * 2.0, 1e-3);

  // DetectColorMode gives identical result for 300 DPI and 600 DPI output settings (since it scales to 300 itself).
  output::ColorMode mode600 = output::COLOR_GRAYSCALE;
  BOOST_REQUIRE(stages.outputFilter()->detectColorMode(textPage, *geom600, ColorModeDetector::Options(),
                                                       NullTaskStatus(), &mode600));
  stages.outputFilter()->settings()->setDpi(textPage.id(), Dpi(300, 300));
  const auto geom300 = stages.cachedOutputGeometry(textPage);
  BOOST_REQUIRE(geom300.has_value());
  output::ColorMode mode300 = output::MIXED;
  BOOST_REQUIRE(stages.outputFilter()->detectColorMode(textPage, *geom300, ColorModeDetector::Options(),
                                                       NullTaskStatus(), &mode300));
  BOOST_CHECK(mode600 == mode300);

  // Valid empty content page has geometry and detectColorMode yields BLACK_AND_WHITE (not SKIPPED).
  BOOST_REQUIRE(stages.cachedOutputGeometry(blankPage).has_value());
  std::vector<PageInfo> onePage{blankPage};
  const auto detectRes = output::ColorModeDetection::run(
      stages.outputFilter(), onePage, [&](const PageInfo& p) { return stages.cachedOutputGeometry(p); },
      ColorModeDetector::Options(), NullTaskStatus());
  BOOST_CHECK_EQUAL(detectRes.skipped, 0);
  BOOST_CHECK_EQUAL(detectRes.failed, 0);
  BOOST_CHECK_EQUAL(detectRes.blackAndWhite, 1);
}

BOOST_AUTO_TEST_CASE(export_status_matches_output_thumbnail_and_split_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ImageFileInfo file = Tests::saveTextPageScan(dir.filePath(QStringLiteral("page.png")), 300);
  BOOST_REQUIRE(!file.imageInfo().empty());

  const ProjectSession session = createSession(dir, {file});
  StageSequence& stages = *session.stages;
  const PageInfo page0 = session.pages->toPageSequence(PAGE_VIEW).pageAt(0);

  // Enable Mixed + split output (foreground/background).
  {
    output::ColorParams cp;
    cp.setColorMode(output::MIXED);
    stages.outputFilter()->settings()->setColorParams(page0.id(), cp);
    output::SplittingOptions sp;
    sp.setSplitOutput(true);
    stages.outputFilter()->settings()->setSplittingOptions(page0.id(), sp);
  }

  // Before output runs: missing -> pdfExportPages says MISSING, status false, thumbnail incomplete.
  {
    const std::vector<ExportPage> ex = stages.pdfExportPages(*session.pages, session.outFileNameGen);
    BOOST_REQUIRE_EQUAL(ex.size(), 1u);
    BOOST_CHECK(ex[0].kind() == ExportPage::MISSING);
    BOOST_CHECK(!stages.isOutputUpToDate(page0, session.outFileNameGen));
    BOOST_CHECK(dynamic_cast<IncompleteThumbnailData*>(
                    queryThumb(stages, page0, StageSequence::outputFilterIdx(), session.outFileNameGen).get())
                != nullptr);
  }

  // After full output: up-to-date, split MRC files present.
  BOOST_REQUIRE(stages.processAll(nullptr, session.outFileNameGen, stages.outputFilterIdx()).output);
  const auto checkStatusAndThumbMatch = [&](const bool expectedUpToDate) {
    BOOST_CHECK_EQUAL(stages.isOutputUpToDate(page0, session.outFileNameGen), expectedUpToDate);
    const std::vector<ExportPage> ex = stages.pdfExportPages(*session.pages, session.outFileNameGen);
    BOOST_REQUIRE_EQUAL(ex.size(), 1u);
    BOOST_CHECK_EQUAL(!ex[0].isOutdated(), expectedUpToDate);
    const auto thumb = queryThumb(stages, page0, StageSequence::outputFilterIdx(), session.outFileNameGen);
    if (expectedUpToDate) {
      BOOST_CHECK(dynamic_cast<output::ThumbnailData*>(thumb.get()) != nullptr);
    } else {
      BOOST_CHECK(dynamic_cast<IncompleteThumbnailData*>(thumb.get()) != nullptr);
    }
  };

  checkStatusAndThumbMatch(true);

  // Interactive loading prefers the main TIFF and falls back to the layers if it is missing.
  {
    auto geometry = stages.cachedOutputGeometry(page0);
    BOOST_REQUIRE(geometry.has_value());
    const auto& settings = *stages.outputFilter()->settings();
    const auto params = settings.getParams(page0.id());
    geometry->xform.postScaleToDpi(params.outputDpi());
    const output::OutputRenderPlan plan(settings, page0.id(), params, geometry->xform, geometry->contentRectPhys,
                                        session.outFileNameGen);
    const QString backup = dir.filePath("main-backup.tif");
    BOOST_REQUIRE(QFile::rename(plan.paths.mainFile, backup));
    output::OutputFiles layers;
    BOOST_REQUIRE(layers.load(plan));
    QImage marker(layers.image.size(), QImage::Format_RGB32);
    marker.fill(Qt::magenta);
    BOOST_REQUIRE(TiffWriter::writeImage(plan.paths.mainFile, marker));
    output::OutputFiles main;
    BOOST_REQUIRE(main.load(plan));
    BOOST_CHECK(main.image.pixelColor(0, 0) == QColor(Qt::magenta));
    BOOST_REQUIRE(QFile::remove(plan.paths.mainFile));
    BOOST_REQUIRE(QFile::rename(backup, plan.paths.mainFile));
  }

  // 1. Mutate fill zones -> outdated.
  {
    ZoneSet fillZones;
    fillZones.add(Zone(SerializableSpline(QPolygonF(QRectF(10, 10, 30, 30))), PropertySet()));
    stages.outputFilter()->settings()->setFillZones(page0.id(), fillZones);
    checkStatusAndThumbMatch(false);
    stages.outputFilter()->settings()->setFillZones(page0.id(), ZoneSet());
    checkStatusAndThumbMatch(true);
  }

  // 2. Mutate picture zones -> outdated.
  {
    ZoneSet picZones;
    picZones.add(Zone(SerializableSpline(QPolygonF(QRectF(20, 20, 40, 40))), PropertySet()));
    stages.outputFilter()->settings()->setPictureZones(page0.id(), picZones);
    checkStatusAndThumbMatch(false);
    stages.outputFilter()->settings()->setPictureZones(page0.id(), ZoneSet());
    checkStatusAndThumbMatch(true);
  }

  // 3. Mutate OutputProcessingParams -> outdated.
  {
    const output::OutputProcessingParams orig
        = stages.outputFilter()->settings()->getOutputProcessingParams(page0.id());
    output::OutputProcessingParams changed = orig;
    changed.setBlackOnWhiteSetManually(!orig.isBlackOnWhiteSetManually());
    stages.outputFilter()->settings()->setOutputProcessingParams(page0.id(), changed);
    checkStatusAndThumbMatch(false);
    stages.outputFilter()->settings()->setOutputProcessingParams(page0.id(), orig);
    checkStatusAndThumbMatch(true);
  }

  // 4. Delete split foreground file -> outdated even when main file still exists!
  {
    const std::vector<ExportPage> ex = stages.pdfExportPages(*session.pages, session.outFileNameGen);
    BOOST_REQUIRE(ex[0].kind() == ExportPage::MRC);
    BOOST_REQUIRE(QFile::remove(ex[0].foregroundFile()));
    checkStatusAndThumbMatch(false);
  }
}

BOOST_AUTO_TEST_CASE(regular_continue_and_cache_produce_identical_layout_geometry) {
  auto buildPreLayoutXform = [](const StageSequence& stages, const PageInfo& page) {
    ImageTransformation xform(QRectF(QPointF(0.0, 0.0), page.metadata().size()), page.metadata().dpi());
    const auto fixSettings = stages.fixOrientationFilter()->settings();
    fix_orientation::Utils::applyRotationAndTrim(xform, fixSettings->getRotationFor(page.imageId()),
                                                 fixSettings->getTrim(page.imageId()));
    const page_split::Settings::Record rec(stages.pageSplitFilter()->settings()->getPageRecord(page.imageId()));
    BOOST_REQUIRE(rec.params() != nullptr);
    page_split::Utils::applyPageSplit(xform, rec.params()->pageLayout(), page.id().subPage());
    const auto dkParams = stages.deskewFilter()->settings()->getPageParams(page.id());
    BOOST_REQUIRE(dkParams != nullptr);
    xform.setPostRotation(dkParams->deskewAngle());
    xform.setPostOblique(dkParams->obliqueAngle());
    return xform;
  };

  auto checkContinueMatchesCache = [&](const StageSequence& stages, const PageInfo& page) {
    const auto scParams = stages.selectContentFilter()->settings()->getPageParams(page.id());
    BOOST_REQUIRE(scParams != nullptr);
    const ImageTransformation preLayoutXform = buildPreLayoutXform(stages, page);
    QImage dummy(page.metadata().size(), QImage::Format_RGB32);
    dummy.fill(Qt::white);
    FilterData regularData(FilterData(dummy), preLayoutXform);

    const page_layout::StepResult regRes = page_layout::process(
        NullTaskStatus(), regularData, page.id(), scParams->pageRect(), scParams->contentRect(),
        stages.pageLayoutFilter()->settings(), stages.pageLayoutFilter(), StepMode::CONTINUE, false);
    BOOST_CHECK(regRes.result == nullptr);

    const std::optional<output::OutputGeometry> cachedGeom = stages.cachedOutputGeometry(page);
    BOOST_REQUIRE(cachedGeom.has_value());

    checkSameXform(regularData.xform(), cachedGeom->xform);
    checkClosePolygons(regRes.contentRectPhys, cachedGeom->contentRectPhys);
    checkClosePolygons(regularData.xform().transform().map(regRes.contentRectPhys),
                       cachedGeom->xform.transform().map(cachedGeom->contentRectPhys));
    return std::make_pair(regularData.xform(), regRes.contentRectPhys);
  };

  // 1. Non-trivial cross-caller case: 600x300 DPI + 90 deg rotation + trim + manual rotation/oblique +
  //    asymmetric hard margins + scale-to-fit, paired with an empty blank page in the same project.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const ImageFileInfo baseText = Tests::saveTextPage(dir.filePath(QStringLiteral("text.png")), 0, 300);
    const ImageFileInfo asymFile(baseText.fileInfo(),
                                 {ImageMetadata(baseText.imageInfo().front().size(), Dpi(600, 300))});
    const ImageFileInfo blankFile = saveBlankPage(dir.filePath(QStringLiteral("blank.png")), Dpi(300, 300));
    BOOST_REQUIRE(!asymFile.imageInfo().empty() && !blankFile.imageInfo().empty());

    const ProjectSession session = createSession(dir, {asymFile, blankFile});
    StageSequence& stages = *session.stages;

    const ImageId img0(asymFile.fileInfo().absoluteFilePath());
    stages.fixOrientationFilter()->settings()->applyRotation(img0, quarterTurns(1));
    stages.fixOrientationFilter()->settings()->setTrim(img0, fix_orientation::ImageTrim{true, 7, 13, 19, 23});
    {
      page_split::Settings::UpdateAction act;
      act.setLayoutType(page_split::SINGLE_PAGE_UNCUT);
      stages.pageSplitFilter()->settings()->updatePage(img0, act);
    }

    BOOST_REQUIRE(!stages.processAll(nullptr, session.outFileNameGen, stages.selectContentFilterIdx()).cancelled);
    const PageSequence pages = session.pages->toPageSequence(PAGE_VIEW);
    BOOST_REQUIRE_EQUAL(pages.numPages(), 2);
    const PageInfo pText = pages.pageAt(0);
    const PageInfo pBlank = pages.pageAt(1);

    // Fix manual fractional skew + oblique on text page; keep blank page contentRect empty.
    {
      auto dk = stages.deskewFilter()->settings()->getPageParams(pText.id());
      BOOST_REQUIRE(dk);
      dk->setMode(MODE_MANUAL);
      dk->setObliqueMode(MODE_MANUAL);
      dk->setDeskewAngle(2.25);
      dk->setObliqueAngle(-0.85);
      stages.deskewFilter()->settings()->setPageParams(pText.id(), *dk);
    }
    page_layout::Alignment align(page_layout::Alignment::BOTTOM, page_layout::Alignment::RIGHT);
    align.setScaleToFit(true);
    for (const PageInfo& p : pages) {
      stages.pageLayoutFilter()->settings()->setHardMarginsMM(p.id(), Margins(11.5, 6.25, 15.75, 9.5));
      stages.pageLayoutFilter()->settings()->setPageAlignment(p.id(), align);
    }
    page_layout::OutputSizeOptions sizeOpts;
    sizeOpts.setOwnTargetSize(true);
    sizeOpts.setTargetSizeMM(QSizeF(320.0, 420.0));
    sizeOpts.setMaxEnlargePercent(250);
    stages.pageLayoutFilter()->settings()->setOutputSizeOptions(sizeOpts);

    BOOST_REQUIRE(!stages.processAll(nullptr, session.outFileNameGen, stages.pageLayoutFilterIdx()).cancelled);

    const auto textXform = checkContinueMatchesCache(stages, pText).first;
    BOOST_CHECK_GT(textXform.postScaleFactor(), 1.0);
    BOOST_CHECK(textXform.preScaledDpi() == Dpi(300, 300));
    BOOST_CHECK_SMALL(textXform.resultingRect().left(), 1e-9);
    BOOST_CHECK_SMALL(textXform.resultingRect().top(), 1e-9);

    // Re-save blank content box as truly empty (in case any noise remained) and verify identical geometry.
    {
      auto scBlank = stages.selectContentFilter()->settings()->getPageParams(pBlank.id());
      BOOST_REQUIRE(scBlank);
      scBlank->setContentRect(QRectF());
      scBlank->setContentSizeMM(QSizeF(0.0, 0.0));
      stages.selectContentFilter()->settings()->setPageParams(pBlank.id(), *scBlank);
      stages.propagateContentBoxes();
    }
    const auto [blankXform, blankPoly] = checkContinueMatchesCache(stages, pBlank);
    BOOST_CHECK_EQUAL(blankXform.postScaleFactor(), 1.0);
    BOOST_CHECK_EQUAL(blankPoly.size(), 5);
    BOOST_CHECK_CLOSE(blankPoly.boundingRect().width(), 0.02, 1e-6);
    BOOST_CHECK_CLOSE(blankPoly.boundingRect().height(), 0.02, 1e-6);
  }

  // 2. Analytical axis-aligned cases at 254 DPI (10 px/mm): factor 1.0, enlargement 1.4, reduction 0.9, blank page.
  {
    auto runAnalyticalCase = [&](const Margins& marginsMm, const QRectF& contentPx, const QSizeF& targetSizeMm,
                                 const bool ownTarget, const bool scaleToFit, const double expectedFactor,
                                 const double expectedOutW, const double expectedOutH) {
      QTemporaryDir dir;
      BOOST_REQUIRE(dir.isValid());
      QImage img(3000, 4000, QImage::Format_RGB32);
      img.fill(Qt::white);
      const QString imgPath = dir.filePath(QStringLiteral("canvas.png"));
      BOOST_REQUIRE(img.save(imgPath));
      const ImageFileInfo fileInfo(QFileInfo(imgPath), {ImageMetadata(QSize(3000, 4000), Dpi(254, 254))});
      const ProjectSession session = createSession(dir, {fileInfo});
      StageSequence& stages = *session.stages;

      const PageInfo page = session.pages->toPageSequence(PAGE_VIEW).pageAt(0);
      stages.fixOrientationFilter()->settings()->applyRotation(page.imageId(), OrthogonalRotation());
      {
        page_split::Settings::UpdateAction act;
        act.setLayoutType(page_split::SINGLE_PAGE_UNCUT);
        act.setParams(page_split::Params(
            page_split::PageLayout(QRectF(0, 0, 3000, 4000)),
            page_split::Dependencies(QSize(3000, 4000), OrthogonalRotation(), QPolygonF(QRectF(0, 0, 3000, 4000)),
                                     page_split::SINGLE_PAGE_UNCUT),
            MODE_MANUAL));
        stages.pageSplitFilter()->settings()->updatePage(page.imageId(), act);
      }
      {
        const deskew::Params dk(0.0, 0.0,
                                deskew::Dependencies(QPolygonF(QRectF(0, 0, 3000, 4000)), OrthogonalRotation()),
                                MODE_MANUAL, MODE_MANUAL);
        stages.deskewFilter()->settings()->setPageParams(page.id(), dk);
      }
      {
        const select_content::Dependencies scDeps(QPolygonF(QRectF(0, 0, 3000, 4000)), MODE_MANUAL, MODE_DISABLED,
                                                  false, select_content::DetectionOptions());
        const select_content::Params sc(contentPx, QSizeF(contentPx.width() / 10.0, contentPx.height() / 10.0),
                                        QRectF(0, 0, 3000, 4000), scDeps, MODE_MANUAL, MODE_DISABLED, false);
        stages.selectContentFilter()->settings()->setPageParams(page.id(), sc);
      }
      page_layout::Alignment align(page_layout::Alignment::VCENTER, page_layout::Alignment::HCENTER);
      align.setScaleToFit(scaleToFit);
      stages.pageLayoutFilter()->settings()->setHardMarginsMM(page.id(), marginsMm);
      stages.pageLayoutFilter()->settings()->setPageAlignment(page.id(), align);
      page_layout::OutputSizeOptions sizeOpts;
      sizeOpts.setOwnTargetSize(ownTarget);
      sizeOpts.setTargetSizeMM(targetSizeMm);
      stages.pageLayoutFilter()->settings()->setOutputSizeOptions(sizeOpts);
      stages.propagateContentBoxes();

      const auto [xform, poly] = checkContinueMatchesCache(stages, page);
      BOOST_CHECK_CLOSE(xform.postScaleFactor(), expectedFactor, 1e-9);
      BOOST_CHECK_CLOSE(xform.resultingRect().width(), expectedOutW, 1e-6);
      BOOST_CHECK_CLOSE(xform.resultingRect().height(), expectedOutH, 1e-6);
      BOOST_CHECK_EQUAL(qRound(xform.resultingPostCropArea().boundingRect().left()), 0);
      BOOST_CHECK_EQUAL(qRound(xform.resultingPostCropArea().boundingRect().top()), 0);
      return std::make_pair(xform, poly);
    };

    // (a) Factor 1.0 with asymmetric margins (12,7,18,13 mm) around 100x150 mm -> 1300 x 1700 px
    {
      const auto [xf, poly] = runAnalyticalCase(Margins(12, 7, 18, 13), QRectF(500, 500, 1000, 1500), QSizeF(130, 170),
                                                true, false, 1.0, 1300.0, 1700.0);
      const QRectF mappedContent = xf.transform().map(poly).boundingRect();
      BOOST_CHECK_CLOSE(mappedContent.left(), 120.0, 1e-6);
      BOOST_CHECK_CLOSE(mappedContent.top(), 70.0, 1e-6);
      BOOST_CHECK_CLOSE(mappedContent.width(), 1000.0, 1e-6);
      BOOST_CHECK_CLOSE(mappedContent.height(), 1500.0, 1e-6);
    }
    // (b) Enlargement factor 1.4: 100x150 mm + 10mm margins -> 160x230 mm (1600x2300 px), content = 1400x2100 px
    {
      const auto [xf, poly] = runAnalyticalCase(Margins(10, 10, 10, 10), QRectF(500, 500, 1000, 1500), QSizeF(160, 230),
                                                true, true, 1.4, 1600.0, 2300.0);
      const QRectF mappedContent = xf.transform().map(poly).boundingRect();
      BOOST_CHECK_CLOSE(mappedContent.width(), 1400.0, 1e-6);
      BOOST_CHECK_CLOSE(mappedContent.height(), 2100.0, 1e-6);
    }
    // (c) Reduction factor 0.9: 100x150 mm + 10mm margins -> 110x160 mm (1100x1600 px), content = 900x1350 px
    {
      const auto [xf, poly] = runAnalyticalCase(Margins(10, 10, 10, 10), QRectF(500, 500, 1000, 1500), QSizeF(110, 160),
                                                true, true, 0.9, 1100.0, 1600.0);
      const QRectF mappedContent = xf.transform().map(poly).boundingRect();
      BOOST_CHECK_CLOSE(mappedContent.width(), 900.0, 1e-6);
      BOOST_CHECK_CLOSE(mappedContent.height(), 1350.0, 1e-6);
    }
    // (d) Blank page: empty contentRect -> factor 1.0, padded to ownTarget 160x230 mm (1600x2300 px)
    {
      const auto poly
          = runAnalyticalCase(Margins(10, 10, 10, 10), QRectF(), QSizeF(160, 230), true, true, 1.0, 1600.0, 2300.0)
                .second;
      BOOST_CHECK_CLOSE(poly.boundingRect().width(), 0.02, 1e-6);
      BOOST_CHECK_CLOSE(poly.boundingRect().height(), 0.02, 1e-6);
    }
  }
}

BOOST_AUTO_TEST_CASE(output_image_cache_budget_lru_invalidation_and_project_scope) {
  QTemporaryDir tmp;
  BOOST_REQUIRE(tmp.isValid());

  auto writeDummyFile = [&](const QString& name, const QByteArray& content) {
    const QString path = tmp.filePath(name);
    QFile f(path);
    BOOST_REQUIRE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    BOOST_REQUIRE_EQUAL(f.write(content), content.size());
    f.close();
    return path;
  };

  const QString srcPath = writeDummyFile("src.tif", QByteArray(128, 'A'));
  const QString outPath = writeDummyFile("out.tif", QByteArray(128, 'B'));

  auto makeKey = [&](const QString& src, const QString& out, const int dpi, const ZoneSet& fillZones) {
    output::Params p;
    p.setOutputDpi(Dpi(dpi, dpi));
    const ImageTransformation xform(QRectF(0, 0, 100, 100), Dpi(300, 300));
    output::OutputImageCache::Key k{
        output::OutputImageParams(QSize(100, 100), QRect(0, 0, 100, 100), xform, p, output::OutputProcessingParams()),
        ZoneSet(),
        fillZones,
        {},
        false};
    const auto s1 = output::OutputImageCache::FileStamp::fromPath(src);
    const auto s2 = output::OutputImageCache::FileStamp::fromPath(out);
    if (s1 && s2) {
      k.files = {*s1, *s2};
      k.valid = true;
    }
    return k;
  };

  auto makeValue = [](const int side, const QRgb color) {
    output::OutputImageCache::Value v;
    v.outputImage = QImage(side, side, QImage::Format_RGB32);
    v.outputImage.fill(color);
    v.downscaledOutputImage = QImage(side / 2, side / 2, QImage::Format_RGB32);
    v.downscaledOutputImage.fill(color);
    return v;
  };

  // Single 32x32 RGB32 (4096 B) + 16x16 RGB32 (1024 B) = 5120 bytes.
  const auto val1 = makeValue(32, qRgb(10, 20, 30));
  const std::size_t oneEntryBytes = val1.byteSize();
  BOOST_REQUIRE_EQUAL(oneEntryBytes, std::size_t{5120});

  // Budget fits exactly 2 entries: storing a 3rd evicts the least-recently-used one.
  output::OutputImageCache cache(oneEntryBytes * 2);
  const PageId p1(ImageId(srcPath, 0), PageId::SINGLE_PAGE);
  const PageId p2(ImageId(srcPath, 1), PageId::SINGLE_PAGE);
  const PageId p3(ImageId(srcPath, 2), PageId::SINGLE_PAGE);
  const auto key300 = makeKey(srcPath, outPath, 300, ZoneSet());

  cache.store(p1, key300, val1);
  cache.store(p2, key300, makeValue(32, qRgb(40, 50, 60)));
  BOOST_CHECK_EQUAL(cache.entryCount(), std::size_t{2});
  BOOST_CHECK_EQUAL(cache.currentBytes(), oneEntryBytes * 2);

  // Touch p1 so p2 becomes LRU, then insert p3 -> p2 must be evicted, p1 kept.
  output::OutputImageCache::Value hit;
  BOOST_REQUIRE(cache.find(p1, key300, hit));
  BOOST_CHECK_EQUAL(hit.outputImage.pixel(0, 0), qRgb(10, 20, 30));

  cache.store(p3, key300, makeValue(32, qRgb(70, 80, 90)));
  BOOST_CHECK_LE(cache.currentBytes(), cache.maxBytes());
  BOOST_CHECK_EQUAL(cache.entryCount(), std::size_t{2});
  BOOST_CHECK(cache.find(p1, key300, hit));
  BOOST_CHECK(!cache.find(p2, key300, hit));
  BOOST_CHECK(cache.find(p3, key300, hit));

  // Oversized entry exceeding maxBytes must be rejected without exceeding budget.
  const auto hugeVal = makeValue(128, qRgb(1, 2, 3));
  BOOST_REQUIRE_GT(hugeVal.byteSize(), cache.maxBytes());
  cache.store(p2, key300, hugeVal);
  BOOST_CHECK(!cache.find(p2, key300, hit));
  BOOST_CHECK_LE(cache.currentBytes(), cache.maxBytes());

  // Parameter change invalidates and evicts stale entry.
  const auto key600 = makeKey(srcPath, outPath, 600, ZoneSet());
  BOOST_CHECK(!cache.find(p1, key600, hit));
  BOOST_CHECK_EQUAL(cache.entryCount(), std::size_t{1});

  // Same-size file replacement with updated timestamp invalidates entry.
  cache.store(p1, key300, val1);
  BOOST_REQUIRE(cache.find(p1, key300, hit));
  {
    QFile f(outPath);
    BOOST_REQUIRE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    BOOST_REQUIRE_EQUAL(f.write(QByteArray(128, 'Z')), 128);
    BOOST_REQUIRE(f.flush());
    BOOST_REQUIRE(f.setFileTime(QDateTime::currentDateTimeUtc().addSecs(10), QFileDevice::FileModificationTime));
    f.close();
  }
  const auto keyAfterOverwrite = makeKey(srcPath, outPath, 300, ZoneSet());
  BOOST_CHECK(!cache.find(p1, keyAfterOverwrite, hit));

  // Missing file produces invalid key and evicts any cached entry.
  cache.store(p1, keyAfterOverwrite, val1);
  BOOST_REQUIRE(QFile::remove(outPath));
  const auto keyMissing = makeKey(srcPath, outPath, 300, ZoneSet());
  BOOST_CHECK(!keyMissing.valid);
  BOOST_CHECK(!cache.find(p1, keyMissing, hit));
  BOOST_CHECK_EQUAL(cache.entryCount(), std::size_t{1});  // only p3 remains

  // Separate projects (StageSequence / output::Filter) have isolated caches.
  auto opts = std::make_shared<ProcessingOptions>();
  output::Filter filterA(opts);
  output::Filter filterB(opts);
  BOOST_CHECK(filterA.imageCache() != filterB.imageCache());
  BOOST_CHECK_EQUAL(filterA.imageCache()->maxBytes(), output::OutputImageCache::kDefaultMaxBytes);
}

BOOST_AUTO_TEST_CASE(output_image_cache_tracks_main_tiff_in_split_output) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ImageFileInfo file = Tests::saveTextPageScan(dir.filePath(QStringLiteral("page.png")), 300);
  BOOST_REQUIRE(!file.imageInfo().empty());

  const ProjectSession session = createSession(dir, {file});
  StageSequence& stages = *session.stages;
  const PageInfo page0 = session.pages->toPageSequence(PAGE_VIEW).pageAt(0);

  // Enable Mixed + split output (foreground/background + main TIFF).
  {
    output::ColorParams cp;
    cp.setColorMode(output::MIXED);
    stages.outputFilter()->settings()->setColorParams(page0.id(), cp);
    output::SplittingOptions sp;
    sp.setSplitOutput(true);
    stages.outputFilter()->settings()->setSplittingOptions(page0.id(), sp);
  }

  BOOST_REQUIRE(stages.processAll(nullptr, session.outFileNameGen, stages.outputFilterIdx()).output);

  auto makePlan = [&]() {
    auto geometry = stages.cachedOutputGeometry(page0);
    BOOST_REQUIRE(geometry.has_value());
    const auto& settings = *stages.outputFilter()->settings();
    const auto params = settings.getParams(page0.id());
    geometry->xform.postScaleToDpi(params.outputDpi());
    return output::OutputRenderPlan(settings, page0.id(), params, geometry->xform, geometry->contentRectPhys,
                                    session.outFileNameGen);
  };

  auto runInteractiveOutput = [&]() -> std::shared_ptr<output::TaskResult> {
    const BackgroundTaskPtr task
        = stages.createTask(page0, StageSequence::outputFilterIdx(), nullptr, session.outFileNameGen, session.pages,
                            /*batch=*/false, /*debug=*/false);
    BOOST_REQUIRE(task != nullptr);
    const FilterResultPtr res = (*task)();
    auto typed = std::dynamic_pointer_cast<output::TaskResult>(res);
    BOOST_REQUIRE(typed != nullptr);
    return typed;
  };

  auto writeMainTiff = [](const QString& path, const QSize& size, const QColor& color, const int addSeconds) {
    QImage marker(size, QImage::Format_RGB32);
    marker.fill(color);
    BOOST_REQUIRE(TiffWriter::writeImage(path, marker));
    QFile f(path);
    BOOST_REQUIRE(f.open(QIODevice::ReadWrite));
    BOOST_REQUIRE(
        f.setFileTime(QDateTime::currentDateTimeUtc().addSecs(addSeconds), QFileDevice::FileModificationTime));
    f.close();
  };

  const auto cache = stages.outputFilter()->imageCache();
  BOOST_REQUIRE(cache != nullptr);

  // 1. Initial interactive load populates the RAM cache; unchanged split output hits the cache.
  const output::OutputRenderPlan plan = makePlan();
  const auto initialResult = runInteractiveOutput();
  const QSize outSize = initialResult->outputImage().size();
  BOOST_REQUIRE(!outSize.isEmpty());

  const output::OutputImageCache::Key initialKey = output::OutputImageCache::Key::build(plan);
  BOOST_REQUIRE(initialKey.valid);
  output::OutputImageCache::Value cached;
  BOOST_REQUIRE(cache->find(page0.id(), initialKey, cached));
  BOOST_CHECK(cached.outputImage == initialResult->outputImage());

  // 2. Replace ONLY the main TIFF (same dimensions, distinct pixels & timestamp) while leaving
  //    split layers, masks, and settings untouched: old RAM entry must NOT be returned.
  writeMainTiff(plan.paths.mainFile, outSize, Qt::magenta, 10);
  const output::OutputImageCache::Key replacedKey = output::OutputImageCache::Key::build(plan);
  BOOST_REQUIRE(replacedKey.valid);
  BOOST_CHECK(!cache->find(page0.id(), replacedKey, cached));

  output::OutputFiles regularAfterReplace;
  BOOST_REQUIRE(regularAfterReplace.load(plan));
  BOOST_REQUIRE(regularAfterReplace.image.pixelColor(0, 0) == QColor(Qt::magenta));

  const auto replacedResult = runInteractiveOutput();
  BOOST_CHECK(replacedResult->outputImage().pixelColor(0, 0) == QColor(Qt::magenta));
  BOOST_CHECK(replacedResult->outputImage() == regularAfterReplace.image);
  BOOST_CHECK(cache->find(page0.id(), replacedKey, cached));
  BOOST_CHECK(cached.outputImage.pixelColor(0, 0) == QColor(Qt::magenta));

  // 3. Delete main TIFF: RAM key must become invalid (no stale magenta pixels), and interactive
  //    loading must fall back to composing from the split layers just like OutputFiles::load().
  BOOST_REQUIRE(QFile::remove(plan.paths.mainFile));
  const output::OutputImageCache::Key deletedKey = output::OutputImageCache::Key::build(plan);
  BOOST_CHECK(!deletedKey.valid);
  BOOST_CHECK(!cache->find(page0.id(), deletedKey, cached));

  output::OutputFiles regularFromLayers;
  BOOST_REQUIRE(regularFromLayers.load(plan));
  BOOST_REQUIRE(regularFromLayers.image.pixelColor(0, 0) != QColor(Qt::magenta));

  const auto layersResult = runInteractiveOutput();
  BOOST_CHECK(layersResult->outputImage().pixelColor(0, 0) != QColor(Qt::magenta));
  BOOST_CHECK(layersResult->outputImage() == regularFromLayers.image);

  // 4. Re-create main TIFF: main TIFF must regain priority over composed layers and cache cleanly.
  writeMainTiff(plan.paths.mainFile, outSize, Qt::cyan, 20);
  const output::OutputImageCache::Key recreatedKey = output::OutputImageCache::Key::build(plan);
  BOOST_REQUIRE(recreatedKey.valid);
  BOOST_CHECK(!cache->find(page0.id(), recreatedKey, cached));

  output::OutputFiles regularAfterRecreate;
  BOOST_REQUIRE(regularAfterRecreate.load(plan));
  BOOST_REQUIRE(regularAfterRecreate.image.pixelColor(0, 0) == QColor(Qt::cyan));

  const auto recreatedResult = runInteractiveOutput();
  BOOST_CHECK(recreatedResult->outputImage().pixelColor(0, 0) == QColor(Qt::cyan));
  BOOST_CHECK(recreatedResult->outputImage() == regularAfterRecreate.image);
  BOOST_CHECK(cache->find(page0.id(), recreatedKey, cached));
  BOOST_CHECK(cached.outputImage.pixelColor(0, 0) == QColor(Qt::cyan));
}

BOOST_AUTO_TEST_SUITE_END()
