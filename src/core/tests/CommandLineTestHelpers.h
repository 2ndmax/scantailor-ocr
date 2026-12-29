// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_TESTS_COMMANDLINETESTHELPERS_H_
#define SCANTAILOR_CORE_TESTS_COMMANDLINETESTHELPERS_H_

#include <ApplicationSettings.h>
#include <CommandLineRun.h>
#include <ConsoleMain.h>
#include <DefaultParamsProfileManager.h>
#include <DefaultParamsProvider.h>
#include <ImageFileInfo.h>
#include <ImageId.h>
#include <OcrEngine.h>
#include <PageId.h>
#include <PageSequence.h>
#include <PageSpec.h>
#include <PreviewRenderer.h>
#include <ProcessingOptions.h>
#include <ProjectEditApplier.h>
#include <ProjectFiles.h>
#include <ProjectLock.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectReader.h>
#include <ProjectRelinker.h>
#include <ProjectSession.h>
#include <RelinkablePath.h>
#include <StageSequence.h>
#include <ThreadBudget.h>
#include <filters/fix_orientation/Settings.h>
#include <filters/output/Settings.h>

#include <QDateTime>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QIODevice>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <boost/test/unit_test.hpp>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

extern "C" {
#include <tiffio.h>
}

#include "ScopedMaxThreads.h"
#include "SmartFilenameOrdering.h"
#include "TestHelpers.h"
#include "TestTiffFile.h"

namespace cli_test {

QString createProject(const QTemporaryDir& dir,
                      int dpi,
                      const QStringList& ocrLanguages = QStringList(),
                      const QString& outDirName = QStringLiteral("out"),
                      const ProcessingOptions::Formats& formats = ProcessingOptions::Formats());

CommandLineRun::ExitCode run(const QString& projectFile,
                             QString* out,
                             QString* err,
                             const std::optional<QString>& exportDir = std::nullopt,
                             const std::optional<QString>& formats = std::nullopt,
                             const std::optional<QString>& exportName = std::nullopt,
                             const std::atomic<bool>& cancel = std::atomic<bool>(false),
                             CommandLineRun::Options::LastStep lastStep = CommandLineRun::Options::OUTPUT,
                             const std::optional<QString>& reportFile = std::nullopt,
                             QString* progressJson = nullptr);

CommandLineRun::ExitCode runExport(const QString& projectFile,
                                   QString* out,
                                   QString* err,
                                   const QString& file,
                                   const std::optional<QString>& formats = std::nullopt,
                                   const std::optional<QString>& reportFile = std::nullopt);

CommandLineRun::ExitCode runFolder(const QString& inputFolder,
                                   QString* out,
                                   QString* err,
                                   const std::optional<QString>& projectFile = std::nullopt,
                                   const std::optional<Dpi>& dpi = std::nullopt,
                                   const std::optional<Dpi>& dpiFix = std::nullopt,
                                   const QString& profile = QString(),
                                   bool colorModeDetect = false,
                                   const QString& orientationDetect = QString(),
                                   const std::optional<QString>& reportFile = std::nullopt,
                                   QString* progressJson = nullptr);

QRegularExpressionMatch projectVersionMatch(const QString& xml);

QJsonObject readReport(const QString& file);

std::vector<QJsonObject> parseProgress(const QString& text);

ProcessingOptions::Formats parsed(const QString& list);

ProcessingOptions::Formats formatsOf(bool pdf, bool txt, bool hocr, bool alto);

bool writePartlyReadableTiff(const QString& path);

bool writeTiffPage(TIFF* tif, const QImage& source);

bool writeTwoPageTiff(const QString& path, const QImage& colorPage, const QImage& bwPage);

QString saveColorPageScan(const QString& path);

/**
 * The profile of the program is global state. Keep every test on the built-in Default profile, also
 * when the machine running the tests has another one in its settings, and put the old state back.
 */
class ScopedDefaultProfile {
 public:
  ScopedDefaultProfile()
      : m_settings(ApplicationSettings::getInstance()),
        m_savedProfile(m_settings.get(ApplicationSettings::CurrentProfile)),
        m_savedParams(DefaultParamsProvider::getInstance().getProfile()),
        m_savedName(DefaultParamsProvider::getInstance().getProfileName()) {
    DefaultParamsProvider::getInstance().setProfile(std::make_unique<ProjectProfile>(), QStringLiteral("Default"));
    m_settings.set(ApplicationSettings::CurrentProfile, QStringLiteral("Default"));
  }

  ~ScopedDefaultProfile() {
    m_settings.set(ApplicationSettings::CurrentProfile, m_savedProfile);
    DefaultParamsProvider::getInstance().setProfile(std::make_unique<ProjectProfile>(m_savedParams), m_savedName);
  }

  ScopedDefaultProfile(const ScopedDefaultProfile&) = delete;
  ScopedDefaultProfile& operator=(const ScopedDefaultProfile&) = delete;

 private:
  ApplicationSettings& m_settings;
  QString m_savedProfile;
  ProjectProfile m_savedParams;
  QString m_savedName;
};

struct ScopedReadOnlyFile {
  QString path;
  bool applied = false;

  explicit ScopedReadOnlyFile(QString p)
      : path(std::move(p)), applied(QFile::setPermissions(path, QFileDevice::ReadOwner)) {}

  ~ScopedReadOnlyFile() {
    if (applied) {
      QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
  }

  bool ok() const { return applied; }

  ScopedReadOnlyFile(const ScopedReadOnlyFile&) = delete;
  ScopedReadOnlyFile& operator=(const ScopedReadOnlyFile&) = delete;
};

/** Triggers cancellation synchronously when streamed JSON progress contains all \p markers. */
class CancelOnProgressDevice : public QIODevice {
 public:
  CancelOnProgressDevice(std::atomic<bool>& cancel, std::vector<QByteArray> markers)
      : m_cancel(cancel), m_markers(std::move(markers)) {}

  bool triggered() const { return m_triggered; }

  const QByteArray& buffer() const { return m_buffer; }

 protected:
  qint64 readData(char* /*data*/, qint64 /*maxSize*/) override { return 0; }

  qint64 writeData(const char* data, qint64 maxSize) override {
    m_buffer.append(data, maxSize);
    if (!m_triggered) {
      const qsizetype lastNewline = m_buffer.lastIndexOf('\n');
      const QByteArray completed = (lastNewline >= 0) ? m_buffer.left(lastNewline) : m_buffer;
      const qsizetype start = completed.lastIndexOf('\n') + 1;
      const QByteArray lastLine = completed.mid(start);
      const bool allMatched = std::all_of(m_markers.begin(), m_markers.end(),
                                          [&lastLine](const QByteArray& marker) { return lastLine.contains(marker); });
      if (allMatched) {
        m_triggered = true;
        m_cancel.store(true);
      }
    }
    return maxSize;
  }

 private:
  std::atomic<bool>& m_cancel;
  std::vector<QByteArray> m_markers;
  QByteArray m_buffer;
  bool m_triggered = false;
};

}  // namespace cli_test

#endif  // ifndef SCANTAILOR_CORE_TESTS_COMMANDLINETESTHELPERS_H_
