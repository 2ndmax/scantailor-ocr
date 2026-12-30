// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "MainWindow.h"

#include <ApplicationSettings.h>
#include <core/gui/IconProvider.h>

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QGraphicsItem>
#include <QHelpEvent>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QResource>
#include <QScrollBar>
#include <QStackedLayout>
#include <QThread>
#include <QTimer>
#include <QToolTip>
#include <QtWidgets/QInputDialog>
#include <memory>
#include <utility>

#include "AbstractRelinker.h"
#include "Application.h"
#include "AutoImportController.h"
#include "AutoImportUtils.h"
#include "BasicImageView.h"
#include "BeforeOrAfter.h"
#include "CoreUtils.h"
#include "DebugImages.h"
#include "DefaultParamsDialog.h"
#include "DefaultParamsProvider.h"
#include "ErrorWidget.h"
#include "ExportStageController.h"
#include "ExportView.h"
#include "FilterOptionsWidget.h"
#include "FilterUiSequence.h"
#include "FixDpiDialog.h"
#include "ImageFileInfo.h"
#include "ImageLoadErrorNotifier.h"
#include "ImageViewBase.h"
#include "MainAreaViewHost.h"
#include "NewOpenProjectPanel.h"
#include "NullTaskStatus.h"
#include "OutOfMemoryDialog.h"
#include "OutOfMemoryHandler.h"
#include "PageOperationsController.h"
#include "PageSelectionAccessor.h"
#include "PageSequence.h"
#include "ProcessingController.h"
#include "ProcessingIndicationWidget.h"
#include "ProfileSettingsXml.h"
#include "ProjectFiles.h"
#include "ProjectLifecycleController.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "ScopedIncDec.h"
#include "SettingsDialog.h"
#include "SkinnedButton.h"
#include "StageSequence.h"
#include "ThumbnailFactory.h"
#include "ThumbnailPixmapCache.h"
#include "WidgetUtils.h"
#include "config.h"
#include "filters/fix_orientation/OrientationDetection.h"
#include "filters/output/ColorModeDetection.h"
#include "filters/output/Filter.h"
#include "ui_AboutDialog.h"
#include "ui_BatchProcessingLowerPanel.h"
#include "version.h"

using namespace core;

namespace {}  // namespace

class MainWindow::PageSelectionProviderImpl : public PageSelectionProvider {
 public:
  explicit PageSelectionProviderImpl(MainWindow* wnd) : m_wnd(wnd) {}

  PageSequence allPages() const override { return m_wnd ? m_wnd->allPages() : PageSequence(); }

  std::set<PageId> selectedPages() const override { return m_wnd ? m_wnd->selectedPages() : std::set<PageId>(); }

 private:
  QPointer<MainWindow> m_wnd;
};


MainWindow::MainWindow()
    : m_filterUis(std::make_shared<FilterUiSequence>(m_workspace.session().stages, newPageSelectionAccessor())),
      m_processing(std::make_unique<ProcessingController>(m_workspace, this)),
      m_outOfMemoryDialog(std::make_unique<OutOfMemoryDialog>()),
      m_ignoreSelectionChanges(0),
      m_ignorePageOrderingChanges(0),
      m_debug(false),
      m_closing(false) {
  ApplicationSettings& settings = ApplicationSettings::getInstance();

  m_maxLogicalThumbSize = settings.get(ApplicationSettings::MaxLogicalThumbnailSize);
  m_deskewHandleDistance = settings.getDeskewHandleDistance();
  const ThumbnailSequence::ViewMode viewMode = settings.get(ApplicationSettings::SingleColumnThumbnailDisplay)
                                                   ? ThumbnailSequence::SINGLE_COLUMN
                                                   : ThumbnailSequence::MULTI_COLUMN;
  m_thumbSequence = std::make_unique<ThumbnailSequence>(m_maxLogicalThumbSize, viewMode);

  setupUi(this);
  setupIcons();

  // Owned by this window.
  new ImageLoadErrorNotifier(this);

  sortOptions->setVisible(false);

  createBatchProcessingWidget();
  m_processingIndicationWidget = std::make_unique<ProcessingIndicationWidget>();

  filterList->setStages(m_workspace.session().stages);
  filterList->selectRow(0);

  setupThumbView();  // Expects m_thumbSequence to be initialized.

  m_debug = actionDebug->isChecked();

  m_mainArea = std::make_unique<MainAreaViewHost>(imageViewFrame);

  m_optionsFrameLayout = new QStackedLayout(filterOptions);
  setupExportStage();
  {
    const QFont normalFont = font();
    QFont boldDockFont = normalFont;
    boldDockFont.setBold(true);
    for (QDockWidget* dock : {filterDockWidget, thumbnailsDockWidget, m_exportStage->dockWidget()}) {
      dock->setFont(boldDockFont);
      if (QWidget* content = dock->widget()) {
        content->setFont(normalFont);
      }
    }
  }
  setupProjectLifecycle();
  setupAutoImport();
  setupPageOperations();

  m_statusBarPanel = new StatusBarPanel;
  QMainWindow::statusBar()->addPermanentWidget(m_statusBarPanel);

  updateThumbnailButtons();
  setupActions();
  setupConnections();

  updateActionStates();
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
  m_sceneItemsPosUpdater.setSingleShot(true);
}

void MainWindow::setupActions() {
  for (QAction* action : navigationActions()) {
    addAction(action);
  }
  for (QAction* action : filterSwitchActions()) {
    addAction(action);
  }
  // Should be enough to save a project.
  OutOfMemoryHandler::instance().allocateEmergencyMemory(3 * 1024 * 1024);
}

void MainWindow::setupConnections() {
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
  connect(actionReloadPage, &QAction::triggered, this, [this]() {
    if (m_workspace.canEdit()) {
      updateMainArea();
    }
  });

  const std::array<QAction*, 6> switchActions = filterSwitchActions();
  for (int idx = 0; idx < int(switchActions.size()); ++idx) {
    connect(switchActions[idx], &QAction::triggered, this, [this, idx]() { filterList->selectRow(idx); });
  }

  connect(filterList->selectionModel(), &QItemSelectionModel::selectionChanged, this,
          &MainWindow::filterSelectionChanged);
  connect(filterList, &StageListView::launchBatchProcessing, this, &MainWindow::startBatchProcessing);

  connect(m_processing.get(), &ProcessingController::resultReady, this, &MainWindow::applyFilterResult);
  connect(m_processing.get(), &ProcessingController::cancelledInteractiveTask, this,
          &MainWindow::invalidateThumbnailsOfImage);
  connect(m_processing.get(), &ProcessingController::batchPageSelected, this,
          [this](const PageInfo& page) { m_thumbSequence->setSelection(page.id()); });
  connect(m_processing.get(), &ProcessingController::batchFinished, this, &MainWindow::finishBatchProcessing);

  connect(m_thumbSequence.get(), &ThumbnailSequence::newSelectionLeader, this, &MainWindow::updateStatusBarForPage);
  connect(m_thumbSequence.get(), &ThumbnailSequence::newSelectionLeader, this, &MainWindow::currentPageChanged);
  connect(m_thumbSequence.get(), &ThumbnailSequence::pageContextMenuRequested, m_pageOps.get(),
          &PageOperationsController::showPageContextMenu);
  connect(m_thumbSequence.get(), &ThumbnailSequence::pastLastPageContextMenuRequested, m_pageOps.get(),
          &PageOperationsController::showPastLastPageContextMenu);
  // Scans that arrived while the question was open; later, as the answer may still be handled.
  connect(m_thumbSequence.get(), &ThumbnailSequence::selectionQuestionClosed, this,
          [this]() { QTimer::singleShot(0, this, [this]() { m_autoImport->importDeferredScans(); }); });
  connect(selectionModeBtn, &QAbstractButton::clicked, m_thumbSequence.get(),
          &ThumbnailSequence::setSelectionModeEnabled);

  connect(thumbView->verticalScrollBar(), &QAbstractSlider::sliderMoved, this, &MainWindow::thumbViewScrolled);
  connect(thumbView->verticalScrollBar(), &QAbstractSlider::valueChanged, this, &MainWindow::thumbViewScrolled);
  connect(focusButton, &QAbstractButton::clicked, this, &MainWindow::thumbViewFocusToggled);
  connect(sortOptions, &QComboBox::currentIndexChanged, this, &MainWindow::pageOrderingChanged);
  connect(thumbColumnViewBtn, &QToolButton::clicked, this, [this](bool checked) {
    ApplicationSettings::getInstance().set(ApplicationSettings::SingleColumnThumbnailDisplay, checked);
    updateThumbnailViewMode();
    m_thumbSequence->updateSceneItemsPos();
  });
  connect(sortingOrderBtn, &QToolButton::clicked, this,
          [this](bool) { pageOrderingChanged(m_workspace.currentFilter()->selectedPageOrder()); });
  connect(pauseSortingBtn, &QToolButton::toggled, this, [this](bool) {
    if (!m_workspace.session().isLoaded()) {
      return;
    }
    resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);
  });
  connect(deviationHighlightingBtn, &QToolButton::clicked, this, [this](bool checked) {
    ApplicationSettings::getInstance().set(ApplicationSettings::HighlightDeviation, checked);
    m_thumbSequence->invalidateAllThumbnails();
  });

  connect(actionFixDpi, &QAction::triggered, this, &MainWindow::fixDpiDialogRequested);
  connect(actionRelinking, &QAction::triggered, m_projectLifecycle.get(),
          &ProjectLifecycleController::showRelinkingDialog);
#ifdef ENABLE_DEBUG_FEATURES
  connect(actionDebug, &QAction::toggled, this, [this](const bool enabled) { m_debug = enabled; });
#else
  actionDebug->setVisible(false);
#endif

  connect(actionSettings, &QAction::triggered, this, &MainWindow::openSettingsDialog);
  connect(actionDefaults, &QAction::triggered, this, &MainWindow::openDefaultParamsDialog);

  connect(actionNewProject, &QAction::triggered, m_projectLifecycle.get(), &ProjectLifecycleController::newProject);
  connect(actionOpenProject, &QAction::triggered, m_projectLifecycle.get(),
          &ProjectLifecycleController::openProjectDialog);
  connect(actionSaveProject, &QAction::triggered, m_projectLifecycle.get(), &ProjectLifecycleController::saveProject);
  connect(actionSaveProjectAs, &QAction::triggered, m_projectLifecycle.get(),
          &ProjectLifecycleController::saveProjectAs);
  connect(actionCloseProject, &QAction::triggered, this, [this]() { m_projectLifecycle->closeProjectInteractive(); });
  connect(actionQuit, &QAction::triggered, this, &MainWindow::close);

  connect(&m_maxLogicalThumbSizeUpdater, &QTimer::timeout, this, &MainWindow::updateMaxLogicalThumbSize);
  connect(&m_sceneItemsPosUpdater, &QTimer::timeout, m_thumbSequence.get(), &ThumbnailSequence::updateSceneItemsPos);
}

MainWindow::~MainWindow() {
  // Scene destruction resets the scroll bar after the selected thumbnail has been deleted.
  // Don't let thumbViewScrolled() query that selection during teardown.
  thumbView->verticalScrollBar()->disconnect(this);
  // Waits for an image still being loaded.
  if (m_autoImport) {
    m_autoImport->shutdown();
  }
  if (m_processing) {
    m_processing->shutdown();
  }
  if (m_projectLifecycle) {
    m_projectLifecycle->shutdown();
  }

  if (m_mainArea) {
    m_mainArea->detach();
  }
  removeWidgetsFromLayout(m_optionsFrameLayout);
  if (m_exportStage) {
    m_exportStage->detach();
  }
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
  m_processing->cancelInteractive();
  // The PDF page selection belongs to the project.
  m_exportStage->reset();

  // Importing new scans is always off in a project just opened.
  m_autoImport->stopWatchingAndClear();

  if (m_workspace.session().pages) {
    disconnect(m_workspace.session().pages.get(), nullptr, this, nullptr);
  }
  m_workspace.replaceProject(project, selectedPage);

  m_projectLifecycle->applyProjectFileLock(projectFilePath);
  // Changes to the page list (inserting, removing, splitting pages) should
  // trigger the auto-save just like switching pages does. The signal may
  // come from a worker thread, the connection is queued then.
  connect(m_workspace.session().pages.get(), &ProjectPages::modified, m_projectLifecycle.get(),
          &ProjectLifecycleController::updateAutoSaveTimer);
  connect(m_workspace.session().pages.get(), &ProjectPages::layoutDirectionChanged, this,
          &MainWindow::pageOrderChanged);

  m_filterUis = std::make_shared<FilterUiSequence>(m_workspace.session().stages, newPageSelectionAccessor());

  // Connect the filter list model to the view and select
  // the first item.
  {
    ScopedIncDec<int> guard(m_ignoreSelectionChanges);
    filterList->setStages(m_workspace.session().stages);
    filterList->selectRow(0);
    // Setting a data model also implicitly sets a new
    // selection model, so we have to reconnect to it.
    connect(filterList->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &MainWindow::filterSelectionChanged);
  }

  updateSortOptions();

  resetThumbSequence(currentPageOrderProvider());

  m_autoImport->setImportDir(auto_import_utils::suggestedImportDirectory(*m_workspace.session().pages,
                                                                         m_workspace.session().emptyProjectInputDir));

  removeFilterOptionsWidget();
  updateActionStates();
  updateWindowTitle();
  updateMainArea();

  // Offer relinking right away, like fixing the DPI when adding images without it.
  if (project_files::needsRelinking(*m_workspace.session().pages, m_workspace.session().outFileNameGen.outDir())) {
    m_projectLifecycle->showRelinkingDialog();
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
  connect(nop, &NewOpenProjectPanel::newProject, m_projectLifecycle.get(), &ProjectLifecycleController::newProject,
          Qt::QueuedConnection);
  connect(nop, &NewOpenProjectPanel::openProject, m_projectLifecycle.get(),
          &ProjectLifecycleController::openProjectDialog, Qt::QueuedConnection);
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
  return QMainWindow::eventFilter(obj, ev);
}

void MainWindow::closeEvent(QCloseEvent* const event) {
  if (m_closing) {
    event->accept();
  } else {
    event->ignore();
    startTimer(0);
  }
}

void MainWindow::saveGeometryAndClose() {
  m_closing = true;
  QSettings settings;
  settings.setValue("mainWindow/maximized", isMaximized());
  if (!isMaximized()) {
    settings.setValue("mainWindow/nonMaximizedGeometry", saveGeometry());
  }
  close();
}

void MainWindow::timerEvent(QTimerEvent* const event) {
  // We only use the timer event for delayed closing of the window.
  killTimer(event->timerId());

  if (m_projectLifecycle->closeProjectInteractive()) {
    saveGeometryAndClose();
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

  const std::shared_ptr<AbstractFilter> filter(m_workspace.currentFilter());
  std::shared_ptr<const PageOrderProvider> currentOrderProvider = filter->pageOrderOptions()[idx].provider();
  return (currentOrderProvider && sortingOrderBtn->isChecked()) ? currentOrderProvider->reversed()
                                                                : currentOrderProvider;
}

void MainWindow::updateSortOptions() {
  const ScopedIncDec<int> guard(m_ignorePageOrderingChanges);

  const std::shared_ptr<AbstractFilter> filter(m_workspace.currentFilter());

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
  if (m_workspace.session().thumbnailCache) {
    m_thumbSequence->setThumbnailFactory(std::make_shared<ThumbnailFactory>(
        m_workspace.session().thumbnailCache, m_maxLogicalThumbSize, m_workspace.filterIndex(),
        m_workspace.session().outFileNameGen, m_filterUis));
  }

  m_thumbSequence->reset(currentPageSequence(), selectionAction, pageOrderProvider);

  if (!m_workspace.session().thumbnailCache) {
    // Empty project.
    assert(m_workspace.session().pages->numImages() == 0);
    m_thumbSequence->setThumbnailFactory(nullptr);
  }

  if (selectionAction != ThumbnailSequence::KEEP_SELECTION) {
    const PageId page(m_workspace.session().selectedPage.get(m_workspace.currentView()));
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
  if (m_workspace.inBatch() || m_workspace.inExport()) {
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

void MainWindow::setImageWidget(QWidget* widget, const Ownership ownership, DebugImages* debugImages, bool overlay) {
  if ((m_workspace.inBatch() && (widget != m_batchProcessingWidget.get()))
      || (m_workspace.inExport() && (widget != m_exportStage->view()))) {
    if (ownership == TRANSFER_OWNERSHIP) {
      delete widget;
    }
    return;
  }

  m_mainArea->setWidget(widget, ownership == TRANSFER_OWNERSHIP, debugImages, overlay);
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
  return makeCommand<void>([controller = QPointer<ProjectLifecycleController>(m_projectLifecycle.get())]() {
    if (auto* const target = controller.data()) {
      target->showRelinkingDialog();
    }
  });
}

void MainWindow::performRelinking(const std::shared_ptr<AbstractRelinker>& relinker) {
  assert(relinker);

  if (!m_workspace.session().isLoaded()) {
    return;
  }

  m_workspace.session().performRelinking(*relinker, true);
  resetThumbSequence(currentPageOrderProvider());
  m_workspace.session().selectedPage.set(m_thumbSequence->selectionLeader().id(), m_workspace.currentView());

  reloadRequested();
  // ProjectPages doesn't report relinking as a modification.
  m_projectLifecycle->updateAutoSaveTimer();
}

void MainWindow::goFirstPage() {
  goToPage(m_thumbSequence->firstPage().id());
}

void MainWindow::goLastPage() {
  goToPage(m_thumbSequence->lastPage().id());
}

void MainWindow::goNextPage() {
  goToPage(m_thumbSequence->nextPage(m_thumbSequence->selectionLeader().id()).id());
}

void MainWindow::goPrevPage() {
  goToPage(m_thumbSequence->prevPage(m_thumbSequence->selectionLeader().id()).id());
}

void MainWindow::goNextSelectedPage() {
  goToPage(m_thumbSequence->nextSelectedPage(m_thumbSequence->selectionLeader().id()).id(),
           ThumbnailSequence::KEEP_SELECTION);
}

void MainWindow::goPrevSelectedPage() {
  goToPage(m_thumbSequence->prevSelectedPage(m_thumbSequence->selectionLeader().id()).id(),
           ThumbnailSequence::KEEP_SELECTION);
}

void MainWindow::goToPage(const PageId& pageId, const ThumbnailSequence::SelectionAction selectionAction) {
  if (!m_workspace.canEdit() || pageId.isNull()) {
    return;
  }
  // Do not toggle Follow page here (issue #51): keyboard navigation used to force it on while mouse
  // selection did not. Batch processing and similar flows set focus explicitly where needed.

  m_thumbSequence->setSelection(pageId, selectionAction);

  // If the page was already selected, it will be reloaded.
  // That's by design.
  updateMainArea();
}

void MainWindow::ensureThumbVisible(const QRectF& rect) {
  constexpr int scrollMargin = 20;  // Keep selected thumbnail away from edge (issue #51).
  thumbView->ensureVisible(rect, scrollMargin, scrollMargin);
}

void MainWindow::updateStatusBarForPage(const PageInfo& pageInfo) {
  const PageSequence pageSequence = m_thumbSequence->toPageSequence();
  if (pageSequence.numPages() > 0) {
    m_statusBarPanel->updatePage(pageSequence.pageNo(pageInfo.id()) + 1, pageSequence.numPages(), pageInfo.id());
  } else {
    m_statusBarPanel->clear();
  }
}

void MainWindow::currentPageChanged(const PageInfo& pageInfo,
                                    const QRectF& thumbRect,
                                    const ThumbnailSequence::SelectionFlags flags) {
  m_workspace.session().selectedPage.set(pageInfo.id(), m_workspace.currentView());
  m_autoImport->onPageSelected(pageInfo.imageId().filePath());

  if ((flags & ThumbnailSequence::SELECTED_BY_USER) || focusButton->isChecked()) {
    if (!(flags & ThumbnailSequence::AVOID_SCROLLING_TO)) {
      ensureThumbVisible(thumbRect);
    }
  }

  if (flags & ThumbnailSequence::SELECTED_BY_USER) {
    if (m_workspace.inBatch()) {
      stopBatchProcessing();
    } else if (!(flags & ThumbnailSequence::REDUNDANT_SELECTION)) {
      // Start loading / processing the newly selected page.
      updateMainArea();
    }
  }

  if ((flags & ThumbnailSequence::SELECTION_CLEARED) && selectionModeBtn->isChecked()) {
    selectionModeBtn->setChecked(false);
  }

  m_projectLifecycle->updateAutoSaveTimer();
}

void MainWindow::pageOrderChanged(const Qt::LayoutDirection dir) {
  m_workspace.session().setLayoutDirection(dir, true);
  resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);
  invalidateAllThumbnails();
}

void MainWindow::thumbViewFocusToggled(const bool checked) {
  const QRectF rect(m_thumbSequence->selectionLeaderSceneRect());
  if (rect.isNull()) {
    // No selected items.
    return;
  }

  if (checked) {
    ensureThumbVisible(rect);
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

  if (selected.empty() || m_workspace.inBatch()) {
    return;
  }

  m_processing->cancelAll();

  if (selected.front().top() == filterList->pdfRow()) {
    m_exportStage->enter();
    return;
  }
  // Coming back from the PDF, m_workspace.filterIndex() is still the filter shown before it.
  m_exportStage->leave();

  const int previous = m_workspace.filterIndex();
  const int next = selected.front().top();
  m_workspace.selectFilter(next);
  const auto crossed = [previous, next](int stage) { return previous <= stage && next > stage; };
  m_workspace.session().stages->filterAt(next)->selected();

  updateSortOptions();

  // Propagate context boxes down the stage list, if necessary.
  if (crossed(StageSequence::selectContentFilterIdx())) {
    // IMPORTANT: this needs to go before resetting thumbnails,
    // because it may affect them.
    if (m_workspace.session().stages) {
      m_workspace.session().stages->propagateContentBoxes();
    }
  }
  // Propagate page orientations (that might have changed) to the "Split Pages" stage.
  if (crossed(StageSequence::fixOrientationFilterIdx())) {
    // IMPORTANT: this needs to go before resetting thumbnails,
    // because it may affect them.
    if (m_workspace.session().isLoaded()) {
      m_workspace.session().stages->propagateOrientations();
    }
  }

  preserveThumbScrollPosition(
      [this]() { resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION); });

  updateMainArea();
}  // MainWindow::filterSelectionChanged

std::array<QAction*, 6> MainWindow::filterSwitchActions() const {
  return {actionSwitchFilter1, actionSwitchFilter2, actionSwitchFilter3,
          actionSwitchFilter4, actionSwitchFilter5, actionSwitchFilter6};
}

std::array<QAction*, 14> MainWindow::navigationActions() const {
  return {actionFirstPage,          actionLastPage,          actionNextPage,         actionPrevPage,
          actionPrevPageQ,          actionNextPageW,         actionNextSelectedPage, actionPrevSelectedPage,
          actionNextSelectedPageW,  actionPrevSelectedPageQ, actionGotoPage,         actionMagnifyThumbnails,
          actionDiminishThumbnails, actionReloadPage};
}

template <typename Fn>
void MainWindow::preserveThumbScrollPosition(Fn&& fn) {
  const int horScrollBarPos = thumbView->horizontalScrollBar()->value();
  const int verScrollBarPos = thumbView->verticalScrollBar()->value();

  fn();

  if (!focusButton->isChecked()) {
    thumbView->horizontalScrollBar()->setValue(horScrollBarPos);
    thumbView->verticalScrollBar()->setValue(verScrollBarPos);
  }
}

void MainWindow::pageOrderingChanged(int idx) {
  if (m_ignorePageOrderingChanges) {
    return;
  }

  preserveThumbScrollPosition([this, idx]() {
    m_workspace.currentFilter()->selectPageOrder(idx);
    m_thumbSequence->reset(currentPageSequence(), ThumbnailSequence::KEEP_SELECTION, currentPageOrderProvider());
  });
}

void MainWindow::reloadRequested() {
  // Start loading / processing the current page.
  updateMainArea();
}

void MainWindow::pdfExportRunningChanged(const bool running) {
  updateActionStates();
  if (!running) {
    // Once the PDF view has finished, too.
    QTimer::singleShot(0, this, [this]() { m_autoImport->importDeferredScans(); });
  }
}

void MainWindow::openProject(const QString& projectFile) {
  m_projectLifecycle->openProject(projectFile, -1);
}

void MainWindow::openProject(const QString& projectFile, const int selectStep) {
  m_projectLifecycle->openProject(projectFile, selectStep);
}

/**
 * Note: the removed widgets are not deleted.
 */
void MainWindow::removeWidgetsFromLayout(QLayout* layout) {
  MainAreaViewHost::removeWidgetsFromLayout(layout);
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

void MainWindow::updateActionStates() {
  const bool loaded = m_workspace.session().isLoaded();
  const bool exporting = m_exportStage->isRunning();
  const bool batch = m_workspace.inBatch();
  filterList->setBatchProcessingInProgress(batch);
  filterList->setEnabled(!batch && !exporting);
  filterList->setPdfRowEnabled(loaded);

  actionSaveProject->setEnabled(loaded);
  actionSaveProjectAs->setEnabled(loaded);
  // Keep the project and its output files stable while the export runs.
  actionFixDpi->setEnabled(loaded && !exporting);
  actionRelinking->setEnabled(loaded && !exporting);
  for (QAction* action : {actionNewProject, actionOpenProject, actionCloseProject}) {
    action->setEnabled(!exporting);
  }
  for (QAction* action : filterSwitchActions()) {
    action->setEnabled(!exporting);
  }
  // Navigation shortcuts would act on hidden thumbnails in the Export step.
  for (QAction* action : navigationActions()) {
    action->setEnabled(!m_workspace.inExport());
  }
}

void MainWindow::updateMainArea() {
  m_autoImport->updatePanel();
  if (!m_workspace.session().isLoaded()) {
    filterList->setBatchProcessingPossible(false);
    setDockWidgetsVisible(false);
    showNewOpenProjectPanel();
    m_statusBarPanel->clear();
  } else if (m_workspace.inBatch()) {
    filterList->setBatchProcessingPossible(false);
    setImageWidget(m_batchProcessingWidget.get(), KEEP_OWNERSHIP);
  } else if (m_workspace.inExport()) {
    filterList->setBatchProcessingPossible(false);
    m_statusBarPanel->clear();
    m_exportStage->showInWindow();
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
      m_mainArea->clear();
      removeFilterOptionsWidget();
      m_statusBarPanel->clear();
    } else {
      // Note that loadPageInteractive may reset it to false.
      filterList->setBatchProcessingPossible(true);
      updateStatusBarForPage(page);
      loadPageInteractive(page);
    }
  }
}

void MainWindow::loadPageInteractive(const PageInfo& page) {
  assert(!m_workspace.inBatch());

  m_processing->cancelInteractive();

  const bool readyForOutput
      = m_workspace.session().stages->pageLayoutFilter()->checkReadyForOutput(*m_workspace.session().pages, &page.id());
  if (m_workspace.filterIndex() == StageSequence::outputFilterIdx() && !readyForOutput) {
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

  m_workspace.session().stages->loadDefaultSettings(page);

  if (m_mainArea->contains(m_processingIndicationWidget.get())) {
    m_processingIndicationWidget->processingRestartedEffect();
  }
  const bool currentWidgetIsImage = m_mainArea->hasImageView();
  setImageWidget(m_processingIndicationWidget.get(), KEEP_OWNERSHIP, nullptr, currentWidgetIsImage);
  m_filterUis->preUpdateUI(m_workspace.filterIndex(), this, page);

  assert(m_workspace.session().thumbnailCache);

  // Again, as the options panel updated by preUpdateUI() may have requested a reload meanwhile.
  m_processing->submitInteractive(page, createCompositeTask(page, m_workspace.filterIndex(), false, m_debug));
}  // MainWindow::loadPageInteractive

void MainWindow::updateWindowTitle() {
  const QString version(QString::fromUtf8(VERSION));
  const QString& projectFile = m_projectLifecycle->projectFile();
  if (projectFile.isEmpty()) {
    setWindowTitle(tr("ScanTailor OCR %2 [%1-bit]").arg(sizeof(void*) * 8).arg(version));
  } else {
    const QString projectName = QFileInfo(projectFile).completeBaseName();
    setWindowTitle(tr("%2 – ScanTailor OCR %3 [%1-bit]").arg(sizeof(void*) * 8).arg(projectName, version));
  }
}

void MainWindow::setupProjectLifecycle() {
  ProjectLifecycleController::Host host{m_workspace};
  host.parentWindow = this;
  host.isExportRunning = [this]() { return m_exportStage->isRunning(); };
  host.cancelExportAndWait = [this]() { m_exportStage->cancelAndWait(); };
  host.switchToNewProject
      = [this](const ProjectSession& project, const QString& projectFilePath, const SelectedPage* selectedPage) {
          switchToNewProject(project, projectFilePath, selectedPage);
        };
  host.selectFilterRow = [this](const int row) { filterList->selectRow(row); };
  host.maxFilterRow = [this]() { return filterList->pdfRow(); };
  host.updateWindowTitle = [this]() { updateWindowTitle(); };
  host.updateAutoImportPanel = [this]() { m_autoImport->updatePanel(); };
  host.startAutoImportInDir = [this](const QString& dir) {
    m_autoImport->setImportDir(dir);
    m_autoImport->startAutoImport(dir, false);
  };
  host.importDeferredScans = [this]() { m_autoImport->importDeferredScans(); };
  host.performRelinking = [this](const std::shared_ptr<AbstractRelinker>& relinker) { performRelinking(relinker); };

  m_projectLifecycle = std::make_unique<ProjectLifecycleController>(std::move(host), this);
}

void MainWindow::setupExportStage() {
  ExportStageController::Host host{this, m_workspace};
  host.optionsFrameLayout = m_optionsFrameLayout;
  host.filterDock = filterDockWidget;
  host.thumbnailsDock = thumbnailsDockWidget;
  host.dockTitle = tr("Export", "dock title");
  host.projectFile = [this]() { return m_projectLifecycle->projectFile(); };
  host.updateActionStates = [this]() { updateActionStates(); };
  host.updateMainArea = [this]() { updateMainArea(); };
  host.removeFilterOptionsWidget = [this]() { removeFilterOptionsWidget(); };
  host.removeImageWidget = [this]() { m_mainArea->clear(); };
  host.mainAreaContains = [this](const QWidget* widget) { return m_mainArea->contains(widget); };
  host.showInMainArea = [this](QWidget* widget) { setImageWidget(widget, KEEP_OWNERSHIP); };
  host.onRunningChanged = [this](const bool running) { pdfExportRunningChanged(running); };
  host.onProjectOptionsChanged = [this]() { m_projectLifecycle->updateAutoSaveTimer(); };
  host.outputMissingPages = [this](const std::set<PageId>& missing) {
    // Shows the Output step, then processes the missing pages there.
    filterList->selectRow(StageSequence::outputFilterIdx());
    startBatchProcessingOf(&missing, WorkspaceState::BatchPurpose::PrepareExport);
  };
  host.importDeferredScans = [this]() { m_autoImport->importDeferredScans(); };
  host.thumbnailsDockInitialWidthApplied = [this]() { return m_thumbnailsDockInitialWidthApplied; };

  m_exportStage = std::make_unique<ExportStageController>(std::move(host), this);
}

void MainWindow::setupPageOperations() {
  PageOperationsController::Host host{m_workspace, *m_thumbSequence};
  host.parentWindow = this;
  host.thumbView = thumbView;
  host.projectFile = [this]() { return m_projectLifecycle->projectFile(); };
  host.goToPage = [this](const PageId& pageId) { goToPage(pageId); };
  host.cancelPages = [this](const std::set<PageId>& pages) { m_processing->cancelPages(pages); };
  host.onPagesRemoved = [this]() { m_autoImport->onPagesRemoved(); };
  host.updateMainArea = [this]() { updateMainArea(); };
  host.updateAutoImportPanel = [this]() { m_autoImport->updatePanel(); };
  host.importDeferredScans = [this]() { m_autoImport->importDeferredScans(); };

  m_pageOps = std::make_unique<PageOperationsController>(std::move(host), this);
}

void MainWindow::setupAutoImport() {
  AutoImportController::Host host{m_workspace, *m_thumbSequence};
  host.parentWindow = this;
  host.projectFile = [this]() { return m_projectLifecycle->projectFile(); };
  host.insertFiles = [this](const std::vector<ImageFileInfo>& files, BeforeOrAfter beforeOrAfter, ImageId existing) {
    return m_pageOps->insertImageFiles(files, beforeOrAfter, std::move(existing));
  };
  host.removePages = [this](const std::set<PageId>& pages) { m_pageOps->removeFromProject(pages); };
  host.goToPage = [this](const PageId& pageId, const bool ensureVisible) {
    goToPage(pageId);
    if (ensureVisible) {
      ensureThumbVisible(m_thumbSequence->selectionLeaderSceneRect());
    }
  };
  host.saveProject = [this](const QString& projectFile) { m_projectLifecycle->saveProjectWithFeedback(projectFile); };

  m_autoImport
      = std::make_unique<AutoImportController>(scrollAreaWidgetContents, verticalLayout_4, std::move(host), this);
}

BackgroundTaskPtr MainWindow::createCompositeTask(const PageInfo& page,
                                                  const int lastFilterIdx,
                                                  const bool batch,
                                                  const bool debug) {
  return m_workspace.session().stages->createTask(page, lastFilterIdx, m_workspace.session().thumbnailCache,
                                                  m_workspace.session().outFileNameGen, m_workspace.session().pages,
                                                  batch, debug);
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
      m_exportStage->retranslate(tr("Export", "dock title"));
      updateWindowTitle();
    }
  }
}

void MainWindow::setDockWidgetsVisible(bool state) {
  filterDockWidget->setVisible(state);
  thumbnailsDockWidget->setVisible(state);
  m_exportStage->hideDock();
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
  ApplicationSettings::getInstance().set(ApplicationSettings::MaxLogicalThumbnailSize, m_maxLogicalThumbSize);
}

void MainWindow::updateMaxLogicalThumbSize() {
  m_thumbSequence->setMaxLogicalThumbSize(m_maxLogicalThumbSize);
  updateThumbViewMinWidth();
  resetThumbSequence(currentPageOrderProvider(), ThumbnailSequence::KEEP_SELECTION);
}

void MainWindow::setupIcons() {
  auto& iconProvider = IconProvider::getInstance();
  const std::array<std::pair<QAbstractButton*, const char*>, 12> buttons{{
      {focusButton, "eye"},
      {prevPageBtn, "triangle-up-arrow"},
      {nextPageBtn, "triangle-down-arrow"},
      {filterSelectedBtn, "check-mark"},
      {gotoPageBtn, "right-pointing"},
      {selectionModeBtn, "checkbox-styled"},
      {thumbColumnViewBtn, "column-view"},
      {pauseSortingBtn, "stop"},
      {sortingOrderBtn, "sorting-order"},
      {deviationHighlightingBtn, "six-spoked-asterisk"},
      {diminishThumbnailsBtn, "diminishing-glass"},
      {magnifyThumbnailsBtn, "magnifying-glass"},
  }};
  for (const auto& [button, iconName] : buttons) {
    button->setIcon(iconProvider.getIcon(iconName));
  }
}

void MainWindow::execGotoPageDialog() {
  if (!m_workspace.canEdit()) {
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
      = ApplicationSettings::getInstance().get(ApplicationSettings::SingleColumnThumbnailDisplay)
            ? ThumbnailSequence::SINGLE_COLUMN
            : ThumbnailSequence::MULTI_COLUMN;
  if (m_thumbSequence->getViewMode() != viewMode) {
    m_thumbSequence->setViewMode(viewMode);
  }
}

void MainWindow::updateThumbnailButtons() {
  const ApplicationSettings& settings = ApplicationSettings::getInstance();
  // setChecked() doesn't emit clicked(), so this doesn't write the settings back.
  thumbColumnViewBtn->setChecked(settings.get(ApplicationSettings::SingleColumnThumbnailDisplay));
  deviationHighlightingBtn->setChecked(settings.get(ApplicationSettings::HighlightDeviation));
}

PageSequence MainWindow::currentPageSequence() {
  PageSequence pageSequence = m_workspace.session().pages->toPageSequence(m_workspace.currentView());
  if (sortingOrderBtn->isChecked()) {
    std::reverse(pageSequence.begin(), pageSequence.end());
  }
  return pageSequence;
}
