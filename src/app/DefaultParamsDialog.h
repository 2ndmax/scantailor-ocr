// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_DEFAULTPARAMSDIALOG_H_
#define SCANTAILOR_APP_DEFAULTPARAMSDIALOG_H_

#include <ConnectionManager.h>
#include <filters/output/ui/EnhancementControls.h>
#include <filters/output/ui/OutputControls.h>

#include <filters/page_layout/ui/AlignmentControls.h>
#include <filters/page_layout/ui/MarginPair.h>
#include <QWidget>
#include <memory>

#include "OrthogonalRotation.h"
#include "ProjectProfile.h"
#include "ui_DefaultParamsDialog.h"

class DefaultParamsProfileController;
class ExportFormatsPanel;
class OcrPanel;
class PdfCompressionPanel;
class TiffCompressionPanel;

class DefaultParamsDialog : public QDialog, private Ui::DefaultParamsDialog {
  Q_OBJECT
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

  void layoutModeToggled(bool manual);

  void deskewModeChanged(bool autoMode);

  void pageDetectAutoToggled(bool checked);

  void pageDetectManualToggled(bool checked);

  void pageDetectDisableToggled(bool checked);

  void autoMarginsToggled(bool checked);

  void alignmentModeChanged(int);

  void matchSizeModeChanged(int);

  void updateTargetSizeEnabled();

  void colorModeChanged(output::ColorMode colorMode);

  void thresholdMethodChanged(int idx);

  void pictureShapeChanged(int idx);

  void equalizeIlluminationToggled(bool checked);

  void equalizeIlluminationColorToggled(bool checked);

  void splittingToggled(bool checked);

  void bwForegroundToggled(bool checked);

  void colorForegroundToggled(bool checked);

  void colorSegmentationToggled(bool checked);

  void updateColorReductionControls();

  void showMethodValues();

  void colorReductionChanged(int index);

  void dpiSelectionChanged();

  void fillOffcutToggled(bool checked);

  void fillOutsidePageBoxToggled(bool checked);

  void dewarpingModeChanged();

  void depthPerceptionChangedSlot(int val);

  void despeckleToggled(bool checked);

  void despeckleSliderValueChanged(int value);

 private:
  output::BlackWhiteOptions::MethodValues methodValuesInFields() const;

  // The color mode of the pressed mode button.
  output::ColorMode currentColorMode() const;

  void updateFixOrientationDisplay(const DefaultParams::FixOrientationParams& params);

  void updatePageSplitDisplay(const DefaultParams::PageSplitParams& params);

  void updateDeskewDisplay(const DefaultParams::DeskewParams& params);

  void updateSelectContentDisplay(const DefaultParams::SelectContentParams& params);

  void updatePageDetectControls(AutoManualMode mode);

  void updatePageLayoutDisplay(const DefaultParams::PageLayoutParams& params);

  void updateOutputDisplay(const DefaultParams::OutputParams& params);

  /** The settings for whole projects, spread over several tabs. */
  void updateProcessingDisplay(const ProcessingOptions& options);

  ProcessingOptions buildProcessingOptions() const;

  /** The TIFF compression in the Output tab and the tab of the Export step. */
  void setupOutputPanels();

  /** Greys out the panels of the Export tab that the formats don't use, as the step does. */
  void updateExportPanels();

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

  void updateBinarizationPageSizes();

  void updateEqualizeIlluminationDisplay();

  page_layout::MarginPair m_horizontalMargins;
  page_layout::MarginPair m_verticalMargins;
  OrthogonalRotation m_orthogonalRotation;
  page_layout::AlignmentControls m_alignmentControls;
  // The output resolution shown before the current editing, restored after an invalid value.
  int m_outputDpi = 600;
  output::EnhancementControls m_enhancements;
  bool m_checkingDpi = false;
  bool m_fittedToContents = false;
  // The two stored "Equalize illumination" settings; which check box shows which depends on the
  // color mode.
  bool m_bwNormalizeIllumination = false;
  bool m_colorNormalizeIllumination = false;
  // The binarization method shown, to know which one the selector switches from.
  int m_binarizationMethod = 0;
  // The values of all binarization methods; those of the method shown are current only in the fields.
  output::BlackWhiteOptions m_methodValues;
  // "Reduce colors" of the text (0 none, 1 posterize, 2 K-means) and of whole color pages, kept
  // apart, as the list shows the one of the chosen color mode.
  int m_textColorReduction = 0;
  bool m_pagePosterize = false;
  Units m_currentUnits;
  std::unique_ptr<ProjectProfile> m_loadedProfile;
  QString m_shownDefaults;
  QString m_shownProcessing;
  TiffCompressionPanel* m_tiffCompressionPanel = nullptr;
  ExportFormatsPanel* m_exportFormatsPanel = nullptr;
  PdfCompressionPanel* m_pdfCompressionPanel = nullptr;
  OcrPanel* m_ocrPanel = nullptr;
  // Greyed out while the formats of the profile don't use them, as in the Export step.
  QWidget* m_ocrGroup = nullptr;
  QWidget* m_pdfCompressionGroup = nullptr;
  std::unique_ptr<DefaultParamsProfileController> m_profileController;

  ConnectionManager m_links;
};


#endif  // SCANTAILOR_APP_DEFAULTPARAMSDIALOG_H_
