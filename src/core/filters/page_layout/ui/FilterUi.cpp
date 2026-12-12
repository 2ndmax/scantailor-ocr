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

namespace page_layout {
class FilterUi final : public StageUi<Filter, OptionsWidget, TaskResult, ThumbnailData> {
 public:
  using StageUi::StageUi;

 private:
  OptionsWidget* createOptions() override {
    return new OptionsWidget(m_filter->settings(), m_filter->pages(), m_selection);
  }

  void prepare(OptionsWidget& widget, const PageInfo& pageInfo) override {
    const Margins marginsMm(m_filter->settings()->getHardMarginsMM(pageInfo.id()));
    const Alignment alignment(m_filter->settings()->getPageAlignment(pageInfo.id()));
    widget.preUpdateUI(pageInfo, marginsMm, alignment);
  }

  void showPage(TaskResult* pageResult, OptionsWidget* optWidget, FilterUiInterface* ui) override {
    optWidget->postUpdateUI();
    ui->setOptionsWidget(optWidget, ui->KEEP_OWNERSHIP);

    auto* view = new ImageView(pageResult->settings(), pageResult->pageId(), pageResult->image(),
                               pageResult->downscaledImage(), pageResult->contentMask(), pageResult->xform(),
                               pageResult->adaptedContentRect(), *optWidget);
    ui->setImageWidget(view, ui->TRANSFER_OWNERSHIP, pageResult->dbg());

    QObject::connect(view, &ImageView::invalidateThumbnail, optWidget,
                     qOverload<const PageId&>(&OptionsWidget::invalidateThumbnail));
    QObject::connect(view, &ImageView::invalidateAllThumbnails, optWidget, &OptionsWidget::invalidateAllThumbnails);
    QObject::connect(view, &ImageView::marginsSetLocally, optWidget, &OptionsWidget::marginsSetExternally);
    QObject::connect(optWidget, &OptionsWidget::marginsSetLocally, view, &ImageView::marginsSetExternally);
    QObject::connect(optWidget, &OptionsWidget::topBottomLinkToggled, view, &ImageView::topBottomLinkToggled);
    QObject::connect(optWidget, &OptionsWidget::leftRightLinkToggled, view, &ImageView::leftRightLinkToggled);
    QObject::connect(optWidget, &OptionsWidget::alignmentChanged, view, &ImageView::alignmentChanged);
    QObject::connect(optWidget, &OptionsWidget::aggregateHardSizeChanged, view, &ImageView::aggregateHardSizeChanged);
  }

  std::unique_ptr<QGraphicsItem> drawThumbnail(const ThumbnailData* stepData,
                                               std::shared_ptr<ThumbnailPixmapCache> cache,
                                               const QSizeF& maxSize) const override {
    return std::make_unique<Thumbnail>(std::move(cache), maxSize, stepData->imageId(), stepData->params(),
                                       stepData->xform(), stepData->physContentRect(), stepData->deviant());
  }
};

std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection) {
  return std::make_unique<FilterUi>(std::move(filter), selection);
}
}  // namespace page_layout
