// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_COLORREDUCTIONCONTROLS_H_
#define SCANTAILOR_OUTPUT_COLORREDUCTIONCONTROLS_H_

#include <QSignalBlocker>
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
  return options.isKMeansEnabled() ? KMEANS : options.isPosterizeEnabled() ? POSTERIZE : NONE;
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
}  // namespace output::color_reduction
#endif  // SCANTAILOR_OUTPUT_COLORREDUCTIONCONTROLS_H_
