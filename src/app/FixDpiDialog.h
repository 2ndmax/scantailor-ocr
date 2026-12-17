// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_FIXDPIDIALOG_H_
#define SCANTAILOR_APP_FIXDPIDIALOG_H_

#include <QDialog>
#include <QItemSelection>
#include <QPalette>
#include <QSize>
#include <QString>
#include <memory>
#include <vector>

#include "Dpi.h"
#include "ImageFileInfo.h"
#include "ImageMetadata.h"
#include "ui_FixDpiDialog.h"

enum class FixDpiScope;
class FixDpiTreeModel;
class FixDpiFilterModel;
class TestAppUiQt;

class FixDpiDialog : public QDialog, private Ui::FixDpiDialog {
  Q_OBJECT
  friend class TestAppUiQt;

 public:
  explicit FixDpiDialog(const std::vector<ImageFileInfo>& files, QWidget* parent = nullptr);

  ~FixDpiDialog() override;

  const std::vector<ImageFileInfo>& files() const;

 private slots:

  void needFixingOnlyToggled(bool checked);

  void selectionChanged(const QItemSelection& selection);

  void dpiChosenFromList();

  void dpiValueChanged();

  void applyClicked();

 private:
  /** The images of a selected folder that a resolution goes to: all, or those that need fixing. */
  FixDpiScope scope() const;

  void enableDisableOkButton();

  void updateSummary();

  /** Updates the resolution fields from the items selected in the tree. */
  void updateDpiFromSelection();

  void resetDpiForm();

  void setDpiForm(const Dpi& dpi);

  /** The resolution in the two fields; a field without a number counts as 0. */
  Dpi enteredDpi() const;

  void decorateDpiInputField(QComboBox* field, ImageMetadata::DpiStatus dpiStatus) const;

  std::unique_ptr<FixDpiTreeModel> m_pages;
  std::unique_ptr<FixDpiFilterModel> m_filter;
  /** The resolution of the selected images when they were selected; (0, 0) if none. */
  QSize m_initialDpi;
  /** The pixel sizes of all selected images; the entered resolution is checked against each. */
  std::vector<QSize> m_selectedPixelSizes;
  QPalette m_normalPalette;
  QPalette m_errorPalette;
};


#endif  // ifndef SCANTAILOR_APP_FIXDPIDIALOG_H_
