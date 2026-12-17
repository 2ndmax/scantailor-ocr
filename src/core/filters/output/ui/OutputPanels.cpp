// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputPanels.h"

#include <QSignalBlocker>
#include <cmath>

#include "DewarpingMethodBox.h"
#include "WidgetUtils.h"
#include "ui_ColorModePanel.h"
#include "ui_DewarpingPanel.h"
#include "ui_FillingPanel.h"
#include "ui_PictureShapePanel.h"
#include "ui_SplittingPanel.h"

namespace output {
ColorModePanel::~ColorModePanel() = default;

ColorModePanel::ColorModePanel(QWidget* parent) : QWidget(parent), m_ui(std::make_unique<Ui::ColorModePanel>()) {
  m_ui->setupUi(this);
  for (auto* button : {m_ui->colorModeBWBtn, m_ui->colorModeColorBtn, m_ui->colorModeMixedBtn}) {
    connect(button, &QAbstractButton::clicked, this, [this] {
      refresh();
      emit modeChanged(mode());
    });
  }
  connect(m_ui->equalizeIlluminationCB, &QAbstractButton::clicked, this, [this](bool on) {
    if (mode() == COLOR_GRAYSCALE) {
      m_colorNormalize = on;
    } else {
      m_bwNormalize = on;
      if (mode() == MIXED && !on && m_policy == MixedIllumination::ClearColor)
        m_colorNormalize = false;
    }
    refresh();
    emit illuminationEdited();
  });
  connect(m_ui->equalizeIlluminationColorCB, &QAbstractButton::clicked, this, [this](bool on) {
    m_colorNormalize = on;
    emit illuminationEdited();
  });
  connect(m_ui->grayscaleOutputCB, &QAbstractButton::clicked, this, &ColorModePanel::grayscaleChanged);
}

void ColorModePanel::load(const ColorParams& params, MixedIllumination policy) {
  m_policy = policy;
  m_bwNormalize = params.blackWhiteOptions().normalizeIllumination();
  m_colorNormalize = params.colorCommonOptions().normalizeIllumination();
  m_ui->grayscaleOutputCB->setChecked(params.colorCommonOptions().isGrayscaleOutput());
  const auto colorMode = params.colorMode();
  m_ui->colorModeBWBtn->setChecked(colorMode == BLACK_AND_WHITE);
  m_ui->colorModeColorBtn->setChecked(colorMode == COLOR_GRAYSCALE);
  m_ui->colorModeMixedBtn->setChecked(colorMode == MIXED);
  refresh();
}

void ColorModePanel::save(ColorParams& params) const {
  params.setColorMode(mode());
  auto bw = params.blackWhiteOptions();
  bw.setNormalizeIllumination(m_bwNormalize);
  params.setBlackWhiteOptions(bw);
  auto color = params.colorCommonOptions();
  color.setNormalizeIllumination(m_colorNormalize);
  color.setGrayscaleOutput(m_ui->grayscaleOutputCB->isChecked());
  params.setColorCommonOptions(color);
}

ColorMode ColorModePanel::mode() const {
  if (m_ui->colorModeMixedBtn->isChecked()) {
    return MIXED;
  }
  return m_ui->colorModeColorBtn->isChecked() ? COLOR_GRAYSCALE : BLACK_AND_WHITE;
}

void ColorModePanel::refresh() {
  const auto colorMode = mode();
  m_ui->grayscaleOutputCB->setEnabled(colorMode != BLACK_AND_WHITE);
  const bool colorEqualizationUsable = (colorMode != MIXED) || m_bwNormalize;
  m_ui->equalizeIlluminationCB->setChecked((colorMode == COLOR_GRAYSCALE) ? m_colorNormalize : m_bwNormalize);
  m_ui->equalizeIlluminationColorCB->setChecked(m_colorNormalize && colorEqualizationUsable);
  m_ui->equalizeIlluminationColorCB->setEnabled((colorMode == MIXED) && m_bwNormalize);
}

FillingPanel::~FillingPanel() = default;

FillingPanel::FillingPanel(QWidget* parent) : QWidget(parent), m_ui(std::make_unique<Ui::FillingPanel>()) {
  m_ui->setupUi(this);
  m_ui->fillingColorBox->addItem(tr("Background"), FILL_BACKGROUND);
  m_ui->fillingColorBox->addItem(tr("White"), FILL_WHITE);
  m_ui->fillingColorBox->addItem(tr("Black"), FILL_BLACK);
  connect(m_ui->fillingColorBox, &QComboBox::currentIndexChanged, this, &FillingPanel::edited);
  connect(m_ui->fillMarginsCB, &QAbstractButton::clicked, this, &FillingPanel::edited);
  const auto exclusive = [this](QCheckBox* box, QCheckBox* other) {
    connect(box, &QAbstractButton::clicked, this, [this, other](bool on) {
      if (on)
        other->setChecked(false);
      emit edited();
    });
  };
  exclusive(m_ui->fillOffcutCB, m_ui->fillOutsidePageBoxCB);
  exclusive(m_ui->fillOutsidePageBoxCB, m_ui->fillOffcutCB);
}

void FillingPanel::load(const ColorCommonOptions& colorCommon) {
  const QSignalBlocker blocker(this);
  m_ui->fillMarginsCB->setChecked(colorCommon.fillMargins());
  m_ui->fillOffcutCB->setChecked(colorCommon.fillOffcut());
  m_ui->fillOutsidePageBoxCB->setChecked(colorCommon.fillOutsidePageBox());
  m_ui->fillingColorBox->setCurrentIndex(m_ui->fillingColorBox->findData(colorCommon.getFillingColor()));
}

void FillingPanel::save(ColorCommonOptions& colorCommonOptions) const {
  colorCommonOptions.setFillingColor(static_cast<FillingColor>(m_ui->fillingColorBox->currentData().toInt()));
  colorCommonOptions.setFillMargins(m_ui->fillMarginsCB->isChecked());
  colorCommonOptions.setFillOffcut(m_ui->fillOffcutCB->isChecked());
  colorCommonOptions.setFillOutsidePageBox(m_ui->fillOutsidePageBoxCB->isChecked());
}

void FillingPanel::setColorMode(ColorMode colorMode) {
  // The areas to fill are used in every color mode, the color not in black and white.
  m_ui->fillingColorLabel->setEnabled(colorMode != BLACK_AND_WHITE);
  m_ui->fillingColorBox->setEnabled(colorMode != BLACK_AND_WHITE);
}

PictureShapePanel::~PictureShapePanel() = default;

PictureShapePanel::PictureShapePanel(QWidget* parent)
    : QWidget(parent), m_ui(std::make_unique<Ui::PictureShapePanel>()) {
  m_ui->setupUi(this);
  m_ui->pictureShapeSelector->addItem(tr("Off"), OFF_SHAPE);
  m_ui->pictureShapeSelector->addItem(tr("Contour mask"), FREE_SHAPE);
  m_ui->pictureShapeSelector->addItem(tr("Rectangle"), RECTANGULAR_SHAPE);
  core::WidgetUtils::setNumberFieldWidth(m_ui->pictureShapeSensitivitySB, 100);
  connect(m_ui->pictureShapeSelector, &QComboBox::currentIndexChanged, this, [this] {
    refresh();
    emit edited(false);
  });
  connect(m_ui->pictureShapeSensitivitySB, &QSpinBox::valueChanged, this, [this] { emit edited(true); });
  connect(m_ui->higherSearchSensitivityCB, &QAbstractButton::clicked, this, [this] { emit edited(false); });
}

void PictureShapePanel::refresh() {
  const auto shape = static_cast<PictureShape>(m_ui->pictureShapeSelector->currentData().toInt());
  m_ui->pictureShapeSensitivityOptions->setEnabled(shape == RECTANGULAR_SHAPE);
  m_ui->higherSearchSensitivityCB->setEnabled(shape != OFF_SHAPE);
}

void PictureShapePanel::load(const PictureShapeOptions& options) {
  const QSignalBlocker blocker(this);
  m_ui->pictureShapeSelector->setCurrentIndex(m_ui->pictureShapeSelector->findData(options.getPictureShape()));
  m_ui->pictureShapeSensitivitySB->setValue(options.getSensitivity());
  m_ui->higherSearchSensitivityCB->setChecked(options.isHigherSearchSensitivity());
  refresh();
}

PictureShapeOptions PictureShapePanel::value() const {
  PictureShapeOptions options;
  options.setPictureShape(static_cast<PictureShape>(m_ui->pictureShapeSelector->currentData().toInt()));
  options.setSensitivity(m_ui->pictureShapeSensitivitySB->value());
  options.setHigherSearchSensitivity(m_ui->higherSearchSensitivityCB->isChecked());
  return options;
}

SplittingPanel::~SplittingPanel() = default;

SplittingPanel::SplittingPanel(QWidget* parent) : QWidget(parent), m_ui(std::make_unique<Ui::SplittingPanel>()) {
  m_ui->setupUi(this);
  for (QAbstractButton* button : std::initializer_list<QAbstractButton*>{
           m_ui->splittingCB, m_ui->bwForegroundRB, m_ui->colorForegroundRB, m_ui->originalBackgroundCB}) {
    connect(button, &QAbstractButton::clicked, this, [this] {
      refresh();
      emit edited();
    });
  }
}

void SplittingPanel::refresh() {
  const bool splitEnabled = m_ui->splittingCB->isChecked();
  const bool bwForeground = m_ui->bwForegroundRB->isChecked();
  m_ui->bwForegroundRB->setEnabled(splitEnabled);
  m_ui->colorForegroundRB->setEnabled(splitEnabled);
  m_ui->originalBackgroundCB->setEnabled(splitEnabled && bwForeground);
}

void SplittingPanel::load(const SplittingOptions& options) {
  m_ui->splittingCB->setChecked(options.isSplitOutput());
  (options.getSplittingMode() == BLACK_AND_WHITE_FOREGROUND ? m_ui->bwForegroundRB : m_ui->colorForegroundRB)
      ->setChecked(true);
  m_ui->originalBackgroundCB->setChecked(options.isOriginalBackgroundEnabled());
  refresh();
}

SplittingOptions SplittingPanel::value() const {
  SplittingOptions options;
  options.setSplitOutput(m_ui->splittingCB->isChecked());
  options.setSplittingMode(m_ui->bwForegroundRB->isChecked() ? BLACK_AND_WHITE_FOREGROUND : COLOR_FOREGROUND);
  options.setOriginalBackgroundEnabled(m_ui->originalBackgroundCB->isChecked());
  return options;
}

DewarpingPanel::~DewarpingPanel() = default;

DewarpingPanel::DewarpingPanel(QWidget* parent) : QWidget(parent), m_ui(std::make_unique<Ui::DewarpingPanel>()) {
  m_ui->setupUi(this);
  DewarpingMethodBox::setUp(m_ui->dewarpingMethodBox, m_ui->dewarpingMethodLabel);
  m_ui->depthPerceptionSlider->setMinimum(qRound(DepthPerception::minValue() * 10));
  m_ui->depthPerceptionSlider->setMaximum(qRound(DepthPerception::maxValue() * 10));
  const auto changed = [this] {
    refresh();
    emit edited();
  };
  connect(m_ui->dewarpingCB, &QAbstractButton::clicked, this, changed);
  connect(m_ui->dewarpingMethodBox, &QComboBox::activated, this, changed);
  connect(m_ui->dewarpingPostDeskewCB, &QAbstractButton::clicked, this, &DewarpingPanel::edited);
  connect(m_ui->evenOutLetterWidthsCB, &QAbstractButton::clicked, this, &DewarpingPanel::edited);
  connect(m_ui->depthPerceptionSlider, &QAbstractSlider::valueChanged, this, [this](int val) {
    core::WidgetUtils::showSliderValue(m_ui->depthPerceptionSlider, m_ui->depthPerceptionValueLabel, 0.1 * val);
    emit depthChanged(0.1 * val, m_ui->depthPerceptionSlider->isSliderDown());
  });
  connect(m_ui->depthPerceptionSlider, &QAbstractSlider::sliderReleased, this, &DewarpingPanel::depthReleased);
}

void DewarpingPanel::refresh() {
  const bool dewarpingEnabled = m_ui->dewarpingCB->isChecked();
  const auto mode = DewarpingMethodBox::selectedMethod(m_ui->dewarpingMethodBox);
  m_ui->dewarpingMethodBox->setEnabled(dewarpingEnabled);
  m_ui->dewarpingMethodLabel->setEnabled(dewarpingEnabled);
  m_ui->dewarpingPostDeskewCB->setEnabled(dewarpingEnabled && ((mode == MANUAL) || (mode == MARGINAL)));
  // Straight lines have no curvature for the depth perception to work on.
  m_ui->depthPerceptionPanel->setEnabled(dewarpingEnabled && (mode != TRAPEZOID));
  m_ui->evenOutLetterWidthsCB->setEnabled(dewarpingEnabled);
}

void DewarpingPanel::load(const DewarpingOptions& options, const DepthPerception& depthPerception, Results results) {
  m_options = results == Results::Show ? options : DewarpingOptions();
  const DewarpingMode mode = options.dewarpingMode();
  const bool enabled = (mode != OFF);
  m_ui->dewarpingCB->setChecked(enabled);
  if (enabled) {
    // While dewarping is off, the list goes on showing the method used last.
    const QSignalBlocker methodBlocker(m_ui->dewarpingMethodBox);
    DewarpingMethodBox::selectMethod(m_ui->dewarpingMethodBox, mode);
  }
  m_ui->dewarpingPostDeskewCB->setChecked(options.needPostDeskew());
  m_ui->evenOutLetterWidthsCB->setChecked(options.evenOutLetterWidths());
  refresh();
  {
    const QSignalBlocker sliderBlocker(m_ui->depthPerceptionSlider);
    m_ui->depthPerceptionSlider->setValue(qRound(depthPerception.value() * 10));
  }
  m_ui->depthPerceptionValueLabel->setText(QLocale().toString(depthPerception.value(), 'f', 1));
  m_ui->dewarpingNotFoundLabel->setVisible(m_options.noModelFound() && ((mode == AUTO) || (mode == TRAPEZOID)));
  // The angle found by the post deskew is shown where it is used.
  QString postDeskewText = tr("Post deskew");
  if (results == Results::Show && options.needPostDeskew() && ((mode == MANUAL) || (mode == MARGINAL))) {
    double deskewAngle = -std::round(options.getPostDeskewAngle() * 100) / 100;
    if (deskewAngle == 0.0) {
      deskewAngle = 0.0;  // Avoid "-0" for a small positive angle.
    }
    postDeskewText += " (" + QString::number(deskewAngle) + QChar(0x00B0) + ")";
  }
  m_ui->dewarpingPostDeskewCB->setText(postDeskewText);
}

DewarpingOptions DewarpingPanel::value() const {
  auto options = m_options;
  options.setDewarpingMode(m_ui->dewarpingCB->isChecked() ? DewarpingMethodBox::selectedMethod(m_ui->dewarpingMethodBox)
                                                          : OFF);
  options.setPostDeskew(m_ui->dewarpingPostDeskewCB->isChecked());
  options.setEvenOutLetterWidths(m_ui->evenOutLetterWidthsCB->isChecked());
  return options;
}

DepthPerception DewarpingPanel::depth() const {
  return DepthPerception(0.1 * m_ui->depthPerceptionSlider->value());
}
}  // namespace output
