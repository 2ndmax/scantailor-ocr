// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_DEFAULTPARAMSDIALOG_H_
#define SCANTAILOR_APP_DEFAULTPARAMSDIALOG_H_

#include <ConnectionManager.h>
#include <filters/output/ui/OutputControls.h>

#include <filters/page_layout/ui/LayoutControls.h>
#include <filters/page_split/ui/SplitControls.h>
#include <QWidget>
#include <memory>

#include "OrthogonalRotation.h"
#include "ProjectProfile.h"
#include "ui_DefaultParamsDialog.h"

class DefaultParamsProfileController;
class ExportOptionsPanel;
class TiffCompressionPanel;

class DefaultParamsDialog : public QDialog, private Ui::DefaultParamsDialog {
  Q_OBJECT
  using Form = ::Ui::DefaultParamsDialog;

 public:
  explicit DefaultParamsDialog(QWidget* parent = nullptr);

  ~DefaultParamsDialog() override;

  /** Commits the changes, unless the question about saving the profile is canceled. */
  void accept() override;

 protected:
  void showEvent(QShowEvent* event) override;

 private slots:

  void rotateLeft();

  void rotateRight();

  void deskewModeChanged(bool autoMode);

  void colorModeChanged(output::ColorMode colorMode);

  void dpiSelectionChanged();

  void despeckleToggled(bool checked);

  void despeckleSliderValueChanged(int value);

 private:
  void updateFixOrientationDisplay(const DefaultParams::FixOrientationParams& params);

  void updateDeskewDisplay(const DefaultParams::DeskewParams& params);

  void updatePageLayoutDisplay(const DefaultParams::PageLayoutParams& params);

  void updateOutputDisplay(const DefaultParams::OutputParams& params);

  /** The settings for whole projects, spread over several tabs. */
  void updateProcessingDisplay(const ProcessingOptions& options);

  ProcessingOptions buildProcessingOptions() const;

  /** The TIFF compression in the Output tab and the tab of the Export step. */
  void setupOutputPanels();

  void updateUnits(Units units);

  void setupUiConnections();

  void setRotation(const OrthogonalRotation& rotation);

  void setRotationPixmap();

  void loadParams(const ProjectProfile& stored);

  std::unique_ptr<ProjectProfile> buildParams() const;

  /** The profile to use or to save: as loaded while nothing was changed, else from the fields. */
  std::unique_ptr<ProjectProfile> currentParams() const;

  void setupIcons();

  void fitToContents();

  std::unique_ptr<page_split::SplitControls> m_split;
  std::unique_ptr<page_layout::LayoutControls> m_layout;
  OrthogonalRotation m_orthogonalRotation;
  // The output resolution shown before the current editing, restored after an invalid value.
  int m_outputDpi = 600;
  bool m_checkingDpi = false;
  bool m_fittedToContents = false;
  Units m_currentUnits;
  std::unique_ptr<ProjectProfile> m_loadedProfile;
  QString m_shownDefaults;
  QString m_shownProcessing;
  TiffCompressionPanel* m_tiffCompressionPanel = nullptr;
  ExportOptionsPanel* m_exportPanel = nullptr;
  std::unique_ptr<DefaultParamsProfileController> m_profileController;

  ConnectionManager m_links;
};

#endif  // SCANTAILOR_APP_DEFAULTPARAMSDIALOG_H_
