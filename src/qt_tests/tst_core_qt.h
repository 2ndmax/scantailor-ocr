// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef TST_CORE_QT_H
#define TST_CORE_QT_H

#include <QObject>

class TestCoreQt : public QObject {
  Q_OBJECT
 private slots:
  void testNestedUiRefresh();
  void testUnitsToString();
  void testUnitsFromString();
  void testUnitsToLocalizedString();
  void testUtilsDoubleToString();
  void testSmartFilenameOrdering();
  void testPageSplitKeepsLayoutTypeWithoutParams();
  void testOutputDisplayKeepsColorEqualization();
  void testOutputStrengthFieldSetsTheValueItsMethodReads();
  void testOutputMethodKeepsItsValuesWhenAnotherIsChosen();
  void testOutputStrengthToolTipNamesTheDefaultOfItsMethod();
  void testOutputDpiChangeUpdatesDewarpingMode();
  void testOutputDpiChangeKeepsTheMethodOfAPageWithoutAModel();
  void testOutputDewarpingCheckBoxAndMethodList();
  void testOutputPageSwitchDropsDelayedReload();
  void testOutputPageSwitchRedoesPreviousThumbnail();
  void testCancelledTaskReportsBack();
  void testFailedTaskReportsBack();
  void testImplausibleSettingsFallBackToDefaults();
  void testPageSplitThumbnailSkipsLineOutsideThePage();
  void testMissingImageShowsError();
  void testRepeatedOutOfMemoryDoesNotCrash();
  void testThumbnailCacheEvictsFirstLoadedItem();
  void testThumbnailCacheClampsNonPositiveCapacity();
  void testImageViewCoordMapperGeometry();
  void testImageViewInjectedExecutorAndInfoListener();
  void testColorSchemeManagerAndIconProviderIsolation();
};

#endif
