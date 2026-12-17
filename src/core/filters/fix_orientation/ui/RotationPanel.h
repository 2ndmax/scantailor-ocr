// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FIX_ORIENTATION_ROTATIONPANEL_H_
#define SCANTAILOR_FIX_ORIENTATION_ROTATIONPANEL_H_

#include <QWidget>
#include <memory>
#include "OrthogonalRotation.h"

namespace fix_orientation {
namespace Ui {
class RotationPanel;
}

class RotationPanel : public QWidget {
  Q_OBJECT
 public:
  explicit RotationPanel(QWidget* parent = nullptr);
  ~RotationPanel() override;
  void setProfileMode();
  void setRotation(OrthogonalRotation rotation);
  OrthogonalRotation rotation() const { return m_rotation; }

 signals:
  void rotationEdited(OrthogonalRotation rotation);

 private:
  void turn(bool clockwise);

  std::unique_ptr<Ui::RotationPanel> m_ui;
  OrthogonalRotation m_rotation;
};
}  // namespace fix_orientation
#endif  // SCANTAILOR_FIX_ORIENTATION_ROTATIONPANEL_H_
