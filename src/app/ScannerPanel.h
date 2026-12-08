// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_SCANNERPANEL_H_
#define SCANTAILOR_APP_SCANNERPANEL_H_

#include <QString>
#include <QWidget>
#include <optional>

#include "scanner/ScannerTypes.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QToolButton;
class CollapsibleGroupBox;

/**
 * \brief The "Scanner" collapsible panel in Step 1 (Fix Orientation) on Windows.
 *
 * Lets the user pick a TWAIN scanner, resolution, color mode, and scan area in mm
 * (manually or via preview), then trigger direct single-page scans.
 */
class ScannerPanel : public QWidget {
  Q_OBJECT
 public:
  explicit ScannerPanel(QWidget* parent = nullptr);
  ~ScannerPanel() override;

  static QString presetDisplayName(ScanAreaPreset preset);

  void setSources(const QList<ScannerInfo>& sources, const QString& warning = QString());
  void setCapabilities(const ScannerInfo& source, const ScannerCapabilities& caps);
  void clearSession();

  void setAreaMm(const ScanAreaMm& area);
  ScanAreaMm areaMm() const;

  const ScannerCapabilities& capabilities() const { return m_capabilities; }
  std::optional<ScannerInfo> selectedSource() const;
  int selectedDpi() const;
  ScanColorMode selectedColorMode() const;
  bool showUi() const;

  ScanRequest buildScanRequest(const QString& outputPath) const;

  void setScanEnabled(bool enabled);
  void setBusy(bool busy, const QString& statusText = QString());
  void setStatusText(const QString& text, bool isError = false);

  /** Updates only the mm fields/preset without saving or emitting user edits; exposed for tests. */
  ScanAreaPreset currentPreset() const;
  void selectPreset(ScanAreaPreset preset);

 signals:
  void refreshRequested();
  void sourceSelected(const ScannerInfo& source);
  void previewRequested();
  void scanRequested();

 private:
  void updateRefreshIcon();
  void updateFieldWidths();
  void populateDpiCombo(const ScannerCapabilities& caps);
  void populateColorCombo(const ScannerCapabilities& caps);
  void populatePresetCombo(double maxW, double maxH);
  void applySpinBoxLimits(double maxW, double maxH);
  void onAreaSpinBoxEdited();
  void onPresetChanged();
  void updateButtonsEnabled();
  void loadSettings();
  void saveSettings();

 protected:
  void changeEvent(QEvent* event) override;

  CollapsibleGroupBox* m_group = nullptr;
  QComboBox* m_sourceCombo = nullptr;
  QToolButton* m_refreshBtn = nullptr;
  QComboBox* m_dpiCombo = nullptr;
  QComboBox* m_colorCombo = nullptr;
  QComboBox* m_presetCombo = nullptr;
  QDoubleSpinBox* m_xSpin = nullptr;
  QDoubleSpinBox* m_ySpin = nullptr;
  QDoubleSpinBox* m_wSpin = nullptr;
  QDoubleSpinBox* m_hSpin = nullptr;
  QPushButton* m_previewBtn = nullptr;
  QCheckBox* m_showUiCheck = nullptr;
  QPushButton* m_scanBtn = nullptr;
  QLabel* m_statusLabel = nullptr;

  ScannerCapabilities m_capabilities;
  bool m_hasListedSources = false;
  bool m_hasSession = false;
  bool m_scanEnabled = true;
  bool m_busy = false;
  bool m_updatingUi = false;

  // Cached persisted values restored on startup / when a source opens.
  QString m_savedSourceName;
  int m_savedDpi = 300;
  ScanColorMode m_savedColor = ScanColorMode::Color;
  ScanAreaMm m_savedAreaMm;
  bool m_hasSavedArea = false;
};

#endif  // SCANTAILOR_APP_SCANNERPANEL_H_
