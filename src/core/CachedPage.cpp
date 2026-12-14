// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ApplicationSettings.h>

#include <cassert>
#include <memory>
#include <optional>
#include <utility>

#include "ImageTransformation.h"
#include "OutputFileNameGenerator.h"
#include "PageInfo.h"
#include "PageSequence.h"
#include "ProjectPages.h"
#include "StageSequence.h"
#include "ThumbnailDataBase.h"
#include "filters/deskew/ThumbnailData.h"
#include "filters/fix_orientation/ThumbnailData.h"
#include "filters/fix_orientation/Utils.h"
#include "filters/output/ThumbnailData.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/ThumbnailData.h"
#include "filters/page_layout/Utils.h"
#include "filters/page_split/PageLayoutAdapter.h"
#include "filters/page_split/ThumbnailData.h"
#include "filters/page_split/Utils.h"
#include "filters/select_content/ThumbnailData.h"

namespace {

struct LayoutState {
  page_layout::Params params;
  QPolygonF contentRectPhys;
};

/**
 * Evaluates stored per-page parameters step by step without running image processing tasks.
 * Keeps only the current page transformation and aborts cleanly at the first missing or outdated step.
 */
class CachedPage {
 public:
  CachedPage(const StageSequence& stages, const PageInfo& page)
      : m_stages(stages),
        m_page(page),
        m_xform(QRectF(QPointF(0.0, 0.0), page.metadata().size()), page.metadata().dpi()) {
    const auto& settings = m_stages.fixOrientationFilter()->settings();
    fix_orientation::Utils::applyRotationAndTrim(m_xform, settings->getRotationFor(page.imageId()),
                                                 settings->getTrim(page.imageId()));
  }

  ImageTransformation& xform() { return m_xform; }

  const ImageTransformation& xform() const { return m_xform; }

  std::unique_ptr<ThumbnailDataBase> incompleteThumbnail() const {
    return std::make_unique<IncompleteThumbnailData>(m_page.imageId(), m_xform);
  }

  std::optional<page_split::PageLayout> advanceToSplit() {
    const auto& filter = m_stages.pageSplitFilter();
    const page_split::Settings::Record record(filter->settings()->getPageRecord(m_page.imageId()));
    const page_split::Dependencies deps(m_page.metadata().size(), m_xform.preRotation(), m_xform.origPreCropArea(),
                                        record.combinedLayoutType());
    const page_split::Params* params = record.params();
    if (!params || !deps.compatibleWith(*params)) {
      return std::nullopt;
    }

    page_split::PageLayout layout(params->pageLayout());
    page_split::PageLayoutAdapter::correctPageLayoutType(&layout);
    // Keep project page splits in sync when layout changes via "Apply To..." before jumping stages.
    filter->pages()->setLayoutTypeFor(m_page.id().imageId(), page_split::Utils::toPageLayoutType(layout));
    return layout;
  }

  bool advanceToDeskew() {
    const std::optional<page_split::PageLayout> layout = advanceToSplit();
    if (!layout) {
      return false;
    }
    // REVIEW-NOTE (2026-10): if the sub-page no longer matches the layout type, pageOutline() is empty and the whole
    // image is passed on -> one run may process the full image for a page that is about to vanish. Not fixed because
    // the page list is corrected right after and a reschedule needs pipeline changes.
    m_xform.setPreCropArea(page_split::Utils::pageArea(*layout, m_page.id().subPage(), m_xform.preCropArea()));

    const deskew::Dependencies deps(m_xform.preCropArea(), m_xform.preRotation());
    const std::unique_ptr<deskew::Params> params(m_stages.deskewFilter()->settings()->getPageParams(m_page.id()));
    if (!params || params->needsRemeasure(deps)) {
      return false;
    }

    m_xform.setPostRotation(params->deskewAngle());
    m_xform.setPostOblique(params->obliqueAngle());
    return true;
  }

  std::optional<select_content::Params> advanceToSelectContent() {
    if (!advanceToDeskew()) {
      return std::nullopt;
    }
    const std::unique_ptr<select_content::Params> params(
        m_stages.selectContentFilter()->settings()->getPageParams(m_page.id()));
    if (!params) {
      return std::nullopt;
    }
    const select_content::Dependencies deps(m_xform.resultingPreCropArea(), params->contentDetectionMode(),
                                            params->pageDetectionMode(), params->isFineTuningEnabled(),
                                            params->detectionOptions());
    if (!deps.compatibleWith(params->dependencies())) {
      return std::nullopt;
    }
    return *params;
  }

  std::optional<LayoutState> advanceToPageLayout() {
    const std::optional<select_content::Params> content = advanceToSelectContent();
    if (!content) {
      return std::nullopt;
    }
    const auto& settings = m_stages.pageLayoutFilter()->settings();
    const std::unique_ptr<page_layout::Params> params(settings->getPageParams(m_page.id()));
    if (!params || (params->contentSizeMM().isEmpty() && !content->contentRect().isEmpty())) {
      return std::nullopt;
    }

    page_layout::Params newParams(settings->updateContentSizeAndGetParams(
        m_page.id(), content->pageRect(), content->contentRect(), params->contentSizeMM()));
    const QRectF adaptedContentRect(page_layout::Utils::adaptContentRect(m_xform, content->contentRect()));
    const QPolygonF contentRectPhys(m_xform.transformBack().map(adaptedContentRect));
    double scaleFactor = 1.0;
    const QPolygonF pageRectPhys(page_layout::Utils::calcPageRectPhys(m_xform, contentRectPhys, newParams,
                                                                      settings->getAggregateHardSizeMM(),
                                                                      settings->outputSizeOptions(), &scaleFactor));

    m_xform.setPostCropArea(page_layout::Utils::shiftToRoundedOrigin(m_xform.transform().map(pageRectPhys)));
    if (scaleFactor != 1.0) {
      m_xform.setPostScaleFactor(scaleFactor);
    }
    return LayoutState{std::move(newParams), contentRectPhys};
  }

 private:
  const StageSequence& m_stages;
  const PageInfo& m_page;
  ImageTransformation m_xform;
};

template <typename Settings, typename CoefSetting, typename ThresholdSetting>
bool isPageDeviant(const Settings& settings,
                   const PageId& pageId,
                   const CoefSetting& coefKey,
                   const ThresholdSetting& thresholdKey,
                   const bool clampLow = false) {
  ApplicationSettings& appSettings = ApplicationSettings::getInstance();
  return settings.deviationProvider().isDeviant(pageId, appSettings.get(coefKey), appSettings.get(thresholdKey),
                                                clampLow);
}

}  // namespace

std::unique_ptr<ThumbnailDataBase> StageSequence::cachedThumbnail(const PageInfo& page,
                                                                  const int lastFilterIdx,
                                                                  const OutputFileNameGenerator& outFileNameGen) const {
  assert(lastFilterIdx >= fixOrientationFilterIdx());

  CachedPage cached(*this, page);
  switch (lastFilterIdx) {
    case processing::FIX_ORIENTATION:
      return std::make_unique<fix_orientation::ThumbnailData>(page.imageId(), cached.xform());

    case processing::SPLIT_PAGES: {
      const std::optional<page_split::PageLayout> layout = cached.advanceToSplit();
      if (!layout) {
        return cached.incompleteThumbnail();
      }
      return std::make_unique<page_split::ThumbnailData>(page.imageId(), cached.xform(), *layout,
                                                         page.leftHalfRemoved(), page.rightHalfRemoved());
    }

    case processing::DESKEW: {
      if (!cached.advanceToDeskew()) {
        return cached.incompleteThumbnail();
      }
      return std::make_unique<deskew::ThumbnailData>(
          page.imageId(), cached.xform(),
          isPageDeviant(*m_deskewFilter->settings(), page.id(), ApplicationSettings::DeskewDeviationCoef,
                        ApplicationSettings::DeskewDeviationThreshold));
    }

    case processing::SELECT_CONTENT: {
      const std::optional<select_content::Params> params = cached.advanceToSelectContent();
      if (!params) {
        return cached.incompleteThumbnail();
      }
      return std::make_unique<select_content::ThumbnailData>(
          page.imageId(), cached.xform(), params->contentRect(), params->pageRect(),
          params->pageDetectionMode() != MODE_DISABLED,
          isPageDeviant(*m_selectContentFilter->settings(), page.id(), ApplicationSettings::SelectContentDeviationCoef,
                        ApplicationSettings::SelectContentDeviationThreshold, true));
    }

    case processing::MARGINS: {
      const std::optional<LayoutState> layout = cached.advanceToPageLayout();
      if (!layout) {
        return cached.incompleteThumbnail();
      }
      return std::make_unique<page_layout::ThumbnailData>(
          page.imageId(), layout->params, cached.xform(), layout->contentRectPhys,
          isPageDeviant(*m_pageLayoutFilter->settings(), page.id(), ApplicationSettings::MarginsDeviationCoef,
                        ApplicationSettings::MarginsDeviationThreshold));
    }

    case processing::OUTPUT: {
      const std::optional<LayoutState> layout = cached.advanceToPageLayout();
      if (!layout) {
        return cached.incompleteThumbnail();
      }
      Dpi outputDpi;
      if (!m_outputFilter->isOutputUpToDate(page.id(), cached.xform(), layout->contentRectPhys, outFileNameGen,
                                            &outputDpi)) {
        return cached.incompleteThumbnail();
      }
      const ImageTransformation outXform(cached.xform().resultingRect(), outputDpi);
      return std::make_unique<output::ThumbnailData>(ImageId(outFileNameGen.filePathFor(page.id())), outXform);
    }

    default:
      assert(false && "Unknown filter index");
      return nullptr;
  }
}

std::optional<output::OutputGeometry> StageSequence::cachedOutputGeometry(const PageInfo& page) const {
  CachedPage cached(*this, page);
  const std::optional<LayoutState> layout = cached.advanceToPageLayout();
  if (!layout) {
    return std::nullopt;
  }
  return output::OutputGeometry{cached.xform(), layout->contentRectPhys};
}

bool StageSequence::isOutputUpToDate(const PageInfo& page, const OutputFileNameGenerator& outFileNameGen) const {
  CachedPage cached(*this, page);
  const std::optional<LayoutState> layout = cached.advanceToPageLayout();
  if (!layout) {
    return false;
  }
  return m_outputFilter->isOutputUpToDate(page.id(), cached.xform(), layout->contentRectPhys, outFileNameGen);
}

void StageSequence::propagateContentBoxes() const {
  const PageSequence sequence(m_pages->toPageSequence(PAGE_VIEW));
  for (const PageInfo& page : sequence) {
    CachedPage cached(*this, page);
    if (const std::optional<select_content::Params> content = cached.advanceToSelectContent()) {
      m_pageLayoutFilter->setContentBox(page.id(), cached.xform(), content->contentRect());
    } else {
      m_pageLayoutFilter->invalidateContentBox(page.id());
    }
  }
}
