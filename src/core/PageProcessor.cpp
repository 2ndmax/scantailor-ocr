// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageProcessor.h"

#include <QPoint>
#include <QRect>
#include <optional>
#include <utility>
#include <vector>

#include "Dpm.h"
#include "FilterData.h"
#include "ImageLoadErrors.h"
#include "ImageMetadata.h"
#include "ImageMetadataLoader.h"
#include "PageResult.h"
#include "ProcessingStep.h"
#include "ProjectPages.h"
#include "TaskStatus.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/fix_orientation/Task.h"
#include "filters/fix_orientation/Utils.h"
#include "filters/output/Task.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_layout/Task.h"
#include "filters/page_layout/Utils.h"
#include "filters/page_split/Settings.h"
#include "filters/page_split/Task.h"
#include "filters/page_split/Utils.h"
#include "filters/select_content/Params.h"
#include "filters/select_content/Settings.h"
#include "filters/select_content/Task.h"

namespace {
StepMode stepModeFor(const int stepIdx, const PageJob& job) {
  if (job.lastFilterIdx > stepIdx) {
    return StepMode::CONTINUE;
  }
  return job.batch ? StepMode::BATCH_END : StepMode::INTERACTIVE_END;
}
}  // namespace

FilterResultPtr processPage(const TaskStatus& status, const PageJob& job, FilterData data) {
  const StepMode orientMode = stepModeFor(processing::FIX_ORIENTATION, job);
  FilterResultPtr result = fix_orientation::process(status, data, job.page.id(), job.fixOrientationSettings,
                                                    job.fixOrientationImageSettings, job.targetFilter, orientMode);
  if (orientMode != StepMode::CONTINUE) {
    return result;
  }

  const StepMode splitMode = stepModeFor(processing::SPLIT_PAGES, job);
  const page_split::StepResult split = page_split::process(status, data, job.page, job.pageSplitSettings,
                                                           job.pageSplitPages, job.targetFilter, splitMode, job.debug);
  if (splitMode != StepMode::CONTINUE) {
    return split.result;
  }

  return processFromDeskew(status, job, std::move(data));
}

FilterResultPtr processFromDeskew(const TaskStatus& status, const PageJob& job, FilterData data) {
  const StepMode deskewMode = stepModeFor(processing::DESKEW, job);
  FilterResultPtr result = deskew::process(status, data, job.page.id(), job.deskewSettings, job.deskewImageSettings,
                                           job.deskew, job.targetFilter, deskewMode, job.debug);
  if (deskewMode != StepMode::CONTINUE) {
    return result;
  }

  const StepMode contentMode = stepModeFor(processing::SELECT_CONTENT, job);
  const select_content::StepResult content
      = select_content::process(status, data, job.page.id(), job.selectContentSettings, job.selectContentDetection,
                                job.targetFilter, contentMode, job.debug);
  if (contentMode != StepMode::CONTINUE) {
    return content.result;
  }

  const StepMode layoutMode = stepModeFor(processing::MARGINS, job);
  const page_layout::StepResult layout
      = page_layout::process(status, data, job.page.id(), content.pageRect, content.contentRect, job.pageLayoutSettings,
                             job.targetFilter, layoutMode, job.debug);
  if (layoutMode != StepMode::CONTINUE) {
    return layout.result;
  }

  return output::process(status, data, layout.contentRectPhys, job.page.id(), *job.output, job.thumbnailCache,
                         job.targetFilter, job.batch, job.debug);
}

bool verifySourceHeaderMatchesMetadata(const ImageId& imageId, const ImageMetadata& expected) {
  if (!expected.size().isValid() || expected.size().isEmpty()) {
    return false;
  }
  const int pageIdx = imageId.zeroBasedPage();
  if (pageIdx < 0) {
    return false;
  }
  std::vector<ImageMetadata> pages;
  ImageMetadataLoader::Status loadStatus = ImageMetadataLoader::GENERIC_ERROR;
  {
    // Suppress capture so fallbacks report errors cleanly from LoadFileTask::loadImage().
    ImageLoadErrorCapture capture;
    loadStatus = ImageMetadataLoader::load(imageId.filePath(),
                                           [&](const ImageMetadata& metadata) { pages.push_back(metadata); });
  }
  if ((loadStatus != ImageMetadataLoader::LOADED) || (static_cast<size_t>(pageIdx) >= pages.size())) {
    return false;
  }
  return pages[static_cast<size_t>(pageIdx)].size() == expected.size();
}

std::optional<CachedSplitResult> tryProcessSplitCached(const TaskStatus& status, const PageJob& job) {
  if (!job.batch) {
    return std::nullopt;
  }
  status.throwIfCancelled();

  const ImageId imageId = job.page.imageId();
  const std::unique_ptr<ImageSettings::PageParams> fixOrientParams
      = job.fixOrientationImageSettings->getAnyPageParams(imageId);
  if (!fixOrientParams) {
    return std::nullopt;
  }

  ImageTransformation xform(QRect(QPoint(0, 0), job.page.metadata().size()), Dpm(job.page.metadata().dpi()));
  fix_orientation::Utils::applyRotationAndTrim(xform, job.fixOrientationSettings->getRotationFor(imageId),
                                               job.fixOrientationSettings->getTrim(imageId));

  const page_split::Settings::Record record(job.pageSplitSettings->getPageRecord(imageId));
  const page_split::Dependencies deps(job.page.metadata().size(), xform.preRotation(), xform.origPreCropArea(),
                                      record.combinedLayoutType());
  const auto stored = page_split::Utils::resolveStoredLayout(record, deps, xform);
  const page_split::Params* params = record.params();
  if (!params || !stored.layout || stored.updateLayoutType || !params->dependencies().hasPreCropArea()) {
    return std::nullopt;
  }

  if (!job.fixOrientationImageSettings->getPageParams(job.page.id())) {
    job.fixOrientationImageSettings->setPageParams(job.page.id(), *fixOrientParams);
  }
  job.pageSplitPages->setLayoutTypeFor(imageId, page_split::Utils::toPageLayoutType(*stored.layout));
  return CachedSplitResult{std::make_shared<PageResult>(job.targetFilter, job.page.id()), *stored.layout, xform,
                           *fixOrientParams};
}

std::optional<FilterResultPtr> tryProcessFromDeskewCached(const TaskStatus& status,
                                                          const PageJob& job,
                                                          ImageTransformation xform) {
  if (!job.batch) {
    return std::nullopt;
  }
  status.throwIfCancelled();

  const PageId pageId = job.page.id();
  const deskew::Dependencies deskewDeps(xform.preCropArea(), xform.preRotation());
  const std::unique_ptr<deskew::Params> deskewParams(job.deskewSettings->getPageParams(pageId));
  const std::unique_ptr<ImageSettings::PageParams> deskewImgParams(job.deskewImageSettings->getPageParams(pageId));
  if (!deskewParams || !deskewDeps.matches(deskewParams->dependencies()) || deskewParams->needsRemeasure(deskewDeps)
      || !deskewImgParams) {
    return std::nullopt;
  }
  xform.setDeskew(deskewParams->deskewAngle(), deskewParams->obliqueAngle());
  if (job.lastFilterIdx == processing::DESKEW) {
    return std::make_shared<PageResult>(job.targetFilter, pageId);
  }

  const std::unique_ptr<select_content::Params> scParams(job.selectContentSettings->getPageParams(pageId));
  if (!scParams) {
    return std::nullopt;
  }
  const select_content::Dependencies scDeps(xform.resultingPreCropArea(), scParams->contentDetectionMode(),
                                            scParams->pageDetectionMode(), scParams->isFineTuningEnabled(),
                                            scParams->detectionOptions());
  bool needUpdateContentBox = false;
  bool needUpdatePageBox = false;
  if (!scDeps.compatibleWith(scParams->dependencies(), &needUpdateContentBox, &needUpdatePageBox)
      || needUpdateContentBox || needUpdatePageBox) {
    return std::nullopt;
  }
  select_content::Params updatedScParams(*scParams);
  updatedScParams.setDependencies(scDeps);
  job.selectContentSettings->setPageParams(pageId, updatedScParams);
  if (job.lastFilterIdx == processing::SELECT_CONTENT) {
    return std::make_shared<PageResult>(job.targetFilter, pageId);
  }

  const QRectF pageRect = updatedScParams.pageRect();
  const QRectF contentRect = updatedScParams.contentRect();
  const QSizeF contentSizeMm(page_layout::Utils::calcRectSizeMM(xform, contentRect));
  const std::optional<Margins> autoMargins
      = job.pageLayoutSettings->isPageAutoMarginsEnabled(pageId)
            ? std::optional<Margins>(page_layout::Utils::calcMarginsMM(xform, pageRect, contentRect))
            : std::nullopt;
  QSizeF aggHardSizeBefore;
  QSizeF aggHardSizeAfter;
  const page_layout::Params layoutParams(job.pageLayoutSettings->updateContentSizeAndGetParams(
      pageId, pageRect, contentRect, contentSizeMm, &aggHardSizeBefore, &aggHardSizeAfter,
      autoMargins ? &*autoMargins : nullptr));
  if (job.lastFilterIdx == processing::MARGINS) {
    return std::make_shared<PageResult>(
        job.targetFilter, pageId,
        aggHardSizeBefore != aggHardSizeAfter ? PageResult::ALL_THUMBNAILS : PageResult::PAGE_THUMBNAIL);
  }

  const QPolygonF contentRectPhys(page_layout::Utils::applyPageLayout(
      xform, contentRect, layoutParams, aggHardSizeAfter, job.pageLayoutSettings->outputSizeOptions()));
  if (!output::isUpToDate(xform, contentRectPhys, pageId, *job.output)) {
    return std::nullopt;
  }
  return std::make_shared<PageResult>(job.targetFilter, pageId);
}

std::optional<FilterResultPtr> tryProcessPageCached(const TaskStatus& status, const PageJob& job) {
  if (!job.batch) {
    return std::nullopt;
  }
  status.throwIfCancelled();

  if (job.lastFilterIdx == processing::FIX_ORIENTATION) {
    const ImageId imageId = job.page.imageId();
    const std::unique_ptr<ImageSettings::PageParams> fixOrientParams
        = job.fixOrientationImageSettings->getAnyPageParams(imageId);
    if (!fixOrientParams) {
      return std::nullopt;
    }
    if (!job.fixOrientationImageSettings->getPageParams(job.page.id())) {
      job.fixOrientationImageSettings->setPageParams(job.page.id(), *fixOrientParams);
    }
    return std::make_shared<PageResult>(job.targetFilter, PageId(imageId));
  }

  const std::optional<CachedSplitResult> split = tryProcessSplitCached(status, job);
  if (!split) {
    return std::nullopt;
  }
  if (job.lastFilterIdx == processing::SPLIT_PAGES) {
    return split->result;
  }

  ImageTransformation subXform(split->orientedXform);
  page_split::Utils::applyPageSplit(subXform, split->layout, job.page.id().subPage());
  return tryProcessFromDeskewCached(status, job, std::move(subXform));
}
