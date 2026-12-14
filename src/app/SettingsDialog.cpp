// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SettingsDialog.h"

#include <ApplicationSettings.h>
#include <Units.h>
#include <UnitsProvider.h>
#include <color_schemes/dark_scheme_colors.h>
#include <color_schemes/light_scheme_colors.h>

#include <QColorDialog>
#include <QPainter>
#include <QtCore/QDir>
#include <algorithm>
#include <cmath>

#include "Application.h"
#include "CollapsibleGroupBox.h"
#include "OpenGLSupport.h"
#include "ThreadBudget.h"

SettingsDialog::SettingsDialog(QWidget* parent) : QDialog(parent) {
  ui.setupUi(this);
  CollapsibleGroupBox::styleGroupBoxes(this);

  ApplicationSettings& settings = ApplicationSettings::getInstance();

  if (!OpenGLSupport::supported()) {
    ui.enableOpenglCb->setChecked(false);
    ui.enableOpenglCb->setEnabled(false);
    ui.openglDeviceLabel->setEnabled(false);
    ui.openglDeviceLabel->setText(tr("Your hardware or driver doesn't provide the necessary features."));
  } else {
    ui.enableOpenglCb->setChecked(settings.get(ApplicationSettings::OpenGlEnabled));
    const QString openglDevicePattern = ui.openglDeviceLabel->text();
    ui.openglDeviceLabel->setText(openglDevicePattern.arg(OpenGLSupport::deviceName()));
  }

  ui.colorSchemeBox->addItem(tr("Dark"), "dark");
  ui.colorSchemeBox->addItem(tr("Light"), "light");
  ui.colorSchemeBox->addItem(tr("System"), "native");
  ui.colorSchemeBox->setCurrentIndex(
      std::max(0, ui.colorSchemeBox->findData(settings.get(ApplicationSettings::ColorScheme))));
  connect(ui.colorSchemeBox, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
          [this](int) { updateAccentColorDisplay(); });

  m_accentColor = settings.getAccentColor();
  connect(ui.accentColorButton, &QPushButton::clicked, this, &SettingsDialog::chooseAccentColor);
  connect(ui.accentColorDefaultButton, &QPushButton::clicked, this, [this]() {
    m_accentColor = QColor();
    updateAccentColorDisplay();
  });
  updateAccentColorDisplay();

  if (auto* app = qobject_cast<Application*>(qApp)) {
    for (const QString& locale : app->getLanguagesList()) {
      // Each language in its own name, so it is findable even if the interface is in a language one cannot read.
      QString languageName = QLocale(locale).nativeLanguageName();
      ui.languageBox->addItem(languageName, locale);
    }
    m_initialLanguage = app->getCurrentLocale();
    ui.languageBox->setCurrentIndex(std::max(0, ui.languageBox->findData(m_initialLanguage)));
    ui.languageBox->setEnabled(ui.languageBox->count() > 1);
  } else {
    ui.languageBox->setEnabled(false);
  }

  ui.unitsBox->addItem(tr("Pixels"), unitsToString(PIXELS));
  ui.unitsBox->addItem(tr("Millimeters"), unitsToString(MILLIMETRES));
  ui.unitsBox->addItem(tr("Centimeters"), unitsToString(CENTIMETRES));
  ui.unitsBox->addItem(tr("Inches"), unitsToString(INCHES));
  ui.unitsBox->setCurrentIndex(
      std::max(0, ui.unitsBox->findData(unitsToString(UnitsProvider::getInstance().getUnits()))));

  ui.highlightDeviationCB->setChecked(settings.get(ApplicationSettings::HighlightDeviation));

  ui.deskewDeviationCoefSB->setValue(settings.get(ApplicationSettings::DeskewDeviationCoef));
  // In degrees, unlike the others, which are a percentage of the mean.
  ui.deskewDeviationThresholdSB->setSuffix(QString(QChar(0x00B0)));
  ui.deskewDeviationThresholdSB->setValue(settings.get(ApplicationSettings::DeskewDeviationThreshold));
  ui.selectContentDeviationCoefSB->setValue(settings.get(ApplicationSettings::SelectContentDeviationCoef));
  ui.selectContentDeviationThresholdSB->setValue(settings.get(ApplicationSettings::SelectContentDeviationThreshold));
  ui.marginsDeviationCoefSB->setValue(settings.get(ApplicationSettings::MarginsDeviationCoef));
  ui.marginsDeviationThresholdSB->setValue(settings.get(ApplicationSettings::MarginsDeviationThreshold));

  ui.autoSaveProjectCB->setChecked(settings.get(ApplicationSettings::AutoSaveProject));

  ui.thumbnailQualitySB->setValue(settings.get(ApplicationSettings::ThumbnailQuality).width());
  ui.thumbnailSizeSB->setValue(settings.get(ApplicationSettings::MaxLogicalThumbnailSize).toSize().width());

  ui.singleColumnThumbnailsCB->setChecked(settings.get(ApplicationSettings::SingleColumnThumbnailDisplay));
  ui.cancelingSelectionQuestionCB->setChecked(settings.get(ApplicationSettings::CancelingSelectionQuestion));

  ui.deskewHandleDistanceSB->setRange(ApplicationSettings::MIN_DESKEW_HANDLE_DISTANCE,
                                      ApplicationSettings::MAX_DESKEW_HANDLE_DISTANCE);
  ui.deskewHandleDistanceSB->setValue(settings.getDeskewHandleDistance());

  ui.processingThreadsSB->setRange(1, ThreadBudget::availableThreads());
  ui.processingThreadsSB->setValue(settings.getProcessingThreads());
  ui.processingThreadsMaxLabel->setText(tr("of %1").arg(ThreadBudget::availableThreads()));

  connect(ui.buttonBox, &QDialogButtonBox::accepted, this, &SettingsDialog::commitChanges);
}

SettingsDialog::~SettingsDialog() = default;

void SettingsDialog::commitChanges() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();

  settings.set(ApplicationSettings::OpenGlEnabled, ui.enableOpenglCb->isChecked());
  settings.set(ApplicationSettings::AutoSaveProject, ui.autoSaveProjectCB->isChecked());
  settings.set(ApplicationSettings::HighlightDeviation, ui.highlightDeviationCB->isChecked());
  bool colorsChanged = (m_accentColor != settings.getAccentColor());
  if (ui.colorSchemeBox->currentIndex() >= 0) {
    const QString colorScheme = ui.colorSchemeBox->currentData().toString();
    colorsChanged = colorsChanged || (colorScheme != settings.get(ApplicationSettings::ColorScheme));
    settings.set(ApplicationSettings::ColorScheme, colorScheme);
  }
  settings.setAccentColor(m_accentColor);

  bool languageChanged = false;
  if (ui.languageBox->currentIndex() >= 0) {
    const QString language = ui.languageBox->currentData().toString();
    languageChanged = (language != m_initialLanguage);
    settings.set(ApplicationSettings::Language, language);
  }

  if (ui.unitsBox->currentIndex() >= 0) {
    const Units units = unitsFromString(ui.unitsBox->currentData().toString());
    settings.set(ApplicationSettings::Units, unitsToString(units));
    // Tells the open views and the status bar, which show lengths in these units.
    UnitsProvider::getInstance().setUnits(units);
  }

  settings.set(ApplicationSettings::DeskewDeviationCoef, ui.deskewDeviationCoefSB->value());
  settings.set(ApplicationSettings::DeskewDeviationThreshold, ui.deskewDeviationThresholdSB->value());
  settings.set(ApplicationSettings::SelectContentDeviationCoef, ui.selectContentDeviationCoefSB->value());
  settings.set(ApplicationSettings::SelectContentDeviationThreshold, ui.selectContentDeviationThresholdSB->value());
  settings.set(ApplicationSettings::MarginsDeviationCoef, ui.marginsDeviationCoefSB->value());
  settings.set(ApplicationSettings::MarginsDeviationThreshold, ui.marginsDeviationThresholdSB->value());

  {
    const int quality = ui.thumbnailQualitySB->value();
    settings.set(ApplicationSettings::ThumbnailQuality, QSize(quality, quality));
  }
  {
    const double width = ui.thumbnailSizeSB->value();
    const double height = std::round((width * (16.0 / 25.0)) * 100) / 100;
    settings.set(ApplicationSettings::MaxLogicalThumbnailSize, QSizeF(width, height));
  }

  settings.set(ApplicationSettings::SingleColumnThumbnailDisplay, ui.singleColumnThumbnailsCB->isChecked());
  settings.set(ApplicationSettings::CancelingSelectionQuestion, ui.cancelingSelectionQuestionCB->isChecked());
  settings.setDeskewHandleDistance(ui.deskewHandleDistanceSB->value());
  settings.setProcessingThreads(ui.processingThreadsSB->value());

  emit settingsChanged(colorsChanged || languageChanged);
}

void SettingsDialog::chooseAccentColor() {
  const QColor shown = displayedAccentColor();
  const QColor color = QColorDialog::getColor(shown, this, tr("Accent Color"));
  if (!color.isValid() || (color == shown)) {
    return;
  }
  m_accentColor = color;
  updateAccentColorDisplay();
}

QColor SettingsDialog::displayedAccentColor() const {
  if (m_accentColor.isValid()) {
    return m_accentColor;
  }
  return QColor((ui.colorSchemeBox->currentData().toString() == "light") ? light_scheme_colors::accent
                                                                         : dark_scheme_colors::accent);
}

void SettingsDialog::updateAccentColorDisplay() {
  // The native color scheme takes its colors from the system.
  const bool native = (ui.colorSchemeBox->currentData().toString() == "native");
  const QColor shown = displayedAccentColor();

  QPixmap swatch(16, 16);
  swatch.fill(shown);
  {
    QPainter painter(&swatch);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawRect(swatch.rect().adjusted(0, 0, -1, -1));
  }
  ui.accentColorButton->setIcon(QIcon(swatch));
  ui.accentColorButton->setText(shown.name());
  ui.accentColorLabel->setEnabled(!native);
  ui.accentColorButton->setEnabled(!native);
  ui.accentColorDefaultButton->setEnabled(!native && m_accentColor.isValid());
}
