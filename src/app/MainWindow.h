// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_MAINWINDOW_H_
#define SCANTAILOR_APP_MAINWINDOW_H_

#include <QMainWindow>
#include <QObjectCleanupHandler>
#include <QPointer>
#include <QSet>
#include <QSizeF>
#include <QString>
#include <QTimer>
#include <array>
#include <functional>
#include <memory>
#include <set>
#include <vector>

#include "AbstractCommand.h"
#include "BackgroundTask.h"
#include "BeforeOrAfter.h"
#include "ExportView.h"
#include "FilterResult.h"
#include "FilterUiInterface.h"
#include "ImageFileInfo.h"
#include "ImageId.h"
#include "NonCopyable.h"
#include "PageId.h"
#include "PageView.h"
#include "ProjectLock.h"
#include "ProjectSession.h"
#include "StatusBarPanel.h"
#include "ThumbnailSequence.h"
#include "ui_MainWindow.h"

class AbstractFilter;
class AbstractRelinker;
class DefaultParams;
class ThumbnailPixmapCache;
class ProjectPages;
class PageSequence;
class StageSequence;
class FilterUiSequence;
class PageOrderProvider;
class PageSelectionAccessor;
class FilterOptionsWidget;
class ProcessingIndicationWidget;
class ImageViewBase;
class PageInfo;
class QStackedLayout;
class AutoImportController;
class ProcessingController;
class ProjectReader;
class DebugImages;
class ProjectCreationContext;
class ProjectOpeningContext;
class TabbedDebugImages;
class FixDpiDialog;
class OutOfMemoryDialog;
class QLineF;
class QRectF;
class QLayout;
class TestAppUiQt;

class MainWindow : public QMainWindow, private FilterUiInterface, private Ui::MainWindow {
  DECLARE_NON_COPYABLE(MainWindow)

  Q_OBJECT
  friend class TestAppUiQt;

 public:
  MainWindow();

  ~MainWindow() override;

  PageSequence allPages() const;

  std::set<PageId> selectedPages() const;

 protected:
  bool eventFilter(QObject* obj, QEvent* ev) override;

  void closeEvent(QCloseEvent* event) override;

  void timerEvent(QTimerEvent* event) override;

  void changeEvent(QEvent* event) override;

 public slots:

  void openProject(const QString& projectFile);

 public:
  /** Like openProject(const QString&), and once the project is open, also selects \p selectStep (0-based). */
  void openProject(const QString& projectFile, int selectStep);

 private:
  enum MainAreaAction { UPDATE_MAIN_AREA, CLEAR_MAIN_AREA };

 private slots:

  void autoSaveProject();

  void goFirstPage();

  void goLastPage();

  void goNextPage();

  void goPrevPage();

  void goNextSelectedPage();

  void goPrevSelectedPage();

  void execGotoPageDialog();

  void goToPage(const PageId& pageId,
                ThumbnailSequence::SelectionAction selectionAction = ThumbnailSequence::RESET_SELECTION);

  void currentPageChanged(const PageInfo& pageInfo, const QRectF& thumbRect, ThumbnailSequence::SelectionFlags flags);

  void pageContextMenuRequested(const PageInfo& pageInfo, const QPoint& screenPos, bool selected);

  void pastLastPageContextMenuRequested(const QPoint& screenPos);

  /** Renames the output files to the new order of the halves and rebuilds the thumbnails. */
  void pageOrderChanged(Qt::LayoutDirection dir);

  void thumbViewFocusToggled(bool checked);

  void thumbViewScrolled();

  void filterSelectionChanged(const QItemSelection& selected);

  void pageOrderingChanged(int idx);

  void reloadRequested();

  void startBatchProcessing();

  void stopBatchProcessing(MainWindow::MainAreaAction mainArea = UPDATE_MAIN_AREA);

  void invalidateThumbnail(const PageId& pageId) override;

  void invalidateThumbnail(const PageInfo& pageInfo);

  void invalidateAllThumbnails() override;

  void showRelinkingDialog();

  void debugToggled(bool enabled);

  void fixDpiDialogRequested();

  void colorModeDetectionRequested(const std::set<PageId>& pages);

  void orientationDetectionRequested(const std::set<PageId>& pages, bool bookRule);

  void fixedDpiSubmitted();

  void sourceDpiChanged();

  void pdfExportRunningChanged(bool running);

  /** Processes the pages not output yet in the Output step and comes back to the Export step. */
  void outputMissingPages();

  // Both return true if the project was saved.
  bool saveProjectTriggered();

  bool saveProjectAsTriggered();

  void newProject();

  void newProjectCreated(ProjectCreationContext* context);

  void openProject();

  void projectOpened(ProjectOpeningContext* context);

  void closeProject();

  void openSettingsDialog();

  void openDefaultParamsDialog();

  /**
   * Offers to use the default parameters as the start values of the open project,
   * if the dialog changed them.
   */
  void defaultParamsChanged(const QString& startValuesBefore);

  void onSettingsChanged(bool needsRestart);

  void showAboutDialog();

  void handleOutOfMemorySituation();

  void reloadCurrentPage();

 private:
  /** The shortcut actions for the steps, in the order of the step list. */
  std::array<QAction*, 6> filterSwitchActions() const;

  class PageSelectionProviderImpl;

  enum SavePromptResult { SAVE, DONT_SAVE, CANCEL };

  using FilterPtr = std::shared_ptr<AbstractFilter>;

  static void removeWidgetsFromLayout(QLayout* layout);

  /** The file name of the page for a message, with the page number for a multi-page file. */
  static QString pageNameForMessages(const PageId& pageId);

  struct SavedMainAreaViewState {
    double zoom = 1.0;
    bool hasScrollNorm = false;
    double scrollNormX = 0.5;
    double scrollNormY = 0.5;
  };

  static ImageViewBase* findPrimaryImageView(QWidget* root);

  static void applySavedMainAreaViewState(ImageViewBase* view, const SavedMainAreaViewState& state);

  void saveCurrentMainAreaViewState();

  void showDebugImageTabs(QWidget* widget, DebugImages* debugImages);

  void scheduleSavedMainAreaViewStateRestore(const QPointer<ImageViewBase>& view);

  void setOptionsWidget(FilterOptionsWidget* widget, Ownership ownership) override;

  void setImageWidget(QWidget* widget,
                      Ownership ownership,
                      DebugImages* debugImages = nullptr,
                      bool overlay = false) override;

  std::shared_ptr<AbstractCommand<void>> relinkingDialogRequester() override;

  /**
   * Shows \p project in the window. \p projectFilePath is empty for a project not saved yet.
   * \p selectedPage is the page to select in an opened project; without it, the page selected
   * before is looked for in the new project.
   */
  void switchToNewProject(const ProjectSession& project,
                          const QString& projectFilePath = QString(),
                          const SelectedPage* selectedPage = nullptr);

  /**
   * Makes \p projectFile, just saved, the file of the open project and the most recent project.
   */
  void setSavedProjectFile(const QString& projectFile);

  void updateThumbViewMinWidth();

  void setupThumbView();

  void showNewOpenProjectPanel();

  SavePromptResult promptProjectSave();

  bool confirmCancelRunningExport();

  bool promptAndSaveBeforeClose();

  bool resolveDirtyProjectBeforeClose();

  void applyFilterResult(const FilterResultPtr& result);

  void finishBatchProcessing();

  std::shared_ptr<const PageOrderProvider> currentPageOrderProvider() const;

  void updateSortOptions();

  void resetThumbSequence(const std::shared_ptr<const PageOrderProvider>& pageOrderProvider,
                          ThumbnailSequence::SelectionAction selectionAction = ThumbnailSequence::RESET_SELECTION);

  void removeFilterOptionsWidget();

  void removeImageWidget();

  void updateProjectActions();

  bool isBatchProcessingInProgress() const;

  bool isProjectLoaded() const;

  bool isBelowSelectContent() const;

  bool isBelowSelectContent(int filterIdx) const;

  bool isBelowFixOrientation(int filterIdx) const;

  bool isOutputFilter() const;

  bool isOutputFilter(int filterIdx) const;

  PageView getCurrentView() const;

  void updateMainArea();

  /** Shows the Export step instead of the current filter. */
  void enterPdfStage();

  /** Starts batch processing of the given pages, or of all pages for nullptr. */
  void startBatchProcessingOf(const std::set<PageId>* pages);

  /** Removes the Export step from the main area and the options area. */
  void leavePdfStage();

  /** The pages of the project in project order, for the Export step. */
  std::vector<ExportView::Entry> pdfExportEntries() const;

  /** The page navigation shortcuts act on the hidden thumbnails in the Export step. */
  void setPageNavigationEnabled(bool enabled);

  bool checkReadyForOutput(const PageId* ignore = nullptr) const;

  void loadPageInteractive(const PageInfo& page);

  void updateWindowTitle();

  bool closeProjectInteractive(QString* closedProjectFile = nullptr);

  void closeProjectWithoutSaving();

  /**
   * Closes the project interactively (as closeProjectInteractive()) and, if that wasn't cancelled, starts a new
   * instance of the program with the same project and step, then quits this one.
   */
  void restartProgram();

  bool saveProjectWithFeedback(const QString& projectFile);

  void showInsertFileDialog(BeforeOrAfter beforeOrAfter, const ImageId& existing);

  QString insertFileDialogDir(const ImageId& existing) const;

  QStringList selectFilesToInsert(const ImageId& existing);

  bool loadInsertImageFiles(const QStringList& files, std::vector<ImageFileInfo>* newFiles);

  void showRemovePagesDialog(const std::set<PageId>& pages);

  /** Inserts all images of \p file (more than one for a multi-page TIFF). Returns the pages inserted. */
  std::vector<PageInfo> insertImageFile(const ImageFileInfo& file, BeforeOrAfter beforeOrAfter, ImageId existing);

  /** Inserts all images of \p files into the project and thumbnail list. Returns the pages inserted. */
  std::vector<PageInfo> insertImageFiles(const std::vector<ImageFileInfo>& files,
                                         BeforeOrAfter beforeOrAfter,
                                         ImageId existing);

  void setupAutoImport();

  /** The folder suggested for importing: the input folder of an empty project, else the one with the most images. */
  QString suggestedImportDirectory() const;

  /**
   * Whether scans can be added right now: no batch processing, no Export step, no other scan being imported
   * and no open question about canceling a multi-page selection.
   */
  bool canImportScansNow() const;

  void removeFromProject(const std::set<PageId>& pages);

  void invalidateThumbnailsOfImage(const ImageId& imageId);

  BackgroundTaskPtr createCompositeTask(const PageInfo& page, int lastFilterIdx, bool batch, bool debug);

  void createBatchProcessingWidget();

  void performRelinking(const std::shared_ptr<AbstractRelinker>& relinker);

  PageSelectionAccessor newPageSelectionAccessor();

  void setDockWidgetsVisible(bool state);

  void scaleThumbnails(int scaleFactor);

  void updateMaxLogicalThumbSize();

  void updateThumbnailViewMode();

  void updateThumbnailButtons();

  void updateAutoSaveTimer();

  PageSequence currentPageSequence();

  void setupIcons();

  QSizeF m_maxLogicalThumbSize;
  int m_deskewHandleDistance = 0;  // As last applied to the image views, in percent.
  ProjectSession m_session;
  // What is shown of the steps in m_session.stages; set up together with them.
  // Shared with the thumbnail factories, which may outlive a change of project.
  std::shared_ptr<FilterUiSequence> m_filterUis;
  QString m_projectFile;
  ProjectLock m_projectLock;
  ProjectLock m_pendingProjectLock;
  std::unique_ptr<ThumbnailSequence> m_thumbSequence;
  std::unique_ptr<ProcessingController> m_processing;
  std::unique_ptr<AutoImportController> m_autoImport;
  QStackedLayout* m_imageFrameLayout;
  QStackedLayout* m_optionsFrameLayout;
  QDockWidget* m_exportDockWidget = nullptr;
  QStackedLayout* m_exportPanelLayout = nullptr;
  QPointer<FilterOptionsWidget> m_optionsWidget;
  QPointer<FixDpiDialog> m_fixDpiDialog;
  std::unique_ptr<TabbedDebugImages> m_tabbedDebugImages;
  std::unique_ptr<QWidget> m_batchProcessingWidget;
  std::unique_ptr<ProcessingIndicationWidget> m_processingIndicationWidget;
  /** The Export step; created when it's first shown, kept while the project is open. */
  std::unique_ptr<ExportView> m_pdfView;
  /** Whether the Export step is shown. m_curFilter then still refers to the last filter. */
  bool m_pdfStage = false;
  /** Whether the Export step is shown again when the current batch processing has finished. */
  bool m_returnToPdfAfterBatch = false;
  /** Whether closeProjectInteractive() is showing a prompt (pauses auto-import / auto-save). */
  bool m_closingPrompt = false;
  /** Whether showInsertFileDialog() is running modal dialogs (defers auto-import until done). */
  bool m_insertingFiles = false;
  std::function<bool()> m_checkBeepWhenFinished;
  /** The step openProject(const QString&, int) is to select once the project it started opening is open. */
  int m_pendingSelectStep = -1;
  QObjectCleanupHandler m_optionsWidgetCleanup;
  QObjectCleanupHandler m_imageWidgetCleanup;
  std::unique_ptr<OutOfMemoryDialog> m_outOfMemoryDialog;
  int m_curFilter;
  SavedMainAreaViewState m_savedMainAreaViewState;
  int m_ignoreSelectionChanges;
  int m_ignorePageOrderingChanges;
  bool m_debug;
  bool m_closing;
  bool m_thumbnailsDockInitialWidthApplied = false;
  bool m_exportDockInitialWidthApplied = false;
  QTimer m_autoSaveTimer;
  StatusBarPanel* m_statusBarPanel;
  QTimer m_maxLogicalThumbSizeUpdater;
  QTimer m_sceneItemsPosUpdater;
};


#endif  // ifndef SCANTAILOR_APP_MAINWINDOW_H_
