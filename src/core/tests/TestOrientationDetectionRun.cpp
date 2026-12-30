// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <filters/fix_orientation/OrientationDetection.h>
#include <filters/fix_orientation/Settings.h>

#include <BackgroundTask.h>
#include <ImageFileInfo.h>
#include <ImageMetadata.h>
#include <NullTaskStatus.h>
#include <PageId.h>
#include <PageInfo.h>
#include <PageSequence.h>
#include <PageView.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectSession.h>
#include <StageSequence.h>

#include <QDir>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <boost/test/unit_test.hpp>
#include <set>
#include <vector>

#include "TestHelpers.h"

namespace {
ProjectSession createProject(const QTemporaryDir& dir,
                             const int numPages,
                             const int rotation = 0,
                             const int dpi = 300) {
  std::vector<ImageFileInfo> files;
  for (int i = 0; i < numPages; ++i) {
    files.push_back(Tests::saveTextPage(dir.filePath(QStringLiteral("page%1.png").arg(i)), rotation, dpi));
  }
  const QString outDir = dir.filePath(QStringLiteral("out"));
  QDir().mkpath(outDir);
  const ProjectProfile startValues;
  return ProjectSession::fromFiles(files, outDir, QString(), startValues);
}

std::vector<PageInfo> pageList(const ProjectSession& session) {
  std::vector<PageInfo> pages;
  for (const PageInfo& page : session.pages->toPageSequence(IMAGE_VIEW)) {
    pages.push_back(page);
  }
  return pages;
}

ImageFileInfo blankPage(const QString& path, const int width, const int height, const int dpi) {
  QImage page(width, height, QImage::Format_RGB32);
  page.fill(Qt::white);
  if (dpi > 0) {
    const Dpm dpm(Dpi(dpi, dpi));
    page.setDotsPerMeterX(dpm.horizontal());
    page.setDotsPerMeterY(dpm.vertical());
  }
  if (!page.save(path)) {
    return ImageFileInfo(QFileInfo(path), {});
  }
  return ImageFileInfo(QFileInfo(path), {ImageMetadata(page.size(), Dpi(dpi, dpi))});
}
}  // namespace

BOOST_AUTO_TEST_SUITE(OrientationDetectionRunSuite)

BOOST_AUTO_TEST_CASE(only_selection_set) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  ProjectSession session = createProject(dir, 3, 90);
  const std::vector<PageInfo> pages = pageList(session);
  const auto settings = session.stages->fixOrientationFilter()->settings();

  std::set<PageId> selection;
  selection.insert(pages[0].id());
  selection.insert(pages[2].id());

  const NullTaskStatus status;
  const auto result = fix_orientation::OrientationDetection::run(settings, pages, selection, false, status);
  BOOST_CHECK_EQUAL(result.detected, 2);
  BOOST_CHECK_EQUAL(result.changed, 2);
  // selected pages got the detected correction
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[0].imageId()).toDegrees(), 270);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[2].imageId()).toDegrees(), 270);
  // unselected page keeps 0
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[1].imageId()).toDegrees(), 0);
}

BOOST_AUTO_TEST_CASE(book_rule_unselected_participate_not_set) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  // 5 rotated (90) pages + one blank page of the same format, all 2100x800.
  std::vector<ImageFileInfo> files;
  for (int i = 0; i < 5; ++i) {
    files.push_back(Tests::saveTextPage(dir.filePath(QStringLiteral("page%1.png").arg(i)), 90, 300));
  }
  // blank page with the same dimensions as the rotated text page
  QImage sample = Tests::makeTextPage(90, 300);
  files.push_back(blankPage(dir.filePath(QStringLiteral("blank.png")), sample.width(), sample.height(), 300));

  const QString outDir = dir.filePath(QStringLiteral("out"));
  QDir().mkpath(outDir);
  const ProjectProfile startValues;
  ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);

  const std::vector<PageInfo> pages = pageList(session);
  const auto settings = session.stages->fixOrientationFilter()->settings();

  // a non-selected page keeps a pre-set rotation
  settings->applyRotation(pages[0].imageId(), OrthogonalRotation(90));
  const int preset = settings->getRotationFor(pages[0].imageId()).toDegrees();

  std::set<PageId> selection;
  selection.insert(pages.back().id());  // only the blank page may be set

  const NullTaskStatus status;
  const auto result = fix_orientation::OrientationDetection::run(settings, pages, selection, true, status);

  BOOST_CHECK_EQUAL(static_cast<int>(result.results.size()), 6);
  // blank page got the book rotation
  const auto blankResult = result.results.back().second;
  BOOST_CHECK(blankResult.status == fix_orientation::OrientationDetection::PageResult::BOOK_RULE);
  BOOST_CHECK_EQUAL(blankResult.angle, 270);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages.back().imageId()).toDegrees(), 270);
  // non-selected pages keep their stored rotation
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[0].imageId()).toDegrees(), preset);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[1].imageId()).toDegrees(), 0);
}

BOOST_AUTO_TEST_CASE(undecided_keeps_rotation) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  // a single blank page
  std::vector<ImageFileInfo> files;
  files.push_back(blankPage(dir.filePath(QStringLiteral("blank.png")), 800, 1000, 300));

  const QString outDir = dir.filePath(QStringLiteral("out"));
  QDir().mkpath(outDir);
  const ProjectProfile startValues;
  ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);

  const std::vector<PageInfo> pages = pageList(session);
  const auto settings = session.stages->fixOrientationFilter()->settings();
  settings->applyRotation(pages[0].imageId(), OrthogonalRotation(90));
  const int before = settings->getRotationFor(pages[0].imageId()).toDegrees();

  std::set<PageId> selection;
  selection.insert(pages[0].id());

  const NullTaskStatus status;
  const auto result = fix_orientation::OrientationDetection::run(settings, pages, selection, false, status);
  BOOST_CHECK_EQUAL(result.undecided, 1);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[0].imageId()).toDegrees(), before);
}

BOOST_AUTO_TEST_CASE(unreadable_does_not_abort) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  ProjectSession session = createProject(dir, 2, 90);
  const std::vector<PageInfo> pages = pageList(session);
  const auto settings = session.stages->fixOrientationFilter()->settings();

  // corrupt the second file
  QFile f(dir.filePath(QStringLiteral("page1.png")));
  BOOST_REQUIRE(f.open(QIODevice::WriteOnly));
  f.write("not an image");
  f.close();

  std::set<PageId> selection;
  for (const auto& p : pages) {
    selection.insert(p.id());
  }

  const NullTaskStatus status;
  const auto result = fix_orientation::OrientationDetection::run(settings, pages, selection, false, status);
  BOOST_CHECK(!result.cancelled);
  BOOST_CHECK_EQUAL(result.failed, 1);
  BOOST_CHECK_EQUAL(result.detected, 1);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[0].imageId()).toDegrees(), 270);
}

BOOST_AUTO_TEST_CASE(cancel_sets_nothing) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  ProjectSession session = createProject(dir, 3, 90);
  const std::vector<PageInfo> pages = pageList(session);
  const auto settings = session.stages->fixOrientationFilter()->settings();
  std::vector<int> before;
  for (const auto& p : pages) {
    before.push_back(settings->getRotationFor(p.imageId()).toDegrees());
  }

  std::set<PageId> selection;
  for (const auto& p : pages) {
    selection.insert(p.id());
  }

  // The first image is detected before the cancel, so a run that set what it had would show it.
  const NullTaskStatus status;
  const auto result = fix_orientation::OrientationDetection::run(settings, pages, selection, false, status,
                                                                 [](const int done) { return done < 1; });
  BOOST_CHECK(result.cancelled);
  for (size_t i = 0; i < pages.size(); ++i) {
    BOOST_CHECK_EQUAL(settings->getRotationFor(pages[i].imageId()).toDegrees(), before[i]);
  }
}

// A page selected in the page view (one half of a split scan) selects its whole image.
BOOST_AUTO_TEST_CASE(selected_page_half_sets_its_image) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  ProjectSession session = createProject(dir, 2, 90);
  const std::vector<PageInfo> pages = pageList(session);
  const auto settings = session.stages->fixOrientationFilter()->settings();

  std::set<PageId> selection;
  selection.insert(PageId(pages[0].imageId(), PageId::LEFT_PAGE));

  const NullTaskStatus status;
  const auto result = fix_orientation::OrientationDetection::run(settings, pages, selection, false, status);
  BOOST_CHECK_EQUAL(result.detected, 1);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[0].imageId()).toDegrees(), 270);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[1].imageId()).toDegrees(), 0);
}

BOOST_AUTO_TEST_CASE(cancelled_task_status_aborts_run) {
  struct CancelledStatus : public TaskStatus {
    void cancel() override {}
    bool isCancelled() const override { return true; }
    void throwIfCancelled() const override { throw BackgroundTask::CancelledException(); }
  };

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  ProjectSession session = createProject(dir, 2, 90);
  const std::vector<PageInfo> pages = pageList(session);
  const auto settings = session.stages->fixOrientationFilter()->settings();
  std::set<PageId> selection;
  for (const auto& p : pages) {
    selection.insert(p.id());
  }

  const CancelledStatus cancelled;
  BOOST_CHECK_THROW(fix_orientation::OrientationDetection::run(settings, pages, selection, false, cancelled),
                    BackgroundTask::CancelledException);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[0].imageId()).toDegrees(), 0);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[1].imageId()).toDegrees(), 0);

  const NullTaskStatus status;
  const auto result = fix_orientation::OrientationDetection::run(settings, pages, selection, false, status,
                                                                 [](int done) { return done == 0; });
  BOOST_CHECK(result.cancelled);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[0].imageId()).toDegrees(), 0);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[1].imageId()).toDegrees(), 0);
}

BOOST_AUTO_TEST_CASE(mixed_results_counters_callbacks_and_existing_rotations) {
  using fix_orientation::OrientationDetection;

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QImage sample = Tests::makeTextPage(90, 300);
  std::vector<ImageFileInfo> files;
  files.push_back(Tests::saveTextPage(dir.filePath(QStringLiteral("page0.png")), 90, 300));
  files.push_back(Tests::saveTextPage(dir.filePath(QStringLiteral("page1.png")), 90, 300));
  files.push_back(Tests::saveTextPage(dir.filePath(QStringLiteral("page2.png")), 180, 300));
  files.push_back(blankPage(dir.filePath(QStringLiteral("page3.png")), sample.width(), sample.height(), 300));
  files.push_back(Tests::saveTextPage(dir.filePath(QStringLiteral("page4.png")), 90, 300));

  QFile corrupt(dir.filePath(QStringLiteral("page4.png")));
  BOOST_REQUIRE(corrupt.open(QIODevice::WriteOnly));
  corrupt.write("not an image");
  corrupt.close();

  const QString outDir = dir.filePath(QStringLiteral("out"));
  QDir().mkpath(outDir);
  const ProjectProfile startValues;
  ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);

  const std::vector<PageInfo> pages = pageList(session);
  BOOST_REQUIRE_EQUAL(pages.size(), 5u);
  const auto settings = session.stages->fixOrientationFilter()->settings();

  settings->applyRotation(pages[0].imageId(), OrthogonalRotation(270));
  settings->applyRotation(pages[1].imageId(), OrthogonalRotation(90));
  settings->applyRotation(pages[2].imageId(), OrthogonalRotation(0));
  settings->applyRotation(pages[3].imageId(), OrthogonalRotation(90));
  settings->applyRotation(pages[4].imageId(), OrthogonalRotation(180));

  const std::set<PageId> selection{pages[0].id(), pages[2].id(), pages[3].id(), pages[4].id()};

  std::vector<int> progressCalls;
  std::vector<std::pair<PageId, OrientationDetection::PageResult>> callbackCalls;
  const NullTaskStatus status;
  const auto result = OrientationDetection::run(
      settings, pages, selection, /*bookRule=*/false, status,
      [&](const int done) {
        progressCalls.push_back(done);
        return true;
      },
      [&](const PageInfo& page, const OrientationDetection::PageResult& pr) {
        if (page.id() == pages[2].id()) {
          // Callback must run before applyRotation updates the page.
          BOOST_CHECK_EQUAL(settings->getRotationFor(pages[2].imageId()).toDegrees(), 0);
        }
        callbackCalls.emplace_back(page.id(), pr);
      });

  BOOST_CHECK(!result.cancelled);
  BOOST_CHECK_EQUAL(result.detected, 2);
  BOOST_CHECK_EQUAL(result.bookRule, 0);
  BOOST_CHECK_EQUAL(result.undecided, 1);
  BOOST_CHECK_EQUAL(result.failed, 1);
  BOOST_CHECK_EQUAL(result.changed, 1);

  const std::vector<int> expectedProgress{0, 1, 2, 3, 4, 5};
  BOOST_CHECK(progressCalls == expectedProgress);

  const std::vector<std::pair<PageId, OrientationDetection::PageResult>> expected{
      {pages[0].id(), {OrientationDetection::PageResult::DETECTED, 270}},
      {pages[2].id(), {OrientationDetection::PageResult::DETECTED, 180}},
      {pages[3].id(), {OrientationDetection::PageResult::UNDECIDED, 0}},
      {pages[4].id(), {OrientationDetection::PageResult::FAILED, 0}},
  };
  BOOST_REQUIRE_EQUAL(result.results.size(), expected.size());
  BOOST_REQUIRE_EQUAL(callbackCalls.size(), expected.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    BOOST_CHECK(result.results[i].first == expected[i].first);
    BOOST_CHECK(result.results[i].second.status == expected[i].second.status);
    BOOST_CHECK_EQUAL(result.results[i].second.angle, expected[i].second.angle);
    BOOST_CHECK(callbackCalls[i].first == expected[i].first);
    BOOST_CHECK(callbackCalls[i].second.status == expected[i].second.status);
    BOOST_CHECK_EQUAL(callbackCalls[i].second.angle, expected[i].second.angle);
  }

  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[0].imageId()).toDegrees(), 270);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[1].imageId()).toDegrees(), 90);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[2].imageId()).toDegrees(), 180);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[3].imageId()).toDegrees(), 90);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[4].imageId()).toDegrees(), 180);
}

BOOST_AUTO_TEST_CASE(book_rule_with_unreadable_unselected_and_mixed_sizes) {
  using fix_orientation::OrientationDetection;

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QImage sample = Tests::makeTextPage(90, 300);
  std::vector<ImageFileInfo> files;
  for (int i = 0; i < 6; ++i) {
    files.push_back(Tests::saveTextPage(dir.filePath(QStringLiteral("page%1.png").arg(i)), 90, 300));
  }
  files.push_back(blankPage(dir.filePath(QStringLiteral("page6.png")), sample.width(), sample.height(), 300));
  files.push_back(blankPage(dir.filePath(QStringLiteral("page7.png")), sample.width() / 2, sample.height() / 2, 300));

  // Corrupt page 5 after metadata capture so it still carries the book format size.
  QFile corrupt(dir.filePath(QStringLiteral("page5.png")));
  BOOST_REQUIRE(corrupt.open(QIODevice::WriteOnly));
  corrupt.write("not an image");
  corrupt.close();

  const QString outDir = dir.filePath(QStringLiteral("out"));
  QDir().mkpath(outDir);
  const ProjectProfile startValues;
  ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);

  const std::vector<PageInfo> pages = pageList(session);
  BOOST_REQUIRE_EQUAL(pages.size(), 8u);
  const auto settings = session.stages->fixOrientationFilter()->settings();

  settings->applyRotation(pages[0].imageId(), OrthogonalRotation(270));
  settings->applyRotation(pages[1].imageId(), OrthogonalRotation(90));
  settings->applyRotation(pages[2].imageId(), OrthogonalRotation(0));
  settings->applyRotation(pages[3].imageId(), OrthogonalRotation(90));
  settings->applyRotation(pages[4].imageId(), OrthogonalRotation(90));
  settings->applyRotation(pages[5].imageId(), OrthogonalRotation(180));
  settings->applyRotation(pages[6].imageId(), OrthogonalRotation(0));
  settings->applyRotation(pages[7].imageId(), OrthogonalRotation(90));

  const std::set<PageId> selection{
      pages[0].id(), pages[2].id(), pages[5].id(), PageId(pages[6].imageId(), PageId::RIGHT_PAGE), pages[7].id(),
  };

  std::vector<int> progressCalls;
  std::vector<std::pair<PageId, OrientationDetection::PageResult>> callbackCalls;
  const NullTaskStatus status;
  const auto result = OrientationDetection::run(
      settings, pages, selection, /*bookRule=*/true, status,
      [&](const int done) {
        progressCalls.push_back(done);
        return true;
      },
      [&](const PageInfo& page, const OrientationDetection::PageResult& pr) {
        callbackCalls.emplace_back(page.id(), pr);
      });

  BOOST_CHECK(!result.cancelled);
  BOOST_CHECK_EQUAL(result.detected, 5);
  BOOST_CHECK_EQUAL(result.bookRule, 1);
  BOOST_CHECK_EQUAL(result.undecided, 1);
  BOOST_CHECK_EQUAL(result.failed, 1);
  BOOST_CHECK_EQUAL(result.changed, 2);

  const std::vector<int> expectedProgress{0, 1, 2, 3, 4, 5, 6, 7, 8};
  BOOST_CHECK(progressCalls == expectedProgress);

  const std::vector<OrientationDetection::PageResult> expected{
      {OrientationDetection::PageResult::DETECTED, 270},  {OrientationDetection::PageResult::DETECTED, 270},
      {OrientationDetection::PageResult::DETECTED, 270},  {OrientationDetection::PageResult::DETECTED, 270},
      {OrientationDetection::PageResult::DETECTED, 270},  {OrientationDetection::PageResult::FAILED, 0},
      {OrientationDetection::PageResult::BOOK_RULE, 270}, {OrientationDetection::PageResult::UNDECIDED, 0},
  };
  BOOST_REQUIRE_EQUAL(result.results.size(), expected.size());
  BOOST_REQUIRE_EQUAL(callbackCalls.size(), expected.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    BOOST_CHECK(result.results[i].first == pages[i].id());
    BOOST_CHECK(result.results[i].second.status == expected[i].status);
    BOOST_CHECK_EQUAL(result.results[i].second.angle, expected[i].angle);
    BOOST_CHECK(callbackCalls[i].first == pages[i].id());
    BOOST_CHECK(callbackCalls[i].second.status == expected[i].status);
    BOOST_CHECK_EQUAL(callbackCalls[i].second.angle, expected[i].angle);
  }

  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[0].imageId()).toDegrees(), 270);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[1].imageId()).toDegrees(), 90);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[2].imageId()).toDegrees(), 270);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[3].imageId()).toDegrees(), 90);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[4].imageId()).toDegrees(), 90);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[5].imageId()).toDegrees(), 180);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[6].imageId()).toDegrees(), 270);
  BOOST_CHECK_EQUAL(settings->getRotationFor(pages[7].imageId()).toDegrees(), 90);
}

BOOST_AUTO_TEST_CASE(cancel_at_different_points_leaves_settings_and_callbacks_untouched) {
  using fix_orientation::OrientationDetection;

  struct CountingCancelStatus : public TaskStatus {
    explicit CountingCancelStatus(const int cancelAt) : cancelAtCall(cancelAt) {}
    void cancel() override { cancelled = true; }
    bool isCancelled() const override { return cancelled; }
    void throwIfCancelled() const override {
      ++calls;
      if (calls == cancelAtCall) {
        cancelled = true;
        throw BackgroundTask::CancelledException();
      }
    }
    int cancelAtCall = 0;
    mutable int calls = 0;
    mutable bool cancelled = false;
  };

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  ProjectSession session = createProject(dir, 3, 90);
  const std::vector<PageInfo> pages = pageList(session);
  const auto settings = session.stages->fixOrientationFilter()->settings();

  const std::vector<int> initialRotations{90, 180, 90};
  std::set<PageId> selection;
  for (size_t i = 0; i < pages.size(); ++i) {
    settings->applyRotation(pages[i].imageId(), OrthogonalRotation(initialRotations[i]));
    selection.insert(pages[i].id());
  }

  // Subcase A: cancel at the final progress(total) call after all images were detected.
  for (const bool bookRule : {false, true}) {
    std::vector<int> progressCalls;
    int callbackCount = 0;
    const NullTaskStatus status;
    const auto result = OrientationDetection::run(
        settings, pages, selection, bookRule, status,
        [&](const int done) {
          progressCalls.push_back(done);
          return done < 3;
        },
        [&](const PageInfo&, const OrientationDetection::PageResult&) { ++callbackCount; });

    BOOST_CHECK(result.cancelled);
    BOOST_CHECK_EQUAL(result.detected, 0);
    BOOST_CHECK_EQUAL(result.bookRule, 0);
    BOOST_CHECK_EQUAL(result.undecided, 0);
    BOOST_CHECK_EQUAL(result.failed, 0);
    BOOST_CHECK_EQUAL(result.changed, 0);
    BOOST_CHECK(result.results.empty());
    BOOST_CHECK_EQUAL(callbackCount, 0);
    const std::vector<int> expectedProgress{0, 1, 2, 3};
    BOOST_CHECK(progressCalls == expectedProgress);
    for (size_t i = 0; i < pages.size(); ++i) {
      BOOST_CHECK_EQUAL(settings->getRotationFor(pages[i].imageId()).toDegrees(), initialRotations[i]);
    }
  }

  // Subcase B: cancel via TaskStatus::throwIfCancelled() mid-run (call 2) and before final progress (call 4).
  for (const int cancelAtCall : {2, 4}) {
    int callbackCount = 0;
    const CountingCancelStatus status(cancelAtCall);
    BOOST_CHECK_THROW(OrientationDetection::run(
                          settings, pages, selection, /*bookRule=*/false, status, [](int) { return true; },
                          [&](const PageInfo&, const OrientationDetection::PageResult&) { ++callbackCount; }),
                      BackgroundTask::CancelledException);
    BOOST_CHECK_EQUAL(callbackCount, 0);
    for (size_t i = 0; i < pages.size(); ++i) {
      BOOST_CHECK_EQUAL(settings->getRotationFor(pages[i].imageId()).toDegrees(), initialRotations[i]);
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()