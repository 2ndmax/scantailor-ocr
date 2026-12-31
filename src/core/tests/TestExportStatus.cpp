// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <CommandLineRun.h>
#include <ExportPage.h>
#include <ExportStatus.h>
#include <ExportStatusWriter.h>
#include <OcrLanguages.h>
#include <ProjectProfile.h>
#include <ProjectReader.h>
#include <ProjectSession.h>
#include <StageSequence.h>
#include <TiffWriter.h>
#include <tiff.h>

#include <QColor>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTextStream>
#include <atomic>
#include <boost/test/unit_test.hpp>
#include <filesystem>
#include <map>

#include "TestHelpers.h"

namespace {

QImage makePageImage(const QColor& bg = Qt::white) {
  QImage img(400, 500, QImage::Format_RGB32);
  img.fill(bg);
  for (int y = 40; y < 460; y += 20) {
    for (int x = 40; x < 360; ++x) {
      img.setPixelColor(x, y, Qt::black);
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

}  // namespace

BOOST_AUTO_TEST_SUITE(ExportStatusTestSuite)

BOOST_AUTO_TEST_CASE(test_all_four_statuses_and_immutability) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString inputDir = dir.filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  for (int i = 1; i <= 4; ++i) {
    const QString imgPath = QDir(inputDir).filePath(QString("page%1.png").arg(i));
    BOOST_REQUIRE(makePageImage().save(imgPath, "PNG"));
  }

  const QString projectFile = dir.filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);

  // Load project with full output, then manipulate states for the 4 pages:
  // page 1: up-to-date (untouched)
  // page 2: missing (delete output file)
  // page 3: outdated (change output DPI in memory/project file)
  // page 4: unverifiable (remove output-params from project file)
  QFile projFile(projectFile);
  BOOST_REQUIRE(projFile.open(QIODevice::ReadOnly));
  QString xml = QString::fromUtf8(projFile.readAll());
  projFile.close();

  const QString outDir = QDir(inputDir).filePath("out");
  QString page2Out = QDir(outDir).filePath("page2.tif");
  BOOST_REQUIRE(QFileInfo::exists(page2Out));
  BOOST_REQUIRE(QFile::remove(page2Out));

  // Mutate page 3's output DPI from 600 to 300 in the project XML so its stored outputParams differ.
  // Mutate page 4 by removing its <output-params> element.
  QDomDocument doc;
  BOOST_REQUIRE(doc.setContent(xml));
  const QDomNodeList filters = doc.elementsByTagName("output");
  BOOST_REQUIRE_EQUAL(filters.size(), 1);
  const QDomNodeList pageEls = filters.at(0).toElement().elementsByTagName("page");
  BOOST_REQUIRE_EQUAL(pageEls.size(), 4);

  // page 3 (index 2): bump output DPI
  {
    QDomElement paramsEl = pageEls.at(2).toElement().firstChildElement("params");
    QDomElement dpiEl = paramsEl.firstChildElement("dpi");
    dpiEl.setAttribute("horizontal", "300");
    dpiEl.setAttribute("vertical", "300");
  }
  // page 4 (index 3): drop output-params
  {
    QDomElement p4 = pageEls.at(3).toElement();
    QDomElement outParamsEl = p4.firstChildElement("output-params");
    BOOST_REQUIRE(!outParamsEl.isNull());
    p4.removeChild(outParamsEl);
  }

  BOOST_REQUIRE(projFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
  projFile.write(doc.toByteArray(2));
  projFile.close();

  // Remove cache directory if any to verify status never creates it.
  const QString cacheDir = QDir(outDir).filePath("cache");
  QDir(cacheDir).removeRecursively();

  const DirSnapshot before = snapshotTree(dir.path());

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  CommandLineRun::ExportStatusOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = dir.filePath("nonexistent_export");
  opts.formats = QStringLiteral("pdf");
  const auto rc = CommandLineRun::exportStatus(opts, outStream, errStream);
  BOOST_REQUIRE_EQUAL(rc, CommandLineRun::SUCCESS);
  BOOST_CHECK(err.isEmpty());

  const DirSnapshot after = snapshotTree(dir.path());
  BOOST_CHECK(before.dirs == after.dirs);
  BOOST_CHECK(before.fileHashes == after.fileHashes);
  BOOST_CHECK(before.fileSizes == after.fileSizes);
  BOOST_CHECK(before.fileMtimesMs == after.fileMtimesMs);
  BOOST_CHECK(!QFileInfo::exists(dir.filePath("nonexistent_export")));
  BOOST_CHECK(!QFileInfo::exists(cacheDir));

  const QJsonObject json = parseJson(out);
  BOOST_CHECK_EQUAL(json["schemaVersion"].toInt(), 1);
  BOOST_CHECK_EQUAL(json["mode"].toString().toStdString(), "export-status");

  const QJsonObject summary = json["summary"].toObject();
  BOOST_CHECK_EQUAL(summary["selectedPages"].toInt(), 4);
  BOOST_CHECK_EQUAL(summary["upToDate"].toInt(), 1);
  BOOST_CHECK_EQUAL(summary["missing"].toInt(), 1);
  BOOST_CHECK_EQUAL(summary["outdated"].toInt(), 1);
  BOOST_CHECK_EQUAL(summary["unverifiable"].toInt(), 1);

  const QJsonArray pages = json["pages"].toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 4);
  BOOST_CHECK_EQUAL(pages[0].toObject().value("status").toString().toStdString(), "up-to-date");
  BOOST_CHECK_EQUAL(pages[1].toObject().value("status").toString().toStdString(), "missing");
  BOOST_CHECK_EQUAL(pages[2].toObject().value("status").toString().toStdString(), "outdated");
  BOOST_CHECK_EQUAL(pages[3].toObject().value("status").toString().toStdString(), "unverifiable");
  BOOST_CHECK_EQUAL(pages[3].toObject().value("reason").toString().toStdString(), "missing-output-params");

  const QJsonObject targets = json["targets"].toObject();
  BOOST_CHECK(!targets["folderExists"].toBool());
  BOOST_CHECK(targets["folderWritable"].isNull());
  BOOST_CHECK_EQUAL(targets["folderWritableState"].toString().toStdString(), "unknown");

  const QJsonObject prereq = json["prerequisites"].toObject();
  BOOST_CHECK(!prereq["readyForExportOnly"].toBool());
  BOOST_CHECK_EQUAL(prereq["readiness"].toString().toStdString(), "blocked");

  // Subset filter with --pages
  out.clear();
  err.clear();
  opts.pages = QStringLiteral("1,4");
  const auto rcFiltered = CommandLineRun::exportStatus(opts, outStream, errStream);
  BOOST_REQUIRE_EQUAL(rcFiltered, CommandLineRun::SUCCESS);
  const QJsonObject filteredJson = parseJson(out);
  BOOST_CHECK_EQUAL(filteredJson["summary"].toObject().value("selectedPages").toInt(), 2);
  BOOST_CHECK_EQUAL(filteredJson["summary"].toObject().value("upToDate").toInt(), 1);
  BOOST_CHECK_EQUAL(filteredJson["summary"].toObject().value("unverifiable").toInt(), 1);
}

BOOST_AUTO_TEST_CASE(test_existing_outputs_and_unverified_writability) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString inputDir = dir.filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage().save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = dir.filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);

  const QString exportDir = dir.filePath("exports");
  BOOST_REQUIRE(QDir().mkpath(exportDir));

  // No existing targets, no OCR (txt/hocr/alto off, textLayer off -> let's test via project XML or formats)
  // First check default (pdf with textLayer=true likely needs OCR).
  // Disable textLayer in project XML so we can isolate writability & existing-output checks.
  {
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
    pdfEl.setAttribute("textLayer", "0");
    BOOST_REQUIRE(projFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
    projFile.write(doc.toByteArray(2));
    projFile.close();
  }

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  CommandLineRun::ExportStatusOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("mybook");
  opts.formats = QStringLiteral("pdf");

  // Clean target folder: no hard blockers, but writability is unverified (null, not true).
  BOOST_REQUIRE_EQUAL(CommandLineRun::exportStatus(opts, outStream, errStream), CommandLineRun::SUCCESS);
  QJsonObject json = parseJson(out);
  QJsonObject prereq = json["prerequisites"].toObject();
  BOOST_CHECK(prereq["blockers"].toArray().isEmpty());
  BOOST_CHECK(prereq["unverified"].toArray().contains(QStringLiteral("export-folder-writability")));
  BOOST_CHECK(prereq["readyForExportOnly"].isNull());
  BOOST_CHECK_EQUAL(prereq["readiness"].toString().toStdString(), "unverified");

  // Now place an existing PDF at the target path -> overwrite conflict reported as blocker.
  const QString existingPdf = QDir(exportDir).filePath("mybook.pdf");
  {
    QFile f(existingPdf);
    BOOST_REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("dummy");
  }
  out.clear();
  err.clear();
  BOOST_REQUIRE_EQUAL(CommandLineRun::exportStatus(opts, outStream, errStream), CommandLineRun::SUCCESS);
  json = parseJson(out);
  BOOST_CHECK_EQUAL(json["targets"].toObject().value("existing").toArray().size(), 1);
  prereq = json["prerequisites"].toObject();
  BOOST_CHECK(prereq["blockers"].toArray().contains(QStringLiteral("existing-outputs")));
  BOOST_CHECK(!prereq["readyForExportOnly"].toBool());
  BOOST_CHECK_EQUAL(prereq["readiness"].toString().toStdString(), "blocked");
}

BOOST_AUTO_TEST_CASE(test_project_collision_and_ocr_prerequisites) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString inputDir = dir.filePath("book_alto");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  const QString imgPath = QDir(inputDir).filePath("page1.png");
  BOOST_REQUIRE(makePageImage().save(imgPath, "PNG"));

  const QString projectFile = dir.filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);

  // Set a guaranteed missing OCR language so the test does not depend on installed tessdata.
  {
    QFile projFile(projectFile);
    BOOST_REQUIRE(projFile.open(QIODevice::ReadOnly));
    QDomDocument doc;
    BOOST_REQUIRE(doc.setContent(projFile.readAll()));
    projFile.close();
    QDomElement root = doc.documentElement();
    QDomElement procEl = root.firstChildElement("processing-options");
    BOOST_REQUIRE(!procEl.isNull());
    QDomElement ocrEl = procEl.firstChildElement("ocr");
    if (ocrEl.isNull()) {
      ocrEl = doc.createElement("ocr");
      procEl.appendChild(ocrEl);
    }
    ocrEl.setAttribute("languages", "zzz_nonexistent_test_lang");
    BOOST_REQUIRE(projFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
    projFile.write(doc.toByteArray(2));
    projFile.close();
  }

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  CommandLineRun::ExportStatusOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = dir.path();
  opts.exportName = QStringLiteral("book");
  opts.formats = QStringLiteral("alto");

  // Also test missing OCR language reporting without modifying user tessdata dir.
  const QString emptyUserDir = dir.filePath("empty_tessdata");
  OcrLanguages::setUserDirOverride(emptyUserDir);
  BOOST_REQUIRE_EQUAL(CommandLineRun::exportStatus(opts, outStream, errStream), CommandLineRun::SUCCESS);
  OcrLanguages::setUserDirOverride(QString());
  BOOST_CHECK(!QFileInfo::exists(emptyUserDir));

  const QJsonObject json = parseJson(out);
  const QJsonObject collision = json["targets"].toObject().value("projectCollision").toObject();
  BOOST_CHECK_EQUAL(collision["kind"].toString().toStdString(), "project-image");

  const QJsonObject ocr = json["prerequisites"].toObject().value("ocr").toObject();
  BOOST_CHECK(ocr["required"].toBool());
  BOOST_CHECK(ocr["missing"].toArray().contains(QStringLiteral("zzz_nonexistent_test_lang")));
  const QJsonArray blockers = json["prerequisites"].toObject().value("blockers").toArray();
  BOOST_CHECK(blockers.contains(QStringLiteral("project-collision")));
  BOOST_CHECK(blockers.contains(QStringLiteral("missing-ocr-languages")));
}

BOOST_AUTO_TEST_CASE(test_invalid_options_and_missing_project) {
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);

  CommandLineRun::ExportStatusOptions opts;
  opts.projectFile = QStringLiteral("not_a_project.txt");
  BOOST_CHECK_EQUAL(CommandLineRun::exportStatus(opts, outStream, errStream), CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(out.isEmpty());

  err.clear();
  opts.projectFile = QStringLiteral("missing.ScanTailor");
  opts.formats = QStringLiteral("invalidfmt");
  BOOST_CHECK_EQUAL(CommandLineRun::exportStatus(opts, outStream, errStream), CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(out.isEmpty());

  err.clear();
  opts.formats.reset();
  BOOST_CHECK_EQUAL(CommandLineRun::exportStatus(opts, outStream, errStream), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(out.isEmpty());
}

BOOST_AUTO_TEST_CASE(test_quality_summary_multiple_compressions_and_selection) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString inputDir = dir.filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  for (int i = 1; i <= 6; ++i) {
    const QString imgPath = QDir(inputDir).filePath(QString("page%1.png").arg(i));
    BOOST_REQUIRE(makePageImage().save(imgPath, "PNG"));
  }

  const QString projectFile = dir.filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);

  const QString outDir = QDir(inputDir).filePath("out");
  QImage mono = Tests::whiteMonoImage(32, 32);
  QImage rgb(32, 32, QImage::Format_RGB32);
  rgb.fill(QColor(180, 120, 60));
  QImage indexed(32, 32, QImage::Format_Indexed8);
  indexed.setColorCount(3);
  indexed.setColor(0, qRgb(255, 255, 255));
  indexed.setColor(1, qRgb(0, 0, 0));
  indexed.setColor(2, qRgb(190, 40, 40));
  indexed.fill(0);

  // Replace output files with distinct supported TIFF compressions:
  // page 1: bitonal / LZW (lossless)
  // page 2: bitonal / CCITT G4 (lossless)
  // page 3: color / JPEG (lossy -> twice lossy with PDF JPEG)
  // page 4: palette / LZW (posterizedAsJpeg with PDF JPEG)
  // page 5: color / Deflate (lossless in TIFF, lossy in PDF -> not twice lossy)
  // page 6: missing (deleted -> forces trailing push_back into status.pages, excluded from quality)
  BOOST_REQUIRE(
      TiffWriter::writeImage(QDir(outDir).filePath("page1.tif"), mono, {COMPRESSION_LZW, COMPRESSION_LZW, 85}));
  BOOST_REQUIRE(
      TiffWriter::writeImage(QDir(outDir).filePath("page2.tif"), mono, {COMPRESSION_CCITTFAX4, COMPRESSION_LZW, 85}));
  BOOST_REQUIRE(
      TiffWriter::writeImage(QDir(outDir).filePath("page3.tif"), rgb, {COMPRESSION_LZW, COMPRESSION_JPEG, 85}));
  BOOST_REQUIRE(TiffWriter::writeImage(QDir(outDir).filePath("page4.tif"), indexed,
                                       {COMPRESSION_LZW, COMPRESSION_LZW, 85, COMPRESSION_LZW}));
  BOOST_REQUIRE(
      TiffWriter::writeImage(QDir(outDir).filePath("page5.tif"), rgb, {COMPRESSION_LZW, COMPRESSION_DEFLATE, 85}));
  BOOST_REQUIRE(QFile::remove(QDir(outDir).filePath("page6.tif")));

  // Configure PDF compression independently of ExportQuality::summarize:
  // color = JPEG (80), palette = JPEG (80), bitonal = JBIG2, textLayer = 0.
  {
    QFile projFile(projectFile);
    BOOST_REQUIRE(projFile.open(QIODevice::ReadOnly));
    QDomDocument doc;
    BOOST_REQUIRE(doc.setContent(projFile.readAll()));
    projFile.close();
    QDomElement procEl = doc.documentElement().firstChildElement("processing-options");
    BOOST_REQUIRE(!procEl.isNull());
    QDomElement pdfEl = procEl.firstChildElement("pdf");
    if (pdfEl.isNull()) {
      pdfEl = doc.createElement("pdf");
      procEl.appendChild(pdfEl);
    }
    pdfEl.setAttribute("colorCompression", QString::number(static_cast<int>(PdfCompression::JPEG)));
    pdfEl.setAttribute("colorQuality", "80");
    pdfEl.setAttribute("paletteCompression", QString::number(static_cast<int>(PdfCompression::JPEG)));
    pdfEl.setAttribute("paletteQuality", "80");
    pdfEl.setAttribute("bitonalCompression", QString::number(static_cast<int>(PdfCompression::JBIG2)));
    pdfEl.setAttribute("textLayer", "0");
    BOOST_REQUIRE(projFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
    projFile.write(doc.toByteArray(2));
    projFile.close();
  }

  const QString cacheDir = QDir(outDir).filePath("cache");
  QDir(cacheDir).removeRecursively();

  const DirSnapshot before = snapshotTree(dir.path());

  // 1) Full selection (pages 1..6): expects 5 pages in quality summary.
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  CommandLineRun::ExportStatusOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = dir.filePath("exports");
  opts.exportName = QStringLiteral("quality_test");
  opts.formats = QStringLiteral("pdf");
  BOOST_REQUIRE_EQUAL(CommandLineRun::exportStatus(opts, outStream, errStream), CommandLineRun::SUCCESS);
  BOOST_CHECK(err.isEmpty());

  const QJsonObject fullJson = parseJson(out);
  const QJsonObject fullSummary = fullJson["summary"].toObject();
  BOOST_CHECK_EQUAL(fullSummary["selectedPages"].toInt(), 6);
  BOOST_CHECK_EQUAL(fullSummary["missing"].toInt(), 1);

  const QJsonObject fullQuality = fullJson["quality"].toObject();
  BOOST_CHECK_EQUAL(fullQuality["pages"].toInt(), 5);
  BOOST_CHECK_EQUAL(fullQuality["tiffLossyPages"].toInt(), 1);
  BOOST_CHECK_EQUAL(fullQuality["twiceLossyPages"].toInt(), 1);
  BOOST_CHECK_EQUAL(fullQuality["posterizedAsJpegPages"].toInt(), 1);

  const QJsonObject fullPdfCounts = fullQuality["pdfCounts"].toObject();
  BOOST_CHECK_EQUAL(fullPdfCounts["color-grayscale"].toInt(), 2);
  BOOST_CHECK_EQUAL(fullPdfCounts["palette"].toInt(), 1);
  BOOST_CHECK_EQUAL(fullPdfCounts["bitonal"].toInt(), 2);

  const QJsonObject fullTiffCounts = fullQuality["tiffCounts"].toObject();
  const QJsonObject fullColorTiff = fullTiffCounts["color-grayscale"].toObject();
  BOOST_CHECK_EQUAL(fullColorTiff.size(), 2);
  BOOST_CHECK_EQUAL(fullColorTiff["JPEG"].toInt(), 1);
  BOOST_CHECK_EQUAL(fullColorTiff["Deflate"].toInt(), 1);
  const QJsonObject fullPaletteTiff = fullTiffCounts["palette"].toObject();
  BOOST_CHECK_EQUAL(fullPaletteTiff.size(), 1);
  BOOST_CHECK_EQUAL(fullPaletteTiff["LZW"].toInt(), 1);
  const QJsonObject fullBitonalTiff = fullTiffCounts["bitonal"].toObject();
  BOOST_CHECK_EQUAL(fullBitonalTiff.size(), 2);
  BOOST_CHECK_EQUAL(fullBitonalTiff["LZW"].toInt(), 1);
  BOOST_CHECK_EQUAL(fullBitonalTiff["CCITT G4"].toInt(), 1);

  // 2) Subset selection (pages 1, 3, 6): excludes pages 2, 4, 5 and missing page 6 from quality.
  out.clear();
  err.clear();
  opts.pages = QStringLiteral("1,3,6");
  BOOST_REQUIRE_EQUAL(CommandLineRun::exportStatus(opts, outStream, errStream), CommandLineRun::SUCCESS);
  BOOST_CHECK(err.isEmpty());

  const QJsonObject subJson = parseJson(out);
  const QJsonObject subSummary = subJson["summary"].toObject();
  BOOST_CHECK_EQUAL(subSummary["selectedPages"].toInt(), 3);
  BOOST_CHECK_EQUAL(subSummary["missing"].toInt(), 1);

  const QJsonObject subQuality = subJson["quality"].toObject();
  BOOST_CHECK_EQUAL(subQuality["pages"].toInt(), 2);
  BOOST_CHECK_EQUAL(subQuality["tiffLossyPages"].toInt(), 1);
  BOOST_CHECK_EQUAL(subQuality["twiceLossyPages"].toInt(), 1);
  BOOST_CHECK_EQUAL(subQuality["posterizedAsJpegPages"].toInt(), 0);

  const QJsonObject subPdfCounts = subQuality["pdfCounts"].toObject();
  BOOST_CHECK_EQUAL(subPdfCounts["color-grayscale"].toInt(), 1);
  BOOST_CHECK_EQUAL(subPdfCounts["palette"].toInt(), 0);
  BOOST_CHECK_EQUAL(subPdfCounts["bitonal"].toInt(), 1);

  const QJsonObject subTiffCounts = subQuality["tiffCounts"].toObject();
  const QJsonObject subColorTiff = subTiffCounts["color-grayscale"].toObject();
  BOOST_CHECK_EQUAL(subColorTiff.size(), 1);
  BOOST_CHECK_EQUAL(subColorTiff["JPEG"].toInt(), 1);
  const QJsonObject subPaletteTiff = subTiffCounts["palette"].toObject();
  BOOST_CHECK_EQUAL(subPaletteTiff.size(), 0);
  const QJsonObject subBitonalTiff = subTiffCounts["bitonal"].toObject();
  BOOST_CHECK_EQUAL(subBitonalTiff.size(), 1);
  BOOST_CHECK_EQUAL(subBitonalTiff["LZW"].toInt(), 1);

  // Verify strict read-only behavior: nothing changed or created.
  const DirSnapshot after = snapshotTree(dir.path());
  BOOST_CHECK(before.dirs == after.dirs);
  BOOST_CHECK(before.fileHashes == after.fileHashes);
  BOOST_CHECK(before.fileSizes == after.fileSizes);
  BOOST_CHECK(before.fileMtimesMs == after.fileMtimesMs);
  BOOST_CHECK(!QFileInfo::exists(dir.filePath("exports")));
  BOOST_CHECK(!QFileInfo::exists(cacheDir));
}

BOOST_AUTO_TEST_CASE(test_dangling_symlink_targets_reported_as_existing_outputs) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString inputDir = dir.filePath("input");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(makePageImage().save(QDir(inputDir).filePath("page1.png"), "PNG"));

  const QString projectFile = dir.filePath("book.ScanTailor");
  runProjectToOutput(inputDir, projectFile);

  const QString exportDir = dir.filePath("exports");
  BOOST_REQUIRE(QDir().mkpath(exportDir));

  const QString exportBase = QDir(exportDir).filePath("mybook");
  const ExportPaths paths = ExportPaths::fromBase(exportBase);
  const std::filesystem::path nonexistent(dir.filePath("missing_target").toStdWString());

  std::error_code ec;
  std::filesystem::create_symlink(nonexistent, std::filesystem::path(paths.pdf.toStdWString()), ec);
  if (ec) {
    BOOST_TEST_MESSAGE("Skipping dangling symlink test: platform refused symlink creation (" << ec.message() << ").");
    return;
  }
  std::filesystem::create_symlink(nonexistent, std::filesystem::path(paths.txt.toStdWString()), ec);
  BOOST_REQUIRE(!ec);
  std::filesystem::create_symlink(nonexistent, std::filesystem::path(paths.hocr.toStdWString()), ec);
  BOOST_REQUIRE(!ec);
  std::filesystem::create_directory_symlink(nonexistent, std::filesystem::path(paths.altoDir.toStdWString()), ec);
  BOOST_REQUIRE(!ec);

  for (const QString& target : {paths.pdf, paths.txt, paths.hocr, paths.altoDir}) {
    BOOST_TEST_CONTEXT("target: " << target.toStdString()) {
      const QFileInfo info(target);
      BOOST_REQUIRE(info.isSymLink());
      // std::filesystem::exists follows symlinks on POSIX and Windows, whereas
      // QFileInfo::exists() can return true for a dangling NTFS symlink on Windows.
      std::error_code targetEc;
      BOOST_REQUIRE(!std::filesystem::exists(std::filesystem::path(target.toStdWString()), targetEc));
      BOOST_REQUIRE(!targetEc);
    }
  }

  // Disable textLayer so OCR is not the blocker for pdf-only check.
  {
    QFile projFile(projectFile);
    BOOST_REQUIRE(projFile.open(QIODevice::ReadOnly));
    QDomDocument doc;
    BOOST_REQUIRE(doc.setContent(projFile.readAll()));
    projFile.close();
    QDomElement procEl = doc.documentElement().firstChildElement("processing-options");
    BOOST_REQUIRE(!procEl.isNull());
    QDomElement pdfEl = procEl.firstChildElement("pdf");
    if (pdfEl.isNull()) {
      pdfEl = doc.createElement("pdf");
      procEl.appendChild(pdfEl);
    }
    pdfEl.setAttribute("textLayer", "0");
    BOOST_REQUIRE(projFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
    projFile.write(doc.toByteArray(2));
    projFile.close();
  }

  CommandLineRun::ExportStatusOptions opts;
  opts.projectFile = projectFile;
  opts.exportDir = exportDir;
  opts.exportName = QStringLiteral("mybook");
  opts.formats = QStringLiteral("pdf,txt,hocr,alto");

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_REQUIRE_EQUAL(CommandLineRun::exportStatus(opts, outStream, errStream), CommandLineRun::SUCCESS);

  const QJsonObject json = parseJson(out);
  BOOST_CHECK_EQUAL(json["targets"].toObject().value("existing").toArray().size(), 4);
  const QJsonObject prereq = json["prerequisites"].toObject();
  BOOST_CHECK(prereq["blockers"].toArray().contains(QStringLiteral("existing-outputs")));
  BOOST_CHECK_EQUAL(prereq["readiness"].toString().toStdString(), "blocked");
}

BOOST_AUTO_TEST_SUITE_END()
