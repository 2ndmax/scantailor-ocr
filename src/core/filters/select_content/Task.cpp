// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Task.h"
#include "PhysSizeCalc.h"
#include "TaskResult.h"

#include <utility>

#include "ContentBoxFinder.h"
#include "DebugImagesImpl.h"
#include "Dpm.h"
#include "FilterData.h"
#include "PageFinder.h"
#include "PageResult.h"
#include "Settings.h"
#include "TaskStatus.h"

namespace select_content {
StepResult process(const TaskStatus& status,
                   const FilterData& data,
                   const PageId& pageId,
                   const std::shared_ptr<Settings>& settings,
                   const DetectionOptions& detectionOptions,
                   std::shared_ptr<AbstractFilter> filter,
                   const StepMode mode,
                   const bool debug) {
  status.throwIfCancelled();

  std::unique_ptr<DebugImages> dbg;
  if ((mode == StepMode::INTERACTIVE_END) && debug) {
    dbg = std::make_unique<DebugImagesImpl>();
  }

  std::unique_ptr<Params> params(settings->getPageParams(pageId));
  Dependencies deps
      = (params) ? Dependencies(data.xform().resultingPreCropArea(), params->contentDetectionMode(),
                                params->pageDetectionMode(), params->isFineTuningEnabled(), params->detectionOptions())
                 : Dependencies(data.xform().resultingPreCropArea());

  Params newParams(deps);
  if (params) {
    newParams = *params;
    newParams.setDependencies(deps);
  }

  const PhysSizeCalc physSizeCalc(data.xform());

  bool needUpdateContentBox = !params;
  bool needUpdatePageBox = !params;
  if (!params || !deps.compatibleWith(params->dependencies(), &needUpdateContentBox, &needUpdatePageBox)) {
    QRectF pageRect(newParams.pageRect());
    QRectF contentRect(newParams.contentRect());

    if (needUpdatePageBox) {
      const QRectF oldPageRect(pageRect);

      if (newParams.pageDetectionMode() == MODE_AUTO) {
        pageRect = PageFinder::findPageBox(status, data, newParams.isFineTuningEnabled(), settings->pageDetectionBox(),
                                           settings->pageDetectionTolerance(), dbg.get());
      } else if (newParams.pageDetectionMode() == MODE_DISABLED) {
        pageRect = data.xform().resultingRect();
      } else if (!params || params->dependencies().rotatedPageOutline().empty()) {
        // A manual page box from the start values only has a size yet (the page was never
        // processed here): it goes into the middle of the page, not into its top left corner.
        pageRect.moveCenter(data.xform().resultingRect().center());
      }

      if (!data.xform().resultingRect().intersected(pageRect).isValid()) {
        pageRect = data.xform().resultingRect();
      }
      // A manual page box larger than the page, or from a larger page outline (e.g. before
      // the split line moved), must not reach out of the image.
      pageRect = pageRect.intersected(data.xform().resultingRect());

      // When offcut/page outline changes, keep manual content aligned with page motion (issue #90).
      // It moves with the center of the page, by intent: content usually sits in the middle, and the
      // box keeps its size; what no longer fits the page is cut off.
      if (newParams.contentDetectionMode() == MODE_MANUAL && contentRect.isValid() && oldPageRect.isValid()
          && pageRect.isValid()) {
        contentRect.translate(pageRect.center() - oldPageRect.center());
        contentRect &= pageRect;
        if (!contentRect.isValid()) {
          needUpdateContentBox = true;
        }
      } else if (contentRect.isValid() && (contentRect.intersected(pageRect) != contentRect)) {
        if (newParams.contentDetectionMode() == MODE_MANUAL) {
          contentRect = contentRect.intersected(pageRect);
        } else {
          needUpdateContentBox = true;
        }
      }

      newParams.setPageRect(pageRect);
    }

    if (needUpdateContentBox) {
      if (newParams.contentDetectionMode() == MODE_AUTO) {
        // A page without settings of its own takes the start values of the project and keeps them.
        const DetectionOptions options = newParams.detectionOptions().value_or(detectionOptions);
        contentRect = ContentBoxFinder::findContentBox(status, data, pageRect, options, dbg.get());
        newParams.setDetectionOptions(options);
        deps.setDetectionOptions(options);
        newParams.setDependencies(deps);
      } else if (newParams.contentDetectionMode() == MODE_DISABLED) {
        contentRect = pageRect;
      } else if (newParams.contentDetectionMode() == MODE_MANUAL) {
        if (contentRect.isValid() && pageRect.isValid()) {
          contentRect &= pageRect;
        } else {
          contentRect = QRectF();
        }
      }

      if (contentRect.isValid()) {
        contentRect &= pageRect;
      }
    }
    if (needUpdateContentBox || contentRect.isValid()) {
      newParams.setContentRect(contentRect);
      newParams.setContentSizeMM(physSizeCalc.sizeMM(contentRect));
    }
  }

  settings->setPageParams(pageId, newParams);

  status.throwIfCancelled();

  if (mode == StepMode::CONTINUE) {
    return {nullptr, newParams.pageRect(), newParams.contentRect()};
  }
  if (mode == StepMode::BATCH_END) {
    return {std::make_shared<PageResult>(std::move(filter), pageId), {}, {}};
  }
  return {std::make_shared<TaskResult>(std::move(filter), pageId, std::move(dbg), data.origImage(), data.xform(),
                                       ContentMask(data.grayImageBlackOnWhite(), data.xform(), status), newParams),
          {},
          {}};
}
}  // namespace select_content
