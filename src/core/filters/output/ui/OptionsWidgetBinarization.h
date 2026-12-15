// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_BINARIZATIONOPTIONSWIDGET_H_
#define SCANTAILOR_OUTPUT_BINARIZATIONOPTIONSWIDGET_H_

#include <PageId.h>
#include <QTimer>
#include <QWidget>
#include <memory>

#include "../BlackWhiteOptions.h"

class QDoubleSpinBox;
class QSpinBox;

namespace output {
class Settings;

class OptionsWidgetBinarization : public QWidget {
  Q_OBJECT
 public:
  BinarizationMethod method() const { return m_method; }

  void updateUi(const PageId& pageId);

 signals:
  void stateChanged();
  void colorParamsChanged();

 protected:
  OptionsWidgetBinarization(std::shared_ptr<Settings> settings, BinarizationMethod method);
  void bindFields(QDoubleSpinBox* delta, QSpinBox* windowSize = nullptr, QDoubleSpinBox* coef = nullptr);

 private:
  template <typename T>
  void store(T BlackWhiteOptions::MethodValues::* field, T value);

  std::shared_ptr<Settings> m_settings;
  BinarizationMethod m_method;
  PageId m_pageId;
  QTimer m_delayedStateChanger;
  QDoubleSpinBox* m_delta = nullptr;
  QSpinBox* m_windowSize = nullptr;
  QDoubleSpinBox* m_coef = nullptr;
  bool m_loading = false;
};
}  // namespace output
#endif  // SCANTAILOR_OUTPUT_BINARIZATIONOPTIONSWIDGET_H_
