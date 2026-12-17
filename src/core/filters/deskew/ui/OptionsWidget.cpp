// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OptionsWidget.h"

#include <utility>

#include "../DeskewParams.h"

#include "../Params.h"
#include "../Settings.h"

namespace deskew {
OptionsWidget::OptionsWidget(std::shared_ptr<Settings> settings,
                             std::shared_ptr<const deskew::DeskewParams> defaultParams,
                             const PageSelectionAccessor& pageSelectionAccessor)
    : PageOptionsWidget(pageSelectionAccessor),
      m_settings(std::move(settings)),
      m_defaultParams(std::move(defaultParams)) {
  setupUi(this);
  deskewPanel->clearPage();
  OptionsWidget::setupUiConnections();
}

OptionsWidget::~OptionsWidget() = default;

void OptionsWidget::showDeskewDialog() {
  showApplyScopeDialog(
      {tr("Apply Deskew and Oblique"),
       {{tr("Deskew"),
         tr("The rotation angle, or automatic detection with its detection method if it is set to Auto. Each page is "
            "then measured on its own."),
         true, "applyDeskewCheckBox"},
        {tr("Oblique"), tr("The oblique correction, or automatic detection if it is set to Auto."), true,
         "applyObliqueCheckBox"}},
       Qt::Vertical,
       true},
      [this](const std::set<PageId>& pages, const ApplyScopeDialog& dialog) {
        appliedTo(pages, dialog.isOptionChecked(0), dialog.isOptionChecked(1));
      });
}

void OptionsWidget::appliedTo(const std::set<PageId>& pages, const bool applyDeskew, const bool applyOblique) {
  if (pages.empty() || (!applyDeskew && !applyOblique)) {
    return;
  }

  for (const PageId& pageId : pages) {
    std::unique_ptr<Params> existing(m_settings->getPageParams(pageId));
    const Params merged(Params::mergedForApply(existing.get(), m_params, applyDeskew, applyOblique, pageId == m_pageId,
                                               m_defaultParams->detection, m_defaultParams->autoOblique));
    m_settings->setPageParams(pageId, merged);
    if (applyOblique) {
      // The applied oblique mode wins over one the page still had pending.
      m_settings->takePendingAutoOblique(pageId);
    }
  }

  invalidateThumbnails(pages);
}

void OptionsWidget::manualDeskewAngleSetExternally(const double degrees) {
  m_params.setDeskewAngle(degrees);
  m_params.setMode(MODE_MANUAL);
  deskewPanel->loadPage(m_params);
  m_settings->setPageParams(m_pageId, m_params);

  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::manualObliqueAngleSetExternally(const double degrees) {
  m_params.setObliqueAngle(degrees);
  m_params.setObliqueMode(MODE_MANUAL);
  deskewPanel->loadPage(m_params);
  m_settings->setPageParams(m_pageId, m_params);

  emit invalidateThumbnail(m_pageId);
}

void OptionsWidget::preUpdateUI(const PageId& pageId) {
  m_pageId = pageId;
  deskewPanel->clearPage();
  applyDeskewBtn->setEnabled(false);
}

void OptionsWidget::postUpdateUI(const Params& params) {
  m_params = params;
  deskewPanel->loadPage(params);
  applyDeskewBtn->setEnabled(true);
}

void OptionsWidget::modeChanged(const bool autoMode) {
  m_params.setMode(autoMode ? MODE_AUTO : MODE_MANUAL);
  if (autoMode) {
    if (m_params.obliqueMode() == MODE_AUTO) {
      m_params.setObliqueAngle(0.0);
      deskewPanel->loadPage(m_params);
    }
    m_settings->setPendingAutoOblique(m_pageId, m_params.autoOblique());
    // Empty dependencies make the task measure the page again. Unlike clearing the parameters,
    // this keeps the page's detection method.
    m_params.setDependencies(Dependencies());
  }
  m_settings->setPageParams(m_pageId, m_params);
  if (autoMode) {
    emit reloadRequested();
  }
}

void OptionsWidget::detectionChanged(SkewDetection detection) {
  m_params.setDetection(detection);
  // The method is only selectable in automatic mode: measure the page again with it.
  m_params.setDependencies(Dependencies());
  m_settings->setPageParams(m_pageId, m_params);
  emit reloadRequested();
}

void OptionsWidget::obliqueModeChanged(const bool autoMode) {
  // The choice only applies to this page. The start value of the project is changed in the
  // start values or spread with "Apply To..." - before, it was changed here as well, and other
  // pages silently lost their automatic oblique angle when measured again.

  // Either way the angle starts from zero: Auto measures it again, and Manual must drop an
  // automatically found angle - otherwise the shear would silently stay in place.
  m_params.setObliqueMode(autoMode ? MODE_AUTO : MODE_MANUAL);
  m_params.setObliqueAngle(0.0);
  deskewPanel->loadPage(m_params);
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

void OptionsWidget::setupUiConnections() {
  m_links.bind(deskewPanel, &DeskewPanel::angleEdited, this, [this](double degrees) {
    manualDeskewAngleSetExternally(degrees);
    emit manualDeskewAngleSet(degrees);
  });
  m_links.bind(deskewPanel, &DeskewPanel::obliqueAngleEdited, this, [this](double degrees) {
    manualObliqueAngleSetExternally(degrees);
    emit manualObliqueAngleSet(degrees);
  });
  m_links.bind(deskewPanel, &DeskewPanel::modeChanged, this, &OptionsWidget::modeChanged);
  m_links.bind(deskewPanel, &DeskewPanel::obliqueModeChanged, this, &OptionsWidget::obliqueModeChanged);
  m_links.bind(deskewPanel, &DeskewPanel::detectionChanged, this, &OptionsWidget::detectionChanged);
  m_links.bind(applyDeskewBtn, &QAbstractButton::clicked, this, &OptionsWidget::showDeskewDialog);
}

}  // namespace deskew
