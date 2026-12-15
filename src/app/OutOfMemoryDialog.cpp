// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutOfMemoryDialog.h"

#include <QDir>
#include <QMessageBox>
#include <utility>

#include "ProjectFileDialogs.h"

OutOfMemoryDialog::OutOfMemoryDialog(QWidget* parent) : QDialog(parent) {
  ui.setupUi(this);

  ui.topLevelStack->setCurrentWidget(ui.mainPage);

  connect(ui.saveProjectBtn, &QAbstractButton::clicked, this, &OutOfMemoryDialog::saveProject);
  connect(ui.saveProjectAsBtn, &QAbstractButton::clicked, this, &OutOfMemoryDialog::saveProjectAs);
  connect(ui.dontSaveBtn, &QAbstractButton::clicked, this, &OutOfMemoryDialog::reject);

  ui.saveProjectBtn->setEnabled(false);
  ui.saveProjectAsBtn->setEnabled(false);
}

void OutOfMemoryDialog::setParams(const QString& projectFile, ProjectSession session) {
  m_projectFile = projectFile;
  m_session = std::move(session);
  // Release cached thumbnail pixmaps immediately under low memory.
  m_session.thumbnailCache.reset();

  const bool canSave = static_cast<bool>(m_session.stages) && static_cast<bool>(m_session.pages);
  ui.saveProjectBtn->setVisible(!projectFile.isEmpty());
  ui.saveProjectBtn->setEnabled(canSave);
  ui.saveProjectAsBtn->setEnabled(canSave);
}

void OutOfMemoryDialog::saveProject() {
  if (m_projectFile.isEmpty()) {
    saveProjectAs();
  } else if (saveProjectWithFeedback(m_projectFile)) {
    showSaveSuccessScreen();
  }
}

void OutOfMemoryDialog::saveProjectAs() {
  const QString projectFile = project_file_dialogs::askForFileToSave(this, m_projectFile);
  if (projectFile.isEmpty()) {
    return;
  }

  if (saveProjectWithFeedback(projectFile)) {
    m_projectFile = projectFile;
    showSaveSuccessScreen();
    project_file_dialogs::rememberSavedProject(m_projectFile);
  }
}

bool OutOfMemoryDialog::saveProjectWithFeedback(const QString& projectFile) {
  if (!m_session.write(projectFile)) {
    QMessageBox::warning(this, tr("Error"),
                         tr("Unable to save the project file \"%1\". Check write permissions and available disk space.")
                             .arg(QDir::toNativeSeparators(projectFile)));
    return false;
  }
  return true;
}

void OutOfMemoryDialog::showSaveSuccessScreen() {
  ui.topLevelStack->setCurrentWidget(ui.saveSuccessPage);
}
