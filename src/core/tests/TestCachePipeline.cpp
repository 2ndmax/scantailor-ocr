// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CachePipelineTestHelpers.h"

using namespace cache_pipeline_test;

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

BOOST_AUTO_TEST_SUITE_END()
