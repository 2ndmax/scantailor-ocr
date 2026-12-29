// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineTestHelpers.h"

namespace cli_test {

/**
 * A project of one scanned page, saved in \p dir as the app saves a new one, with its output
 * going to \p outDir there. With \p dpi 0, the page lacks its resolution. Its PDF gets the text
 * recognition with \p ocrLanguages, none without; by default, a project would recognize German
 * and English, which needn't be installed here. \p formats are the ones ticked in the project.
 * Returns the project file, or an empty string if it couldn't be created.
 */
QString createProject(const QTemporaryDir& dir,
                      const int dpi,
                      const QStringList& ocrLanguages,
                      const QString& outDirName,
                      const ProcessingOptions::Formats& formats) {
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath("page.png"), dpi)};
  if (files.front().imageInfo().empty()) {
    return QString();
  }
  const QString outDir = dir.filePath(outDirName);
  QDir().mkpath(outDir);
  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  ProcessingOptions& options = *session.stages->processingOptions();
  options.pdf.textLayer = !ocrLanguages.isEmpty();
  options.ocr.languages = ocrLanguages;
  options.formats = formats;
  const QString projectFile = dir.filePath("project.ScanTailor");
  return session.write(projectFile) ? projectFile : QString();
}

/**
 * Runs the tool on \p projectFile; what it writes goes to \p out and \p err. The export options
 * turn on the export as --last-step export does; \p lastStep is what to pass otherwise.
 */
CommandLineRun::ExitCode run(const QString& projectFile,
                             QString* out,
                             QString* err,
                             const std::optional<QString>& exportDir,
                             const std::optional<QString>& formats,
                             const std::optional<QString>& exportName,
                             const std::atomic<bool>& cancel,
                             CommandLineRun::Options::LastStep lastStep,
                             const std::optional<QString>& reportFile,
                             QString* progressJson) {
  QTextStream outStream(out);
  QTextStream errStream(err);
  QTextStream progressStream(progressJson);
  CommandLineRun::Options options;
  options.projectFile = projectFile;
  options.lastStep = (exportDir || formats || exportName) ? CommandLineRun::Options::EXPORT : lastStep;
  options.exportDir = exportDir;
  options.exportName = exportName;
  options.formats = formats;
  options.reportFile = reportFile;
  return CommandLineRun::run(options, outStream, errStream, cancel, progressJson ? &progressStream : nullptr);
}

/** Exports into the folder of \p file under its name, with --export-folder and --export-name. */
CommandLineRun::ExitCode runExport(const QString& projectFile,
                                   QString* out,
                                   QString* err,
                                   const QString& file,
                                   const std::optional<QString>& formats,
                                   const std::optional<QString>& reportFile) {
  const QFileInfo info(file);
  return run(projectFile, out, err, info.path(), formats, info.fileName(), std::atomic<bool>(false),
             CommandLineRun::Options::EXPORT, reportFile);
}

/**
 * Runs the tool on the folder \p inputFolder as the new project of it. The options are the folder
 * mode's: \p projectFile is --project-file; \p dpi, \p dpiFix and \p profile are --dpi,
 * --dpi-fix and --profile; \p colorModeDetect is --color-mode-detect.
 */
CommandLineRun::ExitCode runFolder(const QString& inputFolder,
                                   QString* out,
                                   QString* err,
                                   const std::optional<QString>& projectFile,
                                   const std::optional<Dpi>& dpi,
                                   const std::optional<Dpi>& dpiFix,
                                   const QString& profile,
                                   const bool colorModeDetect,
                                   const QString& orientationDetect,
                                   const std::optional<QString>& reportFile,
                                   QString* progressJson) {
  QTextStream outStream(out);
  QTextStream errStream(err);
  QTextStream progressStream(progressJson);
  CommandLineRun::Options options;
  options.inputFolder = inputFolder;
  options.projectFile = projectFile ? *projectFile : QString();
  options.dpi = dpi;
  options.dpiFix = dpiFix;
  options.profile = profile;
  options.colorModeDetect = colorModeDetect;
  options.orientationDetect = orientationDetect;
  options.reportFile = reportFile;
  return CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false),
                             progressJson ? &progressStream : nullptr);
}

QRegularExpressionMatch projectVersionMatch(const QString& xml) {
  static const QRegularExpression version("version=\"\\d+\"");
  return version.match(xml);
}

/** Reads the JSON \p file of --report-file; the caller checks its contents. */
QJsonObject readReport(const QString& file) {
  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson(Tests::readFile(file), &parseError);
  BOOST_CHECK(parseError.error == QJsonParseError::NoError);
  return doc.object();
}

/** Splits the JSON Lines of a --progress-json output into objects; fails on any bad or empty line. */
std::vector<QJsonObject> parseProgress(const QString& text) {
  std::vector<QJsonObject> result;
  QStringList lines = text.split(QLatin1Char('\n'));
  if (!lines.isEmpty() && lines.back().isEmpty()) {
    lines.pop_back();
  }
  for (const QString& line : std::as_const(lines)) {
    BOOST_REQUIRE(!line.isEmpty());
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8(), &parseError);
    BOOST_REQUIRE(parseError.error == QJsonParseError::NoError);
    BOOST_REQUIRE(doc.isObject());
    const QJsonObject object = doc.object();
    BOOST_REQUIRE(object.contains(QStringLiteral("schemaVersion")));
    BOOST_REQUIRE(object.contains(QStringLiteral("event")));
    result.push_back(object);
  }
  return result;
}

ProcessingOptions::Formats parsed(const QString& list) {
  ProcessingOptions::Formats formats;
  BOOST_REQUIRE(CommandLineRun::parseFormats(list, &formats));
  return formats;
}

ProcessingOptions::Formats formatsOf(const bool pdf, const bool txt, const bool hocr, const bool alto) {
  ProcessingOptions::Formats formats;
  formats.pdf = pdf;
  formats.txt = txt;
  formats.hocr = hocr;
  formats.alto = alto;
  return formats;
}

/** Writes a small three-page TIFF whose second directory points past the end of the file. */
bool writePartlyReadableTiff(const QString& path) {
  TIFF* tif = Tests::openTiffFile(path, "wl");
  if (tif == nullptr) {
    return false;
  }
  bool ok = true;
  for (int page = 0; (page < 3) && ok; ++page) {
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, static_cast<uint32_t>(64));
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(64));
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, static_cast<uint16_t>(8));
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(1));
    TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, static_cast<uint16_t>(SAMPLEFORMAT_UINT));
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, static_cast<uint16_t>(PHOTOMETRIC_MINISBLACK));
    TIFFSetField(tif, TIFFTAG_COMPRESSION, static_cast<uint16_t>(COMPRESSION_NONE));
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, static_cast<uint16_t>(PLANARCONFIG_CONTIG));
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, static_cast<uint32_t>(64));
    TIFFSetField(tif, TIFFTAG_XRESOLUTION, 300.0f);
    TIFFSetField(tif, TIFFTAG_YRESOLUTION, 300.0f);
    TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, static_cast<uint16_t>(RESUNIT_INCH));
    std::vector<uint8_t> row(64, 255);
    for (int y = 0; (y < 64) && ok; ++y) {
      ok = TIFFWriteScanline(tif, row.data(), static_cast<uint32_t>(y), 0) >= 0;
    }
    ok = ok && TIFFWriteDirectory(tif);
  }
  TIFFClose(tif);
  if (!ok) {
    return false;
  }

  QByteArray data = Tests::readFile(path);
  const auto readLe = [&data](const uint32_t offset, const int bytes) {
    uint32_t value = 0;
    for (int i = bytes - 1; i >= 0; --i) {
      value = (value << 8) | static_cast<uint8_t>(data[offset + i]);
    }
    return value;
  };
  const auto writeLe = [&data](const uint32_t offset, const int bytes, uint32_t value) {
    for (int i = 0; i < bytes; ++i, value >>= 8) {
      data[offset + i] = static_cast<char>(value & 0xff);
    }
  };
  const uint32_t firstIfd = readLe(4, 4);
  const uint32_t firstEntries = readLe(firstIfd, 2);
  const uint32_t secondIfd = readLe(firstIfd + 2 + 12 * firstEntries, 4);
  const uint32_t secondEntries = readLe(secondIfd, 2);
  // The four bytes after the entries of a directory hold the offset of the next one.
  writeLe(secondIfd + 2 + 12 * secondEntries, 4, static_cast<uint32_t>(data.size()) + 4096);
  return Tests::writeFile(path, data);
}

/** Writes one RGB page of a test TIFF, with the resolution the scans of these tests have. */
bool writeTiffPage(TIFF* tif, const QImage& source) {
  const QImage image = source.convertToFormat(QImage::Format_RGB888);
  if (image.isNull()) {
    return false;
  }
  bool ok = TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, static_cast<uint32_t>(image.width()))
            && TIFFSetField(tif, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(image.height()))
            && TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, static_cast<uint16_t>(8))
            && TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(3))
            && TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, static_cast<uint16_t>(PHOTOMETRIC_RGB))
            && TIFFSetField(tif, TIFFTAG_COMPRESSION, static_cast<uint16_t>(COMPRESSION_NONE))
            && TIFFSetField(tif, TIFFTAG_PLANARCONFIG, static_cast<uint16_t>(PLANARCONFIG_CONTIG))
            && TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, static_cast<uint32_t>(image.height()))
            && TIFFSetField(tif, TIFFTAG_XRESOLUTION, 300.0f) && TIFFSetField(tif, TIFFTAG_YRESOLUTION, 300.0f)
            && TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, static_cast<uint16_t>(RESUNIT_INCH));
  for (int y = 0; ok && (y < image.height()); ++y) {
    ok = TIFFWriteEncodedStrip(tif, static_cast<uint32_t>(y), const_cast<uchar*>(image.constScanLine(y)),
                               static_cast<tmsize_t>(image.bytesPerLine()))
         >= 0;
  }
  return ok && (TIFFWriteDirectory(tif) == 1);
}

/** A two-page TIFF: the first page is colored, the second one black and white. */
bool writeTwoPageTiff(const QString& path, const QImage& colorPage, const QImage& bwPage) {
  TIFF* tif = Tests::openTiffFile(path, "w");
  if (tif == nullptr) {
    return false;
  }
  const bool ok = writeTiffPage(tif, colorPage) && writeTiffPage(tif, bwPage);
  TIFFClose(tif);
  return ok;
}

/** Saves a page with a colored picture above black bars, as the color page of the end-to-end test. */
QString saveColorPageScan(const QString& path) {
  QImage page(QSize(1200, 1700), QImage::Format_RGB32);
  page.fill(Qt::white);
  {
    QPainter painter(&page);
    const QRect pictureRect(200, 250, 800, 500);
    for (int y = pictureRect.top(); y < pictureRect.bottom(); y += 25) {
      for (int x = pictureRect.left(); x < pictureRect.right(); x += 25) {
        const int v = 40 + ((x * 13 + y * 7) % 170);
        painter.fillRect(QRect(x, y, 25, 25), QColor(v, 220 - v, 60 + (v * 3) % 150));
      }
    }
    const QRect textArea(pictureRect.left(), pictureRect.bottom() + 100, pictureRect.width(), 600);
    for (int y = textArea.top(); y + 6 <= textArea.bottom(); y += 18) {
      int x = textArea.left();
      while (true) {
        const int width = 20 + ((x * 7 + y * 3) % 40);
        if (x + width > textArea.right()) {
          break;
        }
        painter.fillRect(QRect(x, y, width, 6), Qt::black);
        x += width + 12;
      }
    }
  }
  const Dpm dpm(Dpi(300, 300));
  page.setDotsPerMeterX(dpm.horizontal());
  page.setDotsPerMeterY(dpm.vertical());
  return page.save(path) ? path : QString();
}

}  // namespace cli_test
