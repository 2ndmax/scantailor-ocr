// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_ENHANCEMENTCONTROLS_H_
#define SCANTAILOR_OUTPUT_ENHANCEMENTCONTROLS_H_

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QSpinBox>

#include "../ColorCommonOptions.h"

namespace output {
// Each form remembers its own strengths while filters are off. Both Designer forms
// use the same control names, but only the page panel hides inactive controls.
struct EnhancementControls {
  double subtractBg = 1.0;
  double knn = 0.3;
  double sharpen = 1.0;
  double wiener = 0.1;

  template <typename Form>
  void load(Form& ui, const ColorCommonOptions& options, void (QWidget::*display)(bool)) {
    const auto set = [display](QCheckBox* box, QWidget* panel, QDoubleSpinBox* strength, double& last, double value) {
      const bool on = value > 0.0;
      if (on) {
        last = value;
      }
      box->setChecked(on);
      (panel->*display)(on);
      strength->setValue(last);
    };
    ui.chromaCB->setChecked(options.chromaDenoise());
    (ui.chromaOptionsWidget->*display)(options.chromaDenoise());
    ui.chromaRadius->setValue(options.chromaRadius());
    ui.chromaGrayLimit->setValue(options.chromaGrayLimit());
    set(ui.subtractBgCB, ui.subtractBgOptionsWidget, ui.subtractBgCoef, subtractBg, options.subtractBackgroundCoef());
    ui.subtractBgRadius->setValue(options.subtractBackgroundRadius());
    ui.subtractBgWhiteCB->setChecked(options.subtractBackgroundWhite());
    set(ui.knnCB, ui.knnOptionsWidget, ui.knnCoef, knn, options.knnCoef());
    ui.knnRadius->setValue(options.knnRadius());
    set(ui.sharpenCB, ui.sharpenOptionsWidget, ui.sharpenCoef, sharpen, options.sharpenCoef());
    ui.sharpenRadius->setValue(options.sharpenRadius());
    set(ui.wienerCB, ui.wienerOptionsWidget, ui.wienerCoef, wiener, options.wienerCoef());
    ui.wienerWindowSize->setValue(options.wienerWindowSize());
  }
};
}  // namespace output
#endif  // SCANTAILOR_OUTPUT_ENHANCEMENTCONTROLS_H_
