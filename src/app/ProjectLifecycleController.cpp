// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectLifecycleController.h"

#include <ApplicationSettings.h>

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QScopeGuard>
#include <QSettings>
#include <QTimer>
#include <utility>

#include "DefaultParams.h"
#include "DefaultParamsProvider.h"
#include "PartlyAddedFilesMessage.h"
#include "ProjectCreationContext.h"
#include "ProjectFileDialogs.h"
#include "ProjectFiles.h"
#include "ProjectOpeningContext.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "RecentProjects.h"
#include "RelinkingDialog.h"

ProjectLifecycleController::ProjectLifecycleController(Host host, QObject* parent)
    : QObject(parent), m_host(std::move(host)) {
  m_autoSaveTimer.setSingleShot(true);
  connect(&m_autoSaveTimer, &QTimer::timeout, this, &ProjectLifecycleController::autoSaveProject);
}

ProjectLifecycleController::~ProjectLifecycleController() = default;

void ProjectLifecycleController::shutdown() {
  stopAutoSaveTimer();
  m_pendingProjectLock.release();
  m_projectLock.release();
  if (m_host.parentWindow) {
    for (ProjectOpeningContext* ctx : m_host.parentWindow->findChildren<ProjectOpeningContext*>()) {
      ctx->disconnect(this);
    }
  }
}

void ProjectLifecycleController::applyProjectFileLock(const QString& projectFilePath) {
  m_projectFile = projectFilePath;
  if (m_projectFile.isEmpty()) {
    m_projectLock.release();
    return;
  }
  if (m_pendingProjectLock.holdsLockFor(m_projectFile)) {
    m_projectLock.release();
    m_projectLock = std::move(m_pendingProjectLock);
  } else if (!m_projectLock.holdsLockFor(m_projectFile)) {
    ProjectLock::LockInfo holder;
    if (!m_projectLock.acquire(m_projectFile, &holder)) {
      QMessageBox::warning(m_host.parentWindow, tr("Project Locked"),
                           ProjectLock::formatLockedMessage(m_projectFile, holder));
    }
  }
}

void ProjectLifecycleController::setSavedProjectFile(const QString& projectFile) {
  m_projectFile = projectFile;
  if (m_projectFile.isEmpty()) {
    m_projectLock.release();
  } else if (!m_projectLock.holdsLockFor(m_projectFile)) {
    ProjectLock::LockInfo holder;
    if (!m_projectLock.acquire(m_projectFile, &holder)) {
      QMessageBox::warning(m_host.parentWindow, tr("Project Locked"),
                           ProjectLock::formatLockedMessage(m_projectFile, holder));
    }
  }
  m_host.updateWindowTitle();
  // Importing scans needs a saved project.
  m_host.updateAutoImportPanel();

  project_file_dialogs::rememberSavedProject(m_projectFile);
}

void ProjectLifecycleController::updateAutoSaveTimer() {
  if (m_autoSaveTimer.remainingTime() <= 0) {
    m_autoSaveTimer.start(60000);
  }
}

void ProjectLifecycleController::stopAutoSaveTimer() {
  m_autoSaveTimer.stop();
}

void ProjectLifecycleController::autoSaveProject() {
  if (m_projectFile.isEmpty()) {
    return;
  }
  if (!ApplicationSettings::getInstance().get(ApplicationSettings::AutoSaveProject)) {
    return;
  }

  // REVIEW-NOTE (2026-11): a large project -> the auto-save every minute holds up the window while
  // writing. Not fixed because a background save would need a snapshot of all pages and parameters,
  // which the GUI thread changes, and would report its errors later.
  saveProjectWithFeedback(m_projectFile);
}

bool ProjectLifecycleController::saveProject() {
  if (m_projectFile.isEmpty()) {
    return saveProjectAs();
  }

  if (!saveProjectWithFeedback(m_projectFile)) {
    return false;
  }
  m_host.updateWindowTitle();
  return true;
}

bool ProjectLifecycleController::saveProjectAs() {
  const QString projectFile = project_file_dialogs::askForFileToSave(m_host.parentWindow, m_projectFile);
  if (projectFile.isEmpty()) {
    return false;
  }

  // Fixed without a test: MainWindow is not built into qt_tests; covered by ProjectLock tests in core_tests.
  ProjectLock targetLock;
  if (!m_projectLock.holdsLockFor(projectFile)) {
    ProjectLock::LockInfo holder;
    if (!targetLock.acquire(projectFile, &holder)) {
      QMessageBox::warning(m_host.parentWindow, tr("Project Locked"),
                           ProjectLock::formatLockedMessage(projectFile, holder));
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

bool ProjectLifecycleController::saveProjectWithFeedback(const QString& projectFile) {
  if (!m_host.session()->write(projectFile)) {
    QMessageBox::warning(m_host.parentWindow, tr("Error"),
                         tr("Unable to save the project file \"%1\". Check write permissions and available disk space.")
                             .arg(QDir::toNativeSeparators(projectFile)));
    return false;
  }
  return true;
}

void ProjectLifecycleController::newProject() {
  m_pendingSelectStep = -1;
  if (!closeProjectInteractive()) {
    return;
  }

  // It will delete itself when it's done.
  auto* context = new ProjectCreationContext(m_host.parentWindow);
  connect(context, &ProjectCreationContext::done, this, &ProjectLifecycleController::newProjectCreated);
}

void ProjectLifecycleController::newProjectCreated(ProjectCreationContext* context) {
  // The profile is read once: the new project takes its start values and page order from it.
  const DefaultParams startValues = DefaultParamsProvider::getInstance().getParams();
  m_host.switchToNewProject(
      ProjectSession::createNew(ProjectPages::createNew(context->files(), startValues.pageSplit.pageOrder),
                                context->outDir(), context->inputDir(), startValues),
      QString(), nullptr);
  PartlyAddedFilesMessage::showIfNeeded(m_host.parentWindow, context->files());
  // A new project is saved right away, so it can be opened again even while it is empty.
  if (saveProjectWithFeedback(context->projectFile())) {
    setSavedProjectFile(context->projectFile());
    if (context->isImportingNewScans()) {
      // The images already there were chosen from in the "Project Files" dialog.
      m_host.startAutoImportInDir(QDir(context->inputDir()).absolutePath());
    }
  }
  m_host.updateAutoImportPanel();
}

void ProjectLifecycleController::openProjectDialog() {
  m_pendingSelectStep = -1;
  if (!closeProjectInteractive()) {
    return;
  }

  const QString projectDir(QSettings().value("project/lastDir").toString());
  const QString projectFile(
      QFileDialog::getOpenFileName(m_host.parentWindow, tr("Open Project"), projectDir,
                                   tr("ScanTailor OCR Projects") + " (" + project_files::fileNamePattern() + ')'));
  if (projectFile.isEmpty()) {
    // Cancelled by user.
    return;
  }

  openProject(projectFile);
}

void ProjectLifecycleController::openProject(const QString& projectFile, const int selectStep) {
  m_pendingProjectLock.release();
  if (!projectFile.isEmpty() && !m_projectLock.holdsLockFor(projectFile)) {
    ProjectLock::LockInfo holder;
    ProjectLock pendingLock;
    if (!pendingLock.acquire(projectFile, &holder)) {
      QMessageBox::warning(m_host.parentWindow, tr("Project Locked"),
                           ProjectLock::formatLockedMessage(projectFile, holder));
      return;
    }
    m_pendingProjectLock = std::move(pendingLock);
  }
  m_pendingSelectStep = selectStep;
  auto* context = new ProjectOpeningContext(m_host.parentWindow, projectFile);
  connect(context, &ProjectOpeningContext::done, this, &ProjectLifecycleController::projectOpened);
  connect(context, &QObject::destroyed, this, [this]() {
    m_pendingProjectLock.release();
    m_pendingSelectStep = -1;
  });
  context->proceed();
}

void ProjectLifecycleController::projectOpened(ProjectOpeningContext* context) {
  RecentProjects rp;
  rp.read();
  rp.setMostRecent(context->projectFile());
  rp.write();

  QSettings().setValue("project/lastDir", QFileInfo(context->projectFile()).absolutePath());

  const ProjectSession project
      = ProjectSession::load(*context->projectReader(), DefaultParamsProvider::getInstance().getParams());
  m_host.switchToNewProject(project, context->projectFile(), &project.selectedPage);

  const int selectStep = m_pendingSelectStep;
  m_pendingSelectStep = -1;
  // The rows of the step list: one per filter, and the Export step last.
  if ((selectStep >= 0) && (selectStep <= m_host.maxFilterRow())) {
    m_host.selectFilterRow(selectStep);
  }
}

ProjectLifecycleController::SavePromptResult ProjectLifecycleController::promptProjectSave() {
  QMessageBox msgBox(QMessageBox::Question, tr("Save Project"), tr("Save the project?"),
                     QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, m_host.parentWindow);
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

bool ProjectLifecycleController::confirmCancelRunningExport() {
  if (!m_host.isExportRunning()) {
    return true;
  }
  const QMessageBox::StandardButton answer
      = QMessageBox::question(m_host.parentWindow, tr("Export"), tr("An export is running. Do you want to cancel it?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
  if (answer != QMessageBox::Yes) {
    return false;
  }
  m_host.cancelExportAndWait();
  return true;
}

bool ProjectLifecycleController::promptAndSaveBeforeClose() {
  switch (promptProjectSave()) {
    case SAVE:
      return saveProject();
    case DONT_SAVE:
      return true;
    case CANCEL:
      return false;
  }
  return false;
}

bool ProjectLifecycleController::resolveDirtyProjectBeforeClose() {
  if (!m_projectFile.isEmpty() && m_host.session()->matchesFile(m_projectFile)) {
    // The project hasn't really changed.
    return true;
  }
  return promptAndSaveBeforeClose();
}

bool ProjectLifecycleController::closeProjectInteractive(QString* closedProjectFile) {
  if (!m_host.isProjectLoaded()) {
    return true;
  }

  const bool autoSaveWasActive = m_autoSaveTimer.isActive();
  m_autoSaveTimer.stop();
  *m_host.closingPromptFlag = true;
  bool closed = false;
  const auto promptGuard = qScopeGuard([this, autoSaveWasActive, &closed]() {
    *m_host.closingPromptFlag = false;
    if (!closed) {
      if (autoSaveWasActive) {
        updateAutoSaveTimer();
      }
      QTimer::singleShot(0, this, [this]() { m_host.importDeferredScans(); });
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
}

void ProjectLifecycleController::closeProjectWithoutSaving() {
  m_pendingSelectStep = -1;
  m_host.switchToNewProject(ProjectSession::createEmpty(DefaultParamsProvider::getInstance().getParams()), QString(),
                            nullptr);
}

void ProjectLifecycleController::showRelinkingDialog() {
  if (!m_host.isProjectLoaded()) {
    return;
  }

  auto* dialog = new RelinkingDialog(m_projectFile, m_host.parentWindow);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);

  const ProjectSession* session = m_host.session();
  session->pages->listRelinkablePaths(dialog->pathCollector());
  dialog->pathCollector()(RelinkablePath(session->outFileNameGen.outDir(), RelinkablePath::Dir));

  connect(dialog, &QDialog::accepted, this, [this, dialog]() { m_host.performRelinking(dialog->relinker()); });

  dialog->show();
}
