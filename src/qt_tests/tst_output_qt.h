// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef TST_OUTPUT_QT_H
#define TST_OUTPUT_QT_H

#include <QObject>

class TestOutputQt : public QObject {
  Q_OBJECT
 private slots:
  void testShowsPanelAndConnectedTabs();
  void testMixedModeShowsPictureZones();
  void testThumbnailOfPage();
  void testTabbedImageViewEmptyRectAndZeroScrollBar();
  void testDewarpingViewDeleteKeyEmitsChangeAndNullptrSplineSafe();
  void testBinarizationPageSwitchStopsDelayedReload();
  void testBinarizationPreservesUneditedValues();
  void testOutputToggles();
  void testMixedIllumination();
  void testSharedOutputPanels();
  void testDpiAndDespecklePanels();
  void testEnhancementControls();
  void testSeparateTextAndPageColorReduction();
  void testColorSegmenterNoDuplicateReloadOrCrossFieldNormalization();
  void testOptionsWidgetSignalsNullIndexImmediateSwitchAndPostDeskew();
  void testDeferredOrigPreviewAndDespeckleState();
  void testPanelSignalConnections();
};

#endif  // TST_OUTPUT_QT_H
