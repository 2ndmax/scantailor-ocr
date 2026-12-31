// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_EXPORTPIPELINE_H_
#define SCANTAILOR_CORE_EXPORTPIPELINE_H_

#include <QtGlobal>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <map>
#include <mutex>
#include <stop_token>
#include <utility>

namespace export_internal {

inline bool hasCancelRequest(const std::atomic<bool>& internalCancel, const std::atomic<bool>* externalCancel) {
  return internalCancel.load() || ((externalCancel != nullptr) && externalCancel->load());
}

/**
 * Bounded coordinator/worker pipeline for parallel page preparation and in-order writing.
 *
 * Workers prepare pages in parallel while the consumer takes them sequentially by index.
 * Memory is bounded both by page count (maxAhead) and total prepared bytes (maxPreparedBytes).
 *
 * Publication failures (such as std::bad_alloc inserting into the prepared map) are captured
 * without allocating a replacement item in the same container, and wake all waiting workers
 * and the consumer so shutdown proceeds cleanly without hanging or calling std::terminate().
 */
template <typename Item>
struct PreparePipeline {
  struct PublishFailure {
    bool failed = false;
    bool outOfMemory = false;
    std::exception_ptr exception;
  };

  const std::atomic<bool>& internalCancel;
  const std::atomic<bool>* externalCancel;
  const int pageCount;
  const int maxAhead;
  const qint64 maxPreparedBytes;

  std::mutex mutex;
  std::condition_variable_any condition;
  std::map<int, Item> prepared;
  qint64 preparedBytes = 0;
  int nextToPrepare = 0;
  int nextToWrite = 0;
  bool publishFailed = false;
  bool publishOutOfMemory = false;
  std::exception_ptr publishException;

  PreparePipeline(const std::atomic<bool>& internalCancelIn,
                  const std::atomic<bool>* externalCancelIn,
                  const int pageCountIn,
                  const int maxAheadIn,
                  const qint64 maxPreparedBytesIn = qint64(512) * 1024 * 1024)
      : internalCancel(internalCancelIn),
        externalCancel(externalCancelIn),
        pageCount(pageCountIn),
        maxAhead(maxAheadIn),
        maxPreparedBytes(maxPreparedBytesIn) {}

  bool isCancelRequested() const { return hasCancelRequest(internalCancel, externalCancel); }

  bool canWakeWorkerLocked() const {
    return publishFailed
           || ((nextToPrepare < std::min(pageCount, nextToWrite + maxAhead))
               && ((preparedBytes < maxPreparedBytes) || prepared.empty()));
  }

  void recordPublishFailure(const bool outOfMemory, std::exception_ptr ex = nullptr) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      publishFailed = true;
      if (outOfMemory) {
        publishOutOfMemory = true;
      } else if (!publishException) {
        publishException = std::move(ex);
      }
    }
    condition.notify_all();
  }

  PublishFailure publishFailure() {
    std::lock_guard<std::mutex> lock(mutex);
    return PublishFailure{publishFailed, publishOutOfMemory, publishException};
  }

  bool claimNextPage(const std::stop_token& stopToken, int* index) {
    std::unique_lock<std::mutex> lock(mutex);
    // The page the writer waits for is always being prepared already, so waiting
    // for memory to be freed can't block the writer.
    if (!condition.wait(lock, stopToken, [this] { return canWakeWorkerLocked(); })) {
      return false;
    }
    if (publishFailed || (nextToPrepare >= pageCount)) {
      return false;
    }
    *index = nextToPrepare++;
    return true;
  }

  template <typename InsertFn>
  bool publishPreparedWith(const int index, Item item, InsertFn&& insertFn) {
    const qint64 itemBytes = item.bytes();
    try {
      std::lock_guard<std::mutex> lock(mutex);
      if (publishFailed) {
        return false;
      }
      // Update preparedBytes only after insertion succeeds so failed inserts keep accounting exact.
      const qint64 delta = insertFn(prepared, index, std::move(item), itemBytes);
      preparedBytes += delta;
    } catch (const std::bad_alloc&) {
      recordPublishFailure(true);
      return false;
    } catch (...) {
      recordPublishFailure(false, std::current_exception());
      return false;
    }
    condition.notify_all();
    return true;
  }

  bool publishPrepared(const int index, Item item) {
    return publishPreparedWith(index, std::move(item),
                               [](std::map<int, Item>& map, const int idx, Item value, const qint64 valueBytes) {
                                 auto [it, inserted] = map.try_emplace(idx, std::move(value));
                                 if (inserted) {
                                   return valueBytes;
                                 }
                                 const qint64 oldBytes = it->second.bytes();
                                 it->second = std::move(value);
                                 return valueBytes - oldBytes;
                               });
  }

  bool takeNextPrepared(Item* item, bool* cancelled, bool* failed = nullptr) {
    {
      std::unique_lock<std::mutex> lock(mutex);
      // Wake up regularly to notice a cancellation request, or immediately on publish failure.
      while (!isCancelRequested() && !publishFailed && (prepared.find(nextToWrite) == prepared.end())) {
        condition.wait_for(lock, std::chrono::milliseconds(100));
      }
      if (isCancelRequested()) {
        *cancelled = true;
        return false;
      }
      if (publishFailed) {
        if (failed != nullptr) {
          *failed = true;
        }
        return false;
      }
      auto it = prepared.find(nextToWrite);
      *item = std::move(it->second);
      prepared.erase(it);
      preparedBytes -= item->bytes();
      ++nextToWrite;
    }
    condition.notify_all();
    return true;
  }
};

}  // namespace export_internal

#endif  // SCANTAILOR_CORE_EXPORTPIPELINE_H_
