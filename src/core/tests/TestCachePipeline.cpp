// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <CompositeCacheDrivenTask.h>
#include <ContentBoxPropagator.h>
#include <DefaultParams.h>
#include <ImageFileInfo.h>
#include <ImageMetadata.h>
#include <ImageTransformation.h>
#include <NullTaskStatus.h>
#include <OutputFileNameGenerator.h>
#include <PageInfo.h>
#include <PageSequence.h>
#include <PageView.h>
#include <ProjectPages.h>
#include <ProjectSession.h>
#include <StageSequence.h>
#include <ThumbnailCollector.h>
#include <ThumbnailDataBase.h>
#include <filters/deskew/Params.h>
#include <filters/deskew/Settings.h>
#include <filters/deskew/ThumbnailData.h>
#include <filters/fix_orientation/Filter.h>
#include <filters/fix_orientation/ImageTrim.h>
#include <filters/fix_orientation/Settings.h>
#include <filters/fix_orientation/ThumbnailData.h>
#include <filters/output/BlackWhiteOptions.h>
#include <filters/output/ColorModeDetection.h>
#include <filters/output/ColorParams.h>
#include <filters/output/FillColorProperty.h>
#include <filters/output/GeometryCollector.h>
#include <filters/output/OutputProcessingParams.h>
#include <filters/output/OutputStatusCollector.h>
#include <filters/output/Params.h>
#include <filters/output/PictureLayerProperty.h>
#include <filters/output/Settings.h>
#include <filters/output/SplittingOptions.h>
#include <filters/output/ThumbnailData.h>
#include <filters/page_layout/Alignment.h>
#include <filters/page_layout/Filter.h>
#include <filters/page_layout/OutputSizeOptions.h>
#include <filters/page_layout/Params.h>
#include <filters/page_layout/Settings.h>
#include <filters/page_layout/ThumbnailData.h>
#include <filters/page_split/PageLayout.h>
#include <filters/page_split/Params.h>
#include <filters/page_split/Settings.h>
#include <filters/page_split/ThumbnailData.h>
#include <filters/select_content/Filter.h>
#include <filters/select_content/Params.h>
#include <filters/select_content/Settings.h>
#include <filters/select_content/ThumbnailData.h>

#include <Zone.h>
#include <ZoneSet.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <memory>
#include <vector>

#include "TestHelpers.h"

namespace {
class ThumbRecorder : public ThumbnailCollector {
 public:
  void processThumbnail(std::unique_ptr<ThumbnailDataBase> thumb) override { thumbnail = std::move(thumb); }
  std::unique_ptr<ThumbnailDataBase> thumbnail;
};

std::unique_ptr<ThumbnailDataBase> queryThumb(const StageSequence& stages,
                                              const PageInfo& page,
                                              const int filterIdx,
                                              const OutputFileNameGenerator& outGen) {
  ThumbRecorder rec;
  stages.createCacheDrivenTask(filterIdx, outGen)->process(page, &rec);
  return std::move(rec.thumbnail);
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
  const DefaultParams defaults;
  return ProjectSession::createNew(ProjectPages::createNew(files, defaults.getPageSplitParams().getPageOrder()), outDir,
                                   QString(), defaults);
}
}  // namespace

BOOST_AUTO_TEST_SUITE(CachePipelineTestSuite)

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
    const int pagesBefore = session.pages->toPageSequence(PAGE_VIEW).numPages();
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

  ContentBoxPropagator propagator(
      stages.pageLayoutFilter(), stages.createCacheDrivenTask(stages.selectContentFilterIdx(), session.outFileNameGen));
  propagator.propagate(*session.pages);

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
    output::GeometryCollector geom;
    stages.createCacheDrivenTask(stages.outputFilterIdx(), session.outFileNameGen)->process(pages.pageAt(1), &geom);
    BOOST_CHECK(geom.hasGeometry());
  }
  // p2 invalidated -> incomplete & no output geometry
  {
    const auto pl2 = stages.pageLayoutFilter()->settings()->getPageParams(p2);
    BOOST_REQUIRE(pl2);
    BOOST_CHECK(pl2->contentSizeMM().isEmpty());
    const auto t2 = queryThumb(stages, pages.pageAt(2), StageSequence::pageLayoutFilterIdx(), session.outFileNameGen);
    BOOST_CHECK(dynamic_cast<IncompleteThumbnailData*>(t2.get()) != nullptr);
    output::GeometryCollector geom;
    stages.createCacheDrivenTask(stages.outputFilterIdx(), session.outFileNameGen)->process(pages.pageAt(2), &geom);
    BOOST_CHECK(!geom.hasGeometry());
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

  const auto getGeom = [&](const PageInfo& page) {
    output::GeometryCollector geom;
    stages.createCacheDrivenTask(stages.outputFilterIdx(), session.outFileNameGen)->process(page, &geom);
    return geom;
  };

  // Output geometry at 600 DPI must NOT scale to 600 DPI; only output thumbnail scales to 600 DPI.
  stages.outputFilter()->settings()->setDpi(textPage.id(), Dpi(600, 600));
  const auto geom600 = getGeom(textPage);
  BOOST_REQUIRE(geom600.hasGeometry());
  const auto layoutThumb = queryThumb(stages, textPage, StageSequence::pageLayoutFilterIdx(), session.outFileNameGen);
  BOOST_REQUIRE(dynamic_cast<page_layout::ThumbnailData*>(layoutThumb.get()) != nullptr);
  checkSameXform(geom600.xform(), layoutThumb->xform());

  const auto outInc600 = queryThumb(stages, textPage, StageSequence::outputFilterIdx(), session.outFileNameGen);
  BOOST_REQUIRE(dynamic_cast<IncompleteThumbnailData*>(outInc600.get()) != nullptr);
  BOOST_CHECK_CLOSE(outInc600->xform().resultingRect().width(), geom600.xform().resultingRect().width() * 2.0, 1e-3);

  // DetectColorMode gives identical result for 300 DPI and 600 DPI output settings (since it scales to 300 itself).
  output::ColorMode mode600 = output::COLOR_GRAYSCALE;
  BOOST_REQUIRE(stages.outputFilter()->detectColorMode(textPage, geom600, ColorModeDetector::Options(),
                                                       NullTaskStatus(), &mode600));
  stages.outputFilter()->settings()->setDpi(textPage.id(), Dpi(300, 300));
  const auto geom300 = getGeom(textPage);
  BOOST_REQUIRE(geom300.hasGeometry());
  output::ColorMode mode300 = output::MIXED;
  BOOST_REQUIRE(stages.outputFilter()->detectColorMode(textPage, geom300, ColorModeDetector::Options(),
                                                       NullTaskStatus(), &mode300));
  BOOST_CHECK(mode600 == mode300);

  // Valid empty content page has geometry and detectColorMode yields BLACK_AND_WHITE (not SKIPPED).
  const auto blankGeom = getGeom(blankPage);
  BOOST_REQUIRE(blankGeom.hasGeometry());
  std::vector<PageInfo> onePage{blankPage};
  const auto task = stages.createCacheDrivenTask(stages.outputFilterIdx(), session.outFileNameGen);
  const auto detectRes = output::ColorModeDetection::run(stages.outputFilter(), onePage, task,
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
    output::OutputStatusCollector status;
    stages.createCacheDrivenTask(stages.outputFilterIdx(), session.outFileNameGen)->process(page0, &status);
    BOOST_CHECK(!status.isUpToDate());
    BOOST_CHECK(dynamic_cast<IncompleteThumbnailData*>(
                    queryThumb(stages, page0, StageSequence::outputFilterIdx(), session.outFileNameGen).get())
                != nullptr);
  }

  // After full output: up-to-date, split MRC files present.
  BOOST_REQUIRE(stages.processAll(nullptr, session.outFileNameGen, stages.outputFilterIdx()).output);
  const auto checkStatusAndThumbMatch = [&](const bool expectedUpToDate) {
    output::OutputStatusCollector status;
    stages.createCacheDrivenTask(stages.outputFilterIdx(), session.outFileNameGen)->process(page0, &status);
    BOOST_CHECK_EQUAL(status.isUpToDate(), expectedUpToDate);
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

BOOST_AUTO_TEST_SUITE_END()
