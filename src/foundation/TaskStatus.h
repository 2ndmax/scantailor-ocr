// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_TASKSTATUS_H_
#define SCANTAILOR_FOUNDATION_TASKSTATUS_H_

#include <atomic>
#include <exception>

#include "NonCopyable.h"

class TaskStatus {
  DECLARE_NON_COPYABLE(TaskStatus)

 public:
  TaskStatus() = default;

  virtual ~TaskStatus() = default;

  virtual void cancel() = 0;

  virtual bool isCancelled() const = 0;

  virtual void throwIfCancelled() const = 0;
};

class CancelToken final : public TaskStatus {
 public:
  struct Cancelled final : std::exception {
    const char* what() const noexcept override { return "Task canceled."; }
  };

  void cancel() override { m_cancelled.store(true, std::memory_order_relaxed); }

  bool isCancelled() const override { return m_cancelled.load(std::memory_order_relaxed); }

  void throwIfCancelled() const override {
    if (isCancelled()) {
      throw Cancelled();
    }
  }

 private:
  std::atomic<bool> m_cancelled{false};
};

#endif
