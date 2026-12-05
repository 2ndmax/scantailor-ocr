// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ApplyMarginsDialog.h"

#include "CollapsibleGroupBox.h"
#include "PageSelectionAccessor.h"

namespace page_layout {
ApplyMarginsDialog::ApplyMarginsDialog(QWidget* parent,
                                       const PageId& curPage,
                                       const PageSelectionAccessor& pageSelectionAccessor)
    : QDialog(parent) {
  setupUi(this);
  CollapsibleGroupBox::styleGroupBoxes(this);
  scopeGroupBox->setPages(curPage, pageSelectionAccessor);

  connect(buttonBox, &QDialogButtonBox::accepted, this, &ApplyMarginsDialog::onSubmit);
}

ApplyMarginsDialog::~ApplyMarginsDialog() = default;

void ApplyMarginsDialog::onSubmit() {
  const bool applyLeft = applyLeftCB->isChecked();
  const bool applyRight = applyRightCB->isChecked();
  const bool applyTop = applyTopCB->isChecked();
  const bool applyBottom = applyBottomCB->isChecked();

  // "This page only" is not handled: the options panel has already applied it.
  const std::set<PageId> pages = scopeGroupBox->isThisPageOnly() ? std::set<PageId>() : scopeGroupBox->pages();
  emit accepted(pages, applyLeft, applyRight, applyTop, applyBottom);
  accept();
}
}  // namespace page_layout
