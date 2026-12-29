// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTextStream>
#include <cmath>

#include "CliJsonHelpers.h"
#include "CommandLineInternal.h"
#include "ExportJob.h"
#include "PageSpec.h"
#include "PathNames.h"
#include "PreviewRenderer.h"
#include "ProjectFiles.h"
#include "ProjectJsonValues.h"

namespace {

using cli_internal::reject;
using cli_json::nativePath;

/** Checks that --report-file, if given, can be written at the end of the run. */
bool validateReportFile(const CommandLineRun::Options& options, QTextStream& err) {
  // REVIEW-NOTE (2026-11): a usage error or an unusable project returns before the report is written
  // -> exit codes 1 and 2 have no report. Not fixed because the spec leaves this open; a report with
  // only "run" would give scripts one artifact for every exit.
  // The folder of the report file must exist; the tool writes the report into it at the end, so
  // that it must be possible is checked now, before a long run.
  if (!options.reportFile) {
    return true;
  }
  if (options.reportFile->trimmed().isEmpty()) {
    return reject(err,
                  CommandLineRun::tr("The report file could not be written: %1").arg(nativePath(*options.reportFile)));
  }
  const QString reason = path_names::invalidNewPathReason(*options.reportFile);
  if (!reason.isEmpty()) {
    return reject(err, reason);
  }
  const QFileInfo report(*options.reportFile);
  if (!report.absoluteDir().exists()) {
    return reject(
        err,
        CommandLineRun::tr("The folder of the report file doesn't exist: %1").arg(nativePath(report.absolutePath())));
  }
  if (!path_names::canWriteFile(*options.reportFile)) {
    return reject(err,
                  CommandLineRun::tr("The report file could not be written: %1").arg(nativePath(*options.reportFile)));
  }
  return true;
}

/** Validates folder-mode-only options (--output-folder, --profile, --dpi) and --dpi/--dpi-fix exclusion. */
bool validateFolderModeOnlyOptions(const CommandLineRun::Options& options, QTextStream& err) {
  if (options.dpi && options.dpiFix) {
    return reject(err, CommandLineRun::tr("The options --dpi and --dpi-fix exclude each other."));
  }
  if (!options.inputFolder.isEmpty()) {
    return true;
  }
  // The project of a file: its values are its own; the options of the creation don't apply,
  // except --output-folder with --no-save to direct dry-run output into a separate folder,
  // and --dpi-fix to repair missing or doubtful DPIs.
  if (options.outputFolder && options.saveProject) {
    return reject(
        err, CommandLineRun::tr("The option --output-folder is only for the folder mode, which creates the project."));
  }
  if (!options.profile.isEmpty()) {
    return reject(err, CommandLineRun::tr(
                           "The option --profile is only for the folder mode; the project knows its start values."));
  }
  if (options.dpi) {
    return reject(err, CommandLineRun::tr(
                           "The option --dpi is only for the folder mode; the project knows the DPI of its images."));
  }
  return true;
}

/** Validates --color-detect-* overrides (requires --color-mode-detect and finite in-range values). */
bool validateColorDetectOptions(const CommandLineRun::Options& options, QTextStream& err) {
  const bool hasOverrides = options.colorDetectMinColor.has_value() || options.colorDetectUsePictureZones.has_value()
                            || options.colorDetectMinPicture.has_value();
  if (!hasOverrides) {
    return true;
  }
  if (!options.colorModeDetect) {
    return reject(err, CommandLineRun::tr("--color-detect-* options require --color-mode-detect."));
  }
  if (options.colorDetectMinColor
      && (!std::isfinite(*options.colorDetectMinColor) || (*options.colorDetectMinColor < 0.0)
          || (*options.colorDetectMinColor > 1.0))) {
    return reject(err,
                  CommandLineRun::tr("Invalid --color-detect-min-color value: must be a finite number in [0.0, 1.0]."));
  }
  if (options.colorDetectMinPicture
      && (!std::isfinite(*options.colorDetectMinPicture) || (*options.colorDetectMinPicture < 0.01)
          || (*options.colorDetectMinPicture > 0.95))) {
    return reject(
        err, CommandLineRun::tr("Invalid --color-detect-min-picture value: must be a finite number in [0.01, 0.95]."));
  }
  return true;
}

/** Validates --color-mode-detect and --orientation-detect options. */
bool validateDetectionOptions(const CommandLineRun::Options& options, QTextStream& err) {
  if (!validateColorDetectOptions(options, err)) {
    return false;
  }
  // --color-mode-detect runs from the Margins step on, the geometry only exists there.
  if (options.colorModeDetect) {
    if (options.lastStep < CommandLineRun::Options::MARGINS) {
      return reject(err, CommandLineRun::tr("The option --color-mode-detect needs --last-step margins or later."));
    }
    if (options.firstStep && (*options.firstStep == CommandLineRun::Options::OUTPUT)) {
      return reject(err, CommandLineRun::tr("--color-mode-detect cannot be combined with --first-step=output."));
    }
  }
  // --orientation-detect runs before the first step (fix-orientation).
  if (!options.orientationDetect.isEmpty()) {
    if (options.firstStep && (*options.firstStep != CommandLineRun::Options::FIX_ORIENTATION)) {
      return reject(
          err, CommandLineRun::tr("--orientation-detect cannot be combined with --first-step after fix-orientation."));
    }
    if (options.orientationDetect != QStringLiteral("pages") && options.orientationDetect != QStringLiteral("book")) {
      return reject(
          err, CommandLineRun::tr("Unknown method after --orientation-detect: %1. The methods are: pages and book.")
                   .arg(options.orientationDetect));
    }
  }
  return true;
}

/** Validates --first-step, --last-step, --no-save, and export option combinations. */
bool validateStepAndSaveOptions(const CommandLineRun::Options& options, const bool folderMode, QTextStream& err) {
  // The export options lead the run to the export; an explicit earlier last step contradicts them.
  if ((options.exportDir || options.exportName || options.formats)
      && (options.lastStep != CommandLineRun::Options::EXPORT)) {
    return reject(err, CommandLineRun::tr(
                           "The options --export-folder, --export-name and --export-formats need --last-step export."));
  }
  if (!options.saveProject) {
    if (options.lastStep == CommandLineRun::Options::EXPORT) {
      return reject(err, CommandLineRun::tr("The option --no-save can't be used with --last-step export."));
    }
    if ((options.lastStep == CommandLineRun::Options::OUTPUT) && !options.outputFolder) {
      return reject(
          err, CommandLineRun::tr(
                   "With --no-save, the output step needs --output-folder, or stop earlier with --last-step margins."));
    }
  }
  if (options.firstStep) {
    if (folderMode) {
      return reject(err, CommandLineRun::tr("The option --first-step is only for existing projects."));
    }
    if (*options.firstStep == CommandLineRun::Options::EXPORT) {
      return reject(err, CommandLineRun::tr(
                             "The option --first-step must be a processing step (fix-orientation through output)."));
    }
    if (*options.firstStep > options.lastStep) {
      return reject(err, CommandLineRun::tr("The step after --first-step can't be later than --last-step."));
    }
  }
  return true;
}

/** Validates --save-as in project mode (rejected in folder mode, with --no-save, or without .ScanTailor). */
bool validateSaveAsOption(const CommandLineRun::Options& options, const bool folderMode, QTextStream& err) {
  if (!options.saveAs) {
    return true;
  }
  if (folderMode) {
    return reject(
        err, CommandLineRun::tr("The option --save-as is only for project mode; use --project-file in folder mode."));
  }
  return cli_internal::validateSaveAsTarget(options.saveAs, options.saveProject, err);
}

/** Validates project-structure mutation options (--insert-image, --insert-before, --insert-after, --remove-pages). */
bool validateStructureOptions(const CommandLineRun::Options& options, const bool folderMode, QTextStream& err) {
  const bool hasInsert = !options.insertImages.isEmpty();
  if (folderMode) {
    if (hasInsert) {
      return reject(err, CommandLineRun::tr("The option --insert-image is only for existing projects."));
    }
    if (options.insertBefore) {
      return reject(err, CommandLineRun::tr("The option --insert-before is only for existing projects."));
    }
    if (options.insertAfter) {
      return reject(err, CommandLineRun::tr("The option --insert-after is only for existing projects."));
    }
    if (options.removePages) {
      return reject(err, CommandLineRun::tr("The option --remove-pages is only for existing projects."));
    }
    return true;
  }

  for (const QString& path : options.insertImages) {
    if (path.trimmed().isEmpty()) {
      return reject(err, CommandLineRun::tr("The option --insert-image needs a value."));
    }
  }
  if (options.insertBefore && options.insertAfter) {
    return reject(err, CommandLineRun::tr("The options --insert-before and --insert-after exclude each other."));
  }
  if (options.insertBefore) {
    if (options.insertBefore->trimmed().isEmpty()) {
      return reject(err, CommandLineRun::tr("The option --insert-before needs a value."));
    }
    if (!hasInsert) {
      return reject(err, CommandLineRun::tr("The option --insert-before requires --insert-image."));
    }
  }
  if (options.insertAfter) {
    if (options.insertAfter->trimmed().isEmpty()) {
      return reject(err, CommandLineRun::tr("The option --insert-after needs a value."));
    }
    if (!hasInsert) {
      return reject(err, CommandLineRun::tr("The option --insert-after requires --insert-image."));
    }
  }
  if (options.removePages) {
    QString specError;
    if (!CommandLineRun::validatePageSpec(*options.removePages, &specError)) {
      return reject(err, specError);
    }
  }
  return true;
}

}  // namespace

namespace cli_internal {

bool validateSaveAsTarget(const std::optional<QString>& saveAs, const bool saveProject, QTextStream& err) {
  if (!saveAs) {
    return true;
  }
  if (!saveProject) {
    return reject(err, CommandLineRun::tr("The options --save-as and --no-save exclude each other."));
  }
  if (saveAs->trimmed().isEmpty()) {
    return reject(err, CommandLineRun::tr("The file after --save-as is empty."));
  }
  if (!saveAs->endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    return reject(err, CommandLineRun::tr("The file after --save-as must end with .ScanTailor: %1").arg(*saveAs));
  }
  const QString reason = path_names::invalidNewPathReason(*saveAs);
  if (!reason.isEmpty()) {
    return reject(err, reason);
  }
  return true;
}

bool validateRunOptions(const CommandLineRun::Options& options, QTextStream& err) {
  if (!validateReportFile(options, err) || !validateFolderModeOnlyOptions(options, err)) {
    return false;
  }
  if (!validateDetectionOptions(options, err)) {
    return false;
  }
  const bool folderMode = !options.inputFolder.isEmpty();
  if (!validateSaveAsOption(options, folderMode, err) || !validateStructureOptions(options, folderMode, err)) {
    return false;
  }
  // --threads: the budget of this run; the setting of the program stays as it is.
  if (options.threads && (*options.threads < 1)) {
    return reject(err,
                  CommandLineRun::tr("The number of threads after --threads is too small; it must be at least 1."));
  }
  if (options.pages) {
    QString specError;
    if (!CommandLineRun::validatePageSpec(*options.pages, &specError)) {
      return reject(err, specError);
    }
  }
  return validateStepAndSaveOptions(options, folderMode, err);
}

bool resolveExportTarget(const QString& projectFile,
                         const std::optional<QString>& exportDir,
                         const std::optional<QString>& exportName,
                         QString* folderOut,
                         QString* nameOut,
                         QString* exportBaseOut,
                         QTextStream& err) {
  if (exportDir && exportDir->trimmed().isEmpty()) {
    return reject(err, CommandLineRun::tr("The folder after --export-folder is empty."));
  }
  if (exportName && exportName->trimmed().isEmpty()) {
    return reject(err, CommandLineRun::tr("The name after --export-name is empty."));
  }
  const QFileInfo defaultBase(project_files::defaultExportBase(QFileInfo(projectFile).absoluteFilePath(), QString()));
  const QString name = ExportPaths::nameFromInput(exportName ? *exportName : defaultBase.fileName());
  const QString folder = exportDir ? QFileInfo(*exportDir).absoluteFilePath() : defaultBase.path();
  QString reason = path_names::invalidNameReason(name);
  if (reason.isEmpty()) {
    reason = path_names::invalidNewPathReason(folder);
  }
  if (!reason.isEmpty()) {
    return reject(err, reason);
  }
  if (folderOut) {
    *folderOut = folder;
  }
  if (nameOut) {
    *nameOut = name;
  }
  if (exportBaseOut) {
    *exportBaseOut = QDir(folder).filePath(name);
  }
  return true;
}

bool checkExportOptions(const CommandLineRun::Options& options,
                        const QString& projectFile,
                        QString* exportBase,
                        ProcessingOptions::Formats* formats,
                        QTextStream& err) {
  if (!options.exports()) {
    return true;
  }
  if (options.formats && !CommandLineRun::parseFormats(*options.formats, formats)) {
    return reject(err, CommandLineRun::tr("The list after --export-formats may only hold pdf, txt, hocr and alto: %1")
                           .arg(*options.formats));
  }

  // As in the app: next to the project file and named like it.
  QString folder;
  if (!resolveExportTarget(projectFile, options.exportDir, options.exportName, &folder, nullptr, exportBase, err)) {
    return false;
  }
  // Without --export-folder it is the folder of the project file. If that is missing, reading the
  // project fails, which is told with the right exit code. A folder named on the command line must
  // take the files or be possible to create, which is checked now, before a long run; it is only
  // created once the project and the pages are known to be usable.
  if (options.exportDir && !path_names::canCreateOrWriteDir(folder)) {
    if (QFileInfo(folder).isDir()) {
      err << CommandLineRun::tr("The export folder can't be written to: %1").arg(nativePath(folder)) << Qt::endl;
    } else {
      err << CommandLineRun::tr("Unable to create the export folder: %1").arg(nativePath(folder)) << Qt::endl;
    }
    return false;
  }
  return true;
}

}  // namespace cli_internal

bool CommandLineRun::parseFormats(const QString& list, ProcessingOptions::Formats* formats) {
  ProcessingOptions::Formats parsed;
  parsed.pdf = false;
  static const QRegularExpression separator(QStringLiteral("[,+]"));
  const auto names = list.split(separator);
  for (const QString& name : names) {
    if (!project_json::enableFormat(parsed, name)) {
      return false;
    }
  }
  *formats = parsed;
  return true;
}

bool CommandLineRun::validatePageSpec(const QString& spec, QString* error) {
  return page_spec::validate(spec, error);
}

bool CommandLineRun::resolvePageSpec(const QString& spec,
                                     const PageSequence& pages,
                                     std::set<PageId>* selected,
                                     QString* error) {
  return page_spec::resolve(spec, pages, selected, error);
}

QString CommandLineRun::Options::stepName(const LastStep step) {
  if (step == EXPORT) {
    return QStringLiteral("export");
  }
  return step >= FIX_ORIENTATION && step <= OUTPUT ? PreviewRenderer::stepName(static_cast<PreviewRenderer::Step>(step))
                                                   : QString();
}

bool CommandLineRun::Options::parseLastStep(const QString& name, LastStep* step) {
  if (name == QLatin1String("export")) {
    *step = EXPORT;
    return true;
  }
  PreviewRenderer::Step parsed;
  if (!PreviewRenderer::parseStep(name, &parsed)) {
    return false;
  }
  *step = static_cast<LastStep>(parsed);
  return true;
}
