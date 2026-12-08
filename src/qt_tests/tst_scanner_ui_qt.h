// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_QT_TESTS_TST_SCANNER_UI_QT_H_
#define SCANTAILOR_QT_TESTS_TST_SCANNER_UI_QT_H_

#include <QObject>

class TestScannerUiQt : public QObject {
  Q_OBJECT
 private slots:
  void testAutoImportPanelScannerModeToggle();
  void testScannerPanelPresetsAndClamping();
  void testScannerPreviewDialogSync();
  void testScannerPreviewLoadsTiffFile();
  void testScannerPanelSourceSelectionOption1B();
};

#endif  // SCANTAILOR_QT_TESTS_TST_SCANNER_UI_QT_H_
