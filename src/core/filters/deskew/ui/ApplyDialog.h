// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_APPLYDIALOG_H_
#define SCANTAILOR_DESKEW_APPLYDIALOG_H_

#include <QDialog>
#include <set>

#include "ApplyDialogUtils.h"
#include "ui_ApplyDialog.h"

class PageSelectionAccessor;

namespace deskew {
class ApplyDialog : public QDialog, private Ui::ApplyDialog {
  Q_OBJECT
 public:
  ApplyDialog(QWidget* parent, const PageId& page, const PageSelectionAccessor& selection) : QDialog(parent) {
    core::setupApplyDialog<Ui::ApplyDialog>(this, *this, page, selection, [this] {
      emit appliedTo(scopeGroupBox->pages(), applyDeskewCheckBox->isChecked(), applyObliqueCheckBox->isChecked());
    });
    core::bindOkButtonToApplyOptions(buttonBox, applyDeskewCheckBox, applyObliqueCheckBox);
  }

 signals:

  void appliedTo(const std::set<PageId>& pages, bool applyDeskew, bool applyOblique);
};
}  // namespace deskew
#endif  // ifndef SCANTAILOR_DESKEW_APPLYDIALOG_H_
