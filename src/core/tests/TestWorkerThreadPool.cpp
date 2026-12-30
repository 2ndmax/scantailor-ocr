// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <WorkerThreadPool.h>

#include <QSemaphore>
#include <boost/test/unit_test.hpp>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#include "ScopedMaxThreads.h"

namespace {
class TestTask : public BackgroundTask {
 public:
  explicit TestTask(std::function<void()> run) : BackgroundTask(BATCH), m_run(std::move(run)) {}
  FilterResultPtr operator()() override {
    m_run();
    return {};
  }

 private:
  std::function<void()> m_run;
};

static_assert(!std::is_copy_constructible_v<TestTask>);
static_assert(!std::is_move_constructible_v<TestTask>);
}  // namespace

BOOST_AUTO_TEST_SUITE(WorkerThreadPoolTestSuite)

BOOST_AUTO_TEST_CASE(failures_and_cancellation_each_report_once_without_an_event_loop) {
  const Tests::ScopedMaxThreads limit(1);
  std::vector<WorkerThreadPool::Outcome> outcomes;
  int runs = 0;
  WorkerThreadPool executor;
  const auto collect = [&](WorkerThreadPool::Outcome outcome) { outcomes.push_back(std::move(outcome)); };
  const auto cancelled = std::make_shared<TestTask>([&] { ++runs; });
  cancelled->cancel();
  executor.submit(cancelled, collect);
  executor.submit(std::make_shared<TestTask>([] { throw std::bad_alloc(); }), collect);
  executor.submit(std::make_shared<TestTask>([] { throw std::runtime_error("test failure"); }), collect);
  executor.submit(std::make_shared<TestTask>([&] { ++runs; }), collect);
  executor.wait();

  BOOST_CHECK_EQUAL(runs, 1);
  BOOST_REQUIRE_EQUAL(outcomes.size(), 4);
  BOOST_CHECK(!outcomes[0].result && !outcomes[0].exception && !outcomes[0].outOfMemory);
  BOOST_CHECK(outcomes[1].outOfMemory && !outcomes[1].exception);
  BOOST_REQUIRE(outcomes[2].exception);
  BOOST_CHECK_THROW(std::rethrow_exception(outcomes[2].exception), std::runtime_error);
  BOOST_CHECK(!outcomes[3].exception && !outcomes[3].outOfMemory);
}

BOOST_AUTO_TEST_CASE(stop_finishes_running_work_and_skips_queued_work) {
  const Tests::ScopedMaxThreads limit(1);
  QSemaphore started, resume;
  bool finished = false;
  bool queuedRan = false;
  int completions = 0;
  WorkerThreadPool executor;
  const auto completed = [&](const WorkerThreadPool::Outcome&) { ++completions; };
  executor.submit(std::make_shared<TestTask>([&] {
                    started.release();
                    finished = resume.tryAcquire(1, 10000);
                  }),
                  completed);
  BOOST_REQUIRE(started.tryAcquire(1, 5000));
  executor.submit(std::make_shared<TestTask>([&] { queuedRan = true; }), completed);
  executor.stop();
  resume.release();
  executor.wait();
  BOOST_CHECK(finished);
  BOOST_CHECK(!queuedRan);
  BOOST_CHECK_EQUAL(completions, 2);
}

BOOST_AUTO_TEST_SUITE_END()
