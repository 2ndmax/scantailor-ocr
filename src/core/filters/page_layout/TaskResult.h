// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_TASKRESULT_H_
#define SCANTAILOR_PAGE_LAYOUT_TASKRESULT_H_

#include <QImage>
#include <QRectF>
#include <memory>

#include "ContentMask.h"
#include "PageViewResult.h"

namespace page_layout {
class Settings;

/**
 * A page processed by this step, for FilterUi to show.
 */
class TaskResult : public PageViewResult {
 public:
  TaskResult(std::shared_ptr<AbstractFilter> filter,
             std::shared_ptr<Settings> settings,
             std::unique_ptr<DebugImages> dbg,
             const PageId& pageId,
             const QImage& image,
             const ImageTransformation& xform,
             const ContentMask& contentMask,
             const QRectF& adaptedContentRect,
             bool aggSizeChanged)
      : PageViewResult(std::move(filter),
                       pageId,
                       std::move(dbg),
                       image,
                       xform,
                       aggSizeChanged ? ALL_THUMBNAILS : PAGE_THUMBNAIL),
        m_settings(std::move(settings)),
        m_contentMask(contentMask),
        m_adaptedContentRect(adaptedContentRect) {}

  const std::shared_ptr<Settings>& settings() const { return m_settings; }
  const ContentMask& contentMask() const { return m_contentMask; }
  const QRectF& adaptedContentRect() const { return m_adaptedContentRect; }
  bool aggSizeChanged() const { return redrawAllThumbnails(); }

 private:
  std::shared_ptr<Settings> m_settings;
  ContentMask m_contentMask;
  QRectF m_adaptedContentRect;
};
}  // namespace page_layout
#endif  // ifndef SCANTAILOR_PAGE_LAYOUT_TASKRESULT_H_
