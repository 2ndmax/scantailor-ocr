// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OptionsWidgetBinarization.h"

#include <QDoubleSpinBox>
#include <QScopedValueRollback>
#include <QSpinBox>
#include <utility>

#include "../Settings.h"
#include "BinarizationMethods.h"
#include "WidgetUtils.h"

namespace output {
OptionsWidgetBinarization::OptionsWidgetBinarization(std::shared_ptr<Settings> settings, BinarizationMethod method)
    : m_settings(std::move(settings)), m_method(method) {
  m_delayedStateChanger.setSingleShot(true);
  connect(&m_delayedStateChanger, &QTimer::timeout, this, &OptionsWidgetBinarization::stateChanged);
}

void OptionsWidgetBinarization::bindFields(QDoubleSpinBox* delta, QSpinBox* windowSize, QDoubleSpinBox* coef) {
  using Values = BlackWhiteOptions::MethodValues;
  m_delta = delta;
  m_windowSize = windowSize;
  m_coef = coef;
  core::WidgetUtils::setNumberFieldWidth(delta, -100, 0);
  connect(delta, &QDoubleSpinBox::valueChanged, this,
          [this](double value) { store(&Values::thresholdAdjustment, static_cast<int>(value)); });
  if (windowSize && coef) {
    coef->setToolTip(binarizationCoefToolTip(m_method));
    core::WidgetUtils::setNumberFieldWidth(windowSize, 999);
    core::WidgetUtils::setNumberFieldWidth(coef, -100, 0);
    connect(windowSize, &QSpinBox::valueChanged, this, [this](int value) { store(&Values::windowSize, value); });
    connect(coef, &QDoubleSpinBox::valueChanged, this, [this](double value) { store(&Values::coef, value); });
  }
}

void OptionsWidgetBinarization::updateUi(const PageId& pageId) {
  const QScopedValueRollback<bool> loading(m_loading, true);
  m_delayedStateChanger.stop();
  m_pageId = pageId;
  const auto values = m_settings->getParams(pageId).colorParams().blackWhiteOptions().values(m_method);
  m_delta->setValue(values.thresholdAdjustment);
  if (m_windowSize && m_coef) {
    m_windowSize->setValue(values.windowSize);
    m_coef->setValue(values.coef);
  }
}

template <typename T>
void OptionsWidgetBinarization::store(T BlackWhiteOptions::MethodValues::* field, T value) {
  if (m_loading) {
    return;
  }
  // Other panels share the page. Only replace the field the user edited.
  auto color = m_settings->getParams(m_pageId).colorParams();
  auto bw = color.blackWhiteOptions();
  auto values = bw.values(m_method);
  values.*field = value;
  bw.setValues(m_method, values);
  color.setBlackWhiteOptions(bw);
  m_settings->setColorParams(m_pageId, color);
  emit colorParamsChanged();
  m_delayedStateChanger.start(750);
}
}  // namespace output
