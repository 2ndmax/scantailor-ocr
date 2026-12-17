// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_PROJECTFILESDIALOG_H_
#define SCANTAILOR_APP_PROJECTFILESDIALOG_H_

#include <QDialog>
#include <QFileInfo>
#include <QString>
#include <QTimer>
#include <memory>
#include <vector>

#include "ImageFileInfo.h"
#include "ui_ProjectFilesDialog.h"

class QDir;
class ProjectFilesModel;
class ProjectFilesSortingModel;
class TestAppUiQt;

class ProjectFilesDialog : public QDialog, private Ui::ProjectFilesDialog {
  Q_OBJECT
  friend class TestAppUiQt;

 public:
  explicit ProjectFilesDialog(QWidget* parent = nullptr);

  ~ProjectFilesDialog() override;

  /**
   * Turns the dialog into a choice among \p images, which are in \p dir but not in the
   * project. None of them is chosen at first. The chosen ones are inProjectFiles().
   */
  void chooseExistingImages(const QString& dir, const std::vector<QFileInfo>& images);

  QString inputDirectory() const;

  QString outputDirectory() const;

  QString projectFile() const;

  /** Whether new images in the input directory are to be added to the project. */
  bool isImportingNewScans() const;

  std::vector<ImageFileInfo> inProjectFiles() const;

  void reject() override;

 private slots:

  static QString sanitizePath(const QString& path);

  void inpDirBrowse();

  void outDirBrowse();

  void inpDirEdited(const QString& text);

  void outDirEdited();

  void projectFileBrowse();

  void projectFileEdited();

  void addToProject();

  void removeFromProject();

  void onOK();

 private:
  void setInputDir(const QString& dir, bool autoAddFiles = true);

  void setOutputDir(const QString& dir);

  void setProjectFile(const QString& file);

  /** Asks before overwriting. Returns false if the dialog should stay open. */
  bool checkProjectFile();

  bool validateFolderName(const QDir& folder);

  bool validateFolders(const QDir& inpDir, const QDir& outDir);

  bool ensureOutputFolder(const QDir& outDir);

  void setInputsEnabled(bool enabled);

  void startLoadingMetadata();

  void timerEvent(QTimerEvent* event) override;

  void finishLoadingMetadata();

  void setupIcons();

  std::unique_ptr<ProjectFilesModel> m_offProjectFiles;
  std::unique_ptr<ProjectFilesSortingModel> m_offProjectFilesSorted;
  std::unique_ptr<ProjectFilesModel> m_inProjectFiles;
  std::unique_ptr<ProjectFilesSortingModel> m_inProjectFilesSorted;
  int m_loadTimerId;
  // Shows the progress bar only when loading takes long enough to need it.
  QTimer m_showProgressTimer;
  bool m_metadataLoadFailed;
  bool m_autoOutDir;
  bool m_autoProjectFile;
  bool m_existingImagesMode;
};


#endif  // ifndef SCANTAILOR_APP_PROJECTFILESDIALOG_H_
