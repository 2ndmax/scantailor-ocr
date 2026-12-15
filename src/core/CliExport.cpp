// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineInternal.h"

#include <QJsonObject>
#include <QObject>
#include <QTextStream>
#include <algorithm>
#include <utility>
#include <vector>

#include "CliJsonHelpers.h"
#include "ExportJob.h"
#include "ExportPage.h"
#include "OcrLanguages.h"
#include "PageSpec.h"
#include "ProcessingOptions.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "StageSequence.h"

namespace {

using cli_internal::reject;
using cli_internal::selectedOutputs;
using cli_json::pageName;
using cli_json::writeProgressLine;
using page_spec::isPageInSelection;

/** What the export of \p formats creates, for telling the user. */
QString describeOutputs(const ExportPaths& paths, const ProcessingOptions::Formats& formats) {
  return selectedOutputs(paths, formats).join(QStringLiteral(", "));
}

/**
 * Whether the export would replace the project file or one of its images, e.g. after a typing error.
 * If so, it tells \p err which file it is.
 */
bool exportReplacesProjectFile(const ExportPaths& paths,
                               const ProcessingOptions::Formats& formats,
                               const QString& projectFile,
                               const ProjectPages& pages,
                               QTextStream& err) {
  const ExportPaths::ProjectCollision collision = paths.checkProjectCollision(formats, projectFile, &pages);
  if (collision.exists()) {
    err << ExportPaths::collisionMessage(collision) << Qt::endl;
    return true;
  }
  return false;
}

QString noOcrLanguageMessage() {
  return CommandLineRun::tr(
      "The export needs text recognition, but the project has no language ticked. Tick one in "
      "ScanTailor OCR, in the Export step.");
}

/**
 * Whether text recognition can run with the languages of the project: they are installed, and
 * there is one. The app asks about languages that aren't installed and offers to download them;
 * here, they end the run. Sets nothing up. Returns false after telling \p err why not.
 */
bool checkOcrLanguages(const QStringList& languages, QTextStream& err) {
  const QStringList missing = OcrLanguages::missing(languages);
  if (!missing.isEmpty()) {
    QStringList names;
    for (const QString& code : missing) {
      names.push_back(OcrLanguages::displayName(code));
    }
    return reject(
        err, CommandLineRun::tr("The languages %1 of the project aren't installed on this computer. Download them in "
                                "ScanTailor OCR, in the Export step with \"More languages\", or turn them off there.")
                 .arg(names.join(QStringLiteral(", "))));
  }
  if (languages.isEmpty()) {
    return reject(err, noOcrLanguageMessage());
  }
  return true;
}

/**
 * Sets up the text recognition as the formats need it. Returns false after telling \p err why it
 * can't be done.
 */
bool setUpOcr(const ProcessingOptions& project, ExportOptions* options, QTextStream& err) {
  if (!options->formats.needsTextRecognition(options->pdf.textLayer)) {
    return true;
  }
  if (!checkOcrLanguages(project.ocr.languages, err)) {
    return false;
  }
  QString error;
  switch (options->setUpOcr(project.ocr.languages, project.ocr.pageLayout, &error)) {
    case ExportOptions::OcrSetup::DONE:
      return true;
    case ExportOptions::OcrSetup::NO_LANGUAGE:
      return reject(err, noOcrLanguageMessage());
    case ExportOptions::OcrSetup::NOT_GATHERED:
      err << ExportOptions::ocrNotGatheredMessage(error) << Qt::endl;
      return false;
  }
  return false;
}

}  // namespace

namespace cli_internal {

/** The files the chosen formats create, for telling the user and for the report. */
QStringList selectedOutputs(const ExportPaths& paths, const ProcessingOptions::Formats& formats) {
  QStringList outputs = paths.selectedOutputs(formats);
  for (QString& path : outputs) {
    path = cli_json::nativePath(path);
  }
  return outputs;
}

/** Resolves export formats/paths and verifies OCR languages and overwrite safety; nullopt on success. */
std::optional<CommandLineRun::ExitCode> prepareRunExport(const CommandLineRun::Options& options,
                                                         const QString& projectFile,
                                                         const QString& exportBase,
                                                         const ProjectSession& session,
                                                         QTextStream& out,
                                                         QTextStream& err,
                                                         ProcessingOptions::Formats* formats,
                                                         ExportPaths* exportPaths) {
  if (!options.formats) {
    // REVIEW-NOTE (2026-11): a project saved by 1.0.9 or 1.0.10 has no <processing-options> and no <default-params>,
    // one saved by 1.0.11 or 1.0.12 no <formats> -> the built-in defaults fill them in here, the default profile in
    // the app, so here only PDF is exported. Not fixed because no such projects are in use.
    *formats = session.stages->processingOptions()->formats;
    if (!formats->any()) {
      err << CommandLineRun::tr(
          "The project has no format ticked. Tick one in ScanTailor OCR, in the Export step, or name them "
          "with --export-formats.")
          << Qt::endl;
      return CommandLineRun::PROJECT_UNUSABLE;
    }
  }
  *exportPaths = ExportPaths::fromBase(exportBase);
  if (exportReplacesProjectFile(*exportPaths, *formats, projectFile, *session.pages, err)) {
    return CommandLineRun::USAGE_ERROR;
  }
  // The languages text recognition needs are known from the project; setting it up, which may
  // copy language files, waits for the export.
  const ProcessingOptions& project = *session.stages->processingOptions();
  if (formats->needsTextRecognition(project.pdf.textLayer) && !checkOcrLanguages(project.ocr.languages, err)) {
    return CommandLineRun::PROJECT_UNUSABLE;
  }
  // Before the processing, which may take long: a wrong name is noticed right away.
  out << CommandLineRun::tr("The export will create: %1").arg(describeOutputs(*exportPaths, *formats)) << Qt::endl;
  return std::nullopt;
}

/** Creates \p formats from the output files, with the project's settings. */
CommandLineRun::ExitCode exportFiles(const ExportPaths& paths,
                                     const ProcessingOptions::Formats& formats,
                                     const ProjectSession& session,
                                     const std::set<PageId>* selectedPages,
                                     QTextStream& out,
                                     QTextStream& err,
                                     const std::atomic<bool>& cancel,
                                     QTextStream* progressJson) {
  // Ctrl+C during the last page of processing: that page was still output, but no export is wanted.
  if (cancel) {
    err << CommandLineRun::tr("Canceled. Nothing was exported.") << Qt::endl;
    return CommandLineRun::CANCELLED;
  }

  std::vector<ExportPage> pages = session.stages->pdfExportPages(*session.pages, session.outFileNameGen);
  if (selectedPages) {
    pages.erase(std::remove_if(pages.begin(), pages.end(),
                               [selectedPages](const ExportPage& page) {
                                 return !isPageInSelection(page.pageId(), selectedPages);
                               }),
                pages.end());
  }
  // Not expected after all pages were output, but the export would lack them or show an older state.
  bool complete = true;
  for (const ExportPage& page : pages) {
    if ((page.kind() == ExportPage::MISSING) || page.isOutdated()) {
      err << CommandLineRun::tr("%1: The output file is missing or outdated.").arg(pageName(page.pageId())) << Qt::endl;
      complete = false;
    }
  }
  if (!complete) {
    return CommandLineRun::EXPORT_FAILED;
  }

  const ProcessingOptions& project = *session.stages->processingOptions();
  ExportOptions options = ExportOptions::fromProject(project);
  options.formats = formats;
  options.threadCount = ExportJob::defaultThreadCount();
  if (!setUpOcr(project, &options, err)) {
    return CommandLineRun::EXPORT_FAILED;
  }

  ExportJob job(std::move(pages), paths, options);
  job.setCancelFlag(&cancel);
  // run() emits it in this thread, so the lambda is called directly.
  QObject::connect(&job, &ExportJob::progress, [&](const int pagesDone, const int pagesTotal) {
    out << CommandLineRun::tr("Export: %1 of %2").arg(pagesDone).arg(pagesTotal) << Qt::endl;
    if (progressJson) {
      QJsonObject exportObject;
      exportObject["done"] = pagesDone;
      exportObject["total"] = pagesTotal;
      writeProgressLine(*progressJson, QStringLiteral("export"), exportObject);
    }
    if (cancel) {
      job.cancel();
    }
  });
  job.run();

  if (job.succeeded()) {
    out << CommandLineRun::tr("Created: %1").arg(describeOutputs(paths, formats)) << Qt::endl;
    return CommandLineRun::SUCCESS;
  }
  if (job.wasCancelled()) {
    err << CommandLineRun::tr("Canceled. Nothing was exported.") << Qt::endl;
    return CommandLineRun::CANCELLED;
  }
  err << CommandLineRun::tr("The export failed.") << Qt::endl;
  for (const QString& error : job.errors()) {
    err << "  " << error << Qt::endl;
  }
  return CommandLineRun::EXPORT_FAILED;
}

}  // namespace cli_internal
