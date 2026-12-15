// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_APPLYDIALOGUTILS_H_
#define SCANTAILOR_CORE_APPLYDIALOGUTILS_H_

#include <QDialog>
#include <QDialogButtonBox>

#include "CollapsibleGroupBox.h"
#include "PageScopeGroupBox.h"

class QCheckBox;

namespace core {
// The form owns the controls. Deliver the selection before QDialog emits accepted().
template <typename Form, typename Submit>
void setupApplyDialog(QDialog* dialog,
                      Form& form,
                      const PageId& page,
                      const PageSelectionAccessor& selection,
                      Submit submit) {
  form.setupUi(dialog);
  CollapsibleGroupBox::styleGroupBoxes(dialog);
  form.scopeGroupBox->setPages(page, selection);
  QObject::connect(form.buttonBox, &QDialogButtonBox::accepted, dialog, [dialog, submit] {
    submit();
    dialog->accept();
  });
}

/**
 * Keeps OK disabled while both apply options are unchecked. Such an OK would apply nothing; in
 * Select Content, it would still make the chosen pages be processed again.
 */
void bindOkButtonToApplyOptions(QDialogButtonBox* buttonBox, QCheckBox* firstOption, QCheckBox* secondOption);
}  // namespace core

#endif  // SCANTAILOR_CORE_APPLYDIALOGUTILS_H_
