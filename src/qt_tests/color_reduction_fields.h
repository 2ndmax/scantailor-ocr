// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_QT_TESTS_COLOR_REDUCTION_FIELDS_H_
#define SCANTAILOR_QT_TESTS_COLOR_REDUCTION_FIELDS_H_

#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>

struct ColorReductionFields {
  QWidget& parent;
  QCheckBox* segCB = parent.findChild<QCheckBox*>("colorSegmentationCB");
  QSpinBox* noiseSB = parent.findChild<QSpinBox*>("reduceNoiseSB");
  QSpinBox* redSB = parent.findChild<QSpinBox*>("redAdjustmentSB");
  QSpinBox* greenSB = parent.findChild<QSpinBox*>("greenAdjustmentSB");
  QSpinBox* blueSB = parent.findChild<QSpinBox*>("blueAdjustmentSB");
  QComboBox* reductionCB = parent.findChild<QComboBox*>("colorReductionCB");
  QSpinBox* kmeansSB = parent.findChild<QSpinBox*>("kmeansColorsSB");
  QCheckBox* fixBlackCB = parent.findChild<QCheckBox*>("kmeansFixBlackCB");
  QSpinBox* postLevelSB = parent.findChild<QSpinBox*>("posterizeLevelSB");
  QCheckBox* postNormCB = parent.findChild<QCheckBox*>("posterizeNormalizationCB");
  QCheckBox* postBwCB = parent.findChild<QCheckBox*>("posterizeForceBwCB");

  bool complete() const {
    return segCB && noiseSB && redSB && greenSB && blueSB && reductionCB && kmeansSB && fixBlackCB && postLevelSB
           && postNormCB && postBwCB;
  }
};

#endif  // SCANTAILOR_QT_TESTS_COLOR_REDUCTION_FIELDS_H_
