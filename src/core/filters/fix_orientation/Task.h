// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FIX_ORIENTATION_TASK_H_
#define SCANTAILOR_FIX_ORIENTATION_TASK_H_

#include <memory>

#include "FilterResult.h"

class AbstractFilter;
class FilterData;
class ImageSettings;
class PageId;
class TaskStatus;

namespace fix_orientation {
class Settings;

FilterResultPtr process(const TaskStatus& status,
                        FilterData& data,
                        const PageId& pageId,
                        const std::shared_ptr<Settings>& settings,
                        const std::shared_ptr<ImageSettings>& imageSettings,
                        std::shared_ptr<AbstractFilter> filter,
                        StepMode mode);
}  // namespace fix_orientation
#endif  // ifndef SCANTAILOR_FIX_ORIENTATION_TASK_H_
