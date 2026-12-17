// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DetectionPanel.h"

#include <QSignalBlocker>

#include "../Params.h"
#include "WidgetUtils.h"
#include "ui_DetectionPanel.h"

namespace select_content {
DetectionPanel::DetectionPanel(QWidget* parent) : QWidget(parent), m_ui(std::make_unique<Ui::DetectionPanel>()) {
  m_ui->setupUi(this);
  m_ui->pageDetectionWidget->hide();
  for (auto* field : {m_ui->fillFactorSpinBox, m_ui->borderToleranceSpinBox, m_ui->pageDetectionToleranceSB}) {
    core::WidgetUtils::setNumberFieldWidth(field, 100);
  }

  m_pageModes.addButton(m_ui->pageDetectDisableBtn, MODE_DISABLED);
  m_pageModes.addButton(m_ui->pageDetectAutoBtn, MODE_AUTO);
  m_pageModes.addButton(m_ui->pageDetectManualBtn, MODE_MANUAL);
  m_contentModes.addButton(m_ui->contentDetectDisableBtn, MODE_DISABLED);
  m_contentModes.addButton(m_ui->contentDetectAutoBtn, MODE_AUTO);
  m_contentModes.addButton(m_ui->contentDetectManualBtn, MODE_MANUAL);

  connect(&m_pageModes, &QButtonGroup::idToggled, this, [this](int id, bool checked) {
    if (checked) {
      m_ui->pageDetectOptions->setEnabled(id != MODE_DISABLED);
      m_ui->fineTuneBtn->setEnabled(id == MODE_AUTO);
      m_ui->pageDetectionWidget->setEnabled(id == MODE_AUTO);
      m_ui->dimensionsWidget->setEnabled(id == MODE_MANUAL);
      emit pageModeChanged(static_cast<AutoManualMode>(id));
    }
  });
  connect(&m_contentModes, &QButtonGroup::idToggled, this, [this](int id, bool checked) {
    if (checked) {
      m_ui->contentDetectOptions->setEnabled(id == MODE_AUTO);
      emit contentModeChanged(static_cast<AutoManualMode>(id));
    }
  });
  connect(m_ui->fineTuneBtn, &QCheckBox::toggled, this, &DetectionPanel::fineTuningChanged);
  const auto changed = [this] { emit detectionOptionsChanged(detectionOptions()); };
  connect(m_ui->fillFactorSpinBox, &QSpinBox::valueChanged, this, changed);
  connect(m_ui->borderToleranceSpinBox, &QSpinBox::valueChanged, this, changed);
  connect(m_ui->ignorePageBoxCB, &QCheckBox::toggled, this, changed);
  connect(m_ui->widthSpinBox, &QDoubleSpinBox::valueChanged, this,
          [this](double value) { emit dimensionChanged(Qt::Horizontal, value); });
  connect(m_ui->heightSpinBox, &QDoubleSpinBox::valueChanged, this,
          [this](double value) { emit dimensionChanged(Qt::Vertical, value); });
}

DetectionPanel::~DetectionPanel() = default;

void DetectionPanel::loadProfile(const SelectContentParams& profile, Units units) {
  const QSignalBlocker blocker(this);
  // Only a concrete page can have a hand-drawn content box.
  if (!m_ui->contentDetectManualBtn->isHidden()) {
    m_ui->contentDetectManualBtn->hide();
    m_ui->pageDetectionWidget->show();
    m_ui->pageDetectManualBtn->setToolTip(tr("Use a page box of the size set below for new pages."));
    core::WidgetUtils::alignLabelColumns(
        {m_ui->pageDetectionGridLayout, m_ui->dimensionsGrid, m_ui->contentDetectOptionsGrid});
  }
  setUnits(units);
  load(profile.pageDetectMode, profile.contentDetectEnabled ? MODE_AUTO : MODE_DISABLED, profile.fineTuneCorners,
       profile.detectionOptions);
  setPageSize(profile.pageRectSize);
  m_ui->pageDetectionBoxWidthSB->setValue(profile.getPageDetectionBox().width());
  m_ui->pageDetectionBoxHeightSB->setValue(profile.getPageDetectionBox().height());
  m_ui->pageDetectionToleranceSB->setValue(qRound(profile.getPageDetectionTolerance() * 100));
}

SelectContentParams DetectionPanel::profile() const {
  SelectContentParams params(QSizeF(m_ui->widthSpinBox->value(), m_ui->heightSpinBox->value()),
                             m_contentModes.checkedId() == MODE_AUTO,
                             static_cast<AutoManualMode>(m_pageModes.checkedId()), m_ui->fineTuneBtn->isChecked());
  params.detectionOptions = detectionOptions();
  params.setPageDetectionBox(QSizeF(m_ui->pageDetectionBoxWidthSB->value(), m_ui->pageDetectionBoxHeightSB->value()));
  params.setPageDetectionTolerance(m_ui->pageDetectionToleranceSB->value() / 100.0);
  return params;
}

void DetectionPanel::loadPage(const Params& params, const DetectionOptions& defaults) {
  load(params.pageDetectionMode(), params.contentDetectionMode(), params.isFineTuningEnabled(),
       params.detectionOptions().value_or(defaults));
}

void DetectionPanel::load(AutoManualMode page, AutoManualMode content, bool fineTune, const DetectionOptions& options) {
  const QSignalBlocker blocker(this);
  setPageMode(page);
  setContentMode(content);
  m_ui->fineTuneBtn->setChecked(fineTune);
  m_ui->fillFactorSpinBox->setValue(options.fillFactor());
  m_ui->borderToleranceSpinBox->setValue(options.borderTolerance());
  m_ui->ignorePageBoxCB->setChecked(options.ignorePageBox());
}

DetectionOptions DetectionPanel::detectionOptions() const {
  return DetectionOptions(m_ui->fillFactorSpinBox->value(), m_ui->borderToleranceSpinBox->value(),
                          m_ui->ignorePageBoxCB->isChecked());
}

void DetectionPanel::setPageMode(AutoManualMode mode) {
  const QSignalBlocker blocker(this);
  m_pageModes.button(mode)->setChecked(true);
}

void DetectionPanel::setContentMode(AutoManualMode mode) {
  const QSignalBlocker blocker(this);
  m_contentModes.button(mode)->setChecked(true);
}

void DetectionPanel::setUnits(Units units) {
  const QSignalBlocker blocker(this);
  const double widestSize = (units == PIXELS) ? 9999 : (units == MILLIMETRES) ? 999.9 : 99.99;
  for (auto* field :
       {m_ui->widthSpinBox, m_ui->heightSpinBox, m_ui->pageDetectionBoxWidthSB, m_ui->pageDetectionBoxHeightSB}) {
    core::WidgetUtils::setUpLengthField(field, units, widestSize);
  }
}

void DetectionPanel::setPageSize(const QSizeF& size) {
  const QSignalBlocker blocker(this);
  m_ui->widthSpinBox->setValue(size.width());
  m_ui->heightSpinBox->setValue(size.height());
}
}  // namespace select_content
