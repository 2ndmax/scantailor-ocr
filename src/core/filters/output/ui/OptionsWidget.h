// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OPTIONSWIDGET_H_
#define SCANTAILOR_OUTPUT_OPTIONSWIDGET_H_

#include <QTimer>
#include <memory>
#include <set>

#include "../ImageViewTab.h"
#include "../LastImageViewTab.h"
#include "../OutputOptions.h"
#include "EnhancementControls.h"
#include "PageId.h"
#include "PageOptionsWidget.h"
#include "ui_OptionsWidget.h"

struct ProcessingOptions;
class TestOutputQt;
class TiffCompressionPanel;

namespace dewarping {
class DistortionModel;
}

namespace output {
class ApplyParamsDialog;
class OptionsWidgetBinarization;
class PhotoAdjustments;
class PhotoAdjustmentsControls;
class Settings;

class OptionsWidget : public PageOptionsWidget, private Ui::OptionsWidget {
  Q_OBJECT
  friend class ::TestOutputQt;

 public:
  /** How long after the last change of a setting the page is processed again, in milliseconds. */
  static constexpr int RELOAD_DELAY_MS = 750;

  OptionsWidget(std::shared_ptr<Settings> settings,
                std::shared_ptr<ProcessingOptions> processingOptions,
                const PageSelectionAccessor& pageSelectionAccessor,
                std::shared_ptr<LastImageViewTab> lastTab);

  ~OptionsWidget() override;

  void preUpdateUI(const PageId& pageId);

  void postUpdateUI();

  ImageViewTab lastTab() const;

  const DepthPerception& depthPerception() const;

  bool hasPendingReload() const { return m_delayedReloadRequest.isActive(); }

 signals:

  void despeckleLevelChanged(double level, bool* handled);

  void depthPerceptionChanged(double val);

 public slots:

  void tabChanged(output::ImageViewTab tab);

  void distortionModelChanged(const dewarping::DistortionModel& model);

 private:
  void colorModeChanged(ColorMode mode);

  void equalizeIlluminationToggled(bool checked);

  void reloadAndInvalidateThumbnail();

  void updateBinarizationOptionsDisplay(int idx);

  void reloadIfNecessary();

  void updateColorReductionControls();

  void commitPhotoAdjustments(const PhotoAdjustments& adjustments);

  template <typename OnAccepted>
  ApplyParamsDialog* openApplyDialog(const QString& title, OnAccepted&& onAccepted);

  template <typename PerPage>
  void applyToPages(const std::set<PageId>& pages, PerPage&& perPage);

  template <typename Mutator>
  void mutateBlackWhite(Mutator&& mutator, bool delay = false);

  template <typename Mutator>
  void mutateColorCommon(Mutator&& mutator, bool delay = false);

  void connectColorControls();

  void connectColorToggles();

  void connectEnhancements();

  void connectColorReduction();

  void connectDewarpingAndDespeckle();

  void dpiChanged(const std::set<PageId>& pages, const Dpi& dpi);

  void dewarpingChanged(const std::set<PageId>& pages, const DewarpingOptions& opt);

  void handleDespeckleLevelChange(double level, bool delay = false);

  void setForeground(SplittingMode mode);

  void selectBinarizationPanel(BinarizationMethod method);

  void requestReloadNow();

  void pagesChanged(const std::set<PageId>& pages);

  void updateDpiDisplay();

  void updateColorsDisplay();

  void updateDewarpingDisplay();

  void updateProcessingDisplay();

  void addOptionsWidgetBinarization(OptionsWidgetBinarization* widget);

  /** Shows the stored values in the option widgets of all binarization methods. */
  void updateBinarizationWidgets();

  /** The original background is only kept behind a black and white foreground. */
  void updateOriginalBackgroundEnabled();

  void setupUiConnections() override;

  void setupTiffCompressionPanel();

  void tiffCompressionChanged(bool delayReload);

  std::shared_ptr<Settings> m_settings;
  // The TIFF compression and the color mode detection of the project.
  std::shared_ptr<ProcessingOptions> m_processingOptions;
  OutputOptions m_options;
  output::EnhancementControls m_enhancements;
  // Shared with the Filter, whose tasks prepare what the tab shows.
  std::shared_ptr<LastImageViewTab> m_lastTab;
  // A member, so it stops with the widget: no delayed reload fires after the widget is gone.
  QTimer m_delayedReloadRequest;
  bool m_checkingDpi = false;
  PhotoAdjustmentsControls* m_photoAdjustmentsControls = nullptr;

  TiffCompressionPanel* m_tiffCompressionPanel = nullptr;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_OPTIONSWIDGET_H_
