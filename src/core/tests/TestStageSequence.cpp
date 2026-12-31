// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ImageFileInfo.h>
#include <ImageSettings.h>
#include <PageProcessor.h>
#include <PageSequence.h>
#include <PreviewRenderer.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectSession.h>
#include <StageSequence.h>
#include <StageSequenceMarginsReplay.h>
#include <SystemMemory.h>
#include <ThreadBudget.h>
#include <filters/fix_orientation/Filter.h>
#include <filters/fix_orientation/Settings.h>
#include <filters/page_layout/Settings.h>
#include <filters/page_split/Filter.h>
#include <filters/page_split/PageLayout.h>
#include <filters/page_split/Params.h>
#include <filters/page_split/Settings.h>

#include <QByteArray>
#include <QByteArrayView>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QTranslator>
#include <algorithm>
#include <atomic>
#include <boost/test/unit_test.hpp>
#include <map>
#include <new>
#include <set>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <vector>

#include "ImageReaderTestHelpers.h"
#include "ScopedMaxThreads.h"
#include "TestHelpers.h"

BOOST_AUTO_TEST_SUITE(StageSequenceTestSuite)

namespace {
/** A new project of \p numPages scanned pages, page0.png and so on, in \p dir, its output in "out" there. */
ProjectSession createProject(const QTemporaryDir& dir, const int numPages) {
  std::vector<ImageFileInfo> files;
  for (int i = 0; i < numPages; ++i) {
    files.push_back(Tests::saveTextPageScan(dir.filePath(QStringLiteral("page%1.png").arg(i)), 300));
    BOOST_REQUIRE(!files.back().imageInfo().empty());
  }
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  const ProjectProfile startValues;
  return ProjectSession::fromFiles(files, outDir, QString(), startValues);
}

/** The output files of \p session by name, with their content. */
std::map<QString, QByteArray> outputFiles(const ProjectSession& session) {
  std::map<QString, QByteArray> files;
  const QDir outDir(session.outFileNameGen.outDir());
  const auto outputNames = outDir.entryList({QStringLiteral("*.tif")}, QDir::Files);
  for (const QString& name : outputNames) {
    QFile file(outDir.filePath(name));
    BOOST_REQUIRE(file.open(QIODevice::ReadOnly));
    files[name] = file.readAll();
  }
  return files;
}
}  // namespace

BOOST_AUTO_TEST_CASE(preview_preserves_rotated_trim_through_split) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const auto session = createProject(dir, 1);
  const PageInfo page = session.pages->toPageSequence(PAGE_VIEW).pageAt(0);
  const auto orientation = session.stages->fixOrientationFilter()->settings();
  OrthogonalRotation rotation;
  rotation.nextClockwiseDirection();
  orientation->applyRotation(page.imageId(), rotation);
  orientation->setTrim(page.imageId(), fix_orientation::ImageTrim{true, 10, 20, 30, 40});

  // A stored outline covering the entire rotated scan must not undo the trim.
  const QSize rotated = page.metadata().size().transposed();
  const page_split::PageLayout layout(QRectF(QPointF(), rotated));
  page_split::Settings::UpdateAction action;
  action.setLayoutType(page_split::SINGLE_PAGE_UNCUT);
  action.setParams(page_split::Params(layout, page_split::Dependencies(), MODE_MANUAL));
  session.stages->pageSplitFilter()->settings()->updatePage(page.imageId(), action);

  for (const auto step : {PreviewRenderer::FIX_ORIENTATION, PreviewRenderer::SPLIT_PAGES, PreviewRenderer::DESKEW,
                          PreviewRenderer::SELECT_CONTENT, PreviewRenderer::MARGINS}) {
    const auto result = PreviewRenderer::render(session, page, {step, 0, false});
    BOOST_REQUIRE_MESSAGE(result.ok(), result.error.toStdString());
    BOOST_CHECK_EQUAL(result.image.width(), rotated.width() - 60);
    BOOST_CHECK_EQUAL(result.image.height(), rotated.height() - 40);
  }
}

BOOST_AUTO_TEST_CASE(preview_split_uses_the_trimmed_image_origin) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const auto session = createProject(dir, 1);
  const PageInfo image = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0);
  const fix_orientation::ImageTrim trim{true, 100, 50, 20, 10};
  session.stages->fixOrientationFilter()->settings()->setTrim(image.imageId(), trim);
  const QRectF frame(QPointF(), trim.toInnerRect(image.metadata().size()).size());
  const int top = 400;
  const int bottom = 600;
  const page_split::PageLayout layout(frame, QLineF(top, 0, bottom, frame.height()));
  page_split::Settings::UpdateAction action;
  action.setLayoutType(page_split::TWO_PAGES);
  action.setParams(page_split::Params(layout, page_split::Dependencies(), MODE_MANUAL));
  session.stages->pageSplitFilter()->settings()->updatePage(image.imageId(), action);
  session.pages->setLayoutTypeFor(image.imageId(), ProjectPages::TWO_PAGE_LAYOUT);

  const PageSequence pages = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(pages.numPages(), 2);
  for (const PageInfo& page : pages) {
    const auto result = PreviewRenderer::render(session, page, {PreviewRenderer::DESKEW, 0, false});
    BOOST_REQUIRE_MESSAGE(result.ok(), result.error.toStdString());
    const bool left = page.id().subPage() == PageId::LEFT_PAGE;
    BOOST_REQUIRE_EQUAL(result.image.width(), left ? bottom : int(frame.width()) - top);
    BOOST_REQUIRE_EQUAL(result.image.height(), frame.height());
    // Inside the bounding rectangle, the wedge across the slanted cut belongs to the other page.
    const int y = left ? 20 : result.image.height() - 20;
    BOOST_CHECK_EQUAL(result.image.pixel(left ? bottom - 20 : 20, y), qRgb(224, 224, 224));
    BOOST_CHECK_EQUAL(result.image.pixel(left ? 20 : result.image.width() - 20, y), qRgb(255, 255, 255));
  }
}

BOOST_AUTO_TEST_CASE(filter_order_views_and_identity) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const auto session = createProject(dir, 1);
  const StageSequence& stages = *session.stages;
  const std::vector<StageSequence::FilterPtr> expected{stages.fixOrientationFilter(), stages.pageSplitFilter(),
                                                       stages.deskewFilter(),         stages.selectContentFilter(),
                                                       stages.pageLayoutFilter(),     stages.outputFilter()};
  BOOST_REQUIRE_EQUAL(stages.count(), 6);
  for (int i = 0; i < stages.count(); ++i) {
    BOOST_CHECK(stages.filterAt(i) == expected[i]);
    BOOST_CHECK_EQUAL(stages.findFilter(expected[i]), i);
    BOOST_CHECK(stages.filterAt(i)->getView() == (i < 2 ? IMAGE_VIEW : PAGE_VIEW));
  }
  BOOST_CHECK_EQUAL(stages.findFilter(nullptr), -1);
  BOOST_CHECK_EQUAL(stages.findFilter(std::make_shared<fix_orientation::Filter>()), -1);
}

// core_tests has no QApplication, only a QCoreApplication, like a command line tool without a
// display: creating a widget would end the program. The steps create their options panels only
// when the GUI asks for them, so a project can be set up and processed without one.
BOOST_AUTO_TEST_CASE(test_process_all_without_gui) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath("page.png"), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());

  const QString outDir = QDir(dir.path()).absoluteFilePath("out");
  BOOST_REQUIRE(QDir().mkpath(outDir));
  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);

  // Without thumbnails: they are pixmaps, which also need a GUI.
  const StageSequence::ProcessAllResult result
      = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->outputFilterIdx());
  BOOST_CHECK(result.failures.empty());
  BOOST_CHECK(result.output);
  BOOST_CHECK_EQUAL(QDir(outDir).entryList({"*.tif"}, QDir::Files).size(), 1);
}


// Pages processed side by side give the same files as one after the other. Two projects: run
// again, the same project would keep the files that are up to date.
BOOST_AUTO_TEST_CASE(test_parallel_same_output) {
  QTemporaryDir serialDir;
  QTemporaryDir parallelDir;
  BOOST_REQUIRE(serialDir.isValid() && parallelDir.isValid());
  const ProjectSession serial = createProject(serialDir, 4);
  const ProjectSession parallel = createProject(parallelDir, 4);
  {
    const Tests::ScopedMaxThreads threads(1);
    const StageSequence::ProcessAllResult result
        = serial.stages->processAll(nullptr, serial.outFileNameGen, serial.stages->outputFilterIdx());
    BOOST_CHECK(result.failures.empty());
    BOOST_CHECK(result.output);
  }
  {
    const Tests::ScopedMaxThreads threads(4);
    const StageSequence::ProcessAllResult result
        = parallel.stages->processAll(nullptr, parallel.outFileNameGen, parallel.stages->outputFilterIdx());
    BOOST_CHECK(result.failures.empty());
    BOOST_CHECK(result.output);
  }
  const std::map<QString, QByteArray> serialFiles = outputFiles(serial);
  BOOST_CHECK_EQUAL(serialFiles.size(), 4u);
  BOOST_CHECK(serialFiles == outputFiles(parallel));
}

// The progress is told in the calling thread, one page after the other, in each pass.
BOOST_AUTO_TEST_CASE(test_parallel_progress) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 3);

  const Tests::ScopedMaxThreads threads(4);
  const QThread* const caller = QThread::currentThread();
  bool inCaller = true;
  std::map<int, std::vector<int>> doneByPass;
  const StageSequence::ProcessAllResult result = session.stages->processAll(
      nullptr, session.outFileNameGen, session.stages->outputFilterIdx(), [&](const StageSequence::PageProgress& p) {
        inCaller = inCaller && (QThread::currentThread() == caller);
        doneByPass[p.lastFilterIdx].push_back(p.done);
        return true;
      });
  BOOST_CHECK(result.failures.empty());
  BOOST_CHECK(result.output);
  BOOST_CHECK(inCaller);
  BOOST_CHECK_EQUAL(doneByPass.size(), 3u);
  const std::vector<int> expected{1, 2, 3};
  for (const auto& [pass, done] : doneByPass) {
    BOOST_TEST(done == expected, boost::test_tools::per_element());
  }
}

// The hook after Margins runs before any output file is written, also when the run ends at
// Margins. It gives a caller one place to use the geometry of all pages.
BOOST_AUTO_TEST_CASE(test_process_all_calls_after_margins_before_output) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 1);

  int calls = 0;
  bool noOutputYet = false;
  const StageSequence::ProcessAllResult result = session.stages->processAll(
      nullptr, session.outFileNameGen, session.stages->outputFilterIdx(), {}, [&] {
        ++calls;
        noOutputYet = QDir(session.outFileNameGen.outDir()).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty();
        return true;
      });
  BOOST_CHECK(result.failures.empty());
  BOOST_CHECK(result.output);
  BOOST_CHECK_EQUAL(calls, 1);
  BOOST_CHECK(noOutputYet);

  QTemporaryDir marginsDir;
  BOOST_REQUIRE(marginsDir.isValid());
  const ProjectSession marginsOnly = createProject(marginsDir, 1);
  calls = 0;
  const StageSequence::ProcessAllResult marginsResult = marginsOnly.stages->processAll(
      nullptr, marginsOnly.outFileNameGen, marginsOnly.stages->pageLayoutFilterIdx(), {}, [&] {
        ++calls;
        return true;
      });
  BOOST_CHECK(!marginsResult.output);
  BOOST_CHECK_EQUAL(calls, 1);
}

// Cancelled while pages run side by side: those running are finished, no other starts, and a
// second run completes the output.
BOOST_AUTO_TEST_CASE(test_parallel_cancel) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 8);

  const Tests::ScopedMaxThreads threads(4);
  const int outputIdx = session.stages->outputFilterIdx();
  const StageSequence::ProcessAllResult cancelled
      = session.stages->processAll(nullptr, session.outFileNameGen, outputIdx,
                                   [&](const StageSequence::PageProgress& p) { return p.lastFilterIdx != outputIdx; });
  BOOST_CHECK(cancelled.cancelled);
  BOOST_CHECK(!cancelled.output);
  BOOST_CHECK(cancelled.failures.empty());
  BOOST_CHECK_LT(outputFiles(session).size(), 8u);

  const StageSequence::ProcessAllResult secondRun
      = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->outputFilterIdx());
  BOOST_CHECK(secondRun.failures.empty());
  BOOST_CHECK(secondRun.output);
  BOOST_CHECK_EQUAL(outputFiles(session).size(), 8u);
}

// A throwing progress callback while other pages are running in the pool propagates the exception
// after joining all submitted workers (before the outcome queue is destroyed), starts no further
// pages, and a second run completes the output.
BOOST_AUTO_TEST_CASE(test_parallel_progress_exception) {
  struct ProgressAbort : std::runtime_error {
    using std::runtime_error::runtime_error;
  };

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 8);

  const Tests::ScopedMaxThreads threads(4);
  const std::size_t expectedInFlight = static_cast<std::size_t>(ThreadBudget::maxThreads());
  const int outputIdx = session.stages->outputFilterIdx();
  bool caught = false;
  try {
    session.stages->processAll(nullptr, session.outFileNameGen, outputIdx, [&](const StageSequence::PageProgress& p) {
      if (p.lastFilterIdx == outputIdx) {
        throw ProgressAbort("stop pass");
      }
      return true;
    });
  } catch (const ProgressAbort&) {
    caught = true;
  }
  BOOST_REQUIRE(caught);
  // executor.stop() is not called on throw, so all already-submitted tasks must have finished
  // before unwinding returned, while no later pages were started.
  BOOST_CHECK_EQUAL(outputFiles(session).size(), expectedInFlight);

  const StageSequence::ProcessAllResult secondRun
      = session.stages->processAll(nullptr, session.outFileNameGen, outputIdx);
  BOOST_CHECK(secondRun.failures.empty());
  BOOST_CHECK(secondRun.output);
  BOOST_CHECK_EQUAL(outputFiles(session).size(), 8u);
}

// The failures are told in the order of the pages, whichever page fails first.
BOOST_AUTO_TEST_CASE(test_parallel_error_order) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 4);
  BOOST_REQUIRE(Tests::writeFile(dir.filePath(QStringLiteral("page1.png")), "not an image"));
  BOOST_REQUIRE(Tests::writeFile(dir.filePath(QStringLiteral("page3.png")), "not an image"));

  const Tests::ScopedMaxThreads threads(4);
  const StageSequence::ProcessAllResult result
      = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->outputFilterIdx());
  BOOST_REQUIRE_EQUAL(result.failures.size(), 2u);
  BOOST_CHECK(!result.output);
  BOOST_CHECK(result.failures[0].page.imageId().filePath().endsWith(QStringLiteral("page1.png")));
  BOOST_CHECK(result.failures[1].page.imageId().filePath().endsWith(QStringLiteral("page3.png")));
}

// The progress names each page with its result: the halves of a split image, an image that fails,
// and the pages of that image skipped in the later passes.
BOOST_AUTO_TEST_CASE(test_progress_names_the_page_and_its_result) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath(QStringLiteral("book.png")), 300),
                                         Tests::saveTextPageScan(dir.filePath(QStringLiteral("broken.png")), 300)};
  BOOST_REQUIRE(!files[0].imageInfo().empty());
  BOOST_REQUIRE(!files[1].imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile startValues;
  // Two pages per image, so the Split pass cuts book.png without depending on the detection.
  startValues.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  BOOST_REQUIRE(Tests::writeFile(dir.filePath(QStringLiteral("broken.png")), "not an image"));

  std::vector<StageSequence::PageProgress> calls;
  const StageSequence::ProcessAllResult result
      = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->pageLayoutFilterIdx(),
                                   [&](const StageSequence::PageProgress& progress) {
                                     calls.push_back(progress);
                                     return true;
                                   });
  BOOST_CHECK(!result.cancelled);
  BOOST_REQUIRE_EQUAL(result.failures.size(), 1u);
  BOOST_CHECK(result.failures[0].kind == StageSequence::PageFailure::LOAD_FAILED);

  // The result of each page by pass, file and half.
  std::map<std::tuple<int, QString, PageId::SubPage>, StageSequence::PageProgress> byPage;
  for (const StageSequence::PageProgress& progress : calls) {
    const PageId& id = progress.page.id();
    byPage[{progress.lastFilterIdx, QFileInfo(id.imageId().filePath()).fileName(), id.subPage()}] = progress;
  }
  BOOST_REQUIRE_EQUAL(byPage.size(), calls.size());

  const int splitIdx = session.stages->pageSplitFilterIdx();
  const int marginsIdx = session.stages->pageLayoutFilterIdx();
  const auto status = [&](const int pass, const char* file, const PageId::SubPage subPage) {
    const auto it = byPage.find({pass, QString::fromLatin1(file), subPage});
    BOOST_REQUIRE_MESSAGE(it != byPage.end(), "no progress for " << file << " in pass " << pass);
    return it->second;
  };
  BOOST_CHECK(status(splitIdx, "book.png", PageId::SINGLE_PAGE).status == StageSequence::PageProgress::OK);
  const StageSequence::PageProgress broken = status(splitIdx, "broken.png", PageId::SINGLE_PAGE);
  BOOST_CHECK(broken.status == StageSequence::PageProgress::FAILED);
  BOOST_CHECK(broken.failure.kind == StageSequence::PageFailure::LOAD_FAILED);
  BOOST_CHECK(broken.failure.page.imageId() == broken.page.imageId());

  BOOST_CHECK(status(marginsIdx, "book.png", PageId::LEFT_PAGE).status == StageSequence::PageProgress::OK);
  BOOST_CHECK(status(marginsIdx, "book.png", PageId::RIGHT_PAGE).status == StageSequence::PageProgress::OK);
  int brokenSkippedCount = 0;
  for (const StageSequence::PageProgress& progress : calls) {
    if ((progress.lastFilterIdx == marginsIdx) && progress.page.imageId().filePath().endsWith("broken.png")) {
      BOOST_CHECK(progress.status == StageSequence::PageProgress::SKIPPED);
      ++brokenSkippedCount;
    }
  }
  BOOST_CHECK_EQUAL(brokenSkippedCount, 1);
  // Split: two images; Margins: the two halves of book.png and what broken.png has.
  BOOST_CHECK_EQUAL(std::count_if(calls.begin(), calls.end(),
                                  [&](const StageSequence::PageProgress& p) { return p.lastFilterIdx == splitIdx; }),
                    2);
  for (const StageSequence::PageProgress& progress : calls) {
    BOOST_CHECK(progress.done >= 1);
    BOOST_CHECK(progress.done <= progress.total);
  }
}

BOOST_AUTO_TEST_CASE(test_propagate_orientations) {
  const auto quarterTurns = [](int turns) {
    OrthogonalRotation r;
    for (int i = 0; i < turns; ++i) {
      r.nextClockwiseDirection();
    }
    return r;
  };
  const auto subPagesFor = [](const PageSequence& seq, const ImageId& id) {
    std::vector<PageId::SubPage> subs;
    for (const PageInfo& p : seq) {
      if (p.imageId() == id) {
        subs.push_back(p.id().subPage());
      }
    }
    return subs;
  };

  // Empty project: safe no-op.
  {
    auto emptyPages = std::make_shared<ProjectPages>();
    StageSequence emptyStages(emptyPages);
    emptyStages.propagateOrientations();
    BOOST_CHECK_EQUAL(emptyPages->toPageSequence(PAGE_VIEW).numPages(), 0);
  }

  // Construct synthetic ImageFileInfo entries pointing to non-existent files:
  // ProjectPages::createNew normalizes filePath via QFileInfo::absoluteFilePath().
  // Direct propagation must not load image files from disk or create cache tasks.
  const auto absId = [](const char* name) { return ImageId(QFileInfo(QString::fromLatin1(name)).absoluteFilePath()); };
  const ImageId imgMissing = absId("nonexistent_missing_rot.png");
  const ImageId imgRot90 = absId("nonexistent_rot90.png");
  const ImageId imgRot180 = absId("nonexistent_rot180.png");
  const ImageId imgRot270 = absId("nonexistent_rot270.png");
  const ImageId imgManual = absId("nonexistent_manual.png");
  const ImageId imgAlreadyMatching = absId("nonexistent_matching.png");

  const Dpi dpi(300, 300);
  const QSize landscape(2000, 1200);
  const std::vector<ImageFileInfo> files{
      ImageFileInfo(QFileInfo(imgMissing.filePath()), {ImageMetadata(landscape, dpi)}),
      ImageFileInfo(QFileInfo(imgRot90.filePath()), {ImageMetadata(landscape, dpi)}),
      ImageFileInfo(QFileInfo(imgRot180.filePath()), {ImageMetadata(QSize(1200, 2000), dpi)}),
      ImageFileInfo(QFileInfo(imgRot270.filePath()), {ImageMetadata(QSize(1200, 2000), dpi)}),
      ImageFileInfo(QFileInfo(imgManual.filePath()), {ImageMetadata(landscape, dpi)}),
      ImageFileInfo(QFileInfo(imgAlreadyMatching.filePath()), {ImageMetadata(landscape, dpi)}),
  };

  const ProjectProfile profile;
  auto pages = ProjectPages::createNew(files, profile.defaults.pageSplit.pageOrder);
  StageSequence stages(pages);
  stages.startNewProject(profile);

  auto orientSettings = stages.fixOrientationFilter()->settings();
  auto splitSettings = stages.pageSplitFilter()->settings();

  // imgMissing: leave without explicit rotation entry -> must default to 0° (stays 2 halves in landscape).
  // Active trim must not affect the propagated rotation.
  orientSettings->setTrim(imgMissing, fix_orientation::ImageTrim{true, 10, 20, 30, 40});

  // imgRot90: landscape -> 90° (portrait) -> 2 halves must collapse to SINGLE_PAGE.
  orientSettings->applyRotation(imgRot90, quarterTurns(1));
  orientSettings->setTrim(imgRot90, fix_orientation::ImageTrim{true, 5, 5, 5, 5});

  // imgRot180: portrait rotated 180° -> stays portrait (SINGLE_PAGE).
  orientSettings->applyRotation(imgRot180, quarterTurns(2));

  // imgRot270: portrait -> 270° (landscape) -> SINGLE_PAGE must split into LEFT_PAGE + RIGHT_PAGE.
  orientSettings->applyRotation(imgRot270, quarterTurns(3));

  // imgManual: explicit manual layout SINGLE_PAGE_UNCUT rotated 90° and back -> manual layout must remain.
  {
    page_split::Settings::UpdateAction act;
    act.setLayoutType(page_split::SINGLE_PAGE_UNCUT);
    splitSettings->updatePage(imgManual, act);
    pages->setLayoutTypeFor(imgManual, ProjectPages::ONE_PAGE_LAYOUT);
  }
  orientSettings->applyRotation(imgManual, quarterTurns(1));

  // imgAlreadyMatching: stored page_split::Params already match 90° in Dependencies, while rotated 90°
  // in landscape -> pageOrientationUpdate must leave the stored Params untouched (even if layout would differ).
  {
    page_split::PageLayout manualTwo(QRectF(0, 0, 2000, 1200), QLineF(1000, 0, 1000, 1200));
    page_split::Params storedParams(
        manualTwo,
        page_split::Dependencies(landscape, quarterTurns(1), QPolygonF(QRectF(0, 0, 2000, 1200)),
                                 page_split::AUTO_LAYOUT_TYPE),
        MODE_AUTO);
    page_split::Settings::UpdateAction act;
    act.setLayoutType(page_split::AUTO_LAYOUT_TYPE);
    act.setParams(storedParams);
    splitSettings->updatePage(imgAlreadyMatching, act);
    // Start imgAlreadyMatching as 2 halves before propagating, and verify params & layout stay untouched.
    pages->autoSetLayoutTypeFor(imgAlreadyMatching, quarterTurns(0));
  }
  orientSettings->applyRotation(imgAlreadyMatching, quarterTurns(1));

  // Before propagation: imgRot90 has LEFT+RIGHT (2), imgRot270 has SINGLE (1).
  const PageSequence beforeSeq = pages->toPageSequence(PAGE_VIEW);
  BOOST_CHECK_EQUAL(subPagesFor(beforeSeq, imgRot90).size(), 2u);
  BOOST_CHECK_EQUAL(subPagesFor(beforeSeq, imgRot270).size(), 1u);

  stages.propagateOrientations();

  const PageSequence afterSeq = pages->toPageSequence(PAGE_VIEW);
  BOOST_CHECK(
      (subPagesFor(afterSeq, imgMissing) == std::vector<PageId::SubPage>{PageId::LEFT_PAGE, PageId::RIGHT_PAGE}));
  BOOST_CHECK((subPagesFor(afterSeq, imgRot90) == std::vector<PageId::SubPage>{PageId::SINGLE_PAGE}));
  BOOST_CHECK((subPagesFor(afterSeq, imgRot180) == std::vector<PageId::SubPage>{PageId::SINGLE_PAGE}));
  BOOST_CHECK(
      (subPagesFor(afterSeq, imgRot270) == std::vector<PageId::SubPage>{PageId::LEFT_PAGE, PageId::RIGHT_PAGE}));
  BOOST_CHECK((subPagesFor(afterSeq, imgManual) == std::vector<PageId::SubPage>{PageId::SINGLE_PAGE}));
  BOOST_CHECK((subPagesFor(afterSeq, imgAlreadyMatching)
               == std::vector<PageId::SubPage>{PageId::LEFT_PAGE, PageId::RIGHT_PAGE}));
  BOOST_REQUIRE(splitSettings->getPageRecord(imgManual).layoutType() != nullptr);
  BOOST_CHECK(*splitSettings->getPageRecord(imgManual).layoutType() == page_split::SINGLE_PAGE_UNCUT);
  BOOST_REQUIRE(splitSettings->getPageRecord(imgAlreadyMatching).params() != nullptr);
  BOOST_CHECK(splitSettings->getPageRecord(imgAlreadyMatching).params()->dependencies().orientation()
              == quarterTurns(1));

  // Now rotate imgMissing 90° and imgRot90 another 90° (180°, back to landscape), propagate again:
  orientSettings->applyRotation(imgMissing, quarterTurns(1));
  orientSettings->applyRotation(imgRot90, quarterTurns(2));
  stages.propagateOrientations();

  const PageSequence seq2 = pages->toPageSequence(PAGE_VIEW);
  BOOST_CHECK((subPagesFor(seq2, imgMissing) == std::vector<PageId::SubPage>{PageId::SINGLE_PAGE}));
  BOOST_CHECK((subPagesFor(seq2, imgRot90) == std::vector<PageId::SubPage>{PageId::LEFT_PAGE, PageId::RIGHT_PAGE}));
}

BOOST_AUTO_TEST_CASE(test_batch_memory_budget_throttles_and_avoids_deadlock) {
  using Budget = StageSequence::BatchMemoryBudget;
  using Profile = Budget::PageMemoryProfile;

  // Unknown available RAM (0) disables throttling.
  {
    Budget unlimited(0, true);
    BOOST_CHECK_EQUAL(unlimited.budgetBytes(), 0u);
    const Profile hugeProfile{QSize(6000, 8000), Dpi(300, 300), Dpi(600, 600), false, true, true};
    const uint64_t huge = Budget::estimatePageBytes(hugeProfile);
    BOOST_CHECK(unlimited.canAdmit(huge, 0));
    unlimited.onStarted(huge);
    BOOST_CHECK(unlimited.canAdmit(huge, 4));
  }

  // Verify empty/invalid sizes and earlier-pass vs output-pass (BW, color/mixed, split, DPI scaling) estimates.
  const QSize spreadSize(9760, 6272);
  const uint64_t spreadPixels = uint64_t(9760) * 6272;
  BOOST_CHECK_EQUAL(Budget::estimatePageBytes(Profile{QSize(), Dpi(400, 400), Dpi(600, 600), false, true, true}), 0u);
  BOOST_CHECK_EQUAL(Budget::estimatePageBytes(Profile{QSize(-10, 10), Dpi(), Dpi(), false, false, false}), 0u);

  const uint64_t earlyPage = Budget::estimatePageBytes(Profile{spreadSize, Dpi(400, 400), Dpi(), false, false, false});
  BOOST_CHECK_EQUAL(earlyPage, spreadPixels * 6u);

  // Split 400 -> 600 DPI (2.25x output pixels on half the spread):
  const uint64_t splitScaledOutPixels = (spreadPixels / 2u) * 9u / 4u;
  const uint64_t bwSplitPage
      = Budget::estimatePageBytes(Profile{spreadSize, Dpi(400, 400), Dpi(600, 600), true, true, false});
  const uint64_t mixedSplitPage
      = Budget::estimatePageBytes(Profile{spreadSize, Dpi(400, 400), Dpi(600, 600), true, true, true});
  BOOST_CHECK_EQUAL(bwSplitPage, spreadPixels * 5u + splitScaledOutPixels * 4u);
  BOOST_CHECK_EQUAL(mixedSplitPage, spreadPixels * 5u + splitScaledOutPixels * 9u);
  BOOST_CHECK_LT(bwSplitPage, mixedSplitPage);

  // Downscaling (600 -> 300 DPI = 0.25x output pixels) reduces the output working-set estimate.
  const uint64_t downscaledPage
      = Budget::estimatePageBytes(Profile{QSize(4000, 6000), Dpi(600, 600), Dpi(300, 300), false, true, true});
  const uint64_t fullPixels = uint64_t(4000) * 6000;
  BOOST_CHECK_EQUAL(downscaledPage, fullPixels * 5u + (fullPixels / 4u) * 9u);

  // Available RAM enough so 75% fits exactly 2 mixed split pages.
  const uint64_t availForTwo = (mixedSplitPage * 2u * 4u + 2u) / 3u;
  Budget budget(availForTwo, true);
  BOOST_CHECK(budget.canAdmit(mixedSplitPage, 0));
  budget.onStarted(mixedSplitPage);
  BOOST_CHECK(budget.canAdmit(mixedSplitPage, 1));
  budget.onStarted(mixedSplitPage);
  BOOST_CHECK(!budget.canAdmit(mixedSplitPage, 2));

  // Once one finishes, another can be admitted.
  budget.onFinished(mixedSplitPage);
  BOOST_CHECK(budget.canAdmit(mixedSplitPage, 1));
  BOOST_CHECK_EQUAL(budget.inFlightBytes(), mixedSplitPage);
  budget.onFinished(mixedSplitPage);
  BOOST_CHECK_EQUAL(budget.inFlightBytes(), 0u);

  // A single page larger than the budget is still admitted when nothing is running (no deadlock),
  // while a second page waits until it completes.
  Budget tiny(100 * 1024 * 1024, true);
  BOOST_CHECK(tiny.canAdmit(mixedSplitPage, 0));
  tiny.onStarted(mixedSplitPage);
  BOOST_CHECK(!tiny.canAdmit(earlyPage, 1));
  tiny.onFinished(mixedSplitPage);
  tiny.onFinished(mixedSplitPage);  // saturating floor at 0
  BOOST_CHECK_EQUAL(tiny.inFlightBytes(), 0u);

  // Overflow protection for extreme metadata dimensions.
  const uint64_t saturated = Budget::estimatePageBytes(
      Profile{QSize(2000000000, 2000000000), Dpi(100, 100), Dpi(1200, 1200), false, true, true});
  BOOST_CHECK_EQUAL(saturated, std::numeric_limits<uint64_t>::max());
}

BOOST_AUTO_TEST_CASE(test_memory_throttled_process_all_processes_every_page) {
  struct ScopedAvailableMemory {
    explicit ScopedAvailableMemory(const uint64_t bytes) { SystemMemory::setAvailableBytesOverride(bytes); }
    ScopedAvailableMemory(const ScopedAvailableMemory&) = delete;
    ScopedAvailableMemory& operator=(const ScopedAvailableMemory&) = delete;
    ~ScopedAvailableMemory() { SystemMemory::setAvailableBytesOverride(std::nullopt); }
  };
  static_assert(!std::is_copy_constructible_v<ScopedAvailableMemory>);
  static_assert(!std::is_copy_assignable_v<ScopedAvailableMemory>);

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 4);

  const Tests::ScopedMaxThreads threads(4);
  // 1 KiB available RAM forces BatchMemoryBudget::canAdmit() to defer whenever a page is already running.
  const ScopedAvailableMemory lowMemory(1024);

  std::set<PageId> outputReported;
  int outputDoneCount = 0;
  const StageSequence::ProcessAllResult result = session.stages->processAll(
      nullptr, session.outFileNameGen, session.stages->outputFilterIdx(), [&](const StageSequence::PageProgress& p) {
        if (p.lastFilterIdx == session.stages->outputFilterIdx()) {
          outputReported.insert(p.page.id());
          outputDoneCount = p.done;
        }
        return true;
      });

  BOOST_CHECK(result.failures.empty());
  BOOST_CHECK(result.output);
  BOOST_CHECK_EQUAL(outputDoneCount, 4);
  BOOST_CHECK_EQUAL(outputReported.size(), 4u);
  BOOST_CHECK_EQUAL(outputFiles(session).size(), 4u);
}

BOOST_AUTO_TEST_CASE(test_pages_for_image_respects_layout_direction_and_removed_halves) {
  const Dpi dpi(300, 300);
  const QSize spread(3000, 2000);
  const ImageId id(QFileInfo(QStringLiteral("spread.png")).absoluteFilePath());
  const std::vector<ImageFileInfo> files{ImageFileInfo(QFileInfo(id.filePath()), {ImageMetadata(spread, dpi)})};

  auto ltrPages = ProjectPages::createNew(files, Qt::LeftToRight);
  ltrPages->setLayoutTypeFor(id, ProjectPages::TWO_PAGE_LAYOUT);
  const auto ltr = ltrPages->pagesForImage(id);
  BOOST_REQUIRE_EQUAL(ltr.size(), 2u);
  BOOST_CHECK(ltr[0].id().subPage() == PageId::LEFT_PAGE);
  BOOST_CHECK(ltr[1].id().subPage() == PageId::RIGHT_PAGE);

  ltrPages->removePages({ltr[0].id()});
  const auto ltrAfterRemove = ltrPages->pagesForImage(id);
  BOOST_REQUIRE_EQUAL(ltrAfterRemove.size(), 1u);
  BOOST_CHECK(ltrAfterRemove[0].id().subPage() == PageId::RIGHT_PAGE);

  auto rtlPages = ProjectPages::createNew(files, Qt::RightToLeft);
  rtlPages->setLayoutTypeFor(id, ProjectPages::TWO_PAGE_LAYOUT);
  const auto rtl = rtlPages->pagesForImage(id);
  BOOST_REQUIRE_EQUAL(rtl.size(), 2u);
  BOOST_CHECK(rtl[0].id().subPage() == PageId::RIGHT_PAGE);
  BOOST_CHECK(rtl[1].id().subPage() == PageId::LEFT_PAGE);

  BOOST_CHECK(ltrPages->pagesForImage(ImageId(QStringLiteral("missing.png"))).empty());
}

BOOST_AUTO_TEST_CASE(test_fused_spread_progress_serial_parallel_and_image_settings) {
  auto makeSpreadProject = [](const QTemporaryDir& dir, const int numSpreads) {
    std::vector<ImageFileInfo> files;
    for (int i = 0; i < numSpreads; ++i) {
      files.push_back(Tests::saveTextPageScan(dir.filePath(QStringLiteral("spread%1.png").arg(i)), 300));
      BOOST_REQUIRE(!files.back().imageInfo().empty());
    }
    const QString outDir = dir.filePath(QStringLiteral("out"));
    BOOST_REQUIRE(QDir().mkpath(outDir));
    ProjectProfile profile;
    profile.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
    return ProjectSession::fromFiles(files, outDir, QString(), profile);
  };

  QTemporaryDir serialDir;
  QTemporaryDir parallelDir;
  BOOST_REQUIRE(serialDir.isValid() && parallelDir.isValid());
  const ProjectSession serial = makeSpreadProject(serialDir, 2);
  const ProjectSession parallel = makeSpreadProject(parallelDir, 2);

  std::vector<int> passOrder;
  std::map<int, std::vector<int>> doneByPass;
  const QThread* const caller = QThread::currentThread();
  bool allInCaller = true;
  {
    const Tests::ScopedMaxThreads threads(1);
    const auto res = serial.stages->processAll(nullptr, serial.outFileNameGen, serial.stages->outputFilterIdx(),
                                               [&](const StageSequence::PageProgress& p) {
                                                 allInCaller = allInCaller && (QThread::currentThread() == caller);
                                                 if (passOrder.empty() || passOrder.back() != p.lastFilterIdx) {
                                                   passOrder.push_back(p.lastFilterIdx);
                                                 }
                                                 doneByPass[p.lastFilterIdx].push_back(p.done);
                                                 return true;
                                               });
    BOOST_CHECK(res.failures.empty());
    BOOST_CHECK(res.output);
  }
  BOOST_CHECK(allInCaller);
  const std::vector<int> expectedPasses{StageSequence::pageSplitFilterIdx(), StageSequence::pageLayoutFilterIdx(),
                                        StageSequence::outputFilterIdx()};
  BOOST_TEST(passOrder == expectedPasses, boost::test_tools::per_element());
  BOOST_TEST(doneByPass[StageSequence::pageSplitFilterIdx()] == (std::vector<int>{1, 2}),
             boost::test_tools::per_element());
  BOOST_TEST(doneByPass[StageSequence::pageLayoutFilterIdx()] == (std::vector<int>{1, 2, 3, 4}),
             boost::test_tools::per_element());
  BOOST_TEST(doneByPass[StageSequence::outputFilterIdx()] == (std::vector<int>{1, 2, 3, 4}),
             boost::test_tools::per_element());

  // Both sub-pages of every spread get fix_orientation image params populated.
  const auto fixImageSettings = serial.stages->fixOrientationFilter()->imageSettings();
  for (const PageInfo& page : serial.pages->toPageSequence(PAGE_VIEW)) {
    BOOST_CHECK(fixImageSettings->getPageParams(page.id()) != nullptr);
  }

  {
    const Tests::ScopedMaxThreads threads(4);
    const auto res = parallel.stages->processAll(nullptr, parallel.outFileNameGen, parallel.stages->outputFilterIdx());
    BOOST_CHECK(res.failures.empty());
    BOOST_CHECK(res.output);
  }
  BOOST_CHECK_EQUAL(outputFiles(serial).size(), 4u);
  BOOST_CHECK(outputFiles(serial) == outputFiles(parallel));
}

BOOST_AUTO_TEST_CASE(test_cancel_after_split_leaves_subpage_settings_unset) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath(QStringLiteral("spread.png")), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile profile;
  profile.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), profile);
  const auto orientation = session.stages->fixOrientationFilter()->imageSettings();
  const auto margins = session.stages->pageLayoutFilter()->settings();
  const int splitIdx = session.stages->pageSplitFilterIdx();
  const int marginsIdx = session.stages->pageLayoutFilterIdx();

  // Repeat with the Split settings saved by the first cancellation.
  for (int run = 0; run < 2; ++run) {
    std::vector<int> progressStages;
    const auto cancelled = session.stages->processAll(nullptr, session.outFileNameGen, marginsIdx,
                                                      [&](const StageSequence::PageProgress& progress) {
                                                        progressStages.push_back(progress.lastFilterIdx);
                                                        return progress.lastFilterIdx != splitIdx;
                                                      });
    BOOST_CHECK(cancelled.cancelled);
    BOOST_CHECK(cancelled.failures.empty());
    BOOST_TEST(progressStages == (std::vector<int>{splitIdx}), boost::test_tools::per_element());
    const PageSequence pages = session.pages->toPageSequence(PAGE_VIEW);
    BOOST_REQUIRE_EQUAL(pages.numPages(), 2);
    for (const PageInfo& page : pages) {
      BOOST_CHECK(!orientation->getPageParams(page.id()));
      BOOST_CHECK(margins->isParamsNull(page.id()));
    }
  }

  const auto resumed = session.stages->processAll(nullptr, session.outFileNameGen, marginsIdx);
  BOOST_CHECK(!resumed.cancelled);
  BOOST_CHECK(resumed.failures.empty());
  for (const PageInfo& page : session.pages->toPageSequence(PAGE_VIEW)) {
    BOOST_CHECK(orientation->getPageParams(page.id()));
    BOOST_CHECK(!margins->isParamsNull(page.id()));
  }
}

BOOST_AUTO_TEST_CASE(test_cached_split_lazy_decode_oom_names_the_selected_subpage) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString imagePath = dir.filePath(QStringLiteral("spread.png"));
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(imagePath, 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile profile;
  profile.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), profile);
  const int splitIdx = session.stages->pageSplitFilterIdx();
  const int marginsIdx = session.stages->pageLayoutFilterIdx();
  const auto prepared = session.stages->processAll(
      nullptr, session.outFileNameGen, marginsIdx,
      [&](const StageSequence::PageProgress& progress) { return progress.lastFilterIdx != splitIdx; });
  BOOST_REQUIRE(prepared.cancelled);
  BOOST_REQUIRE(prepared.failures.empty());
  const PageSequence pages = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(pages.numPages(), 2);
  const PageInfo& right = pages.pageAt(1);
  BOOST_REQUIRE(right.id().subPage() == PageId::RIGHT_PAGE);
  BOOST_REQUIRE(session.stages->pageLayoutFilter()->settings()->isParamsNull(right.id()));

  // The replacement has the same header size and a sample layout rejected by the TIFF decoder.
  const QSize size = right.metadata().size();
  image_reader_test::TiffSpec spec;
  spec.width = size.width();
  spec.height = size.height();
  spec.bitsPerSample = 1;
  spec.samplesPerPixel = 17;
  BOOST_REQUIRE(image_reader_test::writeTiff(imagePath, spec, [](int, int, int) { return 0.0; }));
  BOOST_REQUIRE(verifySourceHeaderMatchesMetadata(right.imageId(), right.metadata()));

  // Inject at the decoder's diagnostic without replacing the production image loader.
  class DecodeFailureTranslator final : public QTranslator {
   public:
    bool isEmpty() const override { return false; }
    QString translate(const char* context, const char* text, const char*, int) const override {
      if ((QByteArrayView(context) == "TiffReader") && (QByteArrayView(text) == "Inconsistent image layout.")) {
        ++attempts;
        throw std::bad_alloc();
      }
      return {};
    }

    mutable std::atomic<int> attempts{0};
  } translator;
  BOOST_REQUIRE(QCoreApplication::installTranslator(&translator));

  const std::set<PageId> selected{right.id()};
  int attemptsAtSplit = -1;
  bool splitSucceeded = false;
  const auto result = session.stages->processAll(
      nullptr, session.outFileNameGen, marginsIdx,
      [&](const StageSequence::PageProgress& progress) {
        if (progress.lastFilterIdx == splitIdx) {
          splitSucceeded = progress.status == StageSequence::PageProgress::OK;
          attemptsAtSplit = translator.attempts.load();
        }
        return true;
      },
      {}, &selected);
  BOOST_REQUIRE(splitSucceeded);
  BOOST_REQUIRE_EQUAL(attemptsAtSplit, 0);
  BOOST_REQUIRE_EQUAL(translator.attempts.load(), 1);
  BOOST_CHECK(!result.cancelled);
  BOOST_REQUIRE_EQUAL(result.failures.size(), 1u);
  BOOST_CHECK(result.failures.front().page.imageId() == right.imageId());
  BOOST_CHECK_EQUAL(result.failures.front().page.subPage(), right.id().subPage());
  BOOST_CHECK(result.failures.front().kind == StageSequence::PageFailure::PROCESSING_FAILED);
  BOOST_CHECK(result.failures.front().reasons.contains(QCoreApplication::translate("StageSequence", "Out of memory.")));
}

BOOST_AUTO_TEST_CASE(test_grouped_spread_selection_failure_and_cancel) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath(QStringLiteral("spread.png")), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile profile;
  profile.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), profile);

  // Selected single half: only LEFT_PAGE runs Margins and writes an output TIFF.
  {
    const PageId leftId(ImageId(files.front().fileInfo().absoluteFilePath()), PageId::LEFT_PAGE);
    const std::set<PageId> onlyLeft{leftId};
    const auto res = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->outputFilterIdx(), {},
                                                {}, &onlyLeft);
    BOOST_CHECK(res.failures.empty());
    BOOST_CHECK(res.output);
    BOOST_CHECK_EQUAL(outputFiles(session).size(), 1u);
    BOOST_CHECK(QFile::exists(session.outFileNameGen.filePathFor(leftId)));
  }

  // Prepare both halves up to Margins for output-only failure and cancellation tests.
  {
    const auto prep
        = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->pageLayoutFilterIdx());
    BOOST_CHECK(prep.failures.empty());
  }
  const PageSequence pages = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(pages.numPages(), 2);
  QFile::remove(session.outFileNameGen.filePathFor(pages.pageAt(0).id()));
  QFile::remove(session.outFileNameGen.filePathFor(pages.pageAt(1).id()));

  // Cancel after the first half in Output with 1 thread: second half must not be written.
  {
    const Tests::ScopedMaxThreads threads(1);
    const int outputIdx = session.stages->outputFilterIdx();
    const auto cancelled = session.stages->processAll(
        nullptr, session.outFileNameGen, outputIdx, [&](const StageSequence::PageProgress& p) { return p.done < 1; },
        {}, nullptr, outputIdx);
    BOOST_CHECK(cancelled.cancelled);
    BOOST_CHECK(!cancelled.output);
    BOOST_CHECK(QFile::exists(session.outFileNameGen.filePathFor(pages.pageAt(0).id())));
    BOOST_CHECK(!QFile::exists(session.outFileNameGen.filePathFor(pages.pageAt(1).id())));

    const auto resumed
        = session.stages->processAll(nullptr, session.outFileNameGen, outputIdx, {}, {}, nullptr, outputIdx);
    BOOST_CHECK(resumed.failures.empty());
    BOOST_CHECK(resumed.output);
    BOOST_CHECK(QFile::exists(session.outFileNameGen.filePathFor(pages.pageAt(1).id())));
  }

  // Corrupt the image before Output-only pass: first half reports FAILED (LOAD_FAILED), second SKIPPED.
  // processAll() still sets result.output = true because the Output pass ran through all pages.
  BOOST_REQUIRE(Tests::writeFile(files.front().fileInfo().absoluteFilePath(), "corrupt"));
  std::vector<StageSequence::PageProgress::Status> statuses;
  const auto failed = session.stages->processAll(
      nullptr, session.outFileNameGen, session.stages->outputFilterIdx(),
      [&](const StageSequence::PageProgress& p) {
        statuses.push_back(p.status);
        return true;
      },
      {}, nullptr, session.stages->outputFilterIdx());
  BOOST_CHECK(failed.output);
  BOOST_REQUIRE_EQUAL(failed.failures.size(), 1u);
  BOOST_CHECK(failed.failures[0].kind == StageSequence::PageFailure::LOAD_FAILED);
  BOOST_REQUIRE_EQUAL(statuses.size(), 2u);
  BOOST_CHECK(statuses[0] == StageSequence::PageProgress::FAILED);
  BOOST_CHECK(statuses[1] == StageSequence::PageProgress::SKIPPED);
}

BOOST_AUTO_TEST_CASE(test_verify_source_header_matches_metadata) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("page.png"));
  const ImageFileInfo saved = Tests::saveTextPageScan(path, 300);
  BOOST_REQUIRE(!saved.imageInfo().empty());
  const ImageId id(saved.fileInfo().absoluteFilePath());
  const ImageMetadata expected = saved.imageInfo().front();

  BOOST_CHECK(verifySourceHeaderMatchesMetadata(id, expected));
  BOOST_CHECK(!verifySourceHeaderMatchesMetadata(ImageId(dir.filePath(QStringLiteral("missing.png"))), expected));
  BOOST_CHECK(!verifySourceHeaderMatchesMetadata(id, ImageMetadata(QSize(), expected.dpi())));
  BOOST_CHECK(!verifySourceHeaderMatchesMetadata(id, ImageMetadata(expected.size() + QSize(1, 0), expected.dpi())));

  const QString corrupt = dir.filePath(QStringLiteral("corrupt.png"));
  BOOST_REQUIRE(Tests::writeFile(corrupt, "not an image"));
  BOOST_CHECK(!verifySourceHeaderMatchesMetadata(ImageId(corrupt), expected));
}

BOOST_AUTO_TEST_CASE(test_zero_load_cache_hit_and_partial_dirty_spread) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString imgPath = dir.filePath(QStringLiteral("spread.png"));
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(imgPath, 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile profile;
  profile.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), profile);

  const auto firstRun = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->outputFilterIdx());
  BOOST_CHECK(firstRun.failures.empty());
  BOOST_CHECK(firstRun.output);
  const PageSequence pages = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(pages.numPages(), 2);
  const QString leftOut = session.outFileNameGen.filePathFor(pages.pageAt(0).id());
  const QString rightOut = session.outFileNameGen.filePathFor(pages.pageAt(1).id());
  const QDateTime leftMtime = QFileInfo(leftOut).lastModified();
  const QDateTime rightMtime = QFileInfo(rightOut).lastModified();
  BOOST_REQUIRE(QFileInfo::exists(leftOut) && QFileInfo::exists(rightOut));

  // Cross the 1-second timestamp boundary so an unnecessary rewrite would be visible.
  while (QDateTime::currentSecsSinceEpoch() <= std::max(leftMtime.toSecsSinceEpoch(), rightMtime.toSecsSinceEpoch())) {
    QThread::msleep(50);
  }

  // Warm re-run: both outputs stay untouched.
  const auto warmRun = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->outputFilterIdx());
  BOOST_CHECK(warmRun.failures.empty());
  BOOST_CHECK(warmRun.output);
  BOOST_CHECK(QFileInfo(leftOut).lastModified() == leftMtime);
  BOOST_CHECK(QFileInfo(rightOut).lastModified() == rightMtime);

  // Partial dirty spread: delete only RIGHT_PAGE output; LEFT_PAGE must remain untouched.
  BOOST_REQUIRE(QFile::remove(rightOut));
  const auto partialRun
      = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->outputFilterIdx());
  BOOST_CHECK(partialRun.failures.empty());
  BOOST_CHECK(partialRun.output);
  BOOST_CHECK(QFileInfo(leftOut).lastModified() == leftMtime);
  BOOST_CHECK(QFileInfo::exists(rightOut));

  // Corrupt source file: header check rejects cache hit and reports LOAD_FAILED.
  BOOST_REQUIRE(Tests::writeFile(imgPath, "corrupt"));
  const auto brokenRun = session.stages->processAll(nullptr, session.outFileNameGen, session.stages->outputFilterIdx());
  BOOST_REQUIRE_EQUAL(brokenRun.failures.size(), 1u);
  BOOST_CHECK(brokenRun.failures[0].kind == StageSequence::PageFailure::LOAD_FAILED);
}

BOOST_AUTO_TEST_CASE(test_margins_oom_attributes_actual_failing_page_when_earlier_page_missing) {
  auto makePage = [](const char* name) {
    const ImageId id(QString::fromLatin1(name), 0);
    return PageInfo(PageId(id, PageId::SINGLE_PAGE), ImageMetadata(QSize(100, 100), Dpi(300, 300)), 1, false, false);
  };
  const PageInfo page0 = makePage("page0.png");
  const PageInfo page1 = makePage("page1.png");
  const PageInfo page2 = makePage("page2.png");
  const std::vector<PageInfo> pages{page0, page1, page2};

  // Case 1: OOM on page2 while page0 never produced an outcome.
  {
    std::map<PageId, WorkerThreadPool::Outcome> outcomes;
    outcomes[page2.id()] = WorkerThreadPool::Outcome{nullptr, nullptr, true};

    std::set<ImageId> failedImages;
    StageSequence::ProcessAllResult result;
    const bool ok = stage_sequence_detail::replayMarginsOutcomes(pages, StageSequence::pageLayoutFilterIdx(), outcomes,
                                                                 nullptr, page2.id(), failedImages, result, {});
    BOOST_CHECK(!ok);
    BOOST_CHECK(!result.cancelled);
    BOOST_REQUIRE_EQUAL(result.failures.size(), 1u);
    BOOST_CHECK(result.failures[0].page == page2.id());
    BOOST_CHECK(result.failures[0].kind == StageSequence::PageFailure::PROCESSING_FAILED);
  }

  // Case 2: Split-failed page0 skipped, page1 succeeded, page2 missing while page3 hit OOM.
  {
    const PageInfo page3 = makePage("page3.png");
    const std::vector<PageInfo> fourPages{page0, page1, page2, page3};
    std::map<PageId, WorkerThreadPool::Outcome> outcomes;
    outcomes[page1.id()] = WorkerThreadPool::Outcome{nullptr, nullptr, false};
    outcomes[page3.id()] = WorkerThreadPool::Outcome{nullptr, nullptr, true};

    std::set<ImageId> failedImages{page0.imageId()};
    StageSequence::ProcessAllResult result;
    std::vector<StageSequence::PageProgress::Status> statuses;
    const bool ok = stage_sequence_detail::replayMarginsOutcomes(fourPages, StageSequence::pageLayoutFilterIdx(),
                                                                 outcomes, nullptr, page3.id(), failedImages, result,
                                                                 [&](const StageSequence::PageProgress& p) {
                                                                   statuses.push_back(p.status);
                                                                   return true;
                                                                 });
    BOOST_CHECK(!ok);
    BOOST_REQUIRE_EQUAL(statuses.size(), 2u);
    BOOST_CHECK(statuses[0] == StageSequence::PageProgress::SKIPPED);
    BOOST_CHECK(statuses[1] == StageSequence::PageProgress::OK);
    BOOST_REQUIRE_EQUAL(result.failures.size(), 1u);
    BOOST_CHECK(result.failures[0].page == page3.id());
  }

  // Case 3: OOM present in marginsOutcomes stops at first OOM without duplicating it.
  {
    std::map<PageId, WorkerThreadPool::Outcome> outcomes;
    outcomes[page0.id()] = WorkerThreadPool::Outcome{nullptr, nullptr, false};
    outcomes[page1.id()] = WorkerThreadPool::Outcome{nullptr, nullptr, true};

    std::set<ImageId> failedImages;
    StageSequence::ProcessAllResult result;
    const bool ok = stage_sequence_detail::replayMarginsOutcomes(pages, StageSequence::pageLayoutFilterIdx(), outcomes,
                                                                 nullptr, page2.id(), failedImages, result, {});
    BOOST_CHECK(!ok);
    BOOST_REQUIRE_EQUAL(result.failures.size(), 1u);
    BOOST_CHECK(result.failures[0].page == page1.id());
  }

  // Case 4: Exception takes precedence over OOM on missing outcome.
  {
    std::map<PageId, WorkerThreadPool::Outcome> outcomes;
    const std::exception_ptr expectedException = std::make_exception_ptr(std::runtime_error("margins boom"));
    std::set<ImageId> failedImages;
    StageSequence::ProcessAllResult result;
    BOOST_CHECK_THROW(
        stage_sequence_detail::replayMarginsOutcomes(pages, StageSequence::pageLayoutFilterIdx(), outcomes,
                                                     expectedException, page2.id(), failedImages, result, {}),
        std::runtime_error);
    BOOST_CHECK(result.failures.empty());
  }

  // Case 5: Cancellation in progress callback stops cleanly without blaming OOM.
  {
    std::map<PageId, WorkerThreadPool::Outcome> outcomes;
    outcomes[page0.id()] = WorkerThreadPool::Outcome{nullptr, nullptr, false};
    std::set<ImageId> failedImages;
    StageSequence::ProcessAllResult result;
    const bool ok = stage_sequence_detail::replayMarginsOutcomes(
        pages, StageSequence::pageLayoutFilterIdx(), outcomes, nullptr, page2.id(), failedImages, result,
        [](const StageSequence::PageProgress&) { return false; });
    BOOST_CHECK(!ok);
    BOOST_CHECK(result.cancelled);
    BOOST_CHECK(result.failures.empty());
  }
}

BOOST_AUTO_TEST_SUITE_END()
