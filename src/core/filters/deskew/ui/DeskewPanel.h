// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_DESKEWPANEL_H_
#define SCANTAILOR_DESKEW_DESKEWPANEL_H_

#include <QWidget>
#include <memory>
#include "../DeskewParams.h"

namespace deskew {
namespace Ui {
class DeskewPanel;
}
class Params;

class DeskewPanel : public QWidget {
  Q_OBJECT
 public:
  explicit DeskewPanel(QWidget* parent = nullptr);
  ~DeskewPanel() override;
  void setProfileMode();
  void loadProfile(const DeskewParams& params);
  DeskewParams profile() const;
  void clearPage();
  void loadPage(const Params& params);

 signals:
  void angleEdited(double degrees);
  void obliqueAngleEdited(double degrees);
  void modeChanged(bool automatic);
  void obliqueModeChanged(bool automatic);
  void detectionChanged(deskew::SkewDetection detection);

 private:
  void load(double degrees, AutoManualMode mode, SkewDetection detection, bool autoOblique);
  void updateAvailability();

  std::unique_ptr<Ui::DeskewPanel> m_ui;
  bool m_profile = false;
};
}  // namespace deskew
#endif  // SCANTAILOR_DESKEW_DESKEWPANEL_H_
