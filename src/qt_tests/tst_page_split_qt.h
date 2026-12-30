// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef TST_PAGE_SPLIT_QT_H
#define TST_PAGE_SPLIT_QT_H

#include <QObject>

class TestPageSplitQt : public QObject {
  Q_OBJECT
 private slots:
  void testSplitProfileChoices();
  void testDetectedLayoutAndPendingPage();
  void testShowsPanelAndConnectedView();
  void testOptionsPanelOutlivesHostChange();
  void testThumbnailOfPage();
  void testHandlesStayCenteredAtHiDpi();
  void testReloadsWhenSwitchingFromUncutWithMissingCutter();
  void testCutterHandleDragWhileZoomedDoesNotInvertLimits();
  void testUnremoveButtonDisabledOutsideTwoPages();
};

#endif  // TST_PAGE_SPLIT_QT_H
