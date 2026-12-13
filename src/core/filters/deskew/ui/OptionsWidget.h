// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_OPTIONSWIDGET_H_
#define SCANTAILOR_DESKEW_OPTIONSWIDGET_H_

#include <memory>
#include <set>

#include "../Dependencies.h"
#include "../SkewDetection.h"
#include "../Params.h"
#include "AutoManualMode.h"
#include "PageOptionsWidget.h"
#include "PageId.h"
#include "ui_OptionsWidget.h"

namespace deskew {
class DeskewParams;
}

namespace deskew {
class Settings;

class OptionsWidget : public PageOptionsWidget, private Ui::OptionsWidget {
  Q_OBJECT
 public:
  OptionsWidget(std::shared_ptr<Settings> settings,
                std::shared_ptr<const deskew::DeskewParams> defaultParams,
                const PageSelectionAccessor& pageSelectionAccessor);

  ~OptionsWidget() override;

 signals:

  void manualDeskewAngleSet(double degrees);

  void manualObliqueAngleSet(double degrees);

 public slots:

  void manualDeskewAngleSetExternally(double degrees);

  void manualObliqueAngleSetExternally(double degrees);

 public:
  void preUpdateUI(const PageId& pageId);

  void postUpdateUI(const Params& params);

 private slots:

  void spinBoxValueChanged(double skewDegrees);

  void obliqueSpinBoxValueChanged(double obliqueDegrees);

  void modeChanged(bool autoMode);

  void obliqueModeChanged(bool autoMode);

  void detectionChanged(int index);

  void showDeskewDialog();

  void appliedTo(const std::set<PageId>& pages, bool applyDeskew, bool applyOblique);

 private:
  void updateDetectionIndication();

  void setSpinBoxUnknownState();

  void setSpinBoxKnownState(double angle);

  void setupUiConnections() override;

  static const double MAX_ANGLE;

  std::shared_ptr<Settings> m_settings;
  std::shared_ptr<const deskew::DeskewParams> m_defaultParams;
  Params m_params{0, 0, Dependencies(), MODE_AUTO, MODE_MANUAL};
};

}  // namespace deskew

#endif  // ifndef SCANTAILOR_DESKEW_OPTIONSWIDGET_H_
