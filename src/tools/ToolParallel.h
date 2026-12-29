// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_TOOLS_TOOLPARALLEL_H_
#define SCANTAILOR_TOOLS_TOOLPARALLEL_H_

#include <QString>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace tools {

inline int defaultJobs() {
  return std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, 6);
}

inline int maxJobs() {
  return std::max(64, 4 * static_cast<int>(std::thread::hardware_concurrency()));
}

inline bool parseJobsOption(const QString& value, int& jobs) {
  bool ok = false;
  const int parsed = value.toInt(&ok);
  if (!ok || (parsed <= 0)) {
    return false;
  }
  jobs = std::min(parsed, maxJobs());
  return true;
}

template <typename Fn>
void parallelFor(const size_t count, const int jobs, Fn&& fn) {
  struct ThreadJoiner {
    std::vector<std::thread>& workers;
    ~ThreadJoiner() {
      for (std::thread& worker : workers) {
        if (worker.joinable()) {
          worker.join();
        }
      }
    }
  };

  std::atomic<size_t> next{0};
  std::atomic<bool> failed{false};
  std::mutex exceptionMutex;
  std::exception_ptr workerException;
  std::vector<std::thread> workers;
  const int workerCount = std::max(1, jobs);
  workers.reserve(static_cast<size_t>(workerCount));
  {
    ThreadJoiner joiner{workers};
    for (int j = 0; j < workerCount; ++j) {
      workers.emplace_back([&]() {
        try {
          for (size_t i = next++; i < count; i = next++) {
            if (failed.load(std::memory_order_relaxed)) {
              break;
            }
            fn(i);
          }
        } catch (...) {
          failed.store(true, std::memory_order_relaxed);
          const std::lock_guard<std::mutex> lock(exceptionMutex);
          if (!workerException) {
            workerException = std::current_exception();
          }
        }
      });
    }
  }
  if (workerException) {
    std::rethrow_exception(workerException);
  }
}

}  // namespace tools

#endif  // SCANTAILOR_TOOLS_TOOLPARALLEL_H_
