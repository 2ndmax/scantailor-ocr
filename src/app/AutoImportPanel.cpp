// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "AutoImportPanel.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include "CollapsibleGroupBox.h"
#include "ElidedPathLabel.h"

AutoImportPanel::AutoImportPanel(QWidget* parent) : QWidget(parent) {
  auto* layout = new QVBoxLayout(this);
  // The options of the step follow right below, with their own margin.
  layout->setContentsMargins(layout->contentsMargins().left(), layout->contentsMargins().top(),
                             layout->contentsMargins().right(), 0);

  // Collapsible like the other panels; the object name keeps its collapsed state.
  m_group = new CollapsibleGroupBox(tr("Automatic Import"));
  m_group->setObjectName("autoImportPanel");
  auto* groupLayout = new QVBoxLayout(m_group);
  layout->addWidget(m_group);

  // The button shares the line of the check box, so the path below has the full width.
  auto* checkLayout = new QHBoxLayout;
  m_importCheck = new QCheckBox(tr("Watch folder"));
  m_changeDirBtn = new QPushButton(tr("Change..."));
  m_changeDirBtn->setToolTip(tr("Choose the folder the scanning program saves its images to."));
  m_changeDirBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  checkLayout->addWidget(m_importCheck, 1);
  checkLayout->addWidget(m_changeDirBtn);
  groupLayout->addLayout(checkLayout);

  m_dirLabel = new ElidedPathLabel;
  m_dirLabel->setContentsMargins(0, 0, 0, 2);

  m_appendMode = new QRadioButton(tr("Add at the end"));
  m_appendMode->setToolTip(tr("Each new scan becomes the last page."));
  m_insertAfterMode = new QRadioButton(tr("Insert after selected page"));
  m_insertAfterMode->setToolTip(
      tr("New scans follow the page selected now, one after the other, and are named after it, so they are "
         "also sorted after it in the folder. Selecting another page continues there."));
  m_replaceMode = new QRadioButton;
  setReplaceSelection(1, true);
  m_modes = new QButtonGroup(this);
  m_modes->addButton(m_appendMode, APPEND);
  m_modes->addButton(m_insertAfterMode, INSERT_AFTER);
  m_modes->addButton(m_replaceMode, REPLACE);
  // Indented below the check box, as options that belong to it.
  auto* modesLayout = new QVBoxLayout;
  modesLayout->setContentsMargins(15, 0, 0, 0);
  modesLayout->addWidget(m_dirLabel);
  for (QRadioButton* mode : {m_appendMode, m_insertAfterMode, m_replaceMode}) {
    modesLayout->addWidget(mode);
  }
  groupLayout->addLayout(modesLayout);
  m_appendMode->setChecked(true);
  setImportPossible(true);

  m_noDpiLabel = new QLabel;
  m_noDpiLabel->setWordWrap(true);
  m_noDpiLabel->setToolTip(tr("Set the DPI with \"Tools > Fix DPI of All Images...\"."));
  m_noDpiLabel->hide();
  groupLayout->addWidget(m_noDpiLabel);

  connect(m_importCheck, &QCheckBox::toggled, this, [this](const bool checked) {
    updateEnabled();
    emit importToggled(checked);
  });
  connect(m_changeDirBtn, &QPushButton::clicked, this, &AutoImportPanel::changeDirectoryRequested);
  const auto modeButtons = m_modes->buttons();
  for (QAbstractButton* button : modeButtons) {
    connect(button, &QAbstractButton::toggled, this, [this, button](const bool checked) {
      if (checked && !m_settingMode) {
        emit modeChanged(static_cast<Mode>(m_modes->id(button)));
      }
    });
  }

  updateEnabled();
}

void AutoImportPanel::setMode(const Mode mode) {
  m_settingMode = true;
  m_modes->button(mode)->setChecked(true);
  m_settingMode = false;
}

AutoImportPanel::Mode AutoImportPanel::mode() const {
  return static_cast<Mode>(m_modes->checkedId());
}

void AutoImportPanel::setInsertingPossible(const bool possible) {
  m_insertingPossible = possible;
  updateEnabled();
}

void AutoImportPanel::setReplaceSelection(const int count, const bool contiguous) {
  // The number shows when more than one page would be replaced, e.g. selected by mistake.
  m_replaceMode->setText((count > 1) ? tr("Replace selected pages (%n)", "", count) : tr("Replace selected page"));
  m_replaceMode->setToolTip(
      contiguous ? tr("The next scan takes the place of the selected pages and is named after the first of them; "
                      "for a two-page scan, both pages are replaced. The old images are moved to the folder "
                      "\"replaced\" next to them, and their output files are deleted. Further scans are then "
                      "inserted after the new one.")
                 : tr("Only pages next to each other can be replaced together."));
  m_replaceContiguous = contiguous;
  if (m_modes) {
    updateEnabled();
  }
}

AutoImportPanel::~AutoImportPanel() = default;

void AutoImportPanel::setImporting(const bool importing) {
  const QSignalBlocker blocker(m_importCheck);
  m_importCheck->setChecked(importing);
  updateEnabled();
}

bool AutoImportPanel::isImporting() const {
  return m_importCheck->isChecked();
}

void AutoImportPanel::setImportPossible(const bool possible) {
  m_importPossible = possible;
  m_importCheck->setEnabled(possible);
  m_importCheck->setToolTip(possible ? tr("New images saved to the input folder are added to the project "
                                          "automatically. Images that are already there when this is switched "
                                          "on can be chosen once.")
                                     : tr("Save the project first."));
  if (!possible) {
    setImporting(false);
  }
  updateEnabled();
}

void AutoImportPanel::setScannerAvailable(const bool available) {
  if (m_scannerAvailable == available) {
    return;
  }
  m_scannerAvailable = available;
  if (m_scannerAvailable) {
    m_group->setTitle(tr("New Scans"));
    m_importCheck->setText(tr("Watch folder for new scans"));
    m_changeDirBtn->setToolTip(tr("Choose the folder where scanned images are saved or watched."));
  } else {
    m_group->setTitle(tr("Automatic Import"));
    m_importCheck->setText(tr("Watch folder"));
    m_changeDirBtn->setToolTip(tr("Choose the folder the scanning program saves its images to."));
  }
  updateEnabled();
}

void AutoImportPanel::setDirectory(const QString& dir) {
  m_dirLabel->setPath(dir);
}

void AutoImportPanel::setScansWithoutDpi(const int count) {
  m_noDpiLabel->setText(tr("%n scan(s) without DPI.", "", count));
  m_noDpiLabel->setVisible(count > 0);
}

void AutoImportPanel::updateEnabled() {
  const bool modesActive = m_scannerAvailable ? m_importPossible : m_importCheck->isChecked();
  m_appendMode->setEnabled(modesActive);
  // Both need a page to insert after or to replace.
  m_insertAfterMode->setEnabled(modesActive && m_insertingPossible);
  m_replaceMode->setEnabled(modesActive && m_insertingPossible && m_replaceContiguous);
}
