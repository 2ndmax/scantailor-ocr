// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DeskewPanel.h"
#include <QButtonGroup>
#include <QSignalBlocker>
#include "../Params.h"
#include "WidgetUtils.h"
#include "ui_DeskewPanel.h"

namespace deskew {
DeskewPanel::DeskewPanel(QWidget* parent) : QWidget(parent), m_ui(std::make_unique<Ui::DeskewPanel>()) {
  m_ui->setupUi(this);
  auto& ui = *m_ui;
  ui.angleSpinBox->setRange(-MAX_DESKEW_ANGLE_DEG, MAX_DESKEW_ANGLE_DEG);
  for (auto* spin : {ui.angleSpinBox, ui.obliqueSpinBox}) {
    spin->setSuffix(QChar(0x00B0));
    core::WidgetUtils::setNumberFieldWidth(spin, -MAX_DESKEW_ANGLE_DEG);
  }
  ui.detectionComboBox->addItem(tr("Content"), DETECT_CONTENT);
  ui.detectionComboBox->addItem(tr("Top page edge"), DETECT_TOP_EDGE);
  auto* rotation = new QButtonGroup(this);
  rotation->addButton(ui.autoBtn);
  rotation->addButton(ui.manualBtn);
  auto* oblique = new QButtonGroup(this);
  oblique->addButton(ui.obliqueAutoBtn);
  oblique->addButton(ui.obliqueManualBtn);
  connect(ui.autoBtn, &QAbstractButton::toggled, this, [this](bool automatic) {
    updateAvailability();
    emit modeChanged(automatic);
  });
  connect(ui.obliqueAutoBtn, &QAbstractButton::toggled, this, &DeskewPanel::obliqueModeChanged);
  connect(ui.angleSpinBox, &QDoubleSpinBox::valueChanged, this,
          [this](double value) { emit angleEdited(spinBoxToDegrees(value)); });
  connect(ui.obliqueSpinBox, &QDoubleSpinBox::valueChanged, this, &DeskewPanel::obliqueAngleEdited);
  connect(ui.detectionComboBox, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (index >= 0) {
      emit detectionChanged(static_cast<SkewDetection>(m_ui->detectionComboBox->itemData(index).toInt()));
    }
  });
}
DeskewPanel::~DeskewPanel() = default;

void DeskewPanel::setProfileMode() {
  m_profile = true;
  auto& ui = *m_ui;
  ui.obliqueLabel->hide();
  ui.obliqueSpinBox->hide();
  ui.angleSpinBox->setKeyboardTracking(true);
  ui.autoBtn->setObjectName("deskewAutoBtn");
  ui.autoBtn->setToolTip(
      tr("Detect the rotation angle of new pages automatically, with the method chosen under \"Detection\"."));
  ui.manualBtn->setObjectName("deskewManualBtn");
  ui.manualBtn->setToolTip(tr("Use the angle set below for new pages."));
  ui.detectionComboBox->setObjectName("deskewDetectionCB");
  ui.detectionComboBox->setToolTip(
      tr("How Auto finds the angle of new pages: from the lines of the content, or from the top edge of the page "
         "(recommended for book scans with a dark background)."));
  ui.obliqueAutoBtn->setObjectName("deskewObliqueAutoBtn");
  ui.obliqueAutoBtn->setToolTip(tr("Run automatic oblique (shear) correction on new pages."));
  ui.obliqueManualBtn->setObjectName("deskewObliqueManualBtn");
  ui.obliqueManualBtn->setToolTip(tr("Leave the oblique (shear) angle alone on new pages."));
}

void DeskewPanel::loadProfile(const DeskewParams& params) {
  load(params.deskewAngleDeg, params.mode, params.detection, params.autoOblique);
}

DeskewParams DeskewPanel::profile() const {
  const auto& ui = *m_ui;
  DeskewParams params(spinBoxToDegrees(ui.angleSpinBox->value()), ui.autoBtn->isChecked() ? MODE_AUTO : MODE_MANUAL,
                      ui.obliqueAutoBtn->isChecked());
  params.detection = static_cast<SkewDetection>(ui.detectionComboBox->currentData().toInt());
  return params;
}

void DeskewPanel::clearPage() {
  const QSignalBlocker blocker(this);
  setEnabled(false);
  m_ui->autoBtn->setChecked(true);
  m_ui->angleSpinBox->setSpecialValueText("?");
  m_ui->angleSpinBox->setAlignment(Qt::AlignCenter);
  m_ui->angleSpinBox->setValue(m_ui->angleSpinBox->minimum());
  m_ui->obliqueSpinBox->setValue(0);
}

void DeskewPanel::loadPage(const Params& params) {
  const QSignalBlocker blocker(this);
  m_ui->angleSpinBox->setSpecialValueText("");
  m_ui->angleSpinBox->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  m_ui->obliqueSpinBox->setValue(params.obliqueAngle());
  load(params.deskewAngle(), params.mode(), params.detection(), params.autoOblique());
  setEnabled(true);
}

void DeskewPanel::load(double degrees, AutoManualMode mode, SkewDetection detection, bool autoOblique) {
  const QSignalBlocker blocker(this);
  auto& ui = *m_ui;
  (mode == MODE_AUTO ? ui.autoBtn : ui.manualBtn)->setChecked(true);
  (autoOblique ? ui.obliqueAutoBtn : ui.obliqueManualBtn)->setChecked(true);
  ui.angleSpinBox->setValue(degreesToSpinBox(degrees));
  ui.detectionComboBox->setCurrentIndex(ui.detectionComboBox->findData(detection));
  updateAvailability();
}

void DeskewPanel::updateAvailability() {
  const bool automatic = m_ui->autoBtn->isChecked();
  m_ui->angleSpinBox->setEnabled(!m_profile || !automatic);
  m_ui->detectionLabel->setEnabled(automatic);
  m_ui->detectionComboBox->setEnabled(automatic);
}
}  // namespace deskew
