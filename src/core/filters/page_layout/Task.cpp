// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Task.h"
#include "TaskResult.h"

#include <optional>
#include <utility>

#include "DebugImagesImpl.h"
#include "Dpm.h"
#include "FilterData.h"
#include "PageResult.h"
#include "Params.h"
#include "Settings.h"
#include "TaskStatus.h"
#include "Utils.h"

using namespace imageproc;

namespace page_layout {
StepResult process(const TaskStatus& status,
                   FilterData& data,
                   const PageId& pageId,
                   const QRectF& pageRect,
                   const QRectF& contentRect,
                   const std::shared_ptr<Settings>& settings,
                   std::shared_ptr<AbstractFilter> filter,
                   const StepMode mode,
                   const bool debug) {
  status.throwIfCancelled();

  std::unique_ptr<DebugImages> dbg;
  if ((mode == StepMode::INTERACTIVE_END) && debug) {
    dbg = std::make_unique<DebugImagesImpl>();
  }

  const QSizeF contentSizeMm(Utils::calcRectSizeMM(data.xform(), contentRect));

  const std::optional<Margins> autoMargins
      = settings->isPageAutoMarginsEnabled(pageId)
            ? std::optional<Margins>(Utils::calcMarginsMM(data.xform(), pageRect, contentRect))
            : std::nullopt;

  QSizeF aggHardSizeBefore;
  QSizeF aggHardSizeAfter;
  const Params params(settings->updateContentSizeAndGetParams(pageId, pageRect, contentRect, contentSizeMm,
                                                              &aggHardSizeBefore, &aggHardSizeAfter,
                                                              autoMargins ? &*autoMargins : nullptr));

  const QRectF adaptedContentRect(Utils::adaptContentRect(data.xform(), contentRect));

  if (mode == StepMode::CONTINUE) {
    const QPolygonF contentRectPhys(data.xform().transformBack().map(adaptedContentRect));
    double scaleFactor = 1.0;
    const QPolygonF pageRectPhys(Utils::calcPageRectPhys(data.xform(), contentRectPhys, params, aggHardSizeAfter,
                                                         settings->outputSizeOptions(), &scaleFactor));

    ImageTransformation newXform(data.xform());
    newXform.setPostCropArea(Utils::shiftToRoundedOrigin(newXform.transform().map(pageRectPhys)));
    if (scaleFactor != 1.0) {
      newXform.setPostScaleFactor(scaleFactor);
    }
    data.setXform(newXform);
    return {nullptr, contentRectPhys};
  }
  if (mode == StepMode::BATCH_END) {
    return {std::make_shared<PageResult>(
                std::move(filter), pageId,
                aggHardSizeBefore != aggHardSizeAfter ? PageResult::ALL_THUMBNAILS : PageResult::PAGE_THUMBNAIL),
            {}};
  }
  const ContentMask contentMask(data.grayImageBlackOnWhite(), data.xform(), status);
  if (dbg) {
    dbg->add(contentMask.image(), "content_mask");
  }

  return {
      std::make_shared<TaskResult>(std::move(filter), settings, std::move(dbg), pageId, data.origImage(), data.xform(),
                                   contentMask, adaptedContentRect, aggHardSizeBefore != aggHardSizeAfter),
      {}};
}
}  // namespace page_layout
