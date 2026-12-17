// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ApplyScopeDialog.h"

#include <QBoxLayout>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>

#include "CollapsibleGroupBox.h"
#include "PageScopeGroupBox.h"

ApplyScopeDialog::ApplyScopeDialog(QWidget* parent,
                                   const PageId& page,
                                   const PageSelectionAccessor& selection,
                                   const Config& config)
    : QDialog(parent), m_includeThisPage(config.includeThisPage) {
  setWindowModality(Qt::WindowModal);
  if (!config.title.isEmpty()) {
    setWindowTitle(config.title);
  }

  auto* layout = new QVBoxLayout(this);
  m_scopeGroupBox = new PageScopeGroupBox(this);
  m_scopeGroupBox->setObjectName(QStringLiteral("scopeGroupBox"));
  m_scopeGroupBox->setPages(page, selection);
  layout->addWidget(m_scopeGroupBox);

  if (!config.options.empty()) {
    auto* optionsBox = new QGroupBox(tr("Apply Parameters"), this);
    optionsBox->setObjectName(QStringLiteral("optionsBox"));
    QBoxLayout* optionsLayout = (config.optionsOrientation == Qt::Horizontal)
                                    ? static_cast<QBoxLayout*>(new QHBoxLayout(optionsBox))
                                    : static_cast<QBoxLayout*>(new QVBoxLayout(optionsBox));
    m_options.reserve(config.options.size());
    for (const Option& opt : config.options) {
      auto* checkBox = new QCheckBox(opt.text, optionsBox);
      if (opt.objectName) {
        checkBox->setObjectName(QString::fromLatin1(opt.objectName));
      }
      if (!opt.toolTip.isEmpty()) {
        checkBox->setToolTip(opt.toolTip);
      }
      checkBox->setChecked(opt.checked);
      connect(checkBox, &QCheckBox::toggled, this, &ApplyScopeDialog::updateOkButton);
      optionsLayout->addWidget(checkBox);
      m_options.push_back(checkBox);
    }
    layout->addWidget(optionsBox);
  }

  layout->addStretch(1);

  m_buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, this);
  m_buttonBox->setObjectName(QStringLiteral("buttonBox"));
  layout->addWidget(m_buttonBox);

  CollapsibleGroupBox::styleGroupBoxes(this);
  updateOkButton();

  connect(m_buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(m_buttonBox, &QDialogButtonBox::accepted, this, [this] {
    emit applied(m_includeThisPage ? m_scopeGroupBox->pages() : m_scopeGroupBox->pagesToApply());
    accept();
  });
}

bool ApplyScopeDialog::isOptionChecked(const size_t index) const {
  return (index < m_options.size()) && m_options[index]->isChecked();
}

void ApplyScopeDialog::updateOkButton() {
  if (m_options.empty()) {
    return;
  }
  if (QPushButton* okButton = m_buttonBox->button(QDialogButtonBox::Ok)) {
    const bool anyChecked
        = std::any_of(m_options.begin(), m_options.end(), [](const QCheckBox* cb) { return cb->isChecked(); });
    okButton->setEnabled(anyChecked);
  }
}
