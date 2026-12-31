// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <list>
#include <new>
#include <unordered_map>

#include "CachePipelineTestHelpers.h"

using namespace cache_pipeline_test;

BOOST_AUTO_TEST_SUITE(CachePipelineOutputTestSuite)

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

  // A stale layer with incompatible dimensions must force reprocessing.
  BOOST_REQUIRE(QFile::remove(plan.paths.mainFile));
  writeMainTiff(plan.paths.foreground, outSize + QSize(1, 0), Qt::white, 30);
  BOOST_CHECK(!regularFromLayers.load(plan));
  BOOST_CHECK(regularFromLayers.image.isNull());
}

namespace {
struct DummyCacheEntry {
  PageId pageId;
  int tag = 0;
  std::size_t bytes = 0;
};

struct ThrowingCacheIndex {
  using List = std::list<DummyCacheEntry>;
  std::unordered_map<PageId, List::iterator> map;
  bool throwNext = false;

  auto find(const PageId& id) { return map.find(id); }
  auto end() { return map.end(); }
  void erase(std::unordered_map<PageId, List::iterator>::iterator it) { map.erase(it); }

  template <typename... Args>
  auto emplace(Args&&... args) {
    if (throwNext) {
      throwNext = false;
      throw std::bad_alloc();
    }
    return map.emplace(std::forward<Args>(args)...);
  }
};
}  // namespace

BOOST_AUTO_TEST_CASE(output_image_cache_insert_failure_rolls_back_and_preserves_invariants) {
  using List = ThrowingCacheIndex::List;

  auto checkInvariants = [](List& lru, ThrowingCacheIndex& index, const std::size_t currentBytes) {
    BOOST_CHECK_EQUAL(lru.size(), index.map.size());
    std::size_t sum = 0;
    for (auto it = lru.begin(); it != lru.end(); ++it) {
      sum += it->bytes;
      const auto found = index.map.find(it->pageId);
      BOOST_REQUIRE(found != index.map.end());
      BOOST_CHECK(found->second == it);
    }
    BOOST_CHECK_EQUAL(currentBytes, sum);
  };

  auto evictFor = [](List& lru, ThrowingCacheIndex& index, std::size_t& currentBytes, const std::size_t maxBytes,
                     const std::size_t bytes) {
    while (!lru.empty() && (currentBytes > maxBytes - bytes)) {
      const auto victimIt = index.find(lru.back().pageId);
      if (victimIt != index.end()) {
        currentBytes -= victimIt->second->bytes;
        lru.erase(victimIt->second);
        index.erase(victimIt);
      } else {
        lru.pop_back();
      }
    }
  };

  const PageId p1(ImageId(QStringLiteral("p1.png"), 0), PageId::SINGLE_PAGE);
  const PageId p2(ImageId(QStringLiteral("p2.png"), 0), PageId::SINGLE_PAGE);
  const std::size_t maxBytes = 1000;

  List lru;
  ThrowingCacheIndex index;
  std::size_t currentBytes = 0;

  // 1. Fail index.emplace() after lru.push_front() succeeds: no orphan may remain.
  index.throwNext = true;
  BOOST_CHECK_THROW(output::detail::insertCacheEntry(lru, index, currentBytes, p1, DummyCacheEntry{p1, 1, 600}, 600),
                    std::bad_alloc);
  checkInvariants(lru, index, currentBytes);

  // 2. Subsequent reuse and reinsertion of the same PageId succeeds.
  output::detail::insertCacheEntry(lru, index, currentBytes, p1, DummyCacheEntry{p1, 2, 600}, 600);
  checkInvariants(lru, index, currentBytes);

  // 3. Storing p2 triggers eviction. With an orphan for p1 left behind, eviction matches p1's
  //    live index entry and leaves the orphan stuck in lru.
  evictFor(lru, index, currentBytes, maxBytes, 500);
  BOOST_CHECK_EQUAL(lru.size(), std::size_t{0});
  output::detail::insertCacheEntry(lru, index, currentBytes, p2, DummyCacheEntry{p2, 3, 500}, 500);
  checkInvariants(lru, index, currentBytes);
  BOOST_CHECK_EQUAL(currentBytes, std::size_t{500});
  BOOST_CHECK(index.find(p1) == index.end());
  BOOST_REQUIRE(index.find(p2) != index.end());
  BOOST_CHECK_EQUAL(index.find(p2)->second->tag, 3);
}

BOOST_AUTO_TEST_CASE(failed_output_write_does_not_repopulate_ram_cache) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ImageFileInfo file = Tests::saveTextPageScan(dir.filePath(QStringLiteral("page.png")), 300);
  BOOST_REQUIRE(!file.imageInfo().empty());

  const ProjectSession session = createSession(dir, {file});
  StageSequence& stages = *session.stages;
  const PageInfo page0 = session.pages->toPageSequence(PAGE_VIEW).pageAt(0);

  output::ColorParams cp;
  cp.setColorMode(output::MIXED);
  stages.outputFilter()->settings()->setColorParams(page0.id(), cp);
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

  const output::OutputRenderPlan plan = makePlan();
  BOOST_REQUIRE(QFileInfo::exists(plan.paths.mainFile));
  BOOST_REQUIRE(QFileInfo::exists(plan.paths.automask));

  // Make the existing automask unwritable while keeping it on disk so Key::build(plan) stays valid.
  const QFileDevice::Permissions origMaskPerms = QFile(plan.paths.automask).permissions();
  const QFileDevice::Permissions origDirPerms = QFile(QFileInfo(plan.paths.automask).absolutePath()).permissions();
  struct RestorePerms {
    QString maskPath;
    QString dirPath;
    QFileDevice::Permissions maskPerms;
    QFileDevice::Permissions dirPerms;
    ~RestorePerms() {
      QFile(dirPath).setPermissions(dirPerms);
      QFile(maskPath).setPermissions(maskPerms);
    }
  } restore{plan.paths.automask, QFileInfo(plan.paths.automask).absolutePath(), origMaskPerms, origDirPerms};

  QFile(plan.paths.automask).setPermissions(QFileDevice::ReadOwner | QFileDevice::ReadUser | QFileDevice::ReadGroup);
#ifndef Q_OS_WIN
  QFile(QFileInfo(plan.paths.automask).absolutePath())
      .setPermissions(QFileDevice::ReadOwner | QFileDevice::ExeOwner | QFileDevice::ReadUser | QFileDevice::ExeUser);
#endif

  {
    const QImage probe(4, 4, QImage::Format_Mono);
    if (TiffWriter::writeImage(plan.paths.automask, probe)) {
      BOOST_TEST_MESSAGE("Skipping read-only automask assertion because platform allowed overwriting it.");
      return;
    }
  }

  // Force a re-render by changing despeckle level while leaving existing output/automask files intact.
  const auto cache = stages.outputFilter()->imageCache();
  BOOST_REQUIRE(cache != nullptr);
  stages.outputFilter()->settings()->setDespeckleLevel(page0.id(), 0.0);

  const BackgroundTaskPtr task
      = stages.createTask(page0, StageSequence::outputFilterIdx(), nullptr, session.outFileNameGen, session.pages,
                          /*batch=*/false, /*debug=*/false);
  BOOST_REQUIRE(task != nullptr);
  BOOST_REQUIRE((*task)() != nullptr);

  // Output params were invalidated because files.write() failed, so RAM cache must stay empty.
  BOOST_CHECK(stages.outputFilter()->settings()->getOutputParams(page0.id()) == nullptr);
  const output::OutputImageCache::Key afterKey = output::OutputImageCache::Key::build(makePlan());
  BOOST_REQUIRE(afterKey.valid);
  BOOST_CHECK_EQUAL(cache->entryCount(), std::size_t{0});
}

BOOST_AUTO_TEST_SUITE_END()
