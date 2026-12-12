// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_SELECT_CONTENT_TASKRESULT_H_
#define SCANTAILOR_SELECT_CONTENT_TASKRESULT_H_

#include <QImage>
#include <memory>

#include "ContentMask.h"
#include "Filter.h"
#include "PageViewResult.h"
#include "UiData.h"

namespace select_content {

/**
 * A page processed by this step, for FilterUi to show.
 */
class TaskResult : public PageViewResult {
 public:
  TaskResult(std::shared_ptr<Filter> filter,
             const PageId& pageId,
             std::unique_ptr<DebugImages> dbg,
             const QImage& image,
             const ImageTransformation& xform,
             const ContentMask& contentMask,
             const UiData& uiData)
      : PageViewResult(std::move(filter), pageId, std::move(dbg), image, xform),
        m_contentMask(contentMask),
        m_uiData(uiData) {}

  const ContentMask& contentMask() const { return m_contentMask; }
  const UiData& uiData() const { return m_uiData; }

 private:
  ContentMask m_contentMask;
  UiData m_uiData;
};
}  // namespace select_content
#endif  // ifndef SCANTAILOR_SELECT_CONTENT_TASKRESULT_H_
