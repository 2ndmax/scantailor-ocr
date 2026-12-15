// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_EXPORTRUNCONTROLLER_H_
#define SCANTAILOR_APP_EXPORTRUNCONTROLLER_H_

#include <QObject>
#include <QString>
#include <QStringList>
#include <Qt>
#include <functional>
#include <memory>
#include <vector>

#include "ExportJob.h"
#include "ExportPage.h"
#include "ProcessingOptions.h"

class OcrPanel;
class ProjectPages;
class QProgressBar;
class QPushButton;
class QThread;
class QWidget;

/**
 * Coordinates export target validation, pre-export confirmations, OCR preparation,
 * and background ExportJob execution on a worker QThread for ExportView.
 */
class ExportRunController : public QObject {
  Q_OBJECT

 public:
  struct Host {
    QWidget* parentWidget = nullptr;
    std::shared_ptr<ProcessingOptions> processingOptions;
    OcrPanel* ocrPanel = nullptr;
    QProgressBar* progressBar = nullptr;
    QPushButton* cancelButton = nullptr;
    std::function<QString()> folderPath;
    std::function<QString()> exportName;
    std::function<std::vector<ExportPage>(int* outdatedCount)> collectSelectedPages;
    std::function<void(const QString&, Qt::TextFormat)> showStatus;
    std::function<void()> showPreview;
    std::function<void(bool)> setRunning;
  };

  explicit ExportRunController(Host host, QObject* parent = nullptr);

  ~ExportRunController() override;

  void setProjectContext(const QString& projectFile, std::shared_ptr<ProjectPages> pages);

  bool isRunning() const;

  bool isThreadRunning() const;

  /**
   * The folder and name of the exported files as one path without extension, see
   * ExportPaths::fromBase(). Empty if the fields don't give a usable one; \p problem then says why.
   */
  QString exportBase(QString* problem) const;

  void startExport();

  void cancelExport();

  /** Cancels a running export and waits until it has stopped. */
  void cancelAndWait();

  /** A heading with the items below it, one per line with a bullet. All are rich text already. */
  static QString bulletList(const QString& heading, const QStringList& items);

 private slots:
  void exportProgress(int pagesDone, int pagesTotal);

  void exportFinished();

 private:
  /** The chosen outputs that exist already, as they are named in the question about replacing them. */
  QStringList existingOutputs(const ExportPaths& paths, const ProcessingOptions::Formats& formats) const;

  bool confirmOutdatedAndExisting(const QString& title,
                                  const QString& base,
                                  const ExportPaths& paths,
                                  const ProcessingOptions::Formats& formats,
                                  int outdated);

  bool confirmMissingOcrLanguages(const QString& title);

  bool prepareOcrExportOptions(const QString& title, ExportOptions* options);

  /** The status after a successful export, with links that open the files and the folder. */
  void showCreatedFiles();

  Host m_host;
  std::unique_ptr<ExportJob> m_job;
  QThread* m_thread = nullptr;
  /** Set while startExport() runs pre-export confirmation dialogs (blocks setPages() and re-entry). */
  bool m_starting = false;
  /** Where the running export writes, and what. */
  ExportPaths m_runningPaths;
  ProcessingOptions::Formats m_runningFormats;
  QString m_projectFile;
  std::shared_ptr<ProjectPages> m_projectPages;
};

#endif  // SCANTAILOR_APP_EXPORTRUNCONTROLLER_H_
