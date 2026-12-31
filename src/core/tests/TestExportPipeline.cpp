// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ExportPipeline.h>

#include <atomic>
#include <boost/test/unit_test.hpp>
#include <map>
#include <new>
#include <stdexcept>
#include <stop_token>
#include <thread>

BOOST_AUTO_TEST_SUITE(ExportPipelineTestSuite)

namespace {
struct DummyItem {
  int id = -1;
  qint64 size = 0;
  qint64 bytes() const { return size; }
};
}  // namespace

BOOST_AUTO_TEST_CASE(publish_failure_does_not_throw_or_corrupt_bytes) {
  const std::atomic<bool> cancel{false};
  export_internal::PreparePipeline<DummyItem> pipeline(cancel, nullptr, 2, 2);

  bool published = true;
  bool threw = false;
  try {
    published = pipeline.publishPreparedWith(
        0, DummyItem{0, 1024},
        [](std::map<int, DummyItem>&, int, DummyItem, qint64) -> qint64 { throw std::bad_alloc(); });
  } catch (const std::bad_alloc&) {
    threw = true;
  }
  BOOST_CHECK(!threw);
  BOOST_CHECK(!published);
  BOOST_CHECK_EQUAL(pipeline.preparedBytes, 0);
  BOOST_CHECK(pipeline.prepared.empty());
  const auto failure = pipeline.publishFailure();
  BOOST_CHECK(failure.failed);
  BOOST_CHECK(failure.outOfMemory);
  BOOST_CHECK(!failure.exception);
}

BOOST_AUTO_TEST_CASE(publish_failure_wakes_consumer_and_waiting_workers_on_jthread) {
  const std::atomic<bool> cancel{false};
  // maxAhead = 1 lets worker 0 claim page 0 while worker 1 waits in claimNextPage.
  export_internal::PreparePipeline<DummyItem> pipeline(cancel, nullptr, 3, 1);

  // First worker claims page 0 synchronously so maxAhead (1) is exhausted before waitingWorker starts.
  const std::stop_source src;
  int claimed = -1;
  BOOST_REQUIRE(pipeline.claimNextPage(src.get_token(), &claimed));
  BOOST_REQUIRE_EQUAL(claimed, 0);

  std::atomic<bool> workerClaimedSecond{false};
  std::atomic<bool> workerExited{false};
  std::jthread waitingWorker([&](const std::stop_token& stopToken) {
    int idx = -1;
    workerClaimedSecond.store(pipeline.claimNextPage(stopToken, &idx));
    workerExited.store(true);
  });

  // Worker thread fails publication on a std::jthread; must not terminate the process.
  std::jthread failingWorker([&](const std::stop_token&) {
    const bool ok = pipeline.publishPreparedWith(
        0, DummyItem{0, 2048},
        [](std::map<int, DummyItem>&, int, DummyItem, qint64) -> qint64 { throw std::bad_alloc(); });
    BOOST_CHECK(!ok);
  });

  DummyItem out;
  bool cancelled = false;
  bool failed = false;
  const bool took = pipeline.takeNextPrepared(&out, &cancelled, &failed);
  BOOST_CHECK(!took);
  BOOST_CHECK(!cancelled);
  BOOST_CHECK(failed);

  failingWorker.join();
  waitingWorker.join();
  BOOST_CHECK(!workerClaimedSecond.load());
  BOOST_CHECK(workerExited.load());
  BOOST_CHECK_EQUAL(pipeline.preparedBytes, 0);
  BOOST_CHECK(pipeline.prepared.empty());
}

BOOST_AUTO_TEST_CASE(publish_non_oom_exception_and_cancel_precedence) {
  {
    const std::atomic<bool> cancel{false};
    export_internal::PreparePipeline<DummyItem> pipeline(cancel, nullptr, 1, 1);
    const bool ok = pipeline.publishPreparedWith(
        0, DummyItem{0, 512},
        [](std::map<int, DummyItem>&, int, DummyItem, qint64) -> qint64 { throw std::runtime_error("boom"); });
    BOOST_CHECK(!ok);
    const auto failure = pipeline.publishFailure();
    BOOST_CHECK(failure.failed);
    BOOST_CHECK(!failure.outOfMemory);
    BOOST_REQUIRE(failure.exception != nullptr);
    BOOST_CHECK_THROW(std::rethrow_exception(failure.exception), std::runtime_error);
  }

  // Cancellation takes precedence when both cancellation and publish failure occurred.
  {
    const std::atomic<bool> cancel{true};
    export_internal::PreparePipeline<DummyItem> pipeline(cancel, nullptr, 1, 1);
    pipeline.recordPublishFailure(true);
    DummyItem out;
    bool cancelled = false;
    bool failed = false;
    BOOST_CHECK(!pipeline.takeNextPrepared(&out, &cancelled, &failed));
    BOOST_CHECK(cancelled);
    BOOST_CHECK(!failed);
  }
}

BOOST_AUTO_TEST_CASE(successful_publish_preserves_order_and_byte_accounting) {
  const std::atomic<bool> cancel{false};
  export_internal::PreparePipeline<DummyItem> pipeline(cancel, nullptr, 2, 2);

  BOOST_REQUIRE(pipeline.publishPrepared(1, DummyItem{1, 300}));
  BOOST_REQUIRE(pipeline.publishPrepared(0, DummyItem{0, 100}));
  BOOST_CHECK_EQUAL(pipeline.preparedBytes, 400);

  DummyItem out;
  bool cancelled = false;
  bool failed = false;
  BOOST_REQUIRE(pipeline.takeNextPrepared(&out, &cancelled, &failed));
  BOOST_CHECK_EQUAL(out.id, 0);
  BOOST_CHECK_EQUAL(pipeline.preparedBytes, 300);

  BOOST_REQUIRE(pipeline.takeNextPrepared(&out, &cancelled, &failed));
  BOOST_CHECK_EQUAL(out.id, 1);
  BOOST_CHECK_EQUAL(pipeline.preparedBytes, 0);
  BOOST_CHECK(!cancelled);
  BOOST_CHECK(!failed);
}

BOOST_AUTO_TEST_SUITE_END()
