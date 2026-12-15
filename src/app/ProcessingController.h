// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_PROCESSINGCONTROLLER_H_
#define SCANTAILOR_APP_PROCESSINGCONTROLLER_H_

#include <QObject>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "BackgroundTask.h"
#include "FilterResult.h"
#include "ImageId.h"
#include "NonCopyable.h"
#include "PageId.h"
#include "PageInfo.h"

class ProcessingTaskQueue;
class WorkerThreadPool;

/**
 * Coordinates interactive and batch background processing queues and worker pool execution
 * on behalf of MainWindow.
 */
class ProcessingController : public QObject {
  DECLARE_NON_COPYABLE(ProcessingController)
  Q_OBJECT

 public:
  explicit ProcessingController(QObject* parent = nullptr);

  ~ProcessingController() override;

  void shutdown();

  bool isBatchInProgress() const { return m_batchQueue != nullptr; }

  void setSuppressResults(bool suppress) { m_suppressResults = suppress; }

  void cancelInteractive();

  void cancelAll();

  void cancelPages(const std::set<PageId>& pages);

  void submitInteractive(const PageInfo& page, const BackgroundTaskPtr& task);

  bool startBatch(const std::vector<std::pair<PageInfo, BackgroundTaskPtr>>& tasks,
                  PageInfo* firstSelectedPage = nullptr);

  PageInfo stopBatch();

 signals:
  void cancelledInteractiveTask(const ImageId& imageId);

  void resultReady(const FilterResultPtr& result);

  void batchPageSelected(const PageInfo& page);

  void batchFinished();

 private slots:
  void onTaskResult(const BackgroundTaskPtr& task, const FilterResultPtr& result);

 private:
  void refillBatchWorkerPool();

  std::unique_ptr<WorkerThreadPool> m_workerThreadPool;
  std::unique_ptr<ProcessingTaskQueue> m_batchQueue;
  std::unique_ptr<ProcessingTaskQueue> m_interactiveQueue;
  // Interactive tasks until their result arrives, with the image they process.
  std::map<BackgroundTaskPtr, ImageId> m_interactiveTasks;
  bool m_suppressResults = false;
};

#endif  // SCANTAILOR_APP_PROCESSINGCONTROLLER_H_
