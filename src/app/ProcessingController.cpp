// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProcessingController.h"

#include <cassert>

#include "ProcessingTaskQueue.h"
#include "WorkerThreadPool.h"

ProcessingController::ProcessingController(WorkspaceState& workspace, QObject* parent)
    : QObject(parent),
      m_workspace(workspace),
      m_workerThreadPool(std::make_unique<WorkerThreadPool>()),
      m_interactiveQueue(std::make_unique<ProcessingTaskQueue>()) {
  connect(m_workerThreadPool.get(), &WorkerThreadPool::taskResult, this, &ProcessingController::onTaskResult);
}

ProcessingController::~ProcessingController() = default;

void ProcessingController::shutdown() {
  cancelAll();
  m_workerThreadPool->shutdown();
}

void ProcessingController::cancelInteractive() {
  m_interactiveQueue->cancelAndClear();
}

void ProcessingController::cancelAll() {
  m_interactiveQueue->cancelAndClear();
  if (m_batchQueue) {
    m_batchQueue->cancelAndClear();
  }
}

void ProcessingController::cancelPages(const std::set<PageId>& pages) {
  m_interactiveQueue->cancelAndRemove(pages);
  if (m_batchQueue) {
    m_batchQueue->cancelAndRemove(pages);
  }
}

void ProcessingController::submitInteractive(const PageInfo& page, const BackgroundTaskPtr& task) {
  assert(!m_workspace.inBatch());
  m_interactiveQueue->cancelAndClear();
  m_interactiveQueue->addProcessingTask(page, task);
  const BackgroundTaskPtr taken(m_interactiveQueue->takeForProcessing());
  m_interactiveTasks.emplace(taken, page.imageId());
  m_workerThreadPool->submitTask(taken);
}

bool ProcessingController::startBatch(const std::vector<std::pair<PageInfo, BackgroundTaskPtr>>& tasks,
                                      WorkspaceState::BatchPurpose purpose,
                                      PageInfo* firstSelectedPage) {
  if (!m_workspace.canEdit() || tasks.empty()) {
    return false;
  }

  m_interactiveQueue->cancelAndClear();
  m_batchQueue = std::make_unique<ProcessingTaskQueue>();
  for (const auto& [page, task] : tasks) {
    m_batchQueue->addProcessingTask(page, task);
  }

  BackgroundTaskPtr nextTask(m_batchQueue->takeForProcessing());
  if (!nextTask || !m_workspace.beginBatch(purpose)) {
    m_batchQueue.reset();
    return false;
  }

  do {
    m_workerThreadPool->submitTask(nextTask);
    if (!m_workerThreadPool->hasSpareCapacity()) {
      break;
    }
  } while ((nextTask = m_batchQueue->takeForProcessing()));

  if (firstSelectedPage != nullptr) {
    *firstSelectedPage = m_batchQueue->selectedPage();
  }
  return true;
}

PageInfo ProcessingController::stopBatch() {
  if (!m_batchQueue) {
    return PageInfo();
  }
  const PageInfo page(m_batchQueue->selectedPage());
  m_batchQueue->cancelAndClear();
  m_batchQueue.reset();
  m_workspace.endBatch();
  return page;
}

void ProcessingController::refillBatchWorkerPool() {
  do {
    const BackgroundTaskPtr nextTask(m_batchQueue->takeForProcessing());
    if (!nextTask) {
      break;
    }
    m_workerThreadPool->submitTask(nextTask);
  } while (m_workerThreadPool->hasSpareCapacity());
}

void ProcessingController::onTaskResult(const BackgroundTaskPtr& task, const FilterResultPtr& result) {
  // Cancelled or not, we must mark it as finished.
  m_interactiveQueue->processingFinished(task);
  if (m_batchQueue) {
    m_batchQueue->processingFinished(task);
  }

  ImageId interactiveImage;
  const auto interactiveIt = m_interactiveTasks.find(task);
  if (interactiveIt != m_interactiveTasks.end()) {
    interactiveImage = interactiveIt->second;
    m_interactiveTasks.erase(interactiveIt);
  }

  if (task->isCancelled() || m_workspace.inExport()) {
    if (!interactiveImage.isNull()) {
      emit cancelledInteractiveTask(interactiveImage);
    }
    return;
  }

  // Refill the worker pool before GUI updates so worker threads stay busy while thumbnails and
  // widgets refresh (and a UI error cannot stall the pool).
  if (m_workspace.inBatch() && !m_batchQueue->allProcessed()) {
    refillBatchWorkerPool();
  }

  // A task that failed with an exception has no result to show (the error is reported already);
  // a batch goes on with the next pages below.
  if (result) {
    emit resultReady(result);
  }

  if (m_workspace.inBatch()) {
    if (m_batchQueue->allProcessed()) {
      emit batchFinished();
      return;
    }
    if (m_workerThreadPool->hasSpareCapacity()) {
      refillBatchWorkerPool();
    }
    const PageInfo page(m_batchQueue->selectedPage());
    if (!page.isNull()) {
      emit batchPageSelected(page);
    }
  }
}
