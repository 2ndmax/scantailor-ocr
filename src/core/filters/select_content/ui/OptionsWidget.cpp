// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OptionsWidget.h"

#include <UnitsProvider.h>
#include "../SelectContentParams.h"

#include <functional>
#include <utility>

#include "../DetectionOptions.h"
#include "../Settings.h"
#include "../Utils.h"
#include "ApplyDialog.h"
#include "WidgetUtils.h"

namespace select_content {
OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings,
                             std::shared_ptr<const select_content::SelectContentParams> defaultParams,
                             const PageSelectionAccessor& pageSelectionAccessor)
    : PageOptionsWidget(pageSelectionAccessor),
      m_settings(std::move(settings)),
      m_defaultParams(std::move(defaultParams)) {
  setupUi(this);
  // Percent fields are as wide as "100 %", their highest value.
  for (QSpinBox* spinBox : {fillFactorSpinBox, borderToleranceSpinBox}) {
    core::WidgetUtils::setNumberFieldWidth(spinBox, 100);
  }

  OptionsWidget::setupUiConnections();
}

OptionsWidget::~OptionsWidget() = default;

void OptionsWidget::preUpdateUI(const PageInfo& pageInfo) {
  auto block = m_links.block();

  m_pageId = pageInfo.id();
  // The page box is in virtual pixels, which have the equalized resolution.
  m_dpi = Utils::virtualDpi(pageInfo.metadata().dpi());

  contentBoxGroup->setEnabled(false);
  pageBoxGroup->setEnabled(false);

  onUnitsChanged(UnitsProvider::getInstance().getUnits());
}

void OptionsWidget::postUpdateUI(const Params& params, const PhysSizeCalc& sizeCalc) {
  auto block = m_links.block();

  m_params = params;
  m_sizeCalc = sizeCalc;
  m_params.setContentSizeMM(m_sizeCalc.sizeMM(params.contentRect()));

  updateContentModeIndication(params.contentDetectionMode());
  updatePageModeIndication(params.pageDetectionMode());

  contentBoxGroup->setEnabled(true);
  pageBoxGroup->setEnabled(true);

  updateContentDetectOptionsDisplay();
  updatePageDetectOptionsDisplay();
  updatePageRectSize(m_params.pageRect().size());
}

void OptionsWidget::manualContentRectSet(const QRectF& contentRect) {
  m_params.setContentRect(contentRect);
  m_params.setContentSizeMM(m_sizeCalc.sizeMM(contentRect));
  m_params.setContentDetectionMode(MODE_MANUAL);
  {
    // The mode is set here already; checking the button mustn't set it again.
    auto block = m_links.block();
    updateContentModeIndication(MODE_MANUAL);
  }
  updateContentDetectOptionsDisplay();

  commitCurrentParams();

  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::manualPageRectSet(const QRectF& pageRect) {
  m_params.setPageRect(pageRect);
  m_params.setPageDetectionMode(MODE_MANUAL);
  {
    auto block = m_links.block();
    updatePageModeIndication(MODE_MANUAL);
  }
  updatePageDetectOptionsDisplay();
  updatePageRectSize(pageRect.size());

  commitCurrentParams();

  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::updatePageRectSize(const QSizeF& size) {
  auto block = m_links.block();

  double width = size.width();
  double height = size.height();
  UnitsProvider::getInstance().convertFrom(width, height, PIXELS, m_dpi);

  widthSpinBox->setValue(width);
  heightSpinBox->setValue(height);
}

void OptionsWidget::contentDetectToggled(const AutoManualMode mode) {
  m_params.setContentDetectionMode(mode);
  updateContentDetectOptionsDisplay();
  commitCurrentParams();

  if (mode != MODE_MANUAL) {
    emit reloadRequested();
  }
}

void OptionsWidget::pageDetectToggled(const AutoManualMode mode) {
  const bool needUpdateState = ((mode == MODE_MANUAL) && (m_params.pageDetectionMode() == MODE_DISABLED));

  m_params.setPageDetectionMode(mode);
  updatePageDetectOptionsDisplay();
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

void OptionsWidget::detectionOptionsChanged() {
  // Settings of the page: other pages get them with "Apply to ..." (Content box).
  m_params.setDetectionOptions(
      DetectionOptions(fillFactorSpinBox->value(), borderToleranceSpinBox->value(), ignorePageBoxCB->isChecked()));
  if (m_params.contentDetectionMode() != MODE_AUTO) {
    // Kept for when the page is switched to Auto.
    commitCurrentParams();
  } else {
    // The task compares the new settings with those the box was detected with.
    Dependencies deps = m_params.dependencies();
    deps.assumeDefaultDetectionOptionsIfUnknown();
    m_params.setDependencies(deps);
    commitCurrentParams();
    emit reloadRequested();
  }
}

void OptionsWidget::updateContentModeIndication(const AutoManualMode mode) {
  switch (mode) {
    case MODE_AUTO:
      contentDetectAutoBtn->setChecked(true);
      break;
    case MODE_MANUAL:
      contentDetectManualBtn->setChecked(true);
      break;
    case MODE_DISABLED:
      contentDetectDisableBtn->setChecked(true);
      break;
  }
}

void OptionsWidget::updatePageModeIndication(const AutoManualMode mode) {
  switch (mode) {
    case MODE_AUTO:
      pageDetectAutoBtn->setChecked(true);
      break;
    case MODE_MANUAL:
      pageDetectManualBtn->setChecked(true);
      break;
    case MODE_DISABLED:
      pageDetectDisableBtn->setChecked(true);
      break;
  }
}

void OptionsWidget::updatePageDetectOptionsDisplay() {
  fineTuneBtn->setChecked(m_params.isFineTuningEnabled());
  // Always shown, grayed out where the page box mode doesn't use them.
  fineTuneBtn->setEnabled(m_params.pageDetectionMode() == MODE_AUTO);
  dimensionsWidget->setEnabled(m_params.pageDetectionMode() == MODE_MANUAL);
}

void OptionsWidget::updateContentDetectOptionsDisplay() {
  auto block = m_links.block();

  const DetectionOptions options = m_params.detectionOptions().value_or(m_defaultParams->getDetectionOptions());
  fillFactorSpinBox->setValue(options.fillFactor());
  borderToleranceSpinBox->setValue(options.borderTolerance());
  ignorePageBoxCB->setChecked(options.ignorePageBox());
  // Always shown, grayed out where the content box mode doesn't use them.
  contentDetectOptions->setEnabled(m_params.contentDetectionMode() == MODE_AUTO);
}

void OptionsWidget::dimensionsChangedLocally(double /*value*/) {
  double widthSpinBoxValue = widthSpinBox->value();
  double heightSpinBoxValue = heightSpinBox->value();
  UnitsProvider::getInstance().convertTo(widthSpinBoxValue, heightSpinBoxValue, PIXELS, m_dpi);

  QRectF newPageRect = m_params.pageRect();
  newPageRect.setSize(QSizeF(widthSpinBoxValue, heightSpinBoxValue));

  emit pageRectChangedLocally(newPageRect);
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
  showPageDialog(&ApplyDialog::applySelection, this, &OptionsWidget::applySelection);
}

void OptionsWidget::applySelection(const std::set<PageId>& pages, const bool applyContentBox, const bool applyPageBox) {
  if (pages.empty()) {
    return;
  }

  // The empty dependencies make the task detect both boxes of each target page again.
  Params params(m_params);
  params.setDependencies(Dependencies());
  // The detection settings go with the content box, as shown, also if the page has none of its own yet.
  params.setDetectionOptions(m_params.detectionOptions().value_or(m_defaultParams->getDetectionOptions()));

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
  auto block = m_links.block();

  // As the size fields in the step "Margins": three digits before the decimal point, in pixels four.
  const double widestSize = (units == PIXELS) ? 9999 : (units == MILLIMETRES) ? 999.9 : 99.99;
  for (QDoubleSpinBox* spinBox : {widthSpinBox, heightSpinBox}) {
    core::WidgetUtils::setUpLengthField(spinBox, units, widestSize);
  }

  updatePageRectSize(m_params.pageRect().size());
}

void OptionsWidget::setupUiConnections() {
  m_links.bind(widthSpinBox, &QDoubleSpinBox::valueChanged, this, &OptionsWidget::dimensionsChangedLocally);
  m_links.bind(heightSpinBox, &QDoubleSpinBox::valueChanged, this, &OptionsWidget::dimensionsChangedLocally);
  // Only the button that gets checked acts. Not on "pressed": the user may still move off the button.
  const auto connectMode
      = [this](QAbstractButton* button, void (OptionsWidget::*handler)(AutoManualMode), const AutoManualMode mode) {
          m_links.bind(button, &QAbstractButton::toggled, this, [this, handler, mode](const bool checked) {
            if (checked) {
              (this->*handler)(mode);
            }
          });
        };
  connectMode(contentDetectAutoBtn, &OptionsWidget::contentDetectToggled, MODE_AUTO);
  connectMode(contentDetectManualBtn, &OptionsWidget::contentDetectToggled, MODE_MANUAL);
  connectMode(contentDetectDisableBtn, &OptionsWidget::contentDetectToggled, MODE_DISABLED);
  connectMode(pageDetectAutoBtn, &OptionsWidget::pageDetectToggled, MODE_AUTO);
  connectMode(pageDetectManualBtn, &OptionsWidget::pageDetectToggled, MODE_MANUAL);
  connectMode(pageDetectDisableBtn, &OptionsWidget::pageDetectToggled, MODE_DISABLED);
  m_links.bind(fineTuneBtn, &QAbstractButton::toggled, this, &OptionsWidget::fineTuningChanged);
  m_links.bind(fillFactorSpinBox, &QSpinBox::valueChanged, this, &OptionsWidget::detectionOptionsChanged);
  m_links.bind(borderToleranceSpinBox, &QSpinBox::valueChanged, this, &OptionsWidget::detectionOptionsChanged);
  m_links.bind(ignorePageBoxCB, &QAbstractButton::toggled, this, &OptionsWidget::detectionOptionsChanged);
  m_links.bind(applyToBtn, &QAbstractButton::clicked, this, &OptionsWidget::showApplyToDialog);
}

}  // namespace select_content
