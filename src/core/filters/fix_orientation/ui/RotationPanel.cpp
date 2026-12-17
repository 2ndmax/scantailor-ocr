// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "RotationPanel.h"
#include <core/gui/IconProvider.h>
#include "ui_RotationPanel.h"

namespace fix_orientation {
RotationPanel::RotationPanel(QWidget* parent) : QWidget(parent), m_ui(std::make_unique<Ui::RotationPanel>()) {
  m_ui->setupUi(this);
  auto& icons = IconProvider::getInstance();
  m_ui->rotateLeftBtn->setIcon(icons.getIcon("object-rotate-left"));
  m_ui->rotateRightBtn->setIcon(icons.getIcon("object-rotate-right"));
  connect(m_ui->rotateLeftBtn, &QToolButton::clicked, this, [this] { turn(false); });
  connect(m_ui->rotateRightBtn, &QToolButton::clicked, this, [this] { turn(true); });
}
RotationPanel::~RotationPanel() = default;

void RotationPanel::setProfileMode() {
  m_ui->rotateLeftBtn->setToolTip(tr("Rotate new pages a quarter turn counterclockwise."));
  m_ui->rotateRightBtn->setToolTip(tr("Rotate new pages a quarter turn clockwise."));
}

void RotationPanel::turn(bool clockwise) {
  auto next = m_rotation;
  if (clockwise) {
    next.nextClockwiseDirection();
  } else {
    next.prevClockwiseDirection();
  }
  setRotation(next);
  emit rotationEdited(next);
}

void RotationPanel::setRotation(OrthogonalRotation rotation) {
  m_rotation = rotation;
  const int degrees = rotation.toDegrees();
  const QIcon icon = IconProvider::getInstance().getIcon(QStringLiteral("orientation-%1").arg(degrees));
  m_ui->rotationIndicator->setPixmap(icon.pixmap(32, 32));
  m_ui->rotationAngleLabel->setText(QStringLiteral("%1\u00B0").arg(degrees));
}
}  // namespace fix_orientation
