// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_APPLYMARGINSDIALOG_H_
#define SCANTAILOR_PAGE_LAYOUT_APPLYMARGINSDIALOG_H_

#include <QDialog>
#include <set>

#include "ApplyDialogUtils.h"
#include "ui_ApplyMarginsDialog.h"

class PageSelectionAccessor;

namespace page_layout {
class ApplyMarginsDialog : public QDialog, private Ui::ApplyMarginsDialog {
  Q_OBJECT
 public:
  ApplyMarginsDialog(QWidget* parent, const PageId& page, const PageSelectionAccessor& selection) : QDialog(parent) {
    core::setupApplyDialog<Ui::ApplyMarginsDialog>(this, *this, page, selection, [this] {
      emit accepted(scopeGroupBox->pagesToApply(), applyLeftCB->isChecked(), applyRightCB->isChecked(),
                    applyTopCB->isChecked(), applyBottomCB->isChecked());
    });
  }

 signals:

  void accepted(const std::set<PageId>& pages, bool applyLeft, bool applyRight, bool applyTop, bool applyBottom);
};
}  // namespace page_layout
#endif  // ifndef SCANTAILOR_PAGE_LAYOUT_APPLYMARGINSDIALOG_H_
