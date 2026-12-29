// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// The command line tool: processes a project as the app's batch processing does, without a window.
// What it does is in CommandLineRun; this only reads the command line and sets up the program as
// the app does.

#include <ApplicationSettings.h>
#include <CommandLineRun.h>
#include <ConsoleMain.h>
#include <CoreUtils.h>
#include <ImageSizeLimit.h>
#include <OcrEngine.h>
#include <SettingsSetup.h>
#include <Translations.h>

#include <QByteArray>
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


class Cli {
 public:
  Cli() {
    parser.setApplicationDescription(
        CommandLineRun::tr("Processes the pages of a ScanTailor OCR project up to the last step --last-step "
                           "names, at most Output, and saves the project. With a folder as the argument, the tool "
                           "creates the project first."));
    parser.addPositionalArgument(CommandLineRun::tr("folder or project file"),
                                 CommandLineRun::tr("The input folder for a new project or an existing project file."));
  }
  int run() {
    // Not QCommandLineParser::process(): on Windows, without a console, it shows help and errors in a
    // message box, while a script expects them in its output.
    if (!parser.parse(QCoreApplication::arguments())) {
      err << parser.errorText() << Qt::endl << Qt::endl << parser.helpText();
      return CommandLineRun::USAGE_ERROR;
    }
    if (parser.isSet(helpOption)) {
      out << parser.helpText();
      return CommandLineRun::SUCCESS;
    }
    if (parser.isSet(versionOption)) {
      out << QCoreApplication::applicationName() << ' ' << QCoreApplication::applicationVersion() << Qt::endl;
      return CommandLineRun::SUCCESS;
    }
    if (parser.isSet(profileListOption) || parser.isSet(projectInfoOption) || parser.isSet(exportStatusOption)) {
      return runInfoMode();
    }
    if (parser.isSet(renderPreviewOption) || parser.isSet(renderContactSheetOption)) {
      return runPreviewMode();
    }
    if (parser.isSet(relinkOption)) {
      return runRelinkMode();
    }
    if (parser.isSet(exportOnlyOption)) {
      return runExportOnlyMode();
    }
    if (parser.isSet(allowOutdatedOption) || parser.isSet(overwriteOption)) {
      err << CommandLineRun::tr("The options --allow-outdated and --overwrite require --export-only.") << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    if (parser.isSet(relinkPrefixOption)) {
      err << CommandLineRun::tr("The option --relink-prefix requires --relink.") << Qt::endl;
      return CommandLineRun::USAGE_ERROR;
    }
    if (parser.isSet(previewStepOption) || parser.isSet(previewSizeOption) || parser.isSet(contactColsOption)
        || parser.isSet(noOverlayOption)) {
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
    if (!parseRunOptions(options)) {
      return CommandLineRun::USAGE_ERROR;
    }
    if (parser.isSet(progressJsonOption)) {
      return CommandLineRun::run(options, err, err, cancelRequested, &out);
    }
    return CommandLineRun::run(options, out, err, cancelRequested);
  }

 private:
  QTextStream out{stdout};
  QTextStream err{stderr};
  QCommandLineParser parser;

  QCommandLineOption add(const QString& name, const QString& description, const QString& valueName = {}) {
    QCommandLineOption option(name, description, valueName);
    parser.addOption(option);
    return option;
  }

  const QCommandLineOption helpOption = parser.addHelpOption();
  const QCommandLineOption versionOption = parser.addVersionOption();
  const QCommandLineOption profileOption
      = add(QStringLiteral("profile"),
            CommandLineRun::tr("The profile of the new project: its name, or the file of one (a .stp file); without "
                               "it, the profile of the program is used."),
            CommandLineRun::tr("name or file"));
  const QCommandLineOption dpiOption
      = add(QStringLiteral("dpi"),
            CommandLineRun::tr("The DPI of all images of the new project: a number, or horizontal and vertical "
                               "values like 600x300."),
            CommandLineRun::tr("n or HxV"));
  const QCommandLineOption dpiFixOption
      = add(QStringLiteral("dpi-fix"),
            CommandLineRun::tr("The DPI of the images that need fixing (red and yellow): a number, or horizontal and "
                               "vertical values like 600x300."),
            CommandLineRun::tr("n or HxV"));
  const QCommandLineOption projectFileOption
      = add(QStringLiteral("project-file"),
            CommandLineRun::tr("The file of the new project instead of the default of the input folder; its folder "
                               "must exist."),
            CommandLineRun::tr("file"));
  const QCommandLineOption saveAsOption
      = add(QStringLiteral("save-as"),
            CommandLineRun::tr("Save the processed project under a new .ScanTailor path instead of overwriting the "
                               "source project file (project mode only; its folder must exist)."),
            CommandLineRun::tr("file"));
  const QCommandLineOption outputFolderOption
      = add(QStringLiteral("output-folder"),
            CommandLineRun::tr("The folder the output of the new project goes to instead of <input>/out; it is "
                               "created when it doesn't exist."),
            CommandLineRun::tr("folder"));
  const QCommandLineOption firstStepOption
      = add(QStringLiteral("first-step"),
            CommandLineRun::tr("The first step of the run on an existing project (skips earlier passes): "
                               "fix-orientation, split-pages, deskew, select-content, margins or output."),
            CommandLineRun::tr("step"));
  const QCommandLineOption lastStepOption
      = add(QStringLiteral("last-step"),
            CommandLineRun::tr("The last step of the run: fix-orientation, split-pages, deskew, select-content, "
                               "margins, output or export. The export runs after output. Default: output."),
            CommandLineRun::tr("step"));
  const QCommandLineOption colorModeDetectOption
      = add(QStringLiteral("color-mode-detect"),
            CommandLineRun::tr("Detect the color mode of the pages after the Margins step, as the app's Detect "
                               "Color Mode does, and report it per page."));
  const QCommandLineOption colorDetectMinColorOption
      = add(QStringLiteral("color-detect-min-color"),
            CommandLineRun::tr("Override minimum colored share in [0.0, 1.0] for --color-mode-detect."),
            CommandLineRun::tr("0..1"));
  const QCommandLineOption colorDetectPictureZonesOption
      = add(QStringLiteral("color-detect-picture-zones"),
            CommandLineRun::tr("Override picture zone second opinion for --color-mode-detect (true or false)."),
            CommandLineRun::tr("true|false"));
  const QCommandLineOption colorDetectMinPictureOption
      = add(QStringLiteral("color-detect-min-picture"),
            CommandLineRun::tr("Override minimum picture zone share in [0.01, 0.95] for --color-mode-detect."),
            CommandLineRun::tr("0.01..0.95"));
  const QCommandLineOption orientationDetectOption = add(
      QStringLiteral("orientation-detect"),
      CommandLineRun::tr("Detect the orientation of the pages before the first step: "
                         "pages rotates the pages whose orientation is certain; book also rotates uncertain pages like "
                         "their neighbors or the majority."),
      CommandLineRun::tr("method"));
  const QCommandLineOption folderOption
      = add(QStringLiteral("export-folder"),
            CommandLineRun::tr("The folder for the exported files instead of the folder of the project file; it is "
                               "created when it doesn't exist."),
            CommandLineRun::tr("folder"));
  const QCommandLineOption nameOption = add(
      QStringLiteral("export-name"),
      CommandLineRun::tr("The name of the exported files, without extension, instead of the name of the project file."),
      CommandLineRun::tr("name"));
  const QCommandLineOption formatsOption
      = add(QStringLiteral("export-formats"),
            CommandLineRun::tr("The formats to export instead of those ticked in the project: pdf, txt, hocr and alto, "
                               "separated by commas or plus signs."),
            CommandLineRun::tr("list"));
  const QCommandLineOption threadsOption
      = add(QStringLiteral("threads"),
            CommandLineRun::tr("The number of threads of the run, instead of the setting of the program; at least 1."),
            CommandLineRun::tr("n"));
  const QCommandLineOption pagesOption
      = add(QStringLiteral("pages"),
            CommandLineRun::tr("Process or export only the selected pages: 1-based indices/ranges (e.g. 1,3-5) and/or "
                               "filenames (e.g. IMG_0012.jpg, IMG_0012.jpg:L)."),
            CommandLineRun::tr("spec"));
  const QCommandLineOption applyOption
      = add(QStringLiteral("apply"),
            CommandLineRun::tr("Apply settings from a versioned JSON edit file (or '-' to read JSON from stdin) "
                               "before processing."),
            CommandLineRun::tr("file|-"));
  const QCommandLineOption noSaveOption
      = add(QStringLiteral("no-save"),
            CommandLineRun::tr("Dry run: do not save the project file and do not modify regular output files. "
                               "With --last-step output, pass --output-folder to write probe outputs elsewhere."));
  const QCommandLineOption insertImageOption
      = add(QStringLiteral("insert-image"),
            CommandLineRun::tr("Insert an image file into an existing project (repeatable; project mode only)."),
            CommandLineRun::tr("file"));
  const QCommandLineOption insertBeforeOption
      = add(QStringLiteral("insert-before"),
            CommandLineRun::tr("Insert images before this existing image (1-based index or filename/path; requires "
                               "--insert-image)."),
            CommandLineRun::tr("image"));
  const QCommandLineOption insertAfterOption
      = add(QStringLiteral("insert-after"),
            CommandLineRun::tr("Insert images after this existing image (1-based index or filename/path; requires "
                               "--insert-image)."),
            CommandLineRun::tr("image"));
  const QCommandLineOption removePagesOption
      = add(QStringLiteral("remove-pages"),
            CommandLineRun::tr("Remove pages from an existing project (PageSpec syntax, e.g. 1,3-5 or img.png:L; "
                               "project mode only)."),
            CommandLineRun::tr("spec"));
  const QCommandLineOption deskewDeviationOption = add(
      QStringLiteral("deskew-deviation"),
      CommandLineRun::tr("Override deskew deviation thresholds for report triage as coef,threshold (e.g. 1.5,1.0)."),
      CommandLineRun::tr("coef,threshold"));
  const QCommandLineOption contentDeviationOption
      = add(QStringLiteral("content-deviation"),
            CommandLineRun::tr(
                "Override select-content deviation thresholds for report triage as coef,threshold (e.g. 0.35,0.0)."),
            CommandLineRun::tr("coef,threshold"));
  const QCommandLineOption marginsDeviationOption = add(
      QStringLiteral("margins-deviation"),
      CommandLineRun::tr("Override margins deviation thresholds for report triage as coef,threshold (e.g. 0.35,0.0)."),
      CommandLineRun::tr("coef,threshold"));
  const QCommandLineOption reportFileOption
      = add(QStringLiteral("report-file"),
            CommandLineRun::tr("The JSON report of the run, written at the end: the mode, the project file, the "
                               "profile and the last step, the exit code and canceled, the pages with their DPI, "
                               "color mode, output file and status, and the exports and the files passed over."),
            CommandLineRun::tr("file"));
  const QCommandLineOption progressJsonOption
      = add(QStringLiteral("progress-json"),
            CommandLineRun::tr("The progress as JSON lines on the standard output, one per event; all other text then "
                               "goes to the standard error."));
  const QCommandLineOption profileListOption
      = add(QStringLiteral("profile-list"),
            CommandLineRun::tr("The profiles --profile takes, as JSON on the standard output; also names the profile a "
                               "run without --profile uses."));
  const QCommandLineOption projectInfoOption = add(
      QStringLiteral("project-info"),
      CommandLineRun::tr("The pages of the project file, with their file, DPI, color mode and output file, as JSON "
                         "on the standard output. Needs a project file."));
  const QCommandLineOption exportStatusOption = add(
      QStringLiteral("export-status"),
      CommandLineRun::tr("Report the read-only export status of an existing project as JSON on the standard output "
                         "without processing, exporting, creating folders, or copying OCR language files."));
  const QCommandLineOption exportOnlyOption = add(
      QStringLiteral("export-only"),
      CommandLineRun::tr("Export existing output files of a project without running processing, modifying or saving "
                         "the project, or updating caches."));
  const QCommandLineOption allowOutdatedOption
      = add(QStringLiteral("allow-outdated"),
            CommandLineRun::tr("Allow --export-only to export existing outdated or unverifiable output files."));
  const QCommandLineOption overwriteOption
      = add(QStringLiteral("overwrite"),
            CommandLineRun::tr("Allow --export-only to overwrite existing selected export targets."));
  const QCommandLineOption renderPreviewOption
      = add(QStringLiteral("render-preview"),
            CommandLineRun::tr("Render scaled PNG previews of an existing project into the given folder and print a "
                               "JSON manifest on the standard output. Does not modify the project."),
            CommandLineRun::tr("folder"));
  const QCommandLineOption renderContactSheetOption
      = add(QStringLiteral("render-contact-sheet"),
            CommandLineRun::tr("Render a multi-page contact sheet PNG of an existing project to the given file and "
                               "print a JSON grid manifest on the standard output. Does not modify the project."),
            CommandLineRun::tr("file"));
  const QCommandLineOption contactColsOption
      = add(QStringLiteral("contact-cols"),
            CommandLineRun::tr("Number of columns for --render-contact-sheet (at least 1, default 4)."),
            CommandLineRun::tr("n"));
  const QCommandLineOption previewStepOption
      = add(QStringLiteral("preview-step"),
            CommandLineRun::tr("The step to render with --render-preview: fix-orientation, split-pages, deskew, "
                               "select-content, margins or output. Default: output if present, else latest step."),
            CommandLineRun::tr("step"));
  const QCommandLineOption previewSizeOption
      = add(QStringLiteral("preview-size"),
            CommandLineRun::tr("Maximum edge length in pixels for --render-preview (at least 64, default 1200)."),
            CommandLineRun::tr("px"));
  const QCommandLineOption noOverlayOption
      = add(QStringLiteral("no-overlay"),
            CommandLineRun::tr("Disable GUI-analog overlays (split lines, grid, content box, margins) in "
                               "--render-preview."));
  const QCommandLineOption relinkOption
      = add(QStringLiteral("relink"),
            CommandLineRun::tr("Relink moved image files and/or change the project's output folder, printing a JSON "
                               "summary on the standard output."));
  const QCommandLineOption relinkPrefixOption
      = add(QStringLiteral("relink-prefix"),
            CommandLineRun::tr("Replace a file or folder path prefix when relinking, as old=new (repeatable; requires "
                               "--relink)."),
            CommandLineRun::tr("old=new"));

  int usageError(const QString& message) {
    err << message << Qt::endl;
    return CommandLineRun::USAGE_ERROR;
  }

  bool checkMode(const QCommandLineOption& mode, const QStringList& allowed) {
    const QString modeName = mode.names().constFirst();
    const auto optionNames = parser.optionNames();
    for (const QString& name : optionNames) {
      if ((name != modeName) && !allowed.contains(name)) {
        err << CommandLineRun::tr("The option --%1 can't be used with --%2.").arg(name, modeName) << Qt::endl;
        return false;
      }
    }
    return true;
  }

  bool readProject(const QCommandLineOption& mode, QString& project) {
    const QString modeName = mode.names().constFirst();
    const auto args = parser.positionalArguments();
    if (args.size() != 1) {
      err << CommandLineRun::tr("--%1 needs one project file.").arg(modeName) << Qt::endl;
      return false;
    }
    project = args.constFirst();
    if (!project.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
      err << CommandLineRun::tr("--%1 needs a project file (.ScanTailor), not \"%2\".").arg(modeName, project)
          << Qt::endl;
      return false;
    }
    return true;
  }

  bool readProjectMode(const QCommandLineOption& mode, const QStringList& allowed, QString& project) {
    return checkMode(mode, allowed) && readProject(mode, project);
  }

  int runInfoMode() {
    const bool list = parser.isSet(profileListOption);
    const bool info = parser.isSet(projectInfoOption);
    const bool expStatus = parser.isSet(exportStatusOption);
    if ((list ? 1 : 0) + (info ? 1 : 0) + (expStatus ? 1 : 0) > 1) {
      return usageError(
          CommandLineRun::tr("--profile-list, --project-info and --export-status can't be used together."));
    }
    if (list) {
      if (!checkMode(profileListOption, {})) {
        return CommandLineRun::USAGE_ERROR;
      }
      if (!parser.positionalArguments().isEmpty()) {
        return usageError(CommandLineRun::tr("--profile-list takes no argument."));
      }
      return CommandLineRun::profileList(out, err);
    }
    if (expStatus) {
      CommandLineRun::ExportStatusOptions opts;
      if (!readProjectMode(exportStatusOption,
                           {QStringLiteral("pages"), QStringLiteral("export-folder"), QStringLiteral("export-name"),
                            QStringLiteral("export-formats")},
                           opts.projectFile)
          || !readString(pagesOption, &opts.pages) || !readString(folderOption, &opts.exportDir)
          || !readString(nameOption, &opts.exportName) || !readString(formatsOption, &opts.formats)) {
        return CommandLineRun::USAGE_ERROR;
      }
      return CommandLineRun::exportStatus(opts, out, err);
    }
    QString project;
    std::optional<QString> pages;
    if (!readProjectMode(projectInfoOption, {QStringLiteral("pages")}, project) || !readString(pagesOption, &pages)) {
      return CommandLineRun::USAGE_ERROR;
    }
    return CommandLineRun::projectInfo(project, out, err, pages);
  }

  template <typename Options>
  bool readPreviewOptions(Options& opts, int& size) {
    if (!readString(pagesOption, &opts.pages)) {
      return false;
    }
    if (parser.isSet(previewStepOption)) {
      const QString step = parser.value(previewStepOption);
      if (!PreviewRenderer::parseStep(step, &opts.step.emplace())) {
        err << CommandLineRun::tr(
                   "Unknown step after --preview-step: %1. The steps are: fix-orientation, split-pages, "
                   "deskew, select-content, margins and output.")
                   .arg(step)
            << Qt::endl;
        return false;
      }
    }
    opts.overlay = !parser.isSet(noOverlayOption);
    return readInteger(previewSizeOption, size, 64,
                       CommandLineRun::tr("Invalid size after --preview-size: %1; must be an integer >= 64."));
  }

  int runPreviewMode() {
    const QStringList allowed{QStringLiteral("pages"), QStringLiteral("preview-step"), QStringLiteral("preview-size"),
                              QStringLiteral("no-overlay")};
    if (parser.isSet(renderPreviewOption)) {
      CommandLineRun::PreviewOptions opts;
      if (!readProjectMode(renderPreviewOption, allowed, opts.projectFile)
          || !readString(renderPreviewOption, &opts.previewFolder) || !readPreviewOptions(opts, opts.maxSize)) {
        return CommandLineRun::USAGE_ERROR;
      }
      return CommandLineRun::renderPreview(opts, out, err);
    }
    CommandLineRun::ContactSheetOptions opts;
    if (!readProjectMode(renderContactSheetOption, allowed + QStringList{QStringLiteral("contact-cols")},
                         opts.projectFile)
        || !readString(renderContactSheetOption, &opts.outputFile) || !readPreviewOptions(opts, opts.tileSize)
        || !readInteger(
            contactColsOption, opts.columns, 1,
            CommandLineRun::tr("Invalid column count after --contact-cols: %1; must be an integer >= 1."))) {
      return CommandLineRun::USAGE_ERROR;
    }
    return CommandLineRun::renderContactSheet(opts, out, err);
  }

  template <typename Target>
  bool readInteger(const QCommandLineOption& option, Target& target, int minimum, const QString& message) {
    if (!parser.isSet(option)) {
      return true;
    }
    const QString raw = parser.value(option);
    bool ok = false;
    const int value = raw.toInt(&ok);
    if (!ok || value < minimum) {
      err << message.arg(raw) << Qt::endl;
      return false;
    }
    target = value;
    return true;
  }

  template <typename Target>
  bool readString(const QCommandLineOption& option, Target* target) {
    if (!parser.isSet(option)) {
      return true;
    }
    const QString value = parser.value(option);
    if (value.trimmed().isEmpty()) {
      err << CommandLineRun::tr("The option --%1 needs a value.").arg(option.names().constFirst()) << Qt::endl;
      return false;
    }
    *target = value;
    return true;
  }

  bool readStringList(const QCommandLineOption& option, QStringList& target) {
    if (!parser.isSet(option)) {
      return true;
    }
    const QStringList values = parser.values(option);
    for (const QString& value : values) {
      if (value.trimmed().isEmpty()) {
        err << CommandLineRun::tr("The option --%1 needs a value.").arg(option.names().constFirst()) << Qt::endl;
        return false;
      }
    }
    target = values;
    return true;
  }

  bool readBool(const QCommandLineOption& option, std::optional<bool>& target) {
    if (!parser.isSet(option)) {
      return true;
    }
    const QString raw = parser.value(option);
    bool parsed = false;
    if (!parseBoolValue(raw, &parsed)) {
      err << CommandLineRun::tr("Invalid value after --%1: %2; pass true or false.")
                 .arg(option.names().constFirst(), raw)
          << Qt::endl;
      return false;
    }
    target = parsed;
    return true;
  }

  int runRelinkMode() {
    CommandLineRun::RelinkOptions opts;
    if (!readProjectMode(relinkOption,
                         {QStringLiteral("relink-prefix"), QStringLiteral("output-folder"), QStringLiteral("save-as"),
                          QStringLiteral("no-save")},
                         opts.projectFile)) {
      return CommandLineRun::USAGE_ERROR;
    }
    if (parser.isSet(relinkPrefixOption)) {
      const auto relinkPrefixes = parser.values(relinkPrefixOption);
      for (const QString& entry : relinkPrefixes) {
        const qsizetype eqPos = entry.indexOf(QChar('='));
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
    if (!readString(outputFolderOption, &opts.outputFolder) || !readString(saveAsOption, &opts.saveAs)) {
      return CommandLineRun::USAGE_ERROR;
    }
    opts.saveProject = !parser.isSet(noSaveOption);
    return CommandLineRun::relinkProject(opts, out, err);
  }

  int runExportOnlyMode() {
    CommandLineRun::ExportOnlyOptions opts;
    if (!readProjectMode(
            exportOnlyOption,
            {QStringLiteral("pages"), QStringLiteral("export-folder"), QStringLiteral("export-name"),
             QStringLiteral("export-formats"), QStringLiteral("allow-outdated"), QStringLiteral("overwrite"),
             QStringLiteral("threads"), QStringLiteral("progress-json"), QStringLiteral("report-file")},
            opts.projectFile)
        || !readString(pagesOption, &opts.pages) || !readString(folderOption, &opts.exportDir)
        || !readString(nameOption, &opts.exportName) || !readString(formatsOption, &opts.formats)
        || !readInteger(threadsOption, opts.threads, 1,
                        CommandLineRun::tr("Unknown thread number after --threads: %1; it must be at least 1."))
        || !readString(reportFileOption, &opts.reportFile)) {
      return CommandLineRun::USAGE_ERROR;
    }
    opts.allowOutdated = parser.isSet(allowOutdatedOption);
    opts.overwrite = parser.isSet(overwriteOption);
    installCancelHandlers();
    if (parser.isSet(progressJsonOption)) {
      return CommandLineRun::exportOnly(opts, err, err, cancelRequested, &out);
    }
    return CommandLineRun::exportOnly(opts, out, err, cancelRequested);
  }

  bool readDpi(const QCommandLineOption& option, std::optional<Dpi>& dpi) {
    if (!parser.isSet(option)) {
      return true;
    }
    const QString text = parser.value(option);
    if (!parseDpiValue(text, &dpi.emplace())) {
      err << CommandLineRun::tr(
                 "Unknown DPI after --%1: %2; pass a number or horizontal and vertical values like 600x300.")
                 .arg(option.names().constFirst(), text)
          << Qt::endl;
      return false;
    }
    return true;
  }

  bool parseExportOptions(CommandLineRun::Options& options) {
    if (parser.isSet(firstStepOption)) {
      CommandLineRun::Options::LastStep firstStep = CommandLineRun::Options::FIX_ORIENTATION;
      const QString firstStepStr = parser.value(firstStepOption);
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
    const bool lastStepSet = parser.isSet(lastStepOption);
    if (lastStepSet && !CommandLineRun::Options::parseLastStep(parser.value(lastStepOption), &options.lastStep)) {
      err << CommandLineRun::tr(
                 "Unknown step after --last-step: %1. The steps are: fix-orientation, split-pages, "
                 "deskew, select-content, margins, output and export.")
                 .arg(parser.value(lastStepOption))
          << Qt::endl;
      return false;
    }
    // The export options lead the run to the export; they need --last-step export, or no --last-step.
    const bool exportOptions = parser.isSet(folderOption) || parser.isSet(nameOption) || parser.isSet(formatsOption);
    if (exportOptions && !lastStepSet) {
      options.lastStep = CommandLineRun::Options::EXPORT;
    }
    return readString(folderOption, &options.exportDir) && readString(nameOption, &options.exportName)
           && readString(formatsOption, &options.formats);
  }

  bool parseProjectTarget(CommandLineRun::Options& options) {
    const QString argument = parser.positionalArguments().at(0);
    if (argument.endsWith(QStringLiteral(".ScanTailor"), Qt::CaseInsensitive)) {
      options.projectFile = argument;
    } else {
      options.inputFolder = argument;
    }
    // The values are read in both modes; run() decides which of them are allowed where. That keeps
    // the checks of the command line in one place and reports an unusable combination as a usage error.
    if (!parser.isSet(projectFileOption)) {
      return true;
    }
    if (options.inputFolder.isEmpty()) {
      err << CommandLineRun::tr(
          "The project file is the argument of the call; --project-file is for the "
          "folder mode.")
          << Qt::endl;
      return false;
    }
    return readString(projectFileOption, &options.projectFile);
  }

  bool parseApplyOption(CommandLineRun::Options& options) {
    if (!parser.isSet(applyOption)) {
      return true;
    }
    QString applyPath;
    if (!readString(applyOption, &applyPath)) {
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

  bool readDeviationOption(const QCommandLineOption& opt,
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

  bool parseDeviationOptions(CommandLineRun::Options& options) {
    return readDeviationOption(deskewDeviationOption, &options.deskewDeviation)
           && readDeviationOption(contentDeviationOption, &options.contentDeviation)
           && readDeviationOption(marginsDeviationOption, &options.marginsDeviation);
  }

  bool parseBoundedDoubleOption(const QCommandLineOption& option,
                                const double minVal,
                                const double maxVal,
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

  bool parseColorDetectOptions(CommandLineRun::Options& options) {
    return parseBoundedDoubleOption(colorDetectMinColorOption, 0.0, 1.0, &options.colorDetectMinColor)
           && parseBoundedDoubleOption(colorDetectMinPictureOption, 0.01, 0.95, &options.colorDetectMinPicture)
           && readBool(colorDetectPictureZonesOption, options.colorDetectUsePictureZones);
  }

  bool parseRunOptions(CommandLineRun::Options& options) {
    if (!parseProjectTarget(options) || !readString(saveAsOption, &options.saveAs)
        || !readString(outputFolderOption, &options.outputFolder) || !readString(profileOption, &options.profile)
        || !readDpi(dpiOption, options.dpi) || !readDpi(dpiFixOption, options.dpiFix)) {
      return false;
    }
    options.colorModeDetect = parser.isSet(colorModeDetectOption);
    if (!parseColorDetectOptions(options) || !readString(orientationDetectOption, &options.orientationDetect)
        || !readInteger(threadsOption, options.threads, 1,
                        CommandLineRun::tr("Unknown thread number after --threads: %1; it must be at least 1."))
        || !readString(pagesOption, &options.pages) || !parseApplyOption(options)) {
      return false;
    }
    options.saveProject = !parser.isSet(noSaveOption);
    return readStringList(insertImageOption, options.insertImages)
           && readString(insertBeforeOption, &options.insertBefore)
           && readString(insertAfterOption, &options.insertAfter) && readString(removePagesOption, &options.removePages)
           && parseDeviationOptions(options) && readString(reportFileOption, &options.reportFile)
           && parseExportOptions(options);
  }
};

int runMain(int argc, char* argv[], QByteArray& internalError) {
  OcrEngine::limitThreads();
  QCoreApplication app(argc, argv);
  ImageSizeLimit::applyQtAllocationLimit();
#ifdef _WIN32
  // As in the app: the Qt plugins are next to the program, not in Qt's installation directory.
  QCoreApplication::setLibraryPaths(QStringList(QCoreApplication::applicationDirPath()));
#endif
  QCoreApplication::setApplicationVersion(VERSION);

  // The settings and the language of the app.
  settings_setup::setUp();
  Translations translations;
  translations.install(ApplicationSettings::getInstance().get(ApplicationSettings::Language));
  internalError = CommandLineRun::tr("An internal error occurred.").toUtf8();

  return Cli().run();
}
}  // namespace

int main(int argc, char* argv[]) {
#ifdef _WIN32
  const Utf8Console utf8Console;
#endif
  // The translator is gone after unwinding. Keep the diagnostic ready even for allocation failures.
  QByteArray internalError = QByteArrayLiteral("An internal error occurred.");
  return runConsoleMain([&] { return runMain(argc, argv, internalError); },
                        [&](const char*) noexcept {
                          std::fprintf(stderr, "%s\n", internalError.constData());
                          return CommandLineRun::INTERNAL_ERROR;
                        });
}
