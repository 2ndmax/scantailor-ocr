// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ScannerPanel.h"
#include <utility>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpacerItem>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

#include "AccentFrameButton.h"
#include "CollapsibleGroupBox.h"
#include "CoreUtils.h"
#include "ThumbnailBase.h"
#include "Units.h"
#include "WidgetUtils.h"
#include "scanner/ScannerProtocol.h"

namespace {

constexpr double kMinAreaExtentMm = 5.0;

QString colorModeDisplayName(ScanColorMode mode) {
  switch (mode) {
    case ScanColorMode::BlackAndWhite:
      return ScannerPanel::tr("Black & White");
    case ScanColorMode::Grayscale:
      return ScannerPanel::tr("Grayscale");
    case ScanColorMode::Color:
      return ScannerPanel::tr("Color (RGB)");
  }
  return ScannerPanel::tr("Color (RGB)");
}

QDoubleSpinBox* makeMmSpinBox(const QString& accessibleName) {
  auto* spin = new QDoubleSpinBox;
  spin->setKeyboardTracking(false);
  spin->setAccessibleName(accessibleName);
  spin->setRange(0.0, 1000.0);
  return spin;
}

}  // namespace

ScannerPanel::ScannerPanel(QWidget* parent) : QWidget(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(layout->contentsMargins().left(), layout->contentsMargins().top(),
                             layout->contentsMargins().right(), 0);

  m_group = new CollapsibleGroupBox(tr("Scanner"));
  m_group->setObjectName("scannerPanel");
  auto* groupLayout = new QVBoxLayout(m_group);
  layout->addWidget(m_group);

  // Source selector + refresh button
  auto* sourceLayout = new QHBoxLayout;
  m_sourceCombo = new QComboBox;
  m_sourceCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_sourceCombo->setMinimumContentsLength(12);
  m_sourceCombo->addItem(tr("Click refresh to search..."));
  m_refreshBtn = new QToolButton;
  m_refreshBtn->setToolTip(tr("Refresh scanner list"));
  m_refreshBtn->setAccessibleName(tr("Refresh scanner list"));
  updateRefreshIcon();
  sourceLayout->addWidget(m_sourceCombo, 1);
  sourceLayout->addWidget(m_refreshBtn);
  groupLayout->addLayout(sourceLayout);

  // Resolution, color mode, and area preset
  auto* formLayout = new QFormLayout;
  formLayout->setRowWrapPolicy(QFormLayout::DontWrapRows);
  formLayout->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);

  m_dpiCombo = new QComboBox;
  m_dpiCombo->setEditable(true);
  m_dpiCombo->setInsertPolicy(QComboBox::NoInsert);
  m_dpiCombo->setValidator(core::WidgetUtils::createDpiValidator(m_dpiCombo));
  formLayout->addRow(tr("Resolution:"), m_dpiCombo);

  m_colorCombo = new QComboBox;
  m_colorCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  m_colorCombo->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  formLayout->addRow(tr("Color:"), m_colorCombo);

  m_presetCombo = new QComboBox;
  m_presetCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  m_presetCombo->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  formLayout->addRow(tr("Area:"), m_presetCombo);
  groupLayout->addLayout(formLayout);

  // Manual mm bounds (X, Y, Width, Height)
  auto* areaGrid = new QGridLayout;
  m_xSpin = makeMmSpinBox(tr("Left offset (mm)"));
  m_ySpin = makeMmSpinBox(tr("Top offset (mm)"));
  m_wSpin = makeMmSpinBox(tr("Scan width (mm)"));
  m_hSpin = makeMmSpinBox(tr("Scan height (mm)"));

  areaGrid->addWidget(new QLabel(tr("X:")), 0, 0);
  areaGrid->addWidget(m_xSpin, 0, 1);
  areaGrid->addWidget(new QLabel(tr("Y:")), 0, 2);
  areaGrid->addWidget(m_ySpin, 0, 3);
  areaGrid->addWidget(new QLabel(tr("W:")), 1, 0);
  areaGrid->addWidget(m_wSpin, 1, 1);
  areaGrid->addWidget(new QLabel(tr("H:")), 1, 2);
  areaGrid->addWidget(m_hSpin, 1, 3);
  areaGrid->addItem(new QSpacerItem(1, 1, QSizePolicy::Expanding, QSizePolicy::Minimum), 0, 4, 2, 1);
  groupLayout->addLayout(areaGrid);

  m_showUiCheck = new QCheckBox(tr("Show scanner dialog"));
  m_showUiCheck->setToolTip(tr("Show the scanner driver's native dialog before each scan."));
  groupLayout->addWidget(m_showUiCheck);

  auto* actionsLayout = new QHBoxLayout;
  m_previewBtn = new QPushButton(tr("Preview..."));
  m_previewBtn->setToolTip(tr("Acquire a fast full-bed preview to adjust the scan area visually."));
  m_scanBtn = new AccentFrameButton(tr("Scan"));
  m_scanBtn->setToolTip(tr("Scan a page and add it to the project (F5)."));
  actionsLayout->addWidget(m_previewBtn, 1);
  actionsLayout->addWidget(m_scanBtn, 1);
  groupLayout->addLayout(actionsLayout);

  m_statusLabel = new QLabel(tr("Not connected"));
  m_statusLabel->setWordWrap(true);
  groupLayout->addWidget(m_statusLabel);

  loadSettings();
  populateDpiCombo(m_capabilities);
  populateColorCombo(m_capabilities);
  populatePresetCombo(m_capabilities.physicalWidthMm, m_capabilities.physicalHeightMm);
  updateFieldWidths();
  applySpinBoxLimits(m_capabilities.physicalWidthMm, m_capabilities.physicalHeightMm);
  setAreaMm(m_hasSavedArea ? m_savedAreaMm
                           : scanner_protocol::areaForPreset(ScanAreaPreset::FullBed, m_capabilities.physicalWidthMm,
                                                             m_capabilities.physicalHeightMm));

  connect(m_refreshBtn, &QToolButton::clicked, this, &ScannerPanel::refreshRequested);
  connect(m_sourceCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (m_updatingUi || index < 0) {
      return;
    }
    const QVariant v = m_sourceCombo->itemData(index);
    if (!v.canConvert<ScannerInfo>()) {
      return;
    }
    const ScannerInfo info = v.value<ScannerInfo>();
    if (info.isValid()) {
      m_savedSourceName = info.name;
      saveSettings();
      emit sourceSelected(info);
    }
  });
  connect(m_dpiCombo, &QComboBox::currentTextChanged, this, [this]() {
    if (!m_updatingUi) {
      saveSettings();
    }
  });
  connect(m_colorCombo, &QComboBox::currentIndexChanged, this, [this]() {
    if (!m_updatingUi) {
      saveSettings();
    }
  });
  connect(m_presetCombo, &QComboBox::currentIndexChanged, this, &ScannerPanel::onPresetChanged);
  connect(m_xSpin, &QDoubleSpinBox::valueChanged, this, &ScannerPanel::onAreaSpinBoxEdited);
  connect(m_ySpin, &QDoubleSpinBox::valueChanged, this, &ScannerPanel::onAreaSpinBoxEdited);
  connect(m_wSpin, &QDoubleSpinBox::valueChanged, this, &ScannerPanel::onAreaSpinBoxEdited);
  connect(m_hSpin, &QDoubleSpinBox::valueChanged, this, &ScannerPanel::onAreaSpinBoxEdited);
  connect(m_showUiCheck, &QCheckBox::toggled, this, [this]() {
    if (!m_updatingUi) {
      saveSettings();
    }
  });
  connect(m_previewBtn, &QPushButton::clicked, this, &ScannerPanel::previewRequested);
  connect(m_scanBtn, &QPushButton::clicked, this, &ScannerPanel::scanRequested);

  updateButtonsEnabled();
}

ScannerPanel::~ScannerPanel() = default;

QString ScannerPanel::presetDisplayName(ScanAreaPreset preset) {
  switch (preset) {
    case ScanAreaPreset::FullBed:
      return tr("Full bed");
    case ScanAreaPreset::A3:
      return tr("A3 (297 x 420 mm)");
    case ScanAreaPreset::A4Portrait:
      return tr("A4 Portrait (210 x 297 mm)");
    case ScanAreaPreset::A4Landscape:
      return tr("A4 Landscape (297 x 210 mm)");
    case ScanAreaPreset::A5:
      return tr("A5 (148 x 210 mm)");
    case ScanAreaPreset::Custom:
      return tr("Custom");
  }
  return tr("Custom");
}

void ScannerPanel::setSources(const QList<ScannerInfo>& sources, const QString& warning) {
  m_updatingUi = true;
  const QString previousSelection = m_sourceCombo->currentData().canConvert<ScannerInfo>()
                                        ? m_sourceCombo->currentData().value<ScannerInfo>().name
                                        : QString();
  const QString preferredName = !previousSelection.isEmpty() ? previousSelection : m_savedSourceName;

  m_sourceCombo->clear();
  m_hasSession = false;
  m_hasListedSources = !sources.isEmpty();

  if (sources.isEmpty()) {
    m_sourceCombo->addItem(tr("No scanners found"));
    m_updatingUi = false;
    setStatusText(warning.isEmpty() ? tr("No TWAIN scanners detected.") : warning, !warning.isEmpty());
    updateButtonsEnabled();
    return;
  }

  int matchedIdx = -1;
  if (!preferredName.isEmpty()) {
    for (int i = 0; i < sources.size(); ++i) {
      if (sources.at(i).name == preferredName) {
        matchedIdx = i;
        break;
      }
    }
  }
  if (matchedIdx < 0 && sources.size() == 1) {
    matchedIdx = 0;
  }

  int comboOffset = 0;
  if (matchedIdx < 0) {
    // Multiple scanners without a remembered match: wait until the user picks one before opening.
    m_sourceCombo->addItem(tr("Select scanner..."));
    comboOffset = 1;
  }

  for (int i = 0; i < sources.size(); ++i) {
    const ScannerInfo& src = sources.at(i);
    const QString label = (src.arch == ScannerArch::X86) ? QStringLiteral("%1 (32-bit)").arg(src.name) : src.name;
    m_sourceCombo->addItem(label, QVariant::fromValue(src));
    const QString tip
        = src.manufacturer.isEmpty() ? src.name : QStringLiteral("%1 (%2)").arg(src.name, src.manufacturer);
    m_sourceCombo->setItemData(i + comboOffset, tip, Qt::ToolTipRole);
  }
  m_sourceCombo->setCurrentIndex((matchedIdx >= 0) ? (matchedIdx + comboOffset) : 0);
  m_updatingUi = false;

  if (!warning.isEmpty()) {
    setStatusText(warning, true);
  } else if (matchedIdx < 0) {
    setStatusText(tr("Select a scanner to connect."));
  }
  updateButtonsEnabled();

  if (const auto src = selectedSource()) {
    emit sourceSelected(*src);
  }
}

void ScannerPanel::setCapabilities(const ScannerInfo& source, const ScannerCapabilities& caps) {
  m_capabilities = caps;
  m_hasSession = true;

  const QString prevName = source.name;
  if (!prevName.isEmpty()) {
    m_savedSourceName = prevName;
  }

  m_updatingUi = true;
  populateDpiCombo(caps);
  populateColorCombo(caps);
  populatePresetCombo(caps.physicalWidthMm, caps.physicalHeightMm);
  applySpinBoxLimits(caps.physicalWidthMm, caps.physicalHeightMm);

  const ScanAreaMm target = m_hasSavedArea ? m_savedAreaMm
                                           : scanner_protocol::areaForPreset(
                                                 ScanAreaPreset::FullBed, caps.physicalWidthMm, caps.physicalHeightMm);
  m_updatingUi = false;

  setAreaMm(target);
  setStatusText(tr("Ready (%1 x %2 mm)").arg(caps.physicalWidthMm, 0, 'f', 1).arg(caps.physicalHeightMm, 0, 'f', 1));
  updateButtonsEnabled();
}

void ScannerPanel::clearSession() {
  m_hasSession = false;
  updateButtonsEnabled();
}

void ScannerPanel::setAreaMm(const ScanAreaMm& area) {
  const double maxW = m_capabilities.physicalWidthMm;
  const double maxH = m_capabilities.physicalHeightMm;
  const ScanAreaMm clamped = scanner_protocol::clampScanAreaMm(area, maxW, maxH, kMinAreaExtentMm);

  m_updatingUi = true;
  {
    const QSignalBlocker bx(m_xSpin);
    const QSignalBlocker by(m_ySpin);
    const QSignalBlocker bw(m_wSpin);
    const QSignalBlocker bh(m_hSpin);
    m_xSpin->setValue(clamped.left);
    m_ySpin->setValue(clamped.top);
    m_wSpin->setValue(clamped.width());
    m_hSpin->setValue(clamped.height());
  }

  const ScanAreaPreset matched = scanner_protocol::matchAreaPreset(clamped, maxW, maxH);
  const int presetIdx = m_presetCombo->findData(static_cast<int>(matched));
  if (presetIdx >= 0) {
    const QSignalBlocker bp(m_presetCombo);
    m_presetCombo->setCurrentIndex(presetIdx);
  }
  m_updatingUi = false;

  m_savedAreaMm = clamped;
  m_hasSavedArea = true;
  saveSettings();
}

ScanAreaMm ScannerPanel::areaMm() const {
  return ScanAreaMm::fromXYWH(m_xSpin->value(), m_ySpin->value(), m_wSpin->value(), m_hSpin->value());
}

std::optional<ScannerInfo> ScannerPanel::selectedSource() const {
  const QVariant v = m_sourceCombo->currentData();
  if (!v.canConvert<ScannerInfo>()) {
    return std::nullopt;
  }
  const ScannerInfo info = v.value<ScannerInfo>();
  return info.isValid() ? std::optional<ScannerInfo>(info) : std::nullopt;
}

int ScannerPanel::selectedDpi() const {
  bool ok = false;
  int dpi = core::CoreUtils::dpiFromText(m_dpiCombo->currentText(), &ok);
  if (!ok || dpi <= 0) {
    dpi = 300;
  }
  return std::clamp(dpi, m_capabilities.dpiMin, std::max(m_capabilities.dpiMin, m_capabilities.dpiMax));
}

ScanColorMode ScannerPanel::selectedColorMode() const {
  const QVariant v = m_colorCombo->currentData();
  if (v.isValid()) {
    return static_cast<ScanColorMode>(v.toInt());
  }
  return ScanColorMode::Color;
}

bool ScannerPanel::showUi() const {
  return m_showUiCheck->isChecked();
}

ScanRequest ScannerPanel::buildScanRequest(const QString& outputPath) const {
  ScanRequest req;
  req.outputPath = outputPath;
  req.dpi = selectedDpi();
  req.color = selectedColorMode();
  req.areaMm = areaMm();
  req.showUI = showUi();
  return req;
}

void ScannerPanel::setScanEnabled(bool enabled) {
  m_scanEnabled = enabled;
  updateButtonsEnabled();
}

void ScannerPanel::setBusy(bool busy, const QString& statusText) {
  m_busy = busy;
  if (!statusText.isEmpty()) {
    setStatusText(statusText, false);
  }
  updateButtonsEnabled();
}

void ScannerPanel::setStatusText(const QString& text, bool isError) {
  m_statusLabel->setText(text);
  m_statusLabel->setStyleSheet(isError ? QStringLiteral("color: #c62828;") : QString());
}

ScanAreaPreset ScannerPanel::currentPreset() const {
  const QVariant v = m_presetCombo->currentData();
  return v.isValid() ? static_cast<ScanAreaPreset>(v.toInt()) : ScanAreaPreset::Custom;
}

void ScannerPanel::selectPreset(ScanAreaPreset preset) {
  const int idx = m_presetCombo->findData(static_cast<int>(preset));
  if (idx >= 0) {
    m_presetCombo->setCurrentIndex(idx);
  }
}

void ScannerPanel::populateDpiCombo(const ScannerCapabilities& caps) {
  const QSignalBlocker blocker(m_dpiCombo);
  const int desiredDpi = m_hasSavedArea ? selectedDpi() : m_savedDpi;

  m_dpiCombo->clear();
  QList<int> choices;
  if (!caps.dpiList.isEmpty() && caps.dpiList.size() <= 20) {
    choices = caps.dpiList;
  } else {
    for (int d : {75, 100, 150, 200, 300, 400, 600, 1200}) {
      if (d >= caps.dpiMin && d <= caps.dpiMax) {
        choices.append(d);
      }
    }
    if (choices.isEmpty()) {
      choices.append(caps.dpiMin);
      if (caps.dpiMax > caps.dpiMin) {
        choices.append(caps.dpiMax);
      }
    }
  }
  for (int d : std::as_const(choices)) {
    m_dpiCombo->addItem(core::CoreUtils::dpiText(d), d);
  }

  m_dpiCombo->setValidator(core::WidgetUtils::createDpiValidator(m_dpiCombo));
  const int clampedDpi = std::clamp(desiredDpi, caps.dpiMin, std::max(caps.dpiMin, caps.dpiMax));
  const int exactIdx = m_dpiCombo->findData(clampedDpi);
  if (exactIdx >= 0) {
    m_dpiCombo->setCurrentIndex(exactIdx);
  } else {
    m_dpiCombo->setEditText(core::CoreUtils::dpiText(clampedDpi));
  }
  if (QLineEdit* edit = m_dpiCombo->lineEdit()) {
    edit->setCursorPosition(0);
  }
}

void ScannerPanel::populateColorCombo(const ScannerCapabilities& caps) {
  const QSignalBlocker blocker(m_colorCombo);
  const ScanColorMode desired = (m_colorCombo->count() > 0) ? selectedColorMode() : m_savedColor;

  m_colorCombo->clear();
  const QList<ScanColorMode> modes
      = caps.pixelTypes.isEmpty()
            ? QList<ScanColorMode>{ScanColorMode::BlackAndWhite, ScanColorMode::Grayscale, ScanColorMode::Color}
            : caps.pixelTypes;
  for (ScanColorMode mode : modes) {
    m_colorCombo->addItem(colorModeDisplayName(mode), static_cast<int>(mode));
  }

  int idx = m_colorCombo->findData(static_cast<int>(desired));
  if (idx < 0) {
    idx = m_colorCombo->findData(static_cast<int>(ScanColorMode::Color));
  }
  if (idx < 0) {
    idx = 0;
  }
  m_colorCombo->setCurrentIndex(idx);
}

void ScannerPanel::populatePresetCombo(double maxW, double maxH) {
  const QSignalBlocker blocker(m_presetCombo);
  m_presetCombo->clear();
  const auto presets = scanner_protocol::availableAreaPresets(maxW, maxH);
  for (ScanAreaPreset preset : presets) {
    m_presetCombo->addItem(presetDisplayName(preset), static_cast<int>(preset));
  }
}

void ScannerPanel::applySpinBoxLimits(double maxW, double maxH) {
  const QSignalBlocker bx(m_xSpin);
  const QSignalBlocker by(m_ySpin);
  const QSignalBlocker bw(m_wSpin);
  const QSignalBlocker bh(m_hSpin);

  const double effMinW = std::min(kMinAreaExtentMm, maxW);
  const double effMinH = std::min(kMinAreaExtentMm, maxH);
  m_xSpin->setRange(0.0, std::max(0.0, maxW - effMinW));
  m_ySpin->setRange(0.0, std::max(0.0, maxH - effMinH));
  m_wSpin->setRange(effMinW, maxW);
  m_hSpin->setRange(effMinH, maxH);
}

void ScannerPanel::onAreaSpinBoxEdited() {
  if (m_updatingUi) {
    return;
  }
  setAreaMm(scanner_protocol::adjustScanAreaMm(m_xSpin->value(), m_ySpin->value(), m_wSpin->value(), m_hSpin->value(),
                                               sender() == m_wSpin, sender() == m_hSpin, m_capabilities.physicalWidthMm,
                                               m_capabilities.physicalHeightMm, kMinAreaExtentMm));
}

void ScannerPanel::onPresetChanged() {
  if (m_updatingUi) {
    return;
  }
  const ScanAreaPreset preset = currentPreset();
  if (preset == ScanAreaPreset::Custom) {
    return;
  }
  setAreaMm(scanner_protocol::areaForPreset(preset, m_capabilities.physicalWidthMm, m_capabilities.physicalHeightMm));
}

void ScannerPanel::updateButtonsEnabled() {
  const bool interactive = !m_busy && m_hasSession;
  m_sourceCombo->setEnabled(!m_busy && m_hasListedSources);
  m_refreshBtn->setEnabled(!m_busy);
  m_dpiCombo->setEnabled(interactive);
  m_colorCombo->setEnabled(interactive);
  m_presetCombo->setEnabled(interactive);
  m_xSpin->setEnabled(interactive);
  m_ySpin->setEnabled(interactive);
  m_wSpin->setEnabled(interactive);
  m_hSpin->setEnabled(interactive);
  m_showUiCheck->setEnabled(interactive);
  m_previewBtn->setEnabled(interactive);
  m_scanBtn->setEnabled(interactive && m_scanEnabled);
  m_scanBtn->setToolTip((interactive && !m_scanEnabled) ? tr("Save the project and choose a scan folder first.")
                                                        : tr("Scan a page and add it to the project (F5)."));
}

void ScannerPanel::updateRefreshIcon() {
  if (!m_refreshBtn) {
    return;
  }
  constexpr int kIconSize = 16;
  constexpr int kScale = 2;
  QPixmap pixmap(kIconSize * kScale, kIconSize * kScale);
  pixmap.setDevicePixelRatio(kScale);
  pixmap.fill(Qt::transparent);

  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  ThumbnailBase::drawRefreshArrow(painter, QRectF(-1.5, -1.5, kIconSize + 3.0, kIconSize + 3.0),
                                  m_refreshBtn->palette().color(QPalette::ButtonText));
  m_refreshBtn->setIcon(QIcon(pixmap));
}

void ScannerPanel::updateFieldWidths() {
  if (m_dpiCombo) {
    core::WidgetUtils::setDpiFieldWidth(m_dpiCombo);
  }
  for (QDoubleSpinBox* spin : {m_xSpin, m_ySpin, m_wSpin, m_hSpin}) {
    if (spin) {
      core::WidgetUtils::setUpLengthField(spin, MILLIMETRES, 999.9);
    }
  }
}

void ScannerPanel::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (!event) {
    return;
  }
  if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
    updateRefreshIcon();
  }
  if (event->type() == QEvent::StyleChange || event->type() == QEvent::FontChange) {
    updateFieldWidths();
  }
}

void ScannerPanel::loadSettings() {
  QSettings settings;
  settings.beginGroup(QStringLiteral("scanner"));
  m_savedSourceName = settings.value(QStringLiteral("lastSource")).toString();
  m_savedDpi = settings.value(QStringLiteral("dpi"), 300).toInt();
  if (const auto color = scanner_protocol::colorModeFromWire(settings.value(QStringLiteral("color")).toString())) {
    m_savedColor = *color;
  }
  if (settings.contains(QStringLiteral("areaW")) && settings.contains(QStringLiteral("areaH"))) {
    const double x = settings.value(QStringLiteral("areaX"), 0.0).toDouble();
    const double y = settings.value(QStringLiteral("areaY"), 0.0).toDouble();
    const double w = settings.value(QStringLiteral("areaW"), 0.0).toDouble();
    const double h = settings.value(QStringLiteral("areaH"), 0.0).toDouble();
    if (w > 0.0 && h > 0.0) {
      m_savedAreaMm = ScanAreaMm::fromXYWH(x, y, w, h);
      m_hasSavedArea = true;
    }
  }
  {
    const QSignalBlocker blocker(m_showUiCheck);
    m_showUiCheck->setChecked(settings.value(QStringLiteral("showUI"), false).toBool());
  }
  settings.endGroup();
}

void ScannerPanel::saveSettings() {
  if (m_updatingUi) {
    return;
  }
  QSettings settings;
  settings.beginGroup(QStringLiteral("scanner"));
  if (!m_savedSourceName.isEmpty()) {
    settings.setValue(QStringLiteral("lastSource"), m_savedSourceName);
  }
  settings.setValue(QStringLiteral("dpi"), selectedDpi());
  settings.setValue(QStringLiteral("color"), scanner_protocol::colorModeToWire(selectedColorMode()));
  const ScanAreaMm area = areaMm();
  settings.setValue(QStringLiteral("areaX"), area.left);
  settings.setValue(QStringLiteral("areaY"), area.top);
  settings.setValue(QStringLiteral("areaW"), area.width());
  settings.setValue(QStringLiteral("areaH"), area.height());
  settings.setValue(QStringLiteral("showUI"), showUi());
  settings.endGroup();
}
