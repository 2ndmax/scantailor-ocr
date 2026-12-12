// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_APPLYPARAMSDIALOG_H_
#define SCANTAILOR_OUTPUT_APPLYPARAMSDIALOG_H_

#include <QDialog>
#include <set>

#include "ApplyDialogUtils.h"
#include "ui_ApplyParamsDialog.h"

class PageSelectionAccessor;

namespace output {
class ApplyParamsDialog : public QDialog, private Ui::ApplyParamsDialog {
  Q_OBJECT
 public:
  ApplyParamsDialog(QWidget* parent, const PageId& page, const PageSelectionAccessor& selection) : QDialog(parent) {
    core::setupApplyDialog<Ui::ApplyParamsDialog>(this, *this, page, selection, [this] {
      emit accepted(m_thisPageIncluded ? scopeGroupBox->pages() : scopeGroupBox->pagesToApply());
    });
    optionsBox->setVisible(false);
    core::bindOkButtonToApplyOptions(buttonBox, applyColorModeOption, applyOtherSettingsOption);
  }

  void showModeParts() {
    m_modeParts = true;
    optionsBox->setVisible(true);
  }

  bool isColorModeChosen() const { return !m_modeParts || applyColorModeOption->isChecked(); }

  bool isOtherSettingsChosen() const { return !m_modeParts || applyOtherSettingsOption->isChecked(); }

  // Color detection still needs to run for "This page only".
  void setThisPageIncluded(bool included) { m_thisPageIncluded = included; }

 signals:

  void accepted(const std::set<PageId>& pages);

 private:
  bool m_thisPageIncluded = false;
  bool m_modeParts = false;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_APPLYPARAMSDIALOG_H_
