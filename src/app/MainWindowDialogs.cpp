// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "MainWindow.h"

#include <ApplicationSettings.h>

#include <QCoreApplication>
#include <QDialog>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QResource>
#include <cassert>

#include "Application.h"
#include "AutoImportController.h"
#include "DefaultParamsDialog.h"
#include "DefaultParamsProvider.h"
#include "FixDpiDialog.h"
#include "OutOfMemoryDialog.h"
#include "OutOfMemoryHandler.h"
#include "PageSequence.h"
#include "ProfileSettingsXml.h"
#include "ProjectLifecycleController.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "SettingsDialog.h"
#include "StageSequence.h"
#include "ThumbnailPixmapCache.h"
#include "ThumbnailSequence.h"
#include "ui_AboutDialog.h"
#include "version.h"

namespace {
void showModalDialog(QDialog* dialog) {
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  dialog->show();
}

}  // namespace

void MainWindow::fixDpiDialogRequested() {
  if (!m_workspace.canEdit()) {
    return;
  }

  assert(!m_fixDpiDialog);
  m_fixDpiDialog = new FixDpiDialog(m_workspace.session().pages->toImageFileInfo(), this);
  connect(m_fixDpiDialog, &FixDpiDialog::accepted, this, &MainWindow::fixedDpiSubmitted);
  showModalDialog(m_fixDpiDialog);
}

void MainWindow::fixedDpiSubmitted() {
  assert(m_fixDpiDialog);
  assert(m_workspace.session().pages);
  assert(m_thumbSequence);

  const PageInfo selectedPageBefore(m_thumbSequence->selectionLeader());

  m_workspace.session().pages->updateMetadataFrom(m_fixDpiDialog->files());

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
  m_autoImport->updatePanel();
}

void MainWindow::sourceDpiChanged() {
  // Like after the Fix DPI dialog: the processing takes the DPI from the page list.
  m_thumbSequence->reset(currentPageSequence(), ThumbnailSequence::KEEP_SELECTION,
                         m_thumbSequence->pageOrderProvider());
  reloadRequested();
  m_autoImport->updatePanel();
}


void MainWindow::openSettingsDialog() {
  auto* dialog = new SettingsDialog(this);
  connect(dialog, &SettingsDialog::settingsChanged, this, &MainWindow::onSettingsChanged);
  showModalDialog(dialog);
}

void MainWindow::openDefaultParamsDialog() {
  auto* dialog = new DefaultParamsDialog(this);
  const QString startValuesBefore = profileSettingsXml(DefaultParamsProvider::getInstance().getProfile().defaults);
  connect(dialog, &QDialog::accepted, this, [this, startValuesBefore]() { defaultParamsChanged(startValuesBefore); });
  showModalDialog(dialog);
}

void MainWindow::defaultParamsChanged(const QString& startValuesBefore) {
  if (!m_workspace.session().isLoaded()) {
    return;
  }
  const DefaultParams defaults = DefaultParamsProvider::getInstance().getProfile().defaults;
  const QString startValues = profileSettingsXml(defaults);
  // Only asked when the dialog changed them, not each time it's confirmed.
  if ((startValues == startValuesBefore)
      || (startValues == profileSettingsXml(*m_workspace.session().stages->defaultParams()))) {
    return;
  }
  const QMessageBox::StandardButton answer = QMessageBox::question(
      this, tr("Default Parameters"),
      tr("Also use these default parameters for the open project? Pages added to it later start with them. "
         "Otherwise, they only apply to new projects."),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
  if (answer == QMessageBox::Yes) {
    *m_workspace.session().stages->defaultParams() = defaults;
  }
}

void MainWindow::onSettingsChanged(const bool needsRestart) {
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  bool needInvalidate = true;

  static_cast<Application*>(qApp)->installLanguage(settings.get(ApplicationSettings::Language));

  if (m_workspace.session().thumbnailCache) {
    const QSize maxThumbSize = settings.get(ApplicationSettings::ThumbnailQuality);
    if (m_workspace.session().thumbnailCache->getMaxThumbSize() != maxThumbSize) {
      m_workspace.session().thumbnailCache->setMaxThumbSize(maxThumbSize);
    }
  }

  updateThumbnailViewMode();
  // Both settings can also be changed in the Program Settings, not only with these buttons.
  // REVIEW-NOTE (2026-11): the buttons showed the state of the program start until a restart.
  // No regression test because the tests don't create a MainWindow.
  updateThumbnailButtons();

  const QSizeF maxLogicalThumbSize = settings.get(ApplicationSettings::MaxLogicalThumbnailSize);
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
    if (m_workspace.session().isLoaded()) {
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
  // The Export step is no filter: while it is shown, m_workspace.filterIndex() still names the step before it.
  // Fixed without a test: a restart from Export reopened the step before it; no test drives the MainWindow.
  const int step = m_workspace.inExport() ? filterList->pdfRow() : m_workspace.filterIndex();
  if (!m_projectLifecycle->closeProjectInteractive(&projectFile)) {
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

  saveGeometryAndClose();
}

void MainWindow::showAboutDialog() {
  Ui::AboutDialog ui;
  auto* dialog = new QDialog(this);
  ui.setupUi(dialog);
  ui.version->setText(tr("version %1").arg(QString::fromUtf8(VERSION)));

  QResource license(":/GPLv3.html");
  ui.licenseViewer->setHtml(QString::fromUtf8((const char*) license.data(), static_cast<int>(license.size())));

  showModalDialog(dialog);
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

  m_outOfMemoryDialog->setParams(m_projectLifecycle->projectFile(), m_workspace.session());

  m_projectLifecycle->closeProjectWithoutSaving();

  m_outOfMemoryDialog->setAttribute(Qt::WA_DeleteOnClose);
  m_outOfMemoryDialog.release()->show();
}
