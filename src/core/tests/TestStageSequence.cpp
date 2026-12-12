// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <DefaultParams.h>
#include <ImageFileInfo.h>
#include <ProjectPages.h>
#include <ProjectSession.h>
#include <StageSequence.h>

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <map>
#include <tuple>
#include <vector>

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
  const DefaultParams startValues;
  return ProjectSession::createNew(ProjectPages::createNew(files, startValues.getPageSplitParams().getPageOrder()),
                                   outDir, QString(), startValues);
}

/** The output files of \p session by name, with their content. */
std::map<QString, QByteArray> outputFiles(const ProjectSession& session) {
  std::map<QString, QByteArray> files;
  const QDir outDir(session.outFileNameGen.outDir());
  for (const QString& name : outDir.entryList({QStringLiteral("*.tif")}, QDir::Files)) {
    QFile file(outDir.filePath(name));
    BOOST_REQUIRE(file.open(QIODevice::ReadOnly));
    files[name] = file.readAll();
  }
  return files;
}
}  // namespace

BOOST_AUTO_TEST_CASE(filter_order_views_and_identity) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const auto session = createProject(dir, 1);
  const StageSequence& stages = *session.stages;
  const std::vector<StageSequence::FilterPtr> expected{
      stages.fixOrientationFilter(), stages.pageSplitFilter(), stages.deskewFilter(),
      stages.selectContentFilter(), stages.pageLayoutFilter(), stages.outputFilter()};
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
  const DefaultParams startValues;
  const ProjectSession session = ProjectSession::createNew(
      ProjectPages::createNew(files, startValues.getPageSplitParams().getPageOrder()), outDir, QString(), startValues);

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
  DefaultParams startValues;
  // Two pages per image, so the Split pass cuts book.png without depending on the detection.
  startValues.setPageSplitParams(page_split::PageSplitParams(page_split::TWO_PAGES));
  const ProjectSession session = ProjectSession::createNew(
      ProjectPages::createNew(files, startValues.getPageSplitParams().getPageOrder()), outDir, QString(), startValues);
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

BOOST_AUTO_TEST_SUITE_END()
