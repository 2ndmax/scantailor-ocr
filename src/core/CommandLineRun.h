// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_COMMANDLINERUN_H_
#define SCANTAILOR_CORE_COMMANDLINERUN_H_

#include <QCoreApplication>
#include <QString>
#include <QStringList>
#include <atomic>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "Dpi.h"
#include "PageId.h"
#include "PreviewRenderer.h"
#include "ProcessingOptions.h"
#include "ProcessingStep.h"

class PageSequence;
class QTextStream;

/**
 * What the command line tool does: it opens a project, processes its pages up to the last step
 * --last-step names, at most Output, and saves the project. With --last-step export it then
 * exports the pages in the chosen formats, as the Export step of the app does. It runs in the
 * calling thread and needs only a QCoreApplication, so it can be tested without the tool itself.
 */
class CommandLineRun {
  Q_DECLARE_TR_FUNCTIONS(CommandLineRun)

 public:
  /** The exit codes of the tool. */
  enum ExitCode {
    SUCCESS = 0,
    /** The command line was wrong. */
    USAGE_ERROR = 1,
    /** The project couldn't be read, can't be processed as it is, or couldn't be saved. */
    PROJECT_UNUSABLE = 2,
    /** Some pages couldn't be processed or output. */
    PAGES_FAILED = 3,
    /** The export failed. */
    EXPORT_FAILED = 4,
    /** Processing was cancelled. */
    CANCELLED = 5,
    /** The project is locked by another process (e.g. open in the GUI). */
    PROJECT_LOCKED = 6,
    /** An unexpected exception escaped the command line program. */
    INTERNAL_ERROR = 7
  };

  struct Options {
    /** The last step of a run, as the names of --last-step. */
    enum LastStep {
      FIX_ORIENTATION = processing::FIX_ORIENTATION,
      SPLIT_PAGES = processing::SPLIT_PAGES,
      DESKEW = processing::DESKEW,
      SELECT_CONTENT = processing::SELECT_CONTENT,
      MARGINS = processing::MARGINS,
      OUTPUT = processing::OUTPUT,
      /** The export runs after the Output step, with the settings of the project. */
      EXPORT
    };

    QString projectFile;
    /**
     * --save-as: destination .ScanTailor path in project mode; leaves the source project file
     * untouched. Forbidden in folder mode and with --no-save.
     */
    std::optional<QString> saveAs;

    /**
     * The last step of the run; the export runs after the Output step when it is EXPORT.
     */
    LastStep lastStep = OUTPUT;
    /** --first-step: optional starting step for existing projects (skips earlier passes). */
    std::optional<LastStep> firstStep;

    /**
     * The folder of the new project: the argument of the call in folder mode, empty in project
     * mode. --project-file gives the project file then.
     */
    QString inputFolder;
    /** The folder the output of the new project goes to; set by --output-folder; empty for the default. */
    std::optional<QString> outputFolder;
    /** --profile: the name or the file of a profile; empty for the profile of the program. */
    QString profile;
    /** The folder --profile looks up a name in; empty for the profile folder of the program. For tests. */
    QString profileFolder;
    /** --dpi: the DPI of all images of the new project; unset without it. */
    std::optional<Dpi> dpi;
    /** --dpi-fix: the DPI of the images that need fixing; unset without it. */
    std::optional<Dpi> dpiFix;
    /** --color-mode-detect: after the Margins step, as the app's Detect Color Mode does. */
    bool colorModeDetect = false;
    /** --color-detect-min-color: override minimum colored share [0.0, 1.0] for --color-mode-detect. */
    std::optional<double> colorDetectMinColor;
    /** --color-detect-picture-zones: override picture zone second opinion for --color-mode-detect. */
    std::optional<bool> colorDetectUsePictureZones;
    /** --color-detect-min-picture: override minimum picture zone share [0.01, 0.95] for --color-mode-detect. */
    std::optional<double> colorDetectMinPicture;
    /** --orientation-detect: "pages" or "book"; empty without it. */
    QString orientationDetect;
    /** --threads: the number of threads of this run; unset without it. */
    std::optional<int> threads;
    /** --pages: subset of pages to process/export (1-based indices/ranges and/or file[:L|R]); unset for all. */
    std::optional<QString> pages;
    /** --apply: raw UTF-8 JSON edit document (schemaVersion 1) applied before processing. */
    std::optional<QByteArray> applyJson;
    /** --no-save: false for a dry run that leaves the project file and regular output files untouched. */
    bool saveProject = true;
    /** --insert-image <file> (repeatable; project mode only): images to insert into the project. */
    QStringList insertImages;
    /** --insert-before <image> (project mode only): insert before this image (index or filename/path). */
    std::optional<QString> insertBefore;
    /** --insert-after <image> (project mode only): insert after this image (index or filename/path). */
    std::optional<QString> insertAfter;
    /** --remove-pages <spec> (project mode only): pages to remove using PageSpec syntax. */
    std::optional<QString> removePages;
    /** Optional override for GUI deviation thresholds (coef, threshold) used for report triage flags. */
    struct DeviationThreshold {
      double coef = 0.0;
      double threshold = 0.0;
    };
    std::optional<DeviationThreshold> deskewDeviation;
    std::optional<DeviationThreshold> contentDeviation;
    std::optional<DeviationThreshold> marginsDeviation;

    /**
     * The existing folder for the exported files. Not set for the folder of the project file; a set
     * but empty value is an error, e.g. from an empty variable in a script.
     */
    std::optional<QString> exportDir;
    /** The name of the exported files, see ExportPaths::fromBase(). Not set for the name of the project file. */
    std::optional<QString> exportName;
    /** The formats as for parseFormats(). Not set for the formats of the project. */
    std::optional<QString> formats;

    /**
     * --report-file: the JSON of the run, written once a project could be opened or created, also
     * when pages failed, the export failed or the run was canceled; unset without it. The keys
     * are English and are never translated. Version 1 of the schema:
     *
     * schemaVersion: integer, always 1.
     * run: object with
     *   mode: string, "project" or "folder".
     *   projectFile: string, the native path of the project.
     *   profile: string, the name or the file of the profile actually used (empty in project mode).
     *   lastStep: string, one of "fix-orientation", "split-pages", "deskew", "select-content",
     *       "margins", "output" or "export".
     *   exitCode: integer, one of the ExitCode values above; reports exist for 0, 3, 4 and 5.
     *   canceled: bool, true when a cancel was requested.
     *   saved: bool, true when the project file was saved (false with --no-save).
     * pages: array, one object per page in the order of the page view:
     *   file: string, the native path of the image file.
     *   page: integer, the 1-based page of a multi-page file; absent for a single-page file.
     *   subPage: string, "left" or "right"; absent unless the page is split.
     *   dpi: object with the integers horizontal and vertical.
     *   dpiSource: string, "command-line", "apply" or "file".
     *   colorMode: string, "black-and-white", "color-grayscale" or "mixed".
     *   colorModeDetected: bool, true when --color-mode-detect supplied colorMode.
     *   rotation: integer, the orientation of the page's image in degrees clockwise, as stored in the project.
     *   rotationDetection: string, only with --orientation-detect: "detected", "book-rule", "undecided" or "failed".
     *   outputFile: string, the native path of the output file.
     *   status: string, "ok" or "failed".
     *   errorKind: string, only for status "failed": "LOAD_FAILED", "PROCESSING_FAILED",
     *       "OUTPUT_TOO_LARGE" or "OUTPUT_NOT_WRITTEN".
     *   reasons: array of strings, only for status "failed": why that page failed.
     * exports: array of strings, the native paths created by a successful export; empty otherwise.
     * passedOver: array of strings, the native paths of the other files of a folder-mode input folder;
     *       empty in project mode.
     */
    std::optional<QString> reportFile;

    /** Whether the pages are exported after processing, as for lastStep == EXPORT. */
    bool exports() const { return lastStep == EXPORT; }

    /** The name of the step as --last-step takes it, e.g. for the help text. */
    static QString stepName(LastStep step);

    /** Parses the value of --last-step; false for an unknown name. */
    static bool parseLastStep(const QString& name, LastStep* step);
  };

  /**
   * Runs the tool. The progress goes to \p out, errors go to \p err. Setting \p cancel stops
   * processing before the next page; the pages done so far keep their results, and the project
   * is saved with them. A run that stops before Output doesn't export, and is a success when no
   * page failed and the run reached its last step.
   */
  static ExitCode run(const Options& options,
                      QTextStream& out,
                      QTextStream& err,
                      const std::atomic<bool>& cancel,
                      QTextStream* progressJson = nullptr);

  /**
   * Prints the profiles --profile takes, as JSON on \p out, indented like the report. Exit codes:
   * 0 on success. The schema (version 1):
   *
   * schemaVersion: integer, always 1.
   * profile: string, the profile a run without --profile takes; absent when the program's profile
   *     is unreadable.
   * profiles: array of objects, built-in profiles first (Default, Minimal), then the readable file
   *     profiles sorted by name, with
   *   name: string, what --profile takes.
   *   source: string, "built-in" or "file".
   *
   * File profiles named Default, Minimal or Source are not listed, because --profile with that name
   * takes the built-in profile. Unreadable file profiles are not listed either.
   *
   * \p profileDir: empty means the program's profile folder, otherwise this folder (for tests).
   */
  static ExitCode profileList(QTextStream& out, QTextStream& err, const QString& profileDir = QString());

  /**
   * Prints the pages of the project file, as JSON on \p out, indented like the report. Exit codes:
   * 0 on success, 2 when the project can't be read or must be relinked. \p out stays empty then.
   * The schema (version 1):
   *
   * schemaVersion: integer, always 1.
   * mode: string, "project".
   * projectFile: string, the native path of the project.
   * outputFolder: string, the native path of the output folder (even when it is missing).
   * pages: array of objects, in the order of the page view, with
   *   file: string, the native path of the image file.
   *   page: integer, the 1-based page of a multi-page file; absent for a single-page file.
   *   subPage: string, "left" or "right"; absent unless the page is split.
   *   dpi: object with the integers horizontal and vertical.
   *   dpiSource: string, always "file".
   *   colorMode: string, "black-and-white", "color-grayscale" or "mixed".
   *   outputFile: string, the native path of the output file.
   *
   * Nothing is created or saved: no output folder, cache or thumbnails.
   */
  static ExitCode projectInfo(const QString& projectFile,
                              QTextStream& out,
                              QTextStream& err,
                              const std::optional<QString>& pagesSpec = std::nullopt);

  struct ExportStatusOptions {
    QString projectFile;
    std::optional<QString> pages;
    std::optional<QString> exportDir;
    std::optional<QString> exportName;
    std::optional<QString> formats;
  };

  /**
   * Evaluates the export status of an existing project without running processing, writing probe
   * files, creating folders, acquiring write locks, or copying OCR language files.
   * Prints schemaVersion 1 JSON ("mode": "export-status") on \p out.
   * Exit codes: 0 on success (even when export is blocked), 1 on usage error, 2 on unusable project.
   */
  static ExitCode exportStatus(const ExportStatusOptions& options, QTextStream& out, QTextStream& err);

  struct ExportOnlyOptions {
    QString projectFile;
    std::optional<QString> pages;
    std::optional<QString> exportDir;
    std::optional<QString> exportName;
    std::optional<QString> formats;
    bool allowOutdated = false;
    bool overwrite = false;
    std::optional<int> threads;
    std::optional<QString> reportFile;
  };

  /**
   * Exports already generated output files of an existing project without running the processing
   * pipeline, modifying or saving the project, creating output TIFFs, or updating caches.
   * Refuses missing/unreadable pages unconditionally. Refuses outdated or unverifiable pages
   * unless allowOutdated is true, and refuses existing targets unless overwrite is true.
   * Exit codes: 0 on success, 1 on usage error or collision, 2 on unusable project or missing
   * prerequisites, 4 on export or report failure, 5 on cancel.
   */
  static ExitCode exportOnly(const ExportOnlyOptions& options,
                             QTextStream& out,
                             QTextStream& err,
                             const std::atomic<bool>& cancel,
                             QTextStream* progressJson = nullptr);

  struct PreviewOptions {
    QString projectFile;
    QString previewFolder;
    std::optional<QString> pages;
    std::optional<PreviewRenderer::Step> step;
    int maxSize = 1200;
    bool overlay = true;
  };

  /**
   * Renders scaled PNG previews of selected pages of an existing project without modifying the
   * project file or output files, and writes a JSON manifest (schemaVersion 1) on \p out.
   */
  static ExitCode renderPreview(const PreviewOptions& options, QTextStream& out, QTextStream& err);

  struct ContactSheetOptions {
    QString projectFile;
    QString outputFile;
    std::optional<QString> pages;
    std::optional<PreviewRenderer::Step> step;
    int columns = 4;
    int tileSize = 360;
    bool overlay = true;
  };

  /**
   * Renders a multi-page contact sheet PNG without modifying the project or output files, and
   * prints a JSON manifest (schemaVersion 1) on \p out.
   */
  static ExitCode renderContactSheet(const ContactSheetOptions& options, QTextStream& out, QTextStream& err);

  struct RelinkOptions {
    QString projectFile;
    std::vector<std::pair<QString, QString>> prefixMappings;
    std::optional<QString> outputFolder;
    std::optional<QString> saveAs;
    bool saveProject = true;
  };

  /**
   * Relinks moved image files and/or updates the project's output folder without requiring
   * existing files or valid DPIs, printing a JSON summary (schemaVersion 1) on \p out.
   */
  static ExitCode relinkProject(const RelinkOptions& options, QTextStream& out, QTextStream& err);

  /**
   * Reads a list of the formats pdf, txt, hocr and alto, separated by commas or plus signs.
   * Returns false for an empty list or anything else in it.
   */
  static bool parseFormats(const QString& list, ProcessingOptions::Formats* formats);

  /** Validates the syntax of a --pages specification (1-based indices/ranges and/or file[:L|R]). */
  static bool validatePageSpec(const QString& spec, QString* error = nullptr);

  /** Resolves a --pages specification against \p pages; returns false if any entry is invalid or unmatched. */
  static bool resolvePageSpec(const QString& spec,
                              const PageSequence& pages,
                              std::set<PageId>* selected,
                              QString* error = nullptr);
};

#endif  // SCANTAILOR_CORE_COMMANDLINERUN_H_
