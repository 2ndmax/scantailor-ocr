// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_TASK_H_
#define SCANTAILOR_PAGE_LAYOUT_TASK_H_

#include <QPolygonF>
#include <memory>

#include "FilterResult.h"

class AbstractFilter;
class FilterData;
class PageId;
class QRectF;
class TaskStatus;

namespace page_layout {
class Settings;

struct StepResult {
  FilterResultPtr result;
  QPolygonF contentRectPhys;
};

StepResult process(const TaskStatus& status,
                   FilterData& data,
                   const PageId& pageId,
                   const QRectF& pageRect,
                   const QRectF& contentRect,
                   const std::shared_ptr<Settings>& settings,
                   std::shared_ptr<AbstractFilter> filter,
                   StepMode mode,
                   bool debug);
}  // namespace page_layout
#endif  // ifndef SCANTAILOR_PAGE_LAYOUT_TASK_H_
