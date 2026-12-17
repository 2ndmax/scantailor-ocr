// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProcessingController.h"

#include <QCoreApplication>
#include <QDebug>
#include <cassert>
#include <exception>
#include <utility>

#include "ImageLoadErrors.h"
#include "LoadFileTask.h"
#include "OutOfMemoryHandler.h"
#include "ProcessingTaskQueue.h"

namespace {
void reportFailure(const WorkerThreadPool::Outcome& outcome) {
  if (outcome.outOfMemory) {
    OutOfMemoryHandler::instance().handleOutOfMemorySituation();
  } else if (outcome.exception) {
    try {
      std::rethrow_exception(outcome.exception);
    } catch (const std::exception& e) {
      // Page tasks catch their own errors (see LoadFileTask), so this is a last resort,
      // which keeps the program alive instead of terminating it.
      const QString detail = QString::fromUtf8(e.what());
      qCritical().noquote() << "Unexpected error in background task:" << detail;
      ImageLoadErrorReporter::instance().reportProcessingFailure(
          QString(), 0, QStringList(LoadFileTask::unexpectedErrorReason(detail)));
    } catch (...) {
      // An exception leaving a thread of the pool would terminate the program.
      qCritical().noquote() << "Unexpected error in background task.";
      ImageLoadErrorReporter::instance().reportProcessingFailure(
          QString(), 0, QStringList(QCoreApplication::translate("LoadFileTask", "Unknown error.")));
    }
  }
}
}  // namespace

ProcessingController::ProcessingController(WorkspaceState& workspace, QObject* parent)
    : QObject(parent), m_workspace(workspace) {}

ProcessingController::~ProcessingController() {
  shutdown();
}

void ProcessingController::shutdown() {
  cancelAll();
  m_pool.wait();
}

void ProcessingController::cancelInteractive() {
  if (m_interactiveTask) {
    m_interactiveTask->cancel();
    m_interactiveTask.reset();
  }
}

void ProcessingController::cancelAll() {
  cancelInteractive();
  if (m_batchQueue) {
    m_batchQueue->cancelAndClear();
  }
}

void ProcessingController::cancelPages(const std::set<PageId>& pages) {
  if (m_interactiveTask && pages.count(m_interactivePage)) {
    cancelInteractive();
  }
  if (m_batchQueue) {
    m_batchQueue->cancelAndRemove(pages);
  }
}

void ProcessingController::submitInteractive(const PageInfo& page, const BackgroundTaskPtr& task) {
  assert(!m_workspace.inBatch());
  cancelInteractive();
  m_interactivePage = page.id();
  m_interactiveTask = task;
  submitTask(task, page.imageId());
}

void ProcessingController::submitTask(const BackgroundTaskPtr& task, const ImageId& interactiveImage) {
  // A change in the GUI settings takes effect with the next task.
  m_pool.refreshThreadLimit();
  m_pool.submit(task, [this, task, interactiveImage](WorkerThreadPool::Outcome outcome) {
    reportFailure(outcome);
    QMetaObject::invokeMethod(
        this,
        [this, task, interactiveImage, result = std::move(outcome.result)] {
          onTaskResult(task, result, interactiveImage);
        },
        Qt::QueuedConnection);
  });
}

bool ProcessingController::startBatch(const std::vector<std::pair<PageInfo, BackgroundTaskPtr>>& tasks,
                                      WorkspaceState::BatchPurpose purpose,
                                      PageInfo* firstSelectedPage) {
  if (!m_workspace.canEdit() || tasks.empty()) {
    return false;
  }

  cancelInteractive();
  m_batchQueue = std::make_unique<ProcessingTaskQueue>();
  for (const auto& [page, task] : tasks) {
    m_batchQueue->addProcessingTask(page, task);
  }

  if (!tasks.front().second || !m_workspace.beginBatch(purpose)) {
    m_batchQueue.reset();
    return false;
  }

  refillBatchWorkerPool();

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
    submitTask(nextTask);
  } while (m_pool.hasSpareCapacity());
}

void ProcessingController::onTaskResult(const BackgroundTaskPtr& task,
                                        const FilterResultPtr& result,
                                        const ImageId& interactiveImage) {
  // An older cancelled task may report back after a newer task has started.
  if (task == m_interactiveTask) {
    m_interactiveTask.reset();
  }
  if (m_batchQueue) {
    m_batchQueue->processingFinished(task);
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
    if (m_pool.hasSpareCapacity()) {
      refillBatchWorkerPool();
    }
    const PageInfo page(m_batchQueue->selectedPage());
    if (!page.isNull()) {
      emit batchPageSelected(page);
    }
  }
}
