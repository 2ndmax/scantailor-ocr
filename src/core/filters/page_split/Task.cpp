// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Task.h"

#include <utility>

#include "DebugImagesImpl.h"
#include "FilterData.h"
#include "PageInfo.h"
#include "PageLayoutEstimator.h"
#include "PageResult.h"
#include "ProjectPages.h"
#include "Settings.h"
#include "TaskResult.h"
#include "TaskStatus.h"
#include "Utils.h"

namespace page_split {
namespace {
/**
 * Stores \p origPreCropArea in the dependencies of \p params, which were read from
 * a project file written before the trim was part of them.
 */
void recordPreCropArea(Settings& settings,
                       const ImageId& imageId,
                       const Params& params,
                       const QPolygonF& origPreCropArea) {
  // The split line of such a page is kept (see Dependencies::compatibleWith()), but from
  // now on a change of the trim must be noticed.
  Dependencies deps(params.dependencies());
  deps.setPreCropArea(origPreCropArea);
  Params newParams(params);
  newParams.setDependencies(deps);

  Settings::UpdateAction update;
  update.setParams(newParams);
  settings.updatePage(imageId, update);
}
}  // namespace

FilterResultPtr process(const TaskStatus& status,
                        FilterData& data,
                        const PageInfo& pageInfo,
                        const std::shared_ptr<Settings>& settings,
                        const std::shared_ptr<ProjectPages>& pages,
                        std::shared_ptr<AbstractFilter> filter,
                        const StepMode mode,
                        const bool debug) {
  status.throwIfCancelled();

  std::unique_ptr<DebugImages> dbg;
  if ((mode == StepMode::INTERACTIVE_END) && debug) {
    dbg = std::make_unique<DebugImagesImpl>();
  }

  Settings::Record record(settings->getPageRecord(pageInfo.imageId()));
  Dependencies deps(data.origImage().size(), data.xform().preRotation(), data.xform().origPreCropArea(),
                    record.combinedLayoutType());

  while (true) {
    const Params* const params = record.params();

    const auto stored = Utils::resolveStoredLayout(record, deps, data.xform());
    if (stored.layout && !stored.updateLayoutType) {
      if (!params->dependencies().hasPreCropArea()) {
        recordPreCropArea(*settings, pageInfo.imageId(), *params, deps.preCropArea());
      }
      break;
    }

    PageLayout newLayout;
    AutoManualMode splitLineMode = MODE_AUTO;
    if (stored.layout) {
      newLayout = *stored.layout;
      splitLineMode = params->splitLineMode();
    } else {
      newLayout = PageLayoutEstimator::estimatePageLayout(
          record.combinedLayoutType(), settings->detectionMethod(pageInfo.imageId()), data.grayImage(), data.xform(),
          data.bwThreshold(), dbg.get());
      status.throwIfCancelled();
    }
    const LayoutType newLayoutType = stored.updateLayoutType ? newLayout.toLayoutType() : record.combinedLayoutType();
    deps.setLayoutType(newLayoutType);
    const Params newParams(newLayout, deps, splitLineMode);

    Settings::UpdateAction update;
    update.setLayoutType(newLayoutType);
    update.setParams(newParams);

#ifndef NDEBUG
    {
      Settings::Record updatedRecord(record);
      updatedRecord.update(update);
      assert(!updatedRecord.hasLayoutTypeConflict());
      // This assert effectively verifies that PageLayoutEstimator::estimatePageLayout()
      // returned a layout with of a type consistent with the requested one.
      // If it didn't, it's a bug which will in fact cause a dead loop.
    }
#endif

    bool conflict = false;
    record = settings->conditionalUpdate(pageInfo.imageId(), update, &conflict);
    if (conflict) {
      const Params* const current = record.params();
      if (!current) {
        continue;
      }
      // The competing update won. Use its dependencies with its layout.
      deps = current->dependencies();
    }

    break;
  }

  const PageLayout& layout = record.params()->pageLayout();
  pages->setLayoutTypeFor(pageInfo.imageId(), Utils::toPageLayoutType(layout));

  if (mode == StepMode::CONTINUE) {
    ImageTransformation newXform(data.xform());
    Utils::applyPageSplit(newXform, layout, pageInfo.id().subPage());
    data.setXform(newXform);
    return nullptr;
  }
  if (mode == StepMode::BATCH_END) {
    return std::make_shared<PageResult>(std::move(filter), pageInfo.id());
  }
  return std::make_shared<TaskResult>(std::move(filter), pages, std::move(dbg), data.origImage(), pageInfo,
                                      data.xform(), Params(layout, deps, record.params()->splitLineMode()),
                                      record.combinedLayoutType() == AUTO_LAYOUT_TYPE);
}
}  // namespace page_split
