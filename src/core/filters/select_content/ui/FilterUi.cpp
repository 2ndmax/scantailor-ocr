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

namespace select_content {
class FilterUi final : public StageUi<Filter, OptionsWidget, TaskResult, ThumbnailData> {
 public:
  using StageUi::StageUi;

 private:
  OptionsWidget* createOptions() override {
    return new OptionsWidget(m_filter->settings(), m_filter->defaultParams(), m_selection);
  }

  void prepare(OptionsWidget& widget, const PageInfo& pageInfo) override { widget.preUpdateUI(pageInfo); }

  void showPage(TaskResult* pageResult, OptionsWidget* optWidget, FilterUiInterface* ui) override {
    optWidget->postUpdateUI(pageResult->params(), PhysSizeCalc(pageResult->xform()));
    ui->setOptionsWidget(optWidget, ui->KEEP_OWNERSHIP);

    auto* view = new ImageView(pageResult->image(), pageResult->downscaledImage(), pageResult->contentMask(),
                               pageResult->xform(), pageResult->params().contentRect(), pageResult->params().pageRect(),
                               pageResult->params().pageDetectionMode() != MODE_DISABLED);
    ui->setImageWidget(view, ui->TRANSFER_OWNERSHIP, pageResult->dbg());

    QObject::connect(view, &ImageView::manualContentRectSet, optWidget, &OptionsWidget::manualContentRectSet);
    QObject::connect(view, &ImageView::manualPageRectSet, optWidget, &OptionsWidget::manualPageRectSet);
    QObject::connect(view, &ImageView::pageRectSizeChanged, optWidget, &OptionsWidget::updatePageRectSize);
    QObject::connect(optWidget, &OptionsWidget::pageRectChangedLocally, view, &ImageView::pageRectSetExternally);
    QObject::connect(optWidget, &OptionsWidget::pageRectStateChanged, view, &ImageView::setPageRectEnabled);
  }

  std::unique_ptr<QGraphicsItem> drawThumbnail(const ThumbnailData* stepData,
                                               std::shared_ptr<ThumbnailPixmapCache> cache,
                                               const QSizeF& maxSize) const override {
    return std::make_unique<Thumbnail>(std::move(cache), maxSize, stepData->imageId(), stepData->xform(),
                                       stepData->contentRect(), stepData->pageRect(), stepData->pageRectEnabled(),
                                       stepData->deviant());
  }
};

std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection) {
  return std::make_unique<FilterUi>(std::move(filter), selection);
}
}  // namespace select_content
