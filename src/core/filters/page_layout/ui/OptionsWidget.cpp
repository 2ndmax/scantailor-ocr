// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OptionsWidget.h"

#include <ColorSchemeManager.h>
#include <UnitsProvider.h>

#include <QLineEdit>
#include <cmath>
#include <utility>

#include "../Params.h"
#include "../Settings.h"
#include "../Utils.h"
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
  setupSourceDpiControls();

  m_layout = std::make_unique<page_layout::LayoutControls>(page_layout::LayoutControls::Context::Page, marginsFields,
                                                           matchSizeFields, outputSizeFields, alignmentFields);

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
  PageLayoutParams params(marginsMm, alignment, m_settings->isPageAutoMarginsEnabled(m_pageId));
  params.outputSizeOptions = m_settings->outputSizeOptions();
  m_layout->load(params, UnitsProvider::getInstance().getUnits(), m_dpi);

  // The source resolution stays editable while the page is reloaded.
  marginsGroup->setEnabled(false);
  alignmentGroup->setEnabled(false);
  commonSizeGroup->setEnabled(false);

  updateCommonSizeDisplay();
}  // OptionsWidget::preUpdateUI

void OptionsWidget::postUpdateUI() {
  auto block = m_links.block();

  marginsGroup->setEnabled(true);
  alignmentGroup->setEnabled(true);
  commonSizeGroup->setEnabled(true);

  m_layout->setMargins(m_settings->getHardMarginsMM(m_pageId), m_layout->value().autoMargins);
  updateSourceDpiDisplay();
  updateCommonSizeDisplay();

  if (m_sourceDpiFocusWidget) {
    m_sourceDpiFocusWidget->setFocus(Qt::OtherFocusReason);
    m_sourceDpiFocusWidget = nullptr;
  }
}

void OptionsWidget::marginsSetExternally(const Margins& marginsMm) {
  if (m_layout->value().autoMargins) {
    m_settings->setPageAutoMarginsEnabled(m_pageId, false);
  }
  m_layout->setMargins(marginsMm, false);
  updateScaleFactorDisplay();
}

void OptionsWidget::onUnitsChanged(Units units) {
  m_layout->setUnits(units, m_dpi);
  updateCommonSizeDisplay();
}

void OptionsWidget::updateScaleFactorDisplay() {
  double factor = 1.0;
  const std::unique_ptr<Params> params(m_settings->getPageParams(m_pageId));
  if (params) {
    factor = Utils::calcScaleFactor(m_settings->outputSizeOptions(), *params, params->contentSizeMM(), marginsMM(),
                                    this->alignment(), m_settings->getAggregateHardSizeMM());
  }
  scaleFactorValue->setText(QString("%1 %").arg(std::round(factor * 100)));
  scaleFactorLabel->setEnabled(!this->alignment().isNull());
  scaleFactorValue->setEnabled(!this->alignment().isNull());
}

void OptionsWidget::showApplyMarginsDialog() {
  showApplyScopeDialog({tr("Apply Margins"),
                        {{tr("Left"), {}, true, "applyLeftCB"},
                         {tr("Right"), {}, true, "applyRightCB"},
                         {tr("Top"), {}, true, "applyTopCB"},
                         {tr("Bottom"), {}, true, "applyBottomCB"}},
                        Qt::Horizontal},
                       [this](const std::set<PageId>& pages, const ApplyScopeDialog& dialog) {
                         applyMargins(pages, dialog.isOptionChecked(0), dialog.isOptionChecked(1),
                                      dialog.isOptionChecked(2), dialog.isOptionChecked(3));
                       });
}

void OptionsWidget::showApplyAlignmentDialog() {
  showApplyScopeDialog({tr("Apply Alignment"), {}}, this, &OptionsWidget::applyAlignment);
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
        target.setLeft(marginsMM().left());
      }
      if (applyRight) {
        target.setRight(marginsMM().right());
      }
      if (applyTop) {
        target.setTop(marginsMM().top());
      }
      if (applyBottom) {
        target.setBottom(marginsMM().bottom());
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
    Alignment alignment(this->alignment());
    const Alignment target(m_settings->getPageAlignment(pageId));
    alignment.setNull(target.isNull());
    alignment.setScaleToFit(target.isScaleToFit());
    m_settings->setPageAlignment(pageId, alignment);
  }

  emit invalidateAllThumbnails();
}

void OptionsWidget::showApplyMatchSizeDialog() {
  showApplyScopeDialog({tr("Apply Match Size"), {}}, this, &OptionsWidget::applyMatchSize);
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
    alignment.setNull(this->alignment().isNull());
    alignment.setScaleToFit(this->alignment().isScaleToFit());
    m_settings->setPageAlignment(pageId, alignment);
  }

  emit aggregateHardSizeChanged();
  emit invalidateAllThumbnails();
}

void OptionsWidget::updateCommonSizeDisplay() {
  m_layout->setOutputSize(m_settings->outputSizeOptions(), m_settings->getAggregateHardSizeMM());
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

void OptionsWidget::setupUiConnections() {
  m_links.bind(m_layout.get(), &LayoutControls::leftRightLinkToggled, this, &OptionsWidget::leftRightLinkToggled);
  m_links.bind(m_layout.get(), &LayoutControls::topBottomLinkToggled, this, &OptionsWidget::topBottomLinkToggled);
  m_links.bind(m_layout.get(), &LayoutControls::marginsEdited, this, [this] {
    emit marginsSetLocally(marginsMM());
    updateScaleFactorDisplay();
  });
  m_links.bind(m_layout.get(), &LayoutControls::automaticChanged, this, [this](bool on) {
    m_settings->setPageAutoMarginsEnabled(m_pageId, on);
    emit reloadRequested();
  });
  m_links.bind(m_layout.get(), &LayoutControls::alignmentEdited, this, [this] {
    emit alignmentChanged(alignment());
    updateScaleFactorDisplay();
  });
  m_links.bind(m_layout.get(), &LayoutControls::outputSizeEdited, this, [this] {
    const auto& options = m_layout->value().outputSizeOptions;
    if (options == m_settings->outputSizeOptions())
      return;
    m_settings->setOutputSizeOptions(options);
    emit aggregateHardSizeChanged();
    emit invalidateAllThumbnails();
  });
  m_links.bind(applyMarginsBtn, &QAbstractButton::clicked, this, &OptionsWidget::showApplyMarginsDialog);
  m_links.bind(fixDpiBtn, &QAbstractButton::clicked, this, &OptionsWidget::onFixDpiClicked);
  m_links.bind(sourceXDpi, &QComboBox::activated, this, &OptionsWidget::sourceDpiActivated);
  m_links.bind(sourceYDpi, &QComboBox::activated, this, &OptionsWidget::sourceDpiActivated);
  m_links.bind(sourceXDpi->lineEdit(), &QLineEdit::editingFinished, this, &OptionsWidget::sourceDpiEditingFinished);
  m_links.bind(sourceYDpi->lineEdit(), &QLineEdit::editingFinished, this, &OptionsWidget::sourceDpiEditingFinished);
  m_links.bind(applyMatchSizeBtn, &QAbstractButton::clicked, this, &OptionsWidget::showApplyMatchSizeDialog);
  m_links.bind(applyAlignmentBtn, &QAbstractButton::clicked, this, &OptionsWidget::showApplyAlignmentDialog);
}

bool OptionsWidget::leftRightLinked() const {
  return m_layout->leftRightLinked();
}

bool OptionsWidget::topBottomLinked() const {
  return m_layout->topBottomLinked();
}

const Margins& OptionsWidget::marginsMM() const {
  return m_layout->value().hardMargins;
}

const Alignment& OptionsWidget::alignment() const {
  return m_layout->value().alignment;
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
  onUnitsChanged(UnitsProvider::getInstance().getUnits());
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
