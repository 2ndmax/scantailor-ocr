// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "FilterUiFactory.h"
#include "StageUi.h"

#include <utility>

#include "../Filter.h"
#include "../Settings.h"
#include "../TaskResult.h"
#include "../ThumbnailData.h"
#include "FilterUiInterface.h"
#include "ImageView.h"
#include "OptionsWidget.h"
#include "PageInfo.h"
#include "ThumbnailBase.h"

namespace fix_orientation {
class FilterUi final : public StageUi<Filter, OptionsWidget, TaskResult, ThumbnailData> {
 public:
  using StageUi::StageUi;

 private:
  OptionsWidget* createOptions() override { return new OptionsWidget(m_filter->settings(), m_selection); }

  void prepare(OptionsWidget& widget, const PageInfo& pageInfo) override {
    const OrthogonalRotation rotation(m_filter->settings()->getRotationFor(pageInfo.id().imageId()));
    widget.preUpdateUI(pageInfo, rotation);
  }

  void showPage(TaskResult* pageResult, OptionsWidget* optWidget, FilterUiInterface* ui) override {
    ui->setOptionsWidget(optWidget, ui->KEEP_OWNERSHIP);

    auto* view = new ImageView(pageResult->image(), pageResult->downscaledImage(), pageResult->xform());
    // The rotation or the trim may have changed while the page was being processed.
    view->setRotationAndTrim(optWidget->rotation(), optWidget->trim());
    ui->setImageWidget(view, ui->TRANSFER_OWNERSHIP);
    QObject::connect(optWidget, &OptionsWidget::rotationOrTrimChanged, view, &ImageView::setRotationAndTrim);
  }

  std::unique_ptr<QGraphicsItem> drawThumbnail(const ThumbnailData* stepData,
                                               std::shared_ptr<ThumbnailPixmapCache> cache,
                                               const QSizeF& maxSize) const override {
    return std::make_unique<ThumbnailBase>(std::move(cache), maxSize, stepData->imageId(), stepData->xform());
  }
};

std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection) {
  return std::make_unique<FilterUi>(std::move(filter), selection);
}
}  // namespace fix_orientation
