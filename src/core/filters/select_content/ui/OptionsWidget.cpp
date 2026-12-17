// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OptionsWidget.h"

#include <UnitsProvider.h>
#include "../SelectContentParams.h"

#include <utility>

#include "../DetectionOptions.h"
#include "../Settings.h"
#include "../Utils.h"
#include "DetectionPanel.h"

namespace select_content {
OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings,
                             std::shared_ptr<const select_content::SelectContentParams> defaultParams,
                             const PageSelectionAccessor& pageSelectionAccessor)
    : PageOptionsWidget(pageSelectionAccessor),
      m_settings(std::move(settings)),
      m_defaultParams(std::move(defaultParams)) {
  setupUi(this);
  OptionsWidget::setupUiConnections();
}

OptionsWidget::~OptionsWidget() = default;

void OptionsWidget::preUpdateUI(const PageInfo& pageInfo) {
  m_pageId = pageInfo.id();
  // The page box is in virtual pixels, which have the equalized resolution.
  m_dpi = Utils::virtualDpi(pageInfo.metadata().dpi());

  detectionPanel->setEnabled(false);

  onUnitsChanged(UnitsProvider::getInstance().getUnits());
}

void OptionsWidget::postUpdateUI(const Params& params, const PhysSizeCalc& sizeCalc) {
  m_params = params;
  m_sizeCalc = sizeCalc;
  m_params.setContentSizeMM(m_sizeCalc.sizeMM(params.contentRect()));

  detectionPanel->loadPage(params, m_defaultParams->detectionOptions);
  detectionPanel->setEnabled(true);
  updatePageRectSize(m_params.pageRect().size());
}

void OptionsWidget::manualContentRectSet(const QRectF& contentRect) {
  m_params.setContentRect(contentRect);
  m_params.setContentSizeMM(m_sizeCalc.sizeMM(contentRect));
  m_params.setContentDetectionMode(MODE_MANUAL);
  detectionPanel->setContentMode(MODE_MANUAL);

  commitCurrentParams();

  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::manualPageRectSet(const QRectF& pageRect) {
  m_params.setPageRect(pageRect);
  m_params.setPageDetectionMode(MODE_MANUAL);
  detectionPanel->setPageMode(MODE_MANUAL);
  updatePageRectSize(pageRect.size());

  commitCurrentParams();

  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::updatePageRectSize(const QSizeF& size) {
  QSizeF shown(size);
  UnitsProvider::getInstance().convertFrom(shown.rwidth(), shown.rheight(), PIXELS, m_dpi);
  detectionPanel->setPageSize(shown);
}

void OptionsWidget::contentDetectToggled(const AutoManualMode mode) {
  m_params.setContentDetectionMode(mode);
  commitCurrentParams();

  if (mode != MODE_MANUAL) {
    emit reloadRequested();
  }
}

void OptionsWidget::pageDetectToggled(const AutoManualMode mode) {
  const bool needUpdateState = ((mode == MODE_MANUAL) && (m_params.pageDetectionMode() == MODE_DISABLED));

  m_params.setPageDetectionMode(mode);
  commitCurrentParams();

  if (mode != MODE_MANUAL) {
    emit reloadRequested();
  } else if (needUpdateState) {
    emit pageRectStateChanged(true);
    emit invalidateThumbnail(m_pageId);
  }
}

void OptionsWidget::fineTuningChanged(bool checked) {
  m_params.setFineTuneCornersEnabled(checked);
  commitCurrentParams();
  if (m_params.pageDetectionMode() == MODE_AUTO) {
    emit reloadRequested();
  }
}

void OptionsWidget::detectionOptionsChanged(const DetectionOptions& options) {
  m_params.setDetectionOptions(options);
  const bool automatic = m_params.contentDetectionMode() == MODE_AUTO;
  if (automatic) {
    // Compare against the settings used for the last detection, even for older projects.
    Dependencies deps = m_params.dependencies();
    deps.assumeDefaultDetectionOptionsIfUnknown();
    m_params.setDependencies(deps);
  }
  commitCurrentParams();
  if (automatic) {
    emit reloadRequested();
  }
}

void OptionsWidget::dimensionsChangedLocally(Qt::Orientation axis, double value) {
  // Only convert the edited dimension. The other field may show a rounded value.
  double x = value, y = value;
  UnitsProvider::getInstance().convertTo(x, y, PIXELS, m_dpi);
  QRectF rect = m_params.pageRect();
  if (axis == Qt::Horizontal) {
    rect.setWidth(x);
  } else {
    rect.setHeight(y);
  }
  emit pageRectChangedLocally(rect);
}

void OptionsWidget::commitCurrentParams() {
  updateDependenciesIfNecessary();

  m_settings->setPageParams(m_pageId, m_params);
}

void OptionsWidget::updateDependenciesIfNecessary() {
  // On switching to manual mode the page dependencies isn't updated
  // as Task::process isn't called, so we need to update it manually.
  if ((m_params.contentDetectionMode() != MODE_MANUAL) && (m_params.pageDetectionMode() != MODE_MANUAL)) {
    return;
  }

  Dependencies deps = m_params.dependencies();
  if (m_params.contentDetectionMode() == MODE_MANUAL) {
    deps.setContentDetectionMode(MODE_MANUAL);
  }
  if (m_params.pageDetectionMode() == MODE_MANUAL) {
    deps.setPageDetectionMode(MODE_MANUAL);
  }
  m_params.setDependencies(deps);
}

void OptionsWidget::showApplyToDialog() {
  showApplyScopeDialog(
      {tr("Apply Page and Content Box"),
       {{tr("Page box"), {}, false, "applyPageBoxOption"}, {tr("Content box"), {}, true, "applyContentBoxOption"}}},
      [this](const std::set<PageId>& pages, const ApplyScopeDialog& dialog) {
        applySelection(pages, dialog.isOptionChecked(1), dialog.isOptionChecked(0));
      });
}

void OptionsWidget::applySelection(const std::set<PageId>& pages, const bool applyContentBox, const bool applyPageBox) {
  if (pages.empty()) {
    return;
  }

  // The empty dependencies make the task detect both boxes of each target page again.
  Params params(m_params);
  params.setDependencies(Dependencies());
  // The detection settings go with the content box, as shown, also if the page has none of its own yet.
  params.setDetectionOptions(m_params.detectionOptions().value_or(m_defaultParams->detectionOptions));

  for (const PageId& pageId : pages) {
    if (m_pageId == pageId) {
      continue;
    }

    Params newParams(params);
    std::unique_ptr<Params> oldParams = m_settings->getPageParams(pageId);
    // The box that isn't applied keeps its mode on the target page; a page without params
    // keeps the defaults.
    const Params keptParams = oldParams ? *oldParams : Params(Dependencies());
    if (!applyPageBox) {
      newParams.setPageDetectionMode(keptParams.pageDetectionMode());
      newParams.setPageRect(keptParams.pageRect());
      newParams.setFineTuneCornersEnabled(keptParams.isFineTuningEnabled());
    }
    if (!applyContentBox) {
      newParams.setContentDetectionMode(keptParams.contentDetectionMode());
      newParams.setContentRect(keptParams.contentRect());
      newParams.setContentSizeMM(keptParams.contentSizeMM());
      newParams.setDetectionOptions(keptParams.detectionOptions());
    }
    // REVIEW-NOTE (2026-10): manual page and content boxes are only shifted for target pages that already
    // have params -> unprocessed pages get the boxes in the source page's coordinates. Not fixed because the
    // shift needs the target outline, which is only known in Task.
    if (oldParams) {
      Dependencies targetDeps(oldParams->dependencies());
      if (applyPageBox) {
        if (newParams.pageDetectionMode() == MODE_MANUAL) {
          targetDeps.setPageDetectionMode(MODE_MANUAL);
          QRectF correctedPageRect = newParams.pageRect();
          // newParams carries source geometry until shifted into target coordinates.
          const QRectF sourceImageRect = m_params.dependencies().rotatedPageOutline().boundingRect();
          const QRectF currentImageRect = oldParams->dependencies().rotatedPageOutline().boundingRect();
          if (sourceImageRect.isValid() && currentImageRect.isValid()) {
            correctedPageRect.translate((currentImageRect.width() - sourceImageRect.width()) / 2,
                                        (currentImageRect.height() - sourceImageRect.height()) / 2);
            const QRectF clipped = correctedPageRect.intersected(currentImageRect);
            if (clipped.isValid()) {
              correctedPageRect = clipped;
            }
            newParams.setPageRect(correctedPageRect);
          }
        } else {
          // Force page box re-computation on target while preserving its rotated outline and old pageRect.
          targetDeps.setPageDetectionMode(newParams.pageDetectionMode() == MODE_AUTO ? MODE_DISABLED : MODE_AUTO);
          newParams.setPageRect(keptParams.pageRect());
        }
      } else {
        targetDeps.setPageDetectionMode(keptParams.pageDetectionMode());
      }

      if (applyContentBox) {
        if (newParams.contentDetectionMode() == MODE_MANUAL) {
          targetDeps.setContentDetectionMode(MODE_MANUAL);
          if (!newParams.contentRect().isEmpty()) {
            QRectF correctedContentRect = newParams.contentRect();
            const QRectF& sourcePageRect = m_params.pageRect();
            const QRectF& newPageRect = newParams.pageRect();
            if (sourcePageRect.isValid() && newPageRect.isValid()) {
              correctedContentRect.translate(newPageRect.x() - sourcePageRect.x(),
                                             newPageRect.y() - sourcePageRect.y());
              newParams.setContentRect(correctedContentRect);
            }
          }
        } else {
          targetDeps.setContentDetectionMode(newParams.contentDetectionMode() == MODE_AUTO ? MODE_DISABLED : MODE_AUTO);
        }
      } else {
        targetDeps.setContentDetectionMode(keptParams.contentDetectionMode());
      }
      newParams.setDependencies(targetDeps);
    }

    m_settings->setPageParams(pageId, newParams);
  }

  invalidateThumbnails(pages);

  emit reloadRequested();
}  // OptionsWidget::applySelection


void OptionsWidget::onUnitsChanged(Units units) {
  detectionPanel->setUnits(units);
  updatePageRectSize(m_params.pageRect().size());
}

void OptionsWidget::setupUiConnections() {
  m_links.bind(detectionPanel, &DetectionPanel::dimensionChanged, this, &OptionsWidget::dimensionsChangedLocally);
  m_links.bind(detectionPanel, &DetectionPanel::pageModeChanged, this, &OptionsWidget::pageDetectToggled);
  m_links.bind(detectionPanel, &DetectionPanel::contentModeChanged, this, &OptionsWidget::contentDetectToggled);
  m_links.bind(detectionPanel, &DetectionPanel::fineTuningChanged, this, &OptionsWidget::fineTuningChanged);
  m_links.bind(detectionPanel, &DetectionPanel::detectionOptionsChanged, this, &OptionsWidget::detectionOptionsChanged);
  m_links.bind(applyToBtn, &QAbstractButton::clicked, this, &OptionsWidget::showApplyToDialog);
}

}  // namespace select_content
