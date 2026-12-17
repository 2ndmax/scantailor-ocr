// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_WORKERTHREADPOOL_H_
#define SCANTAILOR_CORE_WORKERTHREADPOOL_H_

#include <QThreadPool>
#include <atomic>
#include <exception>
#include <functional>

#include "BackgroundTask.h"

/** Runs page tasks without depending on an event loop or a particular error reporting policy. */
class WorkerThreadPool {
 public:
  struct Outcome {
    FilterResultPtr result;
    std::exception_ptr exception;
    bool outOfMemory = false;
  };

  WorkerThreadPool();
  void refreshThreadLimit();
  int threadLimit() const { return m_pool.maxThreadCount(); }
  bool hasSpareCapacity() const { return m_pool.activeThreadCount() < threadLimit(); }

  /** Called once on the worker thread, even for skipped tasks. Captured references must outlive the pool. */
  void submit(BackgroundTaskPtr task, std::function<void(Outcome)> completed);
  /** Skip queued tasks but allow running tasks to finish writing their files. */
  void stop() { m_stopping = true; }
  bool stopping() const { return m_stopping; }
  void wait() { m_pool.waitForDone(); }

 private:
  std::atomic<bool> m_stopping{false};
  QThreadPool m_pool;  // Destroyed first, joining workers before the stop flag goes away.
};

#endif  // SCANTAILOR_CORE_WORKERTHREADPOOL_H_
