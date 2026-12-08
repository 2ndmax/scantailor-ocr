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
#include <map>
#include <memory>
#include <set>
#include <vector>

#include "AbstractCommand.h"
#include "AutoImportPanel.h"
#include "BackgroundTask.h"
#include "BeforeOrAfter.h"
#include "ExportView.h"
#include "FilterResult.h"
#include "FilterUiInterface.h"
#include "ImageFileInfo.h"
#include "ImageId.h"
#include "NonCopyable.h"
#include "OutputFileNameGenerator.h"
#include "PageId.h"
#include "PageView.h"
#include "ProjectLock.h"
#include "ScanInsertion.h"
#include "SelectedPage.h"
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
struct ImageInfo;
class ImageViewBase;
class PageInfo;
class QStackedLayout;
class WorkerThreadPool;
class ProjectReader;
struct ProjectSession;
class DebugImages;
class ContentBoxPropagator;
class PageOrientationPropagator;
class ProjectCreationContext;
class ProjectOpeningContext;
class CompositeCacheDrivenTask;
class TabbedDebugImages;
class ProcessingTaskQueue;
class FixDpiDialog;
class OutOfMemoryDialog;
class ScanFolderWatcher;
class ScannerClient;
class ScannerPanel;
class QLineF;
class QRectF;
class QShortcut;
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

  void stopBatchProcessing(MainAreaAction mainArea = UPDATE_MAIN_AREA);

  void invalidateThumbnail(const PageId& pageId) override;

  void invalidateThumbnail(const PageInfo& pageInfo);

  void invalidateAllThumbnails() override;

  void showRelinkingDialog();

  void filterResult(const BackgroundTaskPtr& task, const FilterResultPtr& result);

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

  void autoImportToggled(bool importing);

  void changeAutoImportDirectory();

  void scanReady(const ImageFileInfo& file);

  void scanFailed(const QString& filePath, const QStringList& reasons);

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

  void refillBatchWorkerPool();

  void advanceBatchProcessing();

  void finishBatchProcessing();

  static bool compareFiles(const QString& fpath1, const QString& fpath2);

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

  /** Returns the pages inserted, in order. */
  std::vector<PageInfo> insertImage(const ImageInfo& newImage, BeforeOrAfter beforeOrAfter, ImageId existing);

  /** Inserts all images of \p file (more than one for a multi-page TIFF). Returns the pages inserted. */
  std::vector<PageInfo> insertImageFile(const ImageFileInfo& file, BeforeOrAfter beforeOrAfter, ImageId existing);

  void setupAutoImport();

  /** Shows or hides the "Automatic import" panel and brings it up to date. */
  void updateAutoImportPanel();

  /** The folder suggested for importing: the input folder of an empty project, else the one with the most images. */
  QString suggestedImportDirectory() const;

  /**
   * Starts importing new scans from \p dir. If there are images in it that are not in the
   * project, the user chooses which of them to add. Returns false if cancelled or impossible.
   */
  bool startAutoImport(const QString& dir, bool chooseExistingImages);

  void stopAutoImport();

  /** Adds a new scan where the import mode says and saves the project. */
  void importScan(const ImageFileInfo& file);

  void prepareScanInsertion(const ImageFileInfo& scan,
                            ImageFileInfo* file,
                            BeforeOrAfter* beforeOrAfter,
                            ImageId* existing,
                            std::vector<ImageId>* replacedImages);

  void removeReplacedScanImages(const std::vector<ImageId>& replacedImages, const std::vector<PageInfo>& insertedPages);

  /** The user chose another mode in the "Automatic import" panel. */
  void importModeChanged(AutoImportPanel::Mode mode);

  /** Back to adding new scans at the end. */
  void resetImportMode();

  bool isImageInProject(const QString& filePath) const;

  /**
   * \brief A file path in the form used to tell whether an image is in the project.
   *
   * Absolute and cleaned, and on Windows without case, so that "c:\scans\a.tif" and
   * "C:/Scans/a.tif" are the same image.
   */
  static QString imagePathKey(const QString& filePath);

  /** imagePathKey() of every image in the project. */
  QSet<QString> projectImagePathKeys() const;

  /**
   * The images of the selected pages, in page order, each once; a new scan replaces them.
   * \p contiguous tells whether they are next to each other.
   */
  std::vector<ImageId> imagesToReplace(bool* contiguous) const;

  /** Shows in the panel how many pages a new scan replaces, and whether it can. */
  void updateReplaceSelection();

  /** Renames a file that another program may still hold open, with a few attempts. */
  static bool renameRetrying(const QString& from, const QString& to);

  /**
   * Renames the new scan \p file to \p newName in its folder, retrying a few times in case the
   * scanning program still has it open. Returns the renamed file, or \p file if that fails.
   */
  ImageFileInfo renameScan(const ImageFileInfo& file, const QString& newName);

  /** Moves an image replaced by a new scan into the folder "replaced" next to it. */
  void moveReplacedImage(const QString& filePath);

  /** Shows a warning about importing scans that doesn't block further imports. */
  void showImportWarning(const QString& text);

  void refreshScannerList();

  void openScannerPreview();

  void startDirectScan();

  QString nextScanFilePath() const;

  void onDirectScanFinished(const QString& filePath);

  /** Imports the scans that arrived while the project couldn't be changed. */
  void importDeferredScans();

  /**
   * Whether scans can be added right now: no batch processing, no Export step, no other scan being imported
   * and no open question about canceling a multi-page selection.
   */
  bool canImportScansNow() const;

  void removeFromProject(const std::set<PageId>& pages);

  void eraseOutputFiles(const std::set<PageId>& pages);

  /** Removes the thumbnails of the images no longer in the project. */
  void eraseInputThumbnails(const std::set<PageId>& removedPages);

  void invalidateThumbnailsOfImage(const ImageId& imageId);

  BackgroundTaskPtr createCompositeTask(const PageInfo& page, int lastFilterIdx, bool batch, bool debug);

  std::shared_ptr<CompositeCacheDrivenTask> createCompositeCacheDrivenTask(int lastFilterIdx);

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
  std::shared_ptr<ProjectPages> m_pages;
  std::shared_ptr<StageSequence> m_stages;
  // What is shown of the steps in m_stages; set up together with them.
  // Shared with the thumbnail factories, which may outlive a change of project.
  std::shared_ptr<FilterUiSequence> m_filterUis;
  QString m_projectFile;
  ProjectLock m_projectLock;
  ProjectLock m_pendingProjectLock;
  // The input directory of a project without images, written into the project file.
  QString m_emptyProjectInputDir;
  OutputFileNameGenerator m_outFileNameGen;
  std::shared_ptr<ThumbnailPixmapCache> m_thumbnailCache;
  std::unique_ptr<ThumbnailSequence> m_thumbSequence;
  std::unique_ptr<WorkerThreadPool> m_workerThreadPool;
  std::unique_ptr<ProcessingTaskQueue> m_batchQueue;
  std::unique_ptr<ProcessingTaskQueue> m_interactiveQueue;
  // Interactive tasks until their result arrives, with the image they process.
  std::map<BackgroundTaskPtr, ImageId> m_interactiveTasks;
  QStackedLayout* m_imageFrameLayout;
  QStackedLayout* m_optionsFrameLayout;
  QDockWidget* m_exportDockWidget = nullptr;
  QStackedLayout* m_exportPanelLayout = nullptr;
  QPointer<FilterOptionsWidget> m_optionsWidget;
  QPointer<FixDpiDialog> m_fixDpiDialog;
  std::unique_ptr<TabbedDebugImages> m_tabbedDebugImages;
  std::unique_ptr<ContentBoxPropagator> m_contentBoxPropagator;
  std::unique_ptr<PageOrientationPropagator> m_pageOrientationPropagator;
  std::unique_ptr<QWidget> m_batchProcessingWidget;
  std::unique_ptr<ProcessingIndicationWidget> m_processingIndicationWidget;
  /** The Export step; created when it's first shown, kept while the project is open. */
  std::unique_ptr<ExportView> m_pdfView;
  /** Whether the Export step is shown. m_curFilter then still refers to the last filter. */
  bool m_pdfStage = false;
  /** Whether the Export step is shown again when the current batch processing has finished. */
  bool m_returnToPdfAfterBatch = false;
  /** The "Automatic import" panel above the options of the first step; owned by the options area. */
  AutoImportPanel* m_autoImportPanel = nullptr;
  ScannerPanel* m_scannerPanel = nullptr;
  std::unique_ptr<ScannerClient> m_scannerClient;
  QShortcut* m_scanShortcut = nullptr;
  bool m_directScanInProgress = false;
  std::unique_ptr<ScanFolderWatcher> m_scanWatcher;
  /** The folder shown in the panel, watched while importing is on. */
  QString m_importDir;
  /** Scans that arrived while they couldn't be imported (see canImportScansNow()), in their order. */
  std::vector<ImageFileInfo> m_deferredScans;
  /** Whether importScan() is running; its questions run a nested event loop in which more scans may arrive. */
  bool m_importingScan = false;
  /** Whether closeProjectInteractive() is showing a prompt (pauses auto-import / auto-save). */
  bool m_closingPrompt = false;
  /** Whether showInsertFileDialog() is running modal dialogs (defers auto-import until done). */
  bool m_insertingFiles = false;
  AutoImportPanel::Mode m_importMode = AutoImportPanel::APPEND;
  ScanInsertionAnchor m_insertAnchor;
  /** While non-zero, page selections don't move the anchor, e.g. while removing pages. */
  int m_ignoreAnchorSelection = 0;
  std::function<bool()> m_checkBeepWhenFinished;
  SelectedPage m_selectedPage;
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
