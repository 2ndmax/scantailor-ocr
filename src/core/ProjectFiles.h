// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTFILES_H_
#define SCANTAILOR_CORE_PROJECTFILES_H_

#include <QFileInfo>
#include <QFileInfoList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <vector>

class ImageFileInfo;
class ProjectPages;

/** Naming rules for project files and the images a project can be made of. */
namespace project_files {
/** The pattern of project files for file dialogs, e.g. "*.ScanTailor". */
QString fileNamePattern();

/** Adds the extension ".ScanTailor" unless \p path ends with it in any letter case. An empty path stays empty. */
QString withProjectExtension(const QString& path);

/** The project file of a new project in \p inputDir: named like the folder and saved into it. */
QString defaultProjectFile(const QString& inputDir);

/** The output folder of a new project in \p inputDir. */
QString defaultOutputDir(const QString& inputDir);

/**
 * Where an export goes unless chosen otherwise, as folder and name without extension (see
 * ExportPaths::fromBase()): next to the project file and named like it. For an unsaved project
 * (\p projectFile empty), next to the output folder and named like the folder containing it.
 */
QString defaultExportBase(const QString& projectFile, const QString& outputDir);

/** Whether the file can be added to a project, judged by its extension. */
bool isImportableImage(const QFileInfo& file);

/** The importable images directly in \p dir, without its subfolders. */
QFileInfoList importableImagesIn(const QString& dir);

/** Whether all image files of the project exist. Each file is checked once. */
bool allImagesExist(const ProjectPages& pages);

/**
 * Whether a project with a missing output folder is still where it was: the parent of the
 * output folder and all images exist. For a project without images, \p inputDir must exist.
 */
bool isProjectInPlace(const ProjectPages& pages, const QString& outDir, const QString& inputDir);

/**
 * Whether the project must be relinked before it can be processed: its output folder or one of
 * its images is missing. The app offers relinking then; the command line tool refuses the project.
 */
bool needsRelinking(const ProjectPages& pages, const QString& outDir);

/**
 * A file path key for matching images in a project: absolute, cleaned, and case-folded on Windows.
 */
QString imagePathKey(const QString& filePath);

/** imagePathKey() of every non-empty image path in \p pages. */
QSet<QString> projectImagePathKeys(const ProjectPages& pages);

/**
 * Where the backup copy of a project file from an older version goes: "Book_BACKUP.ScanTailor"
 * next to "Book.ScanTailor", numbered if that file already exists.
 */
QString backupFilePath(const QString& projectFile);

struct DpiSummary {
  QStringList missingOrTooSmallFiles;
  QStringList doubtfulFiles;

  bool hasMissingOrTooSmall() const { return !missingOrTooSmallFiles.isEmpty(); }
  bool hasDoubtful() const { return !doubtfulFiles.isEmpty(); }
};

/** Classifies image DPI metadata into missing/too-small (red) and doubtful (yellow) file paths. */
DpiSummary inspectDpis(const std::vector<ImageFileInfo>& files);

/** Classifies all image DPI metadata of \p pages. */
DpiSummary inspectDpis(const ProjectPages& pages);

/** Whether all images in \p files have a usable (non-red) DPI. */
bool allDpisOk(const std::vector<ImageFileInfo>& files);

/** Whether the two folders refer to the same location (canonical path if existing, else cleaned absolute). */
bool isSameFolder(const QString& lhs, const QString& rhs);
}  // namespace project_files

#endif  // SCANTAILOR_CORE_PROJECTFILES_H_
