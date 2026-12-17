// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTCONTROLS_H_
#define SCANTAILOR_OUTPUT_OUTPUTCONTROLS_H_

#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QGridLayout>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QWidget>
#include <cmath>
#include <initializer_list>
#include <optional>

#include "../ColorParams.h"
#include "../OutputOptions.h"
#include "BinarizationMethods.h"
#include "CoreUtils.h"
#include "WidgetUtils.h"

namespace output::controls {

// Both DefaultParamsDialog and output::OptionsWidget expose identically named UI widgets for Output settings.
template <typename Form>
void setupCommonControls(Form& ui) {
  fillBinarizationMethodBox(ui.thresholdMethodBox);

  // Common resolutions; others can be typed in.
  for (const int dpi : {300, 400, 600, 1200}) {
    ui.dpiSelector->addItem(core::CoreUtils::dpiText(dpi));
  }
  ui.dpiSelector->setValidator(core::WidgetUtils::createDpiValidator(ui.dpiSelector));
  core::WidgetUtils::setDpiFieldWidth(ui.dpiSelector);

  ui.binarizationOptions->setContentsMargins(ui.denoisingOptions->fieldIndent(), 0, 0, 0);
  core::WidgetUtils::setNumberFieldWidth(ui.coloredDimmingSB, -100, 0);
}

template <typename Form>
void loadBinarization(Form& ui, const BlackWhiteOptions& blackWhite) {
  ui.savitzkyGolaySmoothingCB->setChecked(blackWhite.isSavitzkyGolaySmoothingEnabled());
  ui.morphologicalSmoothingCB->setChecked(blackWhite.isMorphologicalSmoothingEnabled());
  ui.coloredDimmingSB->setValue(blackWhite.getColoredDimming());
  ui.thresholdMethodBox->setCurrentIndex(ui.thresholdMethodBox->findData(blackWhite.getBinarizationMethod()));
}

template <typename Form>
void displayColorMode(Form& ui, const ColorMode colorMode) {
  const bool thresholdOptionsVisible = (colorMode == MIXED) || (colorMode == BLACK_AND_WHITE);
  const bool pictureShapeVisible = (colorMode == MIXED);
  const bool splittingOptionsVisible = (colorMode == MIXED);

  ui.thresholdOptions->setEnabled(thresholdOptionsVisible);
  ui.despecklePanel->setEnabled(thresholdOptionsVisible);
  ui.pictureShapeOptions->setEnabled(pictureShapeVisible);
  ui.splittingOptions->setEnabled(splittingOptionsVisible);

  ui.fillingOptions->setColorMode(colorMode);
  ui.savitzkyGolaySmoothingCB->setEnabled(thresholdOptionsVisible);
  ui.morphologicalSmoothingCB->setEnabled(thresholdOptionsVisible);
}

template <typename Form>
void updateDespeckleEnabled(Form& ui, const bool enabled) {
  ui.despeckleSlider->setEnabled(enabled);
  ui.despeckleValueLabel->setEnabled(enabled);
}

template <typename Form>
void loadDespeckle(Form& ui, const double despeckleLevel) {
  const bool enabled = (despeckleLevel != 0.0);
  ui.despeckleCB->setChecked(enabled);
  if (enabled) {
    ui.despeckleSlider->setValue(qRound(10 * despeckleLevel));
  }
  updateDespeckleEnabled(ui, enabled);
  core::WidgetUtils::showSliderValue(ui.despeckleSlider, ui.despeckleValueLabel, 0.1 * ui.despeckleSlider->value());
}

template <typename Form>
double saveDespeckle(const Form& ui) {
  return ui.despeckleCB->isChecked() ? (0.1 * ui.despeckleSlider->value()) : 0.0;
}

inline std::optional<int> validateDpiInput(QWidget* parent,
                                           QComboBox* dpiSelector,
                                           bool& checkingDpi,
                                           const int fallbackDpi) {
  // The message box takes the focus, which finishes editing a second time.
  if (checkingDpi) {
    return std::nullopt;
  }
  bool ok = false;
  const int dpi = core::CoreUtils::dpiFromText(dpiSelector->currentText(), &ok);
  if (!ok || (dpi < output::OutputOptions::MIN_DPI) || (dpi > output::OutputOptions::MAX_UI_DPI)) {
    checkingDpi = true;
    QMessageBox::warning(
        parent, QCoreApplication::translate("output::OptionsWidget", "Output Resolution"),
        QCoreApplication::translate("output::OptionsWidget", "The resolution must be between 72 and 1200 DPI."));
    {
      const QSignalBlocker blocker(dpiSelector);
      dpiSelector->setEditText(core::CoreUtils::dpiText(fallbackDpi));
    }
    checkingDpi = false;
    return std::nullopt;
  }
  return dpi;
}

}  // namespace output::controls

#endif  // SCANTAILOR_OUTPUT_OUTPUTCONTROLS_H_
