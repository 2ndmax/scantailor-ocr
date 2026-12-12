// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_OPTIONSWIDGET_H_
#define SCANTAILOR_PAGE_LAYOUT_OPTIONSWIDGET_H_

#include <ConnectionManager.h>
#include <UnitsListener.h>

#include <QIcon>
#include <QPalette>
#include <QPointer>
#include <QSize>
#include <QWidget>
#include <memory>
#include <set>
#include <filters/page_layout/ui/AlignmentControls.h>

#include "../Alignment.h"
#include "FilterOptionsWidget.h"
#include "ImageMetadata.h"
#include "Margins.h"
#include "PageId.h"
#include "PageSelectionAccessor.h"
#include "ui_OptionsWidget.h"

class QComboBox;
class QToolButton;
class ProjectPages;

namespace page_layout {
class Settings;

class OptionsWidget : public FilterOptionsWidget, public UnitsListener, private Ui::OptionsWidget {
  Q_OBJECT
 public:
  OptionsWidget(std::shared_ptr<Settings> settings,
                std::shared_ptr<ProjectPages> pages,
                const PageSelectionAccessor& pageSelectionAccessor);

  ~OptionsWidget() override;

  void preUpdateUI(const PageInfo& pageInfo, const Margins& marginsMm, const Alignment& alignment);

  void postUpdateUI();

  bool leftRightLinked() const;

  bool topBottomLinked() const;

  const Margins& marginsMM() const;

  const Alignment& alignment() const;

  void onUnitsChanged(Units units) override;

 signals:

  void leftRightLinkToggled(bool linked);

  void topBottomLinkToggled(bool linked);

  void alignmentChanged(const Alignment& alignment);

  void marginsSetLocally(const Margins& marginsMm);

  void aggregateHardSizeChanged();

 public slots:

  void marginsSetExternally(const Margins& marginsMm);

 private slots:

  void updateCommonSizeDisplay();

  void horMarginsChanged(double val);

  void vertMarginsChanged(double val);

  void autoMarginsToggled(bool checked);

  void alignmentModeChanged();

  void topBottomLinkClicked();

  void leftRightLinkClicked();

  void matchSizeModeChanged(int index);

  void showApplyMatchSizeDialog();

  void applyMatchSize(const std::set<PageId>& pages);

  void showApplyMarginsDialog();

  void showApplyAlignmentDialog();

  void ownTargetSizeToggled(bool checked);

  void outputSizeFieldChanged();

  void onFixDpiClicked();

  void sourceDpiActivated();

  void sourceDpiEditingFinished();

  void applyMargins(const std::set<PageId>& pages,
                    bool applyLeft = true,
                    bool applyRight = true,
                    bool applyTop = true,
                    bool applyBottom = true);

  void applyAlignment(const std::set<PageId>& pages);

 private:
  void updateMarginsDisplay();

  void updateLinkDisplay(QToolButton* button, bool linked);

  void updateMarginsControlsEnabled();

  // The output size group: common size, own target size and limits.
  void updateOutputSizeDisplay();

  // The factor this page is scaled with, from its current margins and alignment.
  void updateScaleFactorDisplay();

  void setupUiConnections();

  void setupIcons();

  void setupSourceDpiControls();

  void updateSourceDpiDisplay();

  void commitSourceDpiIfValid();

  void decorateSourceDpiField(QComboBox* field, ImageMetadata::DpiStatus dpiStatus);

  bool isSourceDpiFieldFocused() const;

  std::shared_ptr<Settings> m_settings;
  std::shared_ptr<ProjectPages> m_pages;
  PageSelectionAccessor m_pageSelectionAccessor;
  QIcon m_chainIcon;
  QIcon m_brokenChainIcon;
  page_layout::AlignmentControls m_alignmentControls;
  PageId m_pageId;
  Dpi m_dpi;
  QSize m_sourceImagePixelSize;
  QPalette m_sourceDpiNormalPalette;
  QPalette m_sourceDpiErrorPalette;
  QPointer<QWidget> m_sourceDpiFocusWidget;
  Margins m_marginsMM;
  Alignment m_alignment;
  bool m_leftRightLinked;
  bool m_topBottomLinked;

  ConnectionManager m_connectionManager;
};
}  // namespace page_layout
#endif  // ifndef SCANTAILOR_PAGE_LAYOUT_OPTIONSWIDGET_H_
