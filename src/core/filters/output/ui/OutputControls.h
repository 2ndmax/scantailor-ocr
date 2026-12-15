// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTCONTROLS_H_
#define SCANTAILOR_OUTPUT_OUTPUTCONTROLS_H_

#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QGridLayout>
#include <QLocale>
#include <QMessageBox>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QWidget>
#include <cmath>
#include <initializer_list>
#include <optional>

#include "../ColorParams.h"
#include "../DepthPerception.h"
#include "../DewarpingOptions.h"
#include "../OutputOptions.h"
#include "../PictureShapeOptions.h"
#include "../SplittingOptions.h"
#include "BinarizationMethods.h"
#include "CoreUtils.h"
#include "DewarpingMethodBox.h"
#include "WidgetUtils.h"

namespace output::controls {

// Both DefaultParamsDialog and output::OptionsWidget expose identically named UI widgets for Output settings.
template <typename Form>
void setupCommonControls(Form& ui) {
  auto tr = [](const char* text, const char* disambiguation = nullptr) {
    return QCoreApplication::translate("output::OptionsWidget", text, disambiguation);
  };

  ui.fillingColorBox->addItem(tr("Background"), FILL_BACKGROUND);
  ui.fillingColorBox->addItem(tr("White"), FILL_WHITE);
  ui.fillingColorBox->addItem(tr("Black"), FILL_BLACK);

  fillBinarizationMethodBox(ui.thresholdMethodBox);

  // The order follows color_reduction::Choice.
  ui.colorReductionCB->addItem(tr("None", "color reduction"));
  ui.colorReductionCB->addItem(tr("Posterize"));
  ui.colorReductionCB->addItem(tr("K-means"));

  ui.pictureShapeSelector->addItem(tr("Off"), OFF_SHAPE);
  ui.pictureShapeSelector->addItem(tr("Contour mask"), FREE_SHAPE);
  ui.pictureShapeSelector->addItem(tr("Rectangle"), RECTANGULAR_SHAPE);

  // Common resolutions; others can be typed in.
  for (const int dpi : {300, 400, 600, 1200}) {
    ui.dpiSelector->addItem(core::CoreUtils::dpiText(dpi));
  }
  ui.dpiSelector->setValidator(core::WidgetUtils::createDpiValidator(ui.dpiSelector));
  core::WidgetUtils::setDpiFieldWidth(ui.dpiSelector);

  DewarpingMethodBox::setUp(ui.dewarpingMethodBox, ui.dewarpingMethodLabel);
  ui.depthPerceptionSlider->setMinimum(qRound(DepthPerception::minValue() * 10));
  ui.depthPerceptionSlider->setMaximum(qRound(DepthPerception::maxValue() * 10));

  // The fields of the enhancement filters start at the same place; column 0 is the indent.
  core::WidgetUtils::alignLabelColumns({ui.chromaOptionsLayout, ui.subtractBgOptionsLayout, ui.knnOptionsLayout,
                                        ui.wienerOptionsLayout, ui.sharpenOptionsLayout},
                                       1);
  // The settings of the threshold method are indented below the method list, as the settings of
  // the enhancement filters below their check boxes (a 15 px indent column plus the spacing).
  const int methodIndent = 15 + ui.chromaOptionsLayout->horizontalSpacing();
  ui.binarizationOptions->setContentsMargins(methodIndent, 0, 0, 0);

  core::WidgetUtils::setNumberFieldWidth(ui.pictureShapeSensitivitySB, 100);
  for (QSpinBox* spinBox :
       {ui.chromaRadius, ui.subtractBgRadius, ui.knnRadius, ui.wienerWindowSize, ui.sharpenRadius}) {
    core::WidgetUtils::setNumberFieldWidth(spinBox, 999);
  }
  for (QAbstractSpinBox* spinBox : std::initializer_list<QAbstractSpinBox*>{
           ui.chromaGrayLimit, ui.subtractBgCoef, ui.knnCoef, ui.wienerCoef, ui.sharpenCoef, ui.coloredDimmingSB,
           ui.redAdjustmentSB, ui.greenAdjustmentSB, ui.blueAdjustmentSB, ui.reduceNoiseSB, ui.kmeansColorsSB,
           ui.posterizeLevelSB}) {
    core::WidgetUtils::setNumberFieldWidth(spinBox, -100, 0);
  }
}

template <typename Form>
void loadCommonColorOptions(Form& ui, const ColorCommonOptions& colorCommon, const BlackWhiteOptions& blackWhite) {
  ui.fillMarginsCB->setChecked(colorCommon.fillMargins());
  ui.fillOffcutCB->setChecked(colorCommon.fillOffcut());
  ui.fillOutsidePageBoxCB->setChecked(colorCommon.fillOutsidePageBox());
  ui.grayscaleOutputCB->setChecked(colorCommon.isGrayscaleOutput());
  ui.savitzkyGolaySmoothingCB->setChecked(blackWhite.isSavitzkyGolaySmoothingEnabled());
  ui.morphologicalSmoothingCB->setChecked(blackWhite.isMorphologicalSmoothingEnabled());
  ui.coloredDimmingSB->setValue(blackWhite.getColoredDimming());
  ui.fillingColorBox->setCurrentIndex(ui.fillingColorBox->findData(colorCommon.getFillingColor()));
  ui.thresholdMethodBox->setCurrentIndex(ui.thresholdMethodBox->findData(blackWhite.getBinarizationMethod()));
}

template <typename Form>
ColorMode currentColorMode(const Form& ui) {
  if (ui.colorModeMixedBtn->isChecked()) {
    return MIXED;
  }
  return ui.colorModeColorBtn->isChecked() ? COLOR_GRAYSCALE : BLACK_AND_WHITE;
}

template <typename Form>
void displayColorMode(Form& ui, const ColorMode colorMode) {
  ui.colorModeBWBtn->setChecked(colorMode == BLACK_AND_WHITE);
  ui.colorModeColorBtn->setChecked(colorMode == COLOR_GRAYSCALE);
  ui.colorModeMixedBtn->setChecked(colorMode == MIXED);

  const bool thresholdOptionsVisible = (colorMode == MIXED) || (colorMode == BLACK_AND_WHITE);
  const bool pictureShapeVisible = (colorMode == MIXED);
  const bool splittingOptionsVisible = (colorMode == MIXED);

  ui.thresholdOptions->setEnabled(thresholdOptionsVisible);
  ui.despecklePanel->setEnabled(thresholdOptionsVisible);
  ui.pictureShapeOptions->setEnabled(pictureShapeVisible);
  ui.splittingOptions->setEnabled(splittingOptionsVisible);

  // The areas to fill are used in every color mode, the color not in black and white.
  ui.fillingColorLabel->setEnabled(colorMode != BLACK_AND_WHITE);
  ui.fillingColorBox->setEnabled(colorMode != BLACK_AND_WHITE);
  ui.grayscaleOutputCB->setEnabled(colorMode != BLACK_AND_WHITE);
  ui.savitzkyGolaySmoothingCB->setEnabled(thresholdOptionsVisible);
  ui.morphologicalSmoothingCB->setEnabled(thresholdOptionsVisible);
  ui.colorSegmentationCB->setEnabled(thresholdOptionsVisible);
}

template <typename Form>
void displayEqualizeIllumination(Form& ui,
                                 const ColorMode colorMode,
                                 const bool bwNormalize,
                                 const bool colorNormalize) {
  const QSignalBlocker blocker(ui.equalizeIlluminationCB);
  const QSignalBlocker colorBlocker(ui.equalizeIlluminationColorCB);
  const bool colorEqualizationUsable = (colorMode != MIXED) || bwNormalize;
  ui.equalizeIlluminationCB->setChecked((colorMode == COLOR_GRAYSCALE) ? colorNormalize : bwNormalize);
  ui.equalizeIlluminationColorCB->setChecked(colorNormalize && colorEqualizationUsable);
  ui.equalizeIlluminationColorCB->setEnabled((colorMode == MIXED) && bwNormalize);
}

template <typename Form>
void updateSplittingEnabled(Form& ui, const bool splitEnabled, const bool bwForeground) {
  ui.bwForegroundRB->setEnabled(splitEnabled);
  ui.colorForegroundRB->setEnabled(splitEnabled);
  ui.originalBackgroundCB->setEnabled(splitEnabled && bwForeground);
}

template <typename Form>
void loadSplitting(Form& ui, const SplittingOptions& options) {
  ui.splittingCB->setChecked(options.isSplitOutput());
  (options.getSplittingMode() == BLACK_AND_WHITE_FOREGROUND ? ui.bwForegroundRB : ui.colorForegroundRB)
      ->setChecked(true);
  ui.originalBackgroundCB->setChecked(options.isOriginalBackgroundEnabled());
  updateSplittingEnabled(ui, options.isSplitOutput(), options.getSplittingMode() == BLACK_AND_WHITE_FOREGROUND);
}

template <typename Form>
SplittingOptions saveSplitting(const Form& ui) {
  SplittingOptions options;
  options.setSplitOutput(ui.splittingCB->isChecked());
  options.setSplittingMode(ui.bwForegroundRB->isChecked() ? BLACK_AND_WHITE_FOREGROUND : COLOR_FOREGROUND);
  options.setOriginalBackgroundEnabled(ui.originalBackgroundCB->isChecked());
  return options;
}

template <typename Form>
void updatePictureShapeEnabled(Form& ui, const PictureShape shape) {
  ui.pictureShapeSensitivityOptions->setEnabled(shape == RECTANGULAR_SHAPE);
  ui.higherSearchSensitivityCB->setEnabled(shape != OFF_SHAPE);
}

template <typename Form>
void loadPictureShape(Form& ui, const PictureShapeOptions& options) {
  ui.pictureShapeSelector->setCurrentIndex(ui.pictureShapeSelector->findData(options.getPictureShape()));
  ui.pictureShapeSensitivitySB->setValue(options.getSensitivity());
  ui.higherSearchSensitivityCB->setChecked(options.isHigherSearchSensitivity());
  updatePictureShapeEnabled(ui, options.getPictureShape());
}

template <typename Form>
PictureShapeOptions savePictureShape(const Form& ui) {
  PictureShapeOptions options;
  options.setPictureShape(static_cast<PictureShape>(ui.pictureShapeSelector->currentData().toInt()));
  options.setSensitivity(ui.pictureShapeSensitivitySB->value());
  options.setHigherSearchSensitivity(ui.higherSearchSensitivityCB->isChecked());
  return options;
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

template <typename Form>
void updateDewarpingEnabled(Form& ui, const bool dewarpingEnabled, const DewarpingMode mode) {
  ui.dewarpingMethodBox->setEnabled(dewarpingEnabled);
  ui.dewarpingMethodLabel->setEnabled(dewarpingEnabled);
  ui.dewarpingPostDeskewCB->setEnabled(dewarpingEnabled && ((mode == MANUAL) || (mode == MARGINAL)));
  // Straight lines have no curvature for the depth perception to work on.
  ui.depthPerceptionPanel->setEnabled(dewarpingEnabled && (mode != TRAPEZOID));
  ui.evenOutLetterWidthsCB->setEnabled(dewarpingEnabled);
}

template <typename Form>
void loadDewarping(Form& ui, const DewarpingOptions& options, const DepthPerception& depthPerception) {
  const DewarpingMode mode = options.dewarpingMode();
  const bool enabled = (mode != OFF);
  ui.dewarpingCB->setChecked(enabled);
  if (enabled) {
    // While dewarping is off, the list goes on showing the method used last.
    const QSignalBlocker methodBlocker(ui.dewarpingMethodBox);
    DewarpingMethodBox::selectMethod(ui.dewarpingMethodBox, mode);
  }
  ui.dewarpingPostDeskewCB->setChecked(options.needPostDeskew());
  ui.evenOutLetterWidthsCB->setChecked(options.evenOutLetterWidths());
  updateDewarpingEnabled(ui, enabled, mode);
  {
    const QSignalBlocker sliderBlocker(ui.depthPerceptionSlider);
    ui.depthPerceptionSlider->setValue(qRound(depthPerception.value() * 10));
  }
  ui.depthPerceptionValueLabel->setText(QLocale().toString(depthPerception.value(), 'f', 1));
}

template <typename Form>
DewarpingOptions saveDewarping(const Form& ui) {
  DewarpingOptions options;
  options.setDewarpingMode(ui.dewarpingCB->isChecked() ? DewarpingMethodBox::selectedMethod(ui.dewarpingMethodBox)
                                                       : OFF);
  options.setPostDeskew(ui.dewarpingPostDeskewCB->isChecked());
  options.setEvenOutLetterWidths(ui.evenOutLetterWidthsCB->isChecked());
  return options;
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
