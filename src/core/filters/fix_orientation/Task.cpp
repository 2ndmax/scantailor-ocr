// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Task.h"

#include <QRect>
#include <utility>

#include "FilterData.h"
#include "ImageSettings.h"
#include "PageResult.h"
#include "Settings.h"
#include "TaskResult.h"
#include "TaskStatus.h"
#include "Utils.h"

namespace fix_orientation {
using imageproc::BinaryThreshold;

namespace {
void updateFilterData(FilterData& data, const PageId& pageId, const Settings& settings, ImageSettings& imageSettings) {
  if (const std::unique_ptr<ImageSettings::PageParams> params = imageSettings.getPageParams(pageId)) {
    data.updateImageParams(*params);
  } else if (const std::unique_ptr<ImageSettings::PageParams> sibling
             = imageSettings.getAnyPageParams(pageId.imageId())) {
    // Otsu is computed over the whole unsplit image, so any sub-page of the same image shares the exact value.
    imageSettings.setPageParams(pageId, *sibling);
    data.updateImageParams(*sibling);
  } else {
    const ImageTrim trim = settings.getTrim(pageId.imageId());
    const QRect trimRect = trim.toInnerRect(data.grayImage().size());
    const QImage otsuImage = (trim.enabled && !trimRect.isEmpty() && trimRect != data.grayImage().rect())
                                 ? data.grayImage().toQImage().copy(trimRect)
                                 : data.grayImage().toQImage();
    ImageSettings::PageParams newParams(BinaryThreshold::otsuThreshold(otsuImage), true);

    imageSettings.setPageParams(pageId, newParams);
    data.updateImageParams(newParams);
  }
}
}  // namespace

FilterResultPtr process(const TaskStatus& status,
                        FilterData& data,
                        const PageId& pageId,
                        const std::shared_ptr<Settings>& settings,
                        const std::shared_ptr<ImageSettings>& imageSettings,
                        std::shared_ptr<AbstractFilter> filter,
                        const StepMode mode) {
  // This function is executed from the worker thread.
  status.throwIfCancelled();

  const ImageId& imageId = pageId.imageId();
  updateFilterData(data, pageId, *settings, *imageSettings);

  ImageTransformation xform(data.xform());
  Utils::applyRotationAndTrim(xform, settings->getRotationFor(imageId), settings->getTrim(imageId));

  if (mode == StepMode::CONTINUE) {
    data.setXform(xform);
    return nullptr;
  }
  if (mode == StepMode::BATCH_END) {
    return std::make_shared<PageResult>(std::move(filter), PageId(imageId));
  }
  return std::make_shared<TaskResult>(std::move(filter), data.origImage(), imageId, xform);
}
}  // namespace fix_orientation
