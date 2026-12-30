// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ParallelFor.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "ThreadBudget.h"

namespace imageproc::detail {
namespace {
thread_local bool t_inPoolWorker = false;

class ParallelPool {
 public:
  ParallelPool() = default;

  ~ParallelPool() {
    {
      const std::lock_guard<std::mutex> lock(m_mutex);
      m_stopping = true;
    }
    m_workCv.notify_all();
    for (std::thread& worker : m_workers) {
      if (worker.joinable()) {
        worker.join();
      }
    }
  }

  ParallelPool(const ParallelPool&) = delete;
  ParallelPool& operator=(const ParallelPool&) = delete;

  void run(const int slices, const ParallelSliceFn fn, void* const ctx) {
    Batch batch{fn, ctx, slices, std::atomic<int>{1}, std::atomic<int>{slices - 1}, {}, {}, false};
    bool dispatched = false;
    {
      const std::lock_guard<std::mutex> lock(m_mutex);
      if (!m_stopping) {
        const size_t desiredWorkers = std::min<size_t>(static_cast<size_t>(slices - 1), kMaxWorkers);
        try {
          while (m_workers.size() < desiredWorkers) {
            m_workers.emplace_back(&ParallelPool::workerLoop, this);
          }
        } catch (...) {
          // Use whatever workers are already running; fall back to inline execution if none exist.
        }
        if (!m_workers.empty()) {
          m_batches.push_back(&batch);
          dispatched = true;
        }
      }
    }

    if (!dispatched) {
      for (int slice = 0; slice < slices; ++slice) {
        fn(ctx, slice);
      }
      return;
    }

    m_workCv.notify_all();
    fn(ctx, 0);

    std::unique_lock<std::mutex> doneLock(batch.doneMutex);
    batch.doneCv.wait(doneLock, [&batch] { return batch.done; });
  }

 private:
  static constexpr size_t kMaxWorkers = 63;  // Matches max 64 slices; slice 0 runs on the calling thread.

  struct Batch {
    ParallelSliceFn fn;
    void* ctx;
    int totalSlices;
    std::atomic<int> nextSlice;
    std::atomic<int> remaining;
    std::mutex doneMutex;
    std::condition_variable doneCv;
    bool done;
  };

  void workerLoop() {
    t_inPoolWorker = true;
    while (true) {
      Batch* batch = nullptr;
      int slice = 0;
      {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_workCv.wait(lock, [this] { return m_stopping || !m_batches.empty(); });
        while (!m_batches.empty()) {
          Batch* candidate = m_batches.front();
          const int claimed = candidate->nextSlice.fetch_add(1, std::memory_order_relaxed);
          if (claimed < candidate->totalSlices) {
            batch = candidate;
            slice = claimed;
            if (claimed + 1 >= candidate->totalSlices) {
              m_batches.pop_front();
            }
            break;
          }
          m_batches.pop_front();
        }
        if (!batch) {
          if (m_stopping) {
            return;
          }
          continue;
        }
      }

      {
        const ThreadBudget::TaskScope helperScope;
        batch->fn(batch->ctx, slice);
      }
      if (batch->remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        // Notify while holding doneMutex so the caller cannot destroy stack-allocated Batch first.
        const std::lock_guard<std::mutex> doneLock(batch->doneMutex);
        batch->done = true;
        batch->doneCv.notify_one();
      }
    }
  }

  std::mutex m_mutex;
  std::condition_variable m_workCv;
  std::deque<Batch*> m_batches;
  std::vector<std::thread> m_workers;
  bool m_stopping = false;
};

ParallelPool& pool() {
  static ParallelPool instance;
  return instance;
}
}  // namespace

bool isParallelForWorker() noexcept {
  return t_inPoolWorker;
}

void runParallelSlices(const int slices, const ParallelSliceFn fn, void* const ctx) {
  pool().run(slices, fn, ctx);
}
}  // namespace imageproc::detail
