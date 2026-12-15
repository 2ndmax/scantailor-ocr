// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ApplicationSettings.h>
#include <BackgroundTask.h>
#include <DefaultParams.h>
#include <Dpi.h>
#include <Dpm.h>
#include <FileNameDisambiguator.h>
#include <FilterResult.h>
#include <FilterUiInterface.h>
#include <ImageFileInfo.h>
#include <ImageMetadata.h>
#include <ImageSettings.h>
#include <LoadFileTask.h>
#include <OutputFileNameGenerator.h>
#include <PageInfo.h>
#include <PageResult.h>
#include <PageSequence.h>
#include <PageView.h>
#include <PageViewResult.h>
#include <ProcessingOptions.h>
#include <ProcessingStep.h>
#include <ProjectPages.h>
#include <ProjectSession.h>
#include <StageSequence.h>
#include <filters/deskew/Filter.h>
#include <filters/deskew/Params.h>
#include <filters/deskew/Settings.h>
#include <filters/deskew/TaskResult.h>
#include <filters/fix_orientation/Filter.h>
#include <filters/fix_orientation/ImageTrim.h>
#include <filters/fix_orientation/Settings.h>
#include <filters/fix_orientation/TaskResult.h>
#include <filters/output/Filter.h>
#include <filters/output/LastImageViewTab.h>
#include <filters/output/Params.h>
#include <filters/output/Settings.h>
#include <filters/output/TaskResult.h>
#include <filters/page_layout/Filter.h>
#include <filters/page_layout/Params.h>
#include <filters/page_layout/Settings.h>
#include <filters/page_layout/TaskResult.h>
#include <filters/page_split/Filter.h>
#include <filters/page_split/PageLayout.h>
#include <filters/page_split/Params.h>
#include <filters/page_split/Settings.h>
#include <filters/page_split/TaskResult.h>
#include <filters/select_content/DetectionOptions.h>
#include <filters/select_content/Filter.h>
#include <filters/select_content/Params.h>
#include <filters/select_content/Settings.h>
#include <filters/select_content/TaskResult.h>
#include <tiffio.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QTransform>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <memory>
#include <vector>

#include "ScopedMaxThreads.h"
#include "TestHelpers.h"
#include "TestTiffFile.h"

namespace Tests {
namespace {

class StubFilterUi : public FilterUiInterface {
 public:
  void setOptionsWidget(FilterOptionsWidget* /*widget*/, Ownership /*ownership*/) override {}
  void setImageWidget(QWidget* /*widget*/, Ownership /*ownership*/, DebugImages* /*dbg*/, bool /*overlay*/) override {}
  void invalidateThumbnail(const PageId& pageId) override { invalidated.push_back(pageId); }
  void invalidateAllThumbnails() override { ++allInvalidated; }
  std::shared_ptr<AbstractCommand<void>> relinkingDialogRequester() override { return nullptr; }

  std::vector<PageId> invalidated;
  int allInvalidated = 0;
};

ImageFileInfo saveSkewedSpreadScan(const QString& path, const int dpi = 300) {
  QImage img(1600, 1000, QImage::Format_RGB32);
  img.fill(Qt::white);
  {
    QPainter p(&img);
    p.fillRect(QRect(790, 0, 20, 1000), Qt::darkGray);
    p.save();
    p.translate(400, 500);
    p.rotate(2.0);
    for (int y = -280; y <= 280; y += 45) {
      p.fillRect(QRect(-240, y, 480, 18), Qt::black);
    }
    p.restore();
    p.save();
    p.translate(1200, 500);
    p.rotate(-1.5);
    for (int y = -280; y <= 280; y += 45) {
      p.fillRect(QRect(-240, y, 480, 18), Qt::black);
    }
    p.restore();
  }
  if (dpi > 0) {
    const Dpm dpm(Dpi(dpi, dpi));
    img.setDotsPerMeterX(dpm.horizontal());
    img.setDotsPerMeterY(dpm.vertical());
  }
  if (!img.save(path)) {
    return ImageFileInfo(QFileInfo(path), {});
  }
  return ImageFileInfo(QFileInfo(path), {ImageMetadata(img.size(), Dpi(dpi, dpi))});
}

ImageFileInfo saveWhiteOnBlackScan(const QString& path, const int dpi = 300) {
  QImage img(800, 1000, QImage::Format_RGB32);
  img.fill(Qt::black);
  {
    QPainter p(&img);
    p.translate(400, 500);
    p.rotate(2.5);
    for (int y = -280; y <= 280; y += 40) {
      p.fillRect(QRect(-220, y, 440, 18), Qt::white);
    }
  }
  const Dpm dpm(Dpi(dpi, dpi));
  img.setDotsPerMeterX(dpm.horizontal());
  img.setDotsPerMeterY(dpm.vertical());
  if (!img.save(path)) {
    return ImageFileInfo(QFileInfo(path), {});
  }
  return ImageFileInfo(QFileInfo(path), {ImageMetadata(img.size(), Dpi(dpi, dpi))});
}

ImageFileInfo saveTopEdgeSkewScan(const QString& path, const int dpi = 300) {
  QImage img(600, 800, QImage::Format_RGB32);
  img.fill(Qt::white);
  {
    QPainter p(&img);
    QPolygonF topBorder;
    topBorder << QPointF(4, 0) << QPointF(596, 0) << QPointF(596, 24) << QPointF(4, 4);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::black);
    p.drawPolygon(topBorder);
    p.fillRect(QRect(296, 0, 4, 4), Qt::white);
  }
  const Dpm dpm(Dpi(dpi, dpi));
  img.setDotsPerMeterX(dpm.horizontal());
  img.setDotsPerMeterY(dpm.vertical());
  if (!img.save(path)) {
    return ImageFileInfo(QFileInfo(path), {});
  }
  return ImageFileInfo(QFileInfo(path), {ImageMetadata(img.size(), Dpi(dpi, dpi))});
}

uint16_t readTiffCompression(const QString& filePath) {
  TIFF* tif = openTiffFile(filePath, "r");
  BOOST_REQUIRE(tif != nullptr);
  uint16_t compression = 0;
  TIFFGetFieldDefaulted(tif, TIFFTAG_COMPRESSION, &compression);
  TIFFClose(tif);
  return compression;
}

ProjectSession createTwoPageSession(const QTemporaryDir& dir, const DefaultParams& startValues = DefaultParams()) {
  const std::vector<ImageFileInfo> files{saveSkewedSpreadScan(dir.filePath(QStringLiteral("spread.png")), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  auto pages = ProjectPages::createNew(files, startValues.getPageSplitParams().getPageOrder());
  return ProjectSession::createNew(pages, outDir, QString(), startValues);
}

}  // namespace

BOOST_AUTO_TEST_SUITE(RegularPipelineTestSuite)

BOOST_AUTO_TEST_CASE(all_six_stages_and_four_modes_contracts) {
  DefaultParams defaults;
  defaults.setPageSplitParams(page_split::PageSplitParams(page_split::TWO_PAGES));

  const bool modes[][2] = {{false, false}, {false, true}, {true, false}, {true, true}};
  for (int target = processing::FIX_ORIENTATION; target <= processing::OUTPUT; ++target) {
    for (const auto& mode : modes) {
      const bool batch = mode[0];
      const bool debug = mode[1];

      QTemporaryDir dir;
      BOOST_REQUIRE(dir.isValid());
      const ProjectSession session = createTwoPageSession(dir, defaults);
      const StageSequence& stages = *session.stages;

      // Output needs aggregate hard size populated by Margins first, just as GUI/CLI do.
      if (target == processing::OUTPUT) {
        const StageSequence::ProcessAllResult pre
            = stages.processAll(nullptr, session.outFileNameGen, processing::MARGINS);
        BOOST_REQUIRE(pre.failures.empty());
      }

      const PageView view = target <= processing::SPLIT_PAGES ? IMAGE_VIEW : PAGE_VIEW;
      const PageInfo page = session.pages->toPageSequence(view).pageAt(0);
      stages.loadDefaultSettings(page);

      const BackgroundTaskPtr task
          = stages.createTask(page, target, nullptr, session.outFileNameGen, session.pages, batch, debug);
      BOOST_REQUIRE(task != nullptr);
      BOOST_CHECK_EQUAL(task->type(), batch ? BackgroundTask::BATCH : BackgroundTask::INTERACTIVE);

      const FilterResultPtr res = (*task)();
      BOOST_REQUIRE(res != nullptr);
      BOOST_CHECK(res->filter() == stages.filterAt(target));

      const auto* pageRes = dynamic_cast<const PageResult*>(res.get());
      BOOST_REQUIRE(pageRes != nullptr);
      if (target == processing::FIX_ORIENTATION) {
        BOOST_CHECK(pageRes->pageId() == PageId(page.imageId()));
      } else {
        BOOST_CHECK(pageRes->pageId() == page.id());
      }

      StubFilterUi ui;
      res->updateUI(&ui);
      if (target == processing::MARGINS) {
        BOOST_CHECK_EQUAL(ui.allInvalidated + static_cast<int>(ui.invalidated.size()), 1);
      } else {
        BOOST_CHECK_EQUAL(ui.allInvalidated, 0);
        BOOST_REQUIRE_EQUAL(ui.invalidated.size(), 1u);
        BOOST_CHECK(ui.invalidated[0] == pageRes->pageId());
      }

      const auto* viewRes = dynamic_cast<const PageViewResult*>(res.get());
      if (batch) {
        BOOST_CHECK(viewRes == nullptr);
      } else {
        BOOST_REQUIRE(viewRes != nullptr);
        if (target == processing::FIX_ORIENTATION || !debug) {
          BOOST_CHECK(viewRes->dbg() == nullptr);
        } else {
          BOOST_CHECK(viewRes->dbg() != nullptr);
        }
      }

      // Check exact stage result types and ensure downstream stages did NOT run.
      switch (target) {
        case processing::FIX_ORIENTATION: {
          BOOST_CHECK(stages.pageSplitFilter()->settings()->getPageRecord(page.imageId()).params() == nullptr);
          if (!batch) {
            BOOST_CHECK(dynamic_cast<const fix_orientation::TaskResult*>(res.get()) != nullptr);
          }
          break;
        }
        case processing::SPLIT_PAGES: {
          BOOST_CHECK(stages.pageSplitFilter()->settings()->getPageRecord(page.imageId()).params() != nullptr);
          BOOST_CHECK_EQUAL(session.pages->toPageSequence(PAGE_VIEW).numPages(), 2u);
          BOOST_CHECK(stages.deskewFilter()->settings()->getPageParams(PageId(page.imageId(), PageId::LEFT_PAGE))
                      == nullptr);
          if (!batch) {
            const auto* splitRes = dynamic_cast<const page_split::TaskResult*>(res.get());
            BOOST_REQUIRE(splitRes != nullptr);
            // Interactive Split Pages result holds transformation BEFORE sub-page crop.
            BOOST_CHECK(splitRes->xform().preCropArea() == splitRes->xform().origPreCropArea());
          }
          break;
        }
        case processing::DESKEW: {
          const auto deskewP = stages.deskewFilter()->settings()->getPageParams(page.id());
          BOOST_REQUIRE(deskewP != nullptr);
          BOOST_CHECK(!deskewP->dependencies().matches(deskew::Dependencies()));
          const auto scP = stages.selectContentFilter()->settings()->getPageParams(page.id());
          BOOST_CHECK(!scP || scP->dependencies().rotatedPageOutline().isEmpty());
          if (!batch) {
            BOOST_CHECK(dynamic_cast<const deskew::TaskResult*>(res.get()) != nullptr);
          }
          break;
        }
        case processing::SELECT_CONTENT: {
          const auto scP = stages.selectContentFilter()->settings()->getPageParams(page.id());
          BOOST_REQUIRE(scP != nullptr);
          BOOST_CHECK(!scP->dependencies().rotatedPageOutline().isEmpty());
          const auto plP = stages.pageLayoutFilter()->settings()->getPageParams(page.id());
          BOOST_CHECK(!plP || plP->contentSizeMM().isEmpty());
          if (!batch) {
            BOOST_CHECK(dynamic_cast<const select_content::TaskResult*>(res.get()) != nullptr);
          }
          break;
        }
        case processing::MARGINS: {
          BOOST_CHECK(stages.pageLayoutFilter()->settings()->getPageParams(page.id()) != nullptr);
          BOOST_CHECK(!stages.outputFilter()->hasOutputParams(page.id()));
          if (!batch) {
            BOOST_CHECK(dynamic_cast<const page_layout::TaskResult*>(res.get()) != nullptr);
          }
          break;
        }
        case processing::OUTPUT: {
          BOOST_CHECK(stages.outputFilter()->hasOutputParams(page.id()));
          BOOST_CHECK(QFileInfo::exists(session.outFileNameGen.filePathFor(page.id())));
          if (!batch) {
            BOOST_CHECK(dynamic_cast<const output::TaskResult*>(res.get()) != nullptr);
          }
          break;
        }
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(margins_aggregate_size_change_invalidates_all_thumbnails_in_batch_and_interactive) {
  for (const bool batch : {false, true}) {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const std::vector<ImageFileInfo> files{saveTextPageScan(dir.filePath(QStringLiteral("page.png")), 300)};
    BOOST_REQUIRE(!files.front().imageInfo().empty());
    const QString outDir = dir.filePath(QStringLiteral("out"));
    BOOST_REQUIRE(QDir().mkpath(outDir));
    const DefaultParams defaults;
    const ProjectSession session = ProjectSession::createNew(
        ProjectPages::createNew(files, defaults.getPageSplitParams().getPageOrder()), outDir, QString(), defaults);
    const PageInfo page = session.pages->toPageSequence(PAGE_VIEW).pageAt(0);
    session.stages->loadDefaultSettings(page);

    // Seed small content box with zero margins so the next full Margins run enlarges the aggregate size.
    auto layoutSettings = session.stages->pageLayoutFilter()->settings();
    layoutSettings->setHardMarginsMM(page.id(), Margins(0, 0, 0, 0));
    layoutSettings->setPageAutoMarginsEnabled(page.id(), true);
    layoutSettings->updateContentSizeAndGetParams(page.id(), QRectF(100, 100, 300, 400), QRectF(100, 100, 300, 400),
                                                  QSizeF(25.4, 33.8));

    const BackgroundTaskPtr task = session.stages->createTask(page, processing::MARGINS, nullptr,
                                                              session.outFileNameGen, session.pages, batch, false);
    const FilterResultPtr res = (*task)();
    BOOST_REQUIRE(res != nullptr);
    StubFilterUi ui;
    res->updateUI(&ui);
    BOOST_CHECK_EQUAL(ui.allInvalidated, 1);
    BOOST_CHECK(ui.invalidated.empty());
  }
}

BOOST_AUTO_TEST_CASE(frozen_early_and_output_options_vs_live_page_settings) {
  // 1. Frozen deskew blackOnWhiteDetection, defaultDetection, and select_content DetectionOptions.
  {
    QTemporaryDir dirA, dirB;
    BOOST_REQUIRE(dirA.isValid() && dirB.isValid());
    const auto makeWhiteOnBlack = [&](const QTemporaryDir& dir, const bool detectBow) {
      DefaultParams defaults;
      ProcessingOptions proc = defaults.getProcessingOptions();
      proc.blackOnWhiteDetection = detectBow;
      defaults.setProcessingOptions(proc);
      const std::vector<ImageFileInfo> files{saveWhiteOnBlackScan(dir.filePath(QStringLiteral("wob.png")), 300)};
      BOOST_REQUIRE(!files.front().imageInfo().empty());
      const QString outDir = dir.filePath(QStringLiteral("out"));
      BOOST_REQUIRE(QDir().mkpath(outDir));
      return ProjectSession::createNew(ProjectPages::createNew(files, defaults.getPageSplitParams().getPageOrder()),
                                       outDir, QString(), defaults);
    };

    const ProjectSession sessA = makeWhiteOnBlack(dirA, true);
    const ProjectSession sessB = makeWhiteOnBlack(dirB, false);
    const PageInfo pageA = sessA.pages->toPageSequence(PAGE_VIEW).pageAt(0);
    const PageInfo pageB = sessB.pages->toPageSequence(PAGE_VIEW).pageAt(0);

    // Enqueue A with detectBow=true, then mutate to false before running.
    const BackgroundTaskPtr taskA
        = sessA.stages->createTask(pageA, processing::DESKEW, nullptr, sessA.outFileNameGen, sessA.pages, true, false);
    sessA.stages->processingOptions()->blackOnWhiteDetection = false;

    // Enqueue B with detectBow=false, then mutate to true before running.
    const BackgroundTaskPtr taskB
        = sessB.stages->createTask(pageB, processing::DESKEW, nullptr, sessB.outFileNameGen, sessB.pages, true, false);
    sessB.stages->processingOptions()->blackOnWhiteDetection = true;

    BOOST_REQUIRE((*taskA)() != nullptr);
    BOOST_REQUIRE((*taskB)() != nullptr);

    const std::unique_ptr<deskew::Params> dA = sessA.stages->deskewFilter()->settings()->getPageParams(pageA.id());
    const std::unique_ptr<deskew::Params> dB = sessB.stages->deskewFilter()->settings()->getPageParams(pageB.id());
    BOOST_REQUIRE(dA != nullptr && dB != nullptr);
    // White on black rotated 2.5 deg: only A detected polarity & measured ~ -2.5 deg; B treated as all black.
    BOOST_CHECK_SMALL(dA->deskewAngle() + 2.5, 0.4);
    BOOST_CHECK_SMALL(dB->deskewAngle(), 0.05);
  }

  {
    // Frozen select_content DetectionOptions (auto content detection fillFactor/borderTolerance).
    QTemporaryDir dirA, dirB;
    BOOST_REQUIRE(dirA.isValid() && dirB.isValid());
    const auto makeSession = [&](const QTemporaryDir& dir, const int fillFactor) {
      DefaultParams defaults;
      DefaultParams::SelectContentParams sc = defaults.getSelectContentParams();
      sc.setDetectionOptions(select_content::DetectionOptions(fillFactor, 0, false));
      defaults.setSelectContentParams(sc);
      const std::vector<ImageFileInfo> files{saveTopEdgeSkewScan(dir.filePath(QStringLiteral("top.png")), 300)};
      const QString outDir = dir.filePath(QStringLiteral("out"));
      BOOST_REQUIRE(QDir().mkpath(outDir));
      return ProjectSession::createNew(ProjectPages::createNew(files, defaults.getPageSplitParams().getPageOrder()),
                                       outDir, QString(), defaults);
    };

    const ProjectSession sessA = makeSession(dirA, 25);
    const ProjectSession sessB = makeSession(dirB, 90);
    const PageInfo pageA = sessA.pages->toPageSequence(PAGE_VIEW).pageAt(0);
    const PageInfo pageB = sessB.pages->toPageSequence(PAGE_VIEW).pageAt(0);
    sessA.stages->loadDefaultSettings(pageA);
    sessB.stages->loadDefaultSettings(pageB);

    // Mutate deskew detection options & autoOblique/detection defaults after Task A is created, and before running.
    // Note: without loadDefaultSettings overriding deskew, deskew autoOblique and detection are also frozen.
    const BackgroundTaskPtr taskA = sessA.stages->createTask(pageA, processing::SELECT_CONTENT, nullptr,
                                                             sessA.outFileNameGen, sessA.pages, true, false);
    {
      DefaultParams mutated = *sessA.stages->defaultParams();
      DefaultParams::SelectContentParams sc = mutated.getSelectContentParams();
      sc.setDetectionOptions(select_content::DetectionOptions(90, 0, false));
      mutated.setSelectContentParams(sc);
      *sessA.stages->defaultParams() = mutated;
    }

    const BackgroundTaskPtr taskB = sessB.stages->createTask(pageB, processing::SELECT_CONTENT, nullptr,
                                                             sessB.outFileNameGen, sessB.pages, true, false);
    {
      DefaultParams mutated = *sessB.stages->defaultParams();
      DefaultParams::SelectContentParams sc = mutated.getSelectContentParams();
      sc.setDetectionOptions(select_content::DetectionOptions(25, 0, false));
      mutated.setSelectContentParams(sc);
      *sessB.stages->defaultParams() = mutated;
    }

    BOOST_REQUIRE((*taskA)() != nullptr);
    BOOST_REQUIRE((*taskB)() != nullptr);
    const auto pA = sessA.stages->selectContentFilter()->settings()->getPageParams(pageA.id());
    const auto pB = sessB.stages->selectContentFilter()->settings()->getPageParams(pageB.id());
    BOOST_REQUIRE(pA && pB && pA->detectionOptions().has_value() && pB->detectionOptions().has_value());
    BOOST_CHECK_EQUAL(pA->detectionOptions()->fillFactor(), 25);
    BOOST_CHECK_EQUAL(pB->detectionOptions()->fillFactor(), 90);
  }

  // 1c. Frozen deskew defaults (autoOblique + detection) vs live mutations before task execution.
  {
    QTemporaryDir dirTop, dirContent;
    BOOST_REQUIRE(dirTop.isValid() && dirContent.isValid());
    const auto makeDeskewSession = [&](const QTemporaryDir& dir, const deskew::SkewDetection det, const bool oblique) {
      DefaultParams defaults;
      DefaultParams::DeskewParams dk = defaults.getDeskewParams();
      dk.setDetection(det);
      dk.setAutoOblique(oblique);
      defaults.setDeskewParams(dk);
      const std::vector<ImageFileInfo> files{saveTopEdgeSkewScan(dir.filePath(QStringLiteral("top.png")), 300)};
      const QString outDir = dir.filePath(QStringLiteral("out"));
      BOOST_REQUIRE(QDir().mkpath(outDir));
      return ProjectSession::createNew(ProjectPages::createNew(files, defaults.getPageSplitParams().getPageOrder()),
                                       outDir, QString(), defaults);
    };
    const ProjectSession sessTop = makeDeskewSession(dirTop, deskew::DETECT_TOP_EDGE, true);
    const ProjectSession sessContent = makeDeskewSession(dirContent, deskew::DETECT_CONTENT, false);
    const PageInfo pageTop = sessTop.pages->toPageSequence(PAGE_VIEW).pageAt(0);
    const PageInfo pageContent = sessContent.pages->toPageSequence(PAGE_VIEW).pageAt(0);

    const BackgroundTaskPtr taskTop = sessTop.stages->createTask(pageTop, processing::DESKEW, nullptr,
                                                                 sessTop.outFileNameGen, sessTop.pages, true, false);
    {
      DefaultParams mutated = *sessTop.stages->defaultParams();
      DefaultParams::DeskewParams dk = mutated.getDeskewParams();
      dk.setDetection(deskew::DETECT_CONTENT);
      dk.setAutoOblique(false);
      mutated.setDeskewParams(dk);
      *sessTop.stages->defaultParams() = mutated;
    }

    const BackgroundTaskPtr taskContent = sessContent.stages->createTask(
        pageContent, processing::DESKEW, nullptr, sessContent.outFileNameGen, sessContent.pages, true, false);
    {
      DefaultParams mutated = *sessContent.stages->defaultParams();
      DefaultParams::DeskewParams dk = mutated.getDeskewParams();
      dk.setDetection(deskew::DETECT_TOP_EDGE);
      dk.setAutoOblique(true);
      mutated.setDeskewParams(dk);
      *sessContent.stages->defaultParams() = mutated;
    }

    BOOST_REQUIRE((*taskTop)() != nullptr);
    BOOST_REQUIRE((*taskContent)() != nullptr);
    const auto resTop = sessTop.stages->deskewFilter()->settings()->getPageParams(pageTop.id());
    const auto resContent = sessContent.stages->deskewFilter()->settings()->getPageParams(pageContent.id());
    BOOST_REQUIRE(resTop && resContent);
    BOOST_CHECK(resTop->detection() == deskew::DETECT_TOP_EDGE);
    BOOST_CHECK(resTop->autoOblique());
    BOOST_CHECK(resContent->detection() == deskew::DETECT_CONTENT);
    BOOST_CHECK(!resContent->autoOblique());
  }

  // 2. Frozen Output options: TIFF compression, LastImageViewTab, OutputFileNameGenerator outDir.
  {
    QTemporaryDir dirA, dirB;
    BOOST_REQUIRE(dirA.isValid() && dirB.isValid());
    const auto setupForOutput = [&](const QTemporaryDir& dir, const int bwComp, const output::ImageViewTab tab) {
      DefaultParams defaults;
      ProcessingOptions proc = defaults.getProcessingOptions();
      proc.tiffCompression.bw = bwComp;
      defaults.setProcessingOptions(proc);
      const std::vector<ImageFileInfo> files{saveTextPageScan(dir.filePath(QStringLiteral("p.png")), 300)};
      const QString out1 = dir.filePath(QStringLiteral("out1"));
      const QString out2 = dir.filePath(QStringLiteral("out2"));
      BOOST_REQUIRE(QDir().mkpath(out1) && QDir().mkpath(out2));
      auto pages = ProjectPages::createNew(files, defaults.getPageSplitParams().getPageOrder());
      auto session = ProjectSession::createNew(pages, out1, QString(), defaults);
      BOOST_REQUIRE(session.stages->processAll(nullptr, session.outFileNameGen, processing::MARGINS).failures.empty());
      session.stages->outputFilter()->lastTab()->set(tab);
      return session;
    };

    ProjectSession sessA = setupForOutput(dirA, COMPRESSION_LZW, output::TAB_OUTPUT);
    ProjectSession sessB = setupForOutput(dirB, COMPRESSION_ADOBE_DEFLATE, output::TAB_DESPECKLING);
    const PageInfo pageA = sessA.pages->toPageSequence(PAGE_VIEW).pageAt(0);
    const PageInfo pageB = sessB.pages->toPageSequence(PAGE_VIEW).pageAt(0);

    const BackgroundTaskPtr taskA
        = sessA.stages->createTask(pageA, processing::OUTPUT, nullptr, sessA.outFileNameGen, sessA.pages, false, false);
    sessA.stages->processingOptions()->tiffCompression.bw = COMPRESSION_ADOBE_DEFLATE;
    sessA.stages->outputFilter()->lastTab()->set(output::TAB_DESPECKLING);
    sessA.outFileNameGen.setOutDir(dirA.filePath(QStringLiteral("out2")));

    const BackgroundTaskPtr taskB
        = sessB.stages->createTask(pageB, processing::OUTPUT, nullptr, sessB.outFileNameGen, sessB.pages, false, false);
    sessB.stages->processingOptions()->tiffCompression.bw = COMPRESSION_LZW;
    sessB.stages->outputFilter()->lastTab()->set(output::TAB_OUTPUT);
    sessB.outFileNameGen.setOutDir(dirB.filePath(QStringLiteral("out2")));

    const FilterResultPtr resA = (*taskA)();
    const FilterResultPtr resB = (*taskB)();
    const auto* outResA = dynamic_cast<const output::TaskResult*>(resA.get());
    const auto* outResB = dynamic_cast<const output::TaskResult*>(resB.get());
    BOOST_REQUIRE(outResA != nullptr && outResB != nullptr);

    const QString fileA = OutputFileNameGenerator(std::make_shared<FileNameDisambiguator>(),
                                                  dirA.filePath(QStringLiteral("out1")), Qt::LeftToRight)
                              .filePathFor(pageA.id());
    const QString fileB = OutputFileNameGenerator(std::make_shared<FileNameDisambiguator>(),
                                                  dirB.filePath(QStringLiteral("out1")), Qt::LeftToRight)
                              .filePathFor(pageB.id());
    BOOST_REQUIRE(QFileInfo::exists(fileA));
    BOOST_REQUIRE(QFileInfo::exists(fileB));
    BOOST_CHECK_EQUAL(readTiffCompression(fileA), COMPRESSION_LZW);
    BOOST_CHECK_EQUAL(readTiffCompression(fileB), COMPRESSION_ADOBE_DEFLATE);
    BOOST_CHECK(outResA->despeckleVisualization().isNull());
    BOOST_CHECK(!outResB->despeckleVisualization().isNull());
    // Mutated out2 received nothing because outFileNameGen was copied at enqueue time.
    BOOST_CHECK(
        QDir(dirA.filePath(QStringLiteral("out2"))).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty());
  }

  // 3. Live per-page settings changed AFTER createTask and BEFORE running take effect.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const ProjectSession session = createTwoPageSession(dir);
    const PageInfo page = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0);
    session.stages->loadDefaultSettings(page);

    const BackgroundTaskPtr task = session.stages->createTask(page, processing::FIX_ORIENTATION, nullptr,
                                                              session.outFileNameGen, session.pages, false, false);
    // Change live rotation after createTask.
    OrthogonalRotation rot90;
    rot90.nextClockwiseDirection();
    session.stages->fixOrientationFilter()->settings()->applyRotation(page.imageId(), rot90);

    const FilterResultPtr res = (*task)();
    const auto* orientRes = dynamic_cast<const fix_orientation::TaskResult*>(res.get());
    BOOST_REQUIRE(orientRes != nullptr);
    BOOST_CHECK_EQUAL(orientRes->xform().preRotation().toDegrees(), 90);
  }
}

BOOST_AUTO_TEST_CASE(stack_stage_sequence_and_task_lifetime) {
  for (const int target :
       {processing::FIX_ORIENTATION, processing::SPLIT_PAGES, processing::MARGINS, processing::OUTPUT}) {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const std::vector<ImageFileInfo> files{saveTextPageScan(dir.filePath(QStringLiteral("page.png")), 300)};
    const QString outDir = dir.filePath(QStringLiteral("out"));
    BOOST_REQUIRE(QDir().mkpath(outDir));
    const DefaultParams defaults;
    auto pages = ProjectPages::createNew(files, defaults.getPageSplitParams().getPageOrder());

    BackgroundTaskPtr task;
    std::weak_ptr<fix_orientation::Filter> weakOrient;
    std::weak_ptr<output::Filter> weakOutput;
    {
      // Stack-allocated StageSequence plus temporary local outFileNameGen.
      StageSequence stackStages(pages);
      stackStages.startNewProject(defaults);
      weakOrient = stackStages.fixOrientationFilter();
      weakOutput = stackStages.outputFilter();

      const OutputFileNameGenerator localOutGen(std::make_shared<FileNameDisambiguator>(), outDir, Qt::LeftToRight);
      if (target == processing::OUTPUT) {
        BOOST_REQUIRE(stackStages.processAll(nullptr, localOutGen, processing::MARGINS).failures.empty());
      }
      const PageView view = target <= processing::SPLIT_PAGES ? IMAGE_VIEW : PAGE_VIEW;
      const PageInfo page = pages->toPageSequence(view).pageAt(0);
      stackStages.loadDefaultSettings(page);
      task = stackStages.createTask(page, target, nullptr, localOutGen, pages, false, false);
    }
    // stackStages is already destroyed! The task must still run safely without dangling references.
    FilterResultPtr result = (*task)();
    BOOST_REQUIRE(result != nullptr);
    // Destroy the task before using the result.
    task.reset();

    BOOST_REQUIRE(result->filter() != nullptr);
    StubFilterUi ui;
    result->updateUI(&ui);
    BOOST_CHECK_EQUAL(ui.invalidated.size() + ui.allInvalidated, 1u);
    if (target == processing::OUTPUT) {
      BOOST_CHECK(!weakOutput.expired());
      BOOST_CHECK_EQUAL(QDir(outDir).entryList({QStringLiteral("*.tif")}, QDir::Files).size(), 1);
    }
    if (target == processing::FIX_ORIENTATION) {
      BOOST_CHECK(!weakOrient.expired());
    }
  }
}

BOOST_AUTO_TEST_CASE(cancellation_and_error_classification) {
  // 1. Cancelled before start -> returns nullptr, touches no downstream state.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const ProjectSession session = createTwoPageSession(dir);
    const PageInfo page = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0);
    session.stages->loadDefaultSettings(page);
    const BackgroundTaskPtr task = session.stages->createTask(page, processing::MARGINS, nullptr,
                                                              session.outFileNameGen, session.pages, true, false);
    task->cancel();
    BOOST_CHECK((*task)() == nullptr);
    BOOST_CHECK(session.stages->fixOrientationFilter()->imageSettings()->getPageParams(page.id()) == nullptr);
    BOOST_CHECK(session.stages->pageSplitFilter()->settings()->getPageRecord(page.imageId()).params() == nullptr);
    const auto deskewAfter = session.stages->deskewFilter()->settings()->getPageParams(page.id());
    BOOST_CHECK(!deskewAfter || deskewAfter->dependencies().matches(deskew::Dependencies()));
    const auto layoutAfter = session.stages->pageLayoutFilter()->settings()->getPageParams(page.id());
    BOOST_CHECK(!layoutAfter || layoutAfter->contentSizeMM().isEmpty());
  }

  // 1b. Deterministic mid-pipeline cancellation after SPLIT_PAGES pass stops before MARGINS/OUTPUT.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const ProjectSession session = createTwoPageSession(dir);
    const StageSequence::ProcessAllResult cancelled = session.stages->processAll(
        nullptr, session.outFileNameGen, processing::OUTPUT,
        [](const StageSequence::PageProgress& p) { return p.lastFilterIdx < processing::SPLIT_PAGES; });
    BOOST_CHECK(cancelled.cancelled);
    BOOST_CHECK(!cancelled.output);
    BOOST_CHECK(cancelled.failures.empty());
    BOOST_CHECK(session.stages->pageSplitFilter()
                    ->settings()
                    ->getPageRecord(session.pages->toPageSequence(IMAGE_VIEW).pageAt(0).imageId())
                    .params()
                != nullptr);
    const PageId p0 = session.pages->toPageSequence(PAGE_VIEW).pageAt(0).id();
    BOOST_CHECK(session.stages->deskewFilter()->settings()->getPageParams(p0) == nullptr);
    BOOST_CHECK(session.stages->pageLayoutFilter()->settings()->getPageParams(p0) == nullptr);
    BOOST_CHECK(!session.stages->outputFilter()->hasOutputParams(p0));
  }

  // 2. Unwritable output dir -> !hasOutputParams and OUTPUT_NOT_WRITTEN in processAll().
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const std::vector<ImageFileInfo> files{saveTextPageScan(dir.filePath(QStringLiteral("page.png")), 300)};
    const QString blockerFile = dir.filePath(QStringLiteral("not_a_dir"));
    BOOST_REQUIRE(Tests::writeFile(blockerFile, "file"));
    const DefaultParams defaults;
    auto pages = ProjectPages::createNew(files, defaults.getPageSplitParams().getPageOrder());
    const ProjectSession session = ProjectSession::createNew(pages, blockerFile, QString(), defaults);
    const StageSequence::ProcessAllResult res
        = session.stages->processAll(nullptr, session.outFileNameGen, processing::OUTPUT);
    BOOST_REQUIRE_EQUAL(res.failures.size(), 1u);
    BOOST_CHECK(res.failures[0].kind == StageSequence::PageFailure::OUTPUT_NOT_WRITTEN);
    BOOST_CHECK(!session.stages->outputFilter()->hasOutputParams(pages->toPageSequence(PAGE_VIEW).pageAt(0).id()));
  }

  // 3. Load failure message formatting and classification.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString imgPath = dir.filePath(QStringLiteral("broken.png"));
    const ImageFileInfo info = saveTextPageScan(imgPath, 300);
    BOOST_REQUIRE(Tests::writeFile(imgPath, "corrupt"));
    const QString outDir = dir.filePath(QStringLiteral("out"));
    BOOST_REQUIRE(QDir().mkpath(outDir));
    const DefaultParams defaults;
    auto pages = ProjectPages::createNew({info}, defaults.getPageSplitParams().getPageOrder());
    const ProjectSession session = ProjectSession::createNew(pages, outDir, QString(), defaults);
    const PageInfo page = pages->toPageSequence(IMAGE_VIEW).pageAt(0);
    const BackgroundTaskPtr task = session.stages->createTask(page, processing::FIX_ORIENTATION, nullptr,
                                                              session.outFileNameGen, pages, false, false);
    const FilterResultPtr res = (*task)();
    BOOST_REQUIRE(res != nullptr);
    BOOST_CHECK(res->filter() == nullptr);
    QStringList reasons;
    LoadFileTask::Failure failure = LoadFileTask::Failure::PROCESSING;
    BOOST_CHECK(LoadFileTask::isFailure(res, &reasons, &failure));
    BOOST_CHECK(failure == LoadFileTask::Failure::LOAD);
    QString msg;
    Qt::TextFormat fmt = Qt::AutoText;
    BOOST_CHECK(LoadFileTask::errorMessage(*res, &msg, &fmt));
    BOOST_CHECK(!msg.isEmpty());
  }
}

BOOST_AUTO_TEST_CASE(parallel_processing_with_split_pending_oblique_and_layout) {
  const auto runWithThreads = [](const int threads) {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    DefaultParams defaults;
    defaults.setPageSplitParams(page_split::PageSplitParams(page_split::TWO_PAGES));
    const std::vector<ImageFileInfo> files{saveSkewedSpreadScan(dir.filePath(QStringLiteral("1-spread.png")), 300),
                                           saveSkewedSpreadScan(dir.filePath(QStringLiteral("2-spread.png")), 300)};
    const QString outDir = dir.filePath(QStringLiteral("out"));
    BOOST_REQUIRE(QDir().mkpath(outDir));
    auto pages = ProjectPages::createNew(files, defaults.getPageSplitParams().getPageOrder());
    const ProjectSession session = ProjectSession::createNew(pages, outDir, QString(), defaults);

    const PageInfo spread1 = pages->toPageSequence(IMAGE_VIEW).pageAt(0);
    // Manual split on first spread, auto on second.
    page_split::Settings::UpdateAction manualSplit;
    manualSplit.setLayoutType(page_split::TWO_PAGES);
    session.stages->pageSplitFilter()->settings()->updatePage(spread1.imageId(), manualSplit);

    const ScopedMaxThreads scopedThreads(threads);
    const StageSequence::ProcessAllResult pass1
        = session.stages->processAll(nullptr, session.outFileNameGen, processing::SPLIT_PAGES);
    BOOST_REQUIRE(pass1.failures.empty());
    BOOST_REQUIRE_EQUAL(pages->toPageSequence(PAGE_VIEW).numPages(), 4u);

    // Queue pending auto-oblique on first logical page.
    const PageId firstPageId = pages->toPageSequence(PAGE_VIEW).pageAt(0).id();
    session.stages->deskewFilter()->settings()->setPendingAutoOblique(firstPageId, true);

    const StageSequence::ProcessAllResult full = session.stages->processAll(
        nullptr, session.outFileNameGen, processing::OUTPUT, {}, {}, nullptr, processing::DESKEW);
    BOOST_REQUIRE(full.failures.empty());
    BOOST_REQUIRE(full.output);

    std::vector<QByteArray> outputs;
    for (const PageInfo& p : pages->toPageSequence(PAGE_VIEW)) {
      outputs.push_back(Tests::readFile(session.outFileNameGen.filePathFor(p.id())));
      BOOST_REQUIRE(!outputs.back().isEmpty());
    }
    return outputs;
  };

  const std::vector<QByteArray> t1 = runWithThreads(1);
  const std::vector<QByteArray> t4 = runWithThreads(4);
  BOOST_REQUIRE_EQUAL(t1.size(), 4u);
  BOOST_CHECK(t1 == t4);
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
