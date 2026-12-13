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
#include "Thumbnail.h"

using namespace imageproc;

namespace deskew {
class FilterUi final : public StageUi<Filter, OptionsWidget, TaskResult, ThumbnailData> {
 public:
  using StageUi::StageUi;

 private:
  OptionsWidget* createOptions() override {
    return new OptionsWidget(m_filter->settings(), m_filter->defaultParams(), m_selection);
  }

  void prepare(OptionsWidget& widget, const PageInfo& pageInfo) override { widget.preUpdateUI(pageInfo.id()); }

  void showPage(TaskResult* pageResult, OptionsWidget* optWidget, FilterUiInterface* ui) override {
    optWidget->postUpdateUI(pageResult->params());
    ui->setOptionsWidget(optWidget, ui->KEEP_OWNERSHIP);

    auto* view = new ImageView(pageResult->image(), pageResult->downscaledImage(), pageResult->xform());
    ui->setImageWidget(view, ui->TRANSFER_OWNERSHIP, pageResult->dbg());

    QObject::connect(view, &ImageView::manualDeskewAngleSet, optWidget, &OptionsWidget::manualDeskewAngleSetExternally);
    QObject::connect(optWidget, &OptionsWidget::manualDeskewAngleSet, view, &ImageView::manualDeskewAngleSetExternally);
    QObject::connect(view, &ImageView::manualObliqueAngleSet, optWidget,
                     &OptionsWidget::manualObliqueAngleSetExternally);
    QObject::connect(optWidget, &OptionsWidget::manualObliqueAngleSet, view,
                     &ImageView::manualObliqueAngleSetExternally);
  }

  std::unique_ptr<QGraphicsItem> drawThumbnail(const ThumbnailData* stepData,
                                               std::shared_ptr<ThumbnailPixmapCache> cache,
                                               const QSizeF& maxSize) const override {
    return std::make_unique<Thumbnail>(std::move(cache), maxSize, stepData->imageId(), stepData->xform(),
                                       stepData->deviant());
  }
};

std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection) {
  return std::make_unique<FilterUi>(std::move(filter), selection);
}
}  // namespace deskew
