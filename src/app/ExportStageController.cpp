// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportStageController.h"

#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>
#include <QScrollArea>
#include <QStackedLayout>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <utility>

#include "ExportView.h"
#include "MainAreaViewHost.h"
#include "ProjectFiles.h"
#include "StageSequence.h"
#include "WorkspaceState.h"

ExportStageController::ExportStageController(Host host, QObject* parent) : QObject(parent), m_host(std::move(host)) {
  m_dockWidget = new QDockWidget(m_host.dockTitle, m_host.window);
  m_dockWidget->setObjectName(QStringLiteral("exportDockWidget"));
  m_dockWidget->setMinimumWidth(260);
  m_dockWidget->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
  m_dockWidget->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

  auto* dockContents = new QWidget(m_dockWidget);
  auto* dockLayout = new QVBoxLayout(dockContents);
  dockLayout->setContentsMargins(0, 0, 0, 0);
  dockLayout->setSpacing(0);

  auto* scrollArea = new QScrollArea(dockContents);
  scrollArea->setFrameShape(QFrame::NoFrame);
  scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scrollArea->setWidgetResizable(true);

  auto* panelHost = new QWidget;
  m_panelLayout = new QStackedLayout(panelHost);
  scrollArea->setWidget(panelHost);
  dockLayout->addWidget(scrollArea);
  m_dockWidget->setWidget(dockContents);

  m_host.window->addDockWidget(Qt::RightDockWidgetArea, m_dockWidget);
  m_dockWidget->setVisible(false);
}

ExportStageController::~ExportStageController() = default;

bool ExportStageController::isRunning() const {
  return m_view && m_view->isRunning();
}

void ExportStageController::cancelAndWait() {
  if (m_view) {
    m_view->cancelAndWait();
  }
}

void ExportStageController::enter() {
  if (!m_host.workspace.enterExport()) {
    return;
  }
  m_host.setPageNavigationEnabled(false);
  if (!m_view) {
    const ProjectSession& session = m_host.workspace.session();
    m_view = std::make_unique<ExportView>(session.thumbnailCache, session.stages->processingOptions());
    connect(m_view.get(), &ExportView::runningChanged, this,
            [this](const bool running) { m_host.onRunningChanged(running); });
    connect(m_view.get(), &ExportView::projectOptionsChanged, this, [this]() { m_host.onProjectOptionsChanged(); });
    connect(m_view.get(), &ExportView::outputMissingPagesRequested, this,
            &ExportStageController::onOutputMissingPagesRequested);
  }
  // The output files may have changed since the Export step was last shown.
  const ProjectSession& session = m_host.workspace.session();
  const QString projectFile = m_host.projectFile();
  m_view->setDefaultBase(project_files::defaultExportBase(projectFile, session.outFileNameGen.outDir()));
  m_view->setProjectContext(projectFile, session.pages);
  // The files of the pages are analyzed meanwhile.
  QApplication::setOverrideCursor(Qt::WaitCursor);
  auto entries = session.stages->pdfExportPages(*session.pages, session.outFileNameGen);
  QApplication::restoreOverrideCursor();
  m_view->setPages(std::move(entries));
  m_host.updateMainArea();
}

void ExportStageController::leave() {
  if (!m_host.workspace.leaveExport()) {
    return;
  }
  m_host.setPageNavigationEnabled(true);
  // The PDF view and its options are kept, just taken out of the window.
  m_host.removeFilterOptionsWidget();
  MainAreaViewHost::removeWidgetsFromLayout(m_panelLayout);
  m_host.removeImageWidget();
  m_dockWidget->setVisible(false);
  // Scans that arrived in the step. Not right away: the new step is still being set up.
  QTimer::singleShot(0, this, [this]() { m_host.importDeferredScans(); });
}

void ExportStageController::reset() {
  leave();
  m_view.reset();
}

void ExportStageController::hideDock() {
  m_dockWidget->setVisible(false);
}

void ExportStageController::detach() {
  MainAreaViewHost::removeWidgetsFromLayout(m_panelLayout);
}

void ExportStageController::showInWindow() {
  // The PDF view has its own page list, so the thumbnails dock is replaced by the export dock.
  m_host.filterDock->setVisible(true);
  m_host.thumbnailsDock->setVisible(false);
  m_dockWidget->setVisible(true);
  if (m_host.optionsFrameLayout->indexOf(m_view->optionsWidget()) == -1) {
    m_host.removeFilterOptionsWidget();
    m_host.optionsFrameLayout->addWidget(m_view->optionsWidget());
  }
  if (m_panelLayout->indexOf(m_view->rightPanelWidget()) == -1) {
    MainAreaViewHost::removeWidgetsFromLayout(m_panelLayout);
    m_panelLayout->addWidget(m_view->rightPanelWidget());
  }
  if (!m_dockInitialWidthApplied && !m_dockWidget->isFloating()) {
    QTimer::singleShot(0, this, [this]() {
      if (!m_dockInitialWidthApplied && m_dockWidget->isVisible() && !m_dockWidget->isFloating()) {
        m_dockInitialWidthApplied = true;
        const int referenceWidth = (m_host.thumbnailsDockInitialWidthApplied() && (m_host.thumbnailsDock->width() > 0))
                                       ? m_host.thumbnailsDock->width()
                                       : m_host.filterDock->minimumWidth();
        const int targetWidth = std::max(m_dockWidget->minimumWidth(), referenceWidth);
        m_host.window->resizeDocks({m_dockWidget}, {targetWidth}, Qt::Horizontal);
      }
    });
  }
  if (!m_host.mainAreaContains(m_view.get())) {
    m_host.showInMainArea(m_view.get());
  }
}

void ExportStageController::retranslate(const QString& dockTitle) {
  m_dockWidget->setWindowTitle(dockTitle);
  if (m_view && !m_host.workspace.inExport() && !m_view->isRunning()) {
    // Its texts are set when it's created; it's created again when it's next shown.
    m_view.reset();
  }
}

void ExportStageController::onOutputMissingPagesRequested() {
  if (!m_host.workspace.inExport() || !m_view || m_view->isRunning()) {
    return;
  }
  // The pages shown as missing or outdated; their files were inspected when the step was shown.
  const std::set<PageId> missing = m_view->pagesToOutput();
  if (!missing.empty()) {
    m_host.outputMissingPages(missing);
  }
}
