// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_STAGESEQUENCEMARGINSREPLAY_H_
#define SCANTAILOR_CORE_STAGESEQUENCEMARGINSREPLAY_H_

#include <QCoreApplication>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "LoadFileTask.h"
#include "PageInfo.h"
#include "StageSequence.h"
#include "WorkerThreadPool.h"

namespace stage_sequence_detail {

inline StageSequence::PageFailure::Kind toPageFailureKind(const LoadFileTask::Failure failure) {
  switch (failure) {
    case LoadFileTask::Failure::LOAD:
      return StageSequence::PageFailure::LOAD_FAILED;
    case LoadFileTask::Failure::OUTPUT_TOO_LARGE:
      return StageSequence::PageFailure::OUTPUT_TOO_LARGE;
    case LoadFileTask::Failure::PROCESSING:
      break;
  }
  return StageSequence::PageFailure::PROCESSING_FAILED;
}

/**
 * The failures of one pass. Per image, only the failure of its first page counts, as when the
 * pages ran one after the other: the other page of a split image was skipped then. Run side by
 * side, both may already be running, and either may fail first.
 */
class PassFailures {
 public:
  void addImageFailure(const int pageIndex, const PageInfo& page, StageSequence::PageFailure failure) {
    const auto it = m_firstPageOfImage.find(page.imageId());
    if ((it != m_firstPageOfImage.end()) && (it->second < pageIndex)) {
      return;
    }
    if (it != m_firstPageOfImage.end()) {
      m_failures.erase(it->second);
    }
    m_firstPageOfImage[page.imageId()] = pageIndex;
    m_failures[pageIndex] = std::move(failure);
  }

  void addOtherFailure(const int pageIndex, StageSequence::PageFailure failure) {
    m_failures[pageIndex] = std::move(failure);
  }

  /** Appends the failures in the order of the pages. */
  void appendTo(std::vector<StageSequence::PageFailure>& failures) const {
    for (const auto& [pageIndex, failure] : m_failures) {
      failures.push_back(failure);
    }
  }

 private:
  std::map<int, StageSequence::PageFailure> m_failures;
  std::map<ImageId, int> m_firstPageOfImage;
};

inline bool reportSimpleProgress(const StageSequence::ProgressCallback& progress,
                                 const int lastFilterIdx,
                                 int& done,
                                 const int total,
                                 const PageInfo& page,
                                 const StageSequence::PageProgress::Status status,
                                 const StageSequence::PageFailure* failure = nullptr) {
  ++done;
  if (!progress) {
    return true;
  }
  StageSequence::PageProgress p;
  p.lastFilterIdx = lastFilterIdx;
  p.done = done;
  p.total = total;
  p.page = page;
  p.status = status;
  if (failure) {
    p.failure = *failure;
  }
  return progress(p);
}

/**
 * Replays Margins progress and failures in canonical PAGE_VIEW order after Split finishes.
 */
inline bool replayMarginsOutcomes(const std::vector<PageInfo>& marginsPages,
                                  const int marginsLast,
                                  const std::map<PageId, WorkerThreadPool::Outcome>& marginsOutcomes,
                                  const std::exception_ptr& marginsException,
                                  const std::optional<PageId>& marginsOutOfMemoryPage,
                                  std::set<ImageId>& failedImages,
                                  StageSequence::ProcessAllResult& result,
                                  const StageSequence::ProgressCallback& progress) {
  PassFailures marginsFailures;
  int marginsDone = 0;
  const int marginsTotal = static_cast<int>(marginsPages.size());
  for (int i = 0; i < marginsTotal; ++i) {
    const PageInfo& page = marginsPages[static_cast<size_t>(i)];
    if (failedImages.count(page.imageId()) != 0) {
      if (!reportSimpleProgress(progress, marginsLast, marginsDone, marginsTotal, page,
                                StageSequence::PageProgress::SKIPPED)) {
        result.cancelled = true;
        marginsFailures.appendTo(result.failures);
        return false;
      }
      continue;
    }
    const auto it = marginsOutcomes.find(page.id());
    if (it == marginsOutcomes.end()) {
      marginsFailures.appendTo(result.failures);
      if (marginsException) {
        std::rethrow_exception(marginsException);
      }
      if (marginsOutOfMemoryPage) {
        result.failures.push_back({*marginsOutOfMemoryPage,
                                   StageSequence::PageFailure::PROCESSING_FAILED,
                                   {QCoreApplication::translate("StageSequence", "Out of memory.")}});
      }
      return false;
    }
    if (it->second.exception) {
      marginsFailures.appendTo(result.failures);
      std::rethrow_exception(it->second.exception);
    }
    if (it->second.outOfMemory) {
      marginsFailures.addImageFailure(i, page,
                                      {page.id(),
                                       StageSequence::PageFailure::PROCESSING_FAILED,
                                       {QCoreApplication::translate("StageSequence", "Out of memory.")}});
      marginsFailures.appendTo(result.failures);
      return false;
    }
    QStringList reasons;
    LoadFileTask::Failure failure = LoadFileTask::Failure::LOAD;
    std::optional<StageSequence::PageFailure> pageFailure;
    if (LoadFileTask::isFailure(it->second.result, &reasons, &failure)) {
      failedImages.insert(page.imageId());
      pageFailure = StageSequence::PageFailure{page.id(), toPageFailureKind(failure), reasons};
      marginsFailures.addImageFailure(i, page, *pageFailure);
    }
    const StageSequence::PageProgress::Status status
        = pageFailure ? StageSequence::PageProgress::FAILED : StageSequence::PageProgress::OK;
    const StageSequence::PageFailure* failurePtr = pageFailure ? &*pageFailure : nullptr;
    if (!reportSimpleProgress(progress, marginsLast, marginsDone, marginsTotal, page, status, failurePtr)) {
      result.cancelled = true;
      marginsFailures.appendTo(result.failures);
      return false;
    }
  }
  marginsFailures.appendTo(result.failures);
  return true;
}

}  // namespace stage_sequence_detail

#endif  // SCANTAILOR_CORE_STAGESEQUENCEMARGINSREPLAY_H_
