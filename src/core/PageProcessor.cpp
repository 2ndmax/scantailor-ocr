// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageProcessor.h"

#include "FilterData.h"
#include "ProcessingStep.h"
#include "TaskStatus.h"
#include "filters/fix_orientation/Task.h"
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
  result = page_split::process(status, data, job.page, job.pageSplitSettings, job.pageSplitPages, job.targetFilter,
                               splitMode, job.debug);
  if (splitMode != StepMode::CONTINUE) {
    return result;
  }

  const StepMode deskewMode = stepModeFor(processing::DESKEW, job);
  result = deskew::process(status, data, job.page.id(), job.deskewSettings, job.deskewImageSettings, job.deskew,
                           job.targetFilter, deskewMode, job.debug);
  if (deskewMode != StepMode::CONTINUE) {
    return result;
  }

  return job.remainingChain->process(status, data);
}
