// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "MainWindow.h"

#include <ApplicationSettings.h>

#include <QApplication>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QSettings>
#include <memory>
#include <utility>

#include "AutoImportController.h"
#include "FilterUiSequence.h"
#include "MainAreaViewHost.h"
#include "NullTaskStatus.h"
#include "PageSequence.h"
#include "ProcessingController.h"
#include "ProjectLifecycleController.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "ScopedIncDec.h"
#include "StageSequence.h"
#include "ThumbnailSequence.h"
#include "filters/fix_orientation/OrientationDetection.h"
#include "filters/output/ColorModeDetection.h"
#include "ui_BatchProcessingLowerPanel.h"

namespace {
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

void MainWindow::startBatchProcessing() {
  startBatchProcessingOf(nullptr, WorkspaceState::BatchPurpose::ProcessPages);
}

void MainWindow::startBatchProcessingOf(const std::set<PageId>* const pages, WorkspaceState::BatchPurpose purpose) {
  if (!m_workspace.canEdit()) {
    return;
  }

  // Use full page sequence in current display order so all pages are processed
  // (fixes batch missing pages when e.g. order is "decreasing deviation" and
  // selection was not at the first page).
  const PageSequence sequence(m_thumbSequence->toPageSequence());
  if (sequence.numPages() == 0) {
    return;  // A project without pages has nothing to process.
  }

  std::vector<std::pair<PageInfo, BackgroundTaskPtr>> tasks;
  for (const PageInfo& page : sequence) {
    if (pages && (pages->find(page.id()) == pages->end())) {
      continue;
    }
    m_workspace.session().stages->loadDefaultSettings(page);
    tasks.emplace_back(page, createCompositeTask(page, m_workspace.filterIndex(), /*batch=*/true, m_debug));
  }

  PageInfo selectedPage;
  if (!m_processing->startBatch(tasks, purpose, &selectedPage)) {
    return;
  }
  focusButton->setChecked(true);
  removeFilterOptionsWidget();
  updateActionStates();

  if (!selectedPage.isNull()) {
    m_thumbSequence->setSelection(selectedPage.id());
  }
  // Display the batch processing screen.
  updateMainArea();
}  // MainWindow::startBatchProcessing

void MainWindow::stopBatchProcessing(MainAreaAction mainArea) {
  if (!m_workspace.inBatch()) {
    return;
  }

  const PageInfo page(m_processing->stopBatch());
  if (!page.isNull()) {
    m_thumbSequence->setSelection(page.id());
  }

  updateActionStates();

  switch (mainArea) {
    case UPDATE_MAIN_AREA:
      updateMainArea();
      break;
    case CLEAR_MAIN_AREA:
      m_mainArea->clear();
      break;
  }

  resetThumbSequence(currentPageOrderProvider());
  m_autoImport->importDeferredScans();
}

void MainWindow::applyFilterResult(const FilterResultPtr& result) {
  if (!m_workspace.inBatch()) {
    if (!result->filter()) {
      // Error loading file. No special action is necessary.
    } else if (result->filter() != m_workspace.currentFilter()) {
      // Error from one of the previous filters.
      // Tasks of a closed project are cancelled before their result arrives, so the filter is one
      // of the current stages; a stale one (-1) must not become the current filter.
      const int idx = m_workspace.session().stages->findFilter(result->filter());
      if (idx >= 0) {
        m_workspace.selectFilter(idx);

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
  m_projectLifecycle->updateAutoSaveTimer();
}

void MainWindow::finishBatchProcessing() {
  const bool returnToPdf = m_workspace.preparingExport();
  stopBatchProcessing();

  QApplication::alert(this);  // Flash the taskbar entry.
  if (m_checkBeepWhenFinished()) {
    playBatchFinishedSound();
  }

  if (m_workspace.session().selectedPage.get(m_workspace.currentView()) == m_thumbSequence->lastPage().id()) {
    // If batch processing finished at the last page, jump to the first one.
    goFirstPage();
  }
  if (returnToPdf) {
    // Started from the Export step to output the missing pages.
    filterList->selectRow(filterList->pdfRow());
  }
}

std::vector<PageInfo> MainWindow::selectedPageInfos(const std::set<PageId>& pages) const {
  std::vector<PageInfo> todo;
  for (const PageInfo& page : m_thumbSequence->toPageSequence()) {
    if (pages.find(page.id()) != pages.end()) {
      todo.push_back(page);
    }
  }
  return todo;
}

template <typename RunFn>
void MainWindow::runPageDetection(const QString& title,
                                  const QString& label,
                                  const int total,
                                  const int filterIdx,
                                  RunFn&& run) {
  QProgressDialog progress(label, tr("Cancel"), 0, total, this);
  progress.setWindowTitle(title);
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(0);

  // REVIEW-NOTE (2026-11): many or large pages -> the detection runs on the GUI thread. Not fixed because
  // the window only waits for one page at a time: the progress dialog handles events and the cancel button
  // between pages; a worker thread would change how cancelling and progress work.
  const QString summary = run([&progress](const int done) {
    progress.setValue(done);
    return !progress.wasCanceled();
  });
  progress.setValue(total);

  invalidateAllThumbnails();
  if (m_workspace.filterIndex() == filterIdx) {
    reloadRequested();
  }

  QMessageBox::information(this, title, summary);
}

void MainWindow::colorModeDetectionRequested(const std::set<PageId>& pages) {
  if (pages.empty() || !m_workspace.session().isLoaded() || m_workspace.inBatch()) {
    return;
  }

  // Keep a local owning handle on the stages while QProgressDialog processes events.
  const std::shared_ptr<StageSequence> stages = m_workspace.session().stages;
  // The geometry of each page comes from the results of the steps before, as for the thumbnails,
  // so only the source images have to be loaded.
  const std::vector<PageInfo> todo = selectedPageInfos(pages);
  runPageDetection(tr("Detect Color Mode"), tr("Detecting the color mode..."), static_cast<int>(todo.size()),
                   StageSequence::outputFilterIdx(), [&](const auto& onProgress) {
                     const NullTaskStatus status;
                     const output::ColorModeDetection::Result result = output::ColorModeDetection::run(
                         stages->outputFilter(), todo,
                         [stages](const PageInfo& page) { return stages->cachedOutputGeometry(page); },
                         ApplicationSettings::getInstance().getColorDetectionOptions(), status, onProgress);
                     return output::ColorModeDetection::summary(result);
                   });
}

void MainWindow::orientationDetectionRequested(const std::set<PageId>& pages, bool bookRule) {
  if (pages.empty() || !m_workspace.session().isLoaded() || m_workspace.inBatch()) {
    return;
  }

  // With the book rule the detection runs over all images of the project, so the total is the
  // number of images run returns. Without it, only the chosen pages are detected.
  std::vector<PageInfo> allPages;
  if (bookRule) {
    const PageSequence sequence = m_workspace.session().pages->toPageSequence(IMAGE_VIEW);
    for (size_t i = 0; i < sequence.numPages(); ++i) {
      allPages.push_back(sequence.pageAt(i));
    }
  } else {
    allPages = selectedPageInfos(pages);
  }

  const std::shared_ptr<StageSequence> stages = m_workspace.session().stages;
  runPageDetection(tr("Detect Orientation"), tr("Detecting the orientation..."), static_cast<int>(allPages.size()),
                   StageSequence::fixOrientationFilterIdx(), [&](const auto& onProgress) {
                     const NullTaskStatus status;
                     const fix_orientation::OrientationDetection::Result result
                         = fix_orientation::OrientationDetection::run(stages->fixOrientationFilter()->settings(),
                                                                      allPages, pages, bookRule, status, onProgress);
                     if (result.cancelled) {
                       return tr("The detection was canceled. No pages were rotated.");
                     }
                     return fix_orientation::OrientationDetection::summary(
                         result, pages, bookRule, [](const PageId& pageId) { return pageNameForMessages(pageId); });
                   });
}

QString MainWindow::pageNameForMessages(const PageId& pageId) {
  const QString fileName = QFileInfo(pageId.imageId().filePath()).fileName();
  if (!pageId.imageId().isMultiPageFile()) {
    return fileName;
  }
  return ThumbnailSequence::tr("%1 (page %2)").arg(fileName).arg(pageId.imageId().page());
}
