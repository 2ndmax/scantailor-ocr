// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "BinarizationPanel.h"

#include <QScopedValueRollback>
#include "WidgetUtils.h"
#include "ui_BinarizationPanel.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QLocale>

namespace output {
namespace {
struct MethodInfo {
  BinarizationMethod method;
  const char* name;
  const char* toolTip;
};

const MethodInfo kMethods[] = {
    {T_OTSU, "Otsu",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "One threshold for the whole page. Fast; suited to clean pages with even "
                       "lighting.")},
    {T_SAUVOLA, "Sauvola",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "Local threshold from the mean and the contrast around each pixel. A good "
                       "general choice for printed text.")},
    {T_WOLF, "Wolf",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "A variant of Sauvola for low contrast, with a lower and an upper bound.")},
    {T_FOX, "Fox", QT_TRANSLATE_NOOP("BinarizationMethods", "Wolf combined with the contrast measure of Singh.")},
    {T_WINDOW, "Window",
     QT_TRANSLATE_NOOP("BinarizationMethods", "Local threshold with windows that adapt to the content.")},
    {T_BRADLEY, "Bradley",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "Compares each pixel with the mean of its surroundings. Simple and "
                       "fast.")},
    {T_GRAD, "Grad", QT_TRANSLATE_NOOP("BinarizationMethods", "Threshold from the gradients of the page.")},
    {T_EDGEPLUS, "EdgePlus",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "Strengthens the edges of the letters against their surroundings "
                       "before the threshold.")},
    {T_BLURDIV, "BlurDiv",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "Divides by a blurred copy of the page before the threshold, which "
                       "evens out the paper.")},
    {T_EDGEDIV, "EdgeDiv", QT_TRANSLATE_NOOP("BinarizationMethods", "EdgePlus and BlurDiv combined.")},
    {T_GATOS, "Gatos",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "Estimates the paper first, then thresholds by the distance to it. For "
                       "yellowed, stained or unevenly lit pages.")},
    {T_NICK, "Nick",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "A variant of Niblack with little noise on empty paper. For faint print on "
                       "old documents.")},
    {T_SINGH, "Singh",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "Local threshold from the mean and the local contrast, computed quickly.")},
    {T_ROBUST, "Robust",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "Finds dark letters against a brighter surround, hardly affected by "
                       "shadows, for example near the spine.")},
    {T_MULTISCALE, "MultiScale",
     QT_TRANSLATE_NOOP("BinarizationMethods",
                       "Combines thresholds over several window sizes. For pages with "
                       "text of very different sizes.")},
};

void fillBinarizationMethodBox(QComboBox* box) {
  for (const MethodInfo& info : kMethods) {
    box->addItem(QString::fromLatin1(info.name), info.method);
    box->setItemData(box->count() - 1, QCoreApplication::translate("BinarizationMethods", info.toolTip),
                     Qt::ToolTipRole);
  }
}

QString binarizationCoefToolTip(const BinarizationMethod method) {
  return QCoreApplication::translate("BinarizationMethods", "Strength of the method. Default value is %1.")
      .arg(QLocale().toString(BlackWhiteOptions::defaultValues(method).coef));
}
}  // namespace

BinarizationPanel::BinarizationPanel(QWidget* parent)
    : QWidget(parent), m_ui(std::make_unique<Ui::BinarizationPanel>()) {
  m_ui->setupUi(this);
  fillBinarizationMethodBox(m_ui->thresholdMethodBox);
  core::WidgetUtils::setNumberFieldWidth(m_ui->methodWindowSize, 999);
  for (QAbstractSpinBox* field : std::initializer_list<QAbstractSpinBox*>{
           m_ui->methodDelta, m_ui->methodCoef, m_ui->lowerBoundSB, m_ui->upperBoundSB, m_ui->coloredDimmingSB}) {
    core::WidgetUtils::setNumberFieldWidth(field, -100, 0);
  }

  connect(m_ui->thresholdMethodBox, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (m_loading || index < 0) {
      return;
    }
    m_options.setBinarizationMethod(static_cast<BinarizationMethod>(m_ui->thresholdMethodBox->itemData(index).toInt()));
    showMethod();
    emit edited(Edit::Selection);
  });

  // Keep the original precision of every field the user hasn't touched, even across method switches.
  using Values = BlackWhiteOptions::MethodValues;
  const auto bindMethod = [this](auto* field, auto signal, auto member) {
    connect(field, signal, this, [this, member](auto value) {
      if (m_loading) {
        return;
      }
      auto values = m_options.values();
      values.*member = value;
      m_options.setValues(m_options.getBinarizationMethod(), values);
      emit edited(Edit::MethodParameter);
    });
  };
  bindMethod(m_ui->methodDelta, &QSpinBox::valueChanged, &Values::thresholdAdjustment);
  bindMethod(m_ui->methodWindowSize, &QSpinBox::valueChanged, &Values::windowSize);
  bindMethod(m_ui->methodCoef, &QDoubleSpinBox::valueChanged, &Values::coef);

  const auto bindCommon = [this](auto* field, auto signal, auto setter, Edit edit) {
    connect(field, signal, this, [this, setter, edit](auto value) {
      if (!m_loading) {
        (m_options.*setter)(value);
        emit edited(edit);
      }
    });
  };
  using BW = BlackWhiteOptions;
  bindCommon(m_ui->lowerBoundSB, &QSpinBox::valueChanged, &BW::setLowerBound, Edit::CommonParameter);
  bindCommon(m_ui->upperBoundSB, &QSpinBox::valueChanged, &BW::setUpperBound, Edit::CommonParameter);
  bindCommon(m_ui->coloredDimmingSB, &QDoubleSpinBox::valueChanged, &BW::setColoredDimming, Edit::CommonParameter);
  bindCommon(m_ui->savitzkyGolaySmoothingCB, &QCheckBox::toggled, &BW::setSavitzkyGolaySmoothingEnabled,
             Edit::Selection);
  bindCommon(m_ui->morphologicalSmoothingCB, &QCheckBox::toggled, &BW::setMorphologicalSmoothingEnabled,
             Edit::Selection);
  load(BlackWhiteOptions());
}

BinarizationPanel::~BinarizationPanel() = default;

void BinarizationPanel::showMethod() {
  const QScopedValueRollback<bool> loading(m_loading, true);
  const auto method = m_options.getBinarizationMethod();
  const auto values = m_options.values();
  m_ui->methodDelta->setValue(values.thresholdAdjustment);
  const bool local = method != T_OTSU;
  m_ui->methodWindowSize->setVisible(local);
  m_ui->windowSizeLabel->setVisible(local);
  m_ui->methodCoef->setVisible(local);
  m_ui->methodCoefLabel->setVisible(local);
  if (local) {
    m_ui->methodWindowSize->setValue(values.windowSize);
    m_ui->methodCoef->setValue(values.coef);
    m_ui->methodCoef->setToolTip(binarizationCoefToolTip(method));
  }
}

void BinarizationPanel::load(const BlackWhiteOptions& options) {
  const QScopedValueRollback<bool> loading(m_loading, true);
  m_options = options;
  m_ui->thresholdMethodBox->setCurrentIndex(m_ui->thresholdMethodBox->findData(options.getBinarizationMethod()));
  showMethod();
  m_ui->lowerBoundSB->setValue(options.getLowerBound());
  m_ui->upperBoundSB->setValue(options.getUpperBound());
  m_ui->coloredDimmingSB->setValue(options.getColoredDimming());
  m_ui->savitzkyGolaySmoothingCB->setChecked(options.isSavitzkyGolaySmoothingEnabled());
  m_ui->morphologicalSmoothingCB->setChecked(options.isMorphologicalSmoothingEnabled());
}

void BinarizationPanel::save(BlackWhiteOptions& options) const {
  // Illumination and color segmentation belong to other panels.
  options.setBinarizationMethod(m_options.getBinarizationMethod());
  for (const auto& info : kMethods) {
    options.setValues(info.method, m_options.values(info.method));
  }
  options.setLowerBound(m_options.getLowerBound());
  options.setUpperBound(m_options.getUpperBound());
  options.setColoredDimming(m_options.getColoredDimming());
  options.setSavitzkyGolaySmoothingEnabled(m_options.isSavitzkyGolaySmoothingEnabled());
  options.setMorphologicalSmoothingEnabled(m_options.isMorphologicalSmoothingEnabled());
}
}  // namespace output
