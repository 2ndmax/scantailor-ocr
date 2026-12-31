// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_EXPORTPIPELINE_H_
#define SCANTAILOR_CORE_EXPORTPIPELINE_H_

#include <QtGlobal>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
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
 */
template <typename Item>
struct PreparePipeline {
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
    return (nextToPrepare < std::min(pageCount, nextToWrite + maxAhead))
           && ((preparedBytes < maxPreparedBytes) || prepared.empty());
  }

  bool claimNextPage(const std::stop_token& stopToken, int* index) {
    std::unique_lock<std::mutex> lock(mutex);
    // The page the writer waits for is always being prepared already, so waiting
    // for memory to be freed can't block the writer.
    if (!condition.wait(lock, stopToken, [this] { return canWakeWorkerLocked(); })) {
      return false;
    }
    if (nextToPrepare >= pageCount) {
      return false;
    }
    *index = nextToPrepare++;
    return true;
  }

  template <typename InsertFn>
  void publishPreparedWith(const int index, Item item, InsertFn&& insertFn) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      preparedBytes += item.bytes();
      insertFn(prepared, index, std::move(item));
    }
    condition.notify_all();
  }

  void publishPrepared(const int index, Item item) {
    publishPreparedWith(index, std::move(item),
                        [](std::map<int, Item>& map, const int idx, Item value) { map[idx] = std::move(value); });
  }

  bool takeNextPrepared(Item* item, bool* cancelled) {
    {
      std::unique_lock<std::mutex> lock(mutex);
      // Wake up regularly to notice a cancellation request.
      while (!isCancelRequested() && (prepared.find(nextToWrite) == prepared.end())) {
        condition.wait_for(lock, std::chrono::milliseconds(100));
      }
      if (isCancelRequested()) {
        *cancelled = true;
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
