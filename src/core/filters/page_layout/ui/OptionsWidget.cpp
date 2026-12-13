// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OptionsWidget.h"

#include <ColorSchemeManager.h>
#include <UnitsConverter.h>
#include <UnitsProvider.h>

#include <QButtonGroup>
#include <QLineEdit>
#include <cmath>
#include <utility>

#include "../Params.h"
#include "../Settings.h"
#include "../Utils.h"
#include "ApplyDialog.h"
#include "ApplyMarginsDialog.h"
#include "CoreUtils.h"
#include "ProjectPages.h"
#include "WidgetUtils.h"

using namespace core;

namespace page_layout {
OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings,
                             std::shared_ptr<ProjectPages> pages,
                             const PageSelectionAccessor& pageSelectionAccessor)
    : PageOptionsWidget(pageSelectionAccessor),
      m_settings(std::move(settings)),
      m_pages(std::move(pages)),
      m_sourceDpiFocusWidget(nullptr) {
  setupUi(this);
  // Both limits are as wide as "1000 %", the highest enlargement; other percent fields as "100 %".
  for (QSpinBox* spinBox : {maxEnlargeSpinBox, minReduceSpinBox}) {
    core::WidgetUtils::setNumberFieldWidth(spinBox, 1000);
  }
  setupSourceDpiControls();

  m_verticalMargins.setup(topMarginSpinBox, bottomMarginSpinBox, topBottomLink);
  m_horizontalMargins.setup(leftMarginSpinBox, rightMarginSpinBox, leftRightLink);
  m_alignmentControls.setup<Ui::OptionsWidget>(*this);
  m_alignmentControls.update(m_alignment);

  OptionsWidget::setupUiConnections();

  // The common size can change whenever a page is redrawn with new settings.
  connect(this, qOverload<const PageId&>(&OptionsWidget::invalidateThumbnail), this,
          &OptionsWidget::updateCommonSizeDisplay);
  connect(this, &OptionsWidget::invalidateAllThumbnails, this, &OptionsWidget::updateCommonSizeDisplay);
}

OptionsWidget::~OptionsWidget() = default;

void OptionsWidget::preUpdateUI(const PageInfo& pageInfo, const Margins& marginsMm, const Alignment& alignment) {
  commitSourceDpiIfValid();
  m_sourceDpiFocusWidget = isSourceDpiFieldFocused() ? focusWidget() : nullptr;

  auto block = m_links.block();

  m_pageId = pageInfo.id();
  m_dpi = pageInfo.metadata().dpi();
  m_sourceImagePixelSize = pageInfo.metadata().size();
  m_marginsMM = marginsMm;
  m_alignment = alignment;

  m_alignmentControls.load(alignment);

  autoMargins->setChecked(m_settings->isPageAutoMarginsEnabled(m_pageId));
  updateMarginsControlsEnabled();

  // Not stored: each page starts linked where its two margins are equal, as in the start values dialog.
  // A click on the chain only applies while this page is shown.
  m_horizontalMargins.load(marginsMm.left(), marginsMm.right());
  m_verticalMargins.load(marginsMm.top(), marginsMm.bottom());

  // The source resolution stays editable while the page is reloaded.
  marginsGroup->setEnabled(false);
  alignmentGroup->setEnabled(false);
  commonSizeGroup->setEnabled(false);

  onUnitsChanged(UnitsProvider::getInstance().getUnits());
}  // OptionsWidget::preUpdateUI

void OptionsWidget::postUpdateUI() {
  auto block = m_links.block();

  marginsGroup->setEnabled(true);
  alignmentGroup->setEnabled(true);
  commonSizeGroup->setEnabled(true);

  m_marginsMM = m_settings->getHardMarginsMM(m_pageId);
  updateMarginsDisplay();
  updateSourceDpiDisplay();
  updateCommonSizeDisplay();
  updateScaleFactorDisplay();

  if (m_sourceDpiFocusWidget) {
    m_sourceDpiFocusWidget->setFocus(Qt::OtherFocusReason);
    m_sourceDpiFocusWidget = nullptr;
  }
}

void OptionsWidget::marginsSetExternally(const Margins& marginsMm) {
  m_marginsMM = marginsMm;

  if (autoMargins->isChecked()) {
    autoMargins->setChecked(false);
    m_settings->setPageAutoMarginsEnabled(m_pageId, false);
    updateMarginsControlsEnabled();
  }

  updateMarginsDisplay();
  updateScaleFactorDisplay();
}

void OptionsWidget::onUnitsChanged(Units units) {
  auto block = m_links.block();

  // The values the fields show well: sizes with three digits before the decimal point and one
  // after, in pixels four digits, as an A4 page at 300 dpi has 3508 pixels; margins up to 99.9 mm
  // (9.99 cm or in). Larger values still fit.
  const double widestMargin = (units == PIXELS) ? 999 : (units == MILLIMETRES) ? 99.9 : 9.99;
  const double widestSize = (units == PIXELS) ? 9999 : (units == MILLIMETRES) ? 999.9 : 99.99;
  for (QDoubleSpinBox* spinBox : {topMarginSpinBox, bottomMarginSpinBox, leftMarginSpinBox, rightMarginSpinBox}) {
    core::WidgetUtils::setUpLengthField(spinBox, units, widestMargin);
  }
  for (QDoubleSpinBox* spinBox : {targetWidthSpinBox, targetHeightSpinBox}) {
    core::WidgetUtils::setUpLengthField(spinBox, units, widestSize);
  }
  double maxTargetWidth = OutputSizeOptions::MAX_TARGET_SIZE_MM;
  double maxTargetHeight = OutputSizeOptions::MAX_TARGET_SIZE_MM;
  UnitsConverter(m_dpi).convert(maxTargetWidth, maxTargetHeight, MILLIMETRES, units);
  targetWidthSpinBox->setMaximum(maxTargetWidth);
  targetHeightSpinBox->setMaximum(maxTargetHeight);

  updateMarginsDisplay();
  updateCommonSizeDisplay();
}

void OptionsWidget::marginsChanged(Qt::Orientation axis) {
  // Convert only the edited axis. The other fields may contain rounded values.
  const bool horizontal = axis == Qt::Horizontal;
  auto millimetres = [&](QDoubleSpinBox* field) {
    double x = field->value(), y = x;
    UnitsProvider::getInstance().convertTo(x, y, MILLIMETRES, m_dpi);
    return horizontal ? x : y;
  };
  if (horizontal) {
    m_marginsMM.setLeft(millimetres(leftMarginSpinBox));
    m_marginsMM.setRight(millimetres(rightMarginSpinBox));
  } else {
    m_marginsMM.setTop(millimetres(topMarginSpinBox));
    m_marginsMM.setBottom(millimetres(bottomMarginSpinBox));
  }
  emit marginsSetLocally(m_marginsMM);
  updateScaleFactorDisplay();
}

void OptionsWidget::matchSizeModeChanged(int) {
  const auto match = m_alignmentControls.value();
  m_alignment.setNull(match.isNull());
  m_alignment.setScaleToFit(match.isScaleToFit());
  m_alignmentControls.update(m_alignment);
  emit alignmentChanged(m_alignment);
  updateScaleFactorDisplay();
}

void OptionsWidget::updateScaleFactorDisplay() {
  double factor = 1.0;
  const std::unique_ptr<Params> params(m_settings->getPageParams(m_pageId));
  if (params) {
    factor = Utils::calcScaleFactor(m_settings->outputSizeOptions(), *params, params->contentSizeMM(), m_marginsMM,
                                    m_alignment, m_settings->getAggregateHardSizeMM());
  }
  scaleFactorValue->setText(QString("%1 %").arg(std::round(factor * 100)));
  scaleFactorLabel->setEnabled(!m_alignment.isNull());
  scaleFactorValue->setEnabled(!m_alignment.isNull());
}

void OptionsWidget::ownTargetSizeToggled(const bool checked) {
  OutputSizeOptions options(m_settings->outputSizeOptions());
  options.setOwnTargetSize(checked);
  if (checked && options.targetSizeMM().isEmpty()) {
    // Start with the common size.
    options.setTargetSizeMM(m_settings->getAggregateHardSizeMM());
  }
  m_settings->setOutputSizeOptions(options);
  updateScaleFactorDisplay();

  emit aggregateHardSizeChanged();
  emit invalidateAllThumbnails();
}

void OptionsWidget::outputSizeFieldChanged() {
  OutputSizeOptions options(m_settings->outputSizeOptions());
  // Without an own target size the fields only show the common size; don't store it as the target.
  if (options.hasOwnTargetSize()) {
    double width = targetWidthSpinBox->value();
    double height = targetHeightSpinBox->value();
    UnitsProvider::getInstance().convertTo(width, height, MILLIMETRES, m_dpi);
    options.setTargetSizeMM(QSizeF(width, height));
  }
  options.setMaxEnlargePercent(maxEnlargeSpinBox->value());
  options.setMinReducePercent(minReduceSpinBox->value());
  if (options == m_settings->outputSizeOptions()) {
    return;
  }
  m_settings->setOutputSizeOptions(options);
  updateScaleFactorDisplay();

  emit aggregateHardSizeChanged();
  emit invalidateAllThumbnails();
}

void OptionsWidget::updateOutputSizeDisplay() {
  auto block = m_links.block();

  const OutputSizeOptions options(m_settings->outputSizeOptions());
  ownTargetSizeCB->setChecked(options.hasOwnTargetSize());
  // Without an own target size, the fields show the common size.
  const QSizeF sizeMm(options.hasOwnTargetSize() ? options.targetSizeMM() : m_settings->getAggregateHardSizeMM());
  double width = sizeMm.width();
  double height = sizeMm.height();
  UnitsProvider::getInstance().convertFrom(width, height, MILLIMETRES, m_dpi);
  targetWidthSpinBox->setValue(width);
  targetHeightSpinBox->setValue(height);
  targetSizeLabel->setEnabled(options.hasOwnTargetSize());
  targetWidthSpinBox->setEnabled(options.hasOwnTargetSize());
  targetSizeTimesLabel->setEnabled(options.hasOwnTargetSize());
  targetHeightSpinBox->setEnabled(options.hasOwnTargetSize());
  maxEnlargeSpinBox->setValue(options.maxEnlargePercent());
  minReduceSpinBox->setValue(options.minReducePercent());
}

void OptionsWidget::autoMarginsToggled(bool checked) {
  m_settings->setPageAutoMarginsEnabled(m_pageId, checked);
  updateMarginsControlsEnabled();

  emit reloadRequested();
}

void OptionsWidget::alignmentModeChanged() {
  const Alignment position = m_alignmentControls.value();
  m_alignment.setHorizontal(position.horizontal());
  m_alignment.setVertical(position.vertical());
  {
    auto block = m_links.block();
    m_alignmentControls.update(m_alignment);
  }
  emit alignmentChanged(m_alignment);
}

void OptionsWidget::showApplyMarginsDialog() {
  showPageDialog(&ApplyMarginsDialog::accepted, this, &OptionsWidget::applyMargins, tr("Apply Margins"));
}

void OptionsWidget::showApplyAlignmentDialog() {
  showPageDialog(&ApplyDialog::accepted, this, &OptionsWidget::applyAlignment, tr("Apply Alignment"));
}

void OptionsWidget::applyMargins(const std::set<PageId>& pages,
                                 bool applyLeft,
                                 bool applyRight,
                                 bool applyTop,
                                 bool applyBottom) {
  if (pages.empty()) {
    return;
  }

  const bool autoMarginsEnabled = m_settings->isPageAutoMarginsEnabled(m_pageId);
  for (const PageId& pageId : pages) {
    if (pageId == m_pageId) {
      continue;
    }

    m_settings->setPageAutoMarginsEnabled(pageId, autoMarginsEnabled);
    if (autoMarginsEnabled) {
      m_settings->invalidateContentSize(pageId);
    } else {
      Margins target = m_settings->getHardMarginsMM(pageId);
      if (applyLeft) {
        target.setLeft(m_marginsMM.left());
      }
      if (applyRight) {
        target.setRight(m_marginsMM.right());
      }
      if (applyTop) {
        target.setTop(m_marginsMM.top());
      }
      if (applyBottom) {
        target.setBottom(m_marginsMM.bottom());
      }
      m_settings->setHardMarginsMM(pageId, target);
    }
  }

  emit aggregateHardSizeChanged();
  emit invalidateAllThumbnails();
}

void OptionsWidget::applyAlignment(const std::set<PageId>& pages) {
  if (pages.empty()) {
    return;
  }

  for (const PageId& pageId : pages) {
    if (pageId == m_pageId) {
      continue;
    }

    // Only the modes and the position; "Match size" has its own "Apply to ...".
    Alignment alignment(m_alignment);
    const Alignment target(m_settings->getPageAlignment(pageId));
    alignment.setNull(target.isNull());
    alignment.setScaleToFit(target.isScaleToFit());
    m_settings->setPageAlignment(pageId, alignment);
  }

  emit invalidateAllThumbnails();
}

void OptionsWidget::showApplyMatchSizeDialog() {
  showPageDialog(&ApplyDialog::accepted, this, &OptionsWidget::applyMatchSize, tr("Apply Match Size"));
}

void OptionsWidget::applyMatchSize(const std::set<PageId>& pages) {
  if (pages.empty()) {
    return;
  }

  for (const PageId& pageId : pages) {
    if (pageId == m_pageId) {
      continue;
    }

    Alignment alignment(m_settings->getPageAlignment(pageId));
    alignment.setNull(m_alignment.isNull());
    alignment.setScaleToFit(m_alignment.isScaleToFit());
    m_settings->setPageAlignment(pageId, alignment);
  }

  emit aggregateHardSizeChanged();
  emit invalidateAllThumbnails();
}

void OptionsWidget::updateCommonSizeDisplay() {
  updateOutputSizeDisplay();
  updateScaleFactorDisplay();

  const QSizeF sizeMm(m_settings->getAggregateHardSizeMM());
  if (sizeMm.isEmpty() || m_dpi.isNull()) {
    commonSizeValue->setText(tr("No matched pages"));
    return;
  }

  double width = sizeMm.width();
  double height = sizeMm.height();
  UnitsProvider::getInstance().convertFrom(width, height, MILLIMETRES, m_dpi);

  // Rounded like the image size in the status bar.
  const Units units = UnitsProvider::getInstance().getUnits();
  switch (units) {
    case PIXELS:
    case MILLIMETRES:
      width = std::round(width);
      height = std::round(height);
      break;
    default:
      width = std::round(width * 10) / 10;
      height = std::round(height * 10) / 10;
      break;
  }
  commonSizeValue->setText(QStringLiteral(u"%1 Ã— %2 %3").arg(width).arg(height).arg(unitsToLocalizedString(units)));
}

void OptionsWidget::updateMarginsDisplay() {
  auto block = m_links.block();

  double topMarginValue = m_marginsMM.top();
  double bottomMarginValue = m_marginsMM.bottom();
  double leftMarginValue = m_marginsMM.left();
  double rightMarginValue = m_marginsMM.right();
  UnitsProvider::getInstance().convertFrom(leftMarginValue, topMarginValue, MILLIMETRES, m_dpi);
  UnitsProvider::getInstance().convertFrom(rightMarginValue, bottomMarginValue, MILLIMETRES, m_dpi);

  topMarginSpinBox->setValue(topMarginValue);
  bottomMarginSpinBox->setValue(bottomMarginValue);
  leftMarginSpinBox->setValue(leftMarginValue);
  rightMarginSpinBox->setValue(rightMarginValue);

  m_verticalMargins.refresh();
  m_horizontalMargins.refresh();
}

void OptionsWidget::updateMarginsControlsEnabled() {
  const bool enabled = !m_settings->isPageAutoMarginsEnabled(m_pageId);

  topMarginSpinBox->setEnabled(enabled);
  bottomMarginSpinBox->setEnabled(enabled);
  leftMarginSpinBox->setEnabled(enabled);
  rightMarginSpinBox->setEnabled(enabled);
  topBottomLink->setEnabled(enabled);
  leftRightLink->setEnabled(enabled);
}

void OptionsWidget::setupUiConnections() {
  m_verticalMargins.bind(m_links, this, [this] { marginsChanged(Qt::Vertical); },
                         [this](bool linked) { emit topBottomLinkToggled(linked); });
  m_horizontalMargins.bind(m_links, this, [this] { marginsChanged(Qt::Horizontal); },
                           [this](bool linked) { emit leftRightLinkToggled(linked); });
  m_links.bind(autoMargins, &QAbstractButton::toggled, this, &OptionsWidget::autoMarginsToggled);
  m_links.bind(hAlignmentModeCB, &QComboBox::currentIndexChanged, this, &OptionsWidget::alignmentModeChanged);
  m_links.bind(vAlignmentModeCB, &QComboBox::currentIndexChanged, this, &OptionsWidget::alignmentModeChanged);
  m_links.bind(applyMarginsBtn, &QAbstractButton::clicked, this, &OptionsWidget::showApplyMarginsDialog);
  m_links.bind(fixDpiBtn, &QAbstractButton::clicked, this, &OptionsWidget::onFixDpiClicked);
  m_links.bind(sourceXDpi, &QComboBox::activated, this, &OptionsWidget::sourceDpiActivated);
  m_links.bind(sourceYDpi, &QComboBox::activated, this, &OptionsWidget::sourceDpiActivated);
  m_links.bind(sourceXDpi->lineEdit(), &QLineEdit::editingFinished, this, &OptionsWidget::sourceDpiEditingFinished);
  m_links.bind(sourceYDpi->lineEdit(), &QLineEdit::editingFinished, this, &OptionsWidget::sourceDpiEditingFinished);
  m_links.bind(matchSizeModeCB, &QComboBox::currentIndexChanged, this, &OptionsWidget::matchSizeModeChanged);
  m_links.bind(applyMatchSizeBtn, &QAbstractButton::clicked, this, &OptionsWidget::showApplyMatchSizeDialog);
  m_links.bind(applyAlignmentBtn, &QAbstractButton::clicked, this, &OptionsWidget::showApplyAlignmentDialog);
  m_links.bind(ownTargetSizeCB, &QAbstractButton::clicked, this, &OptionsWidget::ownTargetSizeToggled);
  m_links.bind(targetWidthSpinBox, &QDoubleSpinBox::valueChanged, this, &OptionsWidget::outputSizeFieldChanged);
  m_links.bind(targetHeightSpinBox, &QDoubleSpinBox::valueChanged, this, &OptionsWidget::outputSizeFieldChanged);
  m_links.bind(maxEnlargeSpinBox, &QSpinBox::valueChanged, this, &OptionsWidget::outputSizeFieldChanged);
  m_links.bind(minReduceSpinBox, &QSpinBox::valueChanged, this, &OptionsWidget::outputSizeFieldChanged);
  m_links.bind(&m_alignmentControls.buttons(), &QButtonGroup::buttonClicked, this, &OptionsWidget::alignmentModeChanged);
}

bool OptionsWidget::leftRightLinked() const {
  return m_horizontalMargins.linked();
}

bool OptionsWidget::topBottomLinked() const {
  return m_verticalMargins.linked();
}

const Margins& OptionsWidget::marginsMM() const {
  return m_marginsMM;
}

const Alignment& OptionsWidget::alignment() const {
  return m_alignment;
}

void OptionsWidget::onFixDpiClicked() {
  emit fixDpiRequested();
}

void OptionsWidget::setupSourceDpiControls() {
  // Lists of the usual values that also take any other value typed in.
  for (QComboBox* field : {sourceXDpi, sourceYDpi}) {
    for (const int dpi : {300, 400, 600, 1200}) {
      field->addItem(core::CoreUtils::dpiText(dpi));
    }
    field->setInsertPolicy(QComboBox::NoInsert);
    field->setValidator(core::WidgetUtils::createDpiValidator(field));
    core::WidgetUtils::setDpiFieldWidth(field);
  }

  m_sourceDpiNormalPalette = sourceXDpi->lineEdit()->palette();
  m_sourceDpiErrorPalette = m_sourceDpiNormalPalette;
  const QColor errorColor(ColorSchemeManager::instance().getColorParam("ErrorText"));
  m_sourceDpiErrorPalette.setColor(QPalette::Text, errorColor);
}

void OptionsWidget::updateSourceDpiDisplay() {
  auto block = m_links.block();

  if (m_dpi.isNull()) {
    sourceXDpi->setEditText(QString());
    sourceYDpi->setEditText(QString());
  } else {
    sourceXDpi->setEditText(core::CoreUtils::dpiText(m_dpi.horizontal()));
    sourceYDpi->setEditText(core::CoreUtils::dpiText(m_dpi.vertical()));
  }

  const ImageMetadata metadata(m_sourceImagePixelSize, m_dpi);
  decorateSourceDpiField(sourceXDpi, metadata.horizontalDpiStatus());
  decorateSourceDpiField(sourceYDpi, metadata.verticalDpiStatus());
}

void OptionsWidget::commitSourceDpiIfValid() {
  if (m_pageId.isNull() || !m_pages) {
    return;
  }

  bool xOk = false;
  bool yOk = false;
  const int horizontalDpi = core::CoreUtils::dpiFromText(sourceXDpi->currentText(), &xOk);
  const int verticalDpi = core::CoreUtils::dpiFromText(sourceYDpi->currentText(), &yOk);
  if (!xOk || !yOk) {
    return;
  }

  const Dpi dpi(horizontalDpi, verticalDpi);
  if (dpi == m_dpi) {
    return;
  }

  const ImageMetadata updated(m_sourceImagePixelSize, dpi);
  if (!updated.isDpiOK()) {
    return;
  }

  m_pages->updateImageMetadata(m_pageId.imageId(), updated);
  m_dpi = dpi;
  // Updates the page list and reloads the page.
  emit sourceDpiChanged();
  updateMarginsDisplay();
}

void OptionsWidget::decorateSourceDpiField(QComboBox* field, const ImageMetadata::DpiStatus dpiStatus) {
  if (dpiStatus == ImageMetadata::DPI_OK) {
    field->lineEdit()->setPalette(m_sourceDpiNormalPalette);
    field->setToolTip(sourceDpiLabel->toolTip());
    return;
  }

  field->lineEdit()->setPalette(m_sourceDpiErrorPalette);
  switch (dpiStatus) {
    case ImageMetadata::DPI_TOO_LARGE:
      field->setToolTip(tr("The DPI value is too large and likely incorrect. Check and correct it if needed."));
      break;
    case ImageMetadata::DPI_TOO_SMALL:
      field->setToolTip(
          tr("The DPI value is too small for reliable processing results. Check and correct it if needed."));
      break;
    case ImageMetadata::DPI_TOO_SMALL_FOR_THIS_PIXEL_SIZE:
    case ImageMetadata::DPI_TOO_SMALL_TO_PROCESS:
      field->setToolTip(
          tr("The DPI value is very low for this pixel size and corresponds to a very large page size. Check and "
             "correct it if needed."));
      break;
    default:
      field->setToolTip(sourceDpiLabel->toolTip());
      break;
  }
}

bool OptionsWidget::isSourceDpiFieldFocused() const {
  const QWidget* const focused = focusWidget();
  return (focused == sourceXDpi) || (focused == sourceYDpi) || (focused == sourceXDpi->lineEdit())
         || (focused == sourceYDpi->lineEdit());
}

void OptionsWidget::sourceDpiActivated() {
  auto* chosen = qobject_cast<QComboBox*>(sender());
  if (!chosen) {
    return;
  }
  // Both values are almost always the same, so a value chosen from the list sets both while
  // they are. Different values stay different; typing changes only the one field.
  QComboBox* other = (chosen == sourceXDpi) ? sourceYDpi : sourceXDpi;
  if (m_dpi.isNull() || (m_dpi.horizontal() == m_dpi.vertical())) {
    other->setEditText(chosen->currentText());
  }
  sourceDpiEditingFinished();
}

void OptionsWidget::sourceDpiEditingFinished() {
  bool xOk = false;
  bool yOk = false;
  const int horizontalDpi = core::CoreUtils::dpiFromText(sourceXDpi->currentText(), &xOk);
  const int verticalDpi = core::CoreUtils::dpiFromText(sourceYDpi->currentText(), &yOk);
  if (xOk && yOk) {
    // Typed without the unit, the value is shown like the others.
    sourceXDpi->setEditText(core::CoreUtils::dpiText(horizontalDpi));
    sourceYDpi->setEditText(core::CoreUtils::dpiText(verticalDpi));
    const ImageMetadata metadata(m_sourceImagePixelSize, Dpi(horizontalDpi, verticalDpi));
    decorateSourceDpiField(sourceXDpi, metadata.horizontalDpiStatus());
    decorateSourceDpiField(sourceYDpi, metadata.verticalDpiStatus());
  }

  commitSourceDpiIfValid();
}
}  // namespace page_layout
