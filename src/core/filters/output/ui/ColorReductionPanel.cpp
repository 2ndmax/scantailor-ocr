// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ColorReductionPanel.h"

#include <QStandardItemModel>
#include "WidgetUtils.h"
#include "ui_ColorReductionPanel.h"

namespace output {
namespace {
enum Choice { NONE, POSTERIZE, KMEANS };
}

ColorReductionPanel::ColorReductionPanel(QWidget* parent)
    : QWidget(parent), m_ui(std::make_unique<Ui::ColorReductionPanel>()) {
  auto& ui = *m_ui;
  ui.setupUi(this);
  ui.colorReductionCB->addItem(tr("None", "color reduction"));
  ui.colorReductionCB->addItem(tr("Posterize"));
  ui.colorReductionCB->addItem(tr("K-means"));
  ui.colorReductionChoiceLayout->setSpacing(ui.segmenterReductionLayout->horizontalSpacing());
  ui.colorReductionLayout->setHorizontalSpacing(ui.segmenterReductionLayout->horizontalSpacing());

  connect(ui.colorSegmentationCB, &QAbstractButton::toggled, this, [this](bool on) {
    m_segmenter.enabled = on;
    refresh();
    emit edited(false);
  });
  connect(ui.colorReductionCB, &QComboBox::currentIndexChanged, this, [this](int choice) {
    // Older files can have both flags set. Only an explicit method change replaces them.
    if (m_text) {
      m_segmenter.posterize = choice == POSTERIZE;
      m_segmenter.kmeans = choice == KMEANS;
    } else {
      m_poster.setEnabled(choice == POSTERIZE);
    }
    refresh();
    emit edited(false);
  });

  const auto number = [this](QSpinBox* box, auto update) {
    core::WidgetUtils::setNumberFieldWidth(box, -100, 0);
    connect(box, &QSpinBox::valueChanged, this, [this, update](int value) {
      update(value);
      emit edited(true);
    });
  };
  const auto toggle = [this](QCheckBox* box, auto update) {
    connect(box, &QAbstractButton::toggled, this, [this, update](bool on) {
      update(on);
      emit edited(false);
    });
  };
  number(ui.reduceNoiseSB, [this](int n) { m_segmenter.noiseReduction = n; });
  number(ui.redAdjustmentSB, [this](int n) { m_segmenter.redThresholdAdjustment = n; });
  number(ui.greenAdjustmentSB, [this](int n) { m_segmenter.greenThresholdAdjustment = n; });
  number(ui.blueAdjustmentSB, [this](int n) { m_segmenter.blueThresholdAdjustment = n; });
  number(ui.kmeansColorsSB, [this](int n) { m_segmenter.kmeansColors = n; });
  toggle(ui.kmeansFixBlackCB, [this](bool on) { m_segmenter.kmeansBlackFixed = on; });
  number(ui.posterizeLevelSB, [this](int n) { m_poster.setLevel(n); });
  toggle(ui.posterizeNormalizationCB, [this](bool on) { m_poster.setNormalizationEnabled(on); });
  toggle(ui.posterizeForceBwCB, [this](bool on) { m_poster.setForceBlackAndWhite(on); });
}

ColorReductionPanel::~ColorReductionPanel() = default;

void ColorReductionPanel::load(const ColorParams& params) {
  const QSignalBlocker block(this);
  auto& ui = *m_ui;
  const auto& segmenter = params.blackWhiteOptions().segmenter();
  const auto& poster = params.colorCommonOptions().getPosterizationOptions();
  ui.colorSegmentationCB->setChecked(segmenter.enabled);
  ui.reduceNoiseSB->setValue(segmenter.noiseReduction);
  ui.redAdjustmentSB->setValue(segmenter.redThresholdAdjustment);
  ui.greenAdjustmentSB->setValue(segmenter.greenThresholdAdjustment);
  ui.blueAdjustmentSB->setValue(segmenter.blueThresholdAdjustment);
  ui.kmeansColorsSB->setValue(segmenter.kmeansColors);
  ui.kmeansFixBlackCB->setChecked(segmenter.kmeansBlackFixed);
  ui.posterizeLevelSB->setValue(poster.getLevel());
  ui.posterizeNormalizationCB->setChecked(poster.isNormalizationEnabled());
  ui.posterizeForceBwCB->setChecked(poster.isForceBlackAndWhite());
  m_segmenter = segmenter;
  m_poster = poster;
  setColorMode(params.colorMode());
}

void ColorReductionPanel::save(ColorParams& params) const {
  auto bw = params.blackWhiteOptions();
  bw.segmenter() = m_segmenter;
  params.setBlackWhiteOptions(bw);
  auto common = params.colorCommonOptions();
  common.setPosterizationOptions(m_poster);
  params.setColorCommonOptions(common);
}

void ColorReductionPanel::setColorMode(ColorMode mode) {
  m_text = mode == BLACK_AND_WHITE || mode == MIXED;
  refresh();
}

void ColorReductionPanel::refresh() {
  auto& ui = *m_ui;
  // Only segmented text supports K-means. Whole-page posterization is independent of segmentation.
  const bool usable = !m_text || m_segmenter.enabled;
  const Choice textChoice = m_segmenter.kmeans ? KMEANS : m_segmenter.posterize ? POSTERIZE : NONE;
  const Choice choice = m_text ? textChoice : (m_poster.isEnabled() ? POSTERIZE : NONE);
  ui.colorSegmentationCB->setEnabled(m_text);
  ui.segmenterOptionsWidget->setEnabled(m_text && m_segmenter.enabled);
  ui.colorReductionLabel->setEnabled(usable);
  ui.colorReductionCB->setEnabled(usable);
  if (auto* model = qobject_cast<QStandardItemModel*>(ui.colorReductionCB->model())) {
    model->item(KMEANS)->setEnabled(m_text);
  }
  const QSignalBlocker blocker(ui.colorReductionCB);
  ui.colorReductionCB->setCurrentIndex(choice);
  const auto show = [usable, choice](Choice method, std::initializer_list<QWidget*> controls) {
    for (QWidget* control : controls) {
      control->setVisible(choice == method);
      control->setEnabled(usable);
    }
  };
  show(KMEANS, {ui.kmeansColorsLabel, ui.kmeansColorsSB, ui.kmeansFixBlackCB});
  show(POSTERIZE, {ui.posterizeLevelLabel, ui.posterizeLevelSB, ui.posterizeNormalizationCB, ui.posterizeForceBwCB});
}
}  // namespace output
