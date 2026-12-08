// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "tst_scanner_ui_qt.h"

#include <AutoImportPanel.h>
#include <ScannerPanel.h>
#include <ScannerPreviewDialog.h>
#include <TiffWriter.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QImage>
#include <QRadioButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QWidget>
#include <QtTest/QtTest>
#include <cmath>

void TestScannerUiQt::testAutoImportPanelScannerModeToggle() {
  AutoImportPanel panel;
  panel.setInsertingPossible(true);
  panel.setReplaceSelection(1, true);
  panel.setImportPossible(true);
  panel.setImporting(false);

  const QList<QRadioButton*> radios = panel.findChildren<QRadioButton*>();
  QCOMPARE(radios.size(), 3);

  // Without scanner helpers (Linux/macOS behavior): modes stay disabled while Watch folder is off.
  panel.setScannerAvailable(false);
  for (QRadioButton* rb : radios) {
    QVERIFY(!rb->isEnabled());
  }

  // With scanner helpers: modes become enabled even when Watch folder is unchecked.
  panel.setScannerAvailable(true);
  for (QRadioButton* rb : radios) {
    QVERIFY(rb->isEnabled());
  }

  // Unsaved project disables placement modes even with scanner helpers.
  panel.setImportPossible(false);
  for (QRadioButton* rb : radios) {
    QVERIFY(!rb->isEnabled());
  }
}

void TestScannerUiQt::testScannerPanelPresetsAndClamping() {
  ScannerPanel panel;
  ScannerInfo src{QStringLiteral("Plustek OpticPro A360 Plus-TWAIN"), QStringLiteral("Plustek Inc."), ScannerArch::X64};
  ScannerCapabilities caps;
  caps.physicalWidthMm = 304.8;
  caps.physicalHeightMm = 431.8;
  caps.pixelTypes = {ScanColorMode::BlackAndWhite, ScanColorMode::Grayscale, ScanColorMode::Color};
  caps.dpiMin = 100;
  caps.dpiMax = 1200;
  panel.setCapabilities(src, caps);

  panel.selectPreset(ScanAreaPreset::A5);
  ScanAreaMm area = panel.areaMm();
  QVERIFY(std::abs(area.left - 0.0) < 0.2);
  QVERIFY(std::abs(area.top - 0.0) < 0.2);
  QVERIFY(std::abs(area.width() - 148.0) < 0.2);
  QVERIFY(std::abs(area.height() - 210.0) < 0.2);

  // Clamping out-of-range coordinates into bed bounds.
  panel.setAreaMm({250.0, 400.0, 500.0, 600.0});
  area = panel.areaMm();
  QVERIFY(area.right <= 304.8 + 0.15);
  QVERIFY(area.bottom <= 431.8 + 0.15);
  QCOMPARE(panel.currentPreset(), ScanAreaPreset::Custom);
}

void TestScannerUiQt::testScannerPreviewDialogSync() {
  ScannerCapabilities caps;
  caps.physicalWidthMm = 304.8;
  caps.physicalHeightMm = 431.8;

  ScannerPreviewDialog dialog(nullptr, caps, {0.0, 0.0, 148.0, 210.0}, nullptr, false);
  dialog.setPreviewImage(QImage(120, 170, QImage::Format_RGB32));
  dialog.show();
  QVERIFY(QTest::qWaitForWindowExposed(&dialog));

  const QList<QDoubleSpinBox*> spins = dialog.findChildren<QDoubleSpinBox*>();
  QCOMPARE(spins.size(), 4);
  QVERIFY(std::abs(spins[2]->value() - 148.0) < 0.2);
  QVERIFY(std::abs(spins[3]->value() - 210.0) < 0.2);

  // Spinbox edit -> selectedAreaMm & preset update.
  spins[2]->setValue(210.0);
  spins[3]->setValue(297.0);
  QVERIFY(std::abs(dialog.selectedAreaMm().width() - 210.0) < 0.2);
  QVERIFY(std::abs(dialog.selectedAreaMm().height() - 297.0) < 0.2);

  // Mouse drag across PreviewCanvas -> updates selectedAreaMm & spinboxes.
  QWidget* canvas = dialog.previewCanvasWidget();
  QVERIFY(canvas != nullptr);
  const QPoint p1 = QPoint(canvas->width() / 4, canvas->height() / 4);
  const QPoint p2 = QPoint((canvas->width() * 3) / 4, (canvas->height() * 3) / 4);
  QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, p1);
  QTest::mouseMove(canvas, p2);
  QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, p2);

  const ScanAreaMm dragged = dialog.selectedAreaMm();
  QVERIFY(dragged.isValid());
  QVERIFY(dragged.width() >= 5.0);
  QVERIFY(dragged.right <= 304.8 + 0.15);
  QVERIFY(std::abs(spins[0]->value() - dragged.left) < 0.2);
  QVERIFY(std::abs(spins[2]->value() - dragged.width()) < 0.2);
}

void TestScannerUiQt::testScannerPreviewLoadsTiffFile() {
  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());
  const QString tiffPath = tempDir.filePath(QStringLiteral("preview.tif"));

  QImage expected(120, 170, QImage::Format_RGB32);
  expected.fill(Qt::white);
  QVERIFY(TiffWriter::writeImage(tiffPath, expected));

  ScannerCapabilities caps;
  caps.physicalWidthMm = 304.8;
  caps.physicalHeightMm = 431.8;

  ScannerPreviewDialog dialog(nullptr, caps, {0.0, 0.0, 304.8, 431.8}, nullptr, false);
  QVERIFY(dialog.loadPreviewFile(tiffPath, 120, 170));
}

void TestScannerUiQt::testScannerPanelSourceSelectionOption1B() {
  QSettings settings;
  settings.remove(QStringLiteral("scanner"));

  const QList<ScannerInfo> twoScanners{
      {QStringLiteral("Offline Net Scanner"), QStringLiteral("Net"), ScannerArch::X64},
      {QStringLiteral("Plustek OpticPro A360 Plus-TWAIN"), QStringLiteral("Plustek"), ScannerArch::X64},
  };

  {
    ScannerPanel panel;
    QSignalSpy spy(&panel, &ScannerPanel::sourceSelected);
    // Initially disabled placeholder before refresh.
    QVERIFY(!panel.selectedSource().has_value());

    // Two scanners without remembered source -> wait for user choice, no auto-connect.
    panel.setSources(twoScanners);
    QCOMPARE(spy.count(), 0);
    QVERIFY(!panel.selectedSource().has_value());

    // Selecting the second real source emits sourceSelected and remembers it.
    auto* combo = panel.findChild<QComboBox*>();
    QVERIFY(combo != nullptr);
    QVERIFY(combo->isEnabled());
    combo->setCurrentIndex(2);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(panel.selectedSource()->name, QStringLiteral("Plustek OpticPro A360 Plus-TWAIN"));
  }

  // Next session with remembered source -> Refresh connects to it automatically (Option 1B).
  {
    ScannerPanel panel2;
    QSignalSpy spy2(&panel2, &ScannerPanel::sourceSelected);
    panel2.setSources(twoScanners);
    QCOMPARE(spy2.count(), 1);
    QVERIFY(panel2.selectedSource().has_value());
    QCOMPARE(panel2.selectedSource()->name, QStringLiteral("Plustek OpticPro A360 Plus-TWAIN"));
  }
}
