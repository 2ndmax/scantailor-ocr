// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_COMMANDLINEINTERNAL_H_
#define SCANTAILOR_CORE_COMMANDLINEINTERNAL_H_

#include <QString>
#include <QStringList>
#include <atomic>
#include <memory>
#include <optional>
#include <set>

#include "CommandLineRun.h"
#include "ExportPage.h"
#include "ExportStatus.h"
#include "ProcessingOptions.h"
#include "ProjectEditApplier.h"
#include "ProjectSession.h"
#include "StageSequence.h"
#include "ThreadBudget.h"
#include "filters/fix_orientation/OrientationDetection.h"
#include "filters/output/ColorModeDetection.h"

class DefaultParamsProfileManager;
class ImageFileInfo;
class OutputFileNameGenerator;
class PageInfo;
class ProjectReader;
class QFileInfo;
class QTextStream;
struct ExportPaths;

namespace cli_internal {

bool reject(QTextStream& err, const QString& message);
std::unique_ptr<DefaultParamsProfileManager> profileManager(const QString& folder);
QString projectNotSavableMessage(const QString& projectFile);
bool checkProjectTarget(const QString& path, QTextStream& err);
std::unique_ptr<ProjectReader> readProject(const QString& path, QTextStream& err);
bool checkReadableProject(const ProjectReader& reader, bool allowEmptyProject, QTextStream& err);

std::optional<ProjectSession> loadExistingProject(const ProjectReader& reader,
                                                  QTextStream& err,
                                                  ProjectSession::LoadMode mode,
                                                  const CommandLineRun::Options* runOptions = nullptr,
                                                  const ProjectEditApplier::Document* editDoc = nullptr,
                                                  QTextStream* out = nullptr,
                                                  QStringList* fixedFilesOut = nullptr,
                                                  CommandLineRun::ExitCode* errorExit = nullptr);

bool checkProjectPaths(const ProjectSession& session, QTextStream& err);

std::optional<ProjectSession> openRunSession(const CommandLineRun::Options& options,
                                             const QString& sourceProjectFile,
                                             const QString& targetProjectFile,
                                             const ProjectEditApplier::Document* editDoc,
                                             QTextStream& out,
                                             QTextStream& err,
                                             QString* usedProfile,
                                             QStringList* passedOver,
                                             QStringList* fixedFiles,
                                             CommandLineRun::ExitCode* errorExit);

std::optional<ProjectSession> openReadOnlySession(const QString& projectFile,
                                                  const std::optional<QString>& pagesSpec,
                                                  QTextStream& err,
                                                  std::set<PageId>* selectedPagesOut,
                                                  CommandLineRun::ExitCode* earlyExit);

bool parseApplyEditDocument(const CommandLineRun::Options& options,
                            std::optional<ProjectEditApplier::Document>* editDoc,
                            QTextStream& err);

bool applyEditDocumentToSession(const ProjectEditApplier::Document& editDoc,
                                bool existingProject,
                                bool renameOutputFiles,
                                ProjectSession& session,
                                ProjectEditApplier::ApplyReport* applyReport,
                                QTextStream& err);

std::optional<CommandLineRun::ExitCode> applyStructuralMutations(const CommandLineRun::Options& options,
                                                                 ProjectSession& session,
                                                                 QTextStream& out,
                                                                 QTextStream& err,
                                                                 QStringList* fixedFiles,
                                                                 std::set<PageId>* removedPagesOut);

bool validateSaveAsTarget(const std::optional<QString>& saveAs, bool saveProject, QTextStream& err);
bool validateRunOptions(const CommandLineRun::Options& options, QTextStream& err);
bool checkExportOptions(const CommandLineRun::Options& options,
                        const QString& projectFile,
                        QString* exportBase,
                        ProcessingOptions::Formats* formats,
                        QTextStream& err);

std::optional<ImageFileInfo> loadSingleFolderImage(const QFileInfo& file, QTextStream& err);

bool validateAndApplyDpi(const CommandLineRun::Options& options,
                         QTextStream& out,
                         QTextStream& err,
                         std::vector<ImageFileInfo>& files,
                         QStringList* fixedFiles);

std::optional<ProjectSession> createFolderProject(const CommandLineRun::Options& options,
                                                  const QString& projectFile,
                                                  const ProjectEditApplier::Document* editDoc,
                                                  QTextStream& out,
                                                  QTextStream& err,
                                                  QString* profileOut,
                                                  QStringList* passedOver,
                                                  QStringList* fixedFilesOut,
                                                  CommandLineRun::ExitCode* errorExit);

/** Temporarily overrides ThreadBudget::maxThreads() for the lifetime of one CLI run. */
class ThreadBudgetGuard {
 public:
  explicit ThreadBudgetGuard(const std::optional<int> threads) {
    if (threads) {
      m_previous = ThreadBudget::maxThreads();
      ThreadBudget::setMaxThreads(*threads);
    }
  }
  ~ThreadBudgetGuard() {
    if (m_previous) {
      ThreadBudget::setMaxThreads(*m_previous);
    }
  }
  ThreadBudgetGuard(const ThreadBudgetGuard&) = delete;
  ThreadBudgetGuard& operator=(const ThreadBudgetGuard&) = delete;

 private:
  std::optional<int> m_previous;
};

bool resolveExportTarget(const QString& projectFile,
                         const std::optional<QString>& exportDir,
                         const std::optional<QString>& exportName,
                         QString* folderOut,
                         QString* nameOut,
                         QString* exportBaseOut,
                         QTextStream& err);

QStringList selectedOutputs(const ExportPaths& paths, const ProcessingOptions::Formats& formats);

bool setUpOcrForExport(const ProcessingOptions& project, ExportOptions* options, QTextStream& err);

CommandLineRun::ExitCode runExportJob(std::vector<ExportPage> pages,
                                      const ExportPaths& paths,
                                      const ExportOptions& options,
                                      QTextStream& out,
                                      QTextStream& err,
                                      const std::atomic<bool>& cancel,
                                      QTextStream* progressJson,
                                      QStringList* publishedOutputsOut = nullptr);

std::optional<CommandLineRun::ExitCode> prepareRunExport(const CommandLineRun::Options& options,
                                                         const QString& projectFile,
                                                         const QString& exportBase,
                                                         const ProjectSession& session,
                                                         QTextStream& out,
                                                         QTextStream& err,
                                                         ProcessingOptions::Formats* formats,
                                                         ExportPaths* exportPaths);

CommandLineRun::ExitCode exportFiles(const ExportPaths& paths,
                                     const ProcessingOptions::Formats& formats,
                                     const ProjectSession& session,
                                     const std::set<PageId>* selectedPages,
                                     QTextStream& out,
                                     QTextStream& err,
                                     const std::atomic<bool>& cancel,
                                     QTextStream* progressJson);

void emitPassStartProgressJson(const QString& step, int total, QTextStream& progressJson);

StageSequence::ProgressCallback makeStageProgressCallback(const StageSequence& stages,
                                                          const OutputFileNameGenerator& outFileNameGen,
                                                          QTextStream& out,
                                                          const std::atomic<bool>& cancel,
                                                          QTextStream* progressJson);

void emitOrientationProgressJson(const PageInfo& page,
                                 const fix_orientation::OrientationDetection::PageResult& pr,
                                 int done,
                                 int total,
                                 QTextStream& progressJson);

void emitColorModeProgressJson(const PageInfo& page,
                               const output::ColorModeDetection::PageResult& pr,
                               int done,
                               int total,
                               QTextStream& progressJson);

}  // namespace cli_internal

#endif  // SCANTAILOR_CORE_COMMANDLINEINTERNAL_H_
