// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputPanels.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "../OutputOptions.h"
#include "CoreUtils.h"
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

DepthPerception DewarpingPanel::depthPerception() const {
  return DepthPerception(0.1 * m_ui->depthPerceptionSlider->value());
}

DpiPanel::DpiPanel(QWidget* parent) : QWidget(parent) {
  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);

  auto* label = new QLabel(tr("Resolution:"), this);
  label->setObjectName(QStringLiteral("dpiLabel"));
  m_selector = new QComboBox(this);
  m_selector->setObjectName(QStringLiteral("dpiSelector"));
  m_selector->setEditable(true);
  m_selector->setInsertPolicy(QComboBox::NoInsert);
  // Common resolutions; others can be typed in.
  for (const int dpi : {300, 400, 600, 1200}) {
    m_selector->addItem(core::CoreUtils::dpiText(dpi));
  }
  m_selector->setValidator(core::WidgetUtils::createDpiValidator(m_selector));
  core::WidgetUtils::setDpiFieldWidth(m_selector);
  m_selector->setToolTip(
      tr("Resolution of the output files of this page, from 72 to 1200 DPI. Choose a value or type one in. With "
         "dewarping \"Auto\" or \"Trapezoid\", a page whose curves were already found switches to \"Manual\", so it "
         "keeps these curves."));
  label->setBuddy(m_selector);

  layout->addWidget(label);
  layout->addWidget(m_selector);
  layout->addStretch(1);

  connect(m_selector, &QComboBox::activated, this, [this](int) { onEdited(); });
  connect(m_selector->lineEdit(), &QLineEdit::editingFinished, this, [this] { onEdited(); });
}

void DpiPanel::setProfileMode() {
  m_selector->setToolTip(tr("Common resolutions; others between 72 and 1200 DPI can be typed in."));
}

void DpiPanel::load(const Dpi& dpi) {
  m_dpi = dpi;
  const QSignalBlocker blocker(m_selector);
  m_selector->setEditText(core::CoreUtils::dpiText(std::max(dpi.horizontal(), dpi.vertical())));
}

void DpiPanel::onEdited() {
  // The message box takes the focus, which finishes editing a second time.
  if (m_checking) {
    return;
  }
  bool ok = false;
  const int dpi = core::CoreUtils::dpiFromText(m_selector->currentText(), &ok);
  if (!ok || (dpi < OutputOptions::MIN_DPI) || (dpi > OutputOptions::MAX_UI_DPI)) {
    m_checking = true;
    QMessageBox::warning(this, tr("Output Resolution"), tr("The resolution must be between 72 and 1200 DPI."));
    {
      const QSignalBlocker blocker(m_selector);
      m_selector->setEditText(core::CoreUtils::dpiText(std::max(m_dpi.horizontal(), m_dpi.vertical())));
    }
    m_checking = false;
    return;
  }
  const Dpi next(dpi, dpi);
  if (next != m_dpi) {
    m_dpi = next;
    emit edited(m_dpi);
  }
}

DespecklePanel::DespecklePanel(QWidget* parent) : QWidget(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);

  m_checkBox = new QCheckBox(tr("Despeckle"), this);
  m_checkBox->setObjectName(QStringLiteral("despeckleCB"));
  m_checkBox->setToolTip(
      tr("Removes small specks, such as dust and dirt, from the black and white result. The slider sets how "
         "strongly."));
  layout->addWidget(m_checkBox);

  auto* sliderLayout = new QVBoxLayout;
  sliderLayout->setContentsMargins(15, 0, 0, 0);
  m_valueLabel = new QLabel(QStringLiteral("1.0"), this);
  m_valueLabel->setObjectName(QStringLiteral("despeckleValueLabel"));
  m_valueLabel->setAlignment(Qt::AlignHCenter);
  sliderLayout->addWidget(m_valueLabel);

  m_slider = new QSlider(Qt::Horizontal, this);
  m_slider->setObjectName(QStringLiteral("despeckleSlider"));
  m_slider->setMinimum(OutputOptions::MIN_UI_DESPECKLE_TENTHS);
  m_slider->setMaximum(OutputOptions::MAX_UI_DESPECKLE_TENTHS);
  m_slider->setSingleStep(OutputOptions::UI_DESPECKLE_STEP_TENTHS);
  m_slider->setPageStep(5);
  m_slider->setValue(qRound(OutputOptions::DEFAULT_DESPECKLE * OutputOptions::DESPECKLE_TENTHS_SCALE));
  sliderLayout->addWidget(m_slider);
  layout->addLayout(sliderLayout);

  connect(m_checkBox, &QAbstractButton::clicked, this, [this](bool checked) {
    setSliderEnabled(checked);
    emit edited(value(), false);
  });
  connect(m_slider, &QAbstractSlider::sliderReleased, this, [this] { emit edited(value(), false); });
  connect(m_slider, &QAbstractSlider::valueChanged, this, [this](int val) {
    const double newValue = OutputOptions::despeckleLevelFromTenths(val);
    core::WidgetUtils::showSliderValue(m_slider, m_valueLabel, newValue);
    if (!m_slider->isSliderDown()) {
      emit edited(value(), true);
    }
  });
}

void DespecklePanel::setProfileMode() {
  // Keep the method for API compatibility with DefaultParamsDialog; profile and page panels now
  // share the same despeckle range and step.
  m_slider->setMinimum(OutputOptions::MIN_UI_DESPECKLE_TENTHS);
  m_slider->setMaximum(OutputOptions::MAX_UI_DESPECKLE_TENTHS);
  m_slider->setSingleStep(OutputOptions::UI_DESPECKLE_STEP_TENTHS);
}

void DespecklePanel::load(const double level) {
  const QSignalBlocker checkBlocker(m_checkBox);
  const QSignalBlocker sliderBlocker(m_slider);
  const bool enabled = (level != 0.0);
  m_checkBox->setChecked(enabled);
  if (enabled) {
    m_slider->setValue(qRound(level * OutputOptions::DESPECKLE_TENTHS_SCALE));
  }
  setSliderEnabled(enabled);
  core::WidgetUtils::showSliderValue(m_slider, m_valueLabel,
                                     OutputOptions::despeckleLevelFromTenths(m_slider->value()));
}

double DespecklePanel::value() const {
  return m_checkBox->isChecked() ? OutputOptions::despeckleLevelFromTenths(m_slider->value()) : 0.0;
}

void DespecklePanel::setSliderEnabled(const bool enabled) {
  m_slider->setEnabled(enabled);
  m_valueLabel->setEnabled(enabled);
}

void applyColorModeAvailability(const ColorMode colorMode,
                                QWidget* thresholdOptions,
                                QWidget* despecklePanel,
                                QWidget* pictureShapeOptions,
                                QWidget* splittingOptions,
                                FillingPanel* fillingOptions) {
  const bool thresholdOptionsVisible = (colorMode == MIXED) || (colorMode == BLACK_AND_WHITE);
  const bool pictureShapeVisible = (colorMode == MIXED);
  const bool splittingOptionsVisible = (colorMode == MIXED);

  thresholdOptions->setEnabled(thresholdOptionsVisible);
  despecklePanel->setEnabled(thresholdOptionsVisible);
  pictureShapeOptions->setEnabled(pictureShapeVisible);
  splittingOptions->setEnabled(splittingOptionsVisible);

  fillingOptions->setColorMode(colorMode);
}
}  // namespace output
