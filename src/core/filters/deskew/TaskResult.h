// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_TASKRESULT_H_
#define SCANTAILOR_DESKEW_TASKRESULT_H_

#include <QImage>
#include <memory>

#include "Filter.h"
#include "PageViewResult.h"
#include "UiData.h"

namespace deskew {

/**
 * A page processed by this step, for FilterUi to show.
 */
class TaskResult : public PageViewResult {
 public:
  TaskResult(std::shared_ptr<Filter> filter,
             std::unique_ptr<DebugImages> dbgImg,
             const QImage& image,
             const PageId& pageId,
             const ImageTransformation& xform,
             const UiData& uiData)
      : PageViewResult(std::move(filter), pageId, std::move(dbgImg), image, xform), m_uiData(uiData) {}

  const UiData& uiData() const { return m_uiData; }

 private:
  UiData m_uiData;
};
}  // namespace deskew
#endif  // ifndef SCANTAILOR_DESKEW_TASKRESULT_H_
