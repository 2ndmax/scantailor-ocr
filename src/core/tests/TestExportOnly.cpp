// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <CommandLineRun.h>
#include <OcrLanguages.h>
#include <TiffWriter.h>
#include <tiff.h>

#include <QColor>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QDomDocument>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextStream>
#include <atomic>
#include <boost/test/unit_test.hpp>
#include <functional>
#include <map>

#include "TestHelpers.h"

namespace {

QImage makePageImage(const QString& label = QString(), const QColor& bg = Qt::white) {
  QImage img(400, 500, QImage::Format_RGB32);
  img.fill(bg);
  for (int y = 40; y < 440; y += 24) {
    for (int x = 40; x < 360; ++x) {
      img.setPixelColor(x, y, Qt::black);
    }
  }
  if (!label.isEmpty()) {
    // Draw a deterministic bar pattern without QFont (core_tests uses QCoreApplication).
    const auto count = qBound(1, label.size() + (label.at(0).unicode() % 5), 6);
    for (int b = 0; b < count; ++b) {
      for (int y = 60; y < 120; ++y) {
        for (int x = 40 + b * 40; x < 64 + b * 40; ++x) {
          img.setPixelColor(x, y, Qt::black);
        }
      }
    }
  }
  img.setDotsPerMeterX(qRound(300.0 / 0.0254));
  img.setDotsPerMeterY(qRound(300.0 / 0.0254));
  return img;
}

QByteArray fileSha256(const QString& path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    return {};
  }
  return QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256);
}

struct DirSnapshot {
  std::map<QString, QByteArray> fileHashes;
  std::map<QString, qint64> fileSizes;
  std::map<QString, qint64> fileMtimesMs;
  QStringList dirs;

  bool operator==(const DirSnapshot& other) const {
    return (dirs == other.dirs) && (fileHashes == other.fileHashes) && (fileSizes == other.fileSizes)
           && (fileMtimesMs == other.fileMtimesMs);
  }
};

DirSnapshot snapshotTree(const QString& root) {
  DirSnapshot snap;
  QDirIterator it(root, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    const QFileInfo info = it.fileInfo();
    const QString rel = QDir(root).relativeFilePath(info.filePath());
    if (info.isDir()) {
      snap.dirs.push_back(rel);
    } else if (info.isFile()) {
      snap.fileHashes[rel] = fileSha256(info.filePath());
      snap.fileSizes[rel] = info.size();
      snap.fileMtimesMs[rel] = info.lastModified().toMSecsSinceEpoch();
    }
  }
  snap.dirs.sort();
  return snap;
}

QByteArray readFileBytes(const QString& path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    return {};
  }
  return f.readAll();
}

QJsonObject readJsonFile(const QString& path) {
  const QByteArray bytes = readFileBytes(path);
  QJsonParseError err;
  const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
  BOOST_REQUIRE_MESSAGE(err.error == QJsonParseError::NoError, err.errorString().toStdString());
  BOOST_REQUIRE(doc.isObject());
  return doc.object();
}

QJsonObject parseJson(const QString& text) {
  QJsonParseError err;
  const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &err);
  BOOST_REQUIRE_MESSAGE(err.error == QJsonParseError::NoError, err.errorString().toStdString());
  BOOST_REQUIRE(doc.isObject());
  return doc.object();
}

void runProjectToOutput(const QString& inputDir, const QString& projectFile) {
  CommandLineRun::Options opts;
  opts.inputFolder = inputDir;
  opts.projectFile = projectFile;
  opts.profile = QStringLiteral("Default");
  opts.dpi = Dpi(300, 300);
  opts.lastStep = CommandLineRun::Options::OUTPUT;
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};
  const auto rc = CommandLineRun::run(opts, outStream, errStream, cancel);
  BOOST_REQUIRE_MESSAGE(rc == CommandLineRun::SUCCESS, err.toStdString());
}

void setPdfTextLayer(const QString& projectFile, const bool enabled, const QStringList& langs = {}) {
  QFile projFile(projectFile);
  BOOST_REQUIRE(projFile.open(QIODevice::ReadOnly));
  QDomDocument doc;
  BOOST_REQUIRE(doc.setContent(projFile.readAll()));
  projFile.close();

  QDomElement root = doc.documentElement();
  QDomElement procEl = root.firstChildElement("processing-options");
  BOOST_REQUIRE(!procEl.isNull());
  QDomElement pdfEl = procEl.firstChildElement("pdf");
  if (pdfEl.isNull()) {
    pdfEl = doc.createElement("pdf");
    procEl.appendChild(pdfEl);
  }
  pdfEl.setAttribute("textLayer", enabled ? "1" : "0");

  if (!langs.isEmpty()) {
    QDomElement ocrEl = procEl.firstChildElement("ocr");
    if (ocrEl.isNull()) {
      ocrEl = doc.createElement("ocr");
      procEl.appendChild(ocrEl);
    }
    ocrEl.setAttribute("languages", langs.join(QLatin1Char('+')));
  }

  BOOST_REQUIRE(projFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
  projFile.write(doc.toByteArray(2));
  projFile.close();
}

void mutateOutputPageDpi(const QString& projectFile, const int pageIdx, const int dpi) {
  QFile projFile(projectFile);
  BOOST_REQUIRE(projFile.open(QIODevice::ReadOnly));
  QDomDocument doc;
  BOOST_REQUIRE(doc.setContent(projFile.readAll()));
  projFile.close();

  const QDomNodeList filters = doc.elementsByTagName("output");
  BOOST_REQUIRE_EQUAL(filters.size(), 1);
  const QDomNodeList pageEls = filters.at(0).toElement().elementsByTagName("page");
  BOOST_REQUIRE(pageIdx < pageEls.size());
  QDomElement paramsEl = pageEls.at(pageIdx).toElement().firstChildElement("params");
  QDomElement dpiEl = paramsEl.firstChildElement("dpi");
  dpiEl.setAttribute("horizontal", QString::number(dpi));
  dpiEl.setAttribute("vertical", QString::number(dpi));

  BOOST_REQUIRE(projFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
  projFile.write(doc.toByteArray(2));
  projFile.close();
}

void removeOutputParams(const QString& projectFile, const int pageIdx) {
  QFile projFile(projectFile);
  BOOST_REQUIRE(projFile.open(QIODevice::ReadOnly));
  QDomDocument doc;
  BOOST_REQUIRE(doc.setContent(projFile.readAll()));
  projFile.close();

  const QDomNodeList filters = doc.elementsByTagName("output");
  BOOST_REQUIRE_EQUAL(filters.size(), 1);
  const QDomNodeList pageEls = filters.at(0).toElement().elementsByTagName("page");
  BOOST_REQUIRE(pageIdx < pageEls.size());
  QDomElement pageEl = pageEls.at(pageIdx).toElement();
  QDomElement outParamsEl = pageEl.firstChildElement("output-params");
  BOOST_REQUIRE(!outParamsEl.isNull());
  pageEl.removeChild(outParamsEl);

  BOOST_REQUIRE(projFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
  projFile.write(doc.toByteArray(2));
  projFile.close();
}

int countPdfPageObjects(const QByteArray& pdfBytes) {
  static const QRegularExpression pageRe(QStringLiteral("/Type\\s*/Page\\b"));
  int count = 0;
  auto it = pageRe.globalMatch(QString::fromLatin1(pdfBytes));
  while (it.hasNext()) {
    it.next();
    ++count;
  }
  return count;
}

class StreamCallbackDevice : public QIODevice {
 public:
  explicit StreamCallbackDevice(std::function<void(const QString&)> onWrite) : m_onWrite(std::move(onWrite)) {
    open(QIODevice::WriteOnly);
  }

  const QString& captured() const { return m_captured; }

 protected:
  qint64 readData(char*, qint64) override { return -1; }
  qint64 writeData(const char* data, qint64 len) override {
    const QString chunk = QString::fromUtf8(data, static_cast<qsizetype>(len));
    m_captured += chunk;
    if (m_onWrite) {
      m_onWrite(m_captured);
    }
    return len;
  }

 private:
  QString m_captured;
  std::function<void(const QString&)> m_onWrite;
};

}  // namespace

BOOST_AUTO_TEST_SUITE(ExportOnlyTestSuite)

BOOST_AUTO_TEST_CASE(test_multipage_subset_order_and_immutability) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  for (int i = 1; i <= 3; ++i) {
    BOOST_REQUIRE(makePageImage(QString::number(i)).save(QDir(inputDir).filePath(QString("page%1.png").arg(i)), "PNG"));
  }

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, false);

  // Remove cache directory so any unexpected recomputation would recreate it.
  const QString cacheDir = QDir(inputDir).filePath("out/cache");
  QDir(cacheDir).removeRecursively();

  const DirSnapshot before = snapshotTree(projTree);

  const QString exportDir = dir.filePath("exports");
  const QString reportFile = dir.filePath("report.json");
  QString out;
  QString err;
  QString progress;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  QTextStream progressStream(&progress);
  const std::atomic<bool> cancel{false};

  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("all_pages");
  opts.formats = QStringLiteral("pdf");
  opts.reportFile = reportFile;
  opts.threads = 1;

  // Read-only status reports folderWritable=null / readiness=unverified for the new folder,
  // yet exportOnly concretely checks writability and succeeds.
  CommandLineRun::ExportStatusOptions statusOpts;
  statusOpts.projectFile = projectFile;
  statusOpts.exportDir = exportDir;
  statusOpts.exportName = QStringLiteral("all_pages");
  statusOpts.formats = QStringLiteral("pdf");
  QString statusOut;
  QString statusErr;
  QTextStream statusOutStream(&statusOut);
  QTextStream statusErrStream(&statusErr);
  BOOST_REQUIRE_EQUAL(CommandLineRun::exportStatus(statusOpts, statusOutStream, statusErrStream),
                      CommandLineRun::SUCCESS);
  const QJsonObject stJson = parseJson(statusOut);
  BOOST_CHECK(stJson["targets"].toObject().value("folderWritable").isNull());
  BOOST_CHECK_EQUAL(stJson["prerequisites"].toObject().value("readiness").toString().toStdString(), "unverified");

  const auto rc = CommandLineRun::exportOnly(opts, outStream, errStream, cancel, &progressStream);
  BOOST_REQUIRE_MESSAGE(rc == CommandLineRun::SUCCESS, err.toStdString());

  const QString pdfPath = QDir(exportDir).filePath("all_pages.pdf");
  BOOST_REQUIRE(QFileInfo::exists(pdfPath));
  BOOST_CHECK_EQUAL(countPdfPageObjects(readFileBytes(pdfPath)), 3);

  // Progress JSON contains export and run-end events.
  BOOST_CHECK(progress.contains(QStringLiteral("\"event\":\"export\"")));
  BOOST_CHECK(progress.contains(QStringLiteral("\"event\":\"run-end\"")));

  const QJsonObject report = readJsonFile(reportFile);
  BOOST_CHECK_EQUAL(report["schemaVersion"].toInt(), 1);
  const QJsonObject runObj = report["run"].toObject();
  BOOST_CHECK_EQUAL(runObj["mode"].toString().toStdString(), "export-only");
  BOOST_CHECK_EQUAL(runObj["lastStep"].toString().toStdString(), "export");
  BOOST_CHECK_EQUAL(runObj["exitCode"].toInt(), 0);
  BOOST_CHECK(!runObj["saved"].toBool());
  BOOST_CHECK(!runObj["canceled"].toBool());
  BOOST_CHECK_EQUAL(runObj["exportStatus"].toObject().value("upToDate").toInt(), 3);
  BOOST_CHECK_EQUAL(report["exports"].toArray().size(), 1);
  BOOST_CHECK_EQUAL(report["pages"].toArray().size(), 3);

  // Verify subset export keeps project order (pages 3,1 -> project order page1, page3).
  opts.pages = QStringLiteral("3,1");
  opts.exportName = QStringLiteral("subset_pages");
  opts.reportFile = dir.filePath("report_subset.json");
  out.clear();
  err.clear();
  progress.clear();
  BOOST_REQUIRE_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel, &progressStream),
                      CommandLineRun::SUCCESS);
  const QString subsetPdf = QDir(exportDir).filePath("subset_pages.pdf");
  BOOST_REQUIRE(QFileInfo::exists(subsetPdf));
  BOOST_CHECK_EQUAL(countPdfPageObjects(readFileBytes(subsetPdf)), 2);

  const QJsonObject subReport = readJsonFile(*opts.reportFile);
  const QJsonArray subPages = subReport["pages"].toArray();
  BOOST_REQUIRE_EQUAL(subPages.size(), 3);
  BOOST_CHECK_EQUAL(subPages[0].toObject().value("status").toString().toStdString(), "ok");
  BOOST_CHECK_EQUAL(subPages[1].toObject().value("status").toString().toStdString(), "skipped");
  BOOST_CHECK_EQUAL(subPages[2].toObject().value("status").toString().toStdString(), "ok");

  // Strict immutability: project file, inputs, output TIFFs, and absent cache are untouched.
  const DirSnapshot after = snapshotTree(projTree);
  BOOST_CHECK(before == after);
  BOOST_CHECK(!QFileInfo::exists(cacheDir));
}

BOOST_AUTO_TEST_CASE(test_all_four_statuses_and_separate_permissions) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  for (int i = 1; i <= 4; ++i) {
    BOOST_REQUIRE(makePageImage(QString::number(i)).save(QDir(inputDir).filePath(QString("page%1.png").arg(i)), "PNG"));
  }

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, false);

  const QString outDir = QDir(inputDir).filePath("out");
  // page 1: up-to-date
  // page 2: missing (deleted)
  // page 3: outdated (output DPI changed in XML)
  // page 4: unverifiable (output-params removed)
  BOOST_REQUIRE(QFile::remove(QDir(outDir).filePath("page2.tif")));
  mutateOutputPageDpi(projectFile, 2, 300);
  removeOutputParams(projectFile, 3);
  QDir(QDir(outDir).filePath("cache")).removeRecursively();

  const QString exportDir = dir.filePath("exports");
  BOOST_REQUIRE(QDir().mkpath(exportDir));
  const QString targetPdf = QDir(exportDir).filePath("book.pdf");
  const QByteArray existingBytes("%PDF-existing-sentinel");
  BOOST_REQUIRE(Tests::writeFile(targetPdf, existingBytes));
  const DirSnapshot beforeProj = snapshotTree(projTree);
  const DirSnapshot beforeExp = snapshotTree(exportDir);

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};

  // 1) Missing page unconditionally fails even with --allow-outdated --overwrite.
  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("book");
  opts.formats = QStringLiteral("pdf");
  opts.allowOutdated = true;
  opts.overwrite = true;
  opts.reportFile = dir.filePath("r_missing.json");
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::EXPORT_FAILED);
  BOOST_CHECK(err.contains(QStringLiteral("file-missing")));
  BOOST_CHECK(beforeProj == snapshotTree(projTree));
  BOOST_CHECK(beforeExp == snapshotTree(exportDir));
  const QJsonObject repMissing = readJsonFile(*opts.reportFile);
  BOOST_CHECK_EQUAL(repMissing["pages"].toArray()[1].toObject().value("outputStatus").toString().toStdString(),
                    "missing");

  // Unreadable TIFF on page 2 is also refused unconditionally.
  BOOST_REQUIRE(Tests::writeFile(QDir(outDir).filePath("page2.tif"), "not a tiff"));
  const DirSnapshot beforeProjCorrupt = snapshotTree(projTree);
  opts.reportFile = dir.filePath("r_unreadable.json");
  err.clear();
  out.clear();
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::EXPORT_FAILED);
  BOOST_CHECK(err.contains(QStringLiteral("unreadable-tiff")));
  BOOST_CHECK(beforeProjCorrupt == snapshotTree(projTree));
  BOOST_CHECK(beforeExp == snapshotTree(exportDir));

  // 2) Subset 1,3,4 (up-to-date, outdated, unverifiable): --overwrite does NOT replace --allow-outdated.
  opts.pages = QStringLiteral("1,3,4");
  opts.allowOutdated = false;
  opts.overwrite = true;
  opts.reportFile = dir.filePath("r_outdated_refused.json");
  err.clear();
  out.clear();
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::EXPORT_FAILED);
  BOOST_CHECK(err.contains(QStringLiteral("outdated")));
  BOOST_CHECK(err.contains(QStringLiteral("unverifiable")));
  BOOST_CHECK(beforeProjCorrupt == snapshotTree(projTree));
  BOOST_CHECK(beforeExp == snapshotTree(exportDir));
  const QJsonObject repRefused = readJsonFile(*opts.reportFile);
  BOOST_CHECK_EQUAL(repRefused["run"].toObject().value("exportStatus").toObject().value("outdated").toInt(), 1);
  BOOST_CHECK_EQUAL(repRefused["run"].toObject().value("exportStatus").toObject().value("unverifiable").toInt(), 1);

  // 3) --allow-outdated does NOT replace --overwrite: existing target stays untouched.
  opts.allowOutdated = true;
  opts.overwrite = false;
  opts.reportFile = dir.filePath("r_overwrite_refused.json");
  err.clear();
  out.clear();
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::EXPORT_FAILED);
  BOOST_CHECK(err.contains(QStringLiteral("--overwrite")));
  BOOST_CHECK(beforeProjCorrupt == snapshotTree(projTree));
  BOOST_CHECK(beforeExp == snapshotTree(exportDir));
  BOOST_CHECK(readFileBytes(targetPdf) == existingBytes);

  // 4) Both --allow-outdated and --overwrite succeeds and clearly reports outdated/unverifiable counts.
  opts.allowOutdated = true;
  opts.overwrite = true;
  opts.reportFile = dir.filePath("r_both_ok.json");
  err.clear();
  out.clear();
  BOOST_REQUIRE_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
  BOOST_CHECK(err.contains(QStringLiteral("--allow-outdated")));
  BOOST_CHECK(beforeProjCorrupt == snapshotTree(projTree));
  BOOST_CHECK_EQUAL(countPdfPageObjects(readFileBytes(targetPdf)), 3);

  const QJsonObject repOk = readJsonFile(*opts.reportFile);
  const QJsonObject runOk = repOk["run"].toObject();
  BOOST_CHECK(runOk["allowOutdated"].toBool());
  BOOST_CHECK(runOk["overwrite"].toBool());
  BOOST_CHECK_EQUAL(runOk["exportedOutdatedPages"].toInt(), 1);
  BOOST_CHECK_EQUAL(runOk["exportedUnverifiablePages"].toInt(), 1);
  const QJsonArray pagesArr = repOk["pages"].toArray();
  BOOST_CHECK_EQUAL(pagesArr[0].toObject().value("outputStatus").toString().toStdString(), "up-to-date");
  BOOST_CHECK_EQUAL(pagesArr[1].toObject().value("status").toString().toStdString(), "skipped");
  BOOST_CHECK_EQUAL(pagesArr[2].toObject().value("outputStatus").toString().toStdString(), "outdated");
  BOOST_CHECK_EQUAL(pagesArr[3].toObject().value("outputStatus").toString().toStdString(), "unverifiable");
}

BOOST_AUTO_TEST_CASE(test_no_recomputation_exports_existing_tiff_verbatim) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage(QStringLiteral("A")).save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, false);

  const QString outDir = QDir(inputDir).filePath("out");
  const QString page1Tif = QDir(outDir).filePath("page1.tif");
  const QString cacheDir = QDir(outDir).filePath("cache");
  QDir(cacheDir).removeRecursively();

  // Replace page1.tif with a tiny 73x111 RGB TIFF (completely distinct dimensions from processed output).
  QImage sentinel(73, 111, QImage::Format_RGB32);
  sentinel.fill(QColor(10, 90, 200));
  sentinel.setDotsPerMeterX(qRound(100.0 / 0.0254));
  sentinel.setDotsPerMeterY(qRound(100.0 / 0.0254));
  BOOST_REQUIRE(TiffWriter::writeImage(page1Tif, sentinel, {COMPRESSION_LZW, COMPRESSION_DEFLATE, 85}));

  // Change output DPI in XML so page is outdated; any recomputation would overwrite 73x111 and recreate cache/.
  mutateOutputPageDpi(projectFile, 0, 300);

  const DirSnapshot before = snapshotTree(projTree);

  const QString exportDir = dir.filePath("exports");
  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("verbatim");
  opts.formats = QStringLiteral("pdf");
  opts.allowOutdated = true;
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};

  BOOST_REQUIRE_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);

  // Proof 1: zero changes in project tree and cache still absent.
  BOOST_CHECK(before == snapshotTree(projTree));
  BOOST_CHECK(!QFileInfo::exists(cacheDir));

  // Proof 2: exported PDF embeds the exact 73x111 pixel sentinel TIFF.
  const QByteArray pdfBytes = readFileBytes(QDir(exportDir).filePath("verbatim.pdf"));
  BOOST_CHECK(pdfBytes.contains("/Width 73"));
  BOOST_CHECK(pdfBytes.contains("/Height 111"));
}

BOOST_AUTO_TEST_CASE(test_missing_export_targets_below_linked_directory) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString input = dir.filePath("input");
  BOOST_REQUIRE(QDir().mkpath(input));
  BOOST_REQUIRE(makePageImage().save(dir.filePath("input/page1.png"), "PNG"));
  const QString project = dir.filePath("book.ScanTailor");
  runProjectToOutput(input, project);
  setPdfTextLayer(project, false);

  // Model a temporary directory reached through an alias, as with /var on macOS.
#ifdef Q_OS_WIN
  QProcess junction;
  junction.setWorkingDirectory(dir.path());
  junction.start(QStringLiteral("cmd.exe"), {"/d", "/c", "mklink", "/J", "alias", "input"});
  BOOST_REQUIRE(junction.waitForFinished());
  BOOST_REQUIRE_MESSAGE(junction.exitCode() == 0, junction.readAllStandardError().constData());
#else
  BOOST_REQUIRE(QFile::link(input, dir.filePath("alias")));
#endif
  BOOST_REQUIRE(QDir().mkpath(dir.filePath("input/out/cache")));
  BOOST_REQUIRE(QDir().mkpath(dir.filePath("input/book_alto")));
  const DirSnapshot before = snapshotTree(input);
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};
  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = project;
  opts.exportDir = dir.filePath("alias/out/cache");
  opts.exportName = QStringLiteral("book");
  opts.formats = QStringLiteral("pdf");
  opts.overwrite = true;
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);

  opts.exportDir = input;
  opts.reportFile = dir.filePath("alias/out/cache/report.json");
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);

  opts.formats = QStringLiteral("alto");
  opts.reportFile = dir.filePath("alias/book_alto/report.json");
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(before == snapshotTree(input));
}

BOOST_AUTO_TEST_CASE(report_files_respect_protected_output_subfolders) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString input = dir.filePath("input");
  BOOST_REQUIRE(QDir().mkpath(input));
  BOOST_REQUIRE(makePageImage().save(dir.filePath("input/page1.png"), "PNG"));
  const QString project = dir.filePath("book.ScanTailor");
  runProjectToOutput(input, project);
  setPdfTextLayer(project, false);

  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = project;
  opts.exportDir = dir.filePath("exports");
  opts.exportName = QStringLiteral("book");
  opts.formats = QStringLiteral("pdf");
  opts.overwrite = true;
  const std::atomic<bool> cancel{false};
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const QDir output(dir.filePath("input/out"));
  const QStringList protectedDirectories{"cache",      "cache/nested", "cache/automask",     "cache/speckles",
                                         "foreground", "background",   "original_background"};
  for (const QString& subdir : protectedDirectories) {
    BOOST_TEST_CONTEXT(subdir.toStdString()) {
      BOOST_REQUIRE(output.mkpath(subdir));
      opts.reportFile = output.filePath(subdir + "/report.json");
      const auto before = snapshotTree(dir.path());
      BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
      BOOST_CHECK(before == snapshotTree(dir.path()));
    }
  }

  BOOST_REQUIRE(output.mkpath("cache-reports"));
  const QStringList allowedReports{"report.json", "cache-reports/report.json"};
  for (const QString& name : allowedReports) {
    opts.reportFile = output.filePath(name);
    BOOST_REQUIRE_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
    BOOST_CHECK(!readJsonFile(*opts.reportFile).isEmpty());
  }
}

BOOST_AUTO_TEST_CASE(test_collisions_and_protected_targets) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage().save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, false);

  const QString outDir = QDir(inputDir).filePath("out");
  QDir(QDir(outDir).filePath("cache")).removeRecursively();
  const DirSnapshot before = snapshotTree(projTree);

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};

  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.formats = QStringLiteral("pdf");
  opts.overwrite = true;

  // Collision: export target == project file (create an exact matching path via report-file and altoDir).
  opts.exportDir = dir.filePath("exports");
  opts.exportName = QStringLiteral("safe");
  opts.reportFile = projectFile;
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);

  // Collision: ALTO folder enclosing project input images / project file / output folder.
  {
    QTemporaryDir colDir;
    BOOST_REQUIRE(colDir.isValid());
    const QString colInput = colDir.filePath("book_alto");
    BOOST_REQUIRE(QDir().mkpath(colInput));
    BOOST_REQUIRE(makePageImage().save(QDir(colInput).filePath("page1.png"), "PNG"));
    const QString colProj = colDir.filePath("book.ScanTailor");
    runProjectToOutput(colInput, colProj);
    setPdfTextLayer(colProj, false);
    const DirSnapshot beforeCol = snapshotTree(colDir.path());

    CommandLineRun::ExportOnlyOptions colOpts;
    colOpts.projectFile = colProj;
    colOpts.exportDir = colDir.path();
    colOpts.exportName = QStringLiteral("book");
    colOpts.formats = QStringLiteral("alto");
    colOpts.overwrite = true;
    err.clear();
    out.clear();
    BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(colOpts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(beforeCol == snapshotTree(colDir.path()));
  }

  // Collision: ALTO folder inside cache/ or enclosing output folder.
  {
    QTemporaryDir outColDir;
    BOOST_REQUIRE(outColDir.isValid());
    const QString outColInput = outColDir.filePath("input");
    BOOST_REQUIRE(QDir().mkpath(outColInput));
    BOOST_REQUIRE(makePageImage().save(QDir(outColInput).filePath("page1.png"), "PNG"));
    const QString outColProj = outColDir.filePath("book.ScanTailor");
    runProjectToOutput(outColInput, outColProj);
    setPdfTextLayer(outColProj, false);

    // Export into cache/ subdir (protected) -> USAGE_ERROR
    CommandLineRun::ExportOnlyOptions cacheOpts;
    cacheOpts.projectFile = outColProj;
    cacheOpts.exportDir = QDir(outColInput).filePath("out/cache");
    cacheOpts.exportName = QStringLiteral("inside_cache");
    cacheOpts.formats = QStringLiteral("pdf");
    cacheOpts.overwrite = true;
    err.clear();
    out.clear();
    BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(cacheOpts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
  }

  // Collision: report-file == output TIFF.
  err.clear();
  opts.reportFile = QDir(outDir).filePath("page1.tif");
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);

  // Collision: report-file == export target PDF.
  err.clear();
  opts.reportFile = QDir(dir.filePath("exports")).filePath("safe.pdf");
  BOOST_REQUIRE(QDir().mkpath(dir.filePath("exports")));
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);

  // Collision: ALTO folder encloses project input images.
  err.clear();
  opts.reportFile.reset();
  opts.formats = QStringLiteral("alto");
  opts.exportDir = projTree;
  // Rename check: input_alto doesn't match input, so create a subfolder collision with an existing output dir.
  opts.exportDir = dir.filePath("exports");
  opts.exportName = QStringLiteral("foreign");
  const QString foreignAlto = QDir(dir.filePath("exports")).filePath("foreign_alto");
  BOOST_REQUIRE(QDir().mkpath(foreignAlto));
  const QString keepFile = QDir(foreignAlto).filePath("notes.txt");
  BOOST_REQUIRE(Tests::writeFile(keepFile, "do not delete"));
  // Even with --overwrite, foreign files inside ALTO folder prevent replacement.
  opts.overwrite = true;
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::EXPORT_FAILED);
  BOOST_CHECK(readFileBytes(keepFile) == QByteArray("do not delete"));

  // Existing directory at PDF target path: refused even with --overwrite.
  err.clear();
  opts.formats = QStringLiteral("pdf");
  opts.exportName = QStringLiteral("dir_target");
  const QString dirAtPdf = QDir(dir.filePath("exports")).filePath("dir_target.pdf");
  BOOST_REQUIRE(QDir().mkpath(dirAtPdf));
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::EXPORT_FAILED);
  BOOST_CHECK(QFileInfo(dirAtPdf).isDir());

  // Existing file at ALTO folder path: refused even with --overwrite.
  err.clear();
  opts.formats = QStringLiteral("alto");
  opts.exportName = QStringLiteral("file_target");
  const QString fileAtAlto = QDir(dir.filePath("exports")).filePath("file_target_alto");
  BOOST_REQUIRE(Tests::writeFile(fileAtAlto, "keep me"));
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::EXPORT_FAILED);
  BOOST_CHECK(readFileBytes(fileAtAlto) == QByteArray("keep me"));

  // Report-file inside ALTO folder: refused as usage error.
  err.clear();
  opts.exportName = QStringLiteral("new_alto");
  const QString insideAlto = QDir(dir.filePath("exports")).filePath("new_alto_alto");
  BOOST_REQUIRE(QDir().mkpath(insideAlto));
  opts.reportFile = QDir(insideAlto).filePath("report.json");
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);

  // Project tree stayed 100% untouched throughout all collision checks.
  BOOST_CHECK(before == snapshotTree(projTree));
}

BOOST_AUTO_TEST_CASE(test_missing_ocr_languages_and_cancel) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage(QStringLiteral("HELLO")).save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);

  // 1) Missing OCR language -> PROJECT_UNUSABLE (2), no output created.
  setPdfTextLayer(projectFile, true, {QStringLiteral("zzz_missing_lang_test")});
  const DirSnapshot before = snapshotTree(projTree);
  const QString exportDir = dir.filePath("exports");
  const QString emptyUserDir = dir.filePath("empty_tessdata");
  OcrLanguages::setUserDirOverride(emptyUserDir);

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancelFalse{false};

  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("ocr_missing");
  opts.formats = QStringLiteral("txt");
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancelFalse),
                    CommandLineRun::PROJECT_UNUSABLE);
  OcrLanguages::setUserDirOverride(QString());
  BOOST_CHECK(!QFileInfo::exists(exportDir));
  BOOST_CHECK(!QFileInfo::exists(emptyUserDir));
  BOOST_CHECK(before == snapshotTree(projTree));

  // 2) Pre-cancelled export -> CANCELLED (5), report written with canceled=true, nothing created.
  setPdfTextLayer(projectFile, false);
  const std::atomic<bool> cancelTrue{true};
  opts.formats = QStringLiteral("pdf");
  opts.reportFile = dir.filePath("cancelled_report.json");
  err.clear();
  out.clear();
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancelTrue), CommandLineRun::CANCELLED);
  BOOST_CHECK(!QFileInfo::exists(exportDir));
  const QJsonObject rep = readJsonFile(*opts.reportFile);
  BOOST_CHECK_EQUAL(rep["run"].toObject().value("exitCode").toInt(), 5);
  BOOST_CHECK(rep["run"].toObject().value("canceled").toBool());
}

BOOST_AUTO_TEST_CASE(test_export_only_ocr_formats_when_installed) {
  const QStringList missingEng = OcrLanguages::missing({QStringLiteral("eng")});
  if (!missingEng.isEmpty()) {
    BOOST_TEST_MESSAGE("Skipping OCR export-only test because 'eng' tessdata is not installed.");
    return;
  }

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage(QStringLiteral("TEST")).save(QDir(inputDir).filePath("page1.png"), "PNG"));
  BOOST_REQUIRE(makePageImage(QStringLiteral("PAGE")).save(QDir(inputDir).filePath("page2.png"), "PNG"));

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, true, {QStringLiteral("eng")});
  const DirSnapshot before = snapshotTree(projTree);

  const QString exportDir = dir.filePath("ocr_exports");
  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("book");
  opts.formats = QStringLiteral("pdf,txt,hocr,alto");
  opts.threads = 2;

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};

  BOOST_REQUIRE_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
  BOOST_CHECK(QFileInfo::exists(QDir(exportDir).filePath("book.pdf")));
  BOOST_CHECK(QFileInfo::exists(QDir(exportDir).filePath("book.txt")));
  BOOST_CHECK(QFileInfo::exists(QDir(exportDir).filePath("book.hocr")));
  const QDir altoDir(QDir(exportDir).filePath("book_alto"));
  BOOST_REQUIRE(altoDir.exists());
  const QStringList altoFiles = altoDir.entryList({QStringLiteral("*.xml")}, QDir::Files, QDir::Name);
  BOOST_REQUIRE_EQUAL(altoFiles.size(), 2);
  BOOST_CHECK(altoFiles[0].startsWith(QStringLiteral("0001_page1")));
  BOOST_CHECK(altoFiles[1].startsWith(QStringLiteral("0002_page2")));
  BOOST_CHECK(before == snapshotTree(projTree));
}

BOOST_AUTO_TEST_CASE(test_report_write_failure_returns_export_failed) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage().save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, false);

  const QString reportFile = dir.filePath("readonly_report.json");
  BOOST_REQUIRE(Tests::writeFile(reportFile, "locked"));
  BOOST_REQUIRE(QFile::setPermissions(reportFile, QFileDevice::ReadOwner | QFileDevice::ReadUser));

  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = dir.filePath("exports");
  opts.exportName = QStringLiteral("book");
  opts.formats = QStringLiteral("pdf");
  opts.reportFile = reportFile;

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};

  const auto rc = CommandLineRun::exportOnly(opts, outStream, errStream, cancel);
  QFile::setPermissions(
      reportFile, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadUser | QFileDevice::WriteUser);
  // Pre-existing report file is rejected before export without side effects.
  BOOST_CHECK_EQUAL(rc, CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(readFileBytes(reportFile) == QByteArray("locked"));
  BOOST_CHECK(!QFileInfo::exists(QDir(opts.exportDir.value()).filePath("book.pdf")));
}

BOOST_AUTO_TEST_CASE(test_existing_report_file_is_not_overwritten) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage().save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, false);
  const DirSnapshot beforeProj = snapshotTree(projTree);

  const QString exportDir = dir.filePath("exports");
  BOOST_REQUIRE(QDir().mkpath(exportDir));
  const QString reportFile = QDir(exportDir).filePath("report.json");
  const QByteArray markerA("other writer marker A");
  BOOST_REQUIRE(Tests::writeFile(reportFile, markerA));

  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("trial");
  opts.formats = QStringLiteral("pdf");
  opts.reportFile = reportFile;
  opts.overwrite = false;

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};

  // Free PDF target + existing report: must reject before export without touching report or creating PDF.
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(readFileBytes(reportFile) == markerA);
  BOOST_CHECK(!QFileInfo::exists(QDir(exportDir).filePath("trial.pdf")));

  // Existing PDF target + existing report: must reject without touching either file.
  const QString trialPdf = QDir(exportDir).filePath("trial.pdf");
  const QByteArray pdfMarker("%PDF-existing-trial");
  BOOST_REQUIRE(Tests::writeFile(trialPdf, pdfMarker));
  const QByteArray markerB("other writer marker B");
  BOOST_REQUIRE(Tests::writeFile(reportFile, markerB));
  out.clear();
  err.clear();
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(readFileBytes(reportFile) == markerB);
  BOOST_CHECK(readFileBytes(trialPdf) == pdfMarker);

  // Even with --overwrite, an existing report file must not be overwritten.
  opts.overwrite = true;
  out.clear();
  err.clear();
  BOOST_CHECK_EQUAL(CommandLineRun::exportOnly(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(readFileBytes(reportFile) == markerB);
  BOOST_CHECK(readFileBytes(trialPdf) == pdfMarker);

  BOOST_CHECK(beforeProj == snapshotTree(projTree));
}

BOOST_AUTO_TEST_CASE(test_late_pdf_target_collision_is_rejected_without_overwrite) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage().save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, false);
  const DirSnapshot beforeProj = snapshotTree(projTree);

  const QString exportDir = dir.filePath("exports");
  const QString trialPdf = QDir(exportDir).filePath("trial.pdf");
  const QByteArray lateMarker("foreign pdf created after pre-check");
  bool injected = false;

  StreamCallbackDevice outDevice([&](const QString& text) {
    if (!injected && text.contains(QStringLiteral("Export: 1 of 1"))) {
      injected = true;
      BOOST_REQUIRE(Tests::writeFile(trialPdf, lateMarker));
    }
  });
  QTextStream outStream(&outDevice);
  QString err;
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};

  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("trial");
  opts.formats = QStringLiteral("pdf");
  opts.overwrite = false;

  const auto rc = CommandLineRun::exportOnly(opts, outStream, errStream, cancel);
  BOOST_REQUIRE(injected);
  BOOST_CHECK_EQUAL(rc, CommandLineRun::EXPORT_FAILED);
  BOOST_CHECK(readFileBytes(trialPdf) == lateMarker);
  const QStringList entries = QDir(exportDir).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
  BOOST_CHECK(entries == QStringList{QStringLiteral("trial.pdf")});
  BOOST_CHECK(beforeProj == snapshotTree(projTree));
}

BOOST_AUTO_TEST_CASE(test_late_pdf_target_collision_allowed_with_overwrite) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage().save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, false);
  const DirSnapshot beforeProj = snapshotTree(projTree);

  const QString exportDir = dir.filePath("exports");
  const QString trialPdf = QDir(exportDir).filePath("trial.pdf");
  const QByteArray lateMarker("replaceable pdf created after pre-check");
  bool injected = false;

  StreamCallbackDevice outDevice([&](const QString& text) {
    if (!injected && text.contains(QStringLiteral("Export: 1 of 1"))) {
      injected = true;
      BOOST_REQUIRE(Tests::writeFile(trialPdf, lateMarker));
    }
  });
  QTextStream outStream(&outDevice);
  QString err;
  QTextStream errStream(&err);
  const std::atomic<bool> cancel{false};

  CommandLineRun::ExportOnlyOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("trial");
  opts.formats = QStringLiteral("pdf");
  opts.overwrite = true;

  const auto rc = CommandLineRun::exportOnly(opts, outStream, errStream, cancel);
  BOOST_REQUIRE(injected);
  BOOST_CHECK_EQUAL(rc, CommandLineRun::SUCCESS);
  const QByteArray finalBytes = readFileBytes(trialPdf);
  BOOST_CHECK(finalBytes != lateMarker);
  BOOST_CHECK_EQUAL(countPdfPageObjects(finalBytes), 1);
  const QStringList entries = QDir(exportDir).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
  BOOST_CHECK(entries == QStringList{QStringLiteral("trial.pdf")});
  BOOST_CHECK(beforeProj == snapshotTree(projTree));
}

BOOST_AUTO_TEST_CASE(test_late_report_collision_on_success_and_error_paths) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projTree = dir.filePath("proj");
  const QString inputDir = QDir(projTree).filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage().save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = QDir(projTree).filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);
  setPdfTextLayer(projectFile, false);
  const DirSnapshot beforeProj = snapshotTree(projTree);

  // 1) Export succeeds, but report.json appears after pre-check: report stays untouched, exit becomes EXPORT_FAILED.
  {
    const QString exportDir = dir.filePath("exp_success");
    const QString reportFile = dir.filePath("late_success_report.json");
    const QByteArray marker("late-report-on-success");
    bool injected = false;
    StreamCallbackDevice outDevice([&](const QString& text) {
      if (!injected && text.contains(QStringLiteral("Export: 1 of 1"))) {
        injected = true;
        BOOST_REQUIRE(Tests::writeFile(reportFile, marker));
      }
    });
    QTextStream outStream(&outDevice);
    QString err;
    QTextStream errStream(&err);
    const std::atomic<bool> cancel{false};

    CommandLineRun::ExportOnlyOptions opts;
    opts.projectFile = projectFile;
    opts.exportDir = exportDir;
    opts.exportName = QStringLiteral("trial");
    opts.formats = QStringLiteral("pdf");
    opts.reportFile = reportFile;
    opts.overwrite = true;  // --overwrite must NOT allow overwriting reportFile either.

    const auto rc = CommandLineRun::exportOnly(opts, outStream, errStream, cancel);
    BOOST_REQUIRE(injected);
    BOOST_CHECK_EQUAL(rc, CommandLineRun::EXPORT_FAILED);
    BOOST_CHECK(readFileBytes(reportFile) == marker);
    BOOST_CHECK(QFileInfo::exists(QDir(exportDir).filePath("trial.pdf")));
  }

  // 2) Cancel error path + late report.json: preserves CANCELLED (5) and leaves report.json untouched.
  {
    const QString exportDir = dir.filePath("exp_cancel");
    const QString reportFile = dir.filePath("late_cancel_report.json");
    const QByteArray marker("late-report-on-cancel");
    std::atomic<bool> cancel{false};
    bool injected = false;
    StreamCallbackDevice outDevice([&](const QString& text) {
      if (!injected && text.contains(QStringLiteral("Export: 1 of 1"))) {
        injected = true;
        cancel.store(true);
        BOOST_REQUIRE(Tests::writeFile(reportFile, marker));
      }
    });
    QTextStream outStream(&outDevice);
    QString err;
    QTextStream errStream(&err);

    CommandLineRun::ExportOnlyOptions opts;
    opts.projectFile = projectFile;
    opts.exportDir = exportDir;
    opts.exportName = QStringLiteral("trial");
    opts.formats = QStringLiteral("pdf");
    opts.reportFile = reportFile;

    const auto rc = CommandLineRun::exportOnly(opts, outStream, errStream, cancel);
    BOOST_REQUIRE(injected);
    BOOST_CHECK_EQUAL(rc, CommandLineRun::CANCELLED);
    BOOST_CHECK(readFileBytes(reportFile) == marker);
    BOOST_CHECK(!QFileInfo::exists(QDir(exportDir).filePath("trial.pdf")));
  }

  // 3) Export failure (late PDF collision) + late report.json: preserves EXPORT_FAILED (4) and protects both files.
  {
    const QString exportDir = dir.filePath("exp_both");
    const QString trialPdf = QDir(exportDir).filePath("trial.pdf");
    const QString reportFile = dir.filePath("late_both_report.json");
    const QByteArray pdfMarker("foreign-pdf");
    const QByteArray repMarker("foreign-report");
    bool injected = false;
    StreamCallbackDevice outDevice([&](const QString& text) {
      if (!injected && text.contains(QStringLiteral("Export: 1 of 1"))) {
        injected = true;
        BOOST_REQUIRE(Tests::writeFile(trialPdf, pdfMarker));
        BOOST_REQUIRE(Tests::writeFile(reportFile, repMarker));
      }
    });
    QTextStream outStream(&outDevice);
    QString err;
    QTextStream errStream(&err);
    const std::atomic<bool> cancel{false};

    CommandLineRun::ExportOnlyOptions opts;
    opts.projectFile = projectFile;
    opts.exportDir = exportDir;
    opts.exportName = QStringLiteral("trial");
    opts.formats = QStringLiteral("pdf");
    opts.reportFile = reportFile;
    opts.overwrite = false;

    const auto rc = CommandLineRun::exportOnly(opts, outStream, errStream, cancel);
    BOOST_REQUIRE(injected);
    BOOST_CHECK_EQUAL(rc, CommandLineRun::EXPORT_FAILED);
    BOOST_CHECK(readFileBytes(trialPdf) == pdfMarker);
    BOOST_CHECK(readFileBytes(reportFile) == repMarker);
    const QStringList entries = QDir(exportDir).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    BOOST_CHECK(entries == QStringList{QStringLiteral("trial.pdf")});
  }

  BOOST_CHECK(beforeProj == snapshotTree(projTree));
}

BOOST_AUTO_TEST_SUITE_END()
