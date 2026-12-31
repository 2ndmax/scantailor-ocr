// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef TST_APP_UI_QT_H
#define TST_APP_UI_QT_H

#include <QObject>

class TestAppUiQt : public QObject {
  Q_OBJECT
 private slots:
  void testInsertDialogHidesProjectImages();
  void testInsertDialogRejectsTypedProjectImage();
  void testInsertDialogKeepsOnlyNewFilesInOrder();
  void testAutoImportReplaceSkipsRemovalWhenInsertRejected();
  void testStateIconCreatesAllColors();
  void testFixDpiTreeModelIndexRejectsInvalidIndices();
  void testThumbnailSelectionAfterRebuild();
  void testThumbnailSequenceDuplicateInsertAndSingleColumnCentering();
  void testThumbnailSequenceSurvivesRemovalDuringSelectionQuestion();
  void testExportPageOrderAndSelection();
  void testExportViewStatusFollowsFiles();
  void testExportViewClearsStatusOnRowRemoval();
  void testProjectFilesDialogSanitizesPathsStopsTimersAndChecksOutDirFirst();
  void testEmptyBatchKeepsFiltersEnabled();
  void testWorkspaceTransitions();
  void testMainWindowHidesRemovedKeepOwnershipWidgetsAndGuardsAutoImport();
  void testMainWindowDestructionWithScrolledThumbnails();
  void testProfileAlignmentRoundTrip();
  void testDefaultParamsDialogOpenSwitchTabsAndInteract();
  void testDefaultParamsDialogColorSegmenterSaveReopenAndModeSeparation();
  void testDefaultParamsDialogFirstFiveStagesSaveReopenAndCancelRoundTrip();
  void testDefaultParamsDialogPreservesUneditedDespeckleLevel();
  void testDefaultParamsDialogRejectsReservedSourceProfileName();
  void testRelinkingModelTreePrefixReplaceAndMergeRejection();
  void testRelinkingKeepsDirectoryPrefixesAcrossSignals();
  void testRelinkingRootAndBareNames_data();
  void testRelinkingRootAndBareNames();
  void testRelinkingDialogShowFilterAndEdit();
  void testSettingsDialogOpenToggleAndCommit();
  void testExportOptionsInProfileAndProject();
  void testExportViewOptionsToggleAndPdfExportRun();
  void testZoneCreationInteraction_data();
  void testZoneCreationInteraction();
  void testMainAreaViewHostOwnershipAndOverlay();
};

#endif  // TST_APP_UI_QT_H
