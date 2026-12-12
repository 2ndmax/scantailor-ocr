// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FIX_ORIENTATION_TASKRESULT_H_
#define SCANTAILOR_FIX_ORIENTATION_TASKRESULT_H_

#include <QImage>
#include <memory>

#include "Filter.h"
#include "PageViewResult.h"
#include "ImageId.h"

namespace fix_orientation {

/**
 * A page processed by this step, for FilterUi to show.
 */
class TaskResult : public PageViewResult {
 public:
  TaskResult(std::shared_ptr<Filter> filter,
             const QImage& image,
             const ImageId& imageId,
             const ImageTransformation& xform)
      : PageViewResult(std::move(filter), PageId(imageId), nullptr, image, xform) {}
};
}  // namespace fix_orientation
#endif  // ifndef SCANTAILOR_FIX_ORIENTATION_TASKRESULT_H_
