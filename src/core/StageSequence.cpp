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
#include <vector>

#include <QCoreApplication>

#include "LoadFileTask.h"
#include "OutputFileNameGenerator.h"
#include "PageProcessor.h"
#include "PageSequence.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "SystemMemory.h"
#include "WorkerThreadPool.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/output/LastImageViewTab.h"
#include "filters/output/Task.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"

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

/** What the task of one page gave back, in a thread of the pool. */
struct PageOutcome {
  int pageIndex = 0;
  WorkerThreadPool::Outcome task;
};

/** Hands the outcomes from the threads of the pool to the thread that runs the pass. */
class OutcomeQueue {
 public:
  void push(PageOutcome outcome) {
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_outcomes.push(std::move(outcome));
    m_ready.notify_one();
  }

  PageOutcome waitAndPop() {
    std::unique_lock<std::mutex> lock(m_mutex);
    m_ready.wait(lock, [this] { return !m_outcomes.empty(); });
    PageOutcome outcome = std::move(m_outcomes.front());
    m_outcomes.pop();
    return outcome;
  }

 private:
  std::mutex m_mutex;
  std::condition_variable m_ready;
  std::queue<PageOutcome> m_outcomes;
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
        total(static_cast<int>(this->pages.size())),
        inFlightBytesByPage(static_cast<size_t>(total), 0),
        memoryBudget(SystemMemory::availableBytes(), lastFilterIdx == stages.outputFilterIdx()) {}

  const StageSequence& stages;
  const std::shared_ptr<ProjectPages>& projectPages;
  const int lastFilterIdx;
  const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache;
  const OutputFileNameGenerator& outFileNameGen;
  std::set<ImageId>& failedImages;
  const StageSequence::ProgressCallback& progress;
  std::vector<PageInfo> pages;
  const int total;
  int done = 0;
  int nextPage = 0;
  int running = 0;
  std::vector<uint64_t> inFlightBytesByPage;
  StageSequence::BatchMemoryBudget memoryBudget;
  bool cancelled = false;
  int outOfMemoryPage = -1;
  std::exception_ptr exception;
  OutcomeQueue outcomes;
  PassFailures failures;
  // Join workers before destroying the queue, even when a progress callback throws.
  WorkerThreadPool executor;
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

/** Starts page tasks up to the pool's thread limit, skipping pages of already-failed images. */
void startAvailableTasks(PassState& state) {
  // Start pages while there are free threads. Not all at once: the default settings of a page
  // are loaded right before it starts, and a stop leaves the others untouched.
  while (!state.executor.stopping() && (state.nextPage < state.total)
         && (state.running < state.executor.threadLimit())) {
    const int pageIndex = state.nextPage;
    const PageInfo& page = state.pages[pageIndex];
    if (state.failedImages.count(page.imageId()) != 0) {
      ++state.nextPage;
      // The image failed in an earlier pass or with its other page.
      if (!reportPageProgress(state, page, StageSequence::PageProgress::SKIPPED)) {
        state.cancelled = true;
        state.executor.stop();
      }
      continue;
    }
    // The pages that only exist after the split get their start values in the second pass;
    // in the output pass all pages have their parameters.
    StageSequence::BatchMemoryBudget::PageMemoryProfile memProfile;
    memProfile.sourceSize = page.metadata().size();
    memProfile.sourceDpi = page.metadata().dpi();
    memProfile.splitSubPage = (page.id().subPage() != PageId::SINGLE_PAGE);
    memProfile.outputPass = state.memoryBudget.outputPass();
    if (memProfile.outputPass) {
      const output::Filter::PageSettingsSummary outputSummary
          = state.stages.outputFilter()->pageSettingsSummary(page.id());
      memProfile.outputDpi = outputSummary.options.dpi;
      const output::ColorParams& colorParams = outputSummary.options.colorParams;
      const bool bwOnly = (colorParams.colorMode() == output::BLACK_AND_WHITE)
                          && !colorParams.blackWhiteOptions().segmenter().enabled;
      memProfile.colorOrMixedOutput = !bwOnly;
    }
    const uint64_t estimatedBytes = StageSequence::BatchMemoryBudget::estimatePageBytes(memProfile);
    if (!state.memoryBudget.canAdmit(estimatedBytes, state.running)) {
      break;
    }
    ++state.nextPage;
    if (state.lastFilterIdx != state.stages.outputFilterIdx()) {
      state.stages.loadDefaultSettings(page);
    }
    auto task = state.stages.createTask(page, state.lastFilterIdx, state.thumbnailCache, state.outFileNameGen,
                                        state.projectPages, true, false);
    state.executor.submit(std::move(task), [pageIndex, &queue = state.outcomes](WorkerThreadPool::Outcome outcome) {
      queue.push({pageIndex, std::move(outcome)});
    });
    state.inFlightBytesByPage[static_cast<size_t>(pageIndex)] = estimatedBytes;
    state.memoryBudget.onStarted(estimatedBytes);
    ++state.running;
  }
}

/** Processes one completed page outcome from the worker pool and updates pass state. */
void handlePageOutcome(PassState& state, const PageOutcome& outcome) {
  if (state.executor.stopping()) {
    return;
  }
  if (outcome.task.exception) {
    state.exception = outcome.task.exception;
    state.executor.stop();
    return;
  }
  if (outcome.task.outOfMemory) {
    // Further pages would most likely fail the same way.
    state.outOfMemoryPage = outcome.pageIndex;
    state.executor.stop();
    return;
  }
  const PageInfo& page = state.pages[outcome.pageIndex];
  QStringList reasons;
  LoadFileTask::Failure failure = LoadFileTask::Failure::LOAD;
  std::optional<StageSequence::PageFailure> pageFailure;
  if (LoadFileTask::isFailure(outcome.task.result, &reasons, &failure)) {
    state.failedImages.insert(page.imageId());
    pageFailure = StageSequence::PageFailure{page.id(), toPageFailureKind(failure), reasons};
    state.failures.addImageFailure(outcome.pageIndex, page, *pageFailure);
  } else if ((state.lastFilterIdx == state.stages.outputFilterIdx())
             && !state.stages.outputFilter()->hasOutputParams(page.id())) {
    pageFailure = StageSequence::PageFailure{page.id(), StageSequence::PageFailure::OUTPUT_NOT_WRITTEN, {}};
    state.failures.addOtherFailure(outcome.pageIndex, *pageFailure);
  }
  const StageSequence::PageProgress::Status status
      = pageFailure ? StageSequence::PageProgress::FAILED : StageSequence::PageProgress::OK;
  const StageSequence::PageFailure* failurePtr = pageFailure ? &*pageFailure : nullptr;
  if (!reportPageProgress(state, page, status, failurePtr)) {
    state.cancelled = true;
    state.executor.stop();
  }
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

  while (true) {
    startAvailableTasks(state);
    if (state.running == 0) {
      break;
    }

    const PageOutcome outcome = state.outcomes.waitAndPop();
    --state.running;
    const size_t idx = static_cast<size_t>(outcome.pageIndex);
    state.memoryBudget.onFinished(state.inFlightBytesByPage[idx]);
    state.inFlightBytesByPage[idx] = 0;
    handlePageOutcome(state, outcome);
  }

  if (state.outOfMemoryPage >= 0) {
    const PageInfo& page = state.pages[state.outOfMemoryPage];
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
  // The passes of a full run: up to Split, up to Margins, then Output. firstFilterIdx can skip
  // passes whose results are already stored in an existing project.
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
