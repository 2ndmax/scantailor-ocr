// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_SPLIT_TASKRESULT_H_
#define SCANTAILOR_PAGE_SPLIT_TASKRESULT_H_

#include <QImage>
#include <memory>

#include "Filter.h"
#include "PageViewResult.h"
#include "PageInfo.h"
#include "Params.h"

class ProjectPages;

namespace page_split {

/**
 * A page processed by this step, for FilterUi to show.
 */
class TaskResult : public PageViewResult {
 public:
  TaskResult(std::shared_ptr<Filter> filter,
             std::shared_ptr<ProjectPages> pages,
             std::unique_ptr<DebugImages> dbgImg,
             const QImage& image,
             const PageInfo& pageInfo,
             const ImageTransformation& xform,
             const Params& params,
             bool autoLayout)
      : PageViewResult(std::move(filter), pageInfo.id(), std::move(dbgImg), image, xform),
        m_pages(std::move(pages)),
        m_pageInfo(pageInfo),
        m_params(params),
        m_autoLayout(autoLayout) {}

  const std::shared_ptr<ProjectPages>& pages() const { return m_pages; }
  const PageInfo& pageInfo() const { return m_pageInfo; }
  const Params& params() const { return m_params; }

  bool autoLayout() const { return m_autoLayout; }

 private:
  std::shared_ptr<ProjectPages> m_pages;
  PageInfo m_pageInfo;
  Params m_params;
  bool m_autoLayout;
};
}  // namespace page_split
#endif  // ifndef SCANTAILOR_PAGE_SPLIT_TASKRESULT_H_
