// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "WorkerThreadPool.h"

#include <new>
#include <utility>

#include "ThreadBudget.h"

WorkerThreadPool::WorkerThreadPool() {
  refreshThreadLimit();
}

void WorkerThreadPool::refreshThreadLimit() {
  m_pool.setMaxThreadCount(ThreadBudget::maxThreads());
}

void WorkerThreadPool::submit(BackgroundTaskPtr task, std::function<void(Outcome)> completed) {
  m_pool.start([this, task = std::move(task), completed = std::move(completed)] {
    const ThreadBudget::TaskScope taskScope;
    Outcome outcome;
    if (!stopping() && !task->isCancelled()) {
      try {
        outcome.result = (*task)();
      } catch (const std::bad_alloc&) {
        outcome.outOfMemory = true;
      } catch (...) {
        outcome.exception = std::current_exception();
      }
    }
    completed(std::move(outcome));
  });
}
