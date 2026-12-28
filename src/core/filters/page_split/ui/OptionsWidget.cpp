// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OptionsWidget.h"

#include <algorithm>
#include <cassert>
#include <utility>

#include "../PageLayoutAdapter.h"
#include "../Settings.h"
#include "ProjectPages.h"
#include "SplitControls.h"
#include "SplitModeDialog.h"

namespace page_split {
OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings,
                             std::shared_ptr<ProjectPages> pageSequence,
                             const PageSelectionAccessor& pageSelectionAccessor)
    : PageOptionsWidget(pageSelectionAccessor), m_settings(std::move(settings)), m_pages(std::move(pageSequence)) {
  setupUi(this);
  m_split = std::make_unique<SplitControls>(SplitControls::Context::Page, splitFields, pageOrderLayout);
  OptionsWidget::setupUiConnections();
}

OptionsWidget::~OptionsWidget() = default;

void OptionsWidget::preUpdateUI(const PageId& pageId) {
  m_pageId = pageId;
  m_params.reset();
  const ImageId& image = pageId.imageId();
  PageSplitParams settings(m_settings->getPageRecord(image).combinedLayoutType());
  settings.pageOrder = m_pages->layoutDirection();
  settings.detectionMethod = m_settings->detectionMethod(image);
  m_split->load(settings);
  applyToBtn->setEnabled(settings.layoutType != AUTO_LAYOUT_TYPE);
}

void OptionsWidget::postUpdateUI(const Params& params, bool autoLayout) {
  m_params = params;
  m_split->showResult(params.pageLayout().toLayoutType(), autoLayout, params.splitLineMode());
  applyToBtn->setEnabled(true);
}

void OptionsWidget::pageLayoutSetExternally(const PageLayout& pageLayout) {
  if (!m_params) {
    return;
  }

  m_params->setPageLayout(pageLayout);
  m_params->setSplitLineMode(MODE_MANUAL);
  commitCurrentParams();

  m_split->setLineMode(MODE_MANUAL);

  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::layoutTypeChosen(const LayoutType lt) {
  Settings::UpdateAction update;
  update.setLayoutType(lt);

  m_pages->setLayoutTypeFor(m_pageId.imageId(),
                            lt == TWO_PAGES ? ProjectPages::TWO_PAGE_LAYOUT : ProjectPages::ONE_PAGE_LAYOUT);

  const auto requestDetection = [&] {
    m_settings->updatePage(m_pageId.imageId(), update);
    emit reloadRequested();
  };

  // While the page is still being processed, its split line isn't known yet,
  // so only the page type is stored and the page is processed again.
  // The same from "page plus offcut" to "two pages": neither cut of that layout is a
  // split line (one may be the image edge), so the split line is detected anew.
  if (!m_params || lt == PAGE_PLUS_OFFCUT
      || (lt == TWO_PAGES
          && (m_params->pageLayout().type() == PageLayout::SINGLE_PAGE_CUT
              || m_params->splitLineMode() == MODE_AUTO))) {
    requestDetection();
    return;
  }

  assert(lt == SINGLE_PAGE_UNCUT || lt == TWO_PAGES);
  PageLayout newLayout(m_params->pageLayout());
  newLayout.setType(lt == TWO_PAGES ? PageLayout::TWO_PAGES : PageLayout::SINGLE_PAGE_UNCUT);
  // An uncut layout has no active cutter, but may retain a manual split until saved.
  if (lt == TWO_PAGES && newLayout.cutterLine(0).length() <= 1e-9) {
    requestDetection();
    return;
  }

  Dependencies newDeps(m_params->dependencies());
  newDeps.setLayoutType(lt);
  m_params->setPageLayout(newLayout);
  m_params->setDependencies(newDeps);
  update.setParams(*m_params);
  m_settings->updatePage(m_pageId.imageId(), update);

  emit pageLayoutSetLocally(newLayout);
  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::showApplyDialog() {
  const Settings::Record record(m_settings->getPageRecord(m_pageId.imageId()));
  // The page type and the detection method can be applied before the page was processed,
  // only the split line needs its params.
  auto* dialog = createPageDialog<SplitModeDialog>(record.combinedLayoutType(), record.params() != nullptr);
  const PageId sourcePage = m_pageId;
  connect(dialog, &SplitModeDialog::applyRequested, this,
          [this, sourcePage](const std::set<PageId>& pages, const bool applyLayoutType, const LayoutType layoutType,
                             const bool applyCut, const bool applyDetectionMethod) {
            if (applyLayoutType) {
              layoutTypeSet(sourcePage, pages, layoutType, applyCut);
            }
            if (applyDetectionMethod) {
              // A split line position just applied stays, even if it was detected automatically.
              const bool cutApplied = applyLayoutType && applyCut;
              detectionMethodSet(pages, m_settings->detectionMethod(sourcePage.imageId()), !cutApplied);
            }
          });
  dialog->show();
}

void OptionsWidget::layoutTypeSet(const PageId& sourcePage,
                                  const std::set<PageId>& pages,
                                  const LayoutType layoutType,
                                  bool applyCut) {
  if (pages.empty()) {
    return;
  }

  const Settings::Record sourceRecord(m_settings->getPageRecord(sourcePage.imageId()));
  const Params* const params = sourceRecord.params();
  const bool copyLine = applyCut && layoutType != AUTO_LAYOUT_TYPE && layoutType != SINGLE_PAGE_UNCUT;
  if (copyLine && !params) {
    // There is no split line to apply.
    return;
  }

  for (const PageId& pageId : pages) {
    Settings::UpdateAction updateAction;
    updateAction.setLayoutType(layoutType);
    if (copyLine) {
      Params newPageParams(*params);
      const Settings::Record oldPageRecord(m_settings->getPageRecord(pageId.imageId()));
      const Params* oldPageParams = oldPageRecord.params();
      if (oldPageParams) {
        PageLayout newPageLayout = PageLayoutAdapter::adaptPageLayout(
            params->pageLayout(), oldPageParams->pageLayout().uncutOutline().boundingRect());

        updateAction.setLayoutType(newPageLayout.toLayoutType());
        newPageParams.setPageLayout(newPageLayout);

        Dependencies deps = oldPageParams->dependencies();
        deps.setLayoutType(newPageLayout.toLayoutType());
        newPageParams.setDependencies(deps);
      }
      newPageParams.setSplitLineMode(MODE_MANUAL);
      updateAction.setParams(newPageParams);
    }
    m_settings->updatePage(pageId.imageId(), updateAction);
  }

  invalidateThumbnails(pages);

  const bool currentPageChanged = std::any_of(
      pages.begin(), pages.end(), [this](const PageId& pageId) { return pageId.imageId() == m_pageId.imageId(); });
  if (currentPageChanged) {
    m_split->setAutomatic(layoutType == AUTO_LAYOUT_TYPE);
  }

  if (layoutType == AUTO_LAYOUT_TYPE) {
    emit reloadRequested();
  }
}  // OptionsWidget::layoutTypeSet

void OptionsWidget::splitLineModeChanged(AutoManualMode mode) {
  if (!m_params) {
    return;
  }
  m_params->setSplitLineMode(mode);
  if (mode == MODE_AUTO) {
    Settings::UpdateAction update;
    update.clearParams();
    m_settings->updatePage(m_pageId.imageId(), update);
    emit reloadRequested();
  } else {
    commitCurrentParams();
  }
}

void OptionsWidget::detectionMethodSet(const std::set<PageId>& pages,
                                       const SplitDetectionMethod method,
                                       const bool redetect) {
  std::set<PageId> redetectedPages;
  bool currentPageRedetected = false;
  for (const PageId& pageId : pages) {
    const ImageId& imageId = pageId.imageId();
    if (m_settings->detectionMethod(imageId) == method) {
      continue;
    }
    m_settings->setDetectionMethod(imageId, method);
    if (!redetect) {
      continue;
    }

    const Settings::Record record(m_settings->getPageRecord(imageId));
    const Params* const params = record.params();
    if (params && (params->splitLineMode() == MODE_MANUAL)) {
      continue;
    }
    if (params) {
      Settings::UpdateAction update;
      update.clearParams();
      m_settings->updatePage(imageId, update);
      redetectedPages.insert(pageId);
    }
    // A page still being processed may have been detected with the old method.
    if (imageId == m_pageId.imageId()) {
      currentPageRedetected = true;
    }
  }

  if (redetectedPages.size() > 1) {
    emit invalidateAllThumbnails();
  } else {
    for (const PageId& pageId : redetectedPages) {
      emit invalidateThumbnail(pageId);
    }
  }
  if (currentPageRedetected) {
    emit reloadRequested();
  }
}

void OptionsWidget::commitCurrentParams() {
  Settings::UpdateAction update;
  update.setParams(*m_params);
  m_settings->updatePage(m_pageId.imageId(), update);
}

void OptionsWidget::setupUiConnections() {
  m_links.bind(m_split.get(), &SplitControls::typeChosen, this, &OptionsWidget::layoutTypeChosen);
  m_links.bind(m_split.get(), &SplitControls::layoutModeChanged, this,
               [this](LayoutType type) { layoutTypeSet(m_pageId, {m_pageId}, type, false); });
  m_links.bind(m_split.get(), &SplitControls::lineModeChanged, this, &OptionsWidget::splitLineModeChanged);
  m_links.bind(m_split.get(), &SplitControls::methodChanged, this,
               [this](SplitDetectionMethod method) { detectionMethodSet({m_pageId}, method); });
  m_links.bind(m_split.get(), &SplitControls::orderChanged, this,
               [this](Qt::LayoutDirection direction) { m_pages->setLayoutDirection(direction); });
  m_links.bind(applyToBtn, &QAbstractButton::clicked, this, &OptionsWidget::showApplyDialog);
}
}  // namespace page_split
