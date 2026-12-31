// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageProcessor.h"

#include "FilterData.h"
#include "ProcessingStep.h"
#include "TaskStatus.h"
#include "filters/fix_orientation/Task.h"
#include "filters/output/Task.h"
#include "filters/page_layout/Task.h"
#include "filters/page_split/Task.h"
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
