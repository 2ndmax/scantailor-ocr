// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageProcessor.h"

#include "FilterData.h"
#include "ProcessingStep.h"
#include "TaskStatus.h"
#include "filters/fix_orientation/Task.h"
#include "filters/page_split/Task.h"

FilterResultPtr processPage(const TaskStatus& status, const PageJob& job, FilterData data) {
  const StepMode orientMode = (job.lastFilterIdx == processing::FIX_ORIENTATION)
                                  ? (job.batch ? StepMode::BATCH_END : StepMode::INTERACTIVE_END)
                                  : StepMode::CONTINUE;
  FilterResultPtr result = fix_orientation::process(status, data, job.page.id(), job.fixOrientationSettings,
                                                    job.fixOrientationImageSettings, job.targetFilter, orientMode);
  if (orientMode != StepMode::CONTINUE) {
    return result;
  }
  return job.remainingChain->process(status, data);
}
