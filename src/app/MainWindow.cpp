// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "MainWindow.h"

#include <ApplicationSettings.h>
#include <core/gui/IconProvider.h>

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileSystemModel>
#include <QGraphicsItem>
#include <QHelpEvent>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QResource>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QStackedLayout>
#include <QThread>
#include <QTimer>
#include <QToolTip>
#include <QtWidgets/QInputDialog>
#include <map>
#include <memory>

#include "AbstractRelinker.h"
#include "Application.h"
#include "AutoImportPanel.h"
#include "AutoImportUtils.h"
#include "AutoRemovingFile.h"
#include "BasicImageView.h"
#include "CompositeCacheDrivenTask.h"
#include "ContentBoxPropagator.h"
#include "CoreUtils.h"
#include "DebugImageView.h"
#include "DebugImages.h"
#include "DefaultParamsDialog.h"
#include "DefaultParamsProvider.h"
#include "ErrorWidget.h"
#include "FilterOptionsWidget.h"
#include "FilterUiSequence.h"
#include "FixDpiDialog.h"
#include "ImageInfo.h"
#include "ImageLoadErrorNotifier.h"
#include "ImageLoadErrors.h"
#include "ImageMetadataLoader.h"
#include "ImageViewBase.h"
#include "LoadFilesStatusDialog.h"
#include "NewOpenProjectPanel.h"
#include "NullTaskStatus.h"
#include "OutOfMemoryDialog.h"
#include "OutOfMemoryHandler.h"
#include "PageOrientationPropagator.h"
#include "PageSelectionAccessor.h"
#include "PageSequence.h"
#include "PartlyAddedFilesMessage.h"
#include "ProcessingIndicationWidget.h"
#include "ProcessingTaskQueue.h"
#include "ProjectCreationContext.h"
#include "ProjectFileDialogs.h"
#include "ProjectFiles.h"
#include "ProjectFilesDialog.h"
#include "ProjectOpeningContext.h"
#include "ProjectPages.h"
#include "ProjectReader.h"
#include "ProjectSession.h"
#include "ProjectWriter.h"
#include "RecentProjects.h"
#include "RelinkingDialog.h"
#include "ScanFolderWatcher.h"
#include "ScannerPanel.h"
#include "ScannerPreviewDialog.h"
#include "ScopedIncDec.h"
#include "SettingsDialog.h"
#include "SkinnedButton.h"
#include "SmartFilenameOrdering.h"
#include "StageSequence.h"
#include "TabbedDebugImages.h"
#include "ThumbnailFactory.h"
#include "WidgetUtils.h"
#include "WorkerThreadPool.h"
#include "config.h"
#include "filters/fix_orientation/OrientationDetection.h"
#include "filters/output/ColorModeDetection.h"
#include "filters/output/Filter.h"
#include "filters/output/Utils.h"
#include "filters/output/ui/TabbedImageView.h"
#include "scanner/ScannerClient.h"
#include "ui_AboutDialog.h"
#include "ui_BatchProcessingLowerPanel.h"
#include "ui_RemovePagesDialog.h"
#include "version.h"

using namespace core;

namespace {

// Filters out files already in project (issue #88: use normalized paths so
// dialog and project paths compare correctly when project already has images).
class InsertFileProxyModel : public QSortFilterProxyModel {
 public:
  explicit InsertFileProxyModel(QSet<QString> inProjectPaths) : m_inProjectPaths(std::move(inProjectPaths)) {
    setDynamicSortFilter(true);
  }

 protected:
  bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override {
    const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    const QVariant data(idx.data(QFileSystemModel::FilePathRole));
    if (data.isNull()) {
      return true;
    }
    return !m_inProjectPaths.contains(auto_import_utils::imagePathKey(data.toString()));
  }

  bool lessThan(const QModelIndex& left, const QModelIndex& right) const override { return left.row() < right.row(); }

 private:
  QSet<QString> m_inProjectPaths;
};

void playBatchFinishedSound() {
#if defined(Q_OS_UNIX)
  QString extPlayCmd("play /usr/share/sounds/freedesktop/stereo/bell.oga");
#else
  QString extPlayCmd;
#endif
  // The command runs with the user's own rights, and only the user sets it, in the registry or the
  // settings file (there is no field for it); whoever can change that can start programs anyway.
  QSettings settings;
  const QString cmd = settings.value("main_window/external_alarm_cmd", extPlayCmd).toString();
  if (cmd.isEmpty()) {
    QApplication::beep();
    return;
  }
  // Note: started detached rather than through std::system(), which
  // would block the GUI thread until the sound has finished playing
  // and would pass the command through a shell.
  // A command that doesn't start, e.g. "play" without SoX installed, would leave it silent.
  const QStringList cmdParts = QProcess::splitCommand(cmd);
  if (cmdParts.isEmpty() || !QProcess::startDetached(cmdParts.first(), cmdParts.mid(1))) {
    QApplication::beep();
  }
}

}  // namespace

class MainWindow::PageSelectionProviderImpl : public PageSelectionProvider {
 public:
  explicit PageSelectionProviderImpl(MainWindow* wnd) : m_wnd(wnd) {}

  PageSequence allPages() const override { return m_wnd ? m_wnd->allPages() : PageSequence(); }

  std::set<PageId> selectedPages() const override { return m_wnd ? m_wnd->selectedPages() : std::set<PageId>(); }

 private:
  QPointer<MainWindow> m_wnd;
};


MainWindow::MainWindow()
    : m_pages(std::make_shared<ProjectPages>()),
      m_stages(std::make_shared<StageSequence>(m_pages)),
      m_filterUis(std::make_shared<FilterUiSequence>(m_stages, newPageSelectionAccessor())),
      m_workerThreadPool(std::make_unique<WorkerThreadPool>()),
      m_interactiveQueue(std::make_unique<ProcessingTaskQueue>()),
      m_outOfMemoryDialog(std::make_unique<OutOfMemoryDialog>()),
      m_curFilter(0),
      m_savedMainAreaViewState(),
      m_ignoreSelectionChanges(0),
      m_ignorePageOrderingChanges(0),
      m_debug(false),
      m_closing(false) {
  ApplicationSettings& settings = ApplicationSettings::getInstance();

  m_maxLogicalThumbSize = settings.getMaxLogicalThumbnailSize();
  m_deskewHandleDistance = settings.getDeskewHandleDistance();
  const ThumbnailSequence::ViewMode viewMode = settings.isSingleColumnThumbnailDisplayEnabled()
                                                   ? ThumbnailSequence::SINGLE_COLUMN
                                                   : ThumbnailSequence::MULTI_COLUMN;
  m_thumbSequence = std::make_unique<ThumbnailSequence>(m_maxLogicalThumbSize, viewMode);

  m_autoSaveTimer.setSingleShot(true);
  connect(&m_autoSaveTimer, &QTimer::timeout, this, &MainWindow::autoSaveProject);

  setupUi(this);
  {
    m_exportDockWidget = new QDockWidget(tr("Export", "dock title"), this);
    m_exportDockWidget->setObjectName(QStringLiteral("exportDockWidget"));
    m_exportDockWidget->setMinimumWidth(260);
    m_exportDockWidget->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
    m_exportDockWidget->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* exportDockContents = new QWidget(m_exportDockWidget);
    auto* exportDockLayout = new QVBoxLayout(exportDockContents);
    exportDockLayout->setContentsMargins(0, 0, 0, 0);
    exportDockLayout->setSpacing(0);

    auto* exportScrollArea = new QScrollArea(exportDockContents);
    exportScrollArea->setFrameShape(QFrame::NoFrame);
    exportScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    exportScrollArea->setWidgetResizable(true);

    auto* exportPanelHost = new QWidget;
    m_exportPanelLayout = new QStackedLayout(exportPanelHost);
    exportScrollArea->setWidget(exportPanelHost);
    exportDockLayout->addWidget(exportScrollArea);
    m_exportDockWidget->setWidget(exportDockContents);

    addDockWidget(Qt::RightDockWidgetArea, m_exportDockWidget);
    m_exportDockWidget->setVisible(false);

    const QFont normalFont = font();
    QFont boldDockFont = normalFont;
    boldDockFont.setBold(true);
    for (QDockWidget* dock : {filterDockWidget, thumbnailsDockWidget, m_exportDockWidget}) {
      dock->setFont(boldDockFont);
      if (QWidget* content = dock->widget()) {
        content->setFont(normalFont);
      }
    }
  }
  setupIcons();

  // Owned by this window.
  new ImageLoadErrorNotifier(this);

  sortOptions->setVisible(false);

  createBatchProcessingWidget();
  m_processingIndicationWidget = std::make_unique<ProcessingIndicationWidget>();

  filterList->setStages(m_stages);
  filterList->selectRow(0);

  setupThumbView();  // Expects m_thumbSequence to be initialized.
  m_tabbedDebugImages = std::make_unique<TabbedDebugImages>();

  m_debug = actionDebug->isChecked();

  m_imageFrameLayout = new QStackedLayout(imageViewFrame);
  m_imageFrameLayout->setStackingMode(QStackedLayout::StackAll);

  m_optionsFrameLayout = new QStackedLayout(filterOptions);
  setupAutoImport();

  m_statusBarPanel = new StatusBarPanel;
  QMainWindow::statusBar()->addPermanentWidget(m_statusBarPanel);
  connect(m_thumbSequence.get(), &ThumbnailSequence::newSelectionLeader, this, [this](const PageInfo& pageInfo) {
    PageSequence pageSequence = m_thumbSequence->toPageSequence();
    if (pageSequence.numPages() > 0) {
      m_statusBarPanel->updatePage(pageSequence.pageNo(pageInfo.id()) + 1, pageSequence.numPages(), pageInfo.id());
    } else {
      m_statusBarPanel->clear();
    }
  });

  updateThumbnailButtons();

  addAction(actionFirstPage);
  addAction(actionLastPage);
  addAction(actionNextPage);
  addAction(actionPrevPage);
  addAction(actionPrevPageQ);
  addAction(actionNextPageW);
  addAction(actionNextSelectedPage);
  addAction(actionPrevSelectedPage);
  addAction(actionNextSelectedPageW);
  addAction(actionPrevSelectedPageQ);
  addAction(actionGotoPage);
  addAction(actionMagnifyThumbnails);
  addAction(actionDiminishThumbnails);
  addAction(actionReloadPage);

  for (QAction* action : filterSwitchActions()) {
    addAction(action);
  }
  // Should be enough to save a project.
  OutOfMemoryHandler::instance().allocateEmergencyMemory(3 * 1024 * 1024);

  connect(actionFirstPage, &QAction::triggered, this, &MainWindow::goFirstPage);
  connect(actionLastPage, &QAction::triggered, this, &MainWindow::goLastPage);
  connect(actionPrevPage, &QAction::triggered, this, &MainWindow::goPrevPage);
  connect(actionNextPage, &QAction::triggered, this, &MainWindow::goNextPage);
  connect(actionPrevPageQ, &QAction::triggered, this, &MainWindow::goPrevPage);
  connect(actionNextPageW, &QAction::triggered, this, &MainWindow::goNextPage);
  connect(actionPrevSelectedPage, &QAction::triggered, this, &MainWindow::goPrevSelectedPage);
  connect(actionNextSelectedPage, &QAction::triggered, this, &MainWindow::goNextSelectedPage);
  connect(actionPrevSelectedPageQ, &QAction::triggered, this, &MainWindow::goPrevSelectedPage);
  connect(actionNextSelectedPageW, &QAction::triggered, this, &MainWindow::goNextSelectedPage);
  connect(actionGotoPage, &QAction::triggered, this, &MainWindow::execGotoPageDialog);
  connect(actionAbout, &QAction::triggered, this, &MainWindow::showAboutDialog);
  connect(&OutOfMemoryHandler::instance(), &OutOfMemoryHandler::outOfMemory, this,
          &MainWindow::handleOutOfMemorySituation);
  connect(prevPageBtn, &QToolButton::clicked, this, [this]() {
    if (filterSelectedBtn->isChecked()) {
      goPrevSelectedPage();
    } else {
      goPrevPage();
    }
  });
  connect(nextPageBtn, &QToolButton::clicked, this, [this]() {
    if (filterSelectedBtn->isChecked()) {
      goNextSelectedPage();
    } else {
      goNextPage();
    }
  });
  connect(gotoPageBtn, &QAbstractButton::clicked, this, &MainWindow::execGotoPageDialog);

  auto magnifyThumbnails = [this]() { scaleThumbnails(1); };
  auto diminishThumbnails = [this]() { scaleThumbnails(-1); };
  connect(magnifyThumbnailsBtn, &QPushButton::clicked, magnifyThumbnails);
  connect(diminishThumbnailsBtn, &QPushButton::clicked, diminishThumbnails);
  connect(actionMagnifyThumbnails, &QAction::triggered, magnifyThumbnails);
  connect(actionDiminishThumbnails, &QAction::triggered, diminishThumbnails);
  connect(actionReloadPage, &QAction::triggered, this, &MainWindow::reloadCurrentPage);

  const std::array<QAction*, 6> switchActions = filterSwitchActions();
  for (int idx = 0; idx < int(switchActions.size()); ++idx) {
    connect(switchActions[idx], &QAction::triggered, this, [this, idx]() { filterList->selectRow(idx); });
  }

  connect(filterList->selectionModel(), &QItemSelectionModel::selectionChanged, this,
          &MainWindow::filterSelectionChanged);
  connect(filterList, &StageListView::launchBatchProcessing, this, &MainWindow::startBatchProcessing);

  connect(m_workerThreadPool.get(), &WorkerThreadPool::taskResult, this, &MainWindow::filterResult);

  connect(m_thumbSequence.get(), &ThumbnailSequence::newSelectionLeader, this, &MainWindow::currentPageChanged);
  connect(m_thumbSequence.get(), &ThumbnailSequence::pageContextMenuRequested, this,
          &MainWindow::pageContextMenuRequested);
  connect(m_thumbSequence.get(), &ThumbnailSequence::pastLastPageContextMenuRequested, this,
          &MainWindow::pastLastPageContextMenuRequested);
  // Scans that arrived while the question was open; later, as the answer may still be handled.
  connect(m_thumbSequence.get(), &ThumbnailSequence::selectionQuestionClosed, this,
          [this]() { QTimer::singleShot(0, this, [this]() { importDeferredScans(); }); });
  connect(selectionModeBtn, &QAbstractButton::clicked, m_thumbSequence.get(),
          &ThumbnailSequence::setSelectionModeEnabled);

  connect(thumbView->verticalScrollBar(), &QAbstractSlider::sliderMoved, this, &MainWindow::thumbViewScrolled);
  connect(thumbView->verticalScrollBar(), &QAbstractSlider::valueChanged, this, &MainWindow::thumbViewScrolled);
  connect(focusButton, &QAbstractButton::clicked, this, &MainWindow::thumbViewFocusToggled);
  connect(sortOptions, &QComboBox::currentIndexChanged, this, &MainWindow::pageOrderingChanged);
  connect(thumbColumnViewBtn, &QToolButton::clicked, this, [this, &settings](bool checked) {
    settings.setSingleColumnThumbnailDisplayEnabled(checked);
    updateThumbnailViewMode();
    m_thumbSequence->updateSceneItemsPos();
  });
  connect(sortingOrderBtn, &QToolButton::clicked, this,
          [this](bool) { pageOrderingChanged(m_stages->filterAt(m_curFilter)->selectedPageOrder()); });
  connect(pauseSortingBtn, &QToolButton::toggled, this, [this](bool) {
    if (!isProjectLoaded()) {
      return;
    }
    resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);
  });
  connect(deviationHighlightingBtn, &QToolButton::clicked, this, [this, &settings](bool checked) {
    settings.setHighlightDeviationEnabled(checked);
    m_thumbSequence->invalidateAllThumbnails();
  });

  connect(actionFixDpi, &QAction::triggered, this, &MainWindow::fixDpiDialogRequested);
  connect(actionRelinking, &QAction::triggered, this, &MainWindow::showRelinkingDialog);
#ifdef ENABLE_DEBUG_FEATURES
  connect(actionDebug, &QAction::toggled, this, &MainWindow::debugToggled);
#else
  actionDebug->setVisible(false);
#endif

  connect(actionSettings, &QAction::triggered, this, &MainWindow::openSettingsDialog);
  connect(actionDefaults, &QAction::triggered, this, &MainWindow::openDefaultParamsDialog);

  connect(actionNewProject, &QAction::triggered, this, &MainWindow::newProject);
  connect(actionOpenProject, &QAction::triggered, this, qOverload<>(&MainWindow::openProject));
  connect(actionSaveProject, &QAction::triggered, this, &MainWindow::saveProjectTriggered);
  connect(actionSaveProjectAs, &QAction::triggered, this, &MainWindow::saveProjectAsTriggered);
  connect(actionCloseProject, &QAction::triggered, this, &MainWindow::closeProject);
  connect(actionQuit, &QAction::triggered, this, &MainWindow::close);

  updateProjectActions();
  updateWindowTitle();
  updateMainArea();

  QSettings qSettings;
  if (qSettings.value("mainWindow/maximized") == false) {
    const QVariant geom(qSettings.value("mainWindow/nonMaximizedGeometry"));
    if (!restoreGeometry(geom.toByteArray())) {
      resize(1014, 689);  // A sensible value.
    }
  }

  m_maxLogicalThumbSizeUpdater.setSingleShot(true);
  connect(&m_maxLogicalThumbSizeUpdater, &QTimer::timeout, this, &MainWindow::updateMaxLogicalThumbSize);

  m_sceneItemsPosUpdater.setSingleShot(true);
  connect(&m_sceneItemsPosUpdater, &QTimer::timeout, m_thumbSequence.get(), &ThumbnailSequence::updateSceneItemsPos);
}

MainWindow::~MainWindow() {
  for (ProjectOpeningContext* ctx : findChildren<ProjectOpeningContext*>()) {
    ctx->disconnect(this);
  }
  // Waits for an image still being loaded.
  m_scanWatcher.reset();
  if (m_scannerClient) {
    m_scannerClient->shutdown();
    m_scannerClient.reset();
  }
  m_interactiveQueue->cancelAndClear();
  if (m_batchQueue) {
    m_batchQueue->cancelAndClear();
  }
  m_workerThreadPool->shutdown();

  removeWidgetsFromLayout(m_imageFrameLayout);
  removeWidgetsFromLayout(m_optionsFrameLayout);
  removeWidgetsFromLayout(m_exportPanelLayout);
  m_tabbedDebugImages->clear();
}

PageSequence MainWindow::allPages() const {
  return m_thumbSequence->toPageSequence();
}

std::set<PageId> MainWindow::selectedPages() const {
  return m_thumbSequence->selectedItems();
}

void MainWindow::switchToNewProject(const ProjectSession& project,
                                    const QString& projectFilePath,
                                    const SelectedPage* selectedPage) {
  stopBatchProcessing(CLEAR_MAIN_AREA);
  m_interactiveQueue->cancelAndClear();
  // The PDF page selection belongs to the project.
  leavePdfStage();
  m_pdfView.reset();

  // Importing new scans is always off in a project just opened.
  if (m_scanWatcher) {
    m_scanWatcher->stop();
  }
  m_deferredScans.clear();
  resetImportMode();

  m_emptyProjectInputDir = project.emptyProjectInputDir;
  m_pages = project.pages;
  m_projectFile = projectFilePath;
  if (m_projectFile.isEmpty()) {
    m_projectLock.release();
  } else if (m_pendingProjectLock.holdsLockFor(m_projectFile)) {
    m_projectLock.release();
    m_projectLock = std::move(m_pendingProjectLock);
  } else if (!m_projectLock.holdsLockFor(m_projectFile)) {
    ProjectLock::LockInfo holder;
    if (!m_projectLock.acquire(m_projectFile, &holder)) {
      QMessageBox::warning(this, tr("Project Locked"), ProjectLock::formatLockedMessage(m_projectFile, holder));
    }
  }
  // Changes to the page list (inserting, removing, splitting pages) should
  // trigger the auto-save just like switching pages does. The signal may
  // come from a worker thread, the connection is queued then.
  connect(m_pages.get(), &ProjectPages::modified, this, &MainWindow::updateAutoSaveTimer);
  connect(m_pages.get(), &ProjectPages::layoutDirectionChanged, this, &MainWindow::pageOrderChanged);

  if (selectedPage) {
    m_selectedPage = *selectedPage;
  }
  m_outFileNameGen = project.outFileNameGen;
  m_stages = project.stages;
  m_filterUis = std::make_shared<FilterUiSequence>(m_stages, newPageSelectionAccessor());
  m_thumbnailCache = project.thumbnailCache;

  // Connect the filter list model to the view and select
  // the first item.
  {
    ScopedIncDec<int> guard(m_ignoreSelectionChanges);
    filterList->setStages(m_stages);
    filterList->selectRow(0);
    m_curFilter = 0;
    // Setting a data model also implicitly sets a new
    // selection model, so we have to reconnect to it.
    connect(filterList->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &MainWindow::filterSelectionChanged);
  }

  updateSortOptions();

  m_contentBoxPropagator = std::make_unique<ContentBoxPropagator>(
      m_stages->pageLayoutFilter(), createCompositeCacheDrivenTask(m_stages->selectContentFilterIdx()));

  m_pageOrientationPropagator = std::make_unique<PageOrientationPropagator>(
      m_stages->pageSplitFilter(), createCompositeCacheDrivenTask(m_stages->fixOrientationFilterIdx()));

  resetThumbSequence(currentPageOrderProvider());

  m_importDir = suggestedImportDirectory();

  removeFilterOptionsWidget();
  updateProjectActions();
  updateWindowTitle();
  updateMainArea();

  // Offer relinking right away, like fixing the DPI when adding images without it.
  if (project_files::needsRelinking(*m_pages, m_outFileNameGen.outDir())) {
    showRelinkingDialog();
  }
}  // MainWindow::switchToNewProject

void MainWindow::showNewOpenProjectPanel() {
  auto outerWidget = std::make_unique<QWidget>();
  auto* layout = new QGridLayout(outerWidget.get());
  outerWidget->setLayout(layout);

  auto* nop = new NewOpenProjectPanel(outerWidget.get());
  // We use asynchronous connections because otherwise we
  // would be deleting a widget from its event handler, which
  // Qt doesn't like.
  connect(nop, &NewOpenProjectPanel::newProject, this, &MainWindow::newProject, Qt::QueuedConnection);
  connect(nop, &NewOpenProjectPanel::openProject, this, qOverload<>(&MainWindow::openProject), Qt::QueuedConnection);
  connect(nop, &NewOpenProjectPanel::openRecentProject, this, qOverload<const QString&>(&MainWindow::openProject),
          Qt::QueuedConnection);

  layout->addWidget(nop, 1, 1);
  layout->setColumnStretch(0, 1);
  layout->setColumnStretch(2, 1);
  layout->setRowStretch(0, 1);
  layout->setRowStretch(2, 1);
  setImageWidget(outerWidget.release(), TRANSFER_OWNERSHIP);

  filterList->setBatchProcessingPossible(false);
}  // MainWindow::showNewOpenProjectPanel

void MainWindow::createBatchProcessingWidget() {
  m_batchProcessingWidget = std::make_unique<QWidget>();
  auto* layout = new QGridLayout(m_batchProcessingWidget.get());
  m_batchProcessingWidget->setLayout(layout);

  const auto& iconProvider = IconProvider::getInstance();
  auto* stopBtn = new SkinnedButton(iconProvider.getIcon("stop"), iconProvider.getIcon("stop-hovered"),
                                    iconProvider.getIcon("stop-pressed"), m_batchProcessingWidget.get());
  stopBtn->setIconSize({128, 128});
  stopBtn->setStatusTip(tr("Stop batch processing"));

  class LowerPanel : public QWidget {
   public:
    explicit LowerPanel(QWidget* parent = 0) : QWidget(parent) { ui.setupUi(this); }

    Ui::BatchProcessingLowerPanel ui;
  };


  auto* lowerPanel = new LowerPanel(m_batchProcessingWidget.get());
  m_checkBeepWhenFinished = [lowerPanel]() { return lowerPanel->ui.beepWhenFinished->isChecked(); };

  int row = 0;  // Row 0 is reserved.
  layout->addWidget(stopBtn, ++row, 1, Qt::AlignCenter);
  layout->addWidget(lowerPanel, ++row, 0, 1, 3, Qt::AlignHCenter | Qt::AlignTop);
  layout->setColumnStretch(0, 1);
  layout->setColumnStretch(2, 1);
  layout->setRowStretch(0, 1);
  layout->setRowStretch(row, 1);

  connect(stopBtn, &SkinnedButton::clicked, this, [this] { stopBatchProcessing(); });
}  // MainWindow::createBatchProcessingWidget

void MainWindow::updateThumbViewMinWidth() {
  const int sb = thumbView->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
  int innerWidth = thumbView->maximumViewportSize().width() - sb;
  if (thumbView->style()->styleHint(QStyle::SH_ScrollView_FrameOnlyAroundContents, nullptr, thumbView)) {
    innerWidth -= thumbView->frameWidth() * 2;
  }
  const int deltaX = thumbView->size().width() - innerWidth;
  thumbView->setMinimumWidth((int) std::ceil(m_maxLogicalThumbSize.width() + deltaX));
}

void MainWindow::setupThumbView() {
  updateThumbViewMinWidth();
  m_thumbSequence->attachView(thumbView);
  thumbView->installEventFilter(this);
  thumbView->viewport()->installEventFilter(this);
}

bool MainWindow::eventFilter(QObject* obj, QEvent* ev) {
  if ((obj == thumbView->viewport()) && (ev->type() == QEvent::ToolTip)) {
    // Bound to the item, so that the same text over another thumbnail shows there, too.
    const auto* helpEvent = static_cast<QHelpEvent*>(ev);
    const QGraphicsItem* item = thumbView->itemAt(helpEvent->pos());
    const QString tip = item ? item->toolTip() : QString();
    if (!item || tip.isEmpty()) {
      QToolTip::hideText();
    } else {
      const QRect rect = item->deviceTransform(thumbView->viewportTransform()).mapRect(item->boundingRect()).toRect();
      QToolTip::showText(helpEvent->globalPos(), tip, thumbView->viewport(), rect);
    }
    return true;
  }


  if ((obj == thumbView) && (ev->type() == QEvent::Resize)) {
    if (!m_sceneItemsPosUpdater.isActive()) {
      m_sceneItemsPosUpdater.start(150);
    }
  }

  if ((obj == thumbView || obj == thumbView->verticalScrollBar()) && (ev->type() == QEvent::Wheel)) {
    auto* wheelEvent = static_cast<QWheelEvent*>(ev);
    if (wheelEvent->modifiers() == Qt::AltModifier) {
      const QPoint& angleDelta = wheelEvent->angleDelta();
      const int wheelDist = angleDelta.x() + angleDelta.y();
      if (std::abs(wheelDist) >= 30) {
        scaleThumbnails(wheelDist >= 0 ? 1 : -1);
      }
      wheelEvent->accept();
      return true;
    }
  }
  return false;
}

void MainWindow::closeEvent(QCloseEvent* const event) {
  if (m_closing) {
    event->accept();
  } else {
    event->ignore();
    startTimer(0);
  }
}

void MainWindow::timerEvent(QTimerEvent* const event) {
  // We only use the timer event for delayed closing of the window.
  killTimer(event->timerId());

  if (closeProjectInteractive()) {
    m_closing = true;
    QSettings settings;
    settings.setValue("mainWindow/maximized", isMaximized());
    if (!isMaximized()) {
      settings.setValue("mainWindow/nonMaximizedGeometry", saveGeometry());
    }
    close();
  }
}

MainWindow::SavePromptResult MainWindow::promptProjectSave() {
  QMessageBox msgBox(QMessageBox::Question, tr("Save Project"), tr("Save the project?"),
                     QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, this);
  msgBox.setDefaultButton(QMessageBox::Yes);

  switch (msgBox.exec()) {
    case QMessageBox::Yes:
      return SAVE;
    case QMessageBox::No:
      return DONT_SAVE;
    default:
      return CANCEL;
  }
}

bool MainWindow::compareFiles(const QString& fpath1, const QString& fpath2) {
  QFile file1(fpath1);
  QFile file2(fpath2);

  if (!file1.open(QIODevice::ReadOnly)) {
    return false;
  }
  if (!file2.open(QIODevice::ReadOnly)) {
    return false;
  }

  if (!file1.isSequential() && !file2.isSequential()) {
    if (file1.size() != file2.size()) {
      return false;
    }
  }

  const int chunkSize = 4096;
  while (true) {
    const QByteArray chunk1(file1.read(chunkSize));
    const QByteArray chunk2(file2.read(chunkSize));
    if (chunk1 != chunk2) {
      return false;
    } else if (chunk1.isEmpty()) {
      return true;
    }
  }
}

std::shared_ptr<const PageOrderProvider> MainWindow::currentPageOrderProvider() const {
  if (pauseSortingBtn->isChecked()) {
    return nullptr;
  }

  const int idx = sortOptions->currentIndex();
  if (idx < 0) {
    return nullptr;
  }

  const std::shared_ptr<AbstractFilter> filter(m_stages->filterAt(m_curFilter));
  std::shared_ptr<const PageOrderProvider> currentOrderProvider = filter->pageOrderOptions()[idx].provider();
  return (currentOrderProvider && sortingOrderBtn->isChecked()) ? currentOrderProvider->reversed()
                                                                : currentOrderProvider;
}

void MainWindow::updateSortOptions() {
  const ScopedIncDec<int> guard(m_ignorePageOrderingChanges);

  const std::shared_ptr<AbstractFilter> filter(m_stages->filterAt(m_curFilter));

  sortOptions->clear();

  for (const PageOrderOption& opt : filter->pageOrderOptions()) {
    sortOptions->addItem(opt.name());
    if (!opt.toolTip().isEmpty()) {
      sortOptions->setItemData(sortOptions->count() - 1, opt.toolTip(), Qt::ToolTipRole);
    }
  }

  sortOptions->setVisible(sortOptions->count() > 0);

  pauseSortingBtn->setEnabled(sortOptions->count() > 0);
  if (sortOptions->count() == 0) {
    pauseSortingBtn->setChecked(false);
  }

  if (sortOptions->count() > 0) {
    sortOptions->setCurrentIndex(filter->selectedPageOrder());
  }
}

void MainWindow::resetThumbSequence(const std::shared_ptr<const PageOrderProvider>& pageOrderProvider,
                                    const ThumbnailSequence::SelectionAction selectionAction) {
  if (m_thumbnailCache) {
    const std::shared_ptr<CompositeCacheDrivenTask> task(createCompositeCacheDrivenTask(m_curFilter));

    m_thumbSequence->setThumbnailFactory(
        std::make_shared<ThumbnailFactory>(m_thumbnailCache, m_maxLogicalThumbSize, task, m_filterUis));
  }

  m_thumbSequence->reset(currentPageSequence(), selectionAction, pageOrderProvider);

  if (!m_thumbnailCache) {
    // Empty project.
    assert(m_pages->numImages() == 0);
    m_thumbSequence->setThumbnailFactory(nullptr);
  }

  if (selectionAction != ThumbnailSequence::KEEP_SELECTION) {
    const PageId page(m_selectedPage.get(getCurrentView()));
    if (!m_thumbSequence->setSelection(page)
        && !m_thumbSequence->setSelection(PageId(page.imageId(), PageId::LEFT_PAGE))
        && !m_thumbSequence->setSelection(PageId(page.imageId(), PageId::RIGHT_PAGE))
        && !m_thumbSequence->setSelection(PageId(page.imageId(), PageId::SINGLE_PAGE))) {
      // Last resort.
      m_thumbSequence->setSelection(m_thumbSequence->firstPage().id());
    }
  }
}

void MainWindow::setOptionsWidget(FilterOptionsWidget* widget, const Ownership ownership) {
  if (isBatchProcessingInProgress() || m_pdfStage) {
    if (ownership == TRANSFER_OWNERSHIP) {
      delete widget;
    }
    return;
  }

  if (m_optionsWidget != widget) {
    removeWidgetsFromLayout(m_optionsFrameLayout);
  }
  // Delete the old widget we were owning, if any.
  m_optionsWidgetCleanup.clear();

  if (ownership == TRANSFER_OWNERSHIP) {
    m_optionsWidgetCleanup.add(widget);
  }

  if (m_optionsWidget == widget) {
    return;
  }

  if (m_optionsWidget) {
    // All the connections made below, including the lambda.
    disconnect(m_optionsWidget, nullptr, this, nullptr);
  }

  widget->show();
  m_optionsFrameLayout->addWidget(widget);
  m_optionsWidget = widget;

  // We use an asynchronous connection here, because the slot
  // will probably delete the options panel, which could be
  // responsible for the emission of this signal. Qt doesn't
  // like when we delete an object while it's emitting a signal.
  connect(widget, &FilterOptionsWidget::reloadRequested, this, &MainWindow::reloadRequested, Qt::QueuedConnection);
  connect(widget, qOverload<const PageId&>(&FilterOptionsWidget::invalidateThumbnail), this,
          qOverload<const PageId&>(&MainWindow::invalidateThumbnail));
  connect(widget, qOverload<const PageInfo&>(&FilterOptionsWidget::invalidateThumbnail), this,
          qOverload<const PageInfo&>(&MainWindow::invalidateThumbnail));
  connect(widget, &FilterOptionsWidget::invalidateAllThumbnails, this, &MainWindow::invalidateAllThumbnails);
  connect(widget, &FilterOptionsWidget::fixDpiRequested, this, &MainWindow::fixDpiDialogRequested);
  connect(widget, &FilterOptionsWidget::colorModeDetectionRequested, this, &MainWindow::colorModeDetectionRequested);
  connect(widget, &FilterOptionsWidget::orientationDetectionRequested, this,
          &MainWindow::orientationDetectionRequested);
  // Asynchronous for the same reason as reloadRequested().
  connect(widget, &FilterOptionsWidget::sourceDpiChanged, this, &MainWindow::sourceDpiChanged, Qt::QueuedConnection);
}  // MainWindow::setOptionsWidget

ImageViewBase* MainWindow::findPrimaryImageView(QWidget* root) {
  if (!root) {
    return nullptr;
  }
  if (auto* tabs = qobject_cast<output::TabbedImageView*>(root)) {
    QWidget* const page = tabs->currentWidget();
    if (page) {
      return WidgetUtils::castOrFindChild<ImageViewBase*>(page);
    }
    return nullptr;
  }
  return WidgetUtils::castOrFindChild<ImageViewBase*>(root);
}

void MainWindow::applySavedMainAreaViewState(ImageViewBase* view, const SavedMainAreaViewState& state) {
  if (!view) {
    return;
  }
  view->setZoomLevel(state.zoom);
  if (!state.hasScrollNorm) {
    return;
  }
  QScrollBar* const h = view->horizontalScrollBar();
  QScrollBar* const v = view->verticalScrollBar();
  const int hr = h->maximum() - h->minimum();
  const int vr = v->maximum() - v->minimum();
  if (hr <= 0 || vr <= 0) {
    return;
  }
  const double nx = qBound(0.0, state.scrollNormX, 1.0);
  const double ny = qBound(0.0, state.scrollNormY, 1.0);
  h->setValue(h->minimum() + qRound(nx * hr));
  v->setValue(v->minimum() + qRound(ny * vr));
}

void MainWindow::scheduleSavedMainAreaViewStateRestore(const QPointer<ImageViewBase>& view) {
  if (view.isNull()) {
    return;
  }
  const SavedMainAreaViewState state = m_savedMainAreaViewState;
  QTimer::singleShot(0, this, [view, state]() {
    if (view.isNull()) {
      return;
    }
    MainWindow::applySavedMainAreaViewState(view.data(), state);
  });
}

void MainWindow::saveCurrentMainAreaViewState() {
  if (m_imageFrameLayout->count() <= 0) {
    return;
  }
  QWidget* oldW = m_imageFrameLayout->widget(0);
  ImageViewBase* const oldView = findPrimaryImageView(oldW);
  if (!oldView) {
    return;
  }
  m_savedMainAreaViewState.zoom = oldView->zoomLevel();
  QScrollBar* const h = oldView->horizontalScrollBar();
  QScrollBar* const v = oldView->verticalScrollBar();
  const int hr = h->maximum() - h->minimum();
  const int vr = v->maximum() - v->minimum();
  if (hr > 0 && vr > 0) {
    m_savedMainAreaViewState.hasScrollNorm = true;
    m_savedMainAreaViewState.scrollNormX = double(h->value() - h->minimum()) / hr;
    m_savedMainAreaViewState.scrollNormY = double(v->value() - v->minimum()) / vr;
  } else {
    m_savedMainAreaViewState.hasScrollNorm = false;
  }
}

void MainWindow::showDebugImageTabs(QWidget* widget, DebugImages* debugImages) {
  m_tabbedDebugImages->addTab(widget, "Main");
  AutoRemovingFile file;
  QString label;
  while (!(file = debugImages->retrieveNext(&label)).get().isNull()) {
    QWidget* view = new DebugImageView(std::move(file));
    m_imageWidgetCleanup.add(view);
    m_tabbedDebugImages->addTab(view, label);
  }
  m_tabbedDebugImages->show();
  m_imageFrameLayout->addWidget(m_tabbedDebugImages.get());
}

void MainWindow::setImageWidget(QWidget* widget, const Ownership ownership, DebugImages* debugImages, bool overlay) {
  if ((isBatchProcessingInProgress() && (widget != m_batchProcessingWidget.get()))
      || (m_pdfStage && (widget != m_pdfView.get()))) {
    if (ownership == TRANSFER_OWNERSHIP) {
      delete widget;
    }
    return;
  }

  if (!overlay) {
    saveCurrentMainAreaViewState();
    removeImageWidget();
  }

  if (ownership == TRANSFER_OWNERSHIP) {
    m_imageWidgetCleanup.add(widget);
  }

  if (debugImages && !debugImages->empty()) {
    showDebugImageTabs(widget, debugImages);
    return;
  }

  if (widget != m_imageFrameLayout->currentWidget()) {
    widget->show();
    m_imageFrameLayout->addWidget(widget);
    if (overlay) {
      m_imageFrameLayout->setCurrentWidget(widget);
    }
    if (ImageViewBase* newView = findPrimaryImageView(widget)) {
      scheduleSavedMainAreaViewStateRestore(QPointer<ImageViewBase>(newView));
    }
  }
}

void MainWindow::removeImageWidget() {
  removeWidgetsFromLayout(m_imageFrameLayout);

  m_tabbedDebugImages->clear();
  // Delete the old widget we were owning, if any.
  m_imageWidgetCleanup.clear();
}

void MainWindow::invalidateThumbnail(const PageId& pageId) {
  m_thumbSequence->invalidateThumbnail(pageId);
}

void MainWindow::invalidateThumbnail(const PageInfo& pageInfo) {
  m_thumbSequence->invalidateThumbnail(pageInfo);
}

void MainWindow::invalidateThumbnailsOfImage(const ImageId& imageId) {
  // Both halves of a split scan; the view may also have changed since the image was processed.
  for (const PageInfo& page : m_thumbSequence->toPageSequence()) {
    if (page.imageId() == imageId) {
      m_thumbSequence->invalidateThumbnail(page.id());
    }
  }
}

void MainWindow::invalidateAllThumbnails() {
  m_thumbSequence->invalidateAllThumbnails();
}

std::shared_ptr<AbstractCommand<void>> MainWindow::relinkingDialogRequester() {
  class Requester : public AbstractCommand<void> {
   public:
    explicit Requester(MainWindow* wnd) : m_wnd(wnd) {}

    virtual void operator()() {
      if (!m_wnd.isNull()) {
        m_wnd->showRelinkingDialog();
      }
    }

   private:
    QPointer<MainWindow> m_wnd;
  };
  return std::make_shared<Requester>(this);
}

void MainWindow::showRelinkingDialog() {
  if (!isProjectLoaded()) {
    return;
  }

  auto* dialog = new RelinkingDialog(m_projectFile, this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);

  m_pages->listRelinkablePaths(dialog->pathCollector());
  dialog->pathCollector()(RelinkablePath(m_outFileNameGen.outDir(), RelinkablePath::Dir));

  connect(dialog, &QDialog::accepted, this, [this, dialog]() { this->performRelinking(dialog->relinker()); });

  dialog->show();
}

void MainWindow::performRelinking(const std::shared_ptr<AbstractRelinker>& relinker) {
  assert(relinker);

  if (!isProjectLoaded()) {
    return;
  }

  m_pages->performRelinking(*relinker);
  m_stages->performRelinking(*relinker);
  m_outFileNameGen.performRelinking(*relinker);

  CoreUtils::maybeCreateCacheDir(m_outFileNameGen.outDir());

  // A loaded project always has a thumbnail cache: ProjectSession makes one exactly when the output
  // folder isn't empty, which isProjectLoaded() checked above.
  m_thumbnailCache->setThumbDir(CoreUtils::outputDirToThumbDir(m_outFileNameGen.outDir()));
  resetThumbSequence(currentPageOrderProvider());
  m_selectedPage.set(m_thumbSequence->selectionLeader().id(), getCurrentView());

  reloadRequested();
  // ProjectPages doesn't report relinking as a modification.
  updateAutoSaveTimer();
}

void MainWindow::goFirstPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo firstPage(m_thumbSequence->firstPage());
  if (!firstPage.isNull()) {
    goToPage(firstPage.id());
  }
}

void MainWindow::goLastPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo lastPage(m_thumbSequence->lastPage());
  if (!lastPage.isNull()) {
    goToPage(lastPage.id());
  }
}

void MainWindow::goNextPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo nextPage(m_thumbSequence->nextPage(m_thumbSequence->selectionLeader().id()));
  if (!nextPage.isNull()) {
    goToPage(nextPage.id());
  }
}

void MainWindow::goPrevPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo prevPage(m_thumbSequence->prevPage(m_thumbSequence->selectionLeader().id()));
  if (!prevPage.isNull()) {
    goToPage(prevPage.id());
  }
}

void MainWindow::goNextSelectedPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo nextSelectedPage(m_thumbSequence->nextSelectedPage(m_thumbSequence->selectionLeader().id()));
  if (!nextSelectedPage.isNull()) {
    goToPage(nextSelectedPage.id(), ThumbnailSequence::KEEP_SELECTION);
  }
}

void MainWindow::goPrevSelectedPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  const PageInfo prevSelectedPage(m_thumbSequence->prevSelectedPage(m_thumbSequence->selectionLeader().id()));
  if (!prevSelectedPage.isNull()) {
    goToPage(prevSelectedPage.id(), ThumbnailSequence::KEEP_SELECTION);
  }
}

void MainWindow::goToPage(const PageId& pageId, const ThumbnailSequence::SelectionAction selectionAction) {
  // Do not toggle Follow page here (issue #51): keyboard navigation used to force it on while mouse
  // selection did not. Batch processing and similar flows set focus explicitly where needed.

  m_thumbSequence->setSelection(pageId, selectionAction);

  // If the page was already selected, it will be reloaded.
  // That's by design.
  updateMainArea();
}

void MainWindow::currentPageChanged(const PageInfo& pageInfo,
                                    const QRectF& thumbRect,
                                    const ThumbnailSequence::SelectionFlags flags) {
  m_selectedPage.set(pageInfo.id(), getCurrentView());
  // Selecting another page moves the anchor of "Insert after selected page". Batch processing
  // and removing pages select pages, too, without the user choosing them.
  if (!m_ignoreAnchorSelection && !isBatchProcessingInProgress()) {
    m_insertAnchor.pageSelected(pageInfo.imageId().filePath());
  }
  // The panel shows how many pages a new scan replaces.
  updateReplaceSelection();

  if ((flags & ThumbnailSequence::SELECTED_BY_USER) || focusButton->isChecked()) {
    if (!(flags & ThumbnailSequence::AVOID_SCROLLING_TO)) {
      const int scrollMargin = 20;  // Keep selected thumbnail away from edge (issue #51).
      thumbView->ensureVisible(thumbRect, scrollMargin, scrollMargin);
    }
  }

  if (flags & ThumbnailSequence::SELECTED_BY_USER) {
    if (isBatchProcessingInProgress()) {
      stopBatchProcessing();
    } else if (!(flags & ThumbnailSequence::REDUNDANT_SELECTION)) {
      // Start loading / processing the newly selected page.
      updateMainArea();
    }
  }

  if ((flags & ThumbnailSequence::SELECTION_CLEARED) && selectionModeBtn->isChecked()) {
    selectionModeBtn->setChecked(false);
  }

  updateAutoSaveTimer();
}

void MainWindow::autoSaveProject() {
  if (m_projectFile.isEmpty()) {
    return;
  }
  if (!ApplicationSettings::getInstance().isAutoSaveProjectEnabled()) {
    return;
  }

  // REVIEW-NOTE (2026-11): a large project -> the auto-save every minute holds up the window while
  // writing. Not fixed because a background save would need a snapshot of all pages and parameters,
  // which the GUI thread changes, and would report its errors later.
  saveProjectWithFeedback(m_projectFile);
}

void MainWindow::pageContextMenuRequested(const PageInfo& pageInfo_, const QPoint& screenPos, bool selected) {
  if (isBatchProcessingInProgress()) {
    return;
  }
  // Make a copy to prevent it from being invalidated.
  const PageInfo pageInfo = pageInfo_;

  if (!selected) {
    goToPage(pageInfo.id());
  }

  // Parent widget helps correct multi-monitor placement (issue #75).
  QMenu menu(thumbView);

  auto& iconProvider = IconProvider::getInstance();
  QAction* insBefore = menu.addAction(iconProvider.getIcon("insert-before"), tr("Insert Before..."));
  QAction* insAfter = menu.addAction(iconProvider.getIcon("insert-after"), tr("Insert After..."));

  menu.addSeparator();

  QAction* remove = menu.addAction(iconProvider.getIcon("user-trash"), tr("Remove from Project..."));

  // Selecting by pattern, relative to the page clicked. The pages can then be adjusted with
  // Ctrl and Shift, and "Apply to ..." offers them as the selected pages.
  const PageId& pageId = pageInfo.id();
  const PageSequence pages = allPages();
  const std::set<PageId> selection = m_thumbSequence->selectedItems();
  const bool pageSelected = selection.count(pageId) != 0;
  const bool oddPage = (pages.pageNo(pageId) % 2) == 0;

  auto* selectMenu = new QMenu(tr("Select"), &menu);
  QAction* selectAll = selectMenu->addAction(tr("All Pages"));
  QAction* selectFollowers = selectMenu->addAction(tr("This Page and the Following Ones"));
  QAction* selectEveryOther
      = selectMenu->addAction(oddPage ? tr("Every Other Page (Odd Pages)") : tr("Every Other Page (Even Pages)"));
  QAction* selectThisEveryOther = selectMenu->addAction(tr("This Page and Every Other Following Page"));
  QAction* selectEveryOtherSelected = selectMenu->addAction(tr("Every Other Selected Page"));
  selectEveryOtherSelected->setEnabled(pageSelected && (selection.size() > 1));
  selectMenu->addSeparator();
  QAction* selectThisOnly = selectMenu->addAction(tr("This Page Only"));
  selectThisOnly->setEnabled(selection.size() > 1);
  menu.insertMenu(insBefore, selectMenu);
  menu.insertSeparator(insBefore);

  QAction* action = menu.exec(screenPos);
  if (action == insBefore) {
    showInsertFileDialog(BEFORE, pageInfo.imageId());
  } else if (action == insAfter) {
    showInsertFileDialog(AFTER, pageInfo.imageId());
  } else if (action == remove) {
    showRemovePagesDialog(m_thumbSequence->selectedItems());
  } else if (action == selectAll) {
    m_thumbSequence->selectPages(pages.selectAll(), pageId);
  } else if (action == selectFollowers) {
    m_thumbSequence->selectPages(pages.selectPagePlusFollowers(pageId), pageId);
  } else if (action == selectEveryOther) {
    m_thumbSequence->selectPages(pages.selectEveryOther(pageId), pageId);
  } else if (action == selectThisEveryOther) {
    m_thumbSequence->selectPages(pages.selectThisPageAndFollowingEveryOther(pageId), pageId);
  } else if (action == selectEveryOtherSelected) {
    m_thumbSequence->selectPages(pages.selectEveryOtherInSubset(pageId, selection), pageId);
  } else if (action == selectThisOnly) {
    m_thumbSequence->selectPages({pageId}, pageId);
  }
}  // MainWindow::pageContextMenuRequested

void MainWindow::pageOrderChanged(const Qt::LayoutDirection dir) {
  std::vector<ImageId> images;
  for (const PageInfo& pageInfo : m_pages->toPageSequence(IMAGE_VIEW)) {
    images.push_back(pageInfo.imageId());
  }
  const OutputFileNameGenerator oldGenerator(m_outFileNameGen);
  m_outFileNameGen.setLayoutDirectionRenamingFiles(dir, images,
                                                   output::Utils::outputFileDirs(m_outFileNameGen.outDir()));
  // The thumbnails of the Output step are named after the output files.
  if (m_thumbnailCache) {
    for (const ImageId& imageId : images) {
      for (const PageId::SubPage subPage : {PageId::LEFT_PAGE, PageId::RIGHT_PAGE}) {
        const PageId pageId(imageId, subPage);
        m_thumbnailCache->renameThumbnails(ImageId(oldGenerator.filePathFor(pageId)),
                                           ImageId(m_outFileNameGen.filePathFor(pageId)));
      }
    }
  }
  resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);
  invalidateAllThumbnails();
}

void MainWindow::pastLastPageContextMenuRequested(const QPoint& screenPos) {
  if (!isProjectLoaded()) {
    return;
  }

  QMenu menu(thumbView);
  menu.addAction(IconProvider::getInstance().getIcon("insert-here"), tr("Insert Here..."));

  if (menu.exec(screenPos)) {
    showInsertFileDialog(BEFORE, ImageId());
  }
}

void MainWindow::thumbViewFocusToggled(const bool checked) {
  const QRectF rect(m_thumbSequence->selectionLeaderSceneRect());
  if (rect.isNull()) {
    // No selected items.
    return;
  }

  if (checked) {
    const int scrollMargin = 20;  // Follow Page: keep thumbnail visible with padding (issue #51).
    thumbView->ensureVisible(rect, scrollMargin, scrollMargin);
  }
}

void MainWindow::thumbViewScrolled() {
  const QRectF rect(m_thumbSequence->selectionLeaderSceneRect());
  if (rect.isNull()) {
    // No items selected.
    return;
  }

  const QRectF viewportRect(thumbView->viewport()->rect());
  const QRectF viewportItemRect(thumbView->viewportTransform().mapRect(rect));

  const double intersectionThreshold = 0.5;
  const bool topVisible
      = (viewportItemRect.top() >= viewportRect.top())
        && (viewportItemRect.top() + viewportItemRect.height() * intersectionThreshold <= viewportRect.bottom());
  const bool bottomVisible
      = (viewportItemRect.bottom() <= viewportRect.bottom())
        && (viewportItemRect.bottom() - viewportItemRect.height() * intersectionThreshold >= viewportRect.top());
  if (!topVisible && !bottomVisible) {
    focusButton->setChecked(false);
  }
}

void MainWindow::filterSelectionChanged(const QItemSelection& selected) {
  if (m_ignoreSelectionChanges) {
    return;
  }

  if (selected.empty()) {
    return;
  }

  m_interactiveQueue->cancelAndClear();
  if (m_batchQueue) {
    // Should not happen, but just in case.
    m_batchQueue->cancelAndClear();
  }

  if (selected.front().top() == filterList->pdfRow()) {
    enterPdfStage();
    return;
  }
  // Coming back from the PDF, m_curFilter is still the filter shown before it.
  leavePdfStage();

  const bool wasBelowFixOrientation = isBelowFixOrientation(m_curFilter);
  const bool wasBelowSelectContent = isBelowSelectContent(m_curFilter);
  m_curFilter = selected.front().top();
  const bool nowBelowFixOrientation = isBelowFixOrientation(m_curFilter);
  const bool nowBelowSelectContent = isBelowSelectContent(m_curFilter);

  m_stages->filterAt(m_curFilter)->selected();

  updateSortOptions();

  // Propagate context boxes down the stage list, if necessary.
  if (!wasBelowSelectContent && nowBelowSelectContent) {
    // IMPORTANT: this needs to go before resetting thumbnails,
    // because it may affect them.
    if (m_contentBoxPropagator) {
      m_contentBoxPropagator->propagate(*m_pages);
    }  // Otherwise probably no project is loaded.
  }
  // Propagate page orientations (that might have changed) to the "Split Pages" stage.
  if (!wasBelowFixOrientation && nowBelowFixOrientation) {
    // IMPORTANT: this needs to go before resetting thumbnails,
    // because it may affect them.
    if (m_pageOrientationPropagator) {
      m_pageOrientationPropagator->propagate(*m_pages);
    }  // Otherwise probably no project is loaded.
  }

  const int horScrollBarPos = thumbView->horizontalScrollBar()->value();
  const int verScrollBarPos = thumbView->verticalScrollBar()->value();

  resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);

  if (!focusButton->isChecked()) {
    thumbView->horizontalScrollBar()->setValue(horScrollBarPos);
    thumbView->verticalScrollBar()->setValue(verScrollBarPos);
  }

  updateMainArea();
}  // MainWindow::filterSelectionChanged

std::array<QAction*, 6> MainWindow::filterSwitchActions() const {
  return {actionSwitchFilter1, actionSwitchFilter2, actionSwitchFilter3,
          actionSwitchFilter4, actionSwitchFilter5, actionSwitchFilter6};
}

void MainWindow::pageOrderingChanged(int idx) {
  if (m_ignorePageOrderingChanges) {
    return;
  }

  const int horScrollBarPos = thumbView->horizontalScrollBar()->value();
  const int verScrollBarPos = thumbView->verticalScrollBar()->value();

  m_stages->filterAt(m_curFilter)->selectPageOrder(idx);

  m_thumbSequence->reset(currentPageSequence(), ThumbnailSequence::KEEP_SELECTION, currentPageOrderProvider());

  if (!focusButton->isChecked()) {
    thumbView->horizontalScrollBar()->setValue(horScrollBarPos);
    thumbView->verticalScrollBar()->setValue(verScrollBarPos);
  }
}

void MainWindow::reloadRequested() {
  // Start loading / processing the current page.
  updateMainArea();
}

void MainWindow::startBatchProcessing() {
  startBatchProcessingOf(nullptr);
}

void MainWindow::startBatchProcessingOf(const std::set<PageId>* const pages) {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  // Use full page sequence in current display order so all pages are processed
  // (fixes batch missing pages when e.g. order is "decreasing deviation" and
  // selection was not at the first page).
  const PageSequence sequence(m_thumbSequence->toPageSequence());
  if (sequence.numPages() == 0) {
    return;  // A project without pages has nothing to process.
  }

  m_interactiveQueue->cancelAndClear();

  m_batchQueue = std::make_unique<ProcessingTaskQueue>();
  for (const PageInfo& page : sequence) {
    if (pages && (pages->find(page.id()) == pages->end())) {
      continue;
    }
    m_stages->loadDefaultSettings(page);
    m_batchQueue->addProcessingTask(page, createCompositeTask(page, m_curFilter, /*batch=*/true, m_debug));
  }

  focusButton->setChecked(true);

  removeFilterOptionsWidget();
  filterList->setBatchProcessingInProgress(true);
  filterList->setEnabled(false);

  BackgroundTaskPtr task(m_batchQueue->takeForProcessing());
  if (task) {
    do {
      m_workerThreadPool->submitTask(task);
      if (!m_workerThreadPool->hasSpareCapacity()) {
        break;
      }
    } while ((task = m_batchQueue->takeForProcessing()));
  } else {
    // Nothing to process. This also resets m_batchQueue.
    stopBatchProcessing();
    return;
  }

  PageInfo selectedPage(m_batchQueue->selectedPage());
  if (!selectedPage.isNull()) {
    m_thumbSequence->setSelection(selectedPage.id());
  }
  // Display the batch processing screen.
  updateMainArea();
}  // MainWindow::startBatchProcessing

void MainWindow::stopBatchProcessing(MainAreaAction mainArea) {
  if (!isBatchProcessingInProgress()) {
    return;
  }

  const PageInfo page(m_batchQueue->selectedPage());
  if (!page.isNull()) {
    m_thumbSequence->setSelection(page.id());
  }

  m_batchQueue->cancelAndClear();
  m_batchQueue.reset();
  // Only a batch that has finished goes back to the Export step; see filterResult().
  m_returnToPdfAfterBatch = false;

  filterList->setBatchProcessingInProgress(false);
  filterList->setEnabled(true);

  switch (mainArea) {
    case UPDATE_MAIN_AREA:
      updateMainArea();
      break;
    case CLEAR_MAIN_AREA:
      removeImageWidget();
      break;
  }

  resetThumbSequence(currentPageOrderProvider());
  importDeferredScans();
}

void MainWindow::applyFilterResult(const FilterResultPtr& result) {
  if (!isBatchProcessingInProgress()) {
    if (!result->filter()) {
      // Error loading file. No special action is necessary.
    } else if (result->filter() != m_stages->filterAt(m_curFilter)) {
      // Error from one of the previous filters.
      // Tasks of a closed project are cancelled before their result arrives, so the filter is one
      // of the current stages; a stale one (-1) must not become the current filter.
      const int idx = m_stages->findFilter(result->filter());
      if (idx >= 0) {
        m_curFilter = idx;

        ScopedIncDec<int> selectionGuard(m_ignoreSelectionChanges);
        filterList->selectRow(idx);
      }
    }
  }

  // This needs to be done even if batch processing is taking place,
  // for instance because thumbnail invalidation is done from here.
  result->updateUI(this);
  m_filterUis->showResult(*result, this);

  // Processing results carry changed page parameters, which should get
  // auto-saved even if the user stays on the same page.
  updateAutoSaveTimer();
}

void MainWindow::finishBatchProcessing() {
  const bool returnToPdf = m_returnToPdfAfterBatch;
  stopBatchProcessing();

  QApplication::alert(this);  // Flash the taskbar entry.
  if (m_checkBeepWhenFinished()) {
    playBatchFinishedSound();
  }

  if (m_selectedPage.get(getCurrentView()) == m_thumbSequence->lastPage().id()) {
    // If batch processing finished at the last page, jump to the first one.
    goFirstPage();
  }
  if (returnToPdf) {
    // Started from the Export step to output the missing pages.
    filterList->selectRow(filterList->pdfRow());
  }
}

void MainWindow::refillBatchWorkerPool() {
  do {
    const BackgroundTaskPtr nextTask(m_batchQueue->takeForProcessing());
    if (!nextTask) {
      break;
    }
    m_workerThreadPool->submitTask(nextTask);
  } while (m_workerThreadPool->hasSpareCapacity());
}

void MainWindow::advanceBatchProcessing() {
  if (m_batchQueue->allProcessed()) {
    finishBatchProcessing();
    return;
  }

  if (m_workerThreadPool->hasSpareCapacity()) {
    refillBatchWorkerPool();
  }

  const PageInfo page(m_batchQueue->selectedPage());
  if (!page.isNull()) {
    m_thumbSequence->setSelection(page.id());
  }
}

void MainWindow::filterResult(const BackgroundTaskPtr& task, const FilterResultPtr& result) {
  // Cancelled or not, we must mark it as finished.
  m_interactiveQueue->processingFinished(task);
  if (m_batchQueue) {
    m_batchQueue->processingFinished(task);
  }

  ImageId interactiveImage;
  const auto interactiveIt = m_interactiveTasks.find(task);
  if (interactiveIt != m_interactiveTasks.end()) {
    interactiveImage = interactiveIt->second;
    m_interactiveTasks.erase(interactiveIt);
  }

  if (task->isCancelled() || m_pdfStage) {
    // The result isn't shown: the user went to another page, or to the PDF. A task stops only
    // at its next check for cancellation, so it may have changed the page parameters already,
    // and the thumbnails of the page have to show them.
    if (!interactiveImage.isNull()) {
      invalidateThumbnailsOfImage(interactiveImage);
    }
    return;
  }

  // Refill the worker pool before GUI updates so worker threads stay busy while thumbnails and
  // widgets refresh (and a UI error cannot stall the pool).
  if (isBatchProcessingInProgress() && !m_batchQueue->allProcessed()) {
    refillBatchWorkerPool();
  }

  // A task that failed with an exception has no result to show (the error is reported already);
  // a batch goes on with the next pages below.
  if (result) {
    applyFilterResult(result);
  }

  if (isBatchProcessingInProgress()) {
    advanceBatchProcessing();
  }
}  // MainWindow::filterResult

void MainWindow::debugToggled(const bool enabled) {
  m_debug = enabled;
}

void MainWindow::colorModeDetectionRequested(const std::set<PageId>& pages) {
  if (pages.empty() || !isProjectLoaded()) {
    return;
  }

  // The geometry of each page comes from the results of the steps before, as for the thumbnails,
  // so only the source images have to be loaded.
  const std::shared_ptr<CompositeCacheDrivenTask> geometryTask(
      createCompositeCacheDrivenTask(m_stages->outputFilterIdx()));
  std::vector<PageInfo> todo;
  for (const PageInfo& page : m_thumbSequence->toPageSequence()) {
    if (pages.find(page.id()) != pages.end()) {
      todo.push_back(page);
    }
  }

  QProgressDialog progress(tr("Detecting the color mode..."), tr("Cancel"), 0, static_cast<int>(todo.size()), this);
  progress.setWindowTitle(tr("Detect Color Mode"));
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(0);

  // REVIEW-NOTE (2026-11): many or large pages -> the detection runs on the GUI thread. Not fixed because
  // the window only waits for one page at a time: the progress dialog handles events and the cancel button
  // between pages; a worker thread would change how cancelling and progress work.
  const NullTaskStatus status;
  const output::ColorModeDetection::Result result = output::ColorModeDetection::run(
      m_stages->outputFilter(), todo, geometryTask, ApplicationSettings::getInstance().getColorDetectionOptions(),
      status, [&progress](const int done) {
        progress.setValue(done);
        return !progress.wasCanceled();
      });
  progress.setValue(static_cast<int>(todo.size()));

  invalidateAllThumbnails();
  if (m_curFilter == m_stages->outputFilterIdx()) {
    reloadRequested();
  }

  QString summary = tr("Color mode detected for %n page(s): %1 black and white, %2 color / grayscale, %3 mixed.",
                       nullptr, result.blackAndWhite + result.colorGrayscale + result.mixed)
                        .arg(result.blackAndWhite)
                        .arg(result.colorGrayscale)
                        .arg(result.mixed);
  if (result.skipped > 0) {
    summary
        += "\n\n"
           + tr("%n page(s) skipped because the steps before Output have not been done yet.", nullptr, result.skipped);
  }
  if (result.failed > 0) {
    summary += "\n\n" + tr("%n page(s) could not be loaded.", nullptr, result.failed);
  }
  if (result.cancelled) {
    summary += "\n\n" + tr("The detection was canceled.");
  }
  QMessageBox::information(this, tr("Detect Color Mode"), summary);
}

void MainWindow::orientationDetectionRequested(const std::set<PageId>& pages, bool bookRule) {
  if (pages.empty() || !isProjectLoaded()) {
    return;
  }
  if (isBatchProcessingInProgress()) {
    return;
  }

  std::vector<PageInfo> todo;
  for (const PageInfo& page : m_thumbSequence->toPageSequence()) {
    if (pages.find(page.id()) != pages.end()) {
      todo.push_back(page);
    }
  }

  // With the book rule the detection runs over all images of the project, so the total is the
  // number of images run returns. Without it, only the chosen pages are detected.
  std::vector<PageInfo> allPages;
  if (bookRule) {
    const PageSequence sequence = m_pages->toPageSequence(IMAGE_VIEW);
    for (size_t i = 0; i < sequence.numPages(); ++i) {
      allPages.push_back(sequence.pageAt(i));
    }
  } else {
    allPages = todo;
  }

  QProgressDialog progress(tr("Detecting the orientation..."), tr("Cancel"), 0, static_cast<int>(allPages.size()),
                           this);
  progress.setWindowTitle(tr("Detect Orientation"));
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(0);

  // REVIEW-NOTE (2026-11): many or large pages -> the detection runs on the GUI thread. Not fixed because
  // the window only waits for one page at a time: the progress dialog handles events and the cancel button
  // between pages; a worker thread would change how cancelling and progress work.
  const NullTaskStatus status;
  const fix_orientation::OrientationDetection::Result result = fix_orientation::OrientationDetection::run(
      m_stages->fixOrientationFilter()->settings(), allPages, pages, bookRule, status, [&progress](const int done) {
        progress.setValue(done);
        return !progress.wasCanceled();
      });

  progress.setValue(static_cast<int>(allPages.size()));

  invalidateAllThumbnails();
  if (m_curFilter == m_stages->fixOrientationFilterIdx()) {
    reloadRequested();
  }

  if (result.cancelled) {
    QMessageBox::information(this, tr("Detect Orientation"), tr("The detection was canceled. No pages were rotated."));
    return;
  }

  const QString summary = fix_orientation::OrientationDetection::summary(
      result, pages, bookRule, [](const PageId& pageId) { return pageNameForMessages(pageId); });
  QMessageBox::information(this, tr("Detect Orientation"), summary);
}

QString MainWindow::pageNameForMessages(const PageId& pageId) {
  const QString fileName = QFileInfo(pageId.imageId().filePath()).fileName();
  if (!pageId.imageId().isMultiPageFile()) {
    return fileName;
  }
  return ThumbnailSequence::tr("%1 (page %2)").arg(fileName).arg(pageId.imageId().page());
}

void MainWindow::fixDpiDialogRequested() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  assert(!m_fixDpiDialog);
  m_fixDpiDialog = new FixDpiDialog(m_pages->toImageFileInfo(), this);
  m_fixDpiDialog->setAttribute(Qt::WA_DeleteOnClose);
  m_fixDpiDialog->setWindowModality(Qt::WindowModal);

  connect(m_fixDpiDialog, &FixDpiDialog::accepted, this, &MainWindow::fixedDpiSubmitted);

  m_fixDpiDialog->show();
}

void MainWindow::fixedDpiSubmitted() {
  assert(m_fixDpiDialog);
  assert(m_pages);
  assert(m_thumbSequence);

  const PageInfo selectedPageBefore(m_thumbSequence->selectionLeader());

  m_pages->updateMetadataFrom(m_fixDpiDialog->files());

  // The thumbnail list also stores page metadata, including the DPI.
  m_thumbSequence->reset(currentPageSequence(), ThumbnailSequence::KEEP_SELECTION,
                         m_thumbSequence->pageOrderProvider());

  const PageInfo selectedPageAfter(m_thumbSequence->selectionLeader());

  // Reload if the current page was affected.
  // Note that imageId() isn't supposed to change - we check just in case.
  if ((selectedPageBefore.imageId() != selectedPageAfter.imageId())
      || (selectedPageBefore.metadata() != selectedPageAfter.metadata())) {
    reloadRequested();
  }
  updateAutoImportPanel();
}

void MainWindow::sourceDpiChanged() {
  // Like after the Fix DPI dialog: the processing takes the DPI from the page list.
  m_thumbSequence->reset(currentPageSequence(), ThumbnailSequence::KEEP_SELECTION,
                         m_thumbSequence->pageOrderProvider());
  reloadRequested();
  updateAutoImportPanel();
}

void MainWindow::enterPdfStage() {
  if (!isProjectLoaded() || isBatchProcessingInProgress()) {
    return;
  }

  m_pdfStage = true;
  setPageNavigationEnabled(false);
  if (!m_pdfView) {
    m_pdfView = std::make_unique<ExportView>(m_thumbnailCache, m_stages->processingOptions());
    connect(m_pdfView.get(), &ExportView::runningChanged, this, &MainWindow::pdfExportRunningChanged);
    connect(m_pdfView.get(), &ExportView::projectOptionsChanged, this, &MainWindow::updateAutoSaveTimer);
    connect(m_pdfView.get(), &ExportView::outputMissingPagesRequested, this, &MainWindow::outputMissingPages);
  }
  // The output files may have changed since the Export step was last shown.
  m_pdfView->setDefaultBase(project_files::defaultExportBase(m_projectFile, m_outFileNameGen.outDir()));
  // The files of the pages are analyzed meanwhile.
  QApplication::setOverrideCursor(Qt::WaitCursor);
  std::vector<ExportView::Entry> entries = pdfExportEntries();
  QApplication::restoreOverrideCursor();
  m_pdfView->setPages(std::move(entries));
  updateMainArea();
}

void MainWindow::leavePdfStage() {
  if (!m_pdfStage) {
    return;
  }

  m_pdfStage = false;
  setPageNavigationEnabled(true);
  // The PDF view and its options are kept, just taken out of the window.
  removeFilterOptionsWidget();
  removeWidgetsFromLayout(m_exportPanelLayout);
  removeImageWidget();
  m_exportDockWidget->setVisible(false);
  // Scans that arrived in the step. Not right away: the new step is still being set up.
  QTimer::singleShot(0, this, [this]() { importDeferredScans(); });
}

std::vector<ExportView::Entry> MainWindow::pdfExportEntries() const {
  std::vector<ExportView::Entry> entries;
  for (ExportPage& page : m_stages->pdfExportPages(*m_pages, m_outFileNameGen)) {
    ExportView::Entry entry;
    entry.label = QFileInfo(page.mainFile()).fileName();
    entry.page = std::move(page);
    entries.push_back(std::move(entry));
  }
  return entries;
}

void MainWindow::outputMissingPages() {
  if (!m_pdfStage || !m_pdfView || isBatchProcessingInProgress() || m_pdfView->isRunning()) {
    return;
  }
  // The pages shown as missing or outdated; their files were inspected when the step was shown.
  std::set<PageId> missing = m_pdfView->pagesToOutput();
  if (missing.empty()) {
    return;
  }

  // Shows the Output step, then processes the missing pages there.
  filterList->selectRow(m_stages->outputFilterIdx());
  startBatchProcessingOf(&missing);
  m_returnToPdfAfterBatch = isBatchProcessingInProgress();
}


void MainWindow::setPageNavigationEnabled(const bool enabled) {
  for (QAction* action :
       {actionFirstPage, actionLastPage, actionNextPage, actionPrevPage, actionPrevPageQ, actionNextPageW,
        actionNextSelectedPage, actionPrevSelectedPage, actionNextSelectedPageW, actionPrevSelectedPageQ,
        actionGotoPage, actionMagnifyThumbnails, actionDiminishThumbnails, actionReloadPage}) {
    action->setEnabled(enabled);
  }
}

void MainWindow::pdfExportRunningChanged(const bool running) {
  // The output files and the project must stay as they are while the PDF is being created.
  filterList->setEnabled(!running);
  for (QAction* action : {actionNewProject, actionOpenProject, actionCloseProject, actionFixDpi, actionRelinking}) {
    action->setEnabled(!running);
  }
  for (QAction* action : filterSwitchActions()) {
    action->setEnabled(!running);
  }
  if (!running) {
    updateProjectActions();
    // Once the PDF view has finished, too.
    QTimer::singleShot(0, this, [this]() { importDeferredScans(); });
  }
}

bool MainWindow::saveProjectTriggered() {
  if (m_projectFile.isEmpty()) {
    return saveProjectAsTriggered();
  }

  if (!saveProjectWithFeedback(m_projectFile)) {
    return false;
  }
  updateWindowTitle();
  return true;
}

bool MainWindow::saveProjectAsTriggered() {
  const QString projectFile = project_file_dialogs::askForFileToSave(this, m_projectFile);
  if (projectFile.isEmpty()) {
    return false;
  }

  // Fixed without a test: MainWindow is not built into qt_tests; covered by ProjectLock tests in core_tests.
  ProjectLock targetLock;
  if (!m_projectLock.holdsLockFor(projectFile)) {
    ProjectLock::LockInfo holder;
    if (!targetLock.acquire(projectFile, &holder)) {
      QMessageBox::warning(this, tr("Project Locked"), ProjectLock::formatLockedMessage(projectFile, holder));
      return false;
    }
  }

  if (!saveProjectWithFeedback(projectFile)) {
    return false;
  }
  if (targetLock.isLocked()) {
    m_projectLock.release();
    m_projectLock = std::move(targetLock);
  }
  setSavedProjectFile(projectFile);
  return true;
}

void MainWindow::setSavedProjectFile(const QString& projectFile) {
  m_projectFile = projectFile;
  if (m_projectFile.isEmpty()) {
    m_projectLock.release();
  } else if (!m_projectLock.holdsLockFor(m_projectFile)) {
    ProjectLock::LockInfo holder;
    if (!m_projectLock.acquire(m_projectFile, &holder)) {
      QMessageBox::warning(this, tr("Project Locked"), ProjectLock::formatLockedMessage(m_projectFile, holder));
    }
  }
  updateWindowTitle();
  // Importing scans needs a saved project.
  updateAutoImportPanel();

  project_file_dialogs::rememberSavedProject(m_projectFile);
}

void MainWindow::newProject() {
  m_pendingSelectStep = -1;
  if (!closeProjectInteractive()) {
    return;
  }

  // It will delete itself when it's done.
  auto* context = new ProjectCreationContext(this);
  connect(context, &ProjectCreationContext::done, this, &MainWindow::newProjectCreated);
}

void MainWindow::newProjectCreated(ProjectCreationContext* context) {
  // The profile is read once: the new project takes its start values and page order from it.
  const DefaultParams startValues = DefaultParamsProvider::getInstance().getParams();
  switchToNewProject(ProjectSession::createNew(
      ProjectPages::createNew(context->files(), startValues.getPageSplitParams().getPageOrder()), context->outDir(),
      context->inputDir(), startValues));
  PartlyAddedFilesMessage::showIfNeeded(this, context->files());
  // A new project is saved right away, so it can be opened again even while it is empty.
  if (saveProjectWithFeedback(context->projectFile())) {
    setSavedProjectFile(context->projectFile());
    if (context->isImportingNewScans()) {
      // The images already there were chosen from in the "Project Files" dialog.
      m_importDir = QDir(context->inputDir()).absolutePath();
      startAutoImport(m_importDir, false);
    }
  }
  updateAutoImportPanel();
}

void MainWindow::openProject() {
  m_pendingSelectStep = -1;
  if (!closeProjectInteractive()) {
    return;
  }

  const QString projectDir(QSettings().value("project/lastDir").toString());
  const QString projectFile(
      QFileDialog::getOpenFileName(this, tr("Open Project"), projectDir,
                                   tr("ScanTailor OCR Projects") + " (" + project_files::fileNamePattern() + ')'));
  if (projectFile.isEmpty()) {
    // Cancelled by user.
    return;
  }

  openProject(projectFile);
}

void MainWindow::openProject(const QString& projectFile) {
  openProject(projectFile, -1);
}

void MainWindow::openProject(const QString& projectFile, const int selectStep) {
  m_pendingProjectLock.release();
  if (!projectFile.isEmpty() && !m_projectLock.holdsLockFor(projectFile)) {
    ProjectLock::LockInfo holder;
    ProjectLock pendingLock;
    if (!pendingLock.acquire(projectFile, &holder)) {
      QMessageBox::warning(this, tr("Project Locked"), ProjectLock::formatLockedMessage(projectFile, holder));
      return;
    }
    m_pendingProjectLock = std::move(pendingLock);
  }
  m_pendingSelectStep = selectStep;
  auto* context = new ProjectOpeningContext(this, projectFile);
  connect(context, &ProjectOpeningContext::done, this, &MainWindow::projectOpened);
  connect(context, &QObject::destroyed, this, [this]() {
    m_pendingProjectLock.release();
    m_pendingSelectStep = -1;
  });
  context->proceed();
}

void MainWindow::projectOpened(ProjectOpeningContext* context) {
  RecentProjects rp;
  rp.read();
  rp.setMostRecent(context->projectFile());
  rp.write();

  QSettings().setValue("project/lastDir", QFileInfo(context->projectFile()).absolutePath());

  const ProjectSession project
      = ProjectSession::load(*context->projectReader(), DefaultParamsProvider::getInstance().getParams());
  switchToNewProject(project, context->projectFile(), &project.selectedPage);

  const int selectStep = m_pendingSelectStep;
  m_pendingSelectStep = -1;
  // The rows of the step list: one per filter, and the Export step last.
  if ((selectStep >= 0) && (selectStep <= filterList->pdfRow())) {
    filterList->selectRow(selectStep);
  }
}

void MainWindow::closeProject() {
  closeProjectInteractive();
}

void MainWindow::openSettingsDialog() {
  auto* dialog = new SettingsDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  connect(dialog, &SettingsDialog::settingsChanged, this, &MainWindow::onSettingsChanged);
  dialog->show();
}

namespace {
// The start values as they are stored in the project, without the processing options, which the
// project keeps on its own.
QString startValuesXml(const DefaultParams& params) {
  QDomDocument doc;
  QDomElement el = params.toXml(doc, "default-params");
  el.removeChild(el.namedItem("processing-options"));
  doc.appendChild(el);
  return doc.toString();
}
}  // namespace

void MainWindow::openDefaultParamsDialog() {
  auto* dialog = new DefaultParamsDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  const QString startValuesBefore = startValuesXml(DefaultParamsProvider::getInstance().getParams());
  connect(dialog, &QDialog::accepted, this, [this, startValuesBefore]() { defaultParamsChanged(startValuesBefore); });
  dialog->show();
}

void MainWindow::defaultParamsChanged(const QString& startValuesBefore) {
  if (!isProjectLoaded()) {
    return;
  }
  const DefaultParams profile = DefaultParamsProvider::getInstance().getParams();
  const QString startValues = startValuesXml(profile);
  // Only asked when the dialog changed them, not each time it's confirmed.
  if ((startValues == startValuesBefore) || (startValues == startValuesXml(*m_stages->defaultParams()))) {
    return;
  }
  const QMessageBox::StandardButton answer = QMessageBox::question(
      this, tr("Default Parameters"),
      tr("Also use these default parameters for the open project? Pages added to it later start with them. "
         "Otherwise, they only apply to new projects."),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
  if (answer == QMessageBox::Yes) {
    *m_stages->defaultParams() = profile;
  }
}

void MainWindow::onSettingsChanged(const bool needsRestart) {
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  bool needInvalidate = true;

  static_cast<Application*>(qApp)->installLanguage(settings.getLanguage());

  if (m_thumbnailCache) {
    const QSize maxThumbSize = settings.getThumbnailQuality();
    if (m_thumbnailCache->getMaxThumbSize() != maxThumbSize) {
      m_thumbnailCache->setMaxThumbSize(maxThumbSize);
    }
  }

  updateThumbnailViewMode();
  // Both settings can also be changed in the Program Settings, not only with these buttons.
  // REVIEW-NOTE (2026-11): the buttons showed the state of the program start until a restart.
  // No regression test because the tests don't create a MainWindow.
  updateThumbnailButtons();

  const QSizeF maxLogicalThumbSize = settings.getMaxLogicalThumbnailSize();
  if (m_maxLogicalThumbSize != maxLogicalThumbSize) {
    m_maxLogicalThumbSize = maxLogicalThumbSize;
    updateMaxLogicalThumbSize();
    needInvalidate = false;
  }

  if (needInvalidate) {
    m_thumbSequence->invalidateAllThumbnails();
  }

  // The deskew view reads the handle distance when it is created, so recreate it.
  const int deskewHandleDistance = settings.getDeskewHandleDistance();
  if (deskewHandleDistance != m_deskewHandleDistance) {
    m_deskewHandleDistance = deskewHandleDistance;
    if (isProjectLoaded()) {
      updateMainArea();
    }
  }

  if (needsRestart) {
    QMessageBox box(QMessageBox::Question, tr("Restart"),
                    tr("Some of the changed settings only take full effect after a restart. Do you want to "
                       "restart ScanTailor OCR now?"),
                    QMessageBox::NoButton, this);
    QPushButton* restartButton = box.addButton(tr("Restart", "button"), QMessageBox::AcceptRole);
    box.addButton(tr("Later"), QMessageBox::RejectRole);
    box.setDefaultButton(restartButton);
    box.exec();
    if (box.clickedButton() == restartButton) {
      restartProgram();
    }
  }
}  // MainWindow::onSettingsChanged

// REVIEW-NOTE (2026-11): no regression test for the restart dialog and restartProgram(), because qt_tests does
// not link the app library and so can't create a MainWindow or a SettingsDialog.
void MainWindow::restartProgram() {
  QString projectFile;
  // The Export step is no filter: while it is shown, m_curFilter still names the step before it.
  // Fixed without a test: a restart from Export reopened the step before it; no test drives the MainWindow.
  const int step = m_pdfStage ? filterList->pdfRow() : m_curFilter;
  if (!closeProjectInteractive(&projectFile)) {
    return;
  }

  QStringList args;
  if (!projectFile.isEmpty()) {
    args << projectFile << QStringLiteral("--select-step=%1").arg(step);
  }
  // Started from an AppImage, the running program is a temporary copy that disappears once it exits; the
  // AppImage itself, which can be started again, is named by this variable. Only honor APPIMAGE when
  // running inside an AppImage context (APPDIR set).
  const QString appImagePath = qEnvironmentVariableIsSet("APPDIR") ? qEnvironmentVariable("APPIMAGE") : QString();
  const QString program = appImagePath.isEmpty() ? QCoreApplication::applicationFilePath() : appImagePath;
  if (!QProcess::startDetached(program, args)) {
    QMessageBox::warning(this, tr("Error"),
                         tr("ScanTailor OCR could not be restarted. Please start it again by hand."));
    return;
  }

  m_closing = true;
  QSettings settings;
  settings.setValue("mainWindow/maximized", isMaximized());
  if (!isMaximized()) {
    settings.setValue("mainWindow/nonMaximizedGeometry", saveGeometry());
  }
  close();
}

void MainWindow::showAboutDialog() {
  Ui::AboutDialog ui;
  auto* dialog = new QDialog(this);
  ui.setupUi(dialog);
  ui.version->setText(tr("version %1").arg(QString::fromUtf8(VERSION)));

  QResource license(":/GPLv3.html");
  ui.licenseViewer->setHtml(QString::fromUtf8((const char*) license.data(), static_cast<int>(license.size())));

  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  dialog->show();
}

/**
 * This function is called asynchronously, always from the main thread.
 */
void MainWindow::handleOutOfMemorySituation() {
  if (!m_outOfMemoryDialog) {
    return;
  }
  OutOfMemoryHandler::instance().disconnect(this);

  deleteLater();

  m_outOfMemoryDialog->setParams(m_projectFile, m_stages, m_pages, m_selectedPage, m_outFileNameGen,
                                 m_emptyProjectInputDir);

  closeProjectWithoutSaving();

  m_outOfMemoryDialog->setAttribute(Qt::WA_DeleteOnClose);
  m_outOfMemoryDialog.release()->show();
}

/**
 * Note: the removed widgets are not deleted.
 */
void MainWindow::removeWidgetsFromLayout(QLayout* layout) {
  QLayoutItem* child;
  while ((child = layout->takeAt(0))) {
    if (QWidget* widget = child->widget()) {
      widget->hide();
    }
    delete child;
  }
}

void MainWindow::removeFilterOptionsWidget() {
  if (m_optionsWidget) {
    // Filters keep their options widget and show it again later; setOptionsWidget()
    // connects it again then.
    disconnect(m_optionsWidget, nullptr, this, nullptr);
  }
  removeWidgetsFromLayout(m_optionsFrameLayout);
  // Delete the old widget we were owning, if any.
  m_optionsWidgetCleanup.clear();

  m_optionsWidget = nullptr;
}

void MainWindow::updateProjectActions() {
  const bool loaded = isProjectLoaded();
  actionSaveProject->setEnabled(loaded);
  actionSaveProjectAs->setEnabled(loaded);
  actionFixDpi->setEnabled(loaded);
  actionRelinking->setEnabled(loaded);
  filterList->setPdfRowEnabled(loaded);
}

bool MainWindow::isBatchProcessingInProgress() const {
  return m_batchQueue != nullptr;
}

bool MainWindow::isProjectLoaded() const {
  return !m_outFileNameGen.outDir().isEmpty();
}

bool MainWindow::isBelowSelectContent() const {
  return isBelowSelectContent(m_curFilter);
}

bool MainWindow::isBelowSelectContent(const int filterIdx) const {
  return filterIdx > m_stages->selectContentFilterIdx();
}

bool MainWindow::isBelowFixOrientation(int filterIdx) const {
  return filterIdx > m_stages->fixOrientationFilterIdx();
}

bool MainWindow::isOutputFilter() const {
  return isOutputFilter(m_curFilter);
}

bool MainWindow::isOutputFilter(const int filterIdx) const {
  return filterIdx == m_stages->outputFilterIdx();
}

PageView MainWindow::getCurrentView() const {
  return m_stages->filterAt(m_curFilter)->getView();
}

void MainWindow::updateMainArea() {
  updateAutoImportPanel();
  if (!isProjectLoaded()) {
    filterList->setBatchProcessingPossible(false);
    setDockWidgetsVisible(false);
    showNewOpenProjectPanel();
    m_statusBarPanel->clear();
  } else if (isBatchProcessingInProgress()) {
    filterList->setBatchProcessingPossible(false);
    setImageWidget(m_batchProcessingWidget.get(), KEEP_OWNERSHIP);
  } else if (m_pdfStage) {
    // The PDF view has its own page list, so the thumbnails dock is replaced by the export dock.
    filterDockWidget->setVisible(true);
    thumbnailsDockWidget->setVisible(false);
    m_exportDockWidget->setVisible(true);
    filterList->setBatchProcessingPossible(false);
    m_statusBarPanel->clear();
    if (m_optionsFrameLayout->indexOf(m_pdfView->optionsWidget()) == -1) {
      removeFilterOptionsWidget();
      m_optionsFrameLayout->addWidget(m_pdfView->optionsWidget());
    }
    if (m_exportPanelLayout->indexOf(m_pdfView->rightPanelWidget()) == -1) {
      removeWidgetsFromLayout(m_exportPanelLayout);
      m_exportPanelLayout->addWidget(m_pdfView->rightPanelWidget());
    }
    if (!m_exportDockInitialWidthApplied && !m_exportDockWidget->isFloating()) {
      QTimer::singleShot(0, this, [this]() {
        if (!m_exportDockInitialWidthApplied && m_exportDockWidget->isVisible() && !m_exportDockWidget->isFloating()) {
          m_exportDockInitialWidthApplied = true;
          const int referenceWidth = (m_thumbnailsDockInitialWidthApplied && (thumbnailsDockWidget->width() > 0))
                                         ? thumbnailsDockWidget->width()
                                         : filterDockWidget->minimumWidth();
          const int targetWidth = std::max(m_exportDockWidget->minimumWidth(), referenceWidth);
          resizeDocks({m_exportDockWidget}, {targetWidth}, Qt::Horizontal);
        }
      });
    }
    if (m_imageFrameLayout->indexOf(m_pdfView.get()) == -1) {
      setImageWidget(m_pdfView.get(), KEEP_OWNERSHIP);
    }
  } else {
    setDockWidgetsVisible(true);
    if (!m_thumbnailsDockInitialWidthApplied && !thumbnailsDockWidget->isFloating()) {
      QTimer::singleShot(0, this, [this]() {
        if (!m_thumbnailsDockInitialWidthApplied && thumbnailsDockWidget->isVisible()
            && !thumbnailsDockWidget->isFloating()) {
          m_thumbnailsDockInitialWidthApplied = true;
          const int targetWidth = std::max(filterDockWidget->minimumWidth(), thumbnailsDockWidget->sizeHint().width());
          resizeDocks({thumbnailsDockWidget}, {targetWidth}, Qt::Horizontal);
        }
      });
    }
    const PageInfo page(m_thumbSequence->selectionLeader());
    if (page.isNull()) {
      // E.g. a project without images.
      filterList->setBatchProcessingPossible(false);
      removeImageWidget();
      removeFilterOptionsWidget();
      m_statusBarPanel->clear();
    } else {
      // Note that loadPageInteractive may reset it to false.
      filterList->setBatchProcessingPossible(true);
      PageSequence pageSequence = m_thumbSequence->toPageSequence();
      if (pageSequence.numPages() > 0) {
        m_statusBarPanel->updatePage(pageSequence.pageNo(page.id()) + 1, pageSequence.numPages(), page.id());
      }
      loadPageInteractive(page);
    }
  }
}

bool MainWindow::checkReadyForOutput(const PageId* ignore) const {
  return m_stages->pageLayoutFilter()->checkReadyForOutput(*m_pages, ignore);
}

void MainWindow::loadPageInteractive(const PageInfo& page) {
  assert(!isBatchProcessingInProgress());

  m_interactiveQueue->cancelAndClear();

  if (isOutputFilter() && !checkReadyForOutput(&page.id())) {
    filterList->setBatchProcessingPossible(false);

    const QString errText(
        tr("Output is not yet possible, as the final size"
           " of pages is not yet known.\nTo determine it,"
           " run batch processing in the step \"Select Content\" or"
           " \"Margins\"."));

    removeFilterOptionsWidget();
    setImageWidget(new ErrorWidget(errText), TRANSFER_OWNERSHIP);
    return;
  }

  m_stages->loadDefaultSettings(page);

  if (m_imageFrameLayout->indexOf(m_processingIndicationWidget.get()) != -1) {
    m_processingIndicationWidget->processingRestartedEffect();
  }
  bool currentWidgetIsImage = (WidgetUtils::castOrFindChild<ImageViewBase*>(m_imageFrameLayout->widget(0)) != nullptr);
  setImageWidget(m_processingIndicationWidget.get(), KEEP_OWNERSHIP, nullptr, currentWidgetIsImage);
  m_filterUis->preUpdateUI(m_curFilter, this, page);

  assert(m_thumbnailCache);

  // Again, as the options panel updated by preUpdateUI() may have requested a reload meanwhile.
  m_interactiveQueue->cancelAndClear();
  m_interactiveQueue->addProcessingTask(page, createCompositeTask(page, m_curFilter, false, m_debug));
  const BackgroundTaskPtr task(m_interactiveQueue->takeForProcessing());
  m_interactiveTasks.emplace(task, page.imageId());
  m_workerThreadPool->submitTask(task);
}  // MainWindow::loadPageInteractive

void MainWindow::updateWindowTitle() {
  const QString version(QString::fromUtf8(VERSION));
  if (m_projectFile.isEmpty()) {
    setWindowTitle(tr("ScanTailor OCR %2 [%1-bit]").arg(sizeof(void*) * 8).arg(version));
  } else {
    const QString projectName = QFileInfo(m_projectFile).completeBaseName();
    setWindowTitle(tr("%2 – ScanTailor OCR %3 [%1-bit]").arg(sizeof(void*) * 8).arg(projectName).arg(version));
  }
}

bool MainWindow::confirmCancelRunningExport() {
  if (!m_pdfView || !m_pdfView->isRunning()) {
    return true;
  }
  const QMessageBox::StandardButton answer
      = QMessageBox::question(this, tr("Export"), tr("An export is running. Do you want to cancel it?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
  if (answer != QMessageBox::Yes) {
    return false;
  }
  m_pdfView->cancelAndWait();
  return true;
}

bool MainWindow::promptAndSaveBeforeClose() {
  switch (promptProjectSave()) {
    case SAVE:
      return saveProjectTriggered();
    case DONT_SAVE:
      return true;
    case CANCEL:
      return false;
  }
  return false;
}

bool MainWindow::resolveDirtyProjectBeforeClose() {
  if (m_projectFile.isEmpty()) {
    return promptAndSaveBeforeClose();
  }

  const QFileInfo projectFile(m_projectFile);
  const QFileInfo backupFile(projectFile.absoluteDir(), QString::fromLatin1("Backup.") + projectFile.fileName());
  const QString backupFilePath(backupFile.absoluteFilePath());

  const ProjectWriter writer(m_pages, m_selectedPage, m_outFileNameGen, m_emptyProjectInputDir);
  if (!writer.write(backupFilePath, *m_stages)) {
    // Backup file could not be written???
    QFile::remove(backupFilePath);
    return promptAndSaveBeforeClose();
  }

  if (compareFiles(m_projectFile, backupFilePath)) {
    // The project hasn't really changed.
    QFile::remove(backupFilePath);
    return true;
  }

  switch (promptProjectSave()) {
    case SAVE:
      if (!CoreUtils::overwritingRename(backupFilePath, m_projectFile)) {
        QFile::remove(backupFilePath);  // Otherwise it stays next to the project, and is written again at the next try.
        QMessageBox::warning(
            this, tr("Error"),
            tr("Unable to save the project file \"%1\". Check write permissions and available disk space.")
                .arg(QDir::toNativeSeparators(m_projectFile)));
        return false;
      }
      QFile::remove(backupFilePath);
      return true;
    case DONT_SAVE:
      QFile::remove(backupFilePath);
      return true;
    case CANCEL:
      // The project stays open; the backup would only be left next to it.
      QFile::remove(backupFilePath);
      return false;
  }
  return false;
}

/**
 * \brief Closes the currently project, prompting to save it if necessary.
 *
 * \return true if the project was closed, false if the user cancelled the process.
 */
bool MainWindow::closeProjectInteractive(QString* closedProjectFile) {
  if (!isProjectLoaded()) {
    return true;
  }

  const bool autoSaveWasActive = m_autoSaveTimer.isActive();
  m_autoSaveTimer.stop();
  m_closingPrompt = true;
  bool closed = false;
  const auto promptGuard = qScopeGuard([this, autoSaveWasActive, &closed]() {
    m_closingPrompt = false;
    if (!closed) {
      if (autoSaveWasActive) {
        updateAutoSaveTimer();
      }
      QTimer::singleShot(0, this, [this]() { importDeferredScans(); });
    }
  });

  if (!confirmCancelRunningExport() || !resolveDirtyProjectBeforeClose()) {
    return false;
  }

  if (closedProjectFile != nullptr) {
    *closedProjectFile = m_projectFile;
  }
  closed = true;
  closeProjectWithoutSaving();
  return true;
}  // MainWindow::closeProjectInteractive

void MainWindow::closeProjectWithoutSaving() {
  m_pendingSelectStep = -1;
  switchToNewProject(ProjectSession::createNew(std::make_shared<ProjectPages>(), QString(), QString(),
                                               DefaultParamsProvider::getInstance().getParams()));
}

bool MainWindow::saveProjectWithFeedback(const QString& projectFile) {
  const ProjectWriter writer(m_pages, m_selectedPage, m_outFileNameGen, m_emptyProjectInputDir);
  if (!writer.write(projectFile, *m_stages)) {
    QMessageBox::warning(this, tr("Error"),
                         tr("Unable to save the project file \"%1\". Check write permissions and available disk space.")
                             .arg(QDir::toNativeSeparators(projectFile)));
    return false;
  }
  return true;
}

QString MainWindow::insertFileDialogDir(const ImageId& existing) const {
  if (!existing.isNull()) {
    const QString dir = QFileInfo(existing.filePath()).absolutePath();
    if (!dir.isEmpty()) {
      return dir;
    }
  }
  return m_projectFile.isEmpty() ? QDir::homePath() : QFileInfo(m_projectFile).absolutePath();
}

QStringList MainWindow::selectFilesToInsert(const ImageId& existing) {
  auto dialog = std::make_unique<QFileDialog>(this, tr("Files to Insert"), insertFileDialogDir(existing));
  dialog->setFileMode(QFileDialog::ExistingFiles);
  dialog->setProxyModel(new InsertFileProxyModel(projectImagePathKeys()));
  dialog->setNameFilter(tr("Images not in project (%1)")
                            .arg("*.png *.tiff *.tif *.jpeg *.jpg *.jp2 *.j2k *.j2c *.jpc *.jpf *.jpx *.jph *.jhc"));
  // XXX: Adding individual pages from a multi-page TIFF where
  // some of the pages are already in project is not supported right now.
  if (dialog->exec() != QDialog::Accepted) {
    return {};
  }

  QStringList files(dialog->selectedFiles());
  if (files.empty()) {
    return {};
  }

  // The order of items returned by QFileDialog is platform-dependent,
  // so we enforce our own ordering.
  std::sort(files.begin(), files.end(), SmartFilenameOrdering());

  // I suspect on some platforms it may be possible to select the same file twice,
  // so to be safe, remove duplicates.
  files.erase(std::unique(files.begin(), files.end()), files.end());
  return files;
}

bool MainWindow::loadInsertImageFiles(const QStringList& files, std::vector<ImageFileInfo>* newFiles) {
  std::vector<QString> loadedFiles;
  std::vector<QString> failedFiles;  // Those we failed to read metadata from.
  for (const QString& filePath : files) {
    const QFileInfo fileInfo(filePath);
    ImageFileInfo imageFileInfo(fileInfo, std::vector<ImageMetadata>());

    ImageLoadErrorCapture errorCapture;
    const ImageMetadataLoader::Status status = ImageMetadataLoader::load(
        filePath, [&](const ImageMetadata& metadata) { imageFileInfo.imageInfo().push_back(metadata); });

    if (status == ImageMetadataLoader::LOADED) {
      imageFileInfo.setPartialReads(errorCapture.partialReads());
      newFiles->push_back(imageFileInfo);
      loadedFiles.push_back(fileInfo.absoluteFilePath());
    } else {
      QString failedFile = fileInfo.absoluteFilePath();
      const QStringList reasons = errorCapture.messages();
      if (!reasons.isEmpty()) {
        failedFile += QLatin1String(" (") + reasons.front() + QLatin1Char(')');
      }
      failedFiles.push_back(failedFile);
    }
  }

  if (!failedFiles.empty()) {
    auto errDialog = std::make_unique<LoadFilesStatusDialog>(this);
    errDialog->setLoadedFiles(loadedFiles);
    errDialog->setFailedFiles(failedFiles);
    errDialog->setOkButtonName(QString(" %1 ").arg(tr("Skip failed files")));
    if ((errDialog->exec() != QDialog::Accepted) || loadedFiles.empty()) {
      return false;
    }
  }

  // Check if there is at least one DPI that's not OK.
  if (std::find_if(newFiles->begin(), newFiles->end(), [](const ImageFileInfo& p) { return !p.isDpiOK(); })
      != newFiles->end()) {
    auto dpiDialog = std::make_unique<FixDpiDialog>(*newFiles, this);
    dpiDialog->setWindowModality(Qt::WindowModal);
    if (dpiDialog->exec() != QDialog::Accepted) {
      return false;
    }

    *newFiles = dpiDialog->files();
  }
  return true;
}

/**
 * Note: showInsertFileDialog(BEFORE, ImageId()) is legal and means inserting at the end.
 */
void MainWindow::showInsertFileDialog(BeforeOrAfter beforeOrAfter, const ImageId& existing) {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }
  m_insertingFiles = true;
  const auto insertGuard = qScopeGuard([this]() {
    m_insertingFiles = false;
    importDeferredScans();
  });

  const QStringList files = selectFilesToInsert(existing);
  if (files.isEmpty()) {
    return;
  }

  std::vector<ImageFileInfo> newFiles;
  if (!loadInsertImageFiles(files, &newFiles)) {
    return;
  }

  // Actually insert the new pages, in the order of the file names.
  ImageId insertionPoint(existing);
  for (const ImageFileInfo& file : newFiles) {
    const std::vector<PageInfo> inserted = insertImageFile(file, beforeOrAfter, insertionPoint);
    if ((beforeOrAfter == AFTER) && !inserted.empty()) {
      insertionPoint = inserted.back().imageId();
    }
  }
  if (!newFiles.empty()) {
    if (m_thumbSequence->selectionLeader().isNull()) {
      goToPage(m_thumbSequence->firstPage().id());
    }
    updateAutoImportPanel();
  }
  PartlyAddedFilesMessage::showIfNeeded(this, newFiles);
}  // MainWindow::showInsertFileDialog

std::vector<PageInfo> MainWindow::insertImageFile(const ImageFileInfo& file,
                                                  const BeforeOrAfter beforeOrAfter,
                                                  ImageId existing) {
  std::vector<PageInfo> inserted;
  const auto numImages = static_cast<int>(file.imageInfo().size());
  int imageNum = -1;  // Zero-based image number in a multi-page TIFF.
  for (const ImageMetadata& metadata : file.imageInfo()) {
    ++imageNum;

    const int numSubPages = ProjectPages::adviseNumberOfLogicalPages(metadata, OrthogonalRotation());
    // Numbered like the pages of a new project; counting from 0 here made the first two
    // pages of a multi-page file the same image and lost the last one.
    const ImageId imageId(ImageId::ofImageInFile(file.fileInfo().absoluteFilePath(), numImages, imageNum));
    const ImageInfo imageInfo(imageId, metadata, numSubPages, false, false);
    const std::vector<PageInfo> pages = insertImage(imageInfo, beforeOrAfter, existing);
    inserted.insert(inserted.end(), pages.begin(), pages.end());
    // The next image of a multi-page TIFF follows this one.
    if ((beforeOrAfter == AFTER) && !pages.empty()) {
      existing = pages.back().imageId();
    }
  }
  return inserted;
}

void MainWindow::showRemovePagesDialog(const std::set<PageId>& pages) {
  auto dialog = std::make_unique<QDialog>(this);
  Ui::RemovePagesDialog ui;
  ui.setupUi(dialog.get());
  ui.icon->setPixmap(style()->standardIcon(QStyle::SP_MessageBoxQuestion).pixmap(48, 48));

  ui.text->setText(ui.text->text().arg(pages.size()));

  QPushButton* removeBtn = ui.buttonBox->button(QDialogButtonBox::Ok);
  removeBtn->setText(tr("Remove"));

  dialog->setWindowModality(Qt::WindowModal);
  if (dialog->exec() == QDialog::Accepted) {
    removeFromProject(pages);
    eraseOutputFiles(pages);
    eraseInputThumbnails(pages);
  }
}

/**
 * Note: insertImage(..., BEFORE, ImageId()) is legal and means inserting at the end.
 */
std::vector<PageInfo> MainWindow::insertImage(const ImageInfo& newImage,
                                              BeforeOrAfter beforeOrAfter,
                                              ImageId existing) {
  const std::vector<PageInfo> pages(m_pages->insertImage(newImage, beforeOrAfter, existing, getCurrentView()));
  std::vector<PageInfo> insertionOrder(pages);

  if (beforeOrAfter == BEFORE) {
    // The second one will be inserted first, then the first
    // one will be inserted BEFORE the second one.
    std::reverse(insertionOrder.begin(), insertionOrder.end());
  }

  for (const PageInfo& pageInfo : insertionOrder) {
    m_outFileNameGen.disambiguator()->registerFile(pageInfo.imageId().filePath());
    m_thumbSequence->insert(pageInfo, beforeOrAfter, existing);
    existing = pageInfo.imageId();
  }
  return pages;
}

void MainWindow::setupAutoImport() {
  // Above the options of the step, so it is there even while the project has no pages.
  m_autoImportPanel = new AutoImportPanel(scrollAreaWidgetContents);
  verticalLayout_4->insertWidget(0, m_autoImportPanel);
  m_autoImportPanel->hide();

  const bool hasScanner = ScannerClient::hasAvailableHelpers();
  m_autoImportPanel->setScannerAvailable(hasScanner);
  if (hasScanner) {
    m_scannerPanel = new ScannerPanel(scrollAreaWidgetContents);
    verticalLayout_4->insertWidget(1, m_scannerPanel);
    m_scannerPanel->hide();

    m_scannerClient = std::make_unique<ScannerClient>();
    m_scanShortcut = new QShortcut(QKeySequence(Qt::Key_F5), this);
    m_scanShortcut->setContext(Qt::WindowShortcut);
    connect(m_scanShortcut, &QShortcut::activated, this, &MainWindow::startDirectScan);

    connect(m_scannerPanel, &ScannerPanel::refreshRequested, this, &MainWindow::refreshScannerList);
    connect(m_scannerPanel, &ScannerPanel::sourceSelected, this, [this](const ScannerInfo& source) {
      m_scannerPanel->setBusy(true, tr("Connecting to scanner..."));
      m_scannerClient->openSource(source);
    });
    connect(m_scannerPanel, &ScannerPanel::previewRequested, this, &MainWindow::openScannerPreview);
    connect(m_scannerPanel, &ScannerPanel::scanRequested, this, &MainWindow::startDirectScan);

    connect(m_scannerClient.get(), &ScannerClient::sourcesListed, this,
            [this](const QList<ScannerInfo>& sources, const QString& warning) {
              m_scannerPanel->setBusy(false);
              m_scannerPanel->setSources(sources, warning);
            });
    connect(m_scannerClient.get(), &ScannerClient::sessionOpened, this,
            [this](const ScannerInfo& source, const ScannerCapabilities& caps) {
              m_scannerPanel->setBusy(false);
              m_scannerPanel->setCapabilities(source, caps);
              updateAutoImportPanel();
            });
    connect(m_scannerClient.get(), &ScannerClient::scanProgress, this, [this](const QString& stage) {
      if (!m_directScanInProgress) {
        return;
      }
      if (stage == QLatin1String("started")) {
        m_scannerPanel->setStatusText(tr("Scanning..."));
      } else if (stage == QLatin1String("transferring")) {
        m_scannerPanel->setStatusText(tr("Transferring image..."));
      } else if (stage == QLatin1String("saved")) {
        m_scannerPanel->setStatusText(tr("Importing scan..."));
      }
    });
    connect(m_scannerClient.get(), &ScannerClient::previewFinished, this, [this]() { updateAutoImportPanel(); });
    connect(m_scannerClient.get(), &ScannerClient::scanFinished, this, [this](const QString& path, const ScanAreaMm&) {
      if (!m_directScanInProgress) {
        return;
      }
      m_directScanInProgress = false;
      m_scannerPanel->setBusy(false);
      onDirectScanFinished(path);
      updateAutoImportPanel();
    });
    connect(m_scannerClient.get(), &ScannerClient::errorOccurred, this, [this](const QString& message) {
      m_directScanInProgress = false;
      m_scannerPanel->setBusy(false);
      m_scannerPanel->setStatusText(message, true);
      updateAutoImportPanel();
    });
  }

  m_scanWatcher = std::make_unique<ScanFolderWatcher>();
  connect(m_autoImportPanel, &AutoImportPanel::importToggled, this, &MainWindow::autoImportToggled);
  connect(m_autoImportPanel, &AutoImportPanel::changeDirectoryRequested, this, &MainWindow::changeAutoImportDirectory);
  connect(m_autoImportPanel, &AutoImportPanel::modeChanged, this, &MainWindow::importModeChanged);
  connect(m_scanWatcher.get(), &ScanFolderWatcher::imageReady, this, &MainWindow::scanReady);
  connect(m_scanWatcher.get(), &ScanFolderWatcher::imageFailed, this, &MainWindow::scanFailed);
}

void MainWindow::updateAutoImportPanel() {
  if (!m_autoImportPanel) {
    return;
  }
  const bool visible = isProjectLoaded() && !m_pdfStage && !isBatchProcessingInProgress()
                       && (m_curFilter == m_stages->fixOrientationFilterIdx());
  m_autoImportPanel->setVisible(visible);
  m_autoImportPanel->setImportPossible(!m_projectFile.isEmpty());
  m_autoImportPanel->setImporting(m_scanWatcher->isWatching());
  m_autoImportPanel->setDirectory(m_importDir);
  m_autoImportPanel->setScansWithoutDpi(auto_import_utils::countImagesWithoutDpi(*m_pages));
  m_autoImportPanel->setInsertingPossible(m_pages->numImages() > 0);
  m_autoImportPanel->setMode(m_importMode);
  updateReplaceSelection();

  if (m_scannerPanel) {
    m_scannerPanel->setVisible(visible);
    const bool busy = m_scannerClient && m_scannerClient->isBusy();
    m_scannerPanel->setBusy(busy);
    const bool canDirectScan
        = visible && canImportScansNow() && !m_projectFile.isEmpty() && !m_importDir.isEmpty() && !busy;
    m_scannerPanel->setScanEnabled(canDirectScan);
    if (m_scanShortcut) {
      m_scanShortcut->setEnabled(canDirectScan && m_scannerClient->isSessionOpen());
    }
  }
}

void MainWindow::updateReplaceSelection() {
  if (!m_autoImportPanel) {
    return;
  }
  bool contiguous = false;
  const std::vector<ImageId> images = imagesToReplace(&contiguous);
  m_autoImportPanel->setReplaceSelection(static_cast<int>(images.size()), contiguous);
}

void MainWindow::importModeChanged(const AutoImportPanel::Mode mode) {
  m_insertAnchor.clear();
  if (mode == AutoImportPanel::INSERT_AFTER) {
    const PageInfo selected(m_thumbSequence->selectionLeader());
    if (selected.isNull()) {
      resetImportMode();
      return;
    }
    // The page selected now is the anchor.
    m_insertAnchor.start(selected.imageId().filePath());
  }
  m_importMode = mode;
}

void MainWindow::resetImportMode() {
  m_importMode = AutoImportPanel::APPEND;
  m_insertAnchor.clear();
  if (m_autoImportPanel) {
    m_autoImportPanel->setMode(m_importMode);
  }
}

std::vector<ImageId> MainWindow::imagesToReplace(bool* contiguous) const {
  // Images, not files: a page of a multi-page file is an image of its own.
  std::set<ImageId> selectedImages;
  for (const PageId& page : m_thumbSequence->selectedItems()) {
    selectedImages.insert(page.imageId());
  }

  // The images in the order of the project, each once (both pages of a two-page scan are one
  // image). Not in the order of the thumbnails, which may be sorted by size or the like.
  std::vector<ImageId> images;
  int first = -1;
  int last = -1;
  for (const PageInfo& page : m_pages->toPageSequence(IMAGE_VIEW)) {
    if (selectedImages.count(page.imageId()) != 0) {
      if (first < 0) {
        first = static_cast<int>(images.size());
      }
      last = static_cast<int>(images.size());
    }
    images.push_back(page.imageId());
  }

  std::vector<ImageId> selected;
  if (first >= 0) {
    selected.assign(images.begin() + first, images.begin() + last + 1);
  }
  // Without gaps, all images from the first to the last selected one are selected.
  *contiguous = (selected.size() == selectedImages.size());
  return selected;
}

bool MainWindow::isImageInProject(const QString& filePath) const {
  // REVIEW-NOTE (2026-10): every call collects the paths of all images again -> the work per
  // imported scan grows with the project. Not fixed because it takes milliseconds even for large
  // projects and reads nothing from disk.
  return projectImagePathKeys().contains(imagePathKey(filePath));
}

QString MainWindow::imagePathKey(const QString& filePath) {
  return auto_import_utils::imagePathKey(filePath);
}

QSet<QString> MainWindow::projectImagePathKeys() const {
  return auto_import_utils::projectImagePathKeys(*m_pages);
}

bool MainWindow::renameRetrying(const QString& from, const QString& to) {
  return auto_import_utils::renameRetrying(from, to);
}

ImageFileInfo MainWindow::renameScan(const ImageFileInfo& file, const QString& newName) {
  const QString oldPath = file.fileInfo().absoluteFilePath();
  const QString newPath = file.fileInfo().absoluteDir().absoluteFilePath(newName);
  if (!QFileInfo::exists(newPath)) {
    // Don't take the renamed file for another new scan.
    m_scanWatcher->ignore(newPath);
    // The scanning program may not have closed the file yet.
    if (renameRetrying(oldPath, newPath)) {
      ImageFileInfo renamed(QFileInfo(newPath), file.imageInfo());
      renamed.setPartialReads(file.partialReads());
      return renamed;
    }
  }

  showImportWarning(
      tr("The new scan %1 couldn't be renamed to %2, so it keeps its name.").arg(file.fileInfo().fileName(), newName));
  return file;
}

void MainWindow::showImportWarning(const QString& text) {
  // Not modal, so further scans are still imported.
  auto* box = new QMessageBox(QMessageBox::Warning, tr("Automatic Import"), text, QMessageBox::Ok, this);
  box->setAttribute(Qt::WA_DeleteOnClose);
  box->setWindowModality(Qt::NonModal);
  box->show();
}

void MainWindow::moveReplacedImage(const QString& filePath) {
  const QString dir = scan_insertion::replacedDir(filePath);
  const QString target
      = scan_insertion::replacedFilePath(filePath, [](const QString& path) { return QFileInfo::exists(path); });
  // A background task may still be reading the image.
  if (!QFileInfo(dir).isSymLink() && !QFileInfo(filePath).isSymLink() && QDir().mkpath(dir)
      && renameRetrying(filePath, target)) {
    return;
  }
  showImportWarning(tr("The replaced image %1 couldn't be moved to %2.")
                        .arg(QDir::toNativeSeparators(filePath), QDir::toNativeSeparators(dir)));
}

QString MainWindow::suggestedImportDirectory() const {
  return auto_import_utils::suggestedImportDirectory(*m_pages, m_emptyProjectInputDir);
}

bool MainWindow::startAutoImport(const QString& dir, const bool chooseExistingImages) {
  if (dir.isEmpty() || !QDir(dir).exists()) {
    QMessageBox::warning(this, tr("Automatic Import"),
                         tr("The folder %1 doesn't exist.").arg(QDir::toNativeSeparators(dir)));
    return false;
  }

  if (chooseExistingImages) {
    const QSet<QString> inProject(projectImagePathKeys());
    std::vector<QFileInfo> others;
    const QSet<QString> dirImages = ScanFolderWatcher::imagesIn(dir);
    for (const QString& image : dirImages) {
      if (!inProject.contains(imagePathKey(image))) {
        others.emplace_back(image);
      }
    }

    if (!others.empty()) {
      ProjectFilesDialog dialog(this);
      dialog.chooseExistingImages(dir, others);
      if (dialog.exec() != QDialog::Accepted) {
        return false;
      }
      const std::vector<ImageFileInfo> chosen = dialog.inProjectFiles();
      for (const ImageFileInfo& file : chosen) {
        insertImageFile(file, BEFORE, ImageId());
      }
      if (!chosen.empty()) {
        if (m_thumbSequence->selectionLeader().isNull()) {
          goToPage(m_thumbSequence->firstPage().id());
        }
        saveProjectWithFeedback(m_projectFile);
      }
      PartlyAddedFilesMessage::showIfNeeded(this, chosen);
    }
  }

  m_scanWatcher->start(dir);
  updateAutoImportPanel();
  return true;
}

void MainWindow::stopAutoImport() {
  m_scanWatcher->stop();
}

void MainWindow::autoImportToggled(const bool importing) {
  if (!importing) {
    stopAutoImport();
    resetImportMode();
  } else if (!startAutoImport(m_importDir, true)) {
    m_autoImportPanel->setImporting(false);
  }
}

void MainWindow::changeAutoImportDirectory() {
  const QString dir = QFileDialog::getExistingDirectory(this, tr("Folder for New Scans"), m_importDir);
  if (dir.isEmpty()) {
    return;
  }
  m_importDir = QDir(dir).absolutePath();
  if (m_pages->numImages() == 0) {
    // An empty project keeps the folder in its project file.
    m_emptyProjectInputDir = m_importDir;
  }
  if (m_scanWatcher->isWatching()) {
    stopAutoImport();
    if (!startAutoImport(m_importDir, true)) {
      m_autoImportPanel->setImporting(false);
    }
  }
  updateAutoImportPanel();
}

bool MainWindow::canImportScansNow() const {
  // In the Export step the page list shown there would go stale (a replaced page even
  // loses its output files), so new scans wait until the step is left.
  // While a scan is imported, closing prompts run, files are inserted interactively, or the
  // question about canceling a multi-page selection is open, a nested event loop runs; a scan
  // imported in it would change the project mid-operation.
  return !isBatchProcessingInProgress() && !m_pdfStage && !(m_pdfView && m_pdfView->isRunning()) && !m_importingScan
         && !m_closingPrompt && !m_insertingFiles && !m_thumbSequence->isSelectionQuestionOpen();
}

void MainWindow::scanReady(const ImageFileInfo& file) {
  // Behind the scans that are already waiting, so all of them are imported in the order they arrived.
  m_deferredScans.push_back(file);
  importDeferredScans();
}

void MainWindow::prepareScanInsertion(const ImageFileInfo& scan,
                                      ImageFileInfo* file,
                                      BeforeOrAfter* beforeOrAfter,
                                      ImageId* existing,
                                      std::vector<ImageId>* replacedImages) {
  if (m_importMode == AutoImportPanel::INSERT_AFTER) {
    if (!isImageInProject(m_insertAnchor.anchorFile()) || !isImageInProject(m_insertAnchor.insertAfterFile())) {
      // The page to insert after is gone: add at the end, as the panel shows then.
      resetImportMode();
    } else {
      // Named after the anchor, so it is sorted after it in the folder, too.
      *file
          = renameScan(scan, scan_insertion::prefixedFileName(m_insertAnchor.anchorFile(), scan.fileInfo().fileName()));
      *beforeOrAfter = AFTER;
      *existing = ImageId(m_insertAnchor.insertAfterFile());
    }
    return;
  }

  if (m_importMode == AutoImportPanel::REPLACE) {
    bool contiguous = false;
    const std::vector<ImageId> selected = imagesToReplace(&contiguous);
    if (!contiguous) {
      showImportWarning(tr("Only pages next to each other can be replaced together. The new scan %1 is added at "
                           "the end.")
                            .arg(scan.fileInfo().fileName()));
    } else if (!selected.empty()) {
      *replacedImages = selected;
      // In place of the first of them and named after it.
      *file
          = renameScan(scan, scan_insertion::prefixedFileName(selected.front().filePath(), scan.fileInfo().fileName()));
      *existing = selected.front();  // Inserted before it, then they are removed.
    }
    // Only the next scan replaces pages; see below for what follows.
    resetImportMode();
  }
}

void MainWindow::removeReplacedScanImages(const std::vector<ImageId>& replacedImages,
                                          const std::vector<PageInfo>& insertedPages) {
  const std::set<ImageId> replaced(replacedImages.begin(), replacedImages.end());
  std::set<PageId> replacedPages;
  for (const PageInfo& page : m_pages->toPageSequence(getCurrentView())) {
    if (replaced.count(page.imageId()) != 0) {
      replacedPages.insert(page.id());
    }
  }
  // Their settings go with them, and so do their output files: the new scan has another name.
  removeFromProject(replacedPages);
  eraseOutputFiles(replacedPages);
  eraseInputThumbnails(replacedPages);
  // A file is moved away only once none of its pages is in the project: of a multi-page file,
  // the other pages stay.
  std::set<QString> replacedFiles;
  for (const ImageId& image : replacedImages) {
    replacedFiles.insert(image.filePath());
  }
  for (const QString& replacedFile : replacedFiles) {
    if (!isImageInProject(replacedFile)) {
      moveReplacedImage(replacedFile);
    }
  }

  // Further scans usually belong right after the replaced page: insert them after the new scan.
  if (!insertedPages.empty()) {
    m_importMode = AutoImportPanel::INSERT_AFTER;
    m_insertAnchor.start(insertedPages.front().imageId().filePath());
    m_autoImportPanel->setMode(m_importMode);
  }
}

void MainWindow::importScan(const ImageFileInfo& scan) {
  // It may have been inserted by hand in the meantime.
  if (isImageInProject(scan.fileInfo().absoluteFilePath())) {
    return;
  }
  m_importingScan = true;
  const auto importFinished = qScopeGuard([this]() { m_importingScan = false; });

  ImageFileInfo file(scan);
  BeforeOrAfter beforeOrAfter = BEFORE;
  ImageId existing;  // Null with BEFORE: at the end.
  // The whole images of the selected pages are replaced, both pages of a two-page scan.
  std::vector<ImageId> replacedImages;
  prepareScanInsertion(scan, &file, &beforeOrAfter, &existing, &replacedImages);

  const std::vector<PageInfo> pages = insertImageFile(file, beforeOrAfter, existing);
  if (!pages.empty()) {
    m_insertAnchor.inserted(pages.front().imageId().filePath());
  }

  if (!replacedImages.empty()) {
    removeReplacedScanImages(replacedImages, pages);
  }
  if (!pages.empty() && !m_pdfStage && (m_curFilter == m_stages->fixOrientationFilterIdx())) {
    goToPage(pages.front().id());
    thumbView->ensureVisible(m_thumbSequence->selectionLeaderSceneRect(), 20, 20);
  }
  saveProjectWithFeedback(m_projectFile);
  // E.g. inserting becomes possible with the first page.
  updateAutoImportPanel();
  PartlyAddedFilesMessage::showIfNeeded(this, {file});
}

void MainWindow::importDeferredScans() {
  // One at a time: a scan arriving during an import waits behind the others, and if importing
  // becomes impossible in between, the rest waits.
  while (!m_deferredScans.empty() && canImportScansNow()) {
    const ImageFileInfo file = m_deferredScans.front();
    m_deferredScans.erase(m_deferredScans.begin());
    importScan(file);
  }
}

void MainWindow::scanFailed(const QString& filePath, const QStringList& reasons) {
  QString text = tr("The new image %1 can't be opened and is not imported.").arg(QDir::toNativeSeparators(filePath));
  if (!reasons.isEmpty()) {
    text += QStringLiteral("\n\n") + reasons.join(QLatin1Char('\n'));
  }
  showImportWarning(text);
}

void MainWindow::refreshScannerList() {
  if (!m_scannerPanel || !m_scannerClient || m_scannerClient->isBusy()) {
    return;
  }
  m_scannerPanel->setBusy(true, tr("Searching for scanners..."));
  m_scannerClient->listSources();
}

void MainWindow::openScannerPreview() {
  if (!m_scannerPanel || !m_scannerClient || !m_scannerClient->isSessionOpen() || m_scannerClient->isBusy()) {
    return;
  }
  ScannerPreviewDialog dialog(m_scannerClient.get(), m_scannerPanel->capabilities(), m_scannerPanel->areaMm(), this);
  if (dialog.exec() == QDialog::Accepted) {
    m_scannerPanel->setAreaMm(dialog.selectedAreaMm());
  }
  updateAutoImportPanel();
}

QString MainWindow::nextScanFilePath() const {
  const QDir dir(m_importDir);
  const QSet<QString> inProject(projectImagePathKeys());
  for (int idx = 1;; ++idx) {
    const QString candidate = dir.filePath(QStringLiteral("scan_%1.tif").arg(idx, 4, 10, QLatin1Char('0')));
    if (!QFileInfo::exists(candidate) && !inProject.contains(imagePathKey(candidate))) {
      return candidate;
    }
  }
}

void MainWindow::startDirectScan() {
  if (!canImportScansNow() || m_projectFile.isEmpty() || m_importDir.isEmpty() || !m_scannerPanel || !m_scannerClient
      || !m_scannerClient->isSessionOpen() || m_scannerClient->isBusy()) {
    return;
  }
  if (!QDir().mkpath(m_importDir)) {
    m_scannerPanel->setStatusText(tr("Cannot access the folder %1.").arg(QDir::toNativeSeparators(m_importDir)), true);
    return;
  }

  const QString outPath = nextScanFilePath();
  if (m_scanWatcher && m_scanWatcher->isWatching()) {
    // Prevent the folder watcher from importing the same file a second time.
    m_scanWatcher->ignore(outPath);
  }
  m_directScanInProgress = true;
  m_scannerPanel->setBusy(true, tr("Starting scan..."));
  if (m_scanShortcut) {
    m_scanShortcut->setEnabled(false);
  }
  m_scannerClient->scan(m_scannerPanel->buildScanRequest(outPath));
}

void MainWindow::onDirectScanFinished(const QString& filePath) {
  QStringList loadErrors;
  QStringList partialReads;
  const std::optional<ImageFileInfo> info = ImageFileInfo::load(QFileInfo(filePath), &loadErrors, &partialReads);
  if (!info.has_value()) {
    scanFailed(filePath, loadErrors);
    return;
  }
  if (m_scannerPanel) {
    m_scannerPanel->setStatusText(tr("Imported %1").arg(QFileInfo(filePath).fileName()));
  }
  scanReady(*info);
}

void MainWindow::removeFromProject(const std::set<PageId>& pages) {
  // The selection moves on from the removed pages without the user choosing a page.
  const ScopedIncDec<int> anchorGuard(m_ignoreAnchorSelection);
  m_interactiveQueue->cancelAndRemove(pages);
  if (m_batchQueue) {
    m_batchQueue->cancelAndRemove(pages);
  }

  m_pages->removePages(pages);


  const PageSequence itemsInOrder = m_thumbSequence->toPageSequence();
  std::set<PageId> newSelection;

  bool selectFirstNonDeleted = false;
  if (itemsInOrder.numPages() > 0) {
    // if first page was deleted select first not deleted page
    // otherwise select last not deleted page from beginning
    selectFirstNonDeleted = pages.find(itemsInOrder.pageAt(0).id()) != pages.end();

    PageId lastNonDeleted;
    for (const PageInfo& page : itemsInOrder) {
      const PageId& id = page.id();
      const bool wasDeleted = (pages.find(id) != pages.end());

      if (!wasDeleted) {
        if (selectFirstNonDeleted) {
          m_thumbSequence->setSelection(id);
          newSelection.insert(id);
          break;
        } else {
          lastNonDeleted = id;
        }
      } else if (!selectFirstNonDeleted && !lastNonDeleted.isNull()) {
        m_thumbSequence->setSelection(lastNonDeleted);
        newSelection.insert(lastNonDeleted);
        break;
      }
    }

    m_thumbSequence->removePages(pages);

    if (newSelection.empty()) {
      // fallback to old behaviour
      if (m_thumbSequence->selectionLeader().isNull()) {
        m_thumbSequence->setSelection(m_thumbSequence->firstPage().id());
      }
    }
  }

  // New scans can't be inserted after a removed page.
  if ((m_importMode == AutoImportPanel::INSERT_AFTER)
      && (!isImageInProject(m_insertAnchor.anchorFile()) || !isImageInProject(m_insertAnchor.insertAfterFile()))) {
    resetImportMode();
  }

  updateAutoImportPanel();
  updateMainArea();
}  // MainWindow::removeFromProject

void MainWindow::eraseOutputFiles(const std::set<PageId>& pages) {
  const QStringList dirs(output::Utils::outputFileDirs(m_outFileNameGen.outDir()));
  std::vector<PageId::SubPage> eraseVariations;
  eraseVariations.reserve(3);

  for (const PageId& pageId : pages) {
    eraseVariations.clear();
    switch (pageId.subPage()) {
      case PageId::SINGLE_PAGE:
        eraseVariations.push_back(PageId::SINGLE_PAGE);
        eraseVariations.push_back(PageId::LEFT_PAGE);
        eraseVariations.push_back(PageId::RIGHT_PAGE);
        break;
      case PageId::LEFT_PAGE:
        eraseVariations.push_back(PageId::SINGLE_PAGE);
        eraseVariations.push_back(PageId::LEFT_PAGE);
        break;
      case PageId::RIGHT_PAGE:
        eraseVariations.push_back(PageId::SINGLE_PAGE);
        eraseVariations.push_back(PageId::RIGHT_PAGE);
        break;
    }

    for (PageId::SubPage subpage : eraseVariations) {
      const PageId erasedPage(pageId.imageId(), subpage);
      m_outFileNameGen.removeFiles(erasedPage, dirs);
      if (m_thumbnailCache) {
        m_thumbnailCache->removeThumbnails(ImageId(m_outFileNameGen.filePathFor(erasedPage)));
      }
    }
  }
}

void MainWindow::eraseInputThumbnails(const std::set<PageId>& removedPages) {
  if (!m_thumbnailCache) {
    return;
  }
  std::set<ImageId> imagesInProject;
  for (const PageInfo& pageInfo : m_pages->toPageSequence(IMAGE_VIEW)) {
    imagesInProject.insert(pageInfo.imageId());
  }
  // The thumbnail of an image is still needed while one of its halves is in the project.
  for (const PageId& pageId : removedPages) {
    if (imagesInProject.count(pageId.imageId()) == 0) {
      m_thumbnailCache->removeThumbnails(pageId.imageId());
    }
  }
}

BackgroundTaskPtr MainWindow::createCompositeTask(const PageInfo& page,
                                                  const int lastFilterIdx,
                                                  const bool batch,
                                                  const bool debug) {
  return m_stages->createTask(page, lastFilterIdx, m_thumbnailCache, m_outFileNameGen, m_pages, batch, debug);
}

std::shared_ptr<CompositeCacheDrivenTask> MainWindow::createCompositeCacheDrivenTask(const int lastFilterIdx) {
  return m_stages->createCacheDrivenTask(lastFilterIdx, m_outFileNameGen);
}

PageSelectionAccessor MainWindow::newPageSelectionAccessor() {
  auto provider = std::make_shared<PageSelectionProviderImpl>(this);
  return PageSelectionAccessor(provider);
}

void MainWindow::changeEvent(QEvent* event) {
  if (event != nullptr) {
    // Also for the language: Qt translates its own texts of the window here (e.g. the context menu of the tool bars).
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
      retranslateUi(this);
      m_exportDockWidget->setWindowTitle(tr("Export", "dock title"));
      updateWindowTitle();
      if (m_pdfView && !m_pdfStage && !m_pdfView->isRunning()) {
        // Its texts are set when it's created; it's created again when it's next shown.
        m_pdfView.reset();
      }
    }
  }
}

void MainWindow::setDockWidgetsVisible(bool state) {
  filterDockWidget->setVisible(state);
  thumbnailsDockWidget->setVisible(state);
  m_exportDockWidget->setVisible(false);
}

void MainWindow::scaleThumbnails(int scaleFactor) {
  const double dx = 25.0 * scaleFactor;
  const double dy = 16.0 * scaleFactor;
  const double width = qBound(100.0, m_maxLogicalThumbSize.width() + dx, 1000.0);
  const double height = qBound(64.0, m_maxLogicalThumbSize.height() + dy, 640.0);
  m_maxLogicalThumbSize = QSizeF(width, height);
  if (!m_maxLogicalThumbSizeUpdater.isActive()) {
    m_maxLogicalThumbSizeUpdater.start(350);
  }
  ApplicationSettings::getInstance().setMaxLogicalThumbnailSize(m_maxLogicalThumbSize);
}

void MainWindow::updateMaxLogicalThumbSize() {
  m_thumbSequence->setMaxLogicalThumbSize(m_maxLogicalThumbSize);
  updateThumbViewMinWidth();
  resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);
}

void MainWindow::setupIcons() {
  auto& iconProvider = IconProvider::getInstance();
  focusButton->setIcon(iconProvider.getIcon("eye"));
  prevPageBtn->setIcon(iconProvider.getIcon("triangle-up-arrow"));
  nextPageBtn->setIcon(iconProvider.getIcon("triangle-down-arrow"));
  filterSelectedBtn->setIcon(iconProvider.getIcon("check-mark"));
  gotoPageBtn->setIcon(iconProvider.getIcon("right-pointing"));
  selectionModeBtn->setIcon(iconProvider.getIcon("checkbox-styled"));
  thumbColumnViewBtn->setIcon(iconProvider.getIcon("column-view"));
  pauseSortingBtn->setIcon(iconProvider.getIcon("stop"));
  sortingOrderBtn->setIcon(iconProvider.getIcon("sorting-order"));
  deviationHighlightingBtn->setIcon(iconProvider.getIcon("six-spoked-asterisk"));
  diminishThumbnailsBtn->setIcon(iconProvider.getIcon("diminishing-glass"));
  magnifyThumbnailsBtn->setIcon(iconProvider.getIcon("magnifying-glass"));
}

void MainWindow::execGotoPageDialog() {
  if (isBatchProcessingInProgress() || !isProjectLoaded()) {
    return;
  }

  bool ok;
  const PageSequence pageSequence = m_thumbSequence->toPageSequence();
  if (pageSequence.numPages() == 0) {
    return;
  }
  const PageId selectionLeader = m_thumbSequence->selectionLeader().id();
  int pageNumber
      = QInputDialog::getInt(this, tr("Go to Page"), tr("Enter the page number:"),
                             pageSequence.pageNo(selectionLeader) + 1, 1, (int) (pageSequence.numPages()), 1, &ok);
  if (ok) {
    const PageId& newSelectionLeader = pageSequence.pageAt(pageNumber - 1).id();
    if (selectionLeader != newSelectionLeader) {
      goToPage(newSelectionLeader);
    }
  }
}

void MainWindow::updateThumbnailViewMode() {
  const ThumbnailSequence::ViewMode viewMode
      = (ApplicationSettings::getInstance().isSingleColumnThumbnailDisplayEnabled()) ? ThumbnailSequence::SINGLE_COLUMN
                                                                                     : ThumbnailSequence::MULTI_COLUMN;
  if (m_thumbSequence->getViewMode() != viewMode) {
    m_thumbSequence->setViewMode(viewMode);
  }
}

void MainWindow::updateThumbnailButtons() {
  const ApplicationSettings& settings = ApplicationSettings::getInstance();
  // setChecked() doesn't emit clicked(), so this doesn't write the settings back.
  thumbColumnViewBtn->setChecked(settings.isSingleColumnThumbnailDisplayEnabled());
  deviationHighlightingBtn->setChecked(settings.isHighlightDeviationEnabled());
}

void MainWindow::updateAutoSaveTimer() {
  if (m_autoSaveTimer.remainingTime() <= 0) {
    m_autoSaveTimer.start(60000);
  }
}

PageSequence MainWindow::currentPageSequence() {
  PageSequence pageSequence = m_pages->toPageSequence(getCurrentView());
  if (sortingOrderBtn->isChecked()) {
    std::reverse(pageSequence.begin(), pageSequence.end());
  }
  return pageSequence;
}

void MainWindow::reloadCurrentPage() {
  if (isBatchProcessingInProgress() || !isProjectLoaded())
    return;

  updateMainArea();
}
