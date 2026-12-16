// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_EXPORTVIEW_H_
#define SCANTAILOR_APP_EXPORTVIEW_H_

#include <QString>
#include <QWidget>
#include <memory>
#include <set>
#include <vector>

#include "ExportPage.h"
#include "ExportQuality.h"
#include "ProcessingOptions.h"


class ExportPageModel;
class ThumbnailPixmapCache;
class ExportRunController;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListView;
class QProgressBar;
class QPushButton;
class OcrPanel;
class PdfCompressionPanel;
class ExportFormatsPanel;
class ElidedPathLabel;
class ProjectPages;
class TestAppUiQt;

/**
 * \brief The Export step: picks and orders the output files of the project and writes them in the
 * chosen formats (PDF, TXT, hOCR, ALTO).
 *
 * The view itself (page list, footer buttons) goes into the main area of the main window,
 * the options panel (optionsWidget()) into the options area on the left, and the export target and
 * quality panel (rightPanelWidget()) into a dock on the right. Only already existing output files
 * are used. The page selection and order are kept as long as the view exists (while
 * the project is open), but they aren't stored; the options are project settings, saved as
 * soon as they are changed.
 */
class ExportView : public QWidget {
  Q_OBJECT
  friend class TestAppUiQt;

 public:
  /**
   * \param thumbnailCache The cache that holds the thumbnails of the output files.
   * \param processingOptions The settings of the project, which hold those of the PDF.
   */
  ExportView(std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
             std::shared_ptr<ProcessingOptions> processingOptions,
             QWidget* parent = nullptr);

  ~ExportView() override;

  /** The options panel. It's owned by this view. */
  QWidget* optionsWidget() const;

  /** The right sidebar panel (Source Files, Export Files and Quality). It's owned by this view. */
  QWidget* rightPanelWidget() const;

  /**
   * Sets the pages of the project, in project order, already analyzed (see
   * StageSequence::pdfExportPages()). Pages that were shown before keep their place
   * and their tick (see PdfPageOrder).
   * Ignored while an export runs or pre-export confirmation dialogs are open.
   */
  void setPages(std::vector<ExportPage> pages);

  /**
   * Sets the suggested folder and name, given as one path without extension (see
   * project_files::defaultExportBase()), unless the user has chosen them.
   */
  void setDefaultBase(const QString& base);

  /** Sets the loaded project file and pages so export checks can guard against overwriting them. */
  void setProjectContext(const QString& projectFile, std::shared_ptr<ProjectPages> pages);

  bool isRunning() const;

  /**
   * The pages whose output is missing or outdated, as the page list shows them. The files aren't
   * inspected again.
   */
  std::set<PageId> pagesToOutput() const;

  /** Cancels a running export and waits until it has stopped. */
  void cancelAndWait();

 signals:
  /** Emitted when an export starts and when it has finished. */
  void runningChanged(bool running);

  /** The export options of the project (formats, compression, text recognition) were changed. */
  void projectOptionsChanged();

  /** The user wants the pages that aren't output yet to be processed in the Output step. */
  void outputMissingPagesRequested();

 private slots:
  void browse();

  void startExport();

  void updateControls();

  /** Stores the options in the project. */
  void saveSettings();

 private:
  void moveSelection(int step);
  void updateMoveButtons();

  QWidget* createOptionsWidget();
  QWidget* createRightPanelWidget();
  QWidget* createOutputPagesGroup();
  QWidget* createQualityGroup();

  /** Greys out the panels that the chosen formats don't use. */
  void updateFormatDependents();

  int updateSelectionControls(bool running);

  void updateTargetPreview(const ProcessingOptions::Formats& formats,
                           const QString& base,
                           const QString& targetProblem);

  /**
   * Shows a message in place of the preview of the files. It stands until the folder, the name, an
   * option or the ticked pages change; then the preview comes back (showPreview()).
   */
  void showStatus(const QString& text, Qt::TextFormat format = Qt::PlainText);

  /** Back to the preview of the files the export will create. */
  void showPreview();

  /** Sets the preview. */
  void showPreviewText(const QString& text, Qt::TextFormat format = Qt::PlainText);

  /** Shows the compressions of the ticked pages in the Quality panel. */
  void updateQualityPanel();

  void updateQualityWarnings(const ExportQuality::QualitySummary& summary);

  void setRunning(bool running);

  std::shared_ptr<ProcessingOptions> m_processingOptions;
  ExportPageModel* m_model = nullptr;
  QListView* m_pageList = nullptr;
  QLabel* m_selectionLabel = nullptr;
  QPushButton* m_allButton = nullptr;
  QPushButton* m_noneButton = nullptr;
  QLabel* m_outputUpToDateLabel = nullptr;
  QLabel* m_missingLabel = nullptr;
  QLabel* m_outdatedLabel = nullptr;
  QPushButton* m_outputMissingButton = nullptr;
  QPushButton* m_forwardButton = nullptr;
  QPushButton* m_backButton = nullptr;
  ElidedPathLabel* m_folderLabel = nullptr;
  QLineEdit* m_nameEdit = nullptr;
  QPushButton* m_browseButton = nullptr;
  QProgressBar* m_progressBar = nullptr;
  /**
   * Beside the folder and the name: which files the export will create or what is wrong with the
   * fields (the preview), or else a message, such as the result of the last export.
   */
  QLabel* m_statusLabel = nullptr;
  bool m_showingStatus = false;
  /** The ticked pages when the message was shown. */
  QStringList m_statusPages;
  QPushButton* m_createButton = nullptr;
  QPushButton* m_cancelButton = nullptr;

  std::unique_ptr<QWidget> m_optionsWidget;
  std::unique_ptr<QWidget> m_rightPanelWidget;
  ExportFormatsPanel* m_formatsPanel = nullptr;
  // Greyed out while the formats don't use them.
  QWidget* m_ocrGroup = nullptr;
  QWidget* m_compressionGroup = nullptr;
  QWidget* m_qualityGroup = nullptr;
  PdfCompressionPanel* m_compressionPanel = nullptr;
  /** The Quality panel: a row for each kind of picture (color, posterized, black and white), for the TIFF and the PDF.
   */
  QFormLayout* m_qualityLayout = nullptr;
  QLabel* m_tiffQuality[3] = {};
  QLabel* m_pdfQuality[3] = {};
  QLabel* m_tiffNoPages = nullptr;
  QLabel* m_pdfNoPages = nullptr;
  QLabel* m_tiffWarning = nullptr;
  QLabel* m_pdfWarning = nullptr;
  /** The OCR options. */
  OcrPanel* m_ocrPanel = nullptr;

  /** Set once the user has typed or chosen the folder or the name; setDefaultBase() doesn't replace them then. */
  bool m_fileChosen = false;

  std::unique_ptr<ExportRunController> m_runController;
};


#endif  // SCANTAILOR_APP_EXPORTVIEW_H_
