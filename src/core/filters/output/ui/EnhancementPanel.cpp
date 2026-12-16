// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "EnhancementPanel.h"

#include "../ColorCommonOptions.h"
#include "WidgetUtils.h"
#include "ui_EnhancementPanel.h"

namespace output {
EnhancementPanel::EnhancementPanel(QWidget* parent) : QWidget(parent), m_ui(std::make_unique<Ui::EnhancementPanel>()) {
  auto& ui = *m_ui;
  ui.setupUi(this);
  core::WidgetUtils::alignLabelColumns({ui.chromaOptionsLayout, ui.subtractBgOptionsLayout, ui.knnOptionsLayout,
                                        ui.wienerOptionsLayout, ui.sharpenOptionsLayout},
                                       1);

  const auto toggle = [this](QCheckBox* box, QWidget* panel) {
    connect(box, &QAbstractButton::toggled, this, [this, panel](bool on) {
      display(panel, on);
      emit edited(false);
    });
  };
  const auto filter = [this, toggle](QCheckBox* box, QWidget* panel, QDoubleSpinBox* field, double& strength) {
    toggle(box, panel);
    core::WidgetUtils::setNumberFieldWidth(field, -100, 0);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, &strength](double value) {
      strength = value;
      emit edited(true);
    });
  };
  toggle(ui.chromaCB, ui.chromaOptionsWidget);
  filter(ui.subtractBgCB, ui.subtractBgOptionsWidget, ui.subtractBgCoef, m_subtractBg);
  filter(ui.knnCB, ui.knnOptionsWidget, ui.knnCoef, m_knn);
  filter(ui.wienerCB, ui.wienerOptionsWidget, ui.wienerCoef, m_wiener);
  filter(ui.sharpenCB, ui.sharpenOptionsWidget, ui.sharpenCoef, m_sharpen);
  connect(ui.subtractBgWhiteCB, &QAbstractButton::toggled, this, [this] { emit edited(false); });
  for (auto* field : {ui.chromaRadius, ui.subtractBgRadius, ui.knnRadius, ui.wienerWindowSize, ui.sharpenRadius,
                      ui.chromaGrayLimit}) {
    if (field == ui.chromaGrayLimit) {
      core::WidgetUtils::setNumberFieldWidth(field, -100, 0);
    } else {
      core::WidgetUtils::setNumberFieldWidth(field, 999);
    }
    connect(field, &QSpinBox::valueChanged, this, [this] { emit edited(true); });
  }
}

EnhancementPanel::~EnhancementPanel() = default;

int EnhancementPanel::fieldIndent() const {
  return 15 + m_ui->chromaOptionsLayout->horizontalSpacing();
}

void EnhancementPanel::display(QWidget* panel, bool enabled) const {
  panel->setVisible(enabled || m_inactive == Inactive::Disable);
  panel->setEnabled(enabled);
}

void EnhancementPanel::load(const ColorCommonOptions& options, Inactive inactive) {
  const QSignalBlocker block(this);
  m_inactive = inactive;
  auto& ui = *m_ui;
  const auto set = [this](QCheckBox* box, QWidget* panel, QDoubleSpinBox* field, double& last, double value) {
    if (value > 0) {
      last = value;
    }
    box->setChecked(value > 0);
    display(panel, box->isChecked());
    const QSignalBlocker blocker(field);
    field->setValue(last);
  };
  ui.chromaCB->setChecked(options.chromaDenoise());
  display(ui.chromaOptionsWidget, options.chromaDenoise());
  ui.chromaRadius->setValue(options.chromaRadius());
  ui.chromaGrayLimit->setValue(options.chromaGrayLimit());
  set(ui.subtractBgCB, ui.subtractBgOptionsWidget, ui.subtractBgCoef, m_subtractBg, options.subtractBackgroundCoef());
  ui.subtractBgRadius->setValue(options.subtractBackgroundRadius());
  ui.subtractBgWhiteCB->setChecked(options.subtractBackgroundWhite());
  set(ui.knnCB, ui.knnOptionsWidget, ui.knnCoef, m_knn, options.knnCoef());
  ui.knnRadius->setValue(options.knnRadius());
  set(ui.sharpenCB, ui.sharpenOptionsWidget, ui.sharpenCoef, m_sharpen, options.sharpenCoef());
  ui.sharpenRadius->setValue(options.sharpenRadius());
  set(ui.wienerCB, ui.wienerOptionsWidget, ui.wienerCoef, m_wiener, options.wienerCoef());
  ui.wienerWindowSize->setValue(options.wienerWindowSize());
}

void EnhancementPanel::save(ColorCommonOptions& options) const {
  const auto& ui = *m_ui;
  options.setChromaDenoise(ui.chromaCB->isChecked());
  options.setChromaRadius(ui.chromaRadius->value());
  options.setChromaGrayLimit(ui.chromaGrayLimit->value());
  options.setSubtractBackgroundCoef(ui.subtractBgCB->isChecked() ? m_subtractBg : 0.0);
  options.setSubtractBackgroundRadius(ui.subtractBgRadius->value());
  options.setSubtractBackgroundWhite(ui.subtractBgWhiteCB->isChecked());
  options.setKnnCoef(ui.knnCB->isChecked() ? m_knn : 0.0);
  options.setKnnRadius(ui.knnRadius->value());
  options.setSharpenCoef(ui.sharpenCB->isChecked() ? m_sharpen : 0.0);
  options.setSharpenRadius(ui.sharpenRadius->value());
  options.setWienerCoef(ui.wienerCB->isChecked() ? m_wiener : 0.0);
  options.setWienerWindowSize(ui.wienerWindowSize->value());
}
}  // namespace output
