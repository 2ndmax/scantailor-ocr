// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_PROJECTLIFECYCLECONTROLLER_H_
#define SCANTAILOR_APP_PROJECTLIFECYCLECONTROLLER_H_

#include <QObject>
#include <QString>
#include <QTimer>
#include <functional>
#include <memory>

#include "NonCopyable.h"
#include "ProjectLock.h"

class AbstractRelinker;
class ProjectCreationContext;
class ProjectOpeningContext;
class SelectedPage;
class QWidget;
class WorkspaceState;
struct ProjectSession;

/**
 * Manages project file path, file locking, creation, opening, closing, saving, auto-saving,
 * and relinking workflows on behalf of MainWindow.
 */
class ProjectLifecycleController : public QObject {
  DECLARE_NON_COPYABLE(ProjectLifecycleController)
  Q_OBJECT

 public:
  struct Host {
    explicit Host(WorkspaceState& state) : workspace(state) {}

    WorkspaceState& workspace;
    QWidget* parentWindow = nullptr;
    std::function<bool()> isExportRunning;
    std::function<void()> cancelExportAndWait;
    std::function<void(const ProjectSession&, const QString&, const SelectedPage*)> switchToNewProject;
    std::function<void(int)> selectFilterRow;
    std::function<int()> maxFilterRow;
    std::function<void()> updateWindowTitle;
    std::function<void()> updateAutoImportPanel;
    std::function<void(const QString&)> startAutoImportInDir;
    std::function<void()> importDeferredScans;
    std::function<void(const std::shared_ptr<AbstractRelinker>&)> performRelinking;
  };

  explicit ProjectLifecycleController(Host host, QObject* parent = nullptr);

  ~ProjectLifecycleController() override;

  void shutdown();

  const QString& projectFile() const { return m_projectFile; }

  void applyProjectFileLock(const QString& projectFilePath);

  void setSavedProjectFile(const QString& projectFile);

  void updateAutoSaveTimer();

  void stopAutoSaveTimer();

  bool saveProject();

  bool saveProjectAs();

  bool saveProjectWithFeedback(const QString& projectFile);

  void newProject();

  void openProjectDialog();

  void openProject(const QString& projectFile, int selectStep = -1);

  bool closeProjectInteractive(QString* closedProjectFile = nullptr);

  void closeProjectWithoutSaving();

  void showRelinkingDialog();

 public slots:
  void autoSaveProject();

 private slots:
  void newProjectCreated(ProjectCreationContext* context);

  void projectOpened(ProjectOpeningContext* context);

 private:
  enum SavePromptResult { SAVE, DONT_SAVE, CANCEL };

  bool acquireLockWithWarning(ProjectLock& target, const QString& projectFile);

  SavePromptResult promptProjectSave();

  bool confirmCancelRunningExport();

  bool promptAndSaveBeforeClose();

  bool resolveDirtyProjectBeforeClose();

  Host m_host;
  QString m_projectFile;
  ProjectLock m_projectLock;
  ProjectLock m_pendingProjectLock;
  int m_pendingSelectStep = -1;
  QTimer m_autoSaveTimer;
};

#endif  // SCANTAILOR_APP_PROJECTLIFECYCLECONTROLLER_H_
