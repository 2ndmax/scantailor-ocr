// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_OUTOFMEMORYDIALOG_H_
#define SCANTAILOR_APP_OUTOFMEMORYDIALOG_H_

#include <QDialog>
#include <QString>

#include "ProjectSession.h"
#include "ui_OutOfMemoryDialog.h"

class OutOfMemoryDialog : public QDialog {
  Q_OBJECT
 public:
  explicit OutOfMemoryDialog(QWidget* parent = nullptr);

  void setParams(const QString& projectFile, ProjectSession session);

 private slots:

  void saveProject();

  void saveProjectAs();

 private:
  bool saveProjectWithFeedback(const QString& projectFile);

  void showSaveSuccessScreen();

  Ui::OutOfMemoryDialog ui;
  QString m_projectFile;
  ProjectSession m_session;
};


#endif  // ifndef SCANTAILOR_APP_OUTOFMEMORYDIALOG_H_
