// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_SELECT_CONTENT_TASK_H_
#define SCANTAILOR_SELECT_CONTENT_TASK_H_

#include <QRectF>
#include <memory>

#include "DetectionOptions.h"
#include "FilterResult.h"

class AbstractFilter;
class FilterData;
class PageId;
class TaskStatus;

namespace select_content {
class Settings;

struct StepResult {
  FilterResultPtr result;
  QRectF pageRect;
  QRectF contentRect;
};

StepResult process(const TaskStatus& status,
                   const FilterData& data,
                   const PageId& pageId,
                   const std::shared_ptr<Settings>& settings,
                   const DetectionOptions& detectionOptions,
                   std::shared_ptr<AbstractFilter> filter,
                   StepMode mode,
                   bool debug);
}  // namespace select_content
#endif  // ifndef SCANTAILOR_SELECT_CONTENT_TASK_H_
