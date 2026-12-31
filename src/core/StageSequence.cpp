// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "StageSequence.h"
#include "ProjectProfile.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <queue>
#include <set>
#include <utility>
#include <variant>
#include <vector>

#include <QCoreApplication>

#include "FilterData.h"
#include "LoadFileTask.h"
#include "OutputFileNameGenerator.h"
#include "PageProcessor.h"
#include "PageSequence.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "SystemMemory.h"
#include "WorkerThreadPool.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/fix_orientation/Task.h"
#include "filters/output/LastImageViewTab.h"
#include "filters/output/Task.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_split/Task.h"
#include "filters/page_split/Utils.h"

StageSequence::StageSequence(const std::shared_ptr<ProjectPages>& pages)
    : m_pages(pages),
      m_processingOptions(std::make_shared<ProcessingOptions>()),
      m_defaultParams(std::make_shared<DefaultParams>()),
      m_fixOrientationFilter(std::make_shared<fix_orientation::Filter>()),
      m_pageSplitFilter(std::make_shared<page_split::Filter>(pages)),
      // Aliased shared_ptrs: the filters see the same DeskewParams instance that
      // DefaultParams holds, so in-place assignment (*m_defaultParams = ...)
      // propagates to them. Depends on DefaultParams only assigning in place.
      m_deskewFilter(std::make_shared<deskew::Filter>(
          std::shared_ptr<const deskew::DeskewParams>(m_defaultParams, &m_defaultParams->deskew))),
      m_selectContentFilter(std::make_shared<select_content::Filter>(
          std::shared_ptr<const select_content::SelectContentParams>(m_defaultParams,
                                                                     &m_defaultParams->selectContent))),
      m_pageLayoutFilter(std::make_shared<page_layout::Filter>(pages)),
      m_outputFilter(std::make_shared<output::Filter>(m_processingOptions)),
      m_filters(processing::OUTPUT + 1) {
  forEachFilter([this](int index, const auto& filter) { m_filters[index] = filter; });
}

void StageSequence::performRelinking(const AbstractRelinker& relinker) {
  for (FilterPtr& filter : m_filters) {
    filter->performRelinking(relinker);
  }
}

int StageSequence::findFilter(const FilterPtr& filter) const {
  const auto it = std::find(m_filters.begin(), m_filters.end(), filter);
  return it == m_filters.end() ? -1 : static_cast<int>(it - m_filters.begin());
}

void StageSequence::startNewProject(const ProjectProfile& startValues) {
  *m_processingOptions = startValues.processingOptions;
  *m_defaultParams = startValues.defaults;
  const DefaultParams inMm = m_defaultParams->inUnits(MILLIMETRES);
  const DefaultParams::SelectContentParams& sc = inMm.selectContent;
  m_selectContentFilter->settings()->setPageDetectionBox(sc.getPageDetectionBox());
  m_selectContentFilter->settings()->setPageDetectionTolerance(sc.getPageDetectionTolerance());
  m_pageLayoutFilter->loadNewProjectSettings(m_defaultParams->pageLayout, m_defaultParams->outputOptions.dpi,
                                             m_defaultParams->units);
}

void StageSequence::loadProject(const ProjectReader& reader, const ProjectProfile& fallback) {
  *m_processingOptions = reader.readProcessingOptions(fallback.processingOptions);
  std::unique_ptr<DefaultParams> startValues = reader.readDefaultParams();
  *m_defaultParams = startValues ? *startValues : fallback.defaults;
  reader.readFilterSettings(m_filters);
}

void StageSequence::loadDefaultSettings(const PageInfo& page) const {
  m_fixOrientationFilter->loadDefaultSettings(page, m_defaultParams->fixOrientation);
  m_pageSplitFilter->loadDefaultSettings(page, m_defaultParams->pageSplit);
  m_deskewFilter->loadDefaultSettings(page, m_defaultParams->deskew);
  m_selectContentFilter->loadDefaultSettings(page, m_defaultParams->selectContent, m_defaultParams->units);
  m_pageLayoutFilter->loadDefaultSettings(page, m_defaultParams->pageLayout, m_defaultParams->units);
  m_outputFilter->loadDefaultSettings(page, m_defaultParams->outputOptions);
}

void StageSequence::propagateOrientations() const {
  const PageSequence sequence = m_pages->toPageSequence(PAGE_VIEW);
  for (const PageInfo& page : sequence) {
    const ImageId& id = page.imageId();
    const OrthogonalRotation rotation = m_fixOrientationFilter->settings()->getRotationFor(id);
    m_pageSplitFilter->pageOrientationUpdate(id, rotation);
  }
}

PageJob StageSequence::buildPageJob(const PageInfo& page,
                                    const int lastFilterIdx,
                                    const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                                    const OutputFileNameGenerator& outFileNameGen,
                                    const std::shared_ptr<ProjectPages>& pages,
                                    const bool batch,
                                    const bool debug) const {
  assert(lastFilterIdx >= fixOrientationFilterIdx());

  PageJob job;
  job.page = page;
  job.lastFilterIdx = lastFilterIdx;
  job.batch = batch;
  job.debug = debug;
  job.thumbnailCache = thumbnailCache;
  job.loadPages = pages;
  job.targetFilter = filterAt(lastFilterIdx);
  job.fixOrientationSettings = m_fixOrientationFilter->settings();
  job.fixOrientationImageSettings = m_fixOrientationFilter->imageSettings();

  if (lastFilterIdx >= pageSplitFilterIdx()) {
    job.pageSplitSettings = m_pageSplitFilter->settings();
    job.pageSplitPages = m_pageSplitFilter->pages();
  }
  if (lastFilterIdx >= deskewFilterIdx()) {
    job.deskewSettings = m_deskewFilter->settings();
    job.deskewImageSettings = m_deskewFilter->imageSettings();
    const auto& deskewDefaults = m_deskewFilter->defaultParams();
    job.deskew = {m_processingOptions->blackOnWhiteDetection, deskewDefaults->autoOblique, deskewDefaults->detection};
  }
  if (lastFilterIdx >= selectContentFilterIdx()) {
    job.selectContentSettings = m_selectContentFilter->settings();
    job.selectContentDetection = m_selectContentFilter->defaultParams()->detectionOptions;
  }
  if (lastFilterIdx >= pageLayoutFilterIdx()) {
    job.pageLayoutSettings = m_pageLayoutFilter->settings();
  }
  if (lastFilterIdx >= outputFilterIdx()) {
    job.output = output::Options{m_outputFilter->settings(), outFileNameGen, m_outputFilter->lastTab()->get(),
                                 *m_processingOptions, batch ? nullptr : m_outputFilter->imageCache()};
  }
  return job;
}

BackgroundTaskPtr StageSequence::createTask(const PageInfo& page,
                                            const int lastFilterIdx,
                                            const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                                            const OutputFileNameGenerator& outFileNameGen,
                                            const std::shared_ptr<ProjectPages>& pages,
                                            const bool batch,
                                            bool debug) const {
  return std::make_shared<LoadFileTask>(
      batch ? BackgroundTask::BATCH : BackgroundTask::INTERACTIVE,
      buildPageJob(page, lastFilterIdx, thumbnailCache, outFileNameGen, pages, batch, debug));
}  // StageSequence::createTask

namespace {
StageSequence::PageFailure::Kind toPageFailureKind(const LoadFileTask::Failure failure) {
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

/** Thread-safe FIFO queue transferring worker events to the coordinator thread. */
template <typename Event>
class EventQueue {
 public:
  void push(Event event) {
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_events.push(std::move(event));
    m_ready.notify_one();
  }

  Event waitAndPop() {
    std::unique_lock<std::mutex> lock(m_mutex);
    m_ready.wait(lock, [this] { return !m_events.empty(); });
    Event event = std::move(m_events.front());
    m_events.pop();
    return event;
  }

 private:
  std::mutex m_mutex;
  std::condition_variable m_ready;
  std::queue<Event> m_events;
};

struct PageDoneEvent {
  int groupIndex = 0;
  int pageIndex = 0;
  WorkerThreadPool::Outcome task;
  bool skipped = false;
};

struct GroupDoneEvent {
  int groupIndex = 0;
  WorkerThreadPool::Outcome task;
};

using PassEvent = std::variant<PageDoneEvent, GroupDoneEvent>;

struct ImageGroup {
  ImageId imageId;
  std::vector<int> pageIndices;
  uint64_t estimatedBytes = 0;
};

enum class GroupDecision { Pending, Continue, Abort };

/** Coordinates per-group continuation with the coordinator thread so cancellation takes effect deterministically. */
class GroupGate {
 public:
  explicit GroupGate(const size_t count) : m_decisions(count, GroupDecision::Pending) {}

  void setDecision(const int index, const GroupDecision decision) {
    const std::lock_guard<std::mutex> lock(m_mutex);
    GroupDecision& slot = m_decisions[static_cast<size_t>(index)];
    if (slot != GroupDecision::Abort) {
      slot = decision;
    }
    m_cv.notify_all();
  }

  /** Waits until the coordinator approves continuing \p index or aborts. */
  bool waitForContinue(const int index) {
    std::unique_lock<std::mutex> lock(m_mutex);
    m_cv.wait(lock, [&] {
      const GroupDecision decision = m_decisions[static_cast<size_t>(index)];
      return (decision != GroupDecision::Pending) || m_aborted;
    });
    if (m_aborted) {
      return false;
    }
    GroupDecision& slot = m_decisions[static_cast<size_t>(index)];
    if (slot == GroupDecision::Continue) {
      slot = GroupDecision::Pending;
      return true;
    }
    return false;
  }

  void abortAll() {
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_aborted = true;
    m_cv.notify_all();
  }

  struct AbortOnExit {
    GroupGate* gate = nullptr;
    ~AbortOnExit() { gate->abortAll(); }
  };

 private:
  std::mutex m_mutex;
  std::condition_variable m_cv;
  std::vector<GroupDecision> m_decisions;
  bool m_aborted = false;
};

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

uint64_t estimatePageBytesFor(const StageSequence& stages, const PageInfo& page, const bool outputPass) {
  // The pages that only exist after the split get their start values in the second pass;
  // in the output pass all pages have their parameters.
  StageSequence::BatchMemoryBudget::PageMemoryProfile memProfile;
  memProfile.sourceSize = page.metadata().size();
  memProfile.sourceDpi = page.metadata().dpi();
  memProfile.splitSubPage = (page.id().subPage() != PageId::SINGLE_PAGE);
  memProfile.outputPass = outputPass;
  if (outputPass) {
    const output::Filter::PageSettingsSummary outputSummary = stages.outputFilter()->pageSettingsSummary(page.id());
    memProfile.outputDpi = outputSummary.options.dpi;
    const output::ColorParams& colorParams = outputSummary.options.colorParams;
    const bool bwOnly
        = (colorParams.colorMode() == output::BLACK_AND_WHITE) && !colorParams.blackWhiteOptions().segmenter().enabled;
    memProfile.colorOrMixedOutput = !bwOnly;
  }
  return StageSequence::BatchMemoryBudget::estimatePageBytes(memProfile);
}

std::vector<ImageGroup> buildImageGroups(const StageSequence& stages,
                                         const std::vector<PageInfo>& pages,
                                         const bool outputPass) {
  std::vector<ImageGroup> groups;
  std::map<ImageId, size_t> groupIndexByImage;
  for (int i = 0; i < static_cast<int>(pages.size()); ++i) {
    const PageInfo& page = pages[static_cast<size_t>(i)];
    const uint64_t pageBytes = estimatePageBytesFor(stages, page, outputPass);
    auto [it, inserted] = groupIndexByImage.emplace(page.imageId(), groups.size());
    if (inserted) {
      groups.push_back(ImageGroup{page.imageId(), {i}, pageBytes});
    } else {
      ImageGroup& group = groups[it->second];
      group.pageIndices.push_back(i);
      group.estimatedBytes = std::max(group.estimatedBytes, pageBytes);
    }
  }
  return groups;
}

/** Mutable state of one StageSequence::processPass() execution. */
struct PassState {
  PassState(const StageSequence& stages,
            const std::shared_ptr<ProjectPages>& projectPages,
            const int lastFilterIdx,
            const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
            const OutputFileNameGenerator& outFileNameGen,
            std::set<ImageId>& failedImages,
            const StageSequence::ProgressCallback& progress,
            std::vector<PageInfo> pages)
      : stages(stages),
        projectPages(projectPages),
        lastFilterIdx(lastFilterIdx),
        thumbnailCache(thumbnailCache),
        outFileNameGen(outFileNameGen),
        failedImages(failedImages),
        progress(progress),
        pages(std::move(pages)),
        groups(buildImageGroups(stages, this->pages, lastFilterIdx == stages.outputFilterIdx())),
        total(static_cast<int>(this->pages.size())),
        inFlightBytesByGroup(groups.size(), 0),
        gate(groups.size()),
        memoryBudget(SystemMemory::availableBytes(), lastFilterIdx == stages.outputFilterIdx()) {}

  void stop() {
    executor.stop();
    gate.abortAll();
  }

  const StageSequence& stages;
  const std::shared_ptr<ProjectPages>& projectPages;
  const int lastFilterIdx;
  const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache;
  const OutputFileNameGenerator& outFileNameGen;
  std::set<ImageId>& failedImages;
  const StageSequence::ProgressCallback& progress;
  std::vector<PageInfo> pages;
  std::vector<ImageGroup> groups;
  const int total;
  int done = 0;
  size_t nextGroup = 0;
  int runningGroups = 0;
  std::vector<uint64_t> inFlightBytesByGroup;
  GroupGate gate;
  StageSequence::BatchMemoryBudget memoryBudget;
  bool cancelled = false;
  int outOfMemoryPage = -1;
  std::exception_ptr exception;
  EventQueue<PassEvent> events;
  PassFailures failures;
  // Join workers before destroying the queue and gates, even when a progress callback throws.
  WorkerThreadPool executor;
  // Declared after executor so any waiting multi-page worker wakes before executor joins it.
  GroupGate::AbortOnExit abortOnExit{&gate};
};

/** Processes all selected pages of one image sequentially, sharing one decode and lazy grayscale cache. */
class ImageGroupTask : public BackgroundTask {
 public:
  ImageGroupTask(const int groupIndex, PassState& state)
      : BackgroundTask(BATCH), m_groupIndex(groupIndex), m_state(state) {}

  FilterResultPtr operator()() override {
    const ImageGroup& group = m_state.groups[static_cast<size_t>(m_groupIndex)];
    const PageInfo& firstPage = m_state.pages[static_cast<size_t>(group.pageIndices.front())];
    const bool headerOk = verifySourceHeaderMatchesMetadata(group.imageId, firstPage.metadata());

    std::optional<FilterData> baseData;
    const auto ensureLoaded = [&]() -> LoadFileTask::LoadedImage {
      if (baseData) {
        return {baseData->origImage(), nullptr};
      }
      const LoadFileTask::LoadedImage loaded = LoadFileTask::loadImage(
          *this, group.imageId, firstPage.metadata(), m_state.projectPages.get(), m_state.thumbnailCache.get());
      if (!loaded.image.isNull() && !loaded.error) {
        baseData.emplace(loaded.image);
      }
      return loaded;
    };

    for (size_t i = 0; i < group.pageIndices.size(); ++i) {
      if (isCancelled() || m_state.executor.stopping()) {
        break;
      }
      const int pageIndex = group.pageIndices[i];
      const PageInfo& page = m_state.pages[static_cast<size_t>(pageIndex)];
      const PageJob job = m_state.stages.buildPageJob(page, m_state.lastFilterIdx, m_state.thumbnailCache,
                                                      m_state.outFileNameGen, m_state.projectPages, true, false);
      WorkerThreadPool::Outcome outcome;
      bool usedCache = false;
      if (headerOk && !baseData) {
        try {
          std::optional<FilterResultPtr> cached;
          outcome.result = LoadFileTask::runWithErrorHandling(group.imageId, [&]() -> FilterResultPtr {
            cached = tryProcessPageCached(*this, job);
            return nullptr;
          });
          if (outcome.result) {
            usedCache = true;
          } else if (isCancelled() || m_state.executor.stopping()) {
            break;
          } else if (cached) {
            outcome.result = *cached;
            usedCache = true;
          }
        } catch (const std::bad_alloc&) {
          outcome.outOfMemory = true;
          usedCache = true;
        } catch (...) {
          outcome.exception = std::current_exception();
          usedCache = true;
        }
      }
      if (!usedCache) {
        const LoadFileTask::LoadedImage loaded = ensureLoaded();
        if (loaded.image.isNull() && !loaded.error) {
          break;
        }
        if (loaded.error) {
          m_state.events.push(PageDoneEvent{m_groupIndex, pageIndex, {loaded.error, nullptr, false}, false});
          for (size_t j = i + 1; j < group.pageIndices.size(); ++j) {
            m_state.events.push(PageDoneEvent{m_groupIndex, group.pageIndices[j], {}, true});
          }
          break;
        }
        try {
          outcome.result = LoadFileTask::runWithErrorHandling(
              group.imageId, [&] { return processPage(*this, job, FilterData(*baseData)); });
        } catch (const std::bad_alloc&) {
          outcome.outOfMemory = true;
        } catch (...) {
          outcome.exception = std::current_exception();
        }
      }
      QStringList reasons;
      LoadFileTask::Failure failure = LoadFileTask::Failure::LOAD;
      const bool failed = LoadFileTask::isFailure(outcome.result, &reasons, &failure);
      const bool abortGroup = outcome.outOfMemory || static_cast<bool>(outcome.exception);
      m_state.events.push(PageDoneEvent{m_groupIndex, pageIndex, std::move(outcome), false});
      if (abortGroup) {
        break;
      }
      if (failed) {
        for (size_t j = i + 1; j < group.pageIndices.size(); ++j) {
          m_state.events.push(PageDoneEvent{m_groupIndex, group.pageIndices[j], {}, true});
        }
        break;
      }
      if ((i + 1 < group.pageIndices.size()) && !m_state.gate.waitForContinue(m_groupIndex)) {
        break;
      }
    }
    return nullptr;
  }

 private:
  int m_groupIndex = 0;
  PassState& m_state;
};

/** Records one completed or skipped page and returns false if processing is to be cancelled. */
bool reportPageProgress(PassState& state,
                        const PageInfo& page,
                        const StageSequence::PageProgress::Status status,
                        const StageSequence::PageFailure* failure = nullptr) {
  ++state.done;
  // A cancel after the last page changes nothing: all pages are done, so the result counts as complete.
  const bool lastPage = (state.lastFilterIdx == state.stages.outputFilterIdx()) && (state.done == state.total);
  if (!state.progress) {
    return true;
  }
  StageSequence::PageProgress p;
  p.lastFilterIdx = state.lastFilterIdx;
  p.done = state.done;
  p.total = state.total;
  p.page = page;
  p.status = status;
  if (failure) {
    p.failure = *failure;
  }
  return state.progress(p) || lastPage;
}

/** Starts image-group tasks up to the pool's thread limit, skipping groups whose image already failed. */
void startAvailableTasks(PassState& state) {
  // Start groups while there are free threads. Not all at once: the default settings of a page
  // are loaded right before its group starts, and a stop leaves the others untouched.
  while (!state.executor.stopping() && (state.nextGroup < state.groups.size())
         && (state.runningGroups < state.executor.threadLimit())) {
    const int groupIndex = static_cast<int>(state.nextGroup);
    const ImageGroup& group = state.groups[state.nextGroup];
    if (state.failedImages.count(group.imageId) != 0) {
      ++state.nextGroup;
      // The image failed in an earlier pass or with its other page.
      for (const int pageIndex : group.pageIndices) {
        if (!reportPageProgress(state, state.pages[static_cast<size_t>(pageIndex)],
                                StageSequence::PageProgress::SKIPPED)) {
          state.cancelled = true;
          state.stop();
          break;
        }
      }
      continue;
    }
    const uint64_t estimatedBytes = group.estimatedBytes;
    if (!state.memoryBudget.canAdmit(estimatedBytes, state.runningGroups)) {
      break;
    }
    ++state.nextGroup;
    if (state.lastFilterIdx != state.stages.outputFilterIdx()) {
      for (const int pageIndex : group.pageIndices) {
        state.stages.loadDefaultSettings(state.pages[static_cast<size_t>(pageIndex)]);
      }
    }
    auto task = std::make_shared<ImageGroupTask>(groupIndex, state);
    state.executor.submit(std::move(task), [groupIndex, &queue = state.events](WorkerThreadPool::Outcome outcome) {
      queue.push(GroupDoneEvent{groupIndex, std::move(outcome)});
    });
    state.inFlightBytesByGroup[static_cast<size_t>(groupIndex)] = estimatedBytes;
    state.memoryBudget.onStarted(estimatedBytes);
    ++state.runningGroups;
  }
}

/** Processes one completed or skipped page event from an image group and returns whether the group may continue. */
bool handlePageEvent(PassState& state, const PageDoneEvent& event) {
  if (state.executor.stopping()) {
    return false;
  }
  if (event.task.exception) {
    state.exception = event.task.exception;
    state.stop();
    return false;
  }
  if (event.task.outOfMemory) {
    // Further pages would most likely fail the same way.
    state.outOfMemoryPage = event.pageIndex;
    state.stop();
    return false;
  }
  const PageInfo& page = state.pages[static_cast<size_t>(event.pageIndex)];
  if (event.skipped) {
    if (!reportPageProgress(state, page, StageSequence::PageProgress::SKIPPED)) {
      state.cancelled = true;
      state.stop();
      return false;
    }
    return true;
  }
  QStringList reasons;
  LoadFileTask::Failure failure = LoadFileTask::Failure::LOAD;
  std::optional<StageSequence::PageFailure> pageFailure;
  if (LoadFileTask::isFailure(event.task.result, &reasons, &failure)) {
    state.failedImages.insert(page.imageId());
    pageFailure = StageSequence::PageFailure{page.id(), toPageFailureKind(failure), reasons};
    state.failures.addImageFailure(event.pageIndex, page, *pageFailure);
  } else if ((state.lastFilterIdx == state.stages.outputFilterIdx())
             && !state.stages.outputFilter()->hasOutputParams(page.id())) {
    pageFailure = StageSequence::PageFailure{page.id(), StageSequence::PageFailure::OUTPUT_NOT_WRITTEN, {}};
    state.failures.addOtherFailure(event.pageIndex, *pageFailure);
  }
  const StageSequence::PageProgress::Status status
      = pageFailure ? StageSequence::PageProgress::FAILED : StageSequence::PageProgress::OK;
  const StageSequence::PageFailure* failurePtr = pageFailure ? &*pageFailure : nullptr;
  if (!reportPageProgress(state, page, status, failurePtr)) {
    state.cancelled = true;
    state.stop();
    return false;
  }
  // OUTPUT_NOT_WRITTEN does not fail the whole image, so the group's remaining sub-page may still run.
  return true;
}

bool isPageSelected(const PageInfo& page, const PageView view, const std::set<PageId>* selectedPages) {
  if (!selectedPages) {
    return true;
  }
  if (view == IMAGE_VIEW) {
    return std::any_of(selectedPages->begin(), selectedPages->end(),
                       [&page](const PageId& id) { return id.imageId() == page.imageId(); });
  }
  if (selectedPages->count(page.id()) != 0) {
    return true;
  }
  // If an unsplit image was selected before Pass 1 split it into left/right halves, include both halves.
  return (page.id().subPage() != PageId::SINGLE_PAGE)
         && (selectedPages->count(PageId(page.imageId(), PageId::SINGLE_PAGE)) != 0);
}

struct FusedSplitDoneEvent {
  int imageIndex = 0;
  WorkerThreadPool::Outcome splitOutcome;
};

struct FusedImageDoneEvent {
  int imageIndex = 0;
  WorkerThreadPool::Outcome taskOutcome;
  std::vector<std::pair<PageId, WorkerThreadPool::Outcome>> subPageOutcomes;
};

using FusedEvent = std::variant<FusedSplitDoneEvent, FusedImageDoneEvent>;

struct FusedState {
  FusedState(const StageSequence& stages,
             const std::shared_ptr<ProjectPages>& projectPages,
             const int marginsLast,
             const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
             const OutputFileNameGenerator& outFileNameGen,
             std::set<ImageId>& failedImages,
             const StageSequence::ProgressCallback& progress,
             const std::set<PageId>* selectedPages,
             std::vector<PageInfo> images)
      : stages(stages),
        projectPages(projectPages),
        marginsLast(marginsLast),
        thumbnailCache(thumbnailCache),
        outFileNameGen(outFileNameGen),
        failedImages(failedImages),
        progress(progress),
        selectedPages(selectedPages),
        images(std::move(images)),
        total(static_cast<int>(this->images.size())),
        inFlightBytesByImage(static_cast<size_t>(total), 0),
        gate(static_cast<size_t>(total)),
        memoryBudget(SystemMemory::availableBytes(), false) {}

  void stop() {
    executor.stop();
    gate.abortAll();
  }

  const StageSequence& stages;
  const std::shared_ptr<ProjectPages>& projectPages;
  const int marginsLast;
  const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache;
  const OutputFileNameGenerator& outFileNameGen;
  std::set<ImageId>& failedImages;
  const StageSequence::ProgressCallback& progress;
  const std::set<PageId>* selectedPages;
  std::vector<PageInfo> images;
  const int total;
  int done = 0;
  int nextImage = 0;
  int running = 0;
  std::vector<uint64_t> inFlightBytesByImage;
  GroupGate gate;
  StageSequence::BatchMemoryBudget memoryBudget;
  bool cancelled = false;
  int splitOutOfMemoryImage = -1;
  std::exception_ptr splitException;
  std::map<PageId, WorkerThreadPool::Outcome> marginsOutcomes;
  std::mutex marginsAbortMutex;
  bool marginsOutOfMemory = false;
  std::exception_ptr marginsException;
  EventQueue<FusedEvent> events;
  PassFailures splitFailures;
  // Join workers before destroying the queue and outcome storage, even when a progress callback throws.
  WorkerThreadPool executor;
  // Declared after executor so workers waiting between Split and Margins wake before join.
  GroupGate::AbortOnExit abortOnExit{&gate};
};

/** Loads one image once, runs Orientation + Split, then runs Deskew through \c marginsLast on its sub-pages. */
class FusedAnalysisTask : public BackgroundTask {
 public:
  FusedAnalysisTask(const int imageIndex,
                    FusedState& state,
                    std::shared_ptr<std::vector<std::pair<PageId, WorkerThreadPool::Outcome>>> subPageOutcomes)
      : BackgroundTask(BATCH),
        m_imageIndex(imageIndex),
        m_state(state),
        m_subPageOutcomes(std::move(subPageOutcomes)) {}

  FilterResultPtr operator()() override {
    const PageInfo& image = m_state.images[static_cast<size_t>(m_imageIndex)];
    const ImageId imageId = image.imageId();
    const bool headerOk = verifySourceHeaderMatchesMetadata(imageId, image.metadata());

    std::optional<FilterData> baseData;
    const auto ensureLoaded = [&]() -> LoadFileTask::LoadedImage {
      if (baseData) {
        return {baseData->origImage(), nullptr};
      }
      const LoadFileTask::LoadedImage loaded = LoadFileTask::loadImage(
          *this, imageId, image.metadata(), m_state.projectPages.get(), m_state.thumbnailCache.get());
      if (!loaded.image.isNull() && !loaded.error) {
        baseData.emplace(loaded.image);
      }
      return loaded;
    };

    const PageJob splitJob
        = m_state.stages.buildPageJob(image, StageSequence::pageSplitFilterIdx(), m_state.thumbnailCache,
                                      m_state.outFileNameGen, m_state.projectPages, true, false);
    page_split::PageLayout splitLayout;
    std::optional<ImageTransformation> orientedXform;
    ImageSettings::PageParams fixOrientParams;
    FilterResultPtr splitResult;
    if (headerOk) {
      std::optional<CachedSplitResult> cachedSplit;
      const FilterResultPtr error = LoadFileTask::runWithErrorHandling(imageId, [&]() -> FilterResultPtr {
        cachedSplit = tryProcessSplitCached(*this, splitJob);
        return nullptr;
      });
      if (error) {
        return error;
      }
      if (isCancelled() || m_state.executor.stopping()) {
        return nullptr;
      }
      if (cachedSplit) {
        splitResult = cachedSplit->result;
        splitLayout = cachedSplit->layout;
        orientedXform = cachedSplit->orientedXform;
        fixOrientParams = cachedSplit->fixOrientParams;
      }
    }
    if (!splitResult) {
      const LoadFileTask::LoadedImage loaded = ensureLoaded();
      if (loaded.image.isNull() && !loaded.error) {
        return nullptr;
      }
      if (loaded.error) {
        return loaded.error;
      }
      splitResult = LoadFileTask::runWithErrorHandling(imageId, [&]() -> FilterResultPtr {
        FilterData splitData(*baseData);
        fix_orientation::process(*this, splitData, image.id(), splitJob.fixOrientationSettings,
                                 splitJob.fixOrientationImageSettings, splitJob.targetFilter, StepMode::CONTINUE);
        orientedXform = splitData.xform();
        fixOrientParams = ImageSettings::PageParams(splitData.bwThreshold(), splitData.isBlackOnWhite());
        const page_split::StepResult split
            = page_split::process(*this, splitData, image, splitJob.pageSplitSettings, splitJob.pageSplitPages,
                                  splitJob.targetFilter, StepMode::BATCH_END, false);
        splitLayout = split.layout;
        return split.result;
      });
    }

    QStringList reasons;
    LoadFileTask::Failure failure = LoadFileTask::Failure::LOAD;
    if (!splitResult || LoadFileTask::isFailure(splitResult, &reasons, &failure)) {
      return splitResult;
    }

    if (isCancelled() || m_state.executor.stopping()) {
      return splitResult;
    }

    // Report Split completion and wait for coordinator approval before writing Deskew/Margins state,
    // so cancelling during Split leaves later stages untouched while keeping the decoded image in memory.
    m_state.events.push(FusedSplitDoneEvent{m_imageIndex, {splitResult, nullptr, false}});
    if (!m_state.gate.waitForContinue(m_imageIndex) || isCancelled() || m_state.executor.stopping()) {
      return nullptr;
    }

    const std::vector<PageInfo> subPages = m_state.projectPages->pagesForImage(imageId);
    const auto fixOrientImageSettings = m_state.stages.fixOrientationFilter()->imageSettings();
    for (const PageInfo& subPage : subPages) {
      if (!isPageSelected(subPage, PAGE_VIEW, m_state.selectedPages)) {
        continue;
      }
      if (isCancelled() || m_state.executor.stopping()) {
        break;
      }
      m_state.stages.loadDefaultSettings(subPage);
      if ((subPage.id() != image.id()) && !fixOrientImageSettings->getPageParams(subPage.id())) {
        fixOrientImageSettings->setPageParams(subPage.id(), fixOrientParams);
      }
      const PageJob subJob = m_state.stages.buildPageJob(subPage, m_state.marginsLast, m_state.thumbnailCache,
                                                         m_state.outFileNameGen, m_state.projectPages, true, false);
      ImageTransformation subXform(*orientedXform);
      page_split::Utils::applyPageSplit(subXform, splitLayout, subPage.id().subPage());
      WorkerThreadPool::Outcome subOutcome;
      bool usedCache = false;
      if (headerOk && !baseData) {
        try {
          std::optional<FilterResultPtr> cached;
          subOutcome.result = LoadFileTask::runWithErrorHandling(imageId, [&]() -> FilterResultPtr {
            cached = tryProcessFromDeskewCached(*this, subJob, subXform);
            return nullptr;
          });
          if (subOutcome.result) {
            usedCache = true;
          } else if (isCancelled() || m_state.executor.stopping()) {
            break;
          } else if (cached) {
            subOutcome.result = *cached;
            usedCache = true;
          }
        } catch (const std::bad_alloc&) {
          subOutcome.outOfMemory = true;
          usedCache = true;
        } catch (...) {
          subOutcome.exception = std::current_exception();
          usedCache = true;
        }
      }
      if (!usedCache) {
        const LoadFileTask::LoadedImage loaded = ensureLoaded();
        if (loaded.image.isNull() && !loaded.error) {
          break;
        }
        if (loaded.error) {
          subOutcome.result = loaded.error;
        } else {
          FilterData subData(*baseData, subXform);
          subData.updateImageParams(fixOrientParams);
          try {
            subOutcome.result = LoadFileTask::runWithErrorHandling(
                imageId, [&] { return processFromDeskew(*this, subJob, std::move(subData)); });
          } catch (const std::bad_alloc&) {
            subOutcome.outOfMemory = true;
          } catch (...) {
            subOutcome.exception = std::current_exception();
          }
        }
      }
      const bool subFailed = LoadFileTask::isFailure(subOutcome.result, &reasons, &failure);
      const bool subAbort = subOutcome.outOfMemory || static_cast<bool>(subOutcome.exception);
      if (subAbort) {
        const std::lock_guard<std::mutex> lock(m_state.marginsAbortMutex);
        if (subOutcome.outOfMemory) {
          m_state.marginsOutOfMemory = true;
        } else if (!m_state.marginsException) {
          m_state.marginsException = subOutcome.exception;
        }
        m_state.stop();
      }
      m_subPageOutcomes->emplace_back(subPage.id(), std::move(subOutcome));
      if (subAbort || subFailed) {
        break;
      }
    }
    return nullptr;
  }

 private:
  int m_imageIndex = 0;
  FusedState& m_state;
  std::shared_ptr<std::vector<std::pair<PageId, WorkerThreadPool::Outcome>>> m_subPageOutcomes;
};

bool reportSimpleProgress(const StageSequence::ProgressCallback& progress,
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

void startAvailableFusedTasks(FusedState& state) {
  while (!state.executor.stopping() && (state.nextImage < state.total)
         && (state.running < state.executor.threadLimit())) {
    const int imageIndex = state.nextImage;
    const PageInfo& image = state.images[static_cast<size_t>(imageIndex)];
    if (state.failedImages.count(image.imageId()) != 0) {
      ++state.nextImage;
      if (!reportSimpleProgress(state.progress, StageSequence::pageSplitFilterIdx(), state.done, state.total, image,
                                StageSequence::PageProgress::SKIPPED)) {
        state.cancelled = true;
        state.stop();
      }
      continue;
    }
    const uint64_t estimatedBytes = estimatePageBytesFor(state.stages, image, false);
    if (!state.memoryBudget.canAdmit(estimatedBytes, state.running)) {
      break;
    }
    ++state.nextImage;
    state.stages.loadDefaultSettings(image);
    auto subOutcomes = std::make_shared<std::vector<std::pair<PageId, WorkerThreadPool::Outcome>>>();
    auto task = std::make_shared<FusedAnalysisTask>(imageIndex, state, subOutcomes);
    state.executor.submit(std::move(task),
                          [imageIndex, subOutcomes, &queue = state.events](WorkerThreadPool::Outcome outcome) mutable {
                            queue.push(FusedImageDoneEvent{imageIndex, std::move(outcome), std::move(*subOutcomes)});
                          });
    state.inFlightBytesByImage[static_cast<size_t>(imageIndex)] = estimatedBytes;
    state.memoryBudget.onStarted(estimatedBytes);
    ++state.running;
  }
}

bool handleFusedSplitOutcome(FusedState& state, const int imageIndex, const WorkerThreadPool::Outcome& splitOutcome) {
  if (state.executor.stopping()) {
    return false;
  }
  if (splitOutcome.exception) {
    state.splitException = splitOutcome.exception;
    state.stop();
    return false;
  }
  if (splitOutcome.outOfMemory) {
    state.splitOutOfMemoryImage = imageIndex;
    state.stop();
    return false;
  }
  const PageInfo& image = state.images[static_cast<size_t>(imageIndex)];
  QStringList reasons;
  LoadFileTask::Failure failure = LoadFileTask::Failure::LOAD;
  std::optional<StageSequence::PageFailure> pageFailure;
  if (LoadFileTask::isFailure(splitOutcome.result, &reasons, &failure)) {
    state.failedImages.insert(image.imageId());
    pageFailure = StageSequence::PageFailure{image.id(), toPageFailureKind(failure), reasons};
    state.splitFailures.addImageFailure(imageIndex, image, *pageFailure);
  }
  const StageSequence::PageProgress::Status status
      = pageFailure ? StageSequence::PageProgress::FAILED : StageSequence::PageProgress::OK;
  const StageSequence::PageFailure* failurePtr = pageFailure ? &*pageFailure : nullptr;
  if (!reportSimpleProgress(state.progress, StageSequence::pageSplitFilterIdx(), state.done, state.total, image, status,
                            failurePtr)) {
    state.cancelled = true;
    state.stop();
    return false;
  }
  return !pageFailure;
}
}  // namespace

bool StageSequence::processPass(const PageView view,
                                const int lastFilterIdx,
                                const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                                const OutputFileNameGenerator& outFileNameGen,
                                std::set<ImageId>& failedImages,
                                ProcessAllResult& result,
                                const ProgressCallback& progress,
                                const std::set<PageId>* selectedPages) const {
  std::vector<PageInfo> pages;
  for (const PageInfo& page : m_pages->toPageSequence(view)) {
    if (isPageSelected(page, view, selectedPages)) {
      pages.push_back(page);
    }
  }
  PassState state(*this, m_pages, lastFilterIdx, thumbnailCache, outFileNameGen, failedImages, progress,
                  std::move(pages));
  std::map<int, size_t> nextGroupPagePos;

  while (true) {
    startAvailableTasks(state);
    if (state.runningGroups == 0) {
      break;
    }

    PassEvent event = state.events.waitAndPop();
    if (auto* pageDone = std::get_if<PageDoneEvent>(&event)) {
      if (!handlePageEvent(state, *pageDone)) {
        continue;
      }
      const int groupIndex = pageDone->groupIndex;
      const ImageGroup& group = state.groups[static_cast<size_t>(groupIndex)];
      const size_t pos = nextGroupPagePos[groupIndex]++;
      if (pos + 1 < group.pageIndices.size()) {
        state.gate.setDecision(groupIndex, GroupDecision::Continue);
      }
      continue;
    }
    const auto& groupDone = std::get<GroupDoneEvent>(event);
    --state.runningGroups;
    const size_t idx = static_cast<size_t>(groupDone.groupIndex);
    state.memoryBudget.onFinished(state.inFlightBytesByGroup[idx]);
    state.inFlightBytesByGroup[idx] = 0;
    if (!state.executor.stopping()) {
      if (groupDone.task.exception) {
        state.exception = groupDone.task.exception;
        state.stop();
      } else if (groupDone.task.outOfMemory) {
        state.outOfMemoryPage = state.groups[idx].pageIndices.front();
        state.stop();
      }
    }
  }

  if (state.outOfMemoryPage >= 0) {
    const PageInfo& page = state.pages[static_cast<size_t>(state.outOfMemoryPage)];
    state.failures.addImageFailure(
        state.outOfMemoryPage, page,
        {page.id(), PageFailure::PROCESSING_FAILED, {QCoreApplication::translate("StageSequence", "Out of memory.")}});
  }
  state.failures.appendTo(result.failures);
  if (state.cancelled) {
    result.cancelled = true;
  }
  if (state.exception) {
    std::rethrow_exception(state.exception);
  }
  return !state.executor.stopping();
}

bool StageSequence::processSplitAndMarginsPass(const int marginsLast,
                                               const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                                               const OutputFileNameGenerator& outFileNameGen,
                                               std::set<ImageId>& failedImages,
                                               ProcessAllResult& result,
                                               const ProgressCallback& progress,
                                               const std::set<PageId>* selectedPages) const {
  std::vector<PageInfo> images;
  for (const PageInfo& image : m_pages->toPageSequence(IMAGE_VIEW)) {
    if (isPageSelected(image, IMAGE_VIEW, selectedPages)) {
      images.push_back(image);
    }
  }
  FusedState state(*this, m_pages, marginsLast, thumbnailCache, outFileNameGen, failedImages, progress, selectedPages,
                   std::move(images));

  std::vector<bool> splitReported(static_cast<size_t>(state.total), false);
  while (true) {
    startAvailableFusedTasks(state);
    if (state.running == 0) {
      break;
    }

    FusedEvent event = state.events.waitAndPop();
    if (auto* splitDone = std::get_if<FusedSplitDoneEvent>(&event)) {
      splitReported[static_cast<size_t>(splitDone->imageIndex)] = true;
      if (handleFusedSplitOutcome(state, splitDone->imageIndex, splitDone->splitOutcome)) {
        state.gate.setDecision(splitDone->imageIndex, GroupDecision::Continue);
      }
      continue;
    }
    auto& imageDone = std::get<FusedImageDoneEvent>(event);
    --state.running;
    const size_t idx = static_cast<size_t>(imageDone.imageIndex);
    state.memoryBudget.onFinished(state.inFlightBytesByImage[idx]);
    state.inFlightBytesByImage[idx] = 0;
    for (auto& [pageId, subOutcome] : imageDone.subPageOutcomes) {
      state.marginsOutcomes.insert_or_assign(pageId, std::move(subOutcome));
    }
    if (!splitReported[idx]) {
      splitReported[idx] = true;
      (void) handleFusedSplitOutcome(state, imageDone.imageIndex, imageDone.taskOutcome);
    } else if (!state.executor.stopping()) {
      if (imageDone.taskOutcome.exception) {
        state.splitException = imageDone.taskOutcome.exception;
        state.stop();
      } else if (imageDone.taskOutcome.outOfMemory) {
        state.splitOutOfMemoryImage = imageDone.imageIndex;
        state.stop();
      }
    }
  }

  if (state.splitOutOfMemoryImage >= 0) {
    const PageInfo& image = state.images[static_cast<size_t>(state.splitOutOfMemoryImage)];
    state.splitFailures.addImageFailure(
        state.splitOutOfMemoryImage, image,
        {image.id(), PageFailure::PROCESSING_FAILED, {QCoreApplication::translate("StageSequence", "Out of memory.")}});
  }
  state.splitFailures.appendTo(result.failures);
  if (state.cancelled) {
    result.cancelled = true;
    return false;
  }
  if (state.splitException) {
    std::rethrow_exception(state.splitException);
  }
  if (state.splitOutOfMemoryImage >= 0) {
    return false;
  }

  // Replay Margins progress and failures in canonical PAGE_VIEW order after Split finishes.
  std::vector<PageInfo> marginsPages;
  for (const PageInfo& page : m_pages->toPageSequence(PAGE_VIEW)) {
    if (isPageSelected(page, PAGE_VIEW, selectedPages)) {
      marginsPages.push_back(page);
    }
  }
  PassFailures marginsFailures;
  int marginsDone = 0;
  const int marginsTotal = static_cast<int>(marginsPages.size());
  for (int i = 0; i < marginsTotal; ++i) {
    const PageInfo& page = marginsPages[static_cast<size_t>(i)];
    if (failedImages.count(page.imageId()) != 0) {
      if (!reportSimpleProgress(progress, marginsLast, marginsDone, marginsTotal, page, PageProgress::SKIPPED)) {
        result.cancelled = true;
        marginsFailures.appendTo(result.failures);
        return false;
      }
      continue;
    }
    const auto it = state.marginsOutcomes.find(page.id());
    if (it == state.marginsOutcomes.end()) {
      marginsFailures.appendTo(result.failures);
      if (state.marginsException) {
        std::rethrow_exception(state.marginsException);
      }
      if (state.marginsOutOfMemory) {
        result.failures.push_back({page.id(),
                                   PageFailure::PROCESSING_FAILED,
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
                                       PageFailure::PROCESSING_FAILED,
                                       {QCoreApplication::translate("StageSequence", "Out of memory.")}});
      marginsFailures.appendTo(result.failures);
      return false;
    }
    QStringList reasons;
    LoadFileTask::Failure failure = LoadFileTask::Failure::LOAD;
    std::optional<PageFailure> pageFailure;
    if (LoadFileTask::isFailure(it->second.result, &reasons, &failure)) {
      failedImages.insert(page.imageId());
      pageFailure = PageFailure{page.id(), toPageFailureKind(failure), reasons};
      marginsFailures.addImageFailure(i, page, *pageFailure);
    }
    const PageProgress::Status status = pageFailure ? PageProgress::FAILED : PageProgress::OK;
    const PageFailure* failurePtr = pageFailure ? &*pageFailure : nullptr;
    if (!reportSimpleProgress(progress, marginsLast, marginsDone, marginsTotal, page, status, failurePtr)) {
      result.cancelled = true;
      marginsFailures.appendTo(result.failures);
      return false;
    }
  }
  marginsFailures.appendTo(result.failures);
  return true;
}

StageSequence::BatchMemoryBudget::BatchMemoryBudget(const uint64_t availableBytes, const bool outputPass)
    : m_budgetBytes((availableBytes / 4u) * 3u + ((availableBytes % 4u) * 3u) / 4u), m_outputPass(outputPass) {}

uint64_t StageSequence::BatchMemoryBudget::estimatePageBytes(const PageMemoryProfile& profile) {
  if (!profile.sourceSize.isValid() || profile.sourceSize.isEmpty()) {
    return 0;
  }
  constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();
  auto saturatingMul = [](const uint64_t a, const uint64_t b) -> uint64_t {
    if ((a == 0) || (b == 0)) {
      return 0;
    }
    return (a > kMax / b) ? kMax : (a * b);
  };
  auto saturatingAdd = [](const uint64_t a, const uint64_t b) -> uint64_t { return (a > kMax - b) ? kMax : (a + b); };

  const uint64_t sourcePixels = saturatingMul(static_cast<uint64_t>(profile.sourceSize.width()),
                                              static_cast<uint64_t>(profile.sourceSize.height()));
  if (!profile.outputPass) {
    // LoadFileTask decodes the full scan (RGB32 = 4 B/px) and FilterData holds grayscale (1 B/px)
    // plus small downscaled working buffers (~1 B/px).
    return saturatingMul(sourcePixels, 6u);
  }

  // Output holds the loaded source (RGB32 + gray = 5 B/px of the full scan) alongside
  // output-resolution buffers for the page (half the spread when split into left/right sub-pages).
  const uint64_t sourceBytes = saturatingMul(sourcePixels, 5u);
  const uint64_t subPagePixels = profile.splitSubPage ? ((sourcePixels / 2u) + (sourcePixels % 2u)) : sourcePixels;
  uint64_t outputPixels = subPagePixels;
  if (!profile.sourceDpi.isNull() && !profile.outputDpi.isNull()) {
    const double scaleX
        = static_cast<double>(profile.outputDpi.horizontal()) / static_cast<double>(profile.sourceDpi.horizontal());
    const double scaleY
        = static_cast<double>(profile.outputDpi.vertical()) / static_cast<double>(profile.sourceDpi.vertical());
    const double scaled = std::ceil(static_cast<double>(subPagePixels) * scaleX * scaleY);
    if (!std::isfinite(scaled) || (scaled >= static_cast<double>(kMax))) {
      outputPixels = kMax;
    } else if (scaled <= 0.0) {
      outputPixels = 0;
    } else {
      outputPixels = static_cast<uint64_t>(scaled);
    }
  }
  // BW output peaks around gray + normalized + SavGol + binary masks (~4 B/px of output pixels).
  // Color, grayscale, mixed, and color-segmented BW hold full RGB32 transforms + masks (~9 B/px).
  const uint64_t outputBytesPerPixel = profile.colorOrMixedOutput ? 9u : 4u;
  return saturatingAdd(sourceBytes, saturatingMul(outputPixels, outputBytesPerPixel));
}

bool StageSequence::BatchMemoryBudget::canAdmit(const uint64_t nextPageBytes, const int runningCount) const {
  // Always admit the first page so a single scan larger than the budget never deadlocks.
  if ((runningCount <= 0) || (m_budgetBytes == 0) || (nextPageBytes == 0)) {
    return true;
  }
  if (nextPageBytes > m_budgetBytes) {
    return false;
  }
  return m_inFlightBytes <= (m_budgetBytes - nextPageBytes);
}

void StageSequence::BatchMemoryBudget::onStarted(const uint64_t pageBytes) {
  if (pageBytes > std::numeric_limits<uint64_t>::max() - m_inFlightBytes) {
    m_inFlightBytes = std::numeric_limits<uint64_t>::max();
  } else {
    m_inFlightBytes += pageBytes;
  }
}

void StageSequence::BatchMemoryBudget::onFinished(const uint64_t pageBytes) {
  m_inFlightBytes = (m_inFlightBytes > pageBytes) ? (m_inFlightBytes - pageBytes) : 0;
}

StageSequence::ProcessAllResult StageSequence::processAll(const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                                                          const OutputFileNameGenerator& outFileNameGen,
                                                          const int lastFilterIdx,
                                                          const ProgressCallback& progress,
                                                          const AfterMarginsCallback& afterMargins,
                                                          const std::set<PageId>* selectedPages,
                                                          const int firstFilterIdx) const {
  ProcessAllResult result;
  std::set<ImageId> failedImages;
  // The passes of a full run: Split + Margins fused into one decode per image, then Output.
  // firstFilterIdx can skip passes whose results are already stored in an existing project.
  if ((firstFilterIdx <= pageSplitFilterIdx()) && (lastFilterIdx > pageSplitFilterIdx())) {
    const int marginsLast = std::min(pageLayoutFilterIdx(), lastFilterIdx);
    if (!processSplitAndMarginsPass(marginsLast, thumbnailCache, outFileNameGen, failedImages, result, progress,
                                    selectedPages)) {
      return result;
    }
    if (afterMargins && (lastFilterIdx >= pageLayoutFilterIdx())) {
      if (!afterMargins()) {
        result.cancelled = true;
        return result;
      }
    }
  } else {
    if (firstFilterIdx <= pageSplitFilterIdx()) {
      if (!processPass(IMAGE_VIEW, std::min(pageSplitFilterIdx(), lastFilterIdx), thumbnailCache, outFileNameGen,
                       failedImages, result, progress, selectedPages)) {
        return result;
      }
    }
    if ((firstFilterIdx <= pageLayoutFilterIdx()) && (lastFilterIdx > pageSplitFilterIdx())) {
      const int marginsLast = std::min(pageLayoutFilterIdx(), lastFilterIdx);
      if (!processPass(PAGE_VIEW, marginsLast, thumbnailCache, outFileNameGen, failedImages, result, progress,
                       selectedPages)) {
        return result;
      }
      if (afterMargins && (lastFilterIdx >= pageLayoutFilterIdx())) {
        if (!afterMargins()) {
          result.cancelled = true;
          return result;
        }
      }
    }
  }
  if (lastFilterIdx >= outputFilterIdx()) {
    if (!selectedPages) {
      if (!m_pageLayoutFilter->checkReadyForOutput(*m_pages)) {
        return result;
      }
    } else {
      for (const PageInfo& page : m_pages->toPageSequence(PAGE_VIEW)) {
        if (isPageSelected(page, PAGE_VIEW, selectedPages)
            && !m_pageLayoutFilter->settings()->getPageParams(page.id())) {
          return result;
        }
      }
    }
  }
  // The sizes may be known from an earlier run, but the pages of a failed image would keep their
  // old output files, which then pass for current ones.
  if (!result.failures.empty()) {
    return result;
  }
  if (lastFilterIdx >= outputFilterIdx()) {
    result.output = processPass(PAGE_VIEW, outputFilterIdx(), thumbnailCache, outFileNameGen, failedImages, result,
                                progress, selectedPages);
  }
  return result;
}

std::vector<ExportPage> StageSequence::pdfExportPages(const ProjectPages& pages,
                                                      const OutputFileNameGenerator& outFileNameGen) const {
  // The pages in project order, independent of how the thumbnails are sorted.
  std::vector<ExportPage> result;
  for (const PageInfo& pageInfo : pages.toPageSequence(PAGE_VIEW)) {
    const PageId& pageId = pageInfo.id();
    const auto paths = outFileNameGen.pathsFor(pageId);
    result.emplace_back(paths.mainFile, paths.foreground, paths.background, m_outputFilter->isMixedMode(pageId));
    result.back().setPageId(pageId);
    // Only the file headers are read, so this is quick even for many pages.
    result.back().analyze();
    if (result.back().kind() != ExportPage::MISSING) {
      QString reason;
      const ExportPage::Status status = outputStatus(pageInfo, outFileNameGen, &reason);
      result.back().setStatus(status);
      result.back().setStatusReason(reason);
      result.back().setOutdated(status != ExportPage::Status::UP_TO_DATE);
    }
  }
  return result;
}
