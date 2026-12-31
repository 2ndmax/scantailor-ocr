// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_SPLIT_TASK_H_
#define SCANTAILOR_PAGE_SPLIT_TASK_H_

#include <memory>

#include "FilterResult.h"
#include "PageLayout.h"

class AbstractFilter;
class FilterData;
class PageInfo;
class ProjectPages;
class TaskStatus;

namespace page_split {
class Settings;

struct StepResult {
  FilterResultPtr result;
  PageLayout layout;
};

StepResult process(const TaskStatus& status,
                   FilterData& data,
                   const PageInfo& pageInfo,
                   const std::shared_ptr<Settings>& settings,
                   const std::shared_ptr<ProjectPages>& pages,
                   std::shared_ptr<AbstractFilter> filter,
                   StepMode mode,
                   bool debug);
}  // namespace page_split
#endif  // ifndef SCANTAILOR_PAGE_SPLIT_TASK_H_
