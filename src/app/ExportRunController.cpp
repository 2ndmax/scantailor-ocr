// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportRunController.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QThread>
#include <QUrl>
#include <utility>

#include "OcrLanguages.h"
#include "OcrPanel.h"
#include "PathNames.h"
#include "ProjectPages.h"

ExportRunController::ExportRunController(Host host, QObject* parent) : QObject(parent), m_host(std::move(host)) {}

ExportRunController::~ExportRunController() {
  if (m_thread) {
    m_job->cancel();
    m_thread->wait();
    delete m_thread;
  }
}

void ExportRunController::setProjectContext(const QString& projectFile, std::shared_ptr<ProjectPages> pages) {
  m_projectFile = projectFile;
  m_projectPages = std::move(pages);
}

bool ExportRunController::isRunning() const {
  return (m_thread != nullptr) || m_starting;
}

bool ExportRunController::isThreadRunning() const {
  return m_thread != nullptr;
}

QString ExportRunController::exportBase(QString* problem) const {
  const QString folder = QDir::fromNativeSeparators(m_host.folderPath().trimmed());
  // An extension of a format, as someone may type it, is no part of the name.
  const QString name = ExportPaths::nameFromInput(m_host.exportName());
  if (folder.isEmpty()) {
    *problem = tr("Choose the folder for the export.");
    return QString();
  }
  if (QDir::isRelativePath(folder)) {
    *problem = tr("Enter the complete path of the folder.");
    return QString();
  }
  // Also for the existing folder: Windows calls "D:/Books." existing if "D:/Books" exists.
  QString reason = path_names::invalidNameReason(name);
  if (reason.isEmpty()) {
    reason = path_names::invalidNewPathReason(folder);
  }
  if (!reason.isEmpty()) {
    *problem = reason;
    return QString();
  }
  if (!QFileInfo(folder).isDir()) {
    *problem = tr("The folder %1 doesn't exist.").arg(QDir::toNativeSeparators(folder));
    return QString();
  }
  return QDir(QDir::cleanPath(folder)).filePath(name);
}

QStringList ExportRunController::existingOutputs(const ExportPaths& paths,
                                                 const ProcessingOptions::Formats& formats) const {
  QStringList existing;
  const auto selectedFiles = paths.selectedFiles(formats);
  for (const QString& file : selectedFiles) {
    if (QFileInfo::exists(file)) {
      existing.push_back(QFileInfo(file).fileName());
    }
  }
  if (formats.alto && QFileInfo::exists(paths.altoDir)) {
    const int count = static_cast<int>(QDir(paths.altoDir).entryList(QDir::Files | QDir::Hidden).size());
    existing.push_back(tr("%1 (folder with %n file(s))", nullptr, count).arg(QFileInfo(paths.altoDir).fileName()));
  }
  return existing;
}

bool ExportRunController::confirmOutdatedAndExisting(const QString& title,
                                                     const QString& base,
                                                     const ExportPaths& paths,
                                                     const ProcessingOptions::Formats& formats,
                                                     const int outdated) {
  // Asked first: whoever goes back to output the pages exports later.
  if (outdated > 0) {
    QMessageBox box(QMessageBox::Question, title,
                    tr("%n selected page(s) changed since the output. The export would show the state of the last "
                       "output.\n\nDo you want to export anyway? To include the changes, choose \"Back\" "
                       "and then \"Output missing and changed pages\".",
                       nullptr, outdated),
                    QMessageBox::NoButton, m_host.parentWidget);
    QPushButton* createButton = box.addButton(tr("Export anyway"), QMessageBox::AcceptRole);
    QPushButton* backButton = box.addButton(tr("Back"), QMessageBox::RejectRole);
    box.setDefaultButton(backButton);
    box.setEscapeButton(backButton);
    box.exec();
    if (box.clickedButton() != createButton) {
      return false;
    }
  }

  // Asked each time, even about files this view created: they may have been changed outside the
  // program since.
  const QStringList existing = existingOutputs(paths, formats);
  if (!existing.isEmpty()) {
    const QMessageBox::StandardButton answer
        = QMessageBox::question(m_host.parentWidget, title,
                                tr("These already exist in %1:\n\n%2\n\nDo you want to replace them?")
                                    .arg(QDir::toNativeSeparators(QFileInfo(base).path()), existing.join('\n')),
                                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
      return false;
    }
  }
  return true;
}

bool ExportRunController::confirmMissingOcrLanguages(const QString& title) {
  if (m_host.ocrPanel->missingLanguages().isEmpty()) {
    return true;
  }
  const QMessageBox::StandardButton answer = QMessageBox::question(
      m_host.parentWidget, title,
      tr("The languages %1 of the project aren't installed on this computer. Download them now?\n\nWithout "
         "them, the text is only recognized with the other ticked languages.")
          .arg(m_host.ocrPanel->missingLanguageNames()),
      QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
  if (answer == QMessageBox::Cancel) {
    return false;
  }
  if (answer == QMessageBox::Yes) {
    m_host.ocrPanel->downloadMissingLanguages();
    // The download may have been canceled or failed.
    if (!m_host.ocrPanel->missingLanguages().isEmpty()) {
      const QMessageBox::StandardButton goOn = QMessageBox::question(
          m_host.parentWidget, title,
          tr("The languages %1 still aren't installed. Recognize the text with the other ticked languages "
             "only?")
              .arg(m_host.ocrPanel->missingLanguageNames()),
          QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);
      if (goOn != QMessageBox::Yes) {
        return false;
      }
    }
  }
  return true;
}

bool ExportRunController::prepareOcrExportOptions(const QString& title, ExportOptions* options) {
  if (!confirmMissingOcrLanguages(title)) {
    return false;
  }
  const QStringList languages = m_host.ocrPanel->checkedLanguages();
  // Only copying the language files into one folder takes noticeable time.
  const bool copying = !languages.isEmpty() && OcrLanguages::commonDir(languages).isEmpty();
  if (copying) {
    m_host.showStatus(tr("Copying language files..."), Qt::PlainText);
    QApplication::setOverrideCursor(Qt::WaitCursor);
  }
  QString error;
  // REVIEW-NOTE (2026-11): copying the language files runs on the GUI thread -> the window doesn't respond for a
  // moment. Not fixed because it is short and shown by a wait cursor.
  const ExportOptions::OcrSetup setup = options->setUpOcr(languages, m_host.ocrPanel->pageLayout(), &error);
  if (copying) {
    QApplication::restoreOverrideCursor();
    m_host.showPreview();
  }
  if (setup == ExportOptions::OcrSetup::NO_LANGUAGE) {
    // Missing languages that were not downloaded leave none.
    QMessageBox::warning(m_host.parentWidget, title,
                         tr("Please tick at least one installed language for the text recognition."));
    return false;
  }
  if (setup == ExportOptions::OcrSetup::NOT_GATHERED) {
    QMessageBox::warning(m_host.parentWidget, title,
                         ExportOptions::ocrNotGatheredMessage(error, QStringLiteral("\n\n")));
    return false;
  }
  return true;
}

void ExportRunController::startExport() {
  if (m_thread || m_starting) {
    return;
  }
  m_starting = true;
  const auto startingGuard = qScopeGuard([this]() { m_starting = false; });

  const QString title = tr("Export");

  QString problem;
  const QString base = exportBase(&problem);
  if (base.isEmpty()) {
    QMessageBox::warning(m_host.parentWidget, title, problem);
    return;
  }
  const ExportPaths paths = ExportPaths::fromBase(base);
  const ProcessingOptions::Formats formats = m_host.processingOptions->formats;
  if (!formats.any()) {
    QMessageBox::warning(m_host.parentWidget, title, tr("Tick at least one format."));
    return;
  }

  int outdated = 0;
  std::vector<ExportPage> pages = m_host.collectSelectedPages(&outdated);
  if (pages.empty()) {
    QMessageBox::information(m_host.parentWidget, title, tr("Please tick the pages to include in the export."));
    return;
  }

  const ExportPaths::ProjectCollision collision
      = paths.checkProjectCollision(formats, m_projectFile, m_projectPages.get());
  if (collision.exists()) {
    QMessageBox::warning(m_host.parentWidget, title, ExportPaths::collisionMessage(collision));
    return;
  }

  if (!confirmOutdatedAndExisting(title, base, paths, formats, outdated)) {
    return;
  }

  ExportOptions options = ExportOptions::fromProject(*m_host.processingOptions);
  options.threadCount = ExportJob::defaultThreadCount();

  if (m_host.processingOptions->needsTextRecognition() && !prepareOcrExportOptions(title, &options)) {
    return;
  }

  const int pageCount = static_cast<int>(pages.size());
  m_job = std::make_unique<ExportJob>(std::move(pages), paths, options);
  connect(m_job.get(), &ExportJob::progress, this, &ExportRunController::exportProgress, Qt::QueuedConnection);
  ExportJob* job = m_job.get();
  m_thread = QThread::create([job]() { job->run(); });
  connect(m_thread, &QThread::finished, this, &ExportRunController::exportFinished);

  m_runningPaths = paths;
  m_runningFormats = formats;
  m_host.progressBar->setRange(0, pageCount);
  m_host.progressBar->setValue(0);
  m_host.showStatus(options.runsTextRecognition() ? tr("Recognizing the text and exporting...") : tr("Exporting..."),
                    Qt::PlainText);
  m_host.setRunning(true);
  m_thread->start();
}

void ExportRunController::cancelExport() {
  if (!m_thread) {
    return;
  }
  m_job->cancel();
  m_host.showStatus(tr("Canceling..."), Qt::PlainText);
  m_host.cancelButton->setEnabled(false);
}

void ExportRunController::cancelAndWait() {
  if (!m_thread) {
    return;
  }
  m_job->cancel();
  // REVIEW-NOTE (2026-11): the GUI thread waits for the export thread to end the page it is preparing -> the window
  // doesn't respond for up to one page, without a wait cursor. Not fixed because the user has just confirmed the
  // cancel, and text recognition stops at once on cancel.
  m_thread->wait();
  exportFinished();
}

void ExportRunController::exportProgress(const int pagesDone, const int pagesTotal) {
  if (!m_thread) {
    return;
  }
  m_host.progressBar->setRange(0, pagesTotal);
  m_host.progressBar->setValue(pagesDone);
}

void ExportRunController::exportFinished() {
  if (!m_thread) {
    return;
  }
  m_thread->wait();
  delete m_thread;
  m_thread = nullptr;
  const std::unique_ptr<ExportJob> job = std::move(m_job);
  m_host.setRunning(false);

  if (job->succeeded()) {
    showCreatedFiles();
  } else if (job->wasCancelled()) {
    m_host.progressBar->setValue(0);
    m_host.showStatus(tr("Canceled. Nothing was exported."), Qt::PlainText);
  } else {
    m_host.progressBar->setValue(0);
    m_host.showStatus(tr("The export failed."), Qt::PlainText);
    QStringList errors = job->errors();
    const int maxShown = 20;
    if (errors.size() > maxShown) {
      const int hidden = static_cast<int>(errors.size()) - maxShown;
      errors = errors.mid(0, maxShown);
      errors.push_back(tr("... and %n more.", nullptr, hidden));
    }
    QMessageBox::warning(m_host.parentWidget, tr("Export"),
                         tr("The export failed.") + QStringLiteral("\n\n") + errors.join('\n'));
  }
}

void ExportRunController::showCreatedFiles() {
  // Opening a link opens the file with its program, or the folder in the file manager.
  const auto link = [](const QString& path, const QString& text) {
    return QStringLiteral("<a href=\"%1\">%2</a>")
        .arg(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded).toHtmlEscaped(), text.toHtmlEscaped());
  };
  const auto fileLink = [&link](const QString& path) { return link(path, QFileInfo(path).fileName()); };

  const auto fileWithSize = [&fileLink](const QString& path) {
    return fileLink(path) + QStringLiteral(" (") + QLocale().formattedDataSize(QFileInfo(path).size()).toHtmlEscaped()
           + QLatin1Char(')');
  };

  QStringList created;
  const auto selectedFiles = m_runningPaths.selectedFiles(m_runningFormats);
  for (const QString& file : selectedFiles) {
    created.push_back(fileWithSize(file));
  }
  if (m_runningFormats.alto) {
    const int count = static_cast<int>(QDir(m_runningPaths.altoDir).entryList(QDir::Files).size());
    created.push_back(fileLink(m_runningPaths.altoDir) + QStringLiteral(" (")
                      + tr("%n file(s)", nullptr, count).toHtmlEscaped() + QLatin1Char(')'));
  }
  // The folder once at the start, as all files are in it.
  const QString folder = QFileInfo(m_runningPaths.pdf).absolutePath();
  m_host.showStatus(bulletList(tr("Created in %1:").arg(link(folder, QDir::toNativeSeparators(folder))), created),
                    Qt::RichText);
}

QString ExportRunController::bulletList(const QString& heading, const QStringList& items) {
  QString html = heading;
  for (const QString& item : items) {
    html += QStringLiteral("<br>&bull;&nbsp;") + item;
  }
  return html;
}
