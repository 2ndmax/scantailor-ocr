// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_SELECT_CONTENT_DETECTIONPANEL_H_
#define SCANTAILOR_SELECT_CONTENT_DETECTIONPANEL_H_

#include <Units.h>
#include <QButtonGroup>
#include <QWidget>
#include <memory>
#include "../SelectContentParams.h"

namespace select_content {
namespace Ui {
class DetectionPanel;
}
class Params;

class DetectionPanel : public QWidget {
  Q_OBJECT
 public:
  explicit DetectionPanel(QWidget* parent = nullptr);
  ~DetectionPanel() override;

  void loadProfile(const SelectContentParams& profile, Units units);
  SelectContentParams profile() const;

  void loadPage(const Params& params, const DetectionOptions& defaults);
  void setUnits(Units units);
  void setPageSize(const QSizeF& size);
  void setPageMode(AutoManualMode mode);
  void setContentMode(AutoManualMode mode);

 signals:
  void pageModeChanged(AutoManualMode mode);
  void contentModeChanged(AutoManualMode mode);
  void fineTuningChanged(bool enabled);
  void detectionOptionsChanged(const select_content::DetectionOptions& options);
  void dimensionChanged(Qt::Orientation axis, double value);

 private:
  void load(AutoManualMode page, AutoManualMode content, bool fineTune, const DetectionOptions& options);
  DetectionOptions detectionOptions() const;

  std::unique_ptr<Ui::DetectionPanel> m_ui;
  QButtonGroup m_pageModes;
  QButtonGroup m_contentModes;
};
}  // namespace select_content
#endif  // SCANTAILOR_SELECT_CONTENT_DETECTIONPANEL_H_
