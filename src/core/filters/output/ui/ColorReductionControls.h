// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_COLORREDUCTIONCONTROLS_H_
#define SCANTAILOR_OUTPUT_COLORREDUCTIONCONTROLS_H_

#include <QCheckBox>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QWidget>
#include <initializer_list>

#include "../ColorParams.h"

namespace output::color_reduction {
// Both forms list None, Posterize and K-means in this order.
enum Choice { NONE, POSTERIZE, KMEANS };

inline bool forText(ColorMode mode) {
  return mode == BLACK_AND_WHITE || mode == MIXED;
}

inline Choice textChoice(const BlackWhiteOptions::ColorSegmenterOptions& options) {
  return options.kmeans ? KMEANS : options.posterize ? POSTERIZE : NONE;
}

inline void setTextChoice(BlackWhiteOptions::ColorSegmenterOptions& options, int choice) {
  options.posterize = (choice == POSTERIZE);
  options.kmeans = (choice == KMEANS);
}

template <typename Form>
void loadSegmenter(Form& ui, const BlackWhiteOptions::ColorSegmenterOptions& options) {
  ui.colorSegmentationCB->setChecked(options.enabled);
  ui.reduceNoiseSB->setValue(options.noiseReduction);
  ui.redAdjustmentSB->setValue(options.redThresholdAdjustment);
  ui.greenAdjustmentSB->setValue(options.greenThresholdAdjustment);
  ui.blueAdjustmentSB->setValue(options.blueThresholdAdjustment);
  const QSignalBlocker colorsBlocker(ui.kmeansColorsSB);
  ui.kmeansColorsSB->setValue(options.kmeansColors);
  ui.kmeansFixBlackCB->setChecked(options.kmeansBlackFixed);
}

template <typename Form>
void saveSegmenter(const Form& ui, BlackWhiteOptions::ColorSegmenterOptions& options, int textChoice) {
  options.enabled = ui.colorSegmentationCB->isChecked();
  options.noiseReduction = ui.reduceNoiseSB->value();
  options.redThresholdAdjustment = ui.redAdjustmentSB->value();
  options.greenThresholdAdjustment = ui.greenAdjustmentSB->value();
  options.blueThresholdAdjustment = ui.blueAdjustmentSB->value();
  setTextChoice(options, textChoice);
  options.kmeansColors = ui.kmeansColorsSB->value();
  options.kmeansBlackFixed = ui.kmeansFixBlackCB->isChecked();
}

template <typename Form>
void loadPosterization(Form& ui, const ColorCommonOptions::PosterizationOptions& options) {
  ui.posterizeLevelSB->setValue(options.getLevel());
  ui.posterizeNormalizationCB->setChecked(options.isNormalizationEnabled());
  ui.posterizeForceBwCB->setChecked(options.isForceBlackAndWhite());
}

template <typename Form>
void savePosterization(const Form& ui, ColorCommonOptions::PosterizationOptions& options, bool enabled) {
  options.setEnabled(enabled);
  options.setLevel(ui.posterizeLevelSB->value());
  options.setNormalizationEnabled(ui.posterizeNormalizationCB->isChecked());
  options.setForceBlackAndWhite(ui.posterizeForceBwCB->isChecked());
}

template <typename Form>
void display(Form& ui, bool text, bool segmentationEnabled, int choice) {
  // Only segmented text supports K-means. Whole-page posterization is independent of segmentation.
  const bool usable = !text || segmentationEnabled;
  ui.segmenterOptionsWidget->setEnabled(text && segmentationEnabled);
  ui.colorReductionLabel->setEnabled(usable);
  ui.colorReductionCB->setEnabled(usable);
  if (auto* model = qobject_cast<QStandardItemModel*>(ui.colorReductionCB->model())) {
    model->item(KMEANS)->setEnabled(text);
  }
  {
    const QSignalBlocker blocker(ui.colorReductionCB);
    ui.colorReductionCB->setCurrentIndex(choice);
  }
  const auto show = [usable, choice](Choice method, std::initializer_list<QWidget*> controls) {
    for (QWidget* control : controls) {
      control->setVisible(choice == method);
      control->setEnabled(usable);
    }
  };
  show(KMEANS, {ui.kmeansColorsLabel, ui.kmeansColorsSB, ui.kmeansFixBlackCB});
  show(POSTERIZE, {ui.posterizeLevelLabel, ui.posterizeLevelSB, ui.posterizeNormalizationCB, ui.posterizeForceBwCB});
}

template <typename Form>
void displayForMode(Form& ui, ColorMode colorMode, bool segmentationEnabled, int textChoiceValue, bool pagePosterize) {
  const bool text = forText(colorMode);
  const int choice = text ? textChoiceValue : (pagePosterize ? POSTERIZE : NONE);
  display(ui, text, segmentationEnabled, choice);
}
}  // namespace output::color_reduction
#endif  // SCANTAILOR_OUTPUT_COLORREDUCTIONCONTROLS_H_
