// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "FixDpiDialog.h"

#include <QHeaderView>
#include <QLineEdit>
#include <QPushButton>
#include <algorithm>

#include "CollapsibleGroupBox.h"
#include "ColorSchemeManager.h"
#include "CoreUtils.h"
#include "FixDpiTreeModel.h"
#include "WidgetUtils.h"

FixDpiDialog::FixDpiDialog(const std::vector<ImageFileInfo>& files, QWidget* parent)
    : QDialog(parent),
      m_pages(std::make_unique<FixDpiTreeModel>(files)),
      m_filter(std::make_unique<FixDpiFilterModel>(*m_pages)) {
  setupUi(this);
  CollapsibleGroupBox::styleGroupBoxes(this);

  // Lists of the usual values that also take any other value typed in, as in the Margins step.
  for (QComboBox* field : {xDpi, yDpi}) {
    for (const int dpi : {300, 400, 600, 1200}) {
      field->addItem(core::CoreUtils::dpiText(dpi));
    }
    field->setInsertPolicy(QComboBox::NoInsert);
    field->setValidator(core::WidgetUtils::createDpiValidator(field));
    core::WidgetUtils::setDpiFieldWidth(field);
  }

  m_normalPalette = xDpi->lineEdit()->palette();
  m_errorPalette = m_normalPalette;
  const QColor errorTextColor = ColorSchemeManager::instance().getColorParam("ErrorText");
  m_errorPalette.setColor(QPalette::Text, errorTextColor);

  // Opens with the pages that need fixing, if there are any.
  m_filter->setNeedFixingOnly(m_pages->notOkImageCount() > 0);
  needFixingOnlyCB->setChecked(m_filter->needFixingOnly());
  treeView->setModel(m_filter.get());
  treeView->header()->setStretchLastSection(false);
  treeView->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  treeView->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  treeView->expandAll();
  updateSummary();

  connect(needFixingOnlyCB, &QCheckBox::toggled, this, &FixDpiDialog::needFixingOnlyToggled);
  connect(treeView->selectionModel(), &QItemSelectionModel::selectionChanged, this, &FixDpiDialog::selectionChanged);

  connect(xDpi, &QComboBox::activated, this, &FixDpiDialog::dpiChosenFromList);
  connect(yDpi, &QComboBox::activated, this, &FixDpiDialog::dpiChosenFromList);
  connect(xDpi->lineEdit(), &QLineEdit::textEdited, this, &FixDpiDialog::dpiValueChanged);
  connect(yDpi->lineEdit(), &QLineEdit::textEdited, this, &FixDpiDialog::dpiValueChanged);

  connect(applyBtn, &QAbstractButton::clicked, this, &FixDpiDialog::applyClicked);

  enableDisableOkButton();
}

FixDpiDialog::~FixDpiDialog() = default;

const std::vector<ImageFileInfo>& FixDpiDialog::files() const {
  return m_pages->files();
}

void FixDpiDialog::needFixingOnlyToggled(const bool checked) {
  // Selected items that are hidden now are deselected; the others stay selected.
  // Those show and get only the resolution of their pages that need fixing while the box is on.
  m_filter->setNeedFixingOnly(checked);
  treeView->expandAll();
  updateDpiFromSelection();
}

void FixDpiDialog::selectionChanged(const QItemSelection& /*selected*/) {
  // The argument holds only the newly selected items, not the whole selection.
  updateDpiFromSelection();
}

void FixDpiDialog::dpiChosenFromList() {
  auto* chosen = qobject_cast<QComboBox*>(sender());
  if (!chosen) {
    return;
  }
  // Both values are almost always the same, so a value chosen from the list sets both while
  // they are. Different values stay different; typing changes only the one field.
  QComboBox* other = (chosen == xDpi) ? yDpi : xDpi;
  if (m_initialDpi.isEmpty() || (m_initialDpi.width() == m_initialDpi.height())) {
    other->setEditText(chosen->currentText());
  }
  dpiValueChanged();
}

Dpi FixDpiDialog::enteredDpi() const {
  bool xOk = false;
  bool yOk = false;
  const int horizontal = core::CoreUtils::dpiFromText(xDpi->currentText(), &xOk);
  const int vertical = core::CoreUtils::dpiFromText(yDpi->currentText(), &yOk);
  return Dpi(xOk ? horizontal : 0, yOk ? vertical : 0);
}

void FixDpiDialog::dpiValueChanged() {
  const Dpi dpi(enteredDpi());

  // The resolution must suit every selected pixel size; a field shows the first problem found.
  ImageMetadata::DpiStatus horizontalStatus = ImageMetadata::DPI_OK;
  ImageMetadata::DpiStatus verticalStatus = ImageMetadata::DPI_OK;
  bool dpiOK = !m_selectedPixelSizes.empty();
  for (const QSize& pixelSize : m_selectedPixelSizes) {
    const ImageMetadata metadata(pixelSize, dpi);
    if (horizontalStatus == ImageMetadata::DPI_OK) {
      horizontalStatus = metadata.horizontalDpiStatus();
    }
    if (verticalStatus == ImageMetadata::DPI_OK) {
      verticalStatus = metadata.verticalDpiStatus();
    }
    dpiOK = dpiOK && metadata.isDpiOK();
  }

  decorateDpiInputField(xDpi, horizontalStatus);
  decorateDpiInputField(yDpi, verticalStatus);

  applyBtn->setEnabled(dpiOK && (dpi.toSize() != m_initialDpi));
}

void FixDpiDialog::applyClicked() {
  const Dpi dpi(enteredDpi());
  const QItemSelection selection(m_filter->mapSelectionToSource(treeView->selectionModel()->selection()));
  m_pages->applyDpiToSelection(scope(), dpi, selection);

  updateDpiFromSelection();
  updateSummary();
  enableDisableOkButton();
}

FixDpiScope FixDpiDialog::scope() const {
  // While only the pages that need fixing are shown, a folder passes the resolution only to those.
  return m_filter->needFixingOnly() ? FixDpiScope::NOT_OK : FixDpiScope::ALL;
}

void FixDpiDialog::updateSummary() {
  imagesSummaryLabel->setText(tr("%1 of %2 need fixing").arg(m_pages->notOkImageCount()).arg(m_pages->imageCount()));
}

void FixDpiDialog::enableDisableOkButton() {
  const bool enable = m_pages->allDpisDefined();
  buttonBox->button(QDialogButtonBox::Ok)->setEnabled(enable);
}

/**
 * The fields show the resolution if all selected items have the same one, else they are empty.
 */
void FixDpiDialog::updateDpiFromSelection() {
  const QModelIndexList indexes(treeView->selectionModel()->selectedRows());
  const bool enabled = !indexes.isEmpty();
  // applyBtn is managed elsewhere.
  for (QWidget* widget : {static_cast<QWidget*>(dpiLabel), static_cast<QWidget*>(xDpi),
                          static_cast<QWidget*>(dpiTimesLabel), static_cast<QWidget*>(yDpi)}) {
    widget->setEnabled(enabled);
  }

  m_selectedPixelSizes.clear();
  QSize commonDpi;
  bool sameDpi = true;
  for (const QModelIndex& index : indexes) {
    for (const QSize& pixelSize : m_pages->pixelSizesOf(m_filter->mapToSource(index), scope())) {
      if (std::find(m_selectedPixelSizes.begin(), m_selectedPixelSizes.end(), pixelSize)
          == m_selectedPixelSizes.end()) {
        m_selectedPixelSizes.push_back(pixelSize);
      }
    }

    // FixDpiFilterModel may replace DPI_ROLE with NOT_OK_DPI_ROLE.
    // An invalid size means "different ones" and leaves the fields empty.
    const QSize dpi(index.data(FixDpiTreeModel::DPI_ROLE).toSize());
    if (index == indexes.front()) {
      commonDpi = dpi;
    } else if (dpi != commonDpi) {
      sameDpi = false;
    }
  }

  if (enabled && sameDpi) {
    setDpiForm(Dpi(commonDpi));
  } else {
    resetDpiForm();
  }
}

void FixDpiDialog::resetDpiForm() {
  m_initialDpi = QSize(0, 0);
  xDpi->setEditText(QString());
  yDpi->setEditText(QString());
  dpiValueChanged();
}

void FixDpiDialog::setDpiForm(const Dpi& dpi) {
  // An undefined value (1 or less) leaves its field empty, the other one still shows its value.
  m_initialDpi = dpi.isNull() ? QSize(0, 0) : dpi.toSize();
  xDpi->setEditText((dpi.horizontal() > 1) ? core::CoreUtils::dpiText(dpi.horizontal()) : QString());
  yDpi->setEditText((dpi.vertical() > 1) ? core::CoreUtils::dpiText(dpi.vertical()) : QString());
  dpiValueChanged();
}

void FixDpiDialog::decorateDpiInputField(QComboBox* field, ImageMetadata::DpiStatus dpiStatus) const {
  if (dpiStatus == ImageMetadata::DPI_OK) {
    field->lineEdit()->setPalette(m_normalPalette);
  } else {
    field->lineEdit()->setPalette(m_errorPalette);
  }

  switch (dpiStatus) {
    case ImageMetadata::DPI_OK:
    case ImageMetadata::DPI_UNDEFINED:
      field->setToolTip(QString());
      break;
    case ImageMetadata::DPI_TOO_LARGE:
      field->setToolTip(tr("DPI is too large and most likely wrong."));
      break;
    case ImageMetadata::DPI_TOO_SMALL:
      field->setToolTip(
          tr("DPI is too small. Even if it's correct, you are not going to get acceptable results with it."));
      break;
    case ImageMetadata::DPI_TOO_SMALL_FOR_THIS_PIXEL_SIZE:
    case ImageMetadata::DPI_TOO_SMALL_TO_PROCESS:
      field->setToolTip(
          tr("DPI is too small for this pixel size. Such a combination would probably lead to out-of-"
             "memory errors."));
      break;
  }
}
