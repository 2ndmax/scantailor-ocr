// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_SCANNERPREVIEWDIALOG_H_
#define SCANTAILOR_APP_SCANNERPREVIEWDIALOG_H_

#include <QDialog>
#include <QImage>
#include <QTemporaryDir>

#include "scanner/ScannerTypes.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class ScannerClient;

/**
 * \brief Dialog that acquires a 100-DPI full-bed preview and lets the user adjust the mm crop box.
 */
class ScannerPreviewDialog : public QDialog {
  Q_OBJECT
 public:
  ScannerPreviewDialog(ScannerClient* client,
                       const ScannerCapabilities& caps,
                       const ScanAreaMm& initialAreaMm,
                       QWidget* parent = nullptr,
                       bool autoScanOnOpen = true);
  ~ScannerPreviewDialog() override;

  ScanAreaMm selectedAreaMm() const;
  void setPreviewImage(const QImage& image);
  bool loadPreviewFile(const QString& path, int reportedWidthPx = 0, int reportedHeightPx = 0);
  void setAreaMm(const ScanAreaMm& area);

  /** Exposed for UI unit tests. */
  class PreviewCanvas;
  QWidget* previewCanvasWidget() const;

 public slots:
  void startPreview();

 private:
  void onPresetChanged();
  void onSpinBoxEdited();
  void syncControlsFromArea(const ScanAreaMm& area);

  ScannerClient* m_client = nullptr;
  ScannerCapabilities m_caps;
  QTemporaryDir m_tempDir;
  QString m_previewPath;
  bool m_previewRunning = false;
  bool m_updatingUi = false;

  PreviewCanvas* m_canvas = nullptr;
  QComboBox* m_presetCombo = nullptr;
  QDoubleSpinBox* m_xSpin = nullptr;
  QDoubleSpinBox* m_ySpin = nullptr;
  QDoubleSpinBox* m_wSpin = nullptr;
  QDoubleSpinBox* m_hSpin = nullptr;
  QCheckBox* m_spineLineCheck = nullptr;
  QPushButton* m_refreshBtn = nullptr;
  QLabel* m_statusLabel = nullptr;
};

#endif  // SCANTAILOR_APP_SCANNERPREVIEWDIALOG_H_
