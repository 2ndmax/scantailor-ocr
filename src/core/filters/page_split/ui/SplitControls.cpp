// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SplitControls.h"

#include <core/gui/IconProvider.h>
#include <QSignalBlocker>
#include <QToolButton>
#include "ui_SplitFields.h"

namespace page_split {
namespace {
void addChoice(QHBoxLayout* row, QButtonGroup& group, int id, const char* name, const char* icon, const QString& tip) {
  auto* button = new QToolButton(row->parentWidget());
  button->setObjectName(QString::fromLatin1(name));
  button->setFocusPolicy(Qt::StrongFocus);
  button->setMinimumSize(42, 42);
  button->setIconSize(QSize(36, 36));
  button->setIcon(IconProvider::getInstance().getIcon(icon));
  button->setToolTip(tip);
  button->setCheckable(true);
  group.addButton(button, id);
  row->addWidget(button);
}

void clearSelection(QButtonGroup& group) {
  if (auto* checked = group.checkedButton()) {
    group.setExclusive(false);
    checked->setChecked(false);
    group.setExclusive(true);
  }
}
}  // namespace

SplitControls::SplitControls(Context context, QWidget* fields, QHBoxLayout* order)
    : m_context(context), m_ui(std::make_unique<Ui::SplitFields>()) {
  m_ui->setupUi(fields);
  m_layoutModes.addButton(m_ui->layoutAutoBtn, MODE_AUTO);
  m_layoutModes.addButton(m_ui->layoutManualBtn, MODE_MANUAL);
  m_lineModes.addButton(m_ui->autoBtn, MODE_AUTO);
  m_lineModes.addButton(m_ui->manualBtn, MODE_MANUAL);
  m_ui->detectionMethodBox->addItem(tr("Edges"), EDGES_DETECTION);
  m_ui->detectionMethodBox->addItem(tr("Spine line"), SPINE_LINE_DETECTION);

  auto* types = m_ui->typeButtons;
  types->addStretch();
  addChoice(types, m_types, SINGLE_PAGE_UNCUT, "singlePageUncutBtn", "single_page_uncut", tr("One page, not split."));
  addChoice(types, m_types, PAGE_PLUS_OFFCUT, "pagePlusOffcutBtn", "right_page_plus_offcut",
            tr("One page and a strip to cut off, such as the edge of the opposite page."));
  addChoice(types, m_types, TWO_PAGES, "twoPagesBtn", "two_pages", tr("Two pages, split into two."));
  types->addStretch();

  const bool profile = context == Context::Profile;
  order->addStretch();
  addChoice(order, m_order, Qt::LeftToRight, "leftFirstBtn", "page_order_left_first",
            profile ? tr("The left half of a split page comes first, as in most books. Applies to new projects.")
                    : tr("The left half of a split page comes first, as in most books. Applies to the whole project. "
                         "Switching renames the existing output files, whose names contain the order."));
  addChoice(order, m_order, Qt::RightToLeft, "rightFirstBtn", "page_order_right_first",
            profile
                ? tr("The right half of a split page comes first, as in Hebrew, Arabic or Japanese books. Applies to "
                     "new projects.")
                : tr("The right half of a split page comes first, as in Hebrew, Arabic or Japanese books. Applies to "
                     "the whole project. Switching renames the existing output files, whose names contain the order."));
  order->addStretch();

  if (profile) {
    m_ui->autoBtn->hide();
    m_ui->manualBtn->hide();
    m_ui->layoutManualBtn->setToolTip(tr("Use the page type chosen below."));
    const QString tip = tr(
        "How the split line is detected automatically on new pages. \"Edges\" takes the vertical line closest to the "
        "center, which can be the edge of a photo. \"Spine line\" looks for the spine as a thin line that is darker "
        "than both sides of it over the whole height of the page; if it finds none, \"Edges\" is used.");
    m_ui->detectionMethodLabel->setToolTip(tip);
    m_ui->detectionMethodBox->setToolTip(tip);
  }

  connect(&m_layoutModes, &QButtonGroup::idToggled, this, [this](int id, bool checked) {
    if (!checked) {
      return;
    }
    if (m_context == Context::Profile) {
      showType(id == MODE_AUTO ? AUTO_LAYOUT_TYPE : SINGLE_PAGE_UNCUT);
    }
    emit layoutModeChanged(value().layoutType);
  });
  // Clicking the already selected detection result also fixes it as a manual choice.
  connect(&m_types, &QButtonGroup::idClicked, this, [this](int id) {
    const auto type = static_cast<LayoutType>(id);
    setAutomatic(false);
    showType(type);
    emit typeChosen(type);
  });
  connect(&m_lineModes, &QButtonGroup::idToggled, this, [this](int id, bool checked) {
    if (checked) {
      emit lineModeChanged(static_cast<AutoManualMode>(id));
    }
  });
  connect(&m_order, &QButtonGroup::idToggled, this, [this](int id, bool checked) {
    if (checked) {
      emit orderChanged(static_cast<Qt::LayoutDirection>(id));
    }
  });
  connect(m_ui->detectionMethodBox, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (index >= 0) {
      emit methodChanged(static_cast<SplitDetectionMethod>(m_ui->detectionMethodBox->itemData(index).toInt()));
    }
  });
}

SplitControls::~SplitControls() = default;

void SplitControls::load(const PageSplitParams& settings) {
  const QSignalBlocker blocker(this);
  setAutomatic(settings.layoutType == AUTO_LAYOUT_TYPE);
  showType(settings.layoutType);
  m_order.button(settings.pageOrder == Qt::RightToLeft ? Qt::RightToLeft : Qt::LeftToRight)->setChecked(true);
  m_ui->detectionMethodBox->setCurrentIndex(m_ui->detectionMethodBox->findData(settings.detectionMethod));
  // A page's previous result must not be selectable while the new page is loading.
  clearSelection(m_lineModes);
  for (auto* button : m_layoutModes.buttons()) {
    button->setEnabled(m_context == Context::Profile);
  }
  for (auto* button : m_lineModes.buttons()) {
    button->setEnabled(false);
  }
}

PageSplitParams SplitControls::value() const {
  PageSplitParams params(m_ui->layoutAutoBtn->isChecked() ? AUTO_LAYOUT_TYPE
                                                          : static_cast<LayoutType>(m_types.checkedId()));
  params.pageOrder = m_order.checkedId() == Qt::RightToLeft ? Qt::RightToLeft : Qt::LeftToRight;
  params.detectionMethod = static_cast<SplitDetectionMethod>(m_ui->detectionMethodBox->currentData().toInt());
  return params;
}

void SplitControls::showType(LayoutType type) {
  if (type == AUTO_LAYOUT_TYPE) {
    clearSelection(m_types);
  } else {
    m_types.button(type)->setChecked(true);
  }
  if (m_context == Context::Profile) {
    for (auto* button : m_types.buttons()) {
      button->setEnabled(type != AUTO_LAYOUT_TYPE);
    }
  } else {
    m_ui->splitLineGroup->setEnabled(type != SINGLE_PAGE_UNCUT);
  }
}

void SplitControls::showResult(LayoutType type, bool automatic, AutoManualMode lineMode) {
  showType(type);
  setAutomatic(automatic);
  setLineMode(lineMode);
  for (auto* button : m_layoutModes.buttons()) {
    button->setEnabled(true);
  }
  for (auto* button : m_lineModes.buttons()) {
    button->setEnabled(true);
  }
}

void SplitControls::setAutomatic(bool automatic) {
  const QSignalBlocker blocker(&m_layoutModes);
  m_layoutModes.button(automatic ? MODE_AUTO : MODE_MANUAL)->setChecked(true);
}

void SplitControls::setLineMode(AutoManualMode mode) {
  const QSignalBlocker blocker(&m_lineModes);
  m_lineModes.button(mode == MODE_AUTO ? MODE_AUTO : MODE_MANUAL)->setChecked(true);
}
}  // namespace page_split
