// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <DefaultParams.h>
#include <Dpi.h>
#include <ImageFileInfo.h>
#include <NullTaskStatus.h>
#include <PageInfo.h>
#include <PageSequence.h>
#include <PageView.h>
#include <ProjectPages.h>
#include <ProjectSession.h>
#include <StageSequence.h>
#include <filters/output/ColorModeDetection.h>
#include <filters/output/Filter.h>
#include <filters/output/Settings.h>

#include <QDir>
#include <QTemporaryDir>
#include <boost/test/unit_test.hpp>
#include <vector>

#include "TestHelpers.h"

namespace {
ProjectSession createProject(const QTemporaryDir& dir, const int numPages) {
  std::vector<ImageFileInfo> files;
  for (int i = 0; i < numPages; ++i) {
    files.push_back(Tests::saveTextPageScan(dir.filePath(QStringLiteral("page%1.png").arg(i)), 300));
  }
  const QString outDir = dir.filePath(QStringLiteral("out"));
  QDir().mkpath(outDir);
  const DefaultParams startValues;
  return ProjectSession::createNew(ProjectPages::createNew(files, startValues.pageSplit.pageOrder),
                                   outDir, QString(), startValues);
}
}  // namespace

BOOST_AUTO_TEST_SUITE(ColorModeDetectionProgressSuite)

BOOST_AUTO_TEST_CASE(callback_called_per_page) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 3);

  session.stages->processAll(nullptr, session.outFileNameGen, session.stages->pageLayoutFilterIdx());

  std::vector<PageInfo> pages;
  for (const PageInfo& page : session.pages->toPageSequence(PAGE_VIEW)) {
    pages.push_back(page);
  }
  const NullTaskStatus status;

  // After the Margins pass all pages have their geometry, so each one is detected; the callback
  // names the pages in their order, with the mode that Result::detected has for them.
  std::vector<std::pair<PageId, output::ColorMode>> reported;
  const output::ColorModeDetection::Result result = output::ColorModeDetection::run(
      session.stages->outputFilter(), pages,
      [&](const PageInfo& page) { return session.stages->cachedOutputGeometry(page); }, ColorModeDetector::Options(),
      status, {},
      [&](const PageInfo& page, const output::ColorModeDetection::PageResult& pageResult) {
        BOOST_CHECK(pageResult.status == output::ColorModeDetection::PageResult::DETECTED);
        reported.emplace_back(page.id(), pageResult.mode);
      });
  BOOST_CHECK_EQUAL(result.skipped, 0);
  BOOST_CHECK_EQUAL(result.failed, 0);
  BOOST_REQUIRE_EQUAL(reported.size(), pages.size());
  BOOST_REQUIRE_EQUAL(result.detected.size(), pages.size());
  for (size_t i = 0; i < pages.size(); ++i) {
    BOOST_CHECK(reported[i].first == pages[i].id());
    BOOST_CHECK(reported[i].first == result.detected[i].first);
    BOOST_CHECK(reported[i].second == result.detected[i].second);
  }
}

// A page without the geometry of the steps before is skipped, and the callback says so.
BOOST_AUTO_TEST_CASE(callback_tells_a_skipped_page) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 2);
  // Nothing processed: no page has its geometry yet.
  std::vector<PageInfo> pages;
  for (const PageInfo& page : session.pages->toPageSequence(PAGE_VIEW)) {
    pages.push_back(page);
  }
  const NullTaskStatus status;

  std::vector<PageId> skipped;
  const output::ColorModeDetection::Result result = output::ColorModeDetection::run(
      session.stages->outputFilter(), pages,
      [&](const PageInfo& page) { return session.stages->cachedOutputGeometry(page); }, ColorModeDetector::Options(),
      status, {},
      [&](const PageInfo& page, const output::ColorModeDetection::PageResult& pageResult) {
        if (pageResult.status == output::ColorModeDetection::PageResult::SKIPPED) {
          skipped.push_back(page.id());
        }
      });
  BOOST_CHECK_EQUAL(result.skipped, 2);
  BOOST_REQUIRE_EQUAL(skipped.size(), 2u);
  BOOST_CHECK(skipped[0] == pages[0].id());
  BOOST_CHECK(skipped[1] == pages[1].id());
}

BOOST_AUTO_TEST_CASE(failed_and_cancelled_pages_update_counters) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 3);
  session.stages->processAll(nullptr, session.outFileNameGen, session.stages->pageLayoutFilterIdx());

  std::vector<PageInfo> pages;
  for (const PageInfo& page : session.pages->toPageSequence(PAGE_VIEW)) {
    pages.push_back(page);
  }
  const NullTaskStatus status;

  // Corrupt the first image so detectColorMode fails on it -> PageResult::FAILED.
  {
    QFile broken(pages[0].imageId().filePath());
    BOOST_REQUIRE(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
    broken.write("broken");
  }
  std::vector<output::ColorModeDetection::PageResult::Status> statuses;
  const output::ColorModeDetection::Result failedRes = output::ColorModeDetection::run(
      session.stages->outputFilter(), pages,
      [&](const PageInfo& page) { return session.stages->cachedOutputGeometry(page); }, ColorModeDetector::Options(),
      status, {},
      [&](const PageInfo&, const output::ColorModeDetection::PageResult& pr) { statuses.push_back(pr.status); });
  BOOST_CHECK(!failedRes.cancelled);
  BOOST_CHECK_EQUAL(failedRes.failed, 1);
  BOOST_REQUIRE_EQUAL(statuses.size(), pages.size());
  BOOST_CHECK(statuses[0] == output::ColorModeDetection::PageResult::FAILED);

  // Cancel immediately after the first page -> cancelled flag set and remaining pages skipped.
  int progressCalls = 0;
  const output::ColorModeDetection::Result cancelRes = output::ColorModeDetection::run(
      session.stages->outputFilter(), pages,
      [&](const PageInfo& page) { return session.stages->cachedOutputGeometry(page); }, ColorModeDetector::Options(),
      status,
      [&](const int done) {
        ++progressCalls;
        return done < 1;
      });
  BOOST_CHECK(cancelRes.cancelled);
  BOOST_CHECK_EQUAL(progressCalls, 2);
  BOOST_CHECK_EQUAL(cancelRes.detected.size() + cancelRes.failed, size_t(1));
}

BOOST_AUTO_TEST_CASE(detection_is_dpi_independent_and_works_without_output_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const ProjectSession session = createProject(dir, 1);
  session.stages->processAll(nullptr, session.outFileNameGen, session.stages->pageLayoutFilterIdx());

  const PageSequence seq = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(seq.numPages(), 1);
  const std::vector<PageInfo> pages{seq.pageAt(0)};
  const NullTaskStatus status;

  session.stages->outputFilter()->settings()->setDpi(pages[0].id(), Dpi(600, 600));
  const auto res600 = output::ColorModeDetection::run(
      session.stages->outputFilter(), pages,
      [&](const PageInfo& page) { return session.stages->cachedOutputGeometry(page); }, ColorModeDetector::Options(),
      status);
  BOOST_CHECK_EQUAL(res600.skipped, 0);
  BOOST_CHECK_EQUAL(res600.failed, 0);
  BOOST_REQUIRE_EQUAL(res600.detected.size(), 1u);

  session.stages->outputFilter()->settings()->setDpi(pages[0].id(), Dpi(300, 300));
  const auto res300 = output::ColorModeDetection::run(
      session.stages->outputFilter(), pages,
      [&](const PageInfo& page) { return session.stages->cachedOutputGeometry(page); }, ColorModeDetector::Options(),
      status);
  BOOST_CHECK_EQUAL(res300.skipped, 0);
  BOOST_REQUIRE_EQUAL(res300.detected.size(), 1u);
  BOOST_CHECK(res600.detected[0].second == res300.detected[0].second);
}

BOOST_AUTO_TEST_CASE(summary_formats_counts_and_optional_notices) {
  output::ColorModeDetection::Result clean;
  clean.blackAndWhite = 2;
  clean.colorGrayscale = 1;
  clean.mixed = 3;
  BOOST_CHECK(output::ColorModeDetection::summary(clean)
              == QLatin1String("Color mode detected for 6 page(s): 2 black and white, 1 color / grayscale, 3 mixed."));

  output::ColorModeDetection::Result partial = clean;
  partial.skipped = 2;
  partial.failed = 1;
  partial.cancelled = true;
  const QString fullText = output::ColorModeDetection::summary(partial);
  BOOST_CHECK(fullText.contains(
      QLatin1String("Color mode detected for 6 page(s): 2 black and white, 1 color / grayscale, 3 mixed.\n\n")));
  BOOST_CHECK(fullText.contains(
      QLatin1String("2 page(s) skipped because the steps before Output have not been done yet.\n\n")));
  BOOST_CHECK(fullText.contains(QLatin1String("1 page(s) could not be loaded.\n\n")));
  BOOST_CHECK(fullText.endsWith(QLatin1String("The detection was canceled.")));
}

BOOST_AUTO_TEST_SUITE_END()
