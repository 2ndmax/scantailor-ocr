// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_PARALLELFOR_H_
#define SCANTAILOR_IMAGEPROC_PARALLELFOR_H_

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>

#include "ThreadBudget.h"

namespace imageproc {
namespace detail {
using ParallelSliceFn = void (*)(void* ctx, int slice);

bool isParallelForWorker() noexcept;
uint64_t parallelWorkerSlicesCompleted() noexcept;
void runParallelSlices(int slices, ParallelSliceFn fn, void* ctx);
}  // namespace detail

/**
 * Calls body(begin, end) for consecutive slices of [0, count), one slice per thread the current task may use
 * (see ThreadBudget: all of them for a single page, one each in a full batch).
 * Each index is handled exactly once, so filters that compute every row on its own give
 * the same result as a single loop. If a body throws (e.g. std::bad_alloc), all slices
 * complete first, and the first exception is thrown again in the calling thread.
 *
 * Nested calls from inside a worker thread execute inline to avoid deadlock.
 *
 * @param minPerSlice Slices are not made smaller than this, to keep scheduling overhead low.
 */
template <typename Body>
void parallelFor(const int count, const Body& body, const int minPerSlice = 32) {
  constexpr int kMaxSlices = 64;
  const int threads = ThreadBudget::threadsForCurrentTask();
  const int slices = std::clamp(std::min(threads, count / std::max(minPerSlice, 1)), 1, kMaxSlices);
  if ((slices <= 1) || detail::isParallelForWorker()) {
    body(0, count);
    return;
  }

  // An exception must not leave a worker thread, as that calls std::terminate.
  std::array<std::exception_ptr, kMaxSlices> errors;
  struct Context {
    int count;
    int slices;
    const Body* body;
    std::array<std::exception_ptr, kMaxSlices>* errors;
  };
  Context ctx{count, slices, &body, &errors};
  const auto trampoline = [](void* const rawCtx, const int slice) {
    auto* c = static_cast<Context*>(rawCtx);
    const int begin = static_cast<int>(static_cast<long long>(c->count) * slice / c->slices);
    const int end = static_cast<int>(static_cast<long long>(c->count) * (slice + 1) / c->slices);
    try {
      (*c->body)(begin, end);
    } catch (...) {
      (*c->errors)[slice] = std::current_exception();
    }
  };

  detail::runParallelSlices(slices, trampoline, &ctx);
  for (int slice = 0; slice < slices; ++slice) {
    if (errors[slice]) {
      std::rethrow_exception(errors[slice]);
    }
  }
}
}  // namespace imageproc
#endif  // SCANTAILOR_IMAGEPROC_PARALLELFOR_H_
