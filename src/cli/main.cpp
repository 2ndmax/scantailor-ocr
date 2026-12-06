// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// The command line tool: processes a project as the app's batch processing does, without a window.
// What it does is in CommandLineRun; this only reads the command line and sets up the program as
// the app does.

#include <ApplicationSettings.h>
#include <CommandLineRun.h>
#include <CoreUtils.h>
#include <ImageSizeLimit.h>
#include <OcrEngine.h>
#include <SettingsSetup.h>
#include <Translations.h>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QTextStream>
#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <optional>

#include "version.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <signal.h>
#endif

namespace {
std::atomic<bool> cancelRequested(false);
static_assert(std::atomic<bool>::is_always_lock_free);

#ifdef _WIN32
BOOL WINAPI consoleCtrlHandler(const DWORD ctrlType) {
  switch (ctrlType) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
      cancelRequested.store(true);
      return TRUE;
    default:
      return FALSE;
  }
}
#else
void requestCancel(const int /*signalNumber*/) {
  cancelRequested.store(true);
}
#endif

#ifdef _WIN32
/**
 * Switches the console to UTF-8 while the tool runs. The code page belongs to the console window,
 * not to the program, so older programs started there later would show umlauts wrong without
 * switching back.
 */
class Utf8Console {
 public:
  Utf8Console() : m_previousCodePage(GetConsoleOutputCP()) { SetConsoleOutputCP(CP_UTF8); }

  ~Utf8Console() {
    // Zero means there was no console to switch.
    if (m_previousCodePage != 0) {
      SetConsoleOutputCP(m_previousCodePage);
    }
  }

  Utf8Console(const Utf8Console&) = delete;
  Utf8Console& operator=(const Utf8Console&) = delete;

 private:
  const UINT m_previousCodePage;
};
#endif

/**
 * The DPI of a --dpi/--dpi-fix value: a number, or horizontal and vertical values like 600x300.
 */
bool parseDpiValue(const QString& text, Dpi* dpi) {
  const QStringList parts = text.trimmed().toLower().split(QLatin1Char('x'), Qt::SkipEmptyParts);
  if (parts.isEmpty() || (parts.size() > 2)) {
    return false;
  }
  bool ok = false;
  const int horizontal = core::CoreUtils::dpiFromText(parts.at(0), &ok);
  if (!ok || (horizontal <= 0)) {
    return false;
  }
  int vertical = horizontal;
  if (parts.size() == 2) {
    vertical = core::CoreUtils::dpiFromText(parts.at(1), &ok);
    if (!ok || (vertical <= 0)) {
      return false;
    }
  }
  *dpi = Dpi(horizontal, vertical);
  return true;
}

bool parseDeviationThreshold(const QString& text, CommandLineRun::Options::DeviationThreshold* out) {
  const QStringList parts = text.trimmed().split(QLatin1Char(','));
  if (parts.size() != 2) {
    return false;
  }
  bool okCoef = false;
  bool okThresh = false;
  const double coef = parts.at(0).trimmed().toDouble(&okCoef);
  const double threshold = parts.at(1).trimmed().toDouble(&okThresh);
  if (!okCoef || !okThresh || !std::isfinite(coef) || !std::isfinite(threshold) || (coef < 0.0) || (threshold < 0.0)) {
    return false;
  }
  out->coef = coef;
  out->threshold = threshold;
  return true;
}

struct CliOptions {
  QCommandLineOption helpOption;
  QCommandLineOption versionOption;
  QCommandLineOption profileOption;
  QCommandLineOption dpiOption;
  QCommandLineOption dpiFixOption;
  QCommandLineOption projectFileOption;
  QCommandLineOption saveAsOption;
  QCommandLineOption outputFolderOption;
  QCommandLineOption firstStepOption;
  QCommandLineOption lastStepOption;
  QCommandLineOption colorModeDetectOption;
  QCommandLineOption colorDetectMinColorOption;
  QCommandLineOption colorDetectPictureZonesOption;
  QCommandLineOption colorDetectMinPictureOption;
  QCommandLineOption orientationDetectOption;
  QCommandLineOption folderOption;
  QCommandLineOption nameOption;
  QCommandLineOption formatsOption;
  QCommandLineOption threadsOption;
  QCommandLineOption pagesOption;
  QCommandLineOption applyOption;
  QCommandLineOption noSaveOption;
  QCommandLineOption insertImageOption;
  QCommandLineOption insertBeforeOption;
  QCommandLineOption insertAfterOption;
  QCommandLineOption removePagesOption;
  QCommandLineOption deskewDeviationOption;
  QCommandLineOption contentDeviationOption;
  QCommandLineOption marginsDeviationOption;
  QCommandLineOption reportFileOption;
  QCommandLineOption progressJsonOption;
  QCommandLineOption profileListOption;
  QCommandLineOption projectInfoOption;
  QCommandLineOption renderPreviewOption;
  QCommandLineOption renderContactSheetOption;
  QCommandLineOption contactColsOption;
  QCommandLineOption previewStepOption;
  QCommandLineOption previewSizeOption;
  QCommandLineOption noOverlayOption;
  QCommandLineOption relinkOption;
  QCommandLineOption relinkPrefixOption;
};

CliOptions configureParser(QCommandLineParser& parser) {
  parser.setApplicationDescription(
      CommandLineRun::tr("Processes the pages of a ScanTailor OCR project up to the last step --last-step "
                         "names, at most Output, and saves the project. With a folder as the argument, the tool "
                         "creates the project first."));
  CliOptions cliOptions{
      parser.addHelpOption(),
      parser.addVersionOption(),
      QCommandLineOption(
          QStringLiteral("profile"),
          CommandLineRun::tr("The profile of the new project: its name, or the file of one (a .stp file); without "
                             "it, the profile of the program is used."),
          CommandLineRun::tr("name or file")),
      QCommandLineOption(
          QStringLiteral("dpi"),
          CommandLineRun::tr("The DPI of all images of the new project: a number, or horizontal and vertical "
                             "values like 600x300."),
          CommandLineRun::tr("n or HxV")),
      QCommandLineOption(
          QStringLiteral("dpi-fix"),
          CommandLineRun::tr("The DPI of the images that need fixing (red and yellow): a number, or horizontal and "
                             "vertical values like 600x300."),
          CommandLineRun::tr("n or HxV")),
      QCommandLineOption(
          QStringLiteral("project-file"),
          CommandLineRun::tr("The file of the new project instead of the default of the input folder; its folder "
                             "must exist."),
          CommandLineRun::tr("file")),
      QCommandLineOption(
          QStringLiteral("save-as"),
          CommandLineRun::tr("Save the processed project under a new .ScanTailor path instead of overwriting the "
                             "source project file (project mode only; its folder must exist)."),
          CommandLineRun::tr("file")),
      QCommandLineOption(
          QStringLiteral("output-folder"),
          CommandLineRun::tr("The folder the output of the new project goes to instead of <input>/out; it is "
                             "created when it doesn't exist."),
          CommandLineRun::tr("folder")),
      QCommandLineOption(QStringLiteral("first-step"),
                         CommandLineRun::tr("The first step of the run on an existing project (skips earlier passes): "
                                            "fix-orientation, split-pages, deskew, select-content, margins or output."),
                         CommandLineRun::tr("step")),
      QCommandLineOption(
          QStringLiteral("last-step"),
          CommandLineRun::tr("The last step of the run: fix-orientation, split-pages, deskew, select-content, "
                             "margins, output or export. The export runs after output. Default: output."),
          CommandLineRun::tr("step")),
      QCommandLineOption(
          QStringLiteral("color-mode-detect"),
          CommandLineRun::tr("Detect the color mode of the pages after the Margins step, as the app's Detect "
                             "Color Mode does, and report it per page.")),
      QCommandLineOption(QStringLiteral("color-detect-min-color"),
                         CommandLineRun::tr("Override minimum colored share in [0.0, 1.0] for --color-mode-detect."),
                         CommandLineRun::tr("0..1")),
      QCommandLineOption(
          QStringLiteral("color-detect-picture-zones"),
          CommandLineRun::tr("Override picture zone second opinion for --color-mode-detect (true or false)."),
          CommandLineRun::tr("true|false")),
      QCommandLineOption(
          QStringLiteral("color-detect-min-picture"),
          CommandLineRun::tr("Override minimum picture zone share in [0.01, 0.95] for --color-mode-detect."),
          CommandLineRun::tr("0.01..0.95")),
      QCommandLineOption(
          QStringLiteral("orientation-detect"),
          CommandLineRun::tr(
              "Detect the orientation of the pages before the first step: "
              "pages rotates the pages whose orientation is certain; book also rotates uncertain pages like "
              "their neighbors or the majority."),
          CommandLineRun::tr("method")),
      QCommandLineOption(
          QStringLiteral("export-folder"),
          CommandLineRun::tr("The folder for the exported files instead of the folder of the project file; it is "
                             "created when it doesn't exist."),
          CommandLineRun::tr("folder")),
      QCommandLineOption(
          QStringLiteral("export-name"),
          CommandLineRun::tr(
              "The name of the exported files, without extension, instead of the name of the project file."),
          CommandLineRun::tr("name")),
      QCommandLineOption(
          QStringLiteral("export-formats"),
          CommandLineRun::tr("The formats to export instead of those ticked in the project: pdf, txt, hocr and alto, "
                             "separated by commas or plus signs."),
          CommandLineRun::tr("list")),
      QCommandLineOption(
          QStringLiteral("threads"),
          CommandLineRun::tr("The number of threads of the run, instead of the setting of the program; at least 1."),
          CommandLineRun::tr("n")),
      QCommandLineOption(
          QStringLiteral("pages"),
          CommandLineRun::tr("Process or export only the selected pages: 1-based indices/ranges (e.g. 1,3-5) and/or "
                             "filenames (e.g. IMG_0012.jpg, IMG_0012.jpg:L)."),
          CommandLineRun::tr("spec")),
      QCommandLineOption(
          QStringLiteral("apply"),
          CommandLineRun::tr("Apply settings from a versioned JSON edit file (or '-' to read JSON from stdin) "
                             "before processing."),
          CommandLineRun::tr("file|-")),
      QCommandLineOption(
          QStringLiteral("no-save"),
          CommandLineRun::tr("Dry run: do not save the project file and do not modify regular output files. "
                             "With --last-step output, pass --output-folder to write probe outputs elsewhere.")),
      QCommandLineOption(
          QStringLiteral("insert-image"),
          CommandLineRun::tr("Insert an image file into an existing project (repeatable; project mode only)."),
          CommandLineRun::tr("file")),
      QCommandLineOption(
          QStringLiteral("insert-before"),
          CommandLineRun::tr("Insert images before this existing image (1-based index or filename/path; requires "
                             "--insert-image)."),
          CommandLineRun::tr("image")),
      QCommandLineOption(
          QStringLiteral("insert-after"),
          CommandLineRun::tr("Insert images after this existing image (1-based index or filename/path; requires "
                             "--insert-image)."),
          CommandLineRun::tr("image")),
      QCommandLineOption(
          QStringLiteral("remove-pages"),
          CommandLineRun::tr("Remove pages from an existing project (PageSpec syntax, e.g. 1,3-5 or img.png:L; "
                             "project mode only)."),
          CommandLineRun::tr("spec")),
      QCommandLineOption(
          QStringLiteral("deskew-deviation"),
          CommandLineRun::tr(
              "Override deskew deviation thresholds for report triage as coef,threshold (e.g. 1.5,1.0)."),
          CommandLineRun::tr("coef,threshold")),
      QCommandLineOption(
          QStringLiteral("content-deviation"),
          CommandLineRun::tr(
              "Override select-content deviation thresholds for report triage as coef,threshold (e.g. 0.35,0.0)."),
          CommandLineRun::tr("coef,threshold")),
      QCommandLineOption(
          QStringLiteral("margins-deviation"),
          CommandLineRun::tr(
              "Override margins deviation thresholds for report triage as coef,threshold (e.g. 0.35,0.0)."),
          CommandLineRun::tr("coef,threshold")),
      QCommandLineOption(
          QStringLiteral("report-file"),
          CommandLineRun::tr("The JSON report of the run, written at the end: the mode, the project file, the "
                             "profile and the last step, the exit code and canceled, the pages with their DPI, "
                             "color mode, output file and status, and the exports and the files passed over."),
          CommandLineRun::tr("file")),
      QCommandLineOption(
          QStringLiteral("progress-json"),
          CommandLineRun::tr("The progress as JSON lines on the standard output, one per event; all other text then "
                             "goes to the standard error.")),
      QCommandLineOption(
          QStringLiteral("profile-list"),
          CommandLineRun::tr("The profiles --profile takes, as JSON on the standard output; also names the profile a "
                             "run without --profile uses.")),
      QCommandLineOption(
          QStringLiteral("project-info"),
          CommandLineRun::tr("The pages of the project file, with their file, DPI, color mode and output file, as JSON "
                             "on the standard output. Needs a project file.")),
      QCommandLineOption(
          QStringLiteral("render-preview"),
          CommandLineRun::tr("Render scaled PNG previews of an existing project into the given folder and print a "
                             "JSON manifest on the standard output. Does not modify the project."),
          CommandLineRun::tr("folder")),
      QCommandLineOption(
          QStringLiteral("render-contact-sheet"),
          CommandLineRun::tr("Render a multi-page contact sheet PNG of an existing project to the given file and "
                             "print a JSON grid manifest on the standard output. Does not modify the project."),
          CommandLineRun::tr("file")),
      QCommandLineOption(QStringLiteral("contact-cols"),
                         CommandLineRun::tr("Number of columns for --render-contact-sheet (at least 1, default 4)."),
                         CommandLineRun::tr("n")),
      QCommandLineOption(
          QStringLiteral("preview-step"),
          CommandLineRun::tr("The step to render with --render-preview: fix-orientation, split-pages, deskew, "
                             "select-content, margins or output. Default: output if present, else latest step."),
          CommandLineRun::tr("step")),
      QCommandLineOption(
          QStringLiteral("preview-size"),
          CommandLineRun::tr("Maximum edge length in pixels for --render-preview (at least 64, default 1200)."),
          CommandLineRun::tr("px")),
      QCommandLineOption(QStringLiteral("no-overlay"),
                         CommandLineRun::tr("Disable GUI-analog overlays (split lines, grid, content box, margins) in "
                                            "--render-preview.")),
      QCommandLineOption(
          QStringLiteral("relink"),
          CommandLineRun::tr("Relink moved image files and/or change the project's output folder, printing a JSON "
                             "summary on the standard output.")),
      QCommandLineOption(
          QStringLiteral("relink-prefix"),
          CommandLineRun::tr("Replace a file or folder path prefix when relinking, as old=new (repeatable; requires "
                             "--relink)."),
          CommandLineRun::tr("old=new"))};

  parser.addOption(cliOptions.profileOption);
  parser.addOption(cliOptions.dpiOption);
  parser.addOption(cliOptions.dpiFixOption);
  parser.addOption(cliOptions.projectFileOption);
  parser.addOption(cliOptions.saveAsOption);
  parser.addOption(cliOptions.outputFolderOption);
  parser.addOption(cliOptions.firstStepOption);
  parser.addOption(cliOptions.lastStepOption);
  parser.addOption(cliOptions.colorModeDetectOption);
  parser.addOption(cliOptions.colorDetectMinColorOption);
  parser.addOption(cliOptions.colorDetectPictureZonesOption);
  parser.addOption(cliOptions.colorDetectMinPictureOption);
  parser.addOption(cliOptions.orientationDetectOption);
  parser.addOption(cliOptions.folderOption);
  parser.addOption(cliOptions.nameOption);
  parser.addOption(cliOptions.formatsOption);
  parser.addOption(cliOptions.threadsOption);
  parser.addOption(cliOptions.pagesOption);
  parser.addOption(cliOptions.applyOption);
  parser.addOption(cliOptions.noSaveOption);
  parser.addOption(cliOptions.insertImageOption);
  parser.addOption(cliOptions.insertBeforeOption);
  parser.addOption(cliOptions.insertAfterOption);
  parser.addOption(cliOptions.removePagesOption);
  parser.addOption(cliOptions.deskewDeviationOption);
  parser.addOption(cliOptions.contentDeviationOption);
  parser.addOption(cliOptions.marginsDeviationOption);
  parser.addOption(cliOptions.reportFileOption);
  parser.addOption(cliOptions.progressJsonOption);
  parser.addOption(cliOptions.profileListOption);
  parser.addOption(cliOptions.projectInfoOption);
  parser.addOption(cliOptions.renderPreviewOption);
  parser.addOption(cliOptions.renderContactSheetOption);
  parser.addOption(cliOptions.contactColsOption);
  parser.addOption(cliOptions.previewStepOption);
  parser.addOption(cliOptions.previewSizeOption);
  parser.addOption(cliOptions.noOverlayOption);
  parser.addOption(cliOptions.relinkOption);
  parser.addOption(cliOptions.relinkPrefixOption);
  parser.addPositionalArgument(CommandLineRun::tr("folder or project file"),
                               CommandLineRun::tr("The input folder for a new project or an existing project file."));
  return cliOptions;
}

void installCancelHandlers() {
  // Ctrl+C stops before the next page, so no output file is left half-written.
#ifdef _WIN32
  SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);
#else
  struct sigaction sa{};
  sa.sa_handler = requestCancel;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
#endif
}

int runInfoMode(const QCommandLineParser& parser, const CliOptions& cliOptions, QTextStream& out, QTextStream& err) {
  const bool profileListMode = parser.isSet(cliOptions.profileListOption);
  const bool projectInfoMode = parser.isSet(cliOptions.projectInfoOption);
  if (profileListMode && projectInfoMode) {
    err << CommandLineRun::tr("--profile-list and --project-info can't be used together.") << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  const QString modeOption = profileListMode ? QStringLiteral("profile-list") : QStringLiteral("project-info");
  for (const QString& name : parser.optionNames()) {
    if (name == modeOption) {
      continue;
    }
    if (projectInfoMode && (name == QLatin1String("pages"))) {
      continue;
    }
    err << CommandLineRun::tr("The option --%1 can't be used with --%2.").arg(name, modeOption) << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  if (profileListMode) {
    if (!parser.positionalArguments().isEmpty()) {
      err << CommandLineRun::tr("--profile-list takes no argument.") << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    return CommandLineRun::profileList(out, err);
  }
  if (parser.positionalArguments().size() != 1) {
    err << CommandLineRun::tr("--project-info needs one project file.") << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  const QString projectInfoArg = parser.positionalArguments().at(0);
  if (!projectInfoArg.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    err << CommandLineRun::tr("--project-info needs a project file (.ScanTailor), not \"%1\".").arg(projectInfoArg)
        << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  std::optional<QString> pagesSpec;
  if (parser.isSet(cliOptions.pagesOption)) {
    const QString pagesVal = parser.value(cliOptions.pagesOption);
    if (pagesVal.trimmed().isEmpty()) {
      err << CommandLineRun::tr("The option --pages needs a value.") << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    pagesSpec = pagesVal;
  }
  return CommandLineRun::projectInfo(projectInfoArg, out, err, pagesSpec);
}

int runPreviewMode(const QCommandLineParser& parser, const CliOptions& cliOptions, QTextStream& out, QTextStream& err) {
  for (const QString& name : parser.optionNames()) {
    if ((name != QLatin1String("render-preview")) && (name != QLatin1String("pages"))
        && (name != QLatin1String("preview-step")) && (name != QLatin1String("preview-size"))
        && (name != QLatin1String("no-overlay"))) {
      err << CommandLineRun::tr("The option --%1 can't be used with --render-preview.").arg(name) << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
  }
  if (parser.positionalArguments().size() != 1) {
    err << CommandLineRun::tr("--render-preview needs one project file.") << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  const QString projectArg = parser.positionalArguments().at(0);
  if (!projectArg.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    err << CommandLineRun::tr("--render-preview needs a project file (.ScanTailor), not \"%1\".").arg(projectArg)
        << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }

  CommandLineRun::PreviewOptions opts;
  opts.projectFile = projectArg;
  opts.previewFolder = parser.value(cliOptions.renderPreviewOption);
  if (opts.previewFolder.trimmed().isEmpty()) {
    err << CommandLineRun::tr("The option --render-preview needs a value.") << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  if (parser.isSet(cliOptions.pagesOption)) {
    const QString pagesVal = parser.value(cliOptions.pagesOption);
    if (pagesVal.trimmed().isEmpty()) {
      err << CommandLineRun::tr("The option --pages needs a value.") << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    opts.pages = pagesVal;
  }
  if (parser.isSet(cliOptions.previewStepOption)) {
    PreviewRenderer::Step parsedStep = PreviewRenderer::OUTPUT;
    const QString stepStr = parser.value(cliOptions.previewStepOption);
    if (!PreviewRenderer::parseStep(stepStr, &parsedStep)) {
      err << CommandLineRun::tr(
                 "Unknown step after --preview-step: %1. The steps are: fix-orientation, split-pages, "
                 "deskew, select-content, margins and output.")
                 .arg(stepStr)
          << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    opts.step = parsedStep;
  }
  if (parser.isSet(cliOptions.previewSizeOption)) {
    bool ok = false;
    const int size = parser.value(cliOptions.previewSizeOption).toInt(&ok);
    if (!ok || (size < 64)) {
      err << CommandLineRun::tr("Invalid size after --preview-size: %1; must be an integer >= 64.")
                 .arg(parser.value(cliOptions.previewSizeOption))
          << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    opts.maxSize = size;
  }
  opts.overlay = !parser.isSet(cliOptions.noOverlayOption);
  return CommandLineRun::renderPreview(opts, out, err);
}

int runContactSheetMode(const QCommandLineParser& parser,
                        const CliOptions& cliOptions,
                        QTextStream& out,
                        QTextStream& err) {
  for (const QString& name : parser.optionNames()) {
    if ((name != QLatin1String("render-contact-sheet")) && (name != QLatin1String("pages"))
        && (name != QLatin1String("preview-step")) && (name != QLatin1String("preview-size"))
        && (name != QLatin1String("contact-cols")) && (name != QLatin1String("no-overlay"))) {
      err << CommandLineRun::tr("The option --%1 can't be used with --render-contact-sheet.").arg(name) << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
  }
  if (parser.positionalArguments().size() != 1) {
    err << CommandLineRun::tr("--render-contact-sheet needs one project file.") << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  const QString projectArg = parser.positionalArguments().at(0);
  if (!projectArg.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    err << CommandLineRun::tr("--render-contact-sheet needs a project file (.ScanTailor), not \"%1\".").arg(projectArg)
        << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }

  CommandLineRun::ContactSheetOptions opts;
  opts.projectFile = projectArg;
  opts.outputFile = parser.value(cliOptions.renderContactSheetOption);
  if (opts.outputFile.trimmed().isEmpty()) {
    err << CommandLineRun::tr("The option --render-contact-sheet needs a value.") << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  if (parser.isSet(cliOptions.pagesOption)) {
    const QString pagesVal = parser.value(cliOptions.pagesOption);
    if (pagesVal.trimmed().isEmpty()) {
      err << CommandLineRun::tr("The option --pages needs a value.") << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    opts.pages = pagesVal;
  }
  if (parser.isSet(cliOptions.previewStepOption)) {
    PreviewRenderer::Step parsedStep = PreviewRenderer::OUTPUT;
    const QString stepStr = parser.value(cliOptions.previewStepOption);
    if (!PreviewRenderer::parseStep(stepStr, &parsedStep)) {
      err << CommandLineRun::tr(
                 "Unknown step after --preview-step: %1. The steps are: fix-orientation, split-pages, "
                 "deskew, select-content, margins and output.")
                 .arg(stepStr)
          << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    opts.step = parsedStep;
  }
  if (parser.isSet(cliOptions.previewSizeOption)) {
    bool ok = false;
    const int size = parser.value(cliOptions.previewSizeOption).toInt(&ok);
    if (!ok || (size < 64)) {
      err << CommandLineRun::tr("Invalid size after --preview-size: %1; must be an integer >= 64.")
                 .arg(parser.value(cliOptions.previewSizeOption))
          << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    opts.tileSize = size;
  }
  if (parser.isSet(cliOptions.contactColsOption)) {
    bool ok = false;
    const int cols = parser.value(cliOptions.contactColsOption).toInt(&ok);
    if (!ok || (cols < 1)) {
      err << CommandLineRun::tr("Invalid column count after --contact-cols: %1; must be an integer >= 1.")
                 .arg(parser.value(cliOptions.contactColsOption))
          << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    opts.columns = cols;
  }
  opts.overlay = !parser.isSet(cliOptions.noOverlayOption);
  return CommandLineRun::renderContactSheet(opts, out, err);
}

bool requireNonEmptyValue(const QCommandLineParser& parser,
                          const QCommandLineOption& option,
                          QTextStream& err,
                          QString* value) {
  if (!parser.isSet(option)) {
    return true;
  }
  const QString parsed = parser.value(option);
  if (parsed.trimmed().isEmpty()) {
    err << CommandLineRun::tr("The option --%1 needs a value.").arg(option.names().constFirst()) << Qt::endl;
    return false;
  }
  if (value) {
    *value = parsed;
  }
  return true;
}

bool readOptionalString(const QCommandLineParser& parser,
                        const QCommandLineOption& option,
                        QTextStream& err,
                        std::optional<QString>* target) {
  if (!parser.isSet(option)) {
    return true;
  }
  QString value;
  if (!requireNonEmptyValue(parser, option, err, &value)) {
    return false;
  }
  *target = value;
  return true;
}

int runRelinkMode(const QCommandLineParser& parser, const CliOptions& cliOptions, QTextStream& out, QTextStream& err) {
  for (const QString& name : parser.optionNames()) {
    if ((name != QLatin1String("relink")) && (name != QLatin1String("relink-prefix"))
        && (name != QLatin1String("output-folder")) && (name != QLatin1String("save-as"))
        && (name != QLatin1String("no-save"))) {
      err << CommandLineRun::tr("The option --%1 can't be used with --relink.").arg(name) << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
  }
  if (parser.positionalArguments().size() != 1) {
    err << CommandLineRun::tr("--relink needs one project file.") << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  const QString projectArg = parser.positionalArguments().at(0);
  if (!projectArg.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    err << CommandLineRun::tr("--relink needs a project file (.ScanTailor), not \"%1\".").arg(projectArg) << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }

  CommandLineRun::RelinkOptions opts;
  opts.projectFile = projectArg;
  if (parser.isSet(cliOptions.relinkPrefixOption)) {
    for (const QString& entry : parser.values(cliOptions.relinkPrefixOption)) {
      const int eqPos = entry.indexOf(QChar('='));
      if (eqPos < 0) {
        err << CommandLineRun::tr("Invalid --relink-prefix value \"%1\": expected old=new.").arg(entry) << Qt::endl;
        return CommandLineRun::USAGE_ERROR;
      }
      const QString oldPrefix = entry.left(eqPos).trimmed();
      const QString newPrefix = entry.mid(eqPos + 1).trimmed();
      if (oldPrefix.isEmpty() || newPrefix.isEmpty()) {
        err << CommandLineRun::tr("Invalid --relink-prefix value \"%1\": both old and new must be non-empty.")
                   .arg(entry)
            << Qt::endl;
        return CommandLineRun::USAGE_ERROR;
      }
      opts.prefixMappings.emplace_back(oldPrefix, newPrefix);
    }
  }
  if (!readOptionalString(parser, cliOptions.outputFolderOption, err, &opts.outputFolder)
      || !readOptionalString(parser, cliOptions.saveAsOption, err, &opts.saveAs)) {
    return CommandLineRun::USAGE_ERROR;
  }
  opts.saveProject = !parser.isSet(cliOptions.noSaveOption);
  return CommandLineRun::relinkProject(opts, out, err);
}

bool parseDpiOptions(const QCommandLineParser& parser,
                     const CliOptions& cliOptions,
                     QTextStream& err,
                     CommandLineRun::Options& options) {
  if (parser.isSet(cliOptions.dpiOption)) {
    Dpi dpi;
    if (!parseDpiValue(parser.value(cliOptions.dpiOption), &dpi)) {
      err << CommandLineRun::tr(
                 "Unknown DPI after --dpi: %1; pass a number or horizontal and vertical "
                 "values like 600x300.")
                 .arg(parser.value(cliOptions.dpiOption))
          << Qt::endl;
      return false;
    }
    options.dpi = dpi;
  }
  if (parser.isSet(cliOptions.dpiFixOption)) {
    Dpi dpi;
    if (!parseDpiValue(parser.value(cliOptions.dpiFixOption), &dpi)) {
      err << CommandLineRun::tr(
                 "Unknown DPI after --dpi-fix: %1; pass a number or horizontal and vertical "
                 "values like 600x300.")
                 .arg(parser.value(cliOptions.dpiFixOption))
          << Qt::endl;
      return false;
    }
    options.dpiFix = dpi;
  }
  return true;
}

bool parseExportOptions(const QCommandLineParser& parser,
                        const CliOptions& cliOptions,
                        QTextStream& err,
                        CommandLineRun::Options& options) {
  if (parser.isSet(cliOptions.firstStepOption)) {
    CommandLineRun::Options::LastStep firstStep = CommandLineRun::Options::FIX_ORIENTATION;
    const QString firstStepStr = parser.value(cliOptions.firstStepOption);
    if (!CommandLineRun::Options::parseLastStep(firstStepStr, &firstStep)) {
      err << CommandLineRun::tr(
                 "Unknown step after --first-step: %1. The steps are: fix-orientation, split-pages, "
                 "deskew, select-content, margins and output.")
                 .arg(firstStepStr)
          << Qt::endl;
      return false;
    }
    options.firstStep = firstStep;
  }
  const bool lastStepSet = parser.isSet(cliOptions.lastStepOption);
  if (lastStepSet
      && !CommandLineRun::Options::parseLastStep(parser.value(cliOptions.lastStepOption), &options.lastStep)) {
    err << CommandLineRun::tr(
               "Unknown step after --last-step: %1. The steps are: fix-orientation, split-pages, "
               "deskew, select-content, margins, output and export.")
               .arg(parser.value(cliOptions.lastStepOption))
        << Qt::endl;
    return false;
  }
  // The export options lead the run to the export; they need --last-step export, or no --last-step.
  const bool exportOptions = parser.isSet(cliOptions.folderOption) || parser.isSet(cliOptions.nameOption)
                             || parser.isSet(cliOptions.formatsOption);
  if (exportOptions && !lastStepSet) {
    options.lastStep = CommandLineRun::Options::EXPORT;
  }
  return readOptionalString(parser, cliOptions.folderOption, err, &options.exportDir)
         && readOptionalString(parser, cliOptions.nameOption, err, &options.exportName)
         && readOptionalString(parser, cliOptions.formatsOption, err, &options.formats);
}

bool parseProjectTarget(const QCommandLineParser& parser,
                        const CliOptions& cliOptions,
                        QTextStream& err,
                        CommandLineRun::Options& options) {
  const QString argument = parser.positionalArguments().at(0);
  if (argument.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
    options.projectFile = argument;
  } else {
    options.inputFolder = argument;
  }
  // The values are read in both modes; run() decides which of them are allowed where. That keeps
  // the checks of the command line in one place and reports an unusable combination as a usage error.
  if (!parser.isSet(cliOptions.projectFileOption)) {
    return true;
  }
  if (options.inputFolder.isEmpty()) {
    err << CommandLineRun::tr(
        "The project file is the argument of the call; --project-file is for the "
        "folder mode.")
        << Qt::endl;
    return false;
  }
  return requireNonEmptyValue(parser, cliOptions.projectFileOption, err, &options.projectFile);
}

bool parseThreadsOption(const QCommandLineParser& parser,
                        const CliOptions& cliOptions,
                        QTextStream& err,
                        CommandLineRun::Options& options) {
  if (!parser.isSet(cliOptions.threadsOption)) {
    return true;
  }
  bool ok = false;
  const int threads = parser.value(cliOptions.threadsOption).toInt(&ok);
  if (!ok || (threads < 1)) {
    err << CommandLineRun::tr("Unknown thread number after --threads: %1; it must be at least 1.")
               .arg(parser.value(cliOptions.threadsOption))
        << Qt::endl;
    return false;
  }
  options.threads = threads;
  return true;
}

constexpr qint64 MAX_APPLY_JSON_BYTES = 50LL * 1024 * 1024;

bool readBoundedJson(QIODevice& device, const qint64 maxBytes, std::optional<QByteArray>* out) {
  if (!device.isSequential() && ((device.size() < 0) || (device.size() > maxBytes))) {
    return false;
  }
  QByteArray buf;
  while (buf.size() <= maxBytes) {
    const QByteArray chunk = device.read(std::min<qint64>(65536, maxBytes + 1 - buf.size()));
    if (chunk.isEmpty()) {
      break;
    }
    buf.append(chunk);
  }
  if (buf.size() > maxBytes) {
    return false;
  }
  *out = std::move(buf);
  return true;
}

bool parseApplyOption(const QCommandLineParser& parser,
                      const CliOptions& cliOptions,
                      QTextStream& err,
                      CommandLineRun::Options& options) {
  if (!parser.isSet(cliOptions.applyOption)) {
    return true;
  }
  QString applyPath;
  if (!requireNonEmptyValue(parser, cliOptions.applyOption, err, &applyPath)) {
    return false;
  }
  if (applyPath == QLatin1String("-")) {
    QFile stdinFile;
    if (!stdinFile.open(stdin, QIODevice::ReadOnly)
        || !readBoundedJson(stdinFile, MAX_APPLY_JSON_BYTES, &options.applyJson)) {
      err << CommandLineRun::tr("Could not read JSON from standard input for --apply -.") << Qt::endl;
      return false;
    }
    return true;
  }
  QFile file(applyPath);
  if (!file.open(QIODevice::ReadOnly) || !readBoundedJson(file, MAX_APPLY_JSON_BYTES, &options.applyJson)) {
    err << CommandLineRun::tr("Could not read --apply file: %1").arg(applyPath) << Qt::endl;
    return false;
  }
  return true;
}

bool readDeviationOption(const QCommandLineParser& parser,
                         const QCommandLineOption& opt,
                         QTextStream& err,
                         std::optional<CommandLineRun::Options::DeviationThreshold>* target) {
  if (!parser.isSet(opt)) {
    return true;
  }
  CommandLineRun::Options::DeviationThreshold parsed;
  if (!parseDeviationThreshold(parser.value(opt), &parsed)) {
    err << CommandLineRun::tr("Invalid value after --%1: %2; pass coef,threshold (e.g. 1.5,1.0).")
               .arg(opt.names().constFirst(), parser.value(opt))
        << Qt::endl;
    return false;
  }
  *target = parsed;
  return true;
}

bool parseDeviationOptions(const QCommandLineParser& parser,
                           const CliOptions& cliOptions,
                           QTextStream& err,
                           CommandLineRun::Options& options) {
  return readDeviationOption(parser, cliOptions.deskewDeviationOption, err, &options.deskewDeviation)
         && readDeviationOption(parser, cliOptions.contentDeviationOption, err, &options.contentDeviation)
         && readDeviationOption(parser, cliOptions.marginsDeviationOption, err, &options.marginsDeviation);
}

bool parseBoundedDoubleOption(const QCommandLineParser& parser,
                              const QCommandLineOption& option,
                              const double minVal,
                              const double maxVal,
                              QTextStream& err,
                              std::optional<double>* target) {
  if (!parser.isSet(option)) {
    return true;
  }
  const QString raw = parser.value(option);
  bool ok = false;
  const double value = raw.trimmed().toDouble(&ok);
  if (!ok || !std::isfinite(value) || (value < minVal) || (value > maxVal)) {
    err << CommandLineRun::tr("Invalid value after --%1: %2; must be a finite number in [%3, %4].")
               .arg(option.names().constFirst(), raw)
               .arg(minVal)
               .arg(maxVal)
        << Qt::endl;
    return false;
  }
  *target = value;
  return true;
}

bool parseBoolValue(const QString& text, bool* out) {
  const QString normalized = text.trimmed().toLower();
  if ((normalized == QLatin1String("true")) || (normalized == QLatin1String("1"))
      || (normalized == QLatin1String("yes"))) {
    *out = true;
    return true;
  }
  if ((normalized == QLatin1String("false")) || (normalized == QLatin1String("0"))
      || (normalized == QLatin1String("no"))) {
    *out = false;
    return true;
  }
  return false;
}

bool parseColorDetectOptions(const QCommandLineParser& parser,
                             const CliOptions& cliOptions,
                             QTextStream& err,
                             CommandLineRun::Options& options) {
  if (!parseBoundedDoubleOption(parser, cliOptions.colorDetectMinColorOption, 0.0, 1.0, err,
                                &options.colorDetectMinColor)
      || !parseBoundedDoubleOption(parser, cliOptions.colorDetectMinPictureOption, 0.01, 0.95, err,
                                   &options.colorDetectMinPicture)) {
    return false;
  }
  if (parser.isSet(cliOptions.colorDetectPictureZonesOption)) {
    const QString raw = parser.value(cliOptions.colorDetectPictureZonesOption);
    bool parsed = false;
    if (!parseBoolValue(raw, &parsed)) {
      err << CommandLineRun::tr("Invalid value after --%1: %2; pass true or false.")
                 .arg(cliOptions.colorDetectPictureZonesOption.names().constFirst(), raw)
          << Qt::endl;
      return false;
    }
    options.colorDetectUsePictureZones = parsed;
  }
  return true;
}

bool parseRunOptions(const QCommandLineParser& parser,
                     const CliOptions& cliOptions,
                     QTextStream& err,
                     CommandLineRun::Options& options) {
  if (!parseProjectTarget(parser, cliOptions, err, options)
      || !readOptionalString(parser, cliOptions.saveAsOption, err, &options.saveAs)
      || !readOptionalString(parser, cliOptions.outputFolderOption, err, &options.outputFolder)
      || !requireNonEmptyValue(parser, cliOptions.profileOption, err, &options.profile)
      || !parseDpiOptions(parser, cliOptions, err, options)) {
    return false;
  }
  options.colorModeDetect = parser.isSet(cliOptions.colorModeDetectOption);
  if (!parseColorDetectOptions(parser, cliOptions, err, options)
      || !requireNonEmptyValue(parser, cliOptions.orientationDetectOption, err, &options.orientationDetect)
      || !parseThreadsOption(parser, cliOptions, err, options)
      || !readOptionalString(parser, cliOptions.pagesOption, err, &options.pages)
      || !parseApplyOption(parser, cliOptions, err, options)) {
    return false;
  }
  options.saveProject = !parser.isSet(cliOptions.noSaveOption);
  if (parser.isSet(cliOptions.insertImageOption)) {
    const QStringList images = parser.values(cliOptions.insertImageOption);
    for (const QString& image : images) {
      if (image.trimmed().isEmpty()) {
        err << CommandLineRun::tr("The option --insert-image needs a value.") << Qt::endl;
        return false;
      }
    }
    options.insertImages = images;
  }
  if (!readOptionalString(parser, cliOptions.insertBeforeOption, err, &options.insertBefore)
      || !readOptionalString(parser, cliOptions.insertAfterOption, err, &options.insertAfter)
      || !readOptionalString(parser, cliOptions.removePagesOption, err, &options.removePages)) {
    return false;
  }
  if (!parseDeviationOptions(parser, cliOptions, err, options)
      || !readOptionalString(parser, cliOptions.reportFileOption, err, &options.reportFile)) {
    return false;
  }
  return parseExportOptions(parser, cliOptions, err, options);
}
}  // namespace

int main(int argc, char* argv[]) {
  OcrEngine::limitThreads();
  QCoreApplication app(argc, argv);
  ImageSizeLimit::applyQtAllocationLimit();
#ifdef _WIN32
  // As in the app: the Qt plugins are next to the program, not in Qt's installation directory.
  QCoreApplication::setLibraryPaths(QStringList(QCoreApplication::applicationDirPath()));
  // The messages are written as UTF-8, which the console shows correctly only with this. Declared
  // before the streams, so they are flushed before the console is switched back.
  const Utf8Console utf8Console;
#endif
  QCoreApplication::setApplicationVersion(VERSION);

  // The settings and the language of the app.
  settings_setup::setUp();
  Translations translations;
  translations.install(ApplicationSettings::getInstance().getLanguage());

  QTextStream out(stdout);
  QTextStream err(stderr);

  QCommandLineParser parser;
  const CliOptions cliOptions = configureParser(parser);
  // Not QCommandLineParser::process(): on Windows, without a console, it shows help and errors in a
  // message box, while a script expects them in its output.
  if (!parser.parse(QCoreApplication::arguments())) {
    err << parser.errorText() << Qt::endl << Qt::endl << parser.helpText();
    return CommandLineRun::USAGE_ERROR;
  }
  if (parser.isSet(cliOptions.helpOption)) {
    out << parser.helpText();
    return CommandLineRun::SUCCESS;
  }
  if (parser.isSet(cliOptions.versionOption)) {
    out << QCoreApplication::applicationName() << ' ' << QCoreApplication::applicationVersion() << Qt::endl;
    return CommandLineRun::SUCCESS;
  }
  if (parser.isSet(cliOptions.profileListOption) || parser.isSet(cliOptions.projectInfoOption)) {
    return runInfoMode(parser, cliOptions, out, err);
  }
  if (parser.isSet(cliOptions.renderPreviewOption)) {
    return runPreviewMode(parser, cliOptions, out, err);
  }
  if (parser.isSet(cliOptions.renderContactSheetOption)) {
    return runContactSheetMode(parser, cliOptions, out, err);
  }
  if (parser.isSet(cliOptions.relinkOption)) {
    return runRelinkMode(parser, cliOptions, out, err);
  }
  if (parser.isSet(cliOptions.relinkPrefixOption)) {
    err << CommandLineRun::tr("The option --relink-prefix requires --relink.") << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }
  if (parser.isSet(cliOptions.previewStepOption) || parser.isSet(cliOptions.previewSizeOption)
      || parser.isSet(cliOptions.contactColsOption) || parser.isSet(cliOptions.noOverlayOption)) {
    err << CommandLineRun::tr(
        "The options --preview-step, --preview-size, --contact-cols and --no-overlay need --render-preview or "
        "--render-contact-sheet.")
        << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }

  if (parser.positionalArguments().size() != 1) {
    err << CommandLineRun::tr("Pass one project file or one image folder.") << Qt::endl << Qt::endl;
    err << parser.helpText();
    return CommandLineRun::USAGE_ERROR;
  }

  installCancelHandlers();

  CommandLineRun::Options options;
  if (!parseRunOptions(parser, cliOptions, err, options)) {
    return CommandLineRun::USAGE_ERROR;
  }
  if (parser.isSet(cliOptions.progressJsonOption)) {
    return CommandLineRun::run(options, err, err, cancelRequested, &out);
  }
  return CommandLineRun::run(options, out, err, cancelRequested);
}
