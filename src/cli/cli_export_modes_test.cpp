// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// End-to-end check of --export-status and --export-only argument parsing and observable outputs
// using the real scantailor-ocr-cli binary, a synthetic page and a temporary project.

#include <DefaultParamsProfileManager.h>
#include <ProjectProfile.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QProcess>
#include <QTemporaryDir>
#include <QtGlobal>

namespace {
int fail(const QString& message) {
  qCritical().noquote() << message;
  return 1;
}

/** A small scanned page with 300 dpi, drawn here so the test needs no image file. */
bool savePage(const QString& path) {
  QImage image(100, 100, QImage::Format_Mono);
  image.fill(Qt::white);
  QPainter painter(&image);
  painter.fillRect(15, 15, 70, 70, Qt::black);
  painter.end();
  image.setDotsPerMeterX(11811);
  image.setDotsPerMeterY(11811);
  return image.save(path, "PNG");
}

bool runCli(const QString& cliPath, const QStringList& args, QByteArray* stdOut, QByteArray* stdErr, int* exitCode) {
  QProcess tool;
  tool.start(cliPath, args);
  if (!tool.waitForStarted(30000) || !tool.waitForFinished(120000)) {
    return false;
  }
  if (tool.exitStatus() != QProcess::NormalExit) {
    return false;
  }
  *stdOut = tool.readAllStandardOutput();
  *stdErr = tool.readAllStandardError();
  *exitCode = tool.exitCode();
  return true;
}

bool readFileBytes(const QString& path, QByteArray* bytes) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return false;
  }
  *bytes = file.readAll();
  return true;
}
}  // namespace

int main(int argc, char* argv[]) {
  QCoreApplication app(argc, argv);
  if (app.arguments().size() != 2) {
    return fail(QStringLiteral("Pass the path of scantailor-ocr-cli as the only argument."));
  }
  const QString cliPath = app.arguments().at(1);

  QTemporaryDir dir;
  if (!dir.isValid()) {
    return fail(QStringLiteral("Unable to make a temporary folder."));
  }
  const QString inputDir = dir.filePath(QStringLiteral("in"));
  if (!QDir().mkpath(inputDir) || !savePage(inputDir + QStringLiteral("/page.png"))) {
    return fail(QStringLiteral("Unable to make the input folder or its page."));
  }

  // Own profile without OCR so neither machine settings nor installed tessdata affect the run.
  ProjectProfile params;
  params.processingOptions.pdf.textLayer = false;
  params.processingOptions.ocr.languages.clear();
  const QString profilesDir = dir.filePath(QStringLiteral("profiles"));
  if (!QDir().mkpath(profilesDir)
      || !DefaultParamsProfileManager(profilesDir).writeProfile(params, QStringLiteral("NoOcr"))) {
    return fail(QStringLiteral("Unable to write the profile of the test."));
  }

  const QString projectFile = dir.filePath(QStringLiteral("test.ScanTailor"));
  QByteArray stdOut;
  QByteArray stdErr;
  int exitCode = -1;

  // 1. Prepare a processed project up to output (no export yet).
  if (!runCli(cliPath,
              {QStringLiteral("--profile=") + profilesDir + QStringLiteral("/NoOcr.stp"),
               QStringLiteral("--project-file=") + projectFile, QStringLiteral("--last-step=output"), inputDir},
              &stdOut, &stdErr, &exitCode)) {
    return fail(QStringLiteral("The setup CLI run didn't finish."));
  }
  if (exitCode != 0 || !QFile::exists(projectFile)) {
    return fail(QStringLiteral("Setup run failed with %1: %2").arg(exitCode).arg(QString::fromLocal8Bit(stdErr)));
  }

  // 2. --export-status must emit export-status JSON and must not create the target export folder.
  const QString statusExportDir = dir.filePath(QStringLiteral("status-exports"));
  if (!runCli(cliPath,
              {QStringLiteral("--export-status"), QStringLiteral("--export-folder=") + statusExportDir,
               QStringLiteral("--export-name=status_check"), QStringLiteral("--export-formats=pdf"), projectFile},
              &stdOut, &stdErr, &exitCode)) {
    return fail(QStringLiteral("The --export-status run didn't finish."));
  }
  if (exitCode != 0) {
    return fail(QStringLiteral("--export-status exited with %1: %2").arg(exitCode).arg(QString::fromLocal8Bit(stdErr)));
  }
  QJsonParseError parseError{};
  const QJsonDocument statusDoc = QJsonDocument::fromJson(stdOut, &parseError);
  if (parseError.error != QJsonParseError::NoError || !statusDoc.isObject()) {
    return fail(QStringLiteral("--export-status did not print valid JSON: %1").arg(parseError.errorString()));
  }
  const QJsonObject statusRoot = statusDoc.object();
  if (statusRoot[QStringLiteral("schemaVersion")].toInt() != 1
      || statusRoot[QStringLiteral("mode")].toString() != QStringLiteral("export-status")) {
    return fail(QStringLiteral("Unexpected --export-status header: mode=%1 schemaVersion=%2")
                    .arg(statusRoot[QStringLiteral("mode")].toString())
                    .arg(statusRoot[QStringLiteral("schemaVersion")].toInt()));
  }
  if (statusRoot[QStringLiteral("pages")].toArray().size() != 1) {
    return fail(QStringLiteral("Expected 1 page in --export-status JSON."));
  }
  if (QDir(statusExportDir).exists()) {
    return fail(QStringLiteral("--export-status must not create the export folder."));
  }

  // 3. --export-only must export the PDF, record mode "export-only" / saved=false, and leave the project unchanged.
  QByteArray projectBefore;
  if (!readFileBytes(projectFile, &projectBefore)) {
    return fail(QStringLiteral("Could not read project file before --export-only."));
  }
  const QString exportDir = dir.filePath(QStringLiteral("only-exports"));
  const QString reportFile = dir.filePath(QStringLiteral("report.json"));
  if (!runCli(cliPath,
              {QStringLiteral("--export-only"), QStringLiteral("--export-folder=") + exportDir,
               QStringLiteral("--export-name=only_check"), QStringLiteral("--export-formats=pdf"),
               QStringLiteral("--report-file=") + reportFile, projectFile},
              &stdOut, &stdErr, &exitCode)) {
    return fail(QStringLiteral("The --export-only run didn't finish."));
  }
  if (exitCode != 0) {
    return fail(QStringLiteral("--export-only exited with %1: %2").arg(exitCode).arg(QString::fromLocal8Bit(stdErr)));
  }
  QByteArray reportBytes;
  if (!readFileBytes(reportFile, &reportBytes)) {
    return fail(QStringLiteral("The --export-only report file wasn't written."));
  }
  const QJsonObject reportRoot = QJsonDocument::fromJson(reportBytes).object();
  const QJsonObject runObj = reportRoot[QStringLiteral("run")].toObject();
  if (runObj[QStringLiteral("mode")].toString() != QStringLiteral("export-only")) {
    return fail(QStringLiteral("Unexpected report run.mode: %1").arg(runObj[QStringLiteral("mode")].toString()));
  }
  if (!runObj.contains(QStringLiteral("saved")) || runObj[QStringLiteral("saved")].toBool()) {
    return fail(QStringLiteral("Expected --export-only report run.saved to be false."));
  }
  const QJsonArray exports = reportRoot[QStringLiteral("exports")].toArray();
  const QString expectedPdf = QDir(exportDir).filePath(QStringLiteral("only_check.pdf"));
  if (exports.size() != 1
      || QDir::fromNativeSeparators(exports.at(0).toString()) != QDir::fromNativeSeparators(expectedPdf)
      || QFileInfo(expectedPdf).size() <= 0) {
    return fail(QStringLiteral("The --export-only report doesn't list the created non-empty PDF."));
  }
  QByteArray projectAfter;
  if (!readFileBytes(projectFile, &projectAfter) || projectAfter != projectBefore) {
    return fail(QStringLiteral("--export-only modified the project file."));
  }
  return 0;
}
