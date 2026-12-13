// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OptionsWidget.h"

#include <QtWidgets/QButtonGroup>
#include <algorithm>
#include <utility>

#include "../DeskewParams.h"

#include "../Params.h"
#include "../Settings.h"
#include "ApplyDialog.h"
#include "WidgetUtils.h"

namespace deskew {
const double OptionsWidget::MAX_ANGLE = MAX_DESKEW_ANGLE_DEG;

OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings,
                             std::shared_ptr<const deskew::DeskewParams> defaultParams,
                             const PageSelectionAccessor& pageSelectionAccessor)
    : PageOptionsWidget(pageSelectionAccessor),
      m_settings(std::move(settings)),
      m_defaultParams(std::move(defaultParams)) {
  setupUi(this);
  angleSpinBox->setSuffix(QChar(0x00B0));  // the degree symbol
  angleSpinBox->setRange(-MAX_ANGLE, MAX_ANGLE);
  obliqueSpinBox->setSuffix(QChar(0x00B0));
  // Both angles are as wide as "-45.00°", although their ranges differ.
  for (QDoubleSpinBox* spinBox : {angleSpinBox, obliqueSpinBox}) {
    core::WidgetUtils::setNumberFieldWidth(spinBox, -MAX_ANGLE);
  }
  setSpinBoxUnknownState();
  // The items follow the order of SkewDetection.
  detectionComboBox->addItem(tr("Content"));
  detectionComboBox->addItem(tr("Top page edge"));

  // Each pair of Auto / Manual buttons needs its own exclusive group. Relying on autoExclusive
  // would put all four buttons into a single group, as they share the same parent widget.
  auto* deskewGroup = new QButtonGroup(this);
  deskewGroup->addButton(autoBtn);
  deskewGroup->addButton(manualBtn);
  auto* obliqueGroup = new QButtonGroup(this);
  obliqueGroup->addButton(obliqueAutoBtn);
  obliqueGroup->addButton(obliqueManualBtn);
  (m_defaultParams->isAutoOblique() ? obliqueAutoBtn : obliqueManualBtn)->setChecked(true);

  OptionsWidget::setupUiConnections();
}

OptionsWidget::~OptionsWidget() = default;

void OptionsWidget::showDeskewDialog() {
  showPageDialog(&ApplyDialog::appliedTo, this, &OptionsWidget::appliedTo, tr("Apply Deskew and Oblique"));
}

void OptionsWidget::appliedTo(const std::set<PageId>& pages, const bool applyDeskew, const bool applyOblique) {
  if (pages.empty() || (!applyDeskew && !applyOblique)) {
    return;
  }

  for (const PageId& pageId : pages) {
    std::unique_ptr<Params> existing(m_settings->getPageParams(pageId));
    const Params merged(Params::mergedForApply(existing.get(), m_params, applyDeskew, applyOblique, pageId == m_pageId,
                                               m_defaultParams->getDetection(), m_defaultParams->isAutoOblique()));
    m_settings->setPageParams(pageId, merged);
    if (applyOblique) {
      // The applied oblique mode wins over one the page still had pending.
      m_settings->takePendingAutoOblique(pageId);
    }
  }

  invalidateThumbnails(pages);
}

void OptionsWidget::manualDeskewAngleSetExternally(const double degrees) {
  auto block = m_links.block();

  m_params.setDeskewAngle(degrees);
  m_params.setMode(MODE_MANUAL);
  manualBtn->setChecked(true);
  updateDetectionIndication();
  setSpinBoxKnownState(degreesToSpinBox(degrees));
  m_settings->setPageParams(m_pageId, m_params);

  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::manualObliqueAngleSetExternally(const double degrees) {
  auto block = m_links.block();

  m_params.setObliqueAngle(degrees);
  m_params.setObliqueMode(MODE_MANUAL);
  obliqueManualBtn->setChecked(true);
  obliqueSpinBox->setValue(degrees);
  m_settings->setPageParams(m_pageId, m_params);

  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::preUpdateUI(const PageId& pageId) {
  auto block = m_links.block();

  m_pageId = pageId;
  setSpinBoxUnknownState();
  autoBtn->setChecked(true);
  autoBtn->setEnabled(false);
  manualBtn->setEnabled(false);
  // Until postUpdateUI(), the angles are still those of the previous page.
  applyDeskewBtn->setEnabled(false);
  updateDetectionIndication();
}

void OptionsWidget::postUpdateUI(const Params& params) {
  auto block = m_links.block();

  m_params = params;
  autoBtn->setEnabled(true);
  manualBtn->setEnabled(true);
  applyDeskewBtn->setEnabled(true);
  (params.mode() == MODE_AUTO ? autoBtn : manualBtn)->setChecked(true);
  (params.autoOblique() ? obliqueAutoBtn : obliqueManualBtn)->setChecked(true);
  setSpinBoxKnownState(degreesToSpinBox(params.deskewAngle()));
  obliqueSpinBox->setValue(m_params.obliqueAngle());
  updateDetectionIndication();
}

void OptionsWidget::spinBoxValueChanged(const double value) {
  auto block = m_links.block();

  const double degrees = spinBoxToDegrees(value);
  m_params.setDeskewAngle(degrees);
  m_params.setMode(MODE_MANUAL);
  manualBtn->setChecked(true);
  updateDetectionIndication();
  m_settings->setPageParams(m_pageId, m_params);

  emit manualDeskewAngleSet(degrees);
  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::modeChanged(const bool autoMode) {
  m_params.setMode(autoMode ? MODE_AUTO : MODE_MANUAL);
  if (autoMode) {
    if (m_params.obliqueMode() == MODE_AUTO) {
      auto block = m_links.block();
      m_params.setObliqueAngle(0.0);
      obliqueSpinBox->setValue(0.0);
    }
    m_settings->setPendingAutoOblique(m_pageId, obliqueAutoBtn->isChecked());
    // Empty dependencies make the task measure the page again. Unlike clearing the parameters,
    // this keeps the page's detection method.
    m_params.setDependencies(Dependencies());
  }
  m_settings->setPageParams(m_pageId, m_params);
  updateDetectionIndication();
  if (autoMode) {
    emit reloadRequested();
  }
}

void OptionsWidget::detectionChanged(const int index) {
  m_params.setDetection(static_cast<SkewDetection>(index));
  // The method is only selectable in automatic mode: measure the page again with it.
  m_params.setDependencies(Dependencies());
  m_settings->setPageParams(m_pageId, m_params);
  emit reloadRequested();
}

void OptionsWidget::obliqueModeChanged(const bool autoMode) {
  // The choice only applies to this page. The start value of the project is changed in the
  // start values or spread with "Apply To..." - before, it was changed here as well, and other
  // pages silently lost their automatic oblique angle when measured again.

  // The spin box must not report the reset back to us as a manual edit.
  auto block = m_links.block();

  // Either way the angle starts from zero: Auto measures it again, and Manual must drop an
  // automatically found angle - otherwise the shear would silently stay in place.
  m_params.setObliqueMode(autoMode ? MODE_AUTO : MODE_MANUAL);
  m_params.setObliqueAngle(0.0);
  obliqueSpinBox->setValue(0.0);
  if (autoMode) {
    // Empty dependencies make the task measure the page again, like in modeChanged().
    m_params.setDependencies(Dependencies());
    // Only taken by that measurement, so it is set only where one follows.
    m_settings->setPendingAutoOblique(m_pageId, true);
  }
  m_settings->setPageParams(m_pageId, m_params);

  if (autoMode) {
    emit reloadRequested();
  } else {
    emit manualObliqueAngleSet(0.0);
    emit invalidateThumbnail(m_pageId);
  }
}

void OptionsWidget::updateDetectionIndication() {
  auto block = m_links.block();

  detectionComboBox->setCurrentIndex(m_params.detection());
  // The detection method only matters in automatic mode; otherwise it just shows the stored one.
  const bool enabled = autoBtn->isEnabled() && autoBtn->isChecked();
  detectionLabel->setEnabled(enabled);
  detectionComboBox->setEnabled(enabled);
}

void OptionsWidget::setSpinBoxUnknownState() {
  auto block = m_links.block();

  angleSpinBox->setSpecialValueText("?");
  angleSpinBox->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
  angleSpinBox->setValue(angleSpinBox->minimum());
  angleSpinBox->setEnabled(false);
  obliqueSpinBox->setValue(0.0);
  obliqueSpinBox->setEnabled(false);
  obliqueAutoBtn->setEnabled(false);
  obliqueManualBtn->setEnabled(false);
}

void OptionsWidget::setSpinBoxKnownState(const double angle) {
  auto block = m_links.block();

  angleSpinBox->setSpecialValueText("");
  angleSpinBox->setValue(angle);

  // Right alignment doesn't work correctly, so we use the left one.
  angleSpinBox->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  angleSpinBox->setEnabled(true);
  obliqueSpinBox->setEnabled(true);
  obliqueAutoBtn->setEnabled(true);
  obliqueManualBtn->setEnabled(true);
}

void OptionsWidget::obliqueSpinBoxValueChanged(double value) {
  auto block = m_links.block();

  m_params.setObliqueAngle(value);
  // Editing the value is a manual action even when the user dials it back to zero - otherwise
  // the mode would stay automatic and the next run would just compute the angle again.
  m_params.setObliqueMode(MODE_MANUAL);
  obliqueManualBtn->setChecked(true);
  m_settings->setPageParams(m_pageId, m_params);
  emit manualObliqueAngleSet(value);
  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::setupUiConnections() {
  m_links.bind(angleSpinBox, &QDoubleSpinBox::valueChanged, this, &OptionsWidget::spinBoxValueChanged);
  m_links.bind(obliqueSpinBox, &QDoubleSpinBox::valueChanged, this, &OptionsWidget::obliqueSpinBoxValueChanged);
  m_links.bind(autoBtn, &QAbstractButton::toggled, this, &OptionsWidget::modeChanged);
  m_links.bind(obliqueAutoBtn, &QAbstractButton::toggled, this, &OptionsWidget::obliqueModeChanged);
  m_links.bind(detectionComboBox, &QComboBox::currentIndexChanged, this, &OptionsWidget::detectionChanged);
  m_links.bind(applyDeskewBtn, &QAbstractButton::clicked, this, &OptionsWidget::showDeskewDialog);
}

}  // namespace deskew
