// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FIX_ORIENTATION_APPLYDIALOG_H_
#define SCANTAILOR_FIX_ORIENTATION_APPLYDIALOG_H_

#include <QDialog>
#include <set>

#include "ApplyDialogUtils.h"
#include "ui_ApplyDialog.h"

class PageSelectionAccessor;

namespace fix_orientation {
class ApplyDialog : public QDialog, private Ui::ApplyDialog {
  Q_OBJECT
 public:
  ApplyDialog(QWidget* parent, const PageId& page, const PageSelectionAccessor& selection) : QDialog(parent) {
    core::setupApplyDialog<Ui::ApplyDialog>(this, *this, page, selection, [this] {
      if (!scopeGroupBox->isThisPageOnly()) {
        emit appliedTo(scopeGroupBox->pages(), applyRotationCheckBox->isChecked(), applyTrimCheckBox->isChecked());
      }
    });
    core::bindOkButtonToApplyOptions(buttonBox, applyRotationCheckBox, applyTrimCheckBox);
  }

 signals:

  void appliedTo(const std::set<PageId>& pages, bool applyRotation, bool applyTrim);
};
}  // namespace fix_orientation
#endif  // ifndef SCANTAILOR_FIX_ORIENTATION_APPLYDIALOG_H_
