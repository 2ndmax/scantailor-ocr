// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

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

namespace {
/**
 * A project of one scanned page, saved in \p dir as the app saves a new one, with its output
 * going to \p outDir there. With \p dpi 0, the page lacks its resolution. Its PDF gets the text
 * recognition with \p ocrLanguages, none without; by default, a project would recognize German
 * and English, which needn't be installed here. \p formats are the ones ticked in the project.
 * Returns the project file, or an empty string if it couldn't be created.
 */
QString createProject(const QTemporaryDir& dir,
                      const int dpi,
                      const QStringList& ocrLanguages = QStringList(),
                      const QString& outDirName = QStringLiteral("out"),
                      const ProcessingOptions::Formats& formats = ProcessingOptions::Formats()) {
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
                             const std::optional<QString>& exportDir = std::nullopt,
                             const std::optional<QString>& formats = std::nullopt,
                             const std::optional<QString>& exportName = std::nullopt,
                             const std::atomic<bool>& cancel = std::atomic<bool>(false),
                             CommandLineRun::Options::LastStep lastStep = CommandLineRun::Options::OUTPUT,
                             const std::optional<QString>& reportFile = std::nullopt,
                             QString* progressJson = nullptr) {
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
                                   const std::optional<QString>& formats = std::nullopt,
                                   const std::optional<QString>& reportFile = std::nullopt) {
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
                                   const std::optional<QString>& projectFile = std::nullopt,
                                   const std::optional<Dpi>& dpi = std::nullopt,
                                   const std::optional<Dpi>& dpiFix = std::nullopt,
                                   const QString& profile = QString(),
                                   const bool colorModeDetect = false,
                                   const QString& orientationDetect = QString(),
                                   const std::optional<QString>& reportFile = std::nullopt,
                                   QString* progressJson = nullptr) {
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
}  // namespace

BOOST_FIXTURE_TEST_SUITE(CommandLineRunTestSuite, ScopedDefaultProfile)

BOOST_AUTO_TEST_CASE(console_main_preserves_exit_codes_and_reports_unexpected_exceptions_once) {
  int reports = 0;
  bool hasDetail = false;
  const auto report = [&](const char* detail) noexcept {
    ++reports;
    hasDetail = detail != nullptr;
    return CommandLineRun::INTERNAL_ERROR;
  };
  BOOST_CHECK_EQUAL(runConsoleMain([] { return CommandLineRun::PROJECT_LOCKED; }, report), 6);
  BOOST_CHECK_EQUAL(reports, 0);
  BOOST_CHECK_EQUAL(runConsoleMain([]() -> int { throw std::runtime_error("test"); }, report), 7);
  BOOST_CHECK_EQUAL(reports, 1);
  BOOST_CHECK(hasDetail);
  BOOST_CHECK_EQUAL(runConsoleMain([]() -> int { throw 42; }, report), 7);
  BOOST_CHECK_EQUAL(reports, 2);
  BOOST_CHECK(!hasDetail);
}

BOOST_AUTO_TEST_CASE(test_processes_and_saves_the_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(!out.isEmpty());
  BOOST_CHECK_EQUAL(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).size(), 1);
  // The project knows the output now, so the app doesn't take it as outdated.
  const ProjectReader::FileResult saved = ProjectReader::readFile(projectFile);
  BOOST_REQUIRE(saved.reader);
  const ProjectSession loaded = ProjectSession::load(*saved.reader, ProjectProfile());
  const PageId page(ImageId(dir.filePath("page.png")), PageId::SINGLE_PAGE);
  BOOST_CHECK(loaded.stages->outputFilter()->settings()->getOutputParams(page) != nullptr);
}

BOOST_AUTO_TEST_CASE(test_unreadable_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(dir.filePath("missing.ScanTailor"), &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(!err.isEmpty());

  BOOST_REQUIRE(Tests::writeFile(dir.filePath("broken.ScanTailor"), "<project"));
  err.clear();
  BOOST_CHECK_EQUAL(run(dir.filePath("broken.ScanTailor"), &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(!err.isEmpty());
}

BOOST_AUTO_TEST_CASE(test_project_of_an_older_version_is_left_to_the_app) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  // Version 4 is that of ScanTailor Advanced; the root element carries the first version attribute.
  QString xml = QString::fromUtf8(Tests::readFile(projectFile));
  const QRegularExpressionMatch match = projectVersionMatch(xml);
  BOOST_REQUIRE(match.hasMatch());
  xml.replace(match.capturedStart(), match.capturedLength(), "version=\"4\"");
  BOOST_REQUIRE(Tests::writeFile(projectFile, xml.toUtf8()));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(!err.isEmpty());
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
}

// The project is opened without the images that can't be read. Saved by the tool, they would be gone
// from the file without a word, so the project is left to the app, which offers a backup copy.
BOOST_AUTO_TEST_CASE(test_project_with_a_damaged_image_is_left_to_the_app) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  // A second image whose file isn't in the project.
  QString xml = QString::fromUtf8(Tests::readFile(projectFile));
  BOOST_REQUIRE(xml.contains("</images>"));
  xml.replace("</images>", "<image id=\"99\" subPages=\"1\" fileId=\"99\" fileImage=\"0\"/></images>");
  const QByteArray damaged = xml.toUtf8();
  BOOST_REQUIRE(Tests::writeFile(projectFile, damaged));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains("1 image"));
  BOOST_CHECK(Tests::readFile(projectFile) == damaged);
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_images_without_dpi_are_named) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 0);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QDir::toNativeSeparators(dir.filePath("page.png"))));
}

// The app would offer relinking for these; the tool must neither fail page by page nor create the
// old output folder anew.
BOOST_AUTO_TEST_CASE(test_project_that_needs_relinking_is_left_to_the_app) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300, QStringList(), "elsewhere/out");
  BOOST_REQUIRE(!projectFile.isEmpty());
  // As if the project had been copied to a computer without the folder of the output folder.
  BOOST_REQUIRE(QDir(dir.filePath("elsewhere")).removeRecursively());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(!err.isEmpty());
  BOOST_CHECK(!QFileInfo::exists(dir.filePath("elsewhere")));

  // The output folder is there, but the image is missing.
  QTemporaryDir dir2;
  BOOST_REQUIRE(dir2.isValid());
  const QString projectFile2 = createProject(dir2, 300);
  BOOST_REQUIRE(!projectFile2.isEmpty());
  BOOST_REQUIRE(QFile::remove(dir2.filePath("page.png")));
  err.clear();
  BOOST_CHECK_EQUAL(run(projectFile2, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(!err.isEmpty());
}

BOOST_AUTO_TEST_CASE(test_formats_are_read_from_a_list) {
  BOOST_CHECK(parsed("pdf,txt,alto") == formatsOf(true, true, false, true));
  BOOST_CHECK(parsed("pdf+txt+alto") == formatsOf(true, true, false, true));
  BOOST_CHECK(parsed("hocr") == formatsOf(false, false, true, false));
  BOOST_CHECK(parsed("TXT, pdf") == formatsOf(true, true, false, false));

  ProcessingOptions::Formats formats;
  for (const char* list : {"", ",", "doc", "pdf,doc", "pdf,", "pdf txt"}) {
    BOOST_CHECK_MESSAGE(!CommandLineRun::parseFormats(QString::fromLatin1(list), &formats), list);
  }
}

BOOST_AUTO_TEST_CASE(test_wrong_export_options_are_refused_before_anything_else) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  const auto refused = [&](const std::optional<QString>& folder, const std::optional<QString>& formats,
                           const std::optional<QString>& name) {
    QString err;
    const bool usageError = run(projectFile, &out, &err, folder, formats, name) == CommandLineRun::USAGE_ERROR;
    return usageError && !err.isEmpty();
  };
  const QString folder = dir.path();
  BOOST_CHECK(refused(QString(), std::nullopt, std::nullopt));
  BOOST_CHECK(refused(std::nullopt, QStringLiteral("doc"), std::nullopt));
  BOOST_CHECK(refused(std::nullopt, std::nullopt, QStringLiteral("nul")));
  BOOST_CHECK(refused(folder, QString(), std::nullopt));
  BOOST_CHECK(refused(folder, QStringLiteral("doc"), std::nullopt));
  // No valid name.
  BOOST_CHECK(refused(folder, std::nullopt, QString()));
  BOOST_CHECK(refused(folder, std::nullopt, QStringLiteral("nul")));
  BOOST_CHECK(refused(folder, std::nullopt, QStringLiteral("book.")));
  BOOST_CHECK(refused(folder, std::nullopt, QStringLiteral("sub/book")));
  // A file is no folder. A missing one is created, see test_export_folder_is_created.
  BOOST_CHECK(refused(dir.filePath("page.png"), std::nullopt, std::nullopt));
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
  BOOST_CHECK(!QFile::exists(dir.filePath("project.pdf")));
}

BOOST_AUTO_TEST_CASE(test_every_export_option_turns_on_the_export_next_to_the_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString pdfFile = dir.filePath("project.pdf");

  QString out;
  QString err;
  // Without any, only the processing.
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::SUCCESS);
  BOOST_CHECK(!QFile::exists(pdfFile));

  // The switch alone: the formats of the project, next to the project file and named like it.
  CommandLineRun::Options options;
  options.projectFile = projectFile;
  options.lastStep = CommandLineRun::Options::EXPORT;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(QFile::exists(pdfFile));
  BOOST_REQUIRE(QFile::remove(pdfFile));

  // Each of the others turns it on as well, with the rest from the project.
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, QStringLiteral("pdf")), CommandLineRun::SUCCESS);
  BOOST_CHECK(QFile::exists(pdfFile));
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, QStringLiteral("band1")),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(QFile::exists(dir.filePath("band1.pdf")));
}

// --last-step margins: the run stops after the Margins step, without output and without an error.
BOOST_AUTO_TEST_CASE(test_last_step_margins_succeeds_without_output) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                        CommandLineRun::Options::MARGINS),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(err.isEmpty());
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
}

// --last-step export: the export runs with the formats the project has ticked.
BOOST_AUTO_TEST_CASE(test_last_step_export_exports_with_the_project_formats) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile
      = createProject(dir, 300, QStringList(), QStringLiteral("out"), formatsOf(true, false, false, false));
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                        CommandLineRun::Options::EXPORT),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(QFile::exists(dir.filePath("project.pdf")));
}

// The export options lead the run to the export; an explicit earlier last step is a usage error.
BOOST_AUTO_TEST_CASE(test_export_options_need_the_export_step) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  for (const CommandLineRun::Options::LastStep lastStep :
       {CommandLineRun::Options::FIX_ORIENTATION, CommandLineRun::Options::SPLIT_PAGES, CommandLineRun::Options::DESKEW,
        CommandLineRun::Options::SELECT_CONTENT, CommandLineRun::Options::MARGINS, CommandLineRun::Options::OUTPUT}) {
    CommandLineRun::Options options;
    options.projectFile = projectFile;
    options.lastStep = lastStep;
    options.exportDir = dir.filePath("out");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(!err.isEmpty());
  }
  BOOST_CHECK(!QFile::exists(dir.filePath("project.pdf")));
}

// With --export too, a moved project is left to the app, and not refused for a wrong command line.
BOOST_AUTO_TEST_CASE(test_moved_project_with_export_is_left_to_the_app) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  BOOST_REQUIRE(QFile::remove(dir.filePath("page.png")));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, QStringLiteral("pdf")),
                    CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK_MESSAGE(!err.contains(QStringLiteral("replace")), err.toStdString());

  err.clear();
  BOOST_CHECK_EQUAL(run(dir.filePath("missing/project.ScanTailor"), &out, &err, std::nullopt, QStringLiteral("pdf")),
                    CommandLineRun::PROJECT_UNUSABLE);
}

BOOST_AUTO_TEST_CASE(test_exported_files_are_named_like_the_project_unless_a_name_is_given) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  BOOST_REQUIRE(QDir(dir.path()).mkdir("target"));
  const QDir target(dir.filePath("target"));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, target.path()), CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(QFile::exists(target.filePath("project.pdf")));
  // Told before the processing, so a wrong name is noticed in time.
  const QString pdfFile = QDir::toNativeSeparators(target.filePath("project.pdf"));
  const qsizetype announced = out.indexOf(pdfFile);
  BOOST_REQUIRE(announced >= 0);
  BOOST_CHECK(announced < out.indexOf(QDir::toNativeSeparators(dir.filePath("out"))));

  // A separator at the end of the folder changes nothing.
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, target.path() + "/", std::nullopt, QStringLiteral("band1")),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(QFile::exists(target.filePath("band1.pdf")));
}

// The same rule as in the app: no spaces around the name, no extension of a format.
BOOST_AUTO_TEST_CASE(test_default_name_follows_the_rule_of_the_app) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString created = createProject(dir, 300);
  BOOST_REQUIRE(!created.isEmpty());
  BOOST_REQUIRE(QDir(dir.path()).mkdir("target"));
  const QDir target(dir.filePath("target"));

  QString out;
  QString err;
  const QString withExtension = dir.filePath("Book.pdf.ScanTailor");
  BOOST_REQUIRE(QFile::rename(created, withExtension));
  BOOST_CHECK_EQUAL(run(withExtension, &out, &err, target.path()), CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(target.entryList(QDir::Files) == QStringList{"Book.pdf"});

  const QString withSpace = dir.filePath("Volume .ScanTailor");
  BOOST_REQUIRE(QFile::rename(withExtension, withSpace));
  err.clear();
  BOOST_CHECK_EQUAL(run(withSpace, &out, &err, target.path()), CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(target.exists("Volume.pdf"));
  err.clear();

  BOOST_CHECK_EQUAL(run(withSpace, &out, &err, target.path(), std::nullopt, QStringLiteral(" Part 2.pdf ")),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(target.exists("Part 2.pdf"));
}

// A typing error in --export must not destroy a file of the project.
// Folders the tool writes to are created; only folders it reads from have to exist.
BOOST_AUTO_TEST_CASE(test_export_folder_is_created) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile
      = createProject(dir, 300, QStringList(), QStringLiteral("out"), formatsOf(true, false, false, false));
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString exportDir = dir.filePath("new/exports");
  BOOST_REQUIRE(!QFileInfo::exists(exportDir));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, exportDir, QStringLiteral("pdf")), CommandLineRun::SUCCESS);
  BOOST_CHECK(QFileInfo(exportDir).isDir());
  BOOST_CHECK(QFileInfo::exists(exportDir + QStringLiteral("/project.pdf")));
}

// A project file that can't be saved at the end is refused before the pages are processed.
BOOST_AUTO_TEST_CASE(test_read_only_project_file_is_refused_before_processing) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const ScopedReadOnlyFile readOnly(projectFile);
  BOOST_REQUIRE(readOnly.ok());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QDir::toNativeSeparators(projectFile)));
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
}

// The input folder is checked before the project file in it, so the message names the folder.
BOOST_AUTO_TEST_CASE(test_folder_mode_names_a_missing_input_folder) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("missing");

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(
      runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QStringLiteral("Default")),
      CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("The input folder doesn't exist")));
}

// An output folder that can't be created is refused before the pages are processed.
BOOST_AUTO_TEST_CASE(test_output_folder_under_a_file_is_refused_before_processing) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
  const QString blocker = dir.filePath("not-a-folder");
  BOOST_REQUIRE(Tests::writeFile(blocker, "file"));

  CommandLineRun::Options options;
  options.inputFolder = inputDir;
  options.profile = QStringLiteral("Default");
  options.outputFolder = blocker + QStringLiteral("/out");
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(!QFileInfo::exists(project_files::defaultProjectFile(inputDir)));
}

// An export folder that can't be created is refused before the pages are processed.
BOOST_AUTO_TEST_CASE(test_export_folder_under_a_file_is_refused_before_processing) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile
      = createProject(dir, 300, QStringList(), QStringLiteral("out"), formatsOf(true, false, false, false));
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString blocker = dir.filePath("not-a-folder");
  BOOST_REQUIRE(Tests::writeFile(blocker, "file"));
  const QString exportDir = blocker + QStringLiteral("/exports");

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, exportDir, QStringLiteral("pdf")), CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(err.contains(QDir::toNativeSeparators(exportDir)));
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
}

// A report that can't be written at the end is refused before the pages are processed.
BOOST_AUTO_TEST_CASE(test_report_file_that_cant_be_written_is_refused_before_processing) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  // A file where the folder of the report would be, and a read-only report file.
  const QString blocker = dir.filePath("not-a-folder");
  BOOST_REQUIRE(Tests::writeFile(blocker, "file"));
  const QString readOnlyReport = dir.filePath("report.json");
  BOOST_REQUIRE(Tests::writeFile(readOnlyReport, "{}"));
  const ScopedReadOnlyFile readOnly(readOnlyReport);
  BOOST_REQUIRE(readOnly.ok());

  for (const QString& reportFile : {blocker + QStringLiteral("/report.json"), readOnlyReport}) {
    QString out;
    QString err;
    BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                          CommandLineRun::Options::OUTPUT, reportFile),
                      CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(!err.isEmpty());
    BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
  }
}

// A refused project must not leave the output folder it asked for behind.
BOOST_AUTO_TEST_CASE(test_output_folder_is_not_created_for_a_refused_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(Tests::writeFile(inputDir + QStringLiteral("/broken.png"), "not a png"));
  const QString outputDir = dir.filePath("new/out");
  BOOST_REQUIRE(!QFileInfo::exists(outputDir));

  CommandLineRun::Options options;
  options.inputFolder = inputDir;
  options.outputFolder = outputDir;
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(!QFileInfo::exists(outputDir));
}

BOOST_AUTO_TEST_CASE(test_export_must_not_replace_the_project_or_an_image) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString created = createProject(dir, 300);
  BOOST_REQUIRE(!created.isEmpty());

  // A project file and an image with the names of exported files.
  const QString projectFile = dir.filePath("book.txt");
  BOOST_REQUIRE(QFile::rename(created, projectFile));
  BOOST_REQUIRE(QFile::rename(dir.filePath("page.png"), dir.filePath("page.pdf")));
  QString xml = QString::fromUtf8(Tests::readFile(projectFile));
  BOOST_REQUIRE(xml.contains("page.png"));
  xml.replace("page.png", "page.pdf");
  BOOST_REQUIRE(Tests::writeFile(projectFile, xml.toUtf8()));
  const QByteArray project = Tests::readFile(projectFile);
  const QByteArray image = Tests::readFile(dir.filePath("page.pdf"));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book"), QStringLiteral("txt")),
                    CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(err.contains(QDir::toNativeSeparators(projectFile)));
  BOOST_CHECK(Tests::readFile(projectFile) == project);

  err.clear();
  // Written differently, but the same file.
  const QString imageAgain = QDir::toNativeSeparators(dir.path() + "/./page");
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, imageAgain, QStringLiteral("pdf")), CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(!err.isEmpty());
  BOOST_CHECK(Tests::readFile(dir.filePath("page.pdf")) == image);
  // Refused before processing.
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_alto_folder_must_not_hold_a_file_of_the_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300, QStringList(), "book_alto");
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString inFolder = dir.filePath("book_alto/project.ScanTailor");
  BOOST_REQUIRE(QFile::copy(projectFile, inFolder));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runExport(inFolder, &out, &err, dir.filePath("book"), QStringLiteral("alto")),
                    CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(err.contains(QStringLiteral("book_alto")));
  BOOST_CHECK(QFile::exists(inFolder));
}

// The export folder is created only once the project is usable; a failed one leaves no empty folder.
BOOST_AUTO_TEST_CASE(test_export_folder_is_not_created_for_a_refused_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  BOOST_REQUIRE(QFile::remove(dir.filePath("page.png")));
  const QString exportDir = dir.filePath("new/exports");
  BOOST_REQUIRE(!QFileInfo::exists(exportDir));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, exportDir, QStringLiteral("pdf")), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(!QFileInfo::exists(exportDir));
}

BOOST_AUTO_TEST_CASE(test_project_without_a_format_needs_the_option) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300, QStringList(), "out", formatsOf(false, false, false, false));
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book")), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("--export-formats")));
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());

  err.clear();
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book"), QStringLiteral("pdf")),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(Tests::readFile(dir.filePath("book.pdf")).startsWith("%PDF-"));
}

BOOST_AUTO_TEST_CASE(test_without_the_option_the_formats_of_the_project_count) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  // No PDF, and a text format without a language: refused before processing, as text recognition needs one.
  const QString projectFile = createProject(dir, 300, QStringList(), "out", formatsOf(false, true, false, false));
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book")), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
  BOOST_CHECK(!err.isEmpty());
  BOOST_CHECK(!QFile::exists(dir.filePath("book.txt")));
  BOOST_CHECK(!QFile::exists(dir.filePath("book.pdf")));

  // The option overrides them.
  err.clear();
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book"), QStringLiteral("pdf")),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(QFile::exists(dir.filePath("book.pdf")));
  BOOST_CHECK(!QFile::exists(dir.filePath("book.txt")));
}

BOOST_AUTO_TEST_CASE(test_only_the_chosen_formats_are_created) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  // An extension as someone may type it belongs to no format of its own.
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book.pdf")), CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(out.contains(QDir::toNativeSeparators(dir.filePath("book.pdf"))));
  BOOST_CHECK(QFile::exists(dir.filePath("book.pdf")));
  BOOST_CHECK(!QFile::exists(dir.filePath("book.pdf.pdf")));
  BOOST_CHECK(!QFile::exists(dir.filePath("book.txt")));
  BOOST_CHECK(!QFile::exists(dir.filePath("book.hocr")));
  BOOST_CHECK(!QFile::exists(dir.filePath("book_alto")));
}

BOOST_AUTO_TEST_CASE(test_existing_file_is_replaced_only_after_success) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString pdfFile = dir.filePath("book.pdf");
  BOOST_REQUIRE(Tests::writeFile(pdfFile, "old"));

  QString out;
  QString err;
  // Refused before processing, as the project has no language for the text format. That an export
  // replaces the files only once it succeeded is tested with ExportJob, in TestExportFormats.
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book"), QStringLiteral("pdf,txt")),
                    CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(Tests::readFile(pdfFile) == "old");

  err.clear();
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book"), QStringLiteral("pdf")),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(Tests::readFile(pdfFile).startsWith("%PDF-"));
}

BOOST_AUTO_TEST_CASE(test_cancelled) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  const std::atomic<bool> cancel(true);
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, cancel),
                    CommandLineRun::CANCELLED);
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_creates_the_pdf) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  const QString pdfFile = dir.filePath("book.pdf");
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book")), CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(Tests::readFile(pdfFile).startsWith("%PDF-"));
}

BOOST_AUTO_TEST_CASE(test_no_pdf_if_a_page_failed) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  // The image is broken, so the page can't be loaded. A missing image would refuse the project.
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("page.png"), "not an image"));

  QString out;
  QString err;
  const QString pdfFile = dir.filePath("book.pdf");
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book")), CommandLineRun::PAGES_FAILED);
  BOOST_CHECK(err.contains(QDir::toNativeSeparators(dir.filePath("page.png"))));
  BOOST_CHECK(!QFile::exists(pdfFile));
}

BOOST_AUTO_TEST_CASE(test_no_pdf_if_ocr_languages_are_missing) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  // A language that isn't installed anywhere.
  const QString projectFile = createProject(dir, 300, QStringList{"zzy"});
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  const QString pdfFile = dir.filePath("book.pdf");
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book")), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains("zzy"));
  BOOST_CHECK(!QFile::exists(pdfFile));
  // Refused before processing: the languages are known from the project.
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());

  // The same for a text format without a PDF.
  err.clear();
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book"), QStringLiteral("txt")),
                    CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains("zzy"));
  BOOST_CHECK(!QFile::exists(dir.filePath("book.txt")));
}

// ---- The folder mode ----

// The files are taken in SmartFilenameOrdering ("9.png" before "010.png", where the plain text
// order takes "010.png" first), the subfolder out/ of the default output folder is not read, and
// other files are only counted.
BOOST_AUTO_TEST_CASE(test_folder_mode_files_in_smart_order) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir + QStringLiteral("/out")));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/010.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/9.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/out/sneaky.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(Tests::writeFile(inputDir + QStringLiteral("/other.txt"), "text"));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::SUCCESS);
  BOOST_CHECK(out.contains(QStringLiteral("1 other file passed over.")));
  BOOST_CHECK(!out.contains(QStringLiteral("other.txt")));
  const ProjectReader::FileResult read = ProjectReader::readFile(project_files::defaultProjectFile(inputDir));
  BOOST_REQUIRE(read.reader);
  const PageSequence pages = read.reader->pages()->toPageSequence(IMAGE_VIEW);
  BOOST_CHECK_EQUAL(pages.numPages(), 2);
  if (pages.numPages() == 2) {
    BOOST_CHECK(pages.pageAt(0).imageId().filePath().endsWith(QStringLiteral("9.png")));
    BOOST_CHECK(pages.pageAt(1).imageId().filePath().endsWith(QStringLiteral("010.png")));
  }
}

BOOST_AUTO_TEST_CASE(test_folder_mode_reports_multiple_passed_over_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(Tests::writeFile(inputDir + QStringLiteral("/first.txt"), "text"));
  BOOST_REQUIRE(Tests::writeFile(inputDir + QStringLiteral("/second.txt"), "text"));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::SUCCESS);
  BOOST_CHECK(out.contains(QStringLiteral("2 other files passed over.")));
}

// No line at all when every file of the folder became a page.
BOOST_AUTO_TEST_CASE(test_folder_mode_reports_no_passed_over_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::SUCCESS);
  BOOST_CHECK(!out.contains(QStringLiteral("passed over")));
}

BOOST_AUTO_TEST_CASE(test_folder_mode_refuses_an_empty_folder) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("no images")));
}

BOOST_AUTO_TEST_CASE(test_folder_mode_refuses_unreadable_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(Tests::writeFile(inputDir + QStringLiteral("/broken.png"), "not a png"));
  BOOST_REQUIRE(Tests::writeFile(inputDir + QStringLiteral("/broken2.png"), "also not a png"));
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("broken.png")));
  BOOST_CHECK(err.contains(QStringLiteral("broken2.png")));
}

// A file with a damaged page after readable ones is no more acceptable than an unreadable one.
BOOST_AUTO_TEST_CASE(test_folder_mode_refuses_partly_readable_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(writePartlyReadableTiff(inputDir + QStringLiteral("/partly.tif")));
  BOOST_REQUIRE(writePartlyReadableTiff(inputDir + QStringLiteral("/partly2.tif")));
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK_EQUAL(err.count(QStringLiteral("only partly readable")), 2);
  BOOST_CHECK(err.contains(QStringLiteral("Page 3 of this file is damaged.")));
}

BOOST_AUTO_TEST_CASE(test_folder_mode_refuses_an_existing_project_file) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::SUCCESS);
  err.clear();
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QDir::toNativeSeparators(project_files::defaultProjectFile(inputDir))));
}

// Without an option a doubtful resolution is accepted, with a warning that lists the file.
BOOST_AUTO_TEST_CASE(test_folder_mode_yellow_dpi_warns) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 0).imageInfo().empty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::SUCCESS);
  BOOST_CHECK(err.contains(QStringLiteral("page.png")));
  const ProjectReader::FileResult read = ProjectReader::readFile(project_files::defaultProjectFile(inputDir));
  BOOST_REQUIRE(read.reader);
  BOOST_CHECK(read.reader->pages()->toPageSequence(IMAGE_VIEW).pageAt(0).metadata().isDpiOK());
}

// --dpi sets the DPI of all images; the red pages are refused without it, and a --dpi value that
// is red for an image is refused as well.
BOOST_AUTO_TEST_CASE(test_folder_mode_dpi_option) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 1).imageInfo().empty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("page.png")));
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, dir.filePath("p1.ScanTailor"), Dpi(300, 300)),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(out.contains(QStringLiteral("DPI: 300 dpi")));
  const ProjectReader::FileResult read = ProjectReader::readFile(dir.filePath("p1.ScanTailor"));
  BOOST_REQUIRE(read.reader);
  BOOST_CHECK(read.reader->pages()->toPageSequence(IMAGE_VIEW).pageAt(0).metadata().dpi() == Dpi(300, 300));

  // A value that is red for an image is refused.
  QTemporaryDir dir2;
  BOOST_REQUIRE(dir2.isValid());
  const QString inputDir2 = dir2.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir2));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir2 + QStringLiteral("/page.png"), 1).imageInfo().empty());
  err.clear();
  BOOST_CHECK_EQUAL(runFolder(inputDir2, &out, &err, dir2.filePath("p2.ScanTailor"), Dpi(0, 0)),
                    CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("red")));
}

// The doubtful pages are accepted without an option, with a warning; --dpi-fix sets the DPI of
// the pages that need fixing.
BOOST_AUTO_TEST_CASE(test_folder_mode_dpi_fix_option) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 72).imageInfo().empty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::SUCCESS);
  BOOST_CHECK(err.contains(QStringLiteral("doubtful")));
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, dir.filePath("p1.ScanTailor"), std::nullopt, Dpi(300, 300)),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(out.contains(QStringLiteral("Fixed the DPI of 1 file to 300 dpi:")));
  const ProjectReader::FileResult read = ProjectReader::readFile(dir.filePath("p1.ScanTailor"));
  BOOST_REQUIRE(read.reader);
  BOOST_CHECK(read.reader->pages()->toPageSequence(IMAGE_VIEW).pageAt(0).metadata().dpi() == Dpi(300, 300));

  // A value that is red for the page is refused.
  QTemporaryDir dir2;
  BOOST_REQUIRE(dir2.isValid());
  const QString inputDir2 = dir2.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir2));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir2 + QStringLiteral("/page.png"), 0).imageInfo().empty());
  err.clear();
  BOOST_CHECK_EQUAL(runFolder(inputDir2, &out, &err, std::nullopt, std::nullopt, Dpi(0, 0)),
                    CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("red")));
}

// The built-in profiles are used by name, "Source" is the old name of "Minimal"; a profile that
// isn't there is refused with its name.
BOOST_AUTO_TEST_CASE(test_folder_mode_profile_by_name) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());

  const QPair<QString, QString> cases[] = {
      {QStringLiteral("Default"), QStringLiteral("Default")},
      {QStringLiteral("Minimal"), QStringLiteral("Minimal")},
      {QStringLiteral("Source"), QStringLiteral("Minimal")},
  };
  for (const QPair<QString, QString>& c : cases) {
    QString out;
    QString err;
    BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, dir.filePath("p_" + c.first + ".ScanTailor"), std::nullopt,
                                std::nullopt, c.first),
                      CommandLineRun::SUCCESS);
    BOOST_CHECK(out.contains(QStringLiteral("Profile: ") + c.second));
  }

  // A name that can't exist in the profile folder of this machine, whatever is stored there.
  const QString missingName = QStringLiteral("NoSuchProfile_") + QFileInfo(dir.path()).baseName();
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(
      runFolder(inputDir, &out, &err, dir.filePath("p_nope.ScanTailor"), std::nullopt, std::nullopt, missingName),
      CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(missingName));
}

// A profile the tool reads from a .stp file; one that can't be read is refused.
BOOST_AUTO_TEST_CASE(test_folder_mode_profile_by_file) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());

  const QString profilesDir = dir.filePath("profiles");
  BOOST_REQUIRE(QDir().mkpath(profilesDir));
  BOOST_REQUIRE(DefaultParamsProfileManager(profilesDir).writeProfile(ProjectProfile(), QStringLiteral("TestProfile")));
  const QString profileFile = profilesDir + QStringLiteral("/TestProfile.stp");
  BOOST_REQUIRE(QFile::exists(profileFile));

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(
      runFolder(inputDir, &out, &err, dir.filePath("p.ScanTailor"), std::nullopt, std::nullopt, profileFile),
      CommandLineRun::SUCCESS);
  BOOST_CHECK(out.contains(QStringLiteral("Profile: ") + profileFile));

  err.clear();
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, dir.filePath("p2.ScanTailor"), std::nullopt, std::nullopt,
                              dir.filePath("NoSuchProfile.stp")),
                    CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("NoSuchProfile")));
}

// Named profiles may not contain path separators or escape the profile folder.
BOOST_AUTO_TEST_CASE(test_folder_mode_rejects_profile_path_traversal) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());

  const QString profilesDir = dir.filePath("profiles");
  BOOST_REQUIRE(QDir().mkpath(profilesDir));
  // Valid .stp profile placed outside profilesDir (in dir.path()).
  BOOST_REQUIRE(DefaultParamsProfileManager(dir.path()).writeProfile(ProjectProfile(), QStringLiteral("secret")));
  BOOST_REQUIRE(QFile::exists(dir.filePath("secret.stp")));

  const QString traversalCases[] = {
      QStringLiteral("../secret"),
      dir.filePath("secret"),
      QStringLiteral("..\\secret"),
  };
  int caseIndex = 0;
  for (const QString& badProfile : traversalCases) {
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    CommandLineRun::Options options;
    options.inputFolder = inputDir;
    options.projectFile = dir.filePath(QStringLiteral("p_%1.ScanTailor").arg(caseIndex++));
    options.profileFolder = profilesDir;
    options.profile = badProfile;
    BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK(!QFile::exists(options.projectFile));
  }
}

BOOST_AUTO_TEST_CASE(test_folder_mode_refuses_an_unreadable_settings_profile) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());

  // The stored name differs from the one DefaultParamsProvider was started with, as startProfile()
  // reports an unreadable profile. The suite fixture puts the old setting back.
  const QString missingName = QStringLiteral("MissingSettingsProfile_") + QFileInfo(dir.path()).baseName();
  ApplicationSettings::getInstance().set(ApplicationSettings::CurrentProfile, missingName);

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("profile")));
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

BOOST_AUTO_TEST_CASE(test_folder_mode_color_mode_detect) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  const QString pageFile = saveColorPageScan(inputDir + QStringLiteral("/page.png"));
  BOOST_REQUIRE(!pageFile.isEmpty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(
      runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QString(), true, QString()),
      CommandLineRun::SUCCESS);
  BOOST_CHECK(out.contains(QStringLiteral("Color mode detected for 1 page(s)")));
  const ProjectReader::FileResult read = ProjectReader::readFile(project_files::defaultProjectFile(inputDir));
  BOOST_REQUIRE(read.reader);
  const ProjectSession session = ProjectSession::load(*read.reader, ProjectProfile());
  const PageId pageId(ImageId(pageFile), PageId::SINGLE_PAGE);
  BOOST_CHECK(session.stages->outputFilter()->settings()->getParams(pageId).colorParams().colorMode() == output::MIXED);
}

// Detection before the Output pass: the output files must be made with the mode it found, so an
// export directly after them still sees them as current. A profile without OCR keeps the test
// independent of the languages installed on the machine.
BOOST_AUTO_TEST_CASE(test_folder_mode_color_detect_is_used_by_the_output) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!saveColorPageScan(inputDir + QStringLiteral("/page.png")).isEmpty());

  ProjectProfile params;
  params.processingOptions.pdf.textLayer = false;
  params.processingOptions.ocr.languages.clear();
  const QString profilesDir = dir.filePath("profiles");
  BOOST_REQUIRE(QDir().mkpath(profilesDir));
  BOOST_REQUIRE(DefaultParamsProfileManager(profilesDir).writeProfile(params, QStringLiteral("NoOcr")));
  const QString projectFile = dir.filePath("p.ScanTailor");

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  CommandLineRun::Options options;
  options.inputFolder = inputDir;
  options.projectFile = projectFile;
  options.profile = profilesDir + QStringLiteral("/NoOcr.stp");
  options.colorModeDetect = true;
  options.lastStep = CommandLineRun::Options::EXPORT;
  options.formats = QStringLiteral("pdf");
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(err.isEmpty());
  BOOST_CHECK(QFileInfo::exists(dir.filePath("p.pdf")));
}

// --threads: the run gets its budget and restores the previous one when done; a too small value
// is a usage error and leaves the budget alone.
BOOST_AUTO_TEST_CASE(test_threads_option) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  const Tests::ScopedMaxThreads restoreThreads(ThreadBudget::maxThreads());
  const int saved = ThreadBudget::maxThreads();
  CommandLineRun::Options options;
  options.projectFile = projectFile;
  options.threads = 0;
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(!err.isEmpty());
  BOOST_CHECK_EQUAL(ThreadBudget::maxThreads(), saved);

  options.threads = (saved == 1) ? 2 : 1;
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK_EQUAL(ThreadBudget::maxThreads(), saved);
}

BOOST_AUTO_TEST_CASE(test_threads_does_not_change_the_budget_on_a_usage_error) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  const Tests::ScopedMaxThreads restoreThreads(ThreadBudget::maxThreads());
  const int saved = ThreadBudget::maxThreads();
  CommandLineRun::Options options;
  options.projectFile = projectFile;
  options.threads = 2;
  // Export options without --last-step export are a usage error.
  options.exportDir = dir.path();
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::USAGE_ERROR);
  BOOST_CHECK_EQUAL(ThreadBudget::maxThreads(), saved);
}

// The report of a run: valid JSON with the fields of the schema of --report-file.
BOOST_AUTO_TEST_CASE(test_report_file_is_valid_json_with_the_schema) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString reportFile = dir.filePath("report.json");

  CommandLineRun::Options options;
  options.projectFile = projectFile;
  options.lastStep = CommandLineRun::Options::MARGINS;
  options.reportFile = reportFile;
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::SUCCESS);
  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson(Tests::readFile(reportFile), &parseError);
  BOOST_CHECK(parseError.error == QJsonParseError::NoError);
  const QJsonObject root = doc.object();
  BOOST_CHECK_EQUAL(root["schemaVersion"].toInt(), 1);
  const QJsonObject run = root["run"].toObject();
  BOOST_CHECK(run.contains("mode") && run.contains("projectFile") && run.contains("profile") && run.contains("lastStep")
              && run.contains("exitCode") && run.contains("canceled"));
  BOOST_CHECK(run["mode"].toString() == QStringLiteral("project"));
  BOOST_CHECK(run["profile"].toString().isEmpty());
  BOOST_CHECK(run["lastStep"].toString() == QStringLiteral("margins"));
  BOOST_CHECK_EQUAL(run["exitCode"].toInt(), CommandLineRun::SUCCESS);
  BOOST_REQUIRE_EQUAL(root["pages"].toArray().size(), 1);
  const QJsonObject page = root["pages"].toArray()[0].toObject();
  BOOST_CHECK(page.contains("file") && page.contains("dpi") && page.contains("dpiSource") && page.contains("colorMode")
              && page.contains("colorModeDetected") && page.contains("outputFile") && page.contains("status"));
  BOOST_CHECK(page["status"].toString() == QStringLiteral("ok"));
}

// The two pages of one TIFF have different numbers and, after detection, different modes. Without
// the number in the key of a page, the report gives both pages the first one's mode.
BOOST_AUTO_TEST_CASE(test_report_distinguishes_pages_of_a_multi_page_file) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  const QString colorPath = dir.filePath("color.png");
  const QString bwPath = dir.filePath("bw.png");
  BOOST_REQUIRE(!saveColorPageScan(colorPath).isEmpty());
  BOOST_REQUIRE(!Tests::saveTextPageScan(bwPath, 300).imageInfo().empty());
  const QImage colorPage(colorPath);
  const QImage bwPage(bwPath);
  BOOST_REQUIRE(!colorPage.isNull());
  BOOST_REQUIRE(!bwPage.isNull());
  BOOST_REQUIRE(writeTwoPageTiff(inputDir + QStringLiteral("/book.tif"), colorPage, bwPage));

  const QString reportFile = dir.filePath("report.json");
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  CommandLineRun::Options options;
  options.inputFolder = inputDir;
  options.colorModeDetect = true;
  options.reportFile = reportFile;
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());

  const QJsonArray pages = readReport(reportFile).value("pages").toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 2);
  const QJsonObject first = pages[0].toObject();
  const QJsonObject second = pages[1].toObject();
  BOOST_CHECK_EQUAL(first["page"].toInt(), 1);
  BOOST_CHECK_EQUAL(second["page"].toInt(), 2);
  BOOST_CHECK(first["colorModeDetected"].toBool());
  BOOST_CHECK(second["colorModeDetected"].toBool());
  BOOST_CHECK(first["colorMode"].toString() != QStringLiteral("black-and-white"));
  BOOST_CHECK(second["colorMode"].toString() == QStringLiteral("black-and-white"));
}

// Only the files of the chosen formats go into the report, and only if the export succeeded.
BOOST_AUTO_TEST_CASE(test_report_lists_only_the_exported_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString reportFile = dir.filePath("report.json");

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book"), QStringLiteral("pdf"), reportFile),
                    CommandLineRun::SUCCESS);
  const QJsonArray exports = readReport(reportFile).value("exports").toArray();
  BOOST_REQUIRE_EQUAL(exports.size(), 1);
  BOOST_CHECK(exports[0].toString() == QDir::toNativeSeparators(dir.filePath("book.pdf")));
}

BOOST_AUTO_TEST_CASE(test_report_has_no_exports_after_a_failed_export) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString reportFile = dir.filePath("report.json");

  QString out;
  QString err;
  // The PDF can't be written where a folder of its name is, so the export fails after processing.
  BOOST_REQUIRE(QDir().mkpath(dir.filePath("book.pdf")));
  BOOST_CHECK_EQUAL(runExport(projectFile, &out, &err, dir.filePath("book"), QStringLiteral("pdf"), reportFile),
                    CommandLineRun::EXPORT_FAILED);
  BOOST_CHECK(readReport(reportFile).value("exports").toArray().isEmpty());
}

// Without detection, the report still tells the mode the page has in the project.
BOOST_AUTO_TEST_CASE(test_report_has_the_color_mode_of_the_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
  BOOST_REQUIRE(read.reader);
  ProjectSession session = ProjectSession::load(*read.reader, ProjectProfile());
  const PageId page(ImageId(dir.filePath("page.png")), PageId::SINGLE_PAGE);
  output::ColorParams colorParams = session.stages->outputFilter()->settings()->getParams(page).colorParams();
  colorParams.setColorMode(output::MIXED);
  session.stages->outputFilter()->settings()->setColorParams(page, colorParams);
  BOOST_REQUIRE(session.write(projectFile));

  const QString reportFile = dir.filePath("report.json");
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                        CommandLineRun::Options::MARGINS, reportFile),
                    CommandLineRun::SUCCESS);
  const QJsonArray pages = readReport(reportFile).value("pages").toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 1);
  BOOST_CHECK(pages[0].toObject().value("colorMode").toString() == QStringLiteral("mixed"));
  BOOST_CHECK(!pages[0].toObject().value("colorModeDetected").toBool());
}

// All paths of the report are written the same way, natively, like the project file and the exports:
// a script that compares them, or matches a page of the report with a path it knows, needs that.
BOOST_AUTO_TEST_CASE(test_report_writes_all_paths_natively) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(Tests::writeFile(inputDir + QStringLiteral("/notes.txt"), "not a scan"));
  const QString reportFile = dir.filePath("report.json");

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QStringLiteral("Default"),
                              false, QString(), reportFile),
                    CommandLineRun::SUCCESS);
  const QJsonObject report = readReport(reportFile);
  BOOST_REQUIRE_EQUAL(report["pages"].toArray().size(), 1);
  const QJsonObject page = report["pages"].toArray()[0].toObject();
  BOOST_CHECK(page["file"].toString() == QDir::toNativeSeparators(inputDir + QStringLiteral("/page.png")));
  BOOST_CHECK(page["outputFile"].toString() == QDir::toNativeSeparators(inputDir + QStringLiteral("/out/page.tif")));
  const QJsonArray passedOver = report["passedOver"].toArray();
  BOOST_REQUIRE_EQUAL(passedOver.size(), 1);
  BOOST_CHECK(passedOver[0].toString() == QDir::toNativeSeparators(inputDir + QStringLiteral("/notes.txt")));
}

// --profile Source is the old name of Minimal; the report names the profile that was used.
BOOST_AUTO_TEST_CASE(test_report_has_the_profile_that_was_used) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
  const QString reportFile = dir.filePath("report.json");

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QStringLiteral("Source"),
                              false, QString(), reportFile),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(out.contains(QStringLiteral("Profile: Minimal")));
  BOOST_CHECK(readReport(reportFile).value("run").toObject().value("profile").toString() == QStringLiteral("Minimal"));
}

BOOST_AUTO_TEST_CASE(test_report_of_a_cancelled_run) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString reportFile = dir.filePath("report.json");

  QString out;
  QString err;
  const std::atomic<bool> cancel(true);
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, cancel,
                        CommandLineRun::Options::OUTPUT, reportFile),
                    CommandLineRun::CANCELLED);
  const QJsonObject run = readReport(reportFile).value("run").toObject();
  BOOST_CHECK_EQUAL(run["exitCode"].toInt(), CommandLineRun::CANCELLED);
  BOOST_CHECK(run["canceled"].toBool());
}

namespace {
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
}  // namespace

BOOST_AUTO_TEST_CASE(test_report_cancelled_during_export) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  ProcessingOptions::Formats formats;
  formats.pdf = true;
  // Several pages so that export emits progress at least twice before completing.
  std::vector<ImageFileInfo> files;
  for (int i = 0; i < 8; ++i) {
    files.push_back(Tests::saveTextPageScan(dir.filePath(QStringLiteral("page%1.png").arg(i)), 300));
    BOOST_REQUIRE(!files.back().imageInfo().empty());
  }
  const QString outDir = dir.filePath(QStringLiteral("out"));
  QDir().mkpath(outDir);
  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  ProcessingOptions& options = *session.stages->processingOptions();
  options.pdf.textLayer = false;
  options.formats = formats;
  const QString projectFile = dir.filePath(QStringLiteral("project.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString reportFile = dir.filePath("report.json");

  std::atomic<bool> cancel(false);
  CancelOnProgressDevice device(cancel, {"\"event\":\"export\""});
  BOOST_REQUIRE(device.open(QIODevice::WriteOnly));

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  QTextStream progressStream(&device);
  CommandLineRun::Options runOptions;
  runOptions.projectFile = projectFile;
  runOptions.lastStep = CommandLineRun::Options::EXPORT;
  runOptions.reportFile = reportFile;
  const CommandLineRun::ExitCode code = CommandLineRun::run(runOptions, outStream, errStream, cancel, &progressStream);

  BOOST_CHECK_EQUAL(code, CommandLineRun::CANCELLED);
  BOOST_CHECK(device.triggered());
  BOOST_CHECK_EQUAL(QDir(outDir).entryList({QStringLiteral("*.tif")}, QDir::Files).size(), 8);
  BOOST_CHECK(QDir(outDir).entryList({QStringLiteral("*.pdf")}, QDir::Files).isEmpty());
  const QJsonObject report = readReport(reportFile);
  const QJsonObject run = report["run"].toObject();
  BOOST_CHECK_EQUAL(run["exitCode"].toInt(), CommandLineRun::CANCELLED);
  BOOST_CHECK(run["canceled"].toBool());
}

// The project made in folder mode has the same pages, order and start values as the one the app
// makes from the same folder. The filters are left out: the CLI writes its project after processing.
BOOST_AUTO_TEST_CASE(test_folder_mode_creates_the_project_the_app_would_create) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  for (const QString& name : {QStringLiteral("9.png"), QStringLiteral("2.png"), QStringLiteral("010.png")}) {
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QLatin1Char('/') + name, 300).imageInfo().empty());
  }

  // What the app does after the Project Files dialog: load the files in SmartFilenameOrdering,
  // take the profile of the program and create and save the project.
  QFileInfoList fileInfos = QDir(inputDir).entryInfoList(QStringList(QStringLiteral("*.png")), QDir::Files);
  std::sort(fileInfos.begin(), fileInfos.end(), SmartFilenameOrdering());
  std::vector<ImageFileInfo> files;
  for (const QFileInfo& info : std::as_const(fileInfos)) {
    QStringList loadErrors;
    QStringList partialReads;
    const std::optional<ImageFileInfo> loaded = ImageFileInfo::load(info, &loadErrors, &partialReads);
    BOOST_REQUIRE(loaded);
    BOOST_REQUIRE(partialReads.isEmpty());
    files.push_back(*loaded);
  }
  BOOST_REQUIRE_EQUAL(files.size(), 3);
  const ProjectProfile startValues = DefaultParamsProvider::getInstance().getProfile();
  const QString outDir = QDir(inputDir).absoluteFilePath(QStringLiteral("out"));
  const ProjectSession appSession = ProjectSession::fromFiles(files, outDir, inputDir, startValues);
  const QString appProject = dir.filePath("app.ScanTailor");
  BOOST_REQUIRE(appSession.write(appProject));

  const QString cliProject = dir.filePath("cli.ScanTailor");
  QString out;
  QString err;
  const Tests::ScopedMaxThreads scopedThreads(1);
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, cliProject), CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(out.contains(QStringLiteral("Profile: Default")));

  const ProjectReader::FileResult appRead = ProjectReader::readFile(appProject);
  const ProjectReader::FileResult cliRead = ProjectReader::readFile(cliProject);
  BOOST_REQUIRE(appRead.reader);
  BOOST_REQUIRE(cliRead.reader);
  const PageSequence appPages = appRead.reader->pages()->toPageSequence(IMAGE_VIEW);
  const PageSequence cliPages = cliRead.reader->pages()->toPageSequence(IMAGE_VIEW);
  BOOST_REQUIRE_EQUAL(appPages.numPages(), 3);
  BOOST_REQUIRE_EQUAL(cliPages.numPages(), 3);
  const QStringList expectedNames{QStringLiteral("2.png"), QStringLiteral("9.png"), QStringLiteral("010.png")};
  for (int i = 0; i < expectedNames.size(); ++i) {
    const PageInfo& appPage = appPages.pageAt(i);
    const PageInfo& cliPage = cliPages.pageAt(i);
    BOOST_CHECK(QFileInfo(appPage.imageId().filePath()).fileName() == expectedNames.at(i));
    BOOST_CHECK(QFileInfo(cliPage.imageId().filePath()).fileName() == expectedNames.at(i));
    BOOST_CHECK(appPage.metadata().size() == cliPage.metadata().size());
    BOOST_CHECK(appPage.metadata().dpi() == cliPage.metadata().dpi());
  }
  BOOST_CHECK(appRead.reader->pages()->layoutDirection() == cliRead.reader->pages()->layoutDirection());
  BOOST_CHECK(appRead.reader->outputDirectory() == cliRead.reader->outputDirectory());

  const std::unique_ptr<DefaultParams> appDefaults = appRead.reader->readDefaultParams();
  const std::unique_ptr<DefaultParams> cliDefaults = cliRead.reader->readDefaultParams();
  BOOST_REQUIRE(appDefaults);
  BOOST_REQUIRE(cliDefaults);
  auto defaultParamsXml = [](const DefaultParams& params) {
    QDomDocument doc;
    doc.appendChild(params.toXml(doc, QStringLiteral("default-params")));
    return doc.toString();
  };
  BOOST_CHECK(defaultParamsXml(*appDefaults) == defaultParamsXml(*cliDefaults));
  BOOST_CHECK(defaultParamsXml(*cliDefaults) == defaultParamsXml(startValues.defaults));

  auto processingOptionsXml = [](const ProcessingOptions& options) {
    QDomDocument doc;
    doc.appendChild(options.toXml(doc, QStringLiteral("processing-options")));
    return doc.toString();
  };
  BOOST_CHECK(processingOptionsXml(appRead.reader->readProcessingOptions(ProcessingOptions()))
              == processingOptionsXml(cliRead.reader->readProcessingOptions(ProcessingOptions())));
}

// ---- --progress-json ----

// Every line is valid JSON with schemaVersion 1 and an event; nothing else is in the stream.
BOOST_AUTO_TEST_CASE(test_progress_json_format) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                        CommandLineRun::Options::OUTPUT, std::nullopt, &progress),
                    CommandLineRun::SUCCESS);
  const std::vector<QJsonObject> lines = parseProgress(progress);
  BOOST_CHECK(!lines.empty());
  for (const QJsonObject& line : lines) {
    BOOST_CHECK_EQUAL(line["schemaVersion"].toInt(), 1);
    BOOST_CHECK(line.contains(QStringLiteral("event")));
  }
  BOOST_CHECK(!out.isEmpty());
}

// pass-start comes first in each pass, done runs from 1 to total, and the step names of a full run.
BOOST_AUTO_TEST_CASE(test_progress_json_sequence_and_counters) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                        CommandLineRun::Options::OUTPUT, std::nullopt, &progress),
                    CommandLineRun::SUCCESS);
  const std::vector<QJsonObject> lines = parseProgress(progress);

  std::vector<QString> passSteps;
  std::map<QString, int> passTotal;
  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("pass-start")) {
      passSteps.push_back(line["step"].toString());
      passTotal[line["step"].toString()] = line["total"].toInt();
    }
  }
  const std::vector<QString> expectedSteps{QStringLiteral("split-pages"), QStringLiteral("margins"),
                                           QStringLiteral("output")};
  BOOST_CHECK_EQUAL(passSteps.size(), expectedSteps.size());
  for (std::size_t i = 0; i < expectedSteps.size(); ++i) {
    BOOST_CHECK(passSteps[i] == expectedSteps[i]);
  }

  for (const QString& step : expectedSteps) {
    int count = 0;
    std::vector<int> dones;
    for (const QJsonObject& line : lines) {
      if (line["event"].toString() == QStringLiteral("page") && line["step"].toString() == step) {
        ++count;
        dones.push_back(line["done"].toInt());
        BOOST_CHECK_EQUAL(line["total"].toInt(), passTotal[step]);
      }
    }
    BOOST_CHECK_EQUAL(count, passTotal[step]);
    std::vector<int> expected;
    for (int i = 1; i <= passTotal[step]; ++i) {
      expected.push_back(i);
    }
    BOOST_CHECK_EQUAL(dones.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
      BOOST_CHECK_EQUAL(dones[i], expected[i]);
    }
  }
}

// A split image yields page lines with subPage left and right.
BOOST_AUTO_TEST_CASE(test_progress_json_split_image) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath(QStringLiteral("book.png")), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile startValues;
  startValues.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  const QString projectFile = dir.filePath(QStringLiteral("project.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                        CommandLineRun::Options::OUTPUT, std::nullopt, &progress),
                    CommandLineRun::SUCCESS);
  const std::vector<QJsonObject> lines = parseProgress(progress);

  bool hasLeft = false;
  bool hasRight = false;
  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("page") && line.contains(QStringLiteral("subPage"))) {
      if (line["subPage"].toString() == QStringLiteral("left")) {
        hasLeft = true;
      }
      if (line["subPage"].toString() == QStringLiteral("right")) {
        hasRight = true;
      }
    }
  }
  BOOST_CHECK(hasLeft);
  BOOST_CHECK(hasRight);
}

// A broken image: failed with LOAD_FAILED in the first pass, skipped later, run-end exitCode 3.
BOOST_AUTO_TEST_CASE(test_progress_json_broken_image) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  BOOST_REQUIRE(Tests::writeFile(dir.filePath(QStringLiteral("page.png")), "not an image"));

  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                        CommandLineRun::Options::OUTPUT, std::nullopt, &progress),
                    CommandLineRun::PAGES_FAILED);
  const std::vector<QJsonObject> lines = parseProgress(progress);

  bool failedSeen = false;
  bool skippedSeen = false;
  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("page")) {
      if (line["step"].toString() == QStringLiteral("split-pages")) {
        BOOST_CHECK(line["status"].toString() == QStringLiteral("failed"));
        BOOST_CHECK(line["errorKind"].toString() == QStringLiteral("LOAD_FAILED"));
        BOOST_CHECK(line.contains(QStringLiteral("reasons")));
        failedSeen = true;
      } else {
        BOOST_CHECK(line["status"].toString() == QStringLiteral("skipped"));
        skippedSeen = true;
      }
    }
  }
  BOOST_CHECK(failedSeen);
  BOOST_CHECK(skippedSeen);

  const QJsonObject last = lines.back();
  BOOST_CHECK(last["event"].toString() == QStringLiteral("run-end"));
  BOOST_CHECK_EQUAL(last["exitCode"].toInt(), CommandLineRun::PAGES_FAILED);
}

// outputFile appears only at step output, as a native path equal to the report's.
BOOST_AUTO_TEST_CASE(test_progress_json_output_file) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString reportFile = dir.filePath(QStringLiteral("report.json"));

  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                        CommandLineRun::Options::OUTPUT, reportFile, &progress),
                    CommandLineRun::SUCCESS);
  const std::vector<QJsonObject> lines = parseProgress(progress);
  const QJsonObject report = readReport(reportFile);
  const QJsonArray reportPages = report["pages"].toArray();
  BOOST_REQUIRE_EQUAL(reportPages.size(), 1);
  const QString reportOutputFile = reportPages[0].toObject().value("outputFile").toString();

  bool outputSeen = false;
  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("page")) {
      if (line["step"].toString() == QStringLiteral("output")) {
        BOOST_CHECK(line.contains(QStringLiteral("outputFile")));
        BOOST_CHECK(line["outputFile"].toString() == reportOutputFile);
        outputSeen = true;
      } else {
        BOOST_CHECK(!line.contains(QStringLiteral("outputFile")));
      }
    }
  }
  BOOST_CHECK(outputSeen);
}

// Color mode detection gets its own pass between margins and output.
BOOST_AUTO_TEST_CASE(test_progress_json_color_mode_detect) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath(QStringLiteral("in"));
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!saveColorPageScan(inputDir + QStringLiteral("/page.png")).isEmpty());
  const QString reportFile = dir.filePath(QStringLiteral("report.json"));

  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QString(), true,
                              QString(), reportFile, &progress),
                    CommandLineRun::SUCCESS);
  const std::vector<QJsonObject> lines = parseProgress(progress);

  std::vector<QString> passSteps;
  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("pass-start")) {
      passSteps.push_back(line["step"].toString());
    }
  }
  // color-mode-detect must come between margins and output
  auto it = std::find(passSteps.begin(), passSteps.end(), QStringLiteral("color-mode-detect"));
  BOOST_REQUIRE(it != passSteps.end());
  BOOST_CHECK(std::find(passSteps.begin(), it, QStringLiteral("margins")) != it);
  BOOST_CHECK(std::find(it, passSteps.end(), QStringLiteral("output")) != passSteps.end());

  const QJsonObject report = readReport(reportFile);
  const QJsonArray reportPages = report["pages"].toArray();
  BOOST_REQUIRE_EQUAL(reportPages.size(), 1);
  const QString reportColorMode = reportPages[0].toObject().value("colorMode").toString();

  bool colorModeSeen = false;
  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("page")
        && line["step"].toString() == QStringLiteral("color-mode-detect")) {
      BOOST_CHECK(line.contains(QStringLiteral("colorMode")));
      if (line["status"].toString() == QStringLiteral("ok")) {
        BOOST_CHECK(line["colorMode"].toString() == reportColorMode);
      }
      colorModeSeen = true;
    }
  }
  BOOST_CHECK(colorModeSeen);
}

// An export run yields export lines with rising done, and run-end matches the report.
BOOST_AUTO_TEST_CASE(test_progress_json_export) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString reportFile = dir.filePath(QStringLiteral("report.json"));

  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, dir.filePath(QStringLiteral("export")), QStringLiteral("pdf"),
                        std::nullopt, std::atomic<bool>(false), CommandLineRun::Options::EXPORT, reportFile, &progress),
                    CommandLineRun::SUCCESS);
  const std::vector<QJsonObject> lines = parseProgress(progress);

  std::vector<int> exportDones;
  int exportTotal = 0;
  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("export")) {
      exportDones.push_back(line["done"].toInt());
      exportTotal = line["total"].toInt();
    }
  }
  BOOST_CHECK(!exportDones.empty());
  std::vector<int> expected;
  for (int i = 1; i <= exportTotal; ++i) {
    expected.push_back(i);
  }
  BOOST_CHECK_EQUAL(exportDones.size(), expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    BOOST_CHECK_EQUAL(exportDones[i], expected[i]);
  }

  const QJsonObject last = lines.back();
  BOOST_CHECK(last["event"].toString() == QStringLiteral("run-end"));
  BOOST_CHECK_EQUAL(last["exitCode"].toInt(), CommandLineRun::SUCCESS);

  const QJsonObject report = readReport(reportFile);
  BOOST_CHECK(last["exports"].toArray() == report["exports"].toArray());
}

// passedOver in run-end matches the report in folder mode.
BOOST_AUTO_TEST_CASE(test_progress_json_passed_over) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath(QStringLiteral("in"));
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(Tests::writeFile(inputDir + QStringLiteral("/notes.txt"), "text"));
  const QString reportFile = dir.filePath(QStringLiteral("report.json"));

  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QStringLiteral("Default"),
                              false, QString(), reportFile, &progress),
                    CommandLineRun::SUCCESS);
  const std::vector<QJsonObject> lines = parseProgress(progress);

  const QJsonObject last = lines.back();
  BOOST_CHECK(last["event"].toString() == QStringLiteral("run-end"));
  const QJsonObject report = readReport(reportFile);
  BOOST_CHECK(last["passedOver"].toArray() == report["passedOver"].toArray());
  BOOST_REQUIRE_EQUAL(last["passedOver"].toArray().size(), 1);
  BOOST_CHECK(last["passedOver"].toArray()[0].toString()
              == QDir::toNativeSeparators(inputDir + QStringLiteral("/notes.txt")));
}

// A cancelled run ends with exitCode 5 and no page lines of later passes.
BOOST_AUTO_TEST_CASE(test_progress_json_cancelled) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  QString progress;
  const std::atomic<bool> cancel(true);
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, cancel,
                        CommandLineRun::Options::OUTPUT, std::nullopt, &progress),
                    CommandLineRun::CANCELLED);
  const std::vector<QJsonObject> lines = parseProgress(progress);

  const QJsonObject last = lines.back();
  BOOST_CHECK(last["event"].toString() == QStringLiteral("run-end"));
  BOOST_CHECK_EQUAL(last["exitCode"].toInt(), CommandLineRun::CANCELLED);

  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("page")) {
      BOOST_CHECK(line["step"].toString() != QStringLiteral("margins"));
      BOOST_CHECK(line["step"].toString() != QStringLiteral("output"));
    }
  }
}

// Exit 1 and 2 produce no JSON output.
BOOST_AUTO_TEST_CASE(test_progress_json_none_on_exit_1_and_2) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  // Exit 1: --dpi with a project file.
  {
    QString progress;
    CommandLineRun::Options options;
    options.projectFile = projectFile;
    options.dpi = Dpi(300, 300);
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    QTextStream progressStream(&progress);
    BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false), &progressStream),
                      CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(progress.isEmpty());
  }

  // Exit 2: an unusable project file.
  {
    QString progress;
    BOOST_REQUIRE(Tests::writeFile(dir.filePath(QStringLiteral("broken.ScanTailor")), "<project"));
    CommandLineRun::Options options;
    options.projectFile = dir.filePath(QStringLiteral("broken.ScanTailor"));
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    QTextStream progressStream(&progress);
    BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false), &progressStream),
                      CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK(progress.isEmpty());
  }
}

// The same run with and without the JSON output gives the same out text.
BOOST_AUTO_TEST_CASE(test_progress_json_out_unchanged) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  QString outNull;
  QString errNull;
  const QString projectFile1 = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile1.isEmpty());
  BOOST_CHECK_EQUAL(run(projectFile1, &outNull, &errNull), CommandLineRun::SUCCESS);

  QDir(dir.filePath(QStringLiteral("out"))).removeRecursively();
  const QString projectFile2 = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile2.isEmpty());

  QString outJson;
  QString errJson;
  QString progress;
  BOOST_CHECK_EQUAL(run(projectFile2, &outJson, &errJson, std::nullopt, std::nullopt, std::nullopt,
                        std::atomic<bool>(false), CommandLineRun::Options::OUTPUT, std::nullopt, &progress),
                    CommandLineRun::SUCCESS);
  BOOST_CHECK(outNull == outJson);
}

// --profile-list: built-ins first, then readable file profiles sorted by name.
BOOST_AUTO_TEST_CASE(test_profile_list_orders_and_sources_profiles) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString profileDir = dir.filePath("profiles");
  BOOST_REQUIRE(QDir().mkpath(profileDir));
  DefaultParamsProfileManager manager(profileDir);
  ProjectProfile params;
  BOOST_REQUIRE(manager.writeProfile(params, QStringLiteral("Alpha")));
  BOOST_REQUIRE(manager.writeProfile(params, QStringLiteral("Zeta")));
  BOOST_REQUIRE(manager.writeProfile(params, QStringLiteral("Default")));            // shadowed
  Tests::writeFile(profileDir + QStringLiteral("/Bad.stp"), QByteArray("not xml"));  // unreadable

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::profileList(outStream, errStream, profileDir), CommandLineRun::SUCCESS);
  BOOST_CHECK(err.isEmpty());

  const QJsonDocument doc = QJsonDocument::fromJson(out.toUtf8());
  BOOST_REQUIRE(doc.isObject());
  const QJsonObject root = doc.object();
  BOOST_CHECK_EQUAL(root["schemaVersion"].toInt(), 1);
  BOOST_CHECK(root.contains("profile"));

  const QJsonArray profiles = root["profiles"].toArray();
  BOOST_REQUIRE_EQUAL(profiles.size(), 4);
  BOOST_CHECK(profiles[0].toObject().value("name").toString() == QStringLiteral("Default"));
  BOOST_CHECK(profiles[0].toObject().value("source").toString() == QStringLiteral("built-in"));
  BOOST_CHECK(profiles[1].toObject().value("name").toString() == QStringLiteral("Minimal"));
  BOOST_CHECK(profiles[1].toObject().value("source").toString() == QStringLiteral("built-in"));
  BOOST_CHECK(profiles[2].toObject().value("name").toString() == QStringLiteral("Alpha"));
  BOOST_CHECK(profiles[2].toObject().value("source").toString() == QStringLiteral("file"));
  BOOST_CHECK(profiles[3].toObject().value("name").toString() == QStringLiteral("Zeta"));
  BOOST_CHECK(profiles[3].toObject().value("source").toString() == QStringLiteral("file"));
}

// --project-info: the fields of one page.
BOOST_AUTO_TEST_CASE(test_project_info_reports_pages) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::SUCCESS);
  BOOST_CHECK(err.isEmpty());

  const QJsonDocument doc = QJsonDocument::fromJson(out.toUtf8());
  BOOST_REQUIRE(doc.isObject());
  const QJsonObject root = doc.object();
  BOOST_CHECK_EQUAL(root["schemaVersion"].toInt(), 1);
  BOOST_CHECK(root["mode"].toString() == QStringLiteral("project"));
  BOOST_CHECK(root["projectFile"].toString() == QDir::toNativeSeparators(projectFile));
  BOOST_CHECK(root.contains("outputFolder"));
  const QJsonArray pages = root["pages"].toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 1);
  const QJsonObject page = pages[0].toObject();
  BOOST_CHECK(page.contains("file"));
  BOOST_CHECK(page.contains("dpi"));
  BOOST_CHECK(page["dpiSource"].toString() == QStringLiteral("file"));
  BOOST_CHECK(page.contains("colorMode"));
  BOOST_CHECK(page.contains("outputFile"));
  BOOST_CHECK(!page.contains("status"));
  BOOST_CHECK(!page.contains("colorModeDetected"));
}

// --project-info: nothing is created.
BOOST_AUTO_TEST_CASE(test_project_info_creates_nothing) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  const QByteArray beforeProject = Tests::readFile(projectFile);
  const auto before = Tests::snapshotDirectory(dir.path());

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::SUCCESS);

  const QByteArray afterProject = Tests::readFile(projectFile);
  const auto after = Tests::snapshotDirectory(dir.path());
  BOOST_CHECK(beforeProject == afterProject);

  std::set<QString> beforePaths;
  std::set<QString> afterPaths;
  for (const auto& entry : before) {
    beforePaths.insert(entry.first);
  }
  for (const auto& entry : after) {
    afterPaths.insert(entry.first);
  }
  BOOST_CHECK(beforePaths == afterPaths);
}

// --project-info: deleted output folder stays deleted.
BOOST_AUTO_TEST_CASE(test_project_info_deleted_output_folder_stays_absent) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir(outDir).removeRecursively());

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::SUCCESS);

  BOOST_CHECK(!QDir(outDir).exists());

  const QJsonObject infoRoot = QJsonDocument::fromJson(out.toUtf8()).object();

  BOOST_CHECK(infoRoot["outputFolder"].toString() == QDir::toNativeSeparators(outDir));
}

// --profile-list: the profile a run without --profile takes matches its entry.
BOOST_AUTO_TEST_CASE(test_profile_list_profile_matches_run) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
  const QString profileDir = dir.filePath("profiles");
  BOOST_REQUIRE(QDir().mkpath(profileDir));

  const QString reportFile = dir.filePath("report.json");
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QString(), false,
                              QString(), reportFile),
                    CommandLineRun::SUCCESS);

  const QJsonObject report = readReport(reportFile);
  const QString runProfile = report["run"].toObject().value("profile").toString();
  BOOST_CHECK(runProfile == QStringLiteral("Default"));

  QString listOut;
  QString listErr;
  QTextStream listOutStream(&listOut);
  QTextStream listErrStream(&listErr);
  BOOST_CHECK_EQUAL(CommandLineRun::profileList(listOutStream, listErrStream, profileDir), CommandLineRun::SUCCESS);
  const QJsonObject root = QJsonDocument::fromJson(listOut.toUtf8()).object();
  BOOST_CHECK(root["profile"].toString() == runProfile);
}

// --profile-list: an unreadable program profile omits "profile" but keeps "profiles".
BOOST_AUTO_TEST_CASE(test_profile_list_unreadable_program_profile) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString missingName = QStringLiteral("MissingSettingsProfile_") + QFileInfo(dir.path()).baseName();
  ApplicationSettings::getInstance().set(ApplicationSettings::CurrentProfile, missingName);

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::profileList(outStream, errStream, dir.path()), CommandLineRun::SUCCESS);
  BOOST_CHECK(err.isEmpty());

  const QJsonObject root = QJsonDocument::fromJson(out.toUtf8()).object();
  BOOST_CHECK(!root.contains("profile"));
  BOOST_CHECK(root.contains("profiles"));
  BOOST_CHECK(!root["profiles"].toArray().isEmpty());
}

// --profile-list and --profile agree on an unreadable file in the profile folder: the list leaves
// it out, and a run with its name refuses it, while the readable file next to it works in both.
BOOST_AUTO_TEST_CASE(test_profile_list_unreadable_file_profile_rejected) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString profileFolder = dir.filePath("profiles");
  BOOST_REQUIRE(QDir().mkpath(profileFolder));
  BOOST_REQUIRE(Tests::writeFile(profileFolder + QStringLiteral("/Bad.stp"), "not a profile"));
  BOOST_REQUIRE(DefaultParamsProfileManager(profileFolder).writeProfile(ProjectProfile(), QStringLiteral("Good")));

  QString listOut;
  QString listErr;
  QTextStream listOutStream(&listOut);
  QTextStream listErrStream(&listErr);
  BOOST_CHECK_EQUAL(CommandLineRun::profileList(listOutStream, listErrStream, profileFolder), CommandLineRun::SUCCESS);
  QStringList names;
  const QJsonArray profiles = QJsonDocument::fromJson(listOut.toUtf8()).object().value("profiles").toArray();
  for (const auto& profile : profiles) {
    names.append(profile.toObject().value("name").toString());
  }
  BOOST_CHECK(names.contains(QStringLiteral("Good")));
  BOOST_CHECK(!names.contains(QStringLiteral("Bad")));

  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
  const auto runWithProfile = [&](const QString& profile, QString* err) {
    CommandLineRun::Options options;
    options.inputFolder = inputDir;
    options.profile = profile;
    options.profileFolder = profileFolder;
    options.lastStep = CommandLineRun::Options::FIX_ORIENTATION;
    QString out;
    QTextStream outStream(&out);
    QTextStream errStream(err);
    return CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false));
  };
  QString badErr;
  BOOST_CHECK_EQUAL(runWithProfile(QStringLiteral("Bad"), &badErr), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(badErr.contains(QStringLiteral("Bad")));
  QString goodErr;
  BOOST_CHECK_EQUAL(runWithProfile(QStringLiteral("Good"), &goodErr), CommandLineRun::SUCCESS);
}

// --project-info: a split image yields left and right pages.
BOOST_AUTO_TEST_CASE(test_project_info_reports_split_pages) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath(QStringLiteral("page.png")), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile startValues;
  startValues.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  const QString projectFile = dir.filePath(QStringLiteral("project.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  QString runOut;
  QString runErr;
  BOOST_CHECK_EQUAL(run(projectFile, &runOut, &runErr, std::nullopt, std::nullopt, std::nullopt,
                        std::atomic<bool>(false), CommandLineRun::Options::SPLIT_PAGES),
                    CommandLineRun::SUCCESS);

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::SUCCESS);
  const QJsonObject root = QJsonDocument::fromJson(out.toUtf8()).object();
  const QJsonArray pages = root["pages"].toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 2);
  BOOST_CHECK(pages[0].toObject().value("subPage").toString() == QStringLiteral("left"));
  BOOST_CHECK(pages[1].toObject().value("subPage").toString() == QStringLiteral("right"));
  BOOST_CHECK(pages[0].toObject().value("outputFile").toString() != pages[1].toObject().value("outputFile").toString());
}

// --project-info: its pages agree with the report of a run.
BOOST_AUTO_TEST_CASE(test_project_info_matches_report) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath(QStringLiteral("page.png")), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile startValues;
  startValues.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  const QString projectFile = dir.filePath(QStringLiteral("project.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  const QString reportFile = dir.filePath("report.json");
  QString runOut;
  QString runErr;
  BOOST_CHECK_EQUAL(run(projectFile, &runOut, &runErr, std::nullopt, std::nullopt, std::nullopt,
                        std::atomic<bool>(false), CommandLineRun::Options::OUTPUT, reportFile),
                    CommandLineRun::SUCCESS);

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::SUCCESS);

  const QJsonObject report = readReport(reportFile);
  const QJsonArray reportPages = report["pages"].toArray();
  const QJsonArray infoPages = QJsonDocument::fromJson(out.toUtf8()).object().value("pages").toArray();
  BOOST_REQUIRE_EQUAL(infoPages.size(), reportPages.size());
  for (int i = 0; i < infoPages.size(); ++i) {
    const QJsonObject infoPage = infoPages[i].toObject();
    const QJsonObject reportPage = reportPages[i].toObject();
    BOOST_CHECK(infoPage["file"].toString() == reportPage["file"].toString());
    BOOST_CHECK(infoPage.contains("subPage") == reportPage.contains("subPage"));
    if (infoPage.contains("subPage")) {
      BOOST_CHECK(infoPage["subPage"].toString() == reportPage["subPage"].toString());
    }
    BOOST_CHECK(infoPage["dpi"].toObject() == reportPage["dpi"].toObject());
    BOOST_CHECK(infoPage["colorMode"].toString() == reportPage["colorMode"].toString());
    BOOST_CHECK(infoPage["outputFile"].toString() == reportPage["outputFile"].toString());
  }
}

// --project-info: Exit 2, empty out, message on err for unusable projects.
BOOST_AUTO_TEST_CASE(test_project_info_unusable_exit2) {
  // Not a project file.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString file = dir.filePath("not-a-project.txt");
    BOOST_REQUIRE(Tests::writeFile(file, "not a project"));
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(file, outStream, errStream), CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK(out.isEmpty());
    BOOST_CHECK(!err.isEmpty());
  }
  // Older version.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString projectFile = createProject(dir, 300);
    BOOST_REQUIRE(!projectFile.isEmpty());
    QString xml = QString::fromUtf8(Tests::readFile(projectFile));
    const QRegularExpressionMatch match = projectVersionMatch(xml);
    BOOST_REQUIRE(match.hasMatch());
    xml.replace(match.capturedStart(), match.capturedLength(), "version=\"4\"");
    BOOST_REQUIRE(Tests::writeFile(projectFile, xml.toUtf8()));
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK(out.isEmpty());
    BOOST_CHECK(!err.isEmpty());
  }
  // Deleted image.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString projectFile = createProject(dir, 300);
    BOOST_REQUIRE(!projectFile.isEmpty());
    BOOST_REQUIRE(QFile::remove(dir.filePath("page.png")));
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK(out.isEmpty());
    BOOST_CHECK(!err.isEmpty());
  }
}

// --project-info: a moved project gives Exit 2 with the relink message.
BOOST_AUTO_TEST_CASE(test_project_info_moved_project_relinks) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300, QStringList(), "elsewhere/out");
  BOOST_REQUIRE(!projectFile.isEmpty());
  BOOST_REQUIRE(QDir(dir.filePath("elsewhere")).removeRecursively());

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QStringLiteral("relink")));
}

// A run recreates a deleted output folder of a project that is still in place, and outputs into it.
BOOST_AUTO_TEST_CASE(test_run_recreates_deleted_output_folder_at_place) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir(outDir).removeRecursively());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::SUCCESS);
  BOOST_CHECK(QDir(outDir).exists());
  BOOST_CHECK(QFile::exists(outDir + QStringLiteral("/page.tif")));
}
// Orientation detection in folder mode: certain pages get detected, an empty page stays undecided.
BOOST_AUTO_TEST_CASE(test_folder_mode_orientation_detect_pages) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPage(inputDir + QStringLiteral("/rot90.png"), 90, 300).imageInfo().empty());
  // empty page
  QImage empty(800, 1000, QImage::Format_RGB32);
  empty.fill(Qt::white);
  const Dpm dpm(Dpi(300, 300));
  empty.setDotsPerMeterX(dpm.horizontal());
  empty.setDotsPerMeterY(dpm.vertical());
  BOOST_REQUIRE(empty.save(inputDir + QStringLiteral("/empty.png")));
  const QString reportFile = dir.filePath("report.json");
  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QString(), false,
                              QStringLiteral("pages"), reportFile, &progress),
                    CommandLineRun::SUCCESS);
  const QJsonArray pages = readReport(reportFile).value("pages").toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 2);
  for (const QJsonValue& v : pages) {
    const QJsonObject p = v.toObject();
    const QString file = QFileInfo(p["file"].toString()).fileName();
    if (file == QStringLiteral("rot90.png")) {
      BOOST_CHECK_EQUAL(p["rotation"].toInt(), 270);
      BOOST_CHECK(p["rotationDetection"].toString() == QStringLiteral("detected"));
    } else {
      BOOST_CHECK_EQUAL(p["rotation"].toInt(), 0);
      BOOST_CHECK(p["rotationDetection"].toString() == QStringLiteral("undecided"));
    }
  }

  // The rotation is also stored in the project.
  const QString projectFile = project_files::defaultProjectFile(inputDir);
  const ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
  BOOST_REQUIRE(read.reader);
  ProjectSession session = ProjectSession::load(*read.reader, ProjectProfile());
  const PageId page(ImageId(inputDir + QStringLiteral("/rot90.png")), PageId::SINGLE_PAGE);
  BOOST_CHECK_EQUAL(session.stages->fixOrientationFilter()->settings()->getRotationFor(page.imageId()).toDegrees(),
                    270);
}

// Book rule: the empty page inherits the neighbors' orientation.
BOOST_AUTO_TEST_CASE(test_folder_mode_orientation_detect_book) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  for (int i = 0; i < 5; ++i) {
    BOOST_REQUIRE(!Tests::saveTextPage(inputDir + QStringLiteral("/p%1.png").arg(i), 90, 300).imageInfo().empty());
  }
  QImage empty(2100, 800, QImage::Format_RGB32);
  empty.fill(Qt::white);
  const Dpm dpm(Dpi(300, 300));
  empty.setDotsPerMeterX(dpm.horizontal());
  empty.setDotsPerMeterY(dpm.vertical());
  BOOST_REQUIRE(empty.save(inputDir + QStringLiteral("/empty.png")));
  const QString reportFile = dir.filePath("report.json");
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QString(), false,
                              QStringLiteral("book"), reportFile),
                    CommandLineRun::SUCCESS);
  const QJsonArray pages = readReport(reportFile).value("pages").toArray();
  for (const QJsonValue& v : pages) {
    const QJsonObject p = v.toObject();
    const QString file = QFileInfo(p["file"].toString()).fileName();
    if (file == QStringLiteral("empty.png")) {
      BOOST_CHECK(p["rotationDetection"].toString() == QStringLiteral("book-rule"));
      BOOST_CHECK_EQUAL(p["rotation"].toInt(), 270);
    } else {
      BOOST_CHECK(p["rotationDetection"].toString() == QStringLiteral("detected"));
    }
  }
}

// Without the option: rotation is present, rotationDetection is not.
BOOST_AUTO_TEST_CASE(test_report_has_rotation_without_detection) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString reportFile = dir.filePath("report.json");
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                        CommandLineRun::Options::MARGINS, reportFile),
                    CommandLineRun::SUCCESS);
  const QJsonArray pages = readReport(reportFile).value("pages").toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 1);
  const QJsonObject page = pages[0].toObject();
  BOOST_CHECK(page.contains("rotation"));
  BOOST_CHECK(!page.contains("rotationDetection"));
}

// Usage errors and project-mode detection.
BOOST_AUTO_TEST_CASE(test_project_mode_orientation_and_color_detect) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPage(inputDir + QStringLiteral("/rot90.png"), 90, 300).imageInfo().empty());
  BOOST_REQUIRE(!saveColorPageScan(inputDir + QStringLiteral("/color.png")).isEmpty());

  const QString projectFile = dir.filePath("proj.ScanTailor");
  {
    CommandLineRun::Options initOpts;
    initOpts.inputFolder = inputDir;
    initOpts.projectFile = projectFile;
    initOpts.lastStep = CommandLineRun::Options::FIX_ORIENTATION;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(initOpts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
  }

  // Incompatible --first-step combinations -> USAGE_ERROR.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.orientationDetect = QStringLiteral("pages");
    opts.firstStep = CommandLineRun::Options::SPLIT_PAGES;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(err.contains(QStringLiteral("--orientation-detect")));
  }
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.colorModeDetect = true;
    opts.firstStep = CommandLineRun::Options::OUTPUT;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(err.contains(QStringLiteral("--color-mode-detect")));
  }

  // Project-mode run with both orientationDetect and colorModeDetect (incl. colorDetectMinColor) -> SUCCESS.
  {
    const QString reportFile = dir.filePath("proj_detect_report.json");
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.orientationDetect = QStringLiteral("pages");
    opts.colorModeDetect = true;
    opts.colorDetectMinColor = 0.01;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.reportFile = reportFile;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
    BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
    BOOST_CHECK(out.contains(QStringLiteral("Color mode detected for 2 page(s)")));

    const QJsonObject report = readReport(reportFile);
    const QJsonArray pages = report["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 2);
    for (const QJsonValue& v : pages) {
      const QJsonObject p = v.toObject();
      BOOST_CHECK(p.contains(QStringLiteral("rotationDetection")));
      BOOST_CHECK(p[QStringLiteral("colorModeDetected")].toBool());
    }
  }
}

BOOST_AUTO_TEST_CASE(test_orientation_detect_unknown_value) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
  CommandLineRun::Options options;
  options.inputFolder = inputDir;
  options.orientationDetect = QStringLiteral("foo");
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(err.contains(QStringLiteral("foo")));
  BOOST_CHECK(!QFile::exists(project_files::defaultProjectFile(inputDir)));
}

// Progress json has orientation-detect pass.
BOOST_AUTO_TEST_CASE(test_progress_json_orientation_detect) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPage(inputDir + QStringLiteral("/rot90.png"), 90, 300).imageInfo().empty());
  QImage empty(800, 1000, QImage::Format_RGB32);
  empty.fill(Qt::white);
  const Dpm dpm(Dpi(300, 300));
  empty.setDotsPerMeterX(dpm.horizontal());
  empty.setDotsPerMeterY(dpm.vertical());
  BOOST_REQUIRE(empty.save(inputDir + QStringLiteral("/empty.png")));
  const QString reportFile = dir.filePath("report.json");
  QString out;
  QString err;
  QString progress;
  BOOST_CHECK_EQUAL(runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QString(), false,
                              QStringLiteral("pages"), reportFile, &progress),
                    CommandLineRun::SUCCESS);
  const std::vector<QJsonObject> lines = parseProgress(progress);
  // orientation-detect is the first pass.
  std::vector<QString> passSteps;
  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("pass-start")) {
      passSteps.push_back(line["step"].toString());
    }
  }
  BOOST_REQUIRE(!passSteps.empty());
  BOOST_CHECK(passSteps.front() == QStringLiteral("orientation-detect"));
  BOOST_CHECK(std::find(passSteps.begin(), passSteps.end(), QStringLiteral("orientation-detect")) != passSteps.end());

  bool textSeen = false;
  bool emptySeen = false;
  for (const QJsonObject& line : lines) {
    if (line["event"].toString() == QStringLiteral("page")
        && line["step"].toString() == QStringLiteral("orientation-detect")) {
      if (line["status"].toString() == QStringLiteral("ok")) {
        BOOST_CHECK_EQUAL(line["rotation"].toInt(), 270);
        BOOST_CHECK(line["rotationDetection"].toString() == QStringLiteral("detected"));
        BOOST_CHECK(line.contains(QStringLiteral("done")));
        BOOST_CHECK(line.contains(QStringLiteral("total")));
        textSeen = true;
      } else if (line["status"].toString() == QStringLiteral("uncertain")) {
        BOOST_CHECK(!line.contains(QStringLiteral("rotation")));
        emptySeen = true;
      }
    }
  }
  BOOST_CHECK(textSeen);
  BOOST_CHECK(emptySeen);
}

// Cancelled during detection: nothing is rotated, exit 5, project is saved.
BOOST_AUTO_TEST_CASE(test_orientation_detect_cancelled) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPage(inputDir + QStringLiteral("/rot90.png"), 90, 300).imageInfo().empty());
  const QString projectFile = dir.filePath("p.ScanTailor");
  const QString reportFile = dir.filePath("report.json");
  std::atomic<bool> cancel(true);
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  CommandLineRun::Options options;
  options.inputFolder = inputDir;
  options.projectFile = projectFile;
  options.orientationDetect = QStringLiteral("pages");
  options.reportFile = reportFile;
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, cancel), CommandLineRun::CANCELLED);
  // Project was saved despite cancellation.
  BOOST_CHECK(QFile::exists(projectFile));
  // The page, which the detection would turn by 270 degrees, keeps its rotation. A cancel after some
  // images were detected is tested on OrientationDetection::run itself (cancel_sets_nothing).
  // The sideways scan counts as a two-page spread, so the report has both halves.
  const QJsonArray pages = readReport(reportFile).value("pages").toArray();
  BOOST_REQUIRE(!pages.isEmpty());
  for (const QJsonValue& page : pages) {
    BOOST_CHECK_EQUAL(page.toObject().value("rotation").toInt(), 0);
  }
}

BOOST_AUTO_TEST_CASE(test_cancel_during_orientation_detect_stops_before_processing) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPage(inputDir + QStringLiteral("/rot1.png"), 90, 300).imageInfo().empty());
  BOOST_REQUIRE(!Tests::saveTextPage(inputDir + QStringLiteral("/rot2.png"), 90, 300).imageInfo().empty());
  const QString outDir = dir.filePath("out");

  std::atomic<bool> cancel(false);
  CancelOnProgressDevice device(cancel, {"\"step\":\"orientation-detect\"", "\"event\":\"page\""});
  BOOST_REQUIRE(device.open(QIODevice::WriteOnly));

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  QTextStream progressStream(&device);
  CommandLineRun::Options options;
  options.inputFolder = inputDir;
  options.outputFolder = outDir;
  options.projectFile = dir.filePath("p.ScanTailor");
  options.orientationDetect = QStringLiteral("pages");
  options.lastStep = CommandLineRun::Options::OUTPUT;
  options.threads = 1;
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, cancel, &progressStream),
                    CommandLineRun::CANCELLED);
  BOOST_CHECK(device.triggered());
  BOOST_CHECK(!device.buffer().contains("\"step\":\"split-pages\""));
  BOOST_CHECK(!device.buffer().contains("\"step\":\"output\""));
  BOOST_CHECK(QDir(outDir).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_cancel_during_color_mode_detect_stops_before_output) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p2.png"), 300).imageInfo().empty());
  const QString outDir = dir.filePath("out");

  std::atomic<bool> cancel(false);
  CancelOnProgressDevice device(cancel, {"\"step\":\"color-mode-detect\"", "\"event\":\"page\""});
  BOOST_REQUIRE(device.open(QIODevice::WriteOnly));

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  QTextStream progressStream(&device);
  CommandLineRun::Options options;
  options.inputFolder = inputDir;
  options.outputFolder = outDir;
  options.projectFile = dir.filePath("p.ScanTailor");
  options.colorModeDetect = true;
  options.lastStep = CommandLineRun::Options::OUTPUT;
  options.threads = 1;
  BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, cancel, &progressStream),
                    CommandLineRun::CANCELLED);
  BOOST_CHECK(device.triggered());
  BOOST_CHECK(!device.buffer().contains("\"step\":\"output\""));
  BOOST_CHECK(QDir(outDir).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_report_file_validation_rejects_empty_and_reserved) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  for (const QString& badReport : {QString(), QStringLiteral("   "), dir.filePath(QStringLiteral("CON.json"))}) {
    CommandLineRun::Options options;
    options.projectFile = projectFile;
    options.lastStep = CommandLineRun::Options::FIX_ORIENTATION;
    options.reportFile = badReport;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(options, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);
  }
}

BOOST_AUTO_TEST_CASE(test_parse_last_step_all_values_and_invalid) {
  const struct {
    const char* name;
    CommandLineRun::Options::LastStep expected;
  } valid[] = {
      {"fix-orientation", CommandLineRun::Options::FIX_ORIENTATION},
      {"split-pages", CommandLineRun::Options::SPLIT_PAGES},
      {"deskew", CommandLineRun::Options::DESKEW},
      {"select-content", CommandLineRun::Options::SELECT_CONTENT},
      {"margins", CommandLineRun::Options::MARGINS},
      {"output", CommandLineRun::Options::OUTPUT},
      {"export", CommandLineRun::Options::EXPORT},
  };
  for (const auto& entry : valid) {
    CommandLineRun::Options::LastStep parsed = CommandLineRun::Options::OUTPUT;
    BOOST_CHECK(CommandLineRun::Options::parseLastStep(QString::fromLatin1(entry.name), &parsed));
    BOOST_CHECK_EQUAL(static_cast<int>(parsed), static_cast<int>(entry.expected));
  }
  for (const char* bad : {"", "OUTPUT", "unknown", "margins "}) {
    CommandLineRun::Options::LastStep parsed = CommandLineRun::Options::OUTPUT;
    BOOST_CHECK(!CommandLineRun::Options::parseLastStep(QString::fromLatin1(bad), &parsed));
  }
}

BOOST_AUTO_TEST_CASE(test_usage_error_option_combinations) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

  auto runWith = [](const CommandLineRun::Options& opts) {
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    return std::make_pair(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)), err);
  };

  // --dpi and --dpi-fix together -> USAGE_ERROR.
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.outputFolder = dir.filePath("out1");
    opts.projectFile = dir.filePath("p1.ScanTailor");
    opts.dpi = Dpi(300, 300);
    opts.dpiFix = Dpi(300, 300);
    const auto [code, err] = runWith(opts);
    BOOST_CHECK_EQUAL(code, CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(!err.isEmpty());
  }

  // --color-mode-detect with --last-step earlier than margins -> USAGE_ERROR.
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.outputFolder = dir.filePath("out2");
    opts.projectFile = dir.filePath("p2.ScanTailor");
    opts.colorModeDetect = true;
    opts.lastStep = CommandLineRun::Options::SELECT_CONTENT;
    const auto [code, err] = runWith(opts);
    BOOST_CHECK_EQUAL(code, CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(!err.isEmpty());
  }

  // --threads 0 -> USAGE_ERROR.
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.outputFolder = dir.filePath("out_threads");
    opts.projectFile = dir.filePath("p3_threads.ScanTailor");
    opts.threads = 0;
    const auto [code, err] = runWith(opts);
    BOOST_CHECK_EQUAL(code, CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(!err.isEmpty());
  }

  // outputFolder == inputFolder -> PROJECT_UNUSABLE.
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.outputFolder = inputDir;
    opts.projectFile = dir.filePath("p3.ScanTailor");
    const auto [code, err] = runWith(opts);
    BOOST_CHECK_EQUAL(code, CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK(!err.isEmpty());
  }
}

BOOST_AUTO_TEST_CASE(test_project_info_missing_dpi_and_json_failure_types) {
  // --project-info on a project with missing DPI refuses with PROJECT_UNUSABLE,
  // while a valid project exits with SUCCESS and full JSON page metadata.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString missingDpiProject = createProject(dir, 0);
    BOOST_REQUIRE(!missingDpiProject.isEmpty());

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(missingDpiProject, outStream, errStream),
                      CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK(!err.isEmpty());
  }
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString projectFile = createProject(dir, 300);
    BOOST_REQUIRE(!projectFile.isEmpty());

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::SUCCESS);
    const QJsonDocument doc = QJsonDocument::fromJson(out.toUtf8());
    BOOST_REQUIRE(doc.isObject());
    const QJsonArray pages = doc.object().value("pages").toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 1);
    BOOST_CHECK_EQUAL(pages[0].toObject().value("dpi").toObject().value("horizontal").toInt(), 300);
  }

  // Broken input image during OUTPUT step records LOAD_FAILED/PROCESSING_FAILED in JSON report.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString projectFile = createProject(dir, 300);
    BOOST_REQUIRE(!projectFile.isEmpty());
    QFile broken(dir.filePath("page.png"));
    BOOST_REQUIRE(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
    broken.write("corrupted image bytes");
    broken.close();

    QString out;
    QString err;
    const QString reportFile = dir.filePath("report.json");
    BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, false,
                          CommandLineRun::Options::OUTPUT, reportFile),
                      CommandLineRun::PAGES_FAILED);
    const QJsonObject report = readReport(reportFile);
    const QJsonArray pages = report["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 1);
    BOOST_CHECK_EQUAL(pages[0].toObject().value("status").toString().toStdString(), "failed");
    BOOST_CHECK(!pages[0].toObject().value("errorKind").toString().isEmpty());
  }

  // Unusable output path (a file blocking the output folder) yields OUTPUT_NOT_WRITTEN in JSON report.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString blockerOut = dir.filePath("blocked_out");
    QFile blocker(blockerOut);
    BOOST_REQUIRE(blocker.open(QIODevice::WriteOnly));
    blocker.write("file blocks directory creation");
    blocker.close();

    const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath("page.png"), 300)};
    const ProjectProfile startValues;
    const ProjectSession session = ProjectSession::fromFiles(files, blockerOut, QString(), startValues);
    const QString projectFile = dir.filePath("blocked.ScanTailor");
    BOOST_REQUIRE(session.write(projectFile));

    QString out;
    QString err;
    const QString reportFile = dir.filePath("blocked_report.json");
    BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, false,
                          CommandLineRun::Options::OUTPUT, reportFile),
                      CommandLineRun::PAGES_FAILED);
    const QJsonObject report = readReport(reportFile);
    const QJsonArray pages = report["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 1);
    BOOST_CHECK_EQUAL(pages[0].toObject().value("status").toString().toStdString(), "failed");
    BOOST_CHECK_EQUAL(pages[0].toObject().value("errorKind").toString().toStdString(), "OUTPUT_NOT_WRITTEN");
  }
}

BOOST_AUTO_TEST_CASE(test_no_save_dry_run_leaves_project_and_regular_outputs_untouched) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString regularOut = dir.filePath("out");
  QFile beforeFile(projectFile);
  BOOST_REQUIRE(beforeFile.open(QIODevice::ReadOnly));
  const QByteArray originalBytes = beforeFile.readAll();
  beforeFile.close();

  // 1. Project mode, --no-save with --last-step margins: project file unchanged, no output written, report written.
  {
    const QString reportFile = dir.filePath("dry_margins.json");
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.saveProject = false;
    opts.reportFile = reportFile;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);

    QFile afterFile(projectFile);
    BOOST_REQUIRE(afterFile.open(QIODevice::ReadOnly));
    BOOST_CHECK(afterFile.readAll() == originalBytes);
    BOOST_CHECK(QDir(regularOut).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty());

    const QJsonObject report = readReport(reportFile);
    BOOST_CHECK(!report["run"].toObject().value("saved").toBool());
    BOOST_CHECK_EQUAL(report["pages"].toArray().size(), 1);
  }

  // 2. Project mode, --no-save with --last-step output and separate --output-folder: probe TIFFs in probe folder only.
  {
    const QString probeOut = dir.filePath("probe_out");
    const QString reportFile = dir.filePath("dry_output.json");
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.saveProject = false;
    opts.outputFolder = probeOut;
    opts.reportFile = reportFile;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);

    QFile afterFile(projectFile);
    BOOST_REQUIRE(afterFile.open(QIODevice::ReadOnly));
    BOOST_CHECK(afterFile.readAll() == originalBytes);
    BOOST_CHECK(QDir(regularOut).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty());
    BOOST_CHECK_EQUAL(QDir(probeOut).entryList({QStringLiteral("*.tif")}, QDir::Files).size(), 1);
    BOOST_CHECK(!readReport(reportFile).value("run").toObject().value("saved").toBool());
  }

  // 3. Project mode, --no-save with --output-folder pointing to the project's regular output folder is refused.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.saveProject = false;
    opts.outputFolder = regularOut;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK(err.contains(QStringLiteral("--output-folder")));
  }

  // 4. Folder mode, --no-save with --last-step margins: creates neither project file nor out folder.
  {
    const QString inputDir = dir.filePath("folder_dry");
    BOOST_REQUIRE(QDir().mkpath(inputDir));
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());
    const QString reportFile = dir.filePath("folder_dry_report.json");

    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.saveProject = false;
    opts.reportFile = reportFile;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
    BOOST_CHECK(!QFileInfo::exists(inputDir + QStringLiteral("/folder_dry.ScanTailor")));
    BOOST_CHECK(!QFileInfo::exists(inputDir + QStringLiteral("/out")));
    BOOST_CHECK(!readReport(reportFile).value("run").toObject().value("saved").toBool());
  }
}

BOOST_AUTO_TEST_CASE(test_pages_selection_processes_subset_and_marks_others_skipped) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  std::vector<ImageFileInfo> files;
  for (const QString& name : {QStringLiteral("p1.png"), QStringLiteral("p2.png"), QStringLiteral("p3.png")}) {
    files.push_back(Tests::saveTextPageScan(inputDir + QLatin1Char('/') + name, 300));
    BOOST_REQUIRE(!files.back().imageInfo().empty());
  }
  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir().mkpath(outDir));
  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, inputDir, startValues);
  const QString projectFile = dir.filePath("book.ScanTailor");
  BOOST_REQUIRE(session.write(projectFile));

  // 1. Select page 2 by 1-based index: only p2.tif is created; p1 and p3 are marked skipped in report.
  {
    const QString reportFile = dir.filePath("r1.json");
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.pages = QStringLiteral("2");
    opts.reportFile = reportFile;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);

    const QStringList tifs = QDir(outDir).entryList({QStringLiteral("*.tif")}, QDir::Files);
    BOOST_REQUIRE_EQUAL(tifs.size(), 1);
    BOOST_CHECK(tifs.at(0).contains(QStringLiteral("p2")));

    const QJsonArray pages = readReport(reportFile).value("pages").toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 3);
    BOOST_CHECK_EQUAL(pages[0].toObject().value("status").toString().toStdString(), "skipped");
    BOOST_CHECK_EQUAL(pages[1].toObject().value("status").toString().toStdString(), "ok");
    BOOST_CHECK_EQUAL(pages[2].toObject().value("status").toString().toStdString(), "skipped");
  }

  // 2. Select p1.png and p3.png by filename: p1.tif and p3.tif are created; p2 is skipped.
  {
    const QString reportFile = dir.filePath("r2.json");
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.pages = QStringLiteral("p1.png,p3.png");
    opts.reportFile = reportFile;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
    BOOST_CHECK_EQUAL(QDir(outDir).entryList({QStringLiteral("*.tif")}, QDir::Files).size(), 3);

    const QJsonArray pages = readReport(reportFile).value("pages").toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 3);
    BOOST_CHECK_EQUAL(pages[0].toObject().value("status").toString().toStdString(), "ok");
    BOOST_CHECK_EQUAL(pages[1].toObject().value("status").toString().toStdString(), "skipped");
    BOOST_CHECK_EQUAL(pages[2].toObject().value("status").toString().toStdString(), "ok");
  }

  // 3. Out-of-range index or unknown filename -> USAGE_ERROR.
  for (const QString& badSpec : {QStringLiteral("99"), QStringLiteral("missing.png"), QStringLiteral("2-1")}) {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.pages = badSpec;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
  }
}

BOOST_AUTO_TEST_CASE(test_report_includes_page_quality_metrics_and_deviation_thresholds) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  for (int i = 1; i <= 3; ++i) {
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p%1.png").arg(i), 300).imageInfo().empty());
  }
  const QString reportFile = dir.filePath("metrics_report.json");

  CommandLineRun::Options opts;
  opts.inputFolder = inputDir;
  opts.profile = QStringLiteral("Default");
  opts.lastStep = CommandLineRun::Options::OUTPUT;
  opts.reportFile = reportFile;
  opts.deskewDeviation = CommandLineRun::Options::DeviationThreshold{1.2, 0.5};

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  const std::atomic<bool> cancel(false);
  BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);

  const QJsonObject report = readReport(reportFile);
  const QJsonObject thresholds = report["run"].toObject().value("deviationThresholds").toObject();
  BOOST_CHECK_CLOSE(thresholds["deskew"].toObject().value("coef").toDouble(), 1.2, 1e-6);
  BOOST_CHECK_CLOSE(thresholds["deskew"].toObject().value("threshold").toDouble(), 0.5, 1e-6);

  const QJsonArray pages = report["pages"].toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 3);
  const QJsonObject metrics = pages[0].toObject().value("metrics").toObject();
  BOOST_CHECK(metrics.contains(QStringLiteral("deviant")));
  BOOST_CHECK_EQUAL(metrics["split"].toObject().value("layoutType").toString().toStdString(), "single-uncut");
  BOOST_CHECK(metrics["deskew"].toObject().contains(QStringLiteral("angleDeg")));
  BOOST_CHECK_EQUAL(metrics["deskew"].toObject().value("mode").toString().toStdString(), "auto");
  BOOST_CHECK(!metrics["selectContent"].toObject().value("empty").toBool());
  BOOST_CHECK_GT(metrics["selectContent"].toObject().value("widthMM").toDouble(), 0.0);
  BOOST_CHECK(metrics["margins"].toObject().contains(QStringLiteral("autoMargins")));
  BOOST_CHECK_EQUAL(metrics["dewarping"].toObject().value("mode").toString().toStdString(), "off");
}

BOOST_AUTO_TEST_CASE(test_render_preview_renders_all_six_steps_without_modifying_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(
      runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QStringLiteral("Default")),
      CommandLineRun::SUCCESS);
  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
  QFile before(projectFile);
  BOOST_REQUIRE(before.open(QIODevice::ReadOnly));
  const QByteArray originalBytes = before.readAll();
  before.close();

  const std::vector<PreviewRenderer::Step> steps
      = {PreviewRenderer::FIX_ORIENTATION, PreviewRenderer::SPLIT_PAGES, PreviewRenderer::DESKEW,
         PreviewRenderer::SELECT_CONTENT,  PreviewRenderer::MARGINS,     PreviewRenderer::OUTPUT};
  for (const PreviewRenderer::Step step : steps) {
    const QString prevDir = dir.filePath(QStringLiteral("prev_%1").arg(PreviewRenderer::stepName(step)));
    CommandLineRun::PreviewOptions opts;
    opts.projectFile = projectFile;
    opts.previewFolder = prevDir;
    opts.pages = QStringLiteral("1");
    opts.step = step;
    opts.maxSize = 400;
    opts.overlay = true;

    QString pOut;
    QString pErr;
    QTextStream outStream(&pOut);
    QTextStream errStream(&pErr);
    BOOST_CHECK_EQUAL(CommandLineRun::renderPreview(opts, outStream, errStream), CommandLineRun::SUCCESS);

    const QJsonObject manifest = QJsonDocument::fromJson(pOut.toUtf8()).object();
    BOOST_CHECK_EQUAL(manifest["schemaVersion"].toInt(), 1);
    const QJsonArray previews = manifest["previews"].toArray();
    BOOST_REQUIRE_EQUAL(previews.size(), 1);
    const QJsonObject entry = previews[0].toObject();
    BOOST_CHECK_EQUAL(entry["step"].toString().toStdString(), PreviewRenderer::stepName(step).toStdString());
    BOOST_CHECK_LE(entry["width"].toInt(), 400);
    BOOST_CHECK_LE(entry["height"].toInt(), 400);
    const QImage img(entry["previewFile"].toString());
    BOOST_CHECK(!img.isNull());
  }

  QFile after(projectFile);
  BOOST_REQUIRE(after.open(QIODevice::ReadOnly));
  BOOST_CHECK(after.readAll() == originalBytes);
}

BOOST_AUTO_TEST_CASE(test_project_lock_blocks_concurrent_cli_write_and_releases) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  // Hold the lock (simulating an open GUI window): CLI write run is refused with PROJECT_LOCKED (6).
  ProjectLock guiLock;
  BOOST_REQUIRE(guiLock.acquire(projectFile));
  BOOST_CHECK(guiLock.holdsLockFor(projectFile));
#ifdef Q_OS_WIN
  BOOST_CHECK(guiLock.holdsLockFor(projectFile.toUpper()));
#endif
  BOOST_CHECK(!guiLock.holdsLockFor(dir.filePath("other.ScanTailor")));
  BOOST_CHECK(QFileInfo::exists(ProjectLock::lockFilePath(projectFile)));
  BOOST_CHECK(ProjectLock::isLockedByOther(projectFile));

  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::PROJECT_LOCKED);
    BOOST_CHECK(err.contains(QStringLiteral("PID")) || err.contains(QStringLiteral("locked")));
  }

  // Dry run (--no-save) is read-only and still allowed while locked.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.saveProject = false;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
  }

  // Release the lock: CLI write run succeeds and cleans up its lock file afterwards.
  guiLock.release();
  BOOST_CHECK(!guiLock.holdsLockFor(projectFile));
  BOOST_CHECK(!QFileInfo::exists(ProjectLock::lockFilePath(projectFile)));
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
    BOOST_CHECK(!QFileInfo::exists(ProjectLock::lockFilePath(projectFile)));
  }
}

BOOST_AUTO_TEST_CASE(test_project_info_includes_settings_defaults_and_pages_filter) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p2.png"), 300).imageInfo().empty());

  QString out;
  QString err;
  BOOST_CHECK_EQUAL(
      runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QStringLiteral("Default")),
      CommandLineRun::SUCCESS);
  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");

  // Full project info
  {
    QString infoOut;
    QString infoErr;
    QTextStream outStream(&infoOut);
    QTextStream errStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::SUCCESS);

    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    BOOST_CHECK_EQUAL(info["schemaVersion"].toInt(), 1);
    BOOST_CHECK_EQUAL(info["project"].toObject().value("layoutDirection").toString().toStdString(), "LTR");
    BOOST_CHECK(info["project"].toObject().value("ocr").toObject().contains(QStringLiteral("languages")));
    BOOST_CHECK_GT(info["defaults"].toObject().value("output").toObject().value("dpi").toInt(), 0);

    const QJsonArray images = info["images"].toArray();
    BOOST_REQUIRE_EQUAL(images.size(), 2);
    const QJsonObject img1 = images[0].toObject();
    BOOST_CHECK_EQUAL(img1["imageIndex"].toInt(), 1);
    BOOST_CHECK(img1.contains(QStringLiteral("file")));
    BOOST_CHECK(img1.contains(QStringLiteral("dpi")));
    BOOST_CHECK_EQUAL(img1["dpiSource"].toString().toStdString(), "file");
    BOOST_CHECK_EQUAL(img1["fixOrientation"].toObject().value("rotation").toInt(), 0);
    BOOST_CHECK(img1["pageSplit"].toObject().contains(QStringLiteral("layoutType")));

    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 2);
    const QJsonObject p1 = pages[0].toObject();
    BOOST_CHECK_EQUAL(p1["pageIndex"].toInt(), 1);
    BOOST_CHECK(!p1.contains(QStringLiteral("fixOrientation")));
    BOOST_CHECK(!p1.contains(QStringLiteral("pageSplit")));
    BOOST_CHECK(p1["deskew"].toObject().contains(QStringLiteral("angleDeg")));
    BOOST_CHECK(p1["deskew"].toObject().contains(QStringLiteral("obliqueMode")));
    BOOST_CHECK(p1["selectContent"].toObject().contains(QStringLiteral("contentBox")));
    const QJsonObject box = p1["selectContent"].toObject().value("contentBox").toObject();
    BOOST_CHECK_GE(box["x"].toDouble(), 0.0);
    BOOST_CHECK_LE(box["x"].toDouble() + box["w"].toDouble(), 1.0 + 1e-6);
    BOOST_CHECK(p1["margins"].toObject().contains(QStringLiteral("alignment")));
    BOOST_CHECK(!p1["output"].toObject().value("binarizationMethod").toString().isEmpty());
  }

  // Filtered project info (--pages 2)
  {
    QString infoOut;
    QString infoErr;
    QTextStream outStream(&infoOut);
    QTextStream errStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream, QStringLiteral("2")),
                      CommandLineRun::SUCCESS);

    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    const QJsonArray images = info["images"].toArray();
    BOOST_REQUIRE_EQUAL(images.size(), 1);
    BOOST_CHECK_EQUAL(images[0].toObject().value("imageIndex").toInt(), 2);
    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 1);
    BOOST_CHECK_EQUAL(pages[0].toObject().value("pageIndex").toInt(), 2);
  }
}

BOOST_AUTO_TEST_CASE(test_apply_json_defaults_edits_cascade_and_validation) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p2.png"), 300).imageInfo().empty());

  // 1. Folder mode with project + defaults + imageEdits + edits (applied before processing, D-05/D-12/D-17)
  {
    const QByteArray applyJson = R"json({
      "schemaVersion": 1,
      "project": {
        "layoutDirection": "RTL",
        "ocr": { "languages": ["deu"] }
      },
      "defaults": {
        "fixOrientation": { "rotation": 270 },
        "pageSplit": { "layoutType": "single-uncut" },
        "output": { "dpi": 400, "colorMode": "black-and-white" }
      },
      "imageEdits": [
        {
          "images": [{ "file": "p2.png" }],
          "fixOrientation": { "rotation": 90 }
        }
      ],
      "edits": [
        {
          "pages": [{ "file": "p1.png" }],
          "deskew": { "angleDeg": 1.5 },
          "margins": { "top": 12.0, "bottom": 12.0, "left": 10.0, "right": 10.0 },
          "output": { "colorMode": "color-grayscale", "despeckle": "cautious" }
        }
      ]
    })json";

    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.applyJson = applyJson;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);

    const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    BOOST_CHECK_EQUAL(info["project"].toObject().value("layoutDirection").toString().toStdString(), "RTL");
    BOOST_REQUIRE_EQUAL(info["project"].toObject().value("ocr").toObject().value("languages").toArray().size(), 1);
    BOOST_CHECK_EQUAL(
        info["project"].toObject().value("ocr").toObject().value("languages").toArray()[0].toString().toStdString(),
        "deu");

    const QJsonArray images = info["images"].toArray();
    BOOST_REQUIRE_EQUAL(images.size(), 2);
    BOOST_CHECK_EQUAL(images[0].toObject().value("fixOrientation").toObject().value("rotation").toInt(), 270);
    BOOST_CHECK_EQUAL(images[1].toObject().value("fixOrientation").toObject().value("rotation").toInt(), 90);

    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 2);
    const QJsonObject p1 = pages[0].toObject();
    const QJsonObject p2 = pages[1].toObject();
    BOOST_CHECK_CLOSE(p1["deskew"].toObject().value("angleDeg").toDouble(), 1.5, 1e-4);
    BOOST_CHECK_EQUAL(p1["deskew"].toObject().value("mode").toString().toStdString(), "manual");
    BOOST_CHECK_EQUAL(p1["output"].toObject().value("dpi").toInt(), 400);
    BOOST_CHECK_EQUAL(p1["output"].toObject().value("colorMode").toString().toStdString(), "color-grayscale");
    BOOST_CHECK_EQUAL(p2["output"].toObject().value("colorMode").toString().toStdString(), "black-and-white");
  }

  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");

  // 2. Existing project: cascade ("all" then specific) + shadowed defaults warning (D-13/D-18) + relative contentBox
  {
    const QString reportFile = dir.filePath("apply_report.json");
    const QByteArray applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "fixOrientation": { "rotation": 90 }
      },
      "edits": [
        { "pages": "all", "output": { "colorMode": "black-and-white" } },
        {
          "pages": [{ "file": "p1.png" }],
          "selectContent": { "contentBox": { "x": 0.1, "y": 0.1, "w": 0.8, "h": 0.8 } },
          "output": { "colorMode": "mixed" }
        }
      ]
    })json";

    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = applyJson;
    opts.reportFile = reportFile;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
    BOOST_CHECK(err.contains(QStringLiteral("defaults")));

    const QJsonObject report = readReport(reportFile);
    BOOST_CHECK_EQUAL(report["run"].toObject().value("defaultsShadowedPages").toArray().size(), 2);

    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonArray pages = QJsonDocument::fromJson(infoOut.toUtf8()).object().value("pages").toArray();
    BOOST_CHECK_EQUAL(pages[0].toObject().value("output").toObject().value("colorMode").toString().toStdString(),
                      "mixed");
    BOOST_CHECK_EQUAL(pages[1].toObject().value("output").toObject().value("colorMode").toString().toStdString(),
                      "black-and-white");
    BOOST_CHECK_EQUAL(pages[0].toObject().value("selectContent").toObject().value("mode").toString().toStdString(),
                      "manual");
  }

  // 3. Rejects image-level keys in edits[], side suffixes in imageEdits[], splitLine+splitLines, and bad selectors
  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","deskew":{"mode":"auto","angleDeg":2.0}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","fixOrientation":{"rotation":90}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","pageSplit":{"layoutType":"single-uncut"}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"p1.png:L","fixOrientation":{"rotation":90}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"1:R","fixOrientation":{"rotation":90}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","pageSplit":{"layoutType":"two-pages","splitLine":0.5,"splitLines":[0.5]}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","pageSplit":{"layoutType":"two-pages","splitLines":[0.2,0.8]}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","deskew":{"obliqueMode":"auto","obliqueDeg":1.0}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"unknownKey":{}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"99","deskew":{"angleDeg":1.0}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"99","fixOrientation":{"rotation":90}}]})json"),
      }) {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = badJson;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
  }
}

BOOST_AUTO_TEST_CASE(apply_file_targets_preserve_paths_sides_and_repeated_matches) {
  const ImageId first(QDir::current().absoluteFilePath("a/book.tif"), 1);
  const ImageId second(first.filePath(), 2);
  const ImageId other(QDir::current().absoluteFilePath("b/book.tif"), 2);
  PageSequence pages;
  for (const ImageId& id : {first, second, other}) {
    for (auto side : {PageId::LEFT_PAGE, PageId::RIGHT_PAGE}) {
      pages.append(PageInfo(PageId(id, side), ImageMetadata(), 2, false, false));
    }
  }

  std::set<ImageId> images;
  BOOST_CHECK(page_spec::matchImages(pages, "book.tif", 2, &images));
  BOOST_CHECK_EQUAL(images.size(), 2u);
  BOOST_CHECK(images.count(second) && images.count(other));
  BOOST_CHECK(page_spec::matchImages(pages, "a/../a/book.tif", 2, &images));
  BOOST_CHECK(!page_spec::matchImages(pages, "book.tif", 3, &images));
  BOOST_CHECK(!page_spec::matchImages(pages, QString("book.tif") + QChar(0), 2, &images));

  std::set<PageId> selected;
  BOOST_CHECK(page_spec::matchPages(pages, first.filePath(), PageId::RIGHT_PAGE, &selected));
  BOOST_CHECK_EQUAL(selected.size(), 2u);
  BOOST_CHECK(selected.count(PageId(first, PageId::RIGHT_PAGE)));
  BOOST_CHECK(selected.count(PageId(second, PageId::RIGHT_PAGE)));
#ifdef Q_OS_WIN
  BOOST_CHECK(page_spec::matchPages(pages, "A/BOOK.TIF", PageId::RIGHT_PAGE, &selected));
#endif
}

BOOST_AUTO_TEST_CASE(apply_json_aliases_and_group_validation_order) {
  const QByteArray valid = R"json({
    "schemaVersion":1,
    "project":{"pdf":{"colorCompression":" JPEG2000 ","bitonalCompression":"jbig2"},
               "tiffCompression":{"bw":"ccitt-g4","color":"jpeg","palette":"lzma"}},
    "defaults":{"margins":{"alignment":{"vertical":" center ","horizontal":"CENTER"}},
                "output":{"colorMode":"color","pictureShape":{},"splitting":{"mode":"bw"}}}
  })json";
  ProjectEditApplier::Document doc;
  QString error;
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(valid, &doc, &error), error.toStdString());
  BOOST_REQUIRE(doc.defaults && doc.defaults->margins && doc.defaults->margins->alignment);
  const auto& alignment = *doc.defaults->margins->alignment;
  BOOST_CHECK(alignment.vertical == page_layout::Alignment::VCENTER);
  BOOST_CHECK(alignment.horizontal == page_layout::Alignment::HCENTER);
  BOOST_REQUIRE(doc.defaults->output);
  output::OutputOptions defaultOut;
  doc.defaults->output->applyTo(defaultOut);
  BOOST_CHECK(defaultOut.colorParams.colorMode() == output::COLOR_GRAYSCALE);
  BOOST_CHECK(defaultOut.splittingOptions.getSplittingMode() == output::BLACK_AND_WHITE_FOREGROUND);
  BOOST_CHECK(defaultOut.colorParams.photoAdjustments() == output::PhotoAdjustments());

  auto reject = [&](const char* from, const char* to, const char* message) {
    QByteArray bad = valid;
    bad.replace(from, to);
    BOOST_REQUIRE(!ProjectEditApplier::parse(bad, &doc, &error));
    BOOST_CHECK_EQUAL(error.toStdString(), message);
  };
  reject(" JPEG2000 ", "jbig2", "Unknown value \"jbig2\" in project.pdf.colorCompression.");
  reject("jbig2", "jpeg", "Unknown value \"jpeg\" in project.pdf.bitonalCompression.");
  reject("lzma", "jpeg", "Unknown value \"jpeg\" in project.tiffCompression.palette.");
  reject("ccitt-g4", "jpeg", "Unknown value \"jpeg\" in project.tiffCompression.bw.");
  reject(" center ", "left", "Invalid vertical alignment \"left\" in defaults.");
  reject("{}", "null", "defaults.output.pictureShape must be an object.");
  reject("{}", R"({"sensitivity":-1,"typo":true})", "Unknown field \"typo\" in defaults.output.pictureShape.");
}

BOOST_AUTO_TEST_CASE(apply_partial_groups_keep_each_profiles_unspecified_values) {
  const QByteArray json = R"json({
    "schemaVersion": 1,
    "project": {
      "pdf": {"colorQuality": 10, "textLayer": false},
      "tiffCompression": {"jpegQuality": 100}
    },
    "defaults": {"output": {
      "knn": {"coef": 0.0},
      "colorSegmenter": {"enabled": false, "redThresholdAdjustment": -99}
    }}
  })json";
  ProjectEditApplier::Document doc;
  QString error;
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(json, &doc, &error), error.toStdString());

  for (const int radius : {1, 20}) {
    ProjectProfile profile;
    auto& options = profile.processingOptions;
    options.pdf.paletteQuality = 50 + radius;
    options.pdf.textLayer = true;
    options.tiffCompression.color = radius == 1 ? COMPRESSION_LZW : COMPRESSION_JPEG;
    const int compression = options.tiffCompression.color;
    auto& color = profile.defaults.outputOptions.colorParams;
    auto common = color.colorCommonOptions();
    common.setKnnRadius(radius);
    common.setKnnCoef(0.5);
    color.setColorCommonOptions(common);
    auto bw = color.blackWhiteOptions();
    bw.segmenter().enabled = true;
    bw.segmenter().noiseReduction = radius;
    color.setBlackWhiteOptions(bw);

    ProjectEditApplier::applyToStartValues(doc, profile);
    BOOST_CHECK_EQUAL(options.pdf.colorQuality, 10);
    BOOST_CHECK(!options.pdf.textLayer);
    BOOST_CHECK_EQUAL(options.pdf.paletteQuality, 50 + radius);
    BOOST_CHECK_EQUAL(options.tiffCompression.jpegQuality, 100);
    BOOST_CHECK_EQUAL(options.tiffCompression.color, compression);
    BOOST_CHECK_EQUAL(color.colorCommonOptions().knnCoef(), 0.0);
    BOOST_CHECK_EQUAL(color.colorCommonOptions().knnRadius(), radius);
    const auto& segmenter = color.blackWhiteOptions().segmenter();
    BOOST_CHECK(!segmenter.enabled);
    BOOST_CHECK_EQUAL(segmenter.redThresholdAdjustment, -99);
    BOOST_CHECK_EQUAL(segmenter.noiseReduction, radius);
  }
}

BOOST_AUTO_TEST_CASE(apply_export_formats_replace_only_when_specified) {
  ProjectProfile values;
  auto apply = [&](const QByteArray& project) {
    ProjectEditApplier::Document doc;
    QString error;
    const QByteArray json = R"({"schemaVersion":1,"project":)" + project + "}";
    BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(json, &doc, &error), error.toStdString());
    ProjectEditApplier::applyToStartValues(doc, values);
    return values.processingOptions.formats;
  };
  const auto text = apply(R"({"exportFormats":[" TXT ","txt","hocr"]})");
  BOOST_CHECK(!text.pdf && text.txt && text.hocr && !text.alto);
  BOOST_CHECK(apply("{}") == text);
  BOOST_CHECK(!apply(R"({"exportFormats":[]})").any());
}

BOOST_AUTO_TEST_CASE(apply_selector_types_rounding_and_errors) {
  ProjectEditApplier::Document doc;
  QString error;
  const QByteArray valid = R"json({
    "schemaVersion":1,
    "imageEdits":[{"images":[{"file":" scan.tif ","page":2.0000001}],"dpi":{"horizontal":72,"vertical":600}}],
    "edits":[{"pages":[{"file":"scan.tif","side":" R "}],"output":{"dpi":300.0000001,"thresholdAdjustment":-50}}]
  })json";
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(valid, &doc, &error), error.toStdString());
  const auto& image = doc.imageEdits.at(0);
  BOOST_CHECK(image.images.fileTargets.at(0).file == QStringLiteral("scan.tif"));
  BOOST_CHECK(image.images.fileTargets.at(0).page == 2);
  BOOST_CHECK(image.patches.dpi == Dpi(72, 600));
  const auto& page = doc.edits.at(0);
  BOOST_CHECK(page.pages.fileTargets.at(0).side == PageId::RIGHT_PAGE);
  BOOST_REQUIRE(page.patches.output);
  output::OutputOptions pageOut;
  page.patches.output->applyTo(pageOut);
  BOOST_CHECK(pageOut.dpi == Dpi(300, 300));
  BOOST_CHECK(pageOut.colorParams.blackWhiteOptions().values().thresholdAdjustment == -50);

  auto reject = [&](const char* from, const char* to, const char* message) {
    QByteArray bad = valid;
    bad.replace(from, to);
    BOOST_REQUIRE(!ProjectEditApplier::parse(bad, &doc, &error));
    BOOST_CHECK_EQUAL(error.toStdString(), message);
    BOOST_CHECK_EQUAL(doc.edits.size(), 1u);
    BOOST_CHECK_EQUAL(doc.imageEdits.size(), 1u);
  };
  reject("2.0000001", "2.1", "imageEdits[0].images[0].page must be an integer >= 1.");
  reject("2.0000001", "2147483648", "imageEdits[0].images[0].page must be an integer >= 1.");
  reject("72", "71.9999999", "imageEdits[0].dpi.horizontal must be an integer >= 72.");
  reject("300.0000001", "300.01", "edits[0].output.dpi must be an integer >= 72.");
  reject("-50", "-50.0000001", "edits[0].output.thresholdAdjustment must be an integer in [-50, 50].");
  reject("-50", "null", "edits[0].output.thresholdAdjustment must be an integer.");
  reject("\"side\"", "\"page\"", "Unknown field \"page\" in edits[0].pages[0].");
  reject("\"page\"", "\"side\"", "Unknown field \"side\" in imageEdits[0].images[0].");
}

BOOST_AUTO_TEST_CASE(apply_project_info_roundtrip_parity) {
  // Test A: project + defaults roundtrip
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString inputDir = dir.filePath("book_a");
    BOOST_REQUIRE(QDir().mkpath(inputDir));
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

    const QByteArray applyJson = R"json({
      "schemaVersion": 1,
      "project": {
        "layoutDirection": "RTL",
        "ocr": { "languages": ["deu", "eng"], "pageLayout": "single-column" },
        "exportFormats": ["pdf", "txt", "hocr", "alto"],
        "pdf": {
          "colorCompression": "jpeg2000",
          "colorQuality": 72,
          "backgroundScale": 3,
          "paletteCompression": "jpeg",
          "paletteQuality": 64,
          "bitonalCompression": "ccitt-g4",
          "pdfA": false,
          "textLayer": false
        },
        "tiffCompression": {
          "bw": "deflate",
          "color": "jpeg",
          "jpegQuality": 77,
          "palette": "lzma"
        },
        "blackOnWhiteDetection": false,
        "blackOnWhiteAtOutput": false,
        "outputSizeOptions": {
          "ownTargetSize": true,
          "targetSizeMM": { "width": 148.5, "height": 210.0 },
          "maxEnlargePercent": 220,
          "minReducePercent": 40
        },
        "pageDetection": {
          "boxMM": { "width": 140.0, "height": 205.5 },
          "tolerance": 0.25
        }
      },
      "defaults": {
        "fixOrientation": { "rotation": 90 },
        "pageSplit": { "layoutType": "single-uncut", "detectionMethod": "edges" },
        "deskew": { "mode": "manual", "angleDeg": 1.25, "obliqueMode": "manual", "detection": "top-edge" },
        "selectContent": {
          "mode": "manual",
          "pageDetectionMode": "auto",
          "pageRectSize": { "width": 180.0, "height": 260.5 },
          "fineTuneCorners": true,
          "detectionOptions": { "fillFactor": 75, "borderTolerance": 20, "ignorePageBox": true }
        },
        "margins": {
          "top": 11.5,
          "bottom": 12.5,
          "left": 8.0,
          "right": 9.0,
          "autoMargins": true,
          "alignment": { "vertical": "top", "horizontal": "left", "null": false, "scaleToFit": true }
        },
        "output": {
          "dpi": 400,
          "dpiY": 450,
          "colorMode": "mixed",
          "binarizationMethod": "sauvola",
          "thresholdAdjustment": -7,
          "despeckleLevel": 1.0,
          "dewarpingMode": "marginal",
          "fillOffcut": false,
          "fillOutsidePageBox": true,
          "fillMargins": false,
          "fillingColor": "black",
          "normalizeIlluminationBW": true,
          "normalizeIlluminationColor": true,
          "grayscaleOutput": true,
          "dewarpingPostDeskew": false,
          "dewarpingEvenOutLetterWidths": true,
          "depthPerception": 1.5,
          "pictureShape": { "shape": "rectangular", "sensitivity": 72, "higherSearchSensitivity": true },
          "splitting": { "splitOutput": true, "mode": "color", "originalBackground": true },
          "photoAdjustments": {
            "temperature": 15,
            "tint": -20,
            "exposure": 0.75,
            "contrast": 25,
            "highlights": -30,
            "shadows": 40,
            "whites": -10,
            "blacks": 12,
            "keepWhite": true
          },
          "wiener": { "coef": 0.45, "windowSize": 9 },
          "subtractBackground": { "coef": 0.6, "radius": 80, "white": true },
          "chromaDenoise": { "enabled": true, "radius": 6, "grayLimit": 32 },
          "knn": { "coef": 0.35, "radius": 11 },
          "sharpen": { "coef": 1.25, "radius": 4 },
          "posterization": { "enabled": true, "level": 12, "normalizationEnabled": true, "forceBlackAndWhite": false },
          "savitzkyGolaySmoothing": false,
          "morphologicalSmoothing": false,
          "methodCoef": 0.55,
          "methodWindowSize": 120,
          "lowerBound": 15,
          "upperBound": 240,
          "coloredDimming": 0.75,
          "colorSegmenter": {
            "enabled": true,
            "noiseReduction": 15,
            "redThresholdAdjustment": -12,
            "greenThresholdAdjustment": 18,
            "blueThresholdAdjustment": -24,
            "posterize": true,
            "kmeans": true,
            "kmeansColors": 9,
            "kmeansBlackFixed": false
          }
        }
      }
    })json";

    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = applyJson;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);

    const QString projectFile = inputDir + QStringLiteral("/book_a.ScanTailor");
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

    const QJsonObject proj = info["project"].toObject();
    BOOST_CHECK_EQUAL(proj["layoutDirection"].toString().toStdString(), "RTL");
    const QJsonObject ocr = proj["ocr"].toObject();
    BOOST_REQUIRE_EQUAL(ocr["languages"].toArray().size(), 2);
    BOOST_CHECK_EQUAL(ocr["languages"].toArray()[0].toString().toStdString(), "deu");
    BOOST_CHECK_EQUAL(ocr["languages"].toArray()[1].toString().toStdString(), "eng");
    BOOST_CHECK_EQUAL(ocr["pageLayout"].toString().toStdString(), "single-column");
    BOOST_CHECK_EQUAL(proj["exportFormats"].toArray().size(), 4);

    const QJsonObject pdf = proj["pdf"].toObject();
    BOOST_CHECK_EQUAL(pdf["colorCompression"].toString().toStdString(), "jpeg2000");
    BOOST_CHECK_EQUAL(pdf["colorQuality"].toInt(), 72);
    BOOST_CHECK_EQUAL(pdf["backgroundScale"].toInt(), 3);
    BOOST_CHECK_EQUAL(pdf["paletteCompression"].toString().toStdString(), "jpeg");
    BOOST_CHECK_EQUAL(pdf["paletteQuality"].toInt(), 64);
    BOOST_CHECK_EQUAL(pdf["bitonalCompression"].toString().toStdString(), "ccitt-g4");
    BOOST_CHECK_EQUAL(pdf["pdfA"].toBool(), false);
    BOOST_CHECK_EQUAL(pdf["textLayer"].toBool(), false);

    const QJsonObject tc = proj["tiffCompression"].toObject();
    BOOST_CHECK_EQUAL(tc["bw"].toString().toStdString(), "deflate");
    BOOST_CHECK_EQUAL(tc["color"].toString().toStdString(), "jpeg");
    BOOST_CHECK_EQUAL(tc["jpegQuality"].toInt(), 77);
    BOOST_CHECK_EQUAL(tc["palette"].toString().toStdString(), "lzma");

    BOOST_CHECK_EQUAL(proj["blackOnWhiteDetection"].toBool(), false);
    BOOST_CHECK_EQUAL(proj["blackOnWhiteAtOutput"].toBool(), false);

    const QJsonObject oso = proj["outputSizeOptions"].toObject();
    BOOST_CHECK_EQUAL(oso["ownTargetSize"].toBool(), true);
    BOOST_CHECK_CLOSE(oso["targetSizeMM"].toObject().value("width").toDouble(), 148.5, 1e-4);
    BOOST_CHECK_CLOSE(oso["targetSizeMM"].toObject().value("height").toDouble(), 210.0, 1e-4);
    BOOST_CHECK_EQUAL(oso["maxEnlargePercent"].toInt(), 220);
    BOOST_CHECK_EQUAL(oso["minReducePercent"].toInt(), 40);

    const QJsonObject pd = proj["pageDetection"].toObject();
    BOOST_CHECK_CLOSE(pd["boxMM"].toObject().value("width").toDouble(), 140.0, 1e-4);
    BOOST_CHECK_CLOSE(pd["boxMM"].toObject().value("height").toDouble(), 205.5, 1e-4);
    BOOST_CHECK_CLOSE(pd["tolerance"].toDouble(), 0.25, 1e-4);

    const QJsonObject def = info["defaults"].toObject();
    BOOST_CHECK_EQUAL(def["fixOrientation"].toObject().value("rotation").toInt(), 90);
    BOOST_CHECK_EQUAL(def["pageSplit"].toObject().value("layoutType").toString().toStdString(), "single-uncut");
    BOOST_CHECK_EQUAL(def["pageSplit"].toObject().value("detectionMethod").toString().toStdString(), "edges");
    BOOST_CHECK_EQUAL(def["deskew"].toObject().value("mode").toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(def["deskew"].toObject().value("angleDeg").toDouble(), 1.25, 1e-4);
    BOOST_CHECK_EQUAL(def["deskew"].toObject().value("obliqueMode").toString().toStdString(), "manual");
    BOOST_CHECK_EQUAL(def["deskew"].toObject().value("detection").toString().toStdString(), "top-edge");
    const QJsonObject defSc = def["selectContent"].toObject();
    BOOST_CHECK_EQUAL(defSc["mode"].toString().toStdString(), "manual");
    BOOST_CHECK_EQUAL(defSc["pageDetectionMode"].toString().toStdString(), "auto");
    BOOST_CHECK_CLOSE(defSc["pageRectSize"].toObject().value("width").toDouble(), 180.0, 1e-4);
    BOOST_CHECK_CLOSE(defSc["pageRectSize"].toObject().value("height").toDouble(), 260.5, 1e-4);
    BOOST_CHECK_EQUAL(defSc["fineTuneCorners"].toBool(), true);
    BOOST_CHECK_EQUAL(defSc["detectionOptions"].toObject().value("fillFactor").toInt(), 75);
    BOOST_CHECK_EQUAL(defSc["detectionOptions"].toObject().value("borderTolerance").toInt(), 20);
    BOOST_CHECK_EQUAL(defSc["detectionOptions"].toObject().value("ignorePageBox").toBool(), true);
    const QJsonObject mg = def["margins"].toObject();
    BOOST_CHECK_CLOSE(mg["top"].toDouble(), 11.5, 1e-4);
    BOOST_CHECK_CLOSE(mg["bottom"].toDouble(), 12.5, 1e-4);
    BOOST_CHECK_CLOSE(mg["left"].toDouble(), 8.0, 1e-4);
    BOOST_CHECK_CLOSE(mg["right"].toDouble(), 9.0, 1e-4);
    BOOST_CHECK_EQUAL(mg["autoMargins"].toBool(), true);
    BOOST_CHECK_EQUAL(mg["alignment"].toObject().value("vertical").toString().toStdString(), "top");
    BOOST_CHECK_EQUAL(mg["alignment"].toObject().value("horizontal").toString().toStdString(), "left");
    BOOST_CHECK_EQUAL(mg["alignment"].toObject().value("null").toBool(), false);
    BOOST_CHECK_EQUAL(mg["alignment"].toObject().value("scaleToFit").toBool(), true);
    const QJsonObject op = def["output"].toObject();
    BOOST_CHECK_EQUAL(op["dpi"].toInt(), 400);
    BOOST_CHECK_EQUAL(op["dpiY"].toInt(), 450);
    BOOST_CHECK_EQUAL(op["colorMode"].toString().toStdString(), "mixed");
    BOOST_CHECK_EQUAL(op["binarizationMethod"].toString().toStdString(), "sauvola");
    BOOST_CHECK_EQUAL(op["thresholdAdjustment"].toInt(), -7);
    BOOST_CHECK_CLOSE(op["despeckleLevel"].toDouble(), 1.0, 1e-4);
    BOOST_CHECK_EQUAL(op["dewarpingMode"].toString().toStdString(), "marginal");
    BOOST_CHECK_EQUAL(op["fillOffcut"].toBool(), false);
    BOOST_CHECK_EQUAL(op["fillOutsidePageBox"].toBool(), true);
    BOOST_CHECK_EQUAL(op["fillMargins"].toBool(), false);
    BOOST_CHECK_EQUAL(op["fillingColor"].toString().toStdString(), "black");
    BOOST_CHECK_EQUAL(op["normalizeIlluminationBW"].toBool(), true);
    BOOST_CHECK_EQUAL(op["normalizeIlluminationColor"].toBool(), true);
    BOOST_CHECK_EQUAL(op["grayscaleOutput"].toBool(), true);
    BOOST_CHECK_EQUAL(op["dewarpingPostDeskew"].toBool(), false);
    BOOST_CHECK_EQUAL(op["dewarpingEvenOutLetterWidths"].toBool(), true);
    BOOST_CHECK_CLOSE(op["depthPerception"].toDouble(), 1.5, 1e-4);
    BOOST_CHECK(!op.contains(QStringLiteral("blackOnWhite")));
    const QJsonObject defPs = op["pictureShape"].toObject();
    BOOST_CHECK_EQUAL(defPs["shape"].toString().toStdString(), "rectangular");
    BOOST_CHECK_EQUAL(defPs["sensitivity"].toInt(), 72);
    BOOST_CHECK_EQUAL(defPs["higherSearchSensitivity"].toBool(), true);
    const QJsonObject defSp = op["splitting"].toObject();
    BOOST_CHECK_EQUAL(defSp["splitOutput"].toBool(), true);
    BOOST_CHECK_EQUAL(defSp["mode"].toString().toStdString(), "color");
    BOOST_CHECK_EQUAL(defSp["originalBackground"].toBool(), true);
    const QJsonObject defPa = op["photoAdjustments"].toObject();
    BOOST_CHECK_EQUAL(defPa["temperature"].toInt(), 15);
    BOOST_CHECK_EQUAL(defPa["tint"].toInt(), -20);
    BOOST_CHECK_CLOSE(defPa["exposure"].toDouble(), 0.75, 1e-4);
    BOOST_CHECK_EQUAL(defPa["contrast"].toInt(), 25);
    BOOST_CHECK_EQUAL(defPa["highlights"].toInt(), -30);
    BOOST_CHECK_EQUAL(defPa["shadows"].toInt(), 40);
    BOOST_CHECK_EQUAL(defPa["whites"].toInt(), -10);
    BOOST_CHECK_EQUAL(defPa["blacks"].toInt(), 12);
    BOOST_CHECK_EQUAL(defPa["keepWhite"].toBool(), true);
    const QJsonObject defWiener = op["wiener"].toObject();
    BOOST_CHECK_CLOSE(defWiener["coef"].toDouble(), 0.45, 1e-4);
    BOOST_CHECK_EQUAL(defWiener["windowSize"].toInt(), 9);
    const QJsonObject defSubBg = op["subtractBackground"].toObject();
    BOOST_CHECK_CLOSE(defSubBg["coef"].toDouble(), 0.6, 1e-4);
    BOOST_CHECK_EQUAL(defSubBg["radius"].toInt(), 80);
    BOOST_CHECK_EQUAL(defSubBg["white"].toBool(), true);
    const QJsonObject defChroma = op["chromaDenoise"].toObject();
    BOOST_CHECK_EQUAL(defChroma["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(defChroma["radius"].toInt(), 6);
    BOOST_CHECK_EQUAL(defChroma["grayLimit"].toInt(), 32);
    const QJsonObject defKnn = op["knn"].toObject();
    BOOST_CHECK_CLOSE(defKnn["coef"].toDouble(), 0.35, 1e-4);
    BOOST_CHECK_EQUAL(defKnn["radius"].toInt(), 11);
    const QJsonObject defSharpen = op["sharpen"].toObject();
    BOOST_CHECK_CLOSE(defSharpen["coef"].toDouble(), 1.25, 1e-4);
    BOOST_CHECK_EQUAL(defSharpen["radius"].toInt(), 4);
    const QJsonObject defPost = op["posterization"].toObject();
    BOOST_CHECK_EQUAL(defPost["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(defPost["level"].toInt(), 12);
    BOOST_CHECK_EQUAL(defPost["normalizationEnabled"].toBool(), true);
    BOOST_CHECK_EQUAL(defPost["forceBlackAndWhite"].toBool(), false);
    BOOST_CHECK_EQUAL(op["savitzkyGolaySmoothing"].toBool(), false);
    BOOST_CHECK_EQUAL(op["morphologicalSmoothing"].toBool(), false);
    BOOST_CHECK_CLOSE(op["methodCoef"].toDouble(), 0.55, 1e-4);
    BOOST_CHECK_EQUAL(op["methodWindowSize"].toInt(), 120);
    BOOST_CHECK_EQUAL(op["lowerBound"].toInt(), 15);
    BOOST_CHECK_EQUAL(op["upperBound"].toInt(), 240);
    BOOST_CHECK_CLOSE(op["coloredDimming"].toDouble(), 0.75, 1e-4);
    const QJsonObject defCs = op["colorSegmenter"].toObject();
    BOOST_CHECK_EQUAL(defCs["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(defCs["noiseReduction"].toInt(), 15);
    BOOST_CHECK_EQUAL(defCs["redThresholdAdjustment"].toInt(), -12);
    BOOST_CHECK_EQUAL(defCs["greenThresholdAdjustment"].toInt(), 18);
    BOOST_CHECK_EQUAL(defCs["blueThresholdAdjustment"].toInt(), -24);
    BOOST_CHECK_EQUAL(defCs["posterize"].toBool(), true);
    BOOST_CHECK_EQUAL(defCs["kmeans"].toBool(), true);
    BOOST_CHECK_EQUAL(defCs["kmeansColors"].toInt(), 9);
    BOOST_CHECK_EQUAL(defCs["kmeansBlackFixed"].toBool(), false);

    QJsonObject roundtrip;
    roundtrip["schemaVersion"] = 1;
    roundtrip["project"] = proj;
    roundtrip["defaults"] = def;
    ProjectEditApplier::Document reparsed;
    QString parseErr;
    BOOST_CHECK_MESSAGE(ProjectEditApplier::parse(QJsonDocument(roundtrip).toJson(), &reparsed, &parseErr),
                        parseErr.toStdString());
  }

  // Test B: imageEdits <-> images & edits <-> pages roundtrip (+ imageEdits layout/half-removal before edits)
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString inputDir = dir.filePath("book_b");
    BOOST_REQUIRE(QDir().mkpath(inputDir));
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p2.png"), 300).imageInfo().empty());
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p3.png"), 300).imageInfo().empty());

    const QByteArray applyJson = R"json({
      "schemaVersion": 1,
      "imageEdits": [
        {
          "images": "1",
          "dpi": { "horizontal": 350, "vertical": 400 },
          "fixOrientation": {
            "rotation": 90,
            "trim": { "enabled": true, "left": 10, "top": 12, "right": 14, "bottom": 16 }
          },
          "pageSplit": {
            "layoutType": "page-plus-offcut",
            "detectionMethod": "edges",
            "mode": "manual",
            "splitLines": [
              { "p1": { "x": 0.1, "y": 0.0 }, "p2": { "x": 0.1, "y": 1.0 } },
              { "p1": { "x": 0.9, "y": 0.0 }, "p2": { "x": 0.9, "y": 1.0 } }
            ]
          }
        },
        {
          "images": "2",
          "dpi": 400,
          "pageSplit": {
            "layoutType": "two-pages",
            "mode": "manual",
            "splitLines": [0.5]
          }
        },
        {
          "images": "3",
          "pageSplit": {
            "layoutType": "two-pages",
            "mode": "manual",
            "splitLines": [0.5]
          },
          "leftHalfRemoved": true
        }
      ],
      "edits": [
        {
          "pages": "1",
          "deskew": {
            "mode": "manual",
            "angleDeg": -2.5,
            "obliqueMode": "manual",
            "obliqueDeg": 1.5,
            "detection": "top-edge"
          },
          "selectContent": {
            "mode": "manual",
            "contentBox": { "x": 0.15, "y": 0.2, "w": 0.7, "h": 0.6 },
            "pageDetectionMode": "manual",
            "pageRect": { "x": 0.05, "y": 0.05, "w": 0.9, "h": 0.9 },
            "fineTuneCorners": true,
            "detectionOptions": { "fillFactor": 80, "borderTolerance": 15, "ignorePageBox": true }
          },
          "margins": {
            "top": 12.0,
            "bottom": 14.0,
            "left": 9.0,
            "right": 11.0,
            "autoMargins": false,
            "alignment": { "vertical": "bottom", "horizontal": "right", "null": false, "scaleToFit": true }
          },
          "output": {
            "dpi": 350,
            "dpiY": 400,
            "colorMode": "color-grayscale",
            "binarizationMethod": "wolf",
            "thresholdAdjustment": 8,
            "despeckleLevel": 2.0,
            "dewarpingMode": "trapezoid",
            "fillOffcut": false,
            "fillOutsidePageBox": true,
            "fillMargins": false,
            "fillingColor": "white",
            "normalizeIlluminationBW": true,
            "normalizeIlluminationColor": true,
            "grayscaleOutput": true,
            "dewarpingPostDeskew": false,
            "dewarpingEvenOutLetterWidths": true,
            "depthPerception": 2.5,
            "blackOnWhite": false,
            "pictureShape": { "shape": "off", "sensitivity": 35, "higherSearchSensitivity": true },
            "splitting": { "splitOutput": true, "mode": "color", "originalBackground": true },
            "photoAdjustments": {
              "temperature": -25,
              "tint": 18,
              "exposure": -1.25,
              "contrast": -15,
              "highlights": 35,
              "shadows": -45,
              "whites": 20,
              "blacks": -30,
              "keepWhite": true
            },
            "wiener": { "coef": 0.75, "windowSize": 15 },
            "subtractBackground": { "coef": 0.4, "radius": 120, "white": true },
            "chromaDenoise": { "enabled": true, "radius": 8, "grayLimit": 45 },
            "knn": { "coef": 0.85, "radius": 14 },
            "sharpen": { "coef": 2.1, "radius": 7 },
            "posterization": { "enabled": true, "level": 24, "normalizationEnabled": true, "forceBlackAndWhite": false },
            "savitzkyGolaySmoothing": false,
            "morphologicalSmoothing": false,
            "methodCoef": 0.42,
            "methodWindowSize": 85,
            "lowerBound": 20,
            "upperBound": 235,
            "coloredDimming": -0.5,
            "colorSegmenter": {
              "enabled": true,
              "noiseReduction": 22,
              "redThresholdAdjustment": 10,
              "greenThresholdAdjustment": -15,
              "blueThresholdAdjustment": 30,
              "posterize": true,
              "kmeans": true,
              "kmeansColors": 4,
              "kmeansBlackFixed": false
            }
          }
        },
        {
          "pages": "p2.png:R",
          "deskew": { "obliqueMode": "manual", "obliqueDeg": -1.0 }
        },
        {
          "pages": "p3.png:R",
          "deskew": { "obliqueMode": "manual", "obliqueDeg": 2.0 }
        }
      ]
    })json";

    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = applyJson;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    const QString projectFile = inputDir + QStringLiteral("/book_b.ScanTailor");
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

    const QJsonArray images = info["images"].toArray();
    BOOST_REQUIRE_EQUAL(images.size(), 3);
    const QJsonObject img0 = images[0].toObject();
    BOOST_CHECK_EQUAL(img0["dpi"].toObject().value("horizontal").toInt(), 350);
    BOOST_CHECK_EQUAL(img0["dpi"].toObject().value("vertical").toInt(), 400);
    BOOST_CHECK_EQUAL(img0["leftHalfRemoved"].toBool(), false);
    BOOST_CHECK_EQUAL(img0["rightHalfRemoved"].toBool(), false);
    BOOST_CHECK_EQUAL(img0["fixOrientation"].toObject().value("rotation").toInt(), 90);
    const QJsonObject trim0 = img0["fixOrientation"].toObject().value("trim").toObject();
    BOOST_CHECK_EQUAL(trim0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(trim0["left"].toInt(), 10);
    BOOST_CHECK_EQUAL(trim0["top"].toInt(), 12);
    BOOST_CHECK_EQUAL(trim0["right"].toInt(), 14);
    BOOST_CHECK_EQUAL(trim0["bottom"].toInt(), 16);
    const QJsonObject ps0 = img0["pageSplit"].toObject();
    BOOST_CHECK_EQUAL(ps0["layoutType"].toString().toStdString(), "page-plus-offcut");
    BOOST_CHECK_EQUAL(ps0["detectionMethod"].toString().toStdString(), "edges");
    BOOST_CHECK_EQUAL(ps0["mode"].toString().toStdString(), "manual");
    BOOST_REQUIRE_EQUAL(ps0["splitLines"].toArray().size(), 2);
    BOOST_CHECK_CLOSE(ps0["splitLines"].toArray()[0].toObject().value("p1").toObject().value("x").toDouble(), 0.1,
                      1e-3);
    BOOST_CHECK_CLOSE(ps0["splitLines"].toArray()[1].toObject().value("p1").toObject().value("x").toDouble(), 0.9,
                      1e-3);

    BOOST_CHECK_EQUAL(images[1].toObject().value("dpi").toObject().value("horizontal").toInt(), 400);
    BOOST_CHECK_EQUAL(images[1].toObject().value("dpi").toObject().value("vertical").toInt(), 400);
    BOOST_CHECK_EQUAL(images[2].toObject().value("leftHalfRemoved").toBool(), true);
    BOOST_CHECK_EQUAL(images[2].toObject().value("rightHalfRemoved").toBool(), false);

    const QJsonArray pages = info["pages"].toArray();
    // Image 1 -> 1 page, Image 2 -> 2 pages, Image 3 -> 1 page (leftHalfRemoved) => 4 pages total.
    BOOST_REQUIRE_EQUAL(pages.size(), 4);
    const QJsonObject page0 = pages[0].toObject();
    const QJsonObject dk0 = page0["deskew"].toObject();
    BOOST_CHECK_EQUAL(dk0["mode"].toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(dk0["angleDeg"].toDouble(), -2.5, 1e-4);
    BOOST_CHECK_EQUAL(dk0["obliqueMode"].toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(dk0["obliqueDeg"].toDouble(), 1.5, 1e-4);
    BOOST_CHECK_EQUAL(dk0["detection"].toString().toStdString(), "top-edge");

    const QJsonObject sc0 = page0["selectContent"].toObject();
    BOOST_CHECK_EQUAL(sc0["mode"].toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(sc0["contentBox"].toObject().value("x").toDouble(), 0.15, 1e-4);
    BOOST_CHECK_CLOSE(sc0["contentBox"].toObject().value("y").toDouble(), 0.2, 1e-4);
    BOOST_CHECK_CLOSE(sc0["contentBox"].toObject().value("w").toDouble(), 0.7, 1e-4);
    BOOST_CHECK_CLOSE(sc0["contentBox"].toObject().value("h").toDouble(), 0.6, 1e-4);
    BOOST_CHECK_EQUAL(sc0["pageDetectionMode"].toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(sc0["pageRect"].toObject().value("x").toDouble(), 0.05, 1e-4);
    BOOST_CHECK_CLOSE(sc0["pageRect"].toObject().value("y").toDouble(), 0.05, 1e-4);
    BOOST_CHECK_CLOSE(sc0["pageRect"].toObject().value("w").toDouble(), 0.9, 1e-4);
    BOOST_CHECK_CLOSE(sc0["pageRect"].toObject().value("h").toDouble(), 0.9, 1e-4);
    BOOST_CHECK_EQUAL(sc0["fineTuneCorners"].toBool(), true);
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("fillFactor").toInt(), 80);
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("borderTolerance").toInt(), 15);
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("ignorePageBox").toBool(), true);

    const QJsonObject mg0 = page0["margins"].toObject();
    BOOST_CHECK_CLOSE(mg0["top"].toDouble(), 12.0, 1e-4);
    BOOST_CHECK_CLOSE(mg0["bottom"].toDouble(), 14.0, 1e-4);
    BOOST_CHECK_CLOSE(mg0["left"].toDouble(), 9.0, 1e-4);
    BOOST_CHECK_CLOSE(mg0["right"].toDouble(), 11.0, 1e-4);
    BOOST_CHECK_EQUAL(mg0["autoMargins"].toBool(), false);
    BOOST_CHECK_EQUAL(mg0["alignment"].toObject().value("vertical").toString().toStdString(), "bottom");
    BOOST_CHECK_EQUAL(mg0["alignment"].toObject().value("horizontal").toString().toStdString(), "right");
    BOOST_CHECK_EQUAL(mg0["alignment"].toObject().value("null").toBool(), false);
    BOOST_CHECK_EQUAL(mg0["alignment"].toObject().value("scaleToFit").toBool(), true);

    const QJsonObject op0 = page0["output"].toObject();
    BOOST_CHECK_EQUAL(op0["dpi"].toInt(), 350);
    BOOST_CHECK_EQUAL(op0["dpiY"].toInt(), 400);
    BOOST_CHECK_EQUAL(op0["colorMode"].toString().toStdString(), "color-grayscale");
    BOOST_CHECK_EQUAL(op0["binarizationMethod"].toString().toStdString(), "wolf");
    BOOST_CHECK_EQUAL(op0["thresholdAdjustment"].toInt(), 8);
    BOOST_CHECK_CLOSE(op0["despeckleLevel"].toDouble(), 2.0, 1e-4);
    BOOST_CHECK_EQUAL(op0["dewarpingMode"].toString().toStdString(), "trapezoid");
    BOOST_CHECK_EQUAL(op0["fillOffcut"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["fillOutsidePageBox"].toBool(), true);
    BOOST_CHECK_EQUAL(op0["fillMargins"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["fillingColor"].toString().toStdString(), "white");
    BOOST_CHECK_EQUAL(op0["normalizeIlluminationBW"].toBool(), true);
    BOOST_CHECK_EQUAL(op0["normalizeIlluminationColor"].toBool(), true);
    BOOST_CHECK_EQUAL(op0["grayscaleOutput"].toBool(), true);
    BOOST_CHECK_EQUAL(op0["dewarpingPostDeskew"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["dewarpingEvenOutLetterWidths"].toBool(), true);
    BOOST_CHECK_CLOSE(op0["depthPerception"].toDouble(), 2.5, 1e-4);
    BOOST_CHECK_EQUAL(op0["blackOnWhite"].toBool(), false);
    const QJsonObject psOut0 = op0["pictureShape"].toObject();
    BOOST_CHECK_EQUAL(psOut0["shape"].toString().toStdString(), "off");
    BOOST_CHECK_EQUAL(psOut0["sensitivity"].toInt(), 35);
    BOOST_CHECK_EQUAL(psOut0["higherSearchSensitivity"].toBool(), true);
    const QJsonObject spOut0 = op0["splitting"].toObject();
    BOOST_CHECK_EQUAL(spOut0["splitOutput"].toBool(), true);
    BOOST_CHECK_EQUAL(spOut0["mode"].toString().toStdString(), "color");
    BOOST_CHECK_EQUAL(spOut0["originalBackground"].toBool(), true);
    const QJsonObject paOut0 = op0["photoAdjustments"].toObject();
    BOOST_CHECK_EQUAL(paOut0["temperature"].toInt(), -25);
    BOOST_CHECK_EQUAL(paOut0["tint"].toInt(), 18);
    BOOST_CHECK_CLOSE(paOut0["exposure"].toDouble(), -1.25, 1e-4);
    BOOST_CHECK_EQUAL(paOut0["contrast"].toInt(), -15);
    BOOST_CHECK_EQUAL(paOut0["highlights"].toInt(), 35);
    BOOST_CHECK_EQUAL(paOut0["shadows"].toInt(), -45);
    BOOST_CHECK_EQUAL(paOut0["whites"].toInt(), 20);
    BOOST_CHECK_EQUAL(paOut0["blacks"].toInt(), -30);
    BOOST_CHECK_EQUAL(paOut0["keepWhite"].toBool(), true);
    const QJsonObject wienerOut0 = op0["wiener"].toObject();
    BOOST_CHECK_CLOSE(wienerOut0["coef"].toDouble(), 0.75, 1e-4);
    BOOST_CHECK_EQUAL(wienerOut0["windowSize"].toInt(), 15);
    const QJsonObject subBgOut0 = op0["subtractBackground"].toObject();
    BOOST_CHECK_CLOSE(subBgOut0["coef"].toDouble(), 0.4, 1e-4);
    BOOST_CHECK_EQUAL(subBgOut0["radius"].toInt(), 120);
    BOOST_CHECK_EQUAL(subBgOut0["white"].toBool(), true);
    const QJsonObject chromaOut0 = op0["chromaDenoise"].toObject();
    BOOST_CHECK_EQUAL(chromaOut0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(chromaOut0["radius"].toInt(), 8);
    BOOST_CHECK_EQUAL(chromaOut0["grayLimit"].toInt(), 45);
    const QJsonObject knnOut0 = op0["knn"].toObject();
    BOOST_CHECK_CLOSE(knnOut0["coef"].toDouble(), 0.85, 1e-4);
    BOOST_CHECK_EQUAL(knnOut0["radius"].toInt(), 14);
    const QJsonObject sharpenOut0 = op0["sharpen"].toObject();
    BOOST_CHECK_CLOSE(sharpenOut0["coef"].toDouble(), 2.1, 1e-4);
    BOOST_CHECK_EQUAL(sharpenOut0["radius"].toInt(), 7);
    const QJsonObject postOut0 = op0["posterization"].toObject();
    BOOST_CHECK_EQUAL(postOut0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(postOut0["level"].toInt(), 24);
    BOOST_CHECK_EQUAL(postOut0["normalizationEnabled"].toBool(), true);
    BOOST_CHECK_EQUAL(postOut0["forceBlackAndWhite"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["savitzkyGolaySmoothing"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["morphologicalSmoothing"].toBool(), false);
    BOOST_CHECK_CLOSE(op0["methodCoef"].toDouble(), 0.42, 1e-4);
    BOOST_CHECK_EQUAL(op0["methodWindowSize"].toInt(), 85);
    BOOST_CHECK_EQUAL(op0["lowerBound"].toInt(), 20);
    BOOST_CHECK_EQUAL(op0["upperBound"].toInt(), 235);
    BOOST_CHECK_CLOSE(op0["coloredDimming"].toDouble(), -0.5, 1e-4);
    const QJsonObject csOut0 = op0["colorSegmenter"].toObject();
    BOOST_CHECK_EQUAL(csOut0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(csOut0["noiseReduction"].toInt(), 22);
    BOOST_CHECK_EQUAL(csOut0["redThresholdAdjustment"].toInt(), 10);
    BOOST_CHECK_EQUAL(csOut0["greenThresholdAdjustment"].toInt(), -15);
    BOOST_CHECK_EQUAL(csOut0["blueThresholdAdjustment"].toInt(), 30);
    BOOST_CHECK_EQUAL(csOut0["posterize"].toBool(), true);
    BOOST_CHECK_EQUAL(csOut0["kmeans"].toBool(), true);
    BOOST_CHECK_EQUAL(csOut0["kmeansColors"].toInt(), 4);
    BOOST_CHECK_EQUAL(csOut0["kmeansBlackFixed"].toBool(), false);

    // Verify 2:R and 3:R oblique patches preserved from imageEdits -> edits resolution
    const QJsonObject page2Right = pages[2].toObject();
    BOOST_CHECK_EQUAL(page2Right["subPage"].toString().toStdString(), "right");
    BOOST_CHECK_EQUAL(page2Right["deskew"].toObject().value("obliqueMode").toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(page2Right["deskew"].toObject().value("obliqueDeg").toDouble(), -1.0, 1e-4);

    const QJsonObject page3Right = pages[3].toObject();
    BOOST_CHECK_EQUAL(page3Right["subPage"].toString().toStdString(), "right");
    BOOST_CHECK_CLOSE(page3Right["deskew"].toObject().value("obliqueDeg").toDouble(), 2.0, 1e-4);

    // Strip explicit read-only allowlist from images[0] (dpi is now writable!) and pages[0], and re-parse
    QJsonObject imageEdit0 = img0;
    for (const QString& roKey :
         {QStringLiteral("file"), QStringLiteral("page"), QStringLiteral("imageIndex"), QStringLiteral("dpiSource")}) {
      imageEdit0.remove(roKey);
    }
    imageEdit0["images"] = QStringLiteral("1");

    QJsonObject pageEdit0 = page0;
    for (const QString& roKey : {QStringLiteral("file"), QStringLiteral("page"), QStringLiteral("subPage"),
                                 QStringLiteral("dpi"), QStringLiteral("dpiSource"), QStringLiteral("colorMode"),
                                 QStringLiteral("outputFile"), QStringLiteral("pageIndex")}) {
      pageEdit0.remove(roKey);
    }
    QJsonObject scEdit0 = pageEdit0["selectContent"].toObject();
    scEdit0.remove(QStringLiteral("widthMM"));
    scEdit0.remove(QStringLiteral("heightMM"));
    pageEdit0["selectContent"] = scEdit0;
    pageEdit0["pages"] = QStringLiteral("1");

    QJsonObject roundtrip;
    roundtrip["schemaVersion"] = 1;
    roundtrip["imageEdits"] = QJsonArray{imageEdit0};
    roundtrip["edits"] = QJsonArray{pageEdit0};
    ProjectEditApplier::Document reparsed;
    QString parseErr;
    BOOST_CHECK_MESSAGE(ProjectEditApplier::parse(QJsonDocument(roundtrip).toJson(), &reparsed, &parseErr),
                        parseErr.toStdString());
  }
}

BOOST_AUTO_TEST_CASE(apply_p1b_validation_and_partial_patches) {
  // 1. Parse-time validation errors
  for (
      const QByteArray& badJson : {
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","leftHalfRemoved":true,"rightHalfRemoved":true}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":71}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":300.5}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":{"horizontal":300}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":{"horizontal":300,"vertical":70}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":{"horizontal":300,"vertical":300,"extra":1}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","fixOrientation":{"trim":{"left":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","fixOrientation":{"trim":{"top":1.5}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","fixOrientation":{"trim":{"unknown":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"fixOrientation":{"trim":{"enabled":true}}}} )json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"pageSplit":{"detectionMethod":"invalid"}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageDetectionMode":"invalid"}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageDetectionMode":"auto","pageRect":{"x":0.1,"y":0.1,"w":0.8,"h":0.8}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageDetectionMode":"disabled","pageRect":{"x":0.1,"y":0.1,"w":0.8,"h":0.8}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRect":{"x":0.1,"y":0.1,"w":0.8,"h":0.8}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageRect":{"x":-0.1,"y":0.1,"w":0.8,"h":0.8}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"fillFactor":29}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"fillFactor":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"borderTolerance":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"borderTolerance":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"ignorePageBox":"yes"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"fillingColor":"red"}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"depthPerception":0.99}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"depthPerception":3.01}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"blackOnWhite":false}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"blackOnWhite":1}}]})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  // 2. Session-level checks: single-page half-removal error, half-removal toggle, partial trim/detectionOptions,
  // implicit manual pageDetectionMode for pageRect, and blackOnWhiteSetManually.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p2.png"), 300).imageInfo().empty());

  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "imageEdits": [
        {
          "images": "1",
          "fixOrientation": { "trim": { "enabled": true, "left": 10 } },
          "pageSplit": { "layoutType": "single-uncut" }
        },
        {
          "images": "2",
          "pageSplit": { "layoutType": "two-pages", "mode": "manual", "splitLines": [0.5] },
          "leftHalfRemoved": true
        }
      ],
      "edits": [
        {
          "pages": "1",
          "selectContent": {
            "pageRect": { "x": 0.1, "y": 0.1, "w": 0.8, "h": 0.8 },
            "detectionOptions": { "fillFactor": 82 }
          },
          "output": { "blackOnWhite": false }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  // Cannot remove half of a single-page image
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "imageEdits": [{ "images": "1", "leftHalfRemoved": true }]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(err.contains(QStringLiteral("cannot remove half of single-page image")));
  }

  // Partial patch on trim & detectionOptions, plus switching leftHalfRemoved -> rightHalfRemoved
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "imageEdits": [
        { "images": "1", "fixOrientation": { "trim": { "top": 20 } } },
        { "images": "2", "leftHalfRemoved": false, "rightHalfRemoved": true }
      ],
      "edits": [
        { "pages": "1", "selectContent": { "detectionOptions": { "ignorePageBox": true } } }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  // Verify via --project-info and ProjectSession
  {
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

    const QJsonArray images = info["images"].toArray();
    BOOST_REQUIRE_EQUAL(images.size(), 2);
    const QJsonObject trim0 = images[0].toObject().value("fixOrientation").toObject().value("trim").toObject();
    BOOST_CHECK_EQUAL(trim0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(trim0["left"].toInt(), 10);
    BOOST_CHECK_EQUAL(trim0["top"].toInt(), 20);
    BOOST_CHECK_EQUAL(images[1].toObject().value("leftHalfRemoved").toBool(), false);
    BOOST_CHECK_EQUAL(images[1].toObject().value("rightHalfRemoved").toBool(), true);

    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 2);
    const QJsonObject sc0 = pages[0].toObject().value("selectContent").toObject();
    BOOST_CHECK_EQUAL(sc0["pageDetectionMode"].toString().toStdString(), "manual");
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("fillFactor").toInt(), 82);
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("ignorePageBox").toBool(), true);
    BOOST_CHECK_EQUAL(pages[1].toObject().value("subPage").toString().toStdString(), "left");

    const ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
    BOOST_REQUIRE(read.reader);
    const ProjectSession session = ProjectSession::load(*read.reader, ProjectProfile());
    const PageId p1Id(ImageId(inputDir + QStringLiteral("/p1.png")), PageId::SINGLE_PAGE);
    BOOST_CHECK_EQUAL(session.stages->outputFilter()->settings()->getParams(p1Id).isBlackOnWhite(), false);
    BOOST_CHECK_EQUAL(
        session.stages->outputFilter()->settings()->getOutputProcessingParams(p1Id).isBlackOnWhiteSetManually(), true);
  }
}

BOOST_AUTO_TEST_CASE(apply_p2a_validation_and_partial_patches) {
  // 1. Parse-time validation errors for P2-A fields
  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"defaults":{"deskew":{"detection":"invalid"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","deskew":{"detection":"bottom-edge"}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","deskew":{"detection":1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":"free"}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"shape":"circle"}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"sensitivity":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"sensitivity":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"sensitivity":50.5}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"higherSearchSensitivity":"yes"}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"output":{"pictureShape":{"shape":"free","extra":1}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"splitting":true}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"splitting":{"mode":"gray"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"splitting":{"splitOutput":1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"splitting":{"originalBackground":"no"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"splitting":{"unknownKey":false}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":[]}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"temperature":-101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"temperature":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"temperature":1.5}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"tint":-101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"contrast":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"highlights":-101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"shadows":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"whites":-101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"blacks":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"exposure":2.01}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"exposure":-2.01}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"keepWhite":1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"photoAdjustments":{"saturation":10}}}})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  // 2. Partial patching & preservation of deskew.detection, pictureShape, splitting, and photoAdjustments
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book_p2a");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  const QString projectFile = inputDir + QStringLiteral("/book_p2a.ScanTailor");

  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "deskew": { "detection": "top-edge" },
        "output": {
          "photoAdjustments": { "temperature": 12, "exposure": 0.5, "keepWhite": true }
        }
      },
      "edits": [
        {
          "pages": "1",
          "deskew": { "detection": "top-edge" },
          "output": {
            "pictureShape": { "shape": "rectangular", "sensitivity": 80, "higherSearchSensitivity": true },
            "splitting": { "splitOutput": true, "mode": "color", "originalBackground": true },
            "photoAdjustments": { "temperature": 20, "tint": -10, "exposure": 0.5, "contrast": 15, "keepWhite": true }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  // Partial update: omit deskew.detection, patch subset of pictureShape/splitting/photoAdjustments
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "photoAdjustments": { "contrast": -20 }
        }
      },
      "edits": [
        {
          "pages": "1",
          "deskew": { "mode": "manual", "angleDeg": 1.0 },
          "output": {
            "pictureShape": { "sensitivity": 45 },
            "splitting": { "originalBackground": false },
            "photoAdjustments": { "contrast": -30, "shadows": 50 }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  QString infoOut;
  QString infoErr;
  QTextStream infoOutStream(&infoOut);
  QTextStream infoErrStream(&infoErr);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
  const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

  const QJsonObject def = info["defaults"].toObject();
  BOOST_CHECK_EQUAL(def["deskew"].toObject().value("detection").toString().toStdString(), "top-edge");
  const QJsonObject defPa = def["output"].toObject().value("photoAdjustments").toObject();
  BOOST_CHECK_EQUAL(defPa["temperature"].toInt(), 12);
  BOOST_CHECK_CLOSE(defPa["exposure"].toDouble(), 0.5, 1e-4);
  BOOST_CHECK_EQUAL(defPa["contrast"].toInt(), -20);
  BOOST_CHECK_EQUAL(defPa["keepWhite"].toBool(), true);

  const QJsonArray pages = info["pages"].toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 1);
  const QJsonObject page0 = pages[0].toObject();
  BOOST_CHECK_EQUAL(page0["deskew"].toObject().value("detection").toString().toStdString(), "top-edge");
  BOOST_CHECK_CLOSE(page0["deskew"].toObject().value("angleDeg").toDouble(), 1.0, 1e-4);

  const QJsonObject out0 = page0["output"].toObject();
  const QJsonObject ps0 = out0["pictureShape"].toObject();
  BOOST_CHECK_EQUAL(ps0["shape"].toString().toStdString(), "rectangular");
  BOOST_CHECK_EQUAL(ps0["sensitivity"].toInt(), 45);
  BOOST_CHECK_EQUAL(ps0["higherSearchSensitivity"].toBool(), true);

  const QJsonObject sp0 = out0["splitting"].toObject();
  BOOST_CHECK_EQUAL(sp0["splitOutput"].toBool(), true);
  BOOST_CHECK_EQUAL(sp0["mode"].toString().toStdString(), "color");
  BOOST_CHECK_EQUAL(sp0["originalBackground"].toBool(), false);

  const QJsonObject pa0 = out0["photoAdjustments"].toObject();
  BOOST_CHECK_EQUAL(pa0["temperature"].toInt(), 20);
  BOOST_CHECK_EQUAL(pa0["tint"].toInt(), -10);
  BOOST_CHECK_CLOSE(pa0["exposure"].toDouble(), 0.5, 1e-4);
  BOOST_CHECK_EQUAL(pa0["contrast"].toInt(), -30);
  BOOST_CHECK_EQUAL(pa0["shadows"].toInt(), 50);
  BOOST_CHECK_EQUAL(pa0["keepWhite"].toBool(), true);
}

BOOST_AUTO_TEST_CASE(apply_p2b_validation_and_partial_patches) {
  // 1. Parse-time validation errors for P2-B fields
  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"coef":-0.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"coef":1.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"windowSize":2}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"windowSize":100}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"windowSize":5.5}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"wiener":{"unknown":1}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":true}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"coef":-0.1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"coef":1.1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"radius":0}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"radius":301}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"white":1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"subtractBackground":{"extra":0}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":false}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"enabled":"yes"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"radius":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"radius":11}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"grayLimit":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"grayLimit":256}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"chromaDenoise":{"extra":1}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":[]}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":0.005}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":0.0099}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":-0.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":1.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"radius":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"radius":21}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"knn":{"unknown":true}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":0}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":{"coef":-0.1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":{"coef":3.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":{"radius":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":{"radius":11}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"sharpen":{"extra":1}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":"on"}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"enabled":1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"level":1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"level":256}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"level":4.5}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"normalizationEnabled":"no"}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"forceBlackAndWhite":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"posterization":{"unknown":true}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"savitzkyGolaySmoothing":1}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"morphologicalSmoothing":"false"}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"methodCoef":-1000.1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"methodCoef":1000.1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"methodWindowSize":2}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"methodWindowSize":10.5}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"lowerBound":-1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"lowerBound":256}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"upperBound":-1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"upperBound":256}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"coloredDimming":-1.01}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"coloredDimming":2.01}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":false}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"enabled":1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"noiseReduction":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"noiseReduction":1000}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"redThresholdAdjustment":-100}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"redThresholdAdjustment":100}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"greenThresholdAdjustment":-100}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"blueThresholdAdjustment":100}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"posterize":"yes"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"kmeans":1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"kmeansColors":1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"kmeansColors":17}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"kmeansBlackFixed":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"colorSegmenter":{"unknownKey":true}}}})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  for (const QByteArray& goodKnn : {
           QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":0.0}}}]})json"),
           QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":0.01}}}]})json"),
       }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(ProjectEditApplier::parse(goodKnn, &doc, &err), err.toStdString());
  }

  // 2. Partial patching & binarizationMethod switch with methodCoef/methodWindowSize
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book_p2b");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  const QString projectFile = inputDir + QStringLiteral("/book_p2b.ScanTailor");

  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "wiener": { "coef": 0.25, "windowSize": 7 },
          "posterization": { "enabled": true, "level": 10, "normalizationEnabled": true, "forceBlackAndWhite": false },
          "binarizationMethod": "sauvola",
          "methodCoef": 0.48,
          "methodWindowSize": 95,
          "colorSegmenter": { "enabled": true, "noiseReduction": 12, "kmeans": true, "kmeansColors": 8 }
        }
      },
      "edits": [
        {
          "pages": "1",
          "output": {
            "wiener": { "coef": 0.6, "windowSize": 11 },
            "subtractBackground": { "coef": 0.5, "radius": 100, "white": false },
            "chromaDenoise": { "enabled": true, "radius": 5, "grayLimit": 40 },
            "knn": { "coef": 0.4, "radius": 12 },
            "sharpen": { "coef": 1.5, "radius": 6 },
            "posterization": { "enabled": true, "level": 16, "normalizationEnabled": true, "forceBlackAndWhite": false },
            "savitzkyGolaySmoothing": false,
            "morphologicalSmoothing": true,
            "binarizationMethod": "sauvola",
            "methodCoef": 0.65,
            "methodWindowSize": 150,
            "lowerBound": 10,
            "upperBound": 245,
            "coloredDimming": 0.5,
            "colorSegmenter": {
              "enabled": true,
              "noiseReduction": 20,
              "redThresholdAdjustment": 15,
              "greenThresholdAdjustment": -10,
              "blueThresholdAdjustment": 5,
              "posterize": true,
              "kmeans": true,
              "kmeansColors": 10,
              "kmeansBlackFixed": false
            }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  // Partial update on defaults and page 1, including switching binarizationMethod -> wolf + methodCoef/methodWindowSize
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "wiener": { "windowSize": 13 },
          "colorSegmenter": { "kmeansColors": 5 }
        }
      },
      "edits": [
        {
          "pages": "1",
          "output": {
            "wiener": { "windowSize": 17 },
            "subtractBackground": { "white": true },
            "chromaDenoise": { "grayLimit": 60 },
            "knn": { "radius": 18 },
            "sharpen": { "coef": 2.5 },
            "posterization": { "level": 32 },
            "binarizationMethod": "wolf",
            "methodCoef": 0.77,
            "methodWindowSize": 64,
            "lowerBound": 18,
            "colorSegmenter": { "blueThresholdAdjustment": -33, "kmeansColors": 7 }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  {
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

    const QJsonObject defOut = info["defaults"].toObject().value("output").toObject();
    BOOST_CHECK_CLOSE(defOut["wiener"].toObject().value("coef").toDouble(), 0.25, 1e-4);
    BOOST_CHECK_EQUAL(defOut["wiener"].toObject().value("windowSize").toInt(), 13);
    BOOST_CHECK_EQUAL(defOut["colorSegmenter"].toObject().value("enabled").toBool(), true);
    BOOST_CHECK_EQUAL(defOut["colorSegmenter"].toObject().value("noiseReduction").toInt(), 12);
    BOOST_CHECK_EQUAL(defOut["colorSegmenter"].toObject().value("kmeansColors").toInt(), 5);

    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 1);
    const QJsonObject out0 = pages[0].toObject().value("output").toObject();
    BOOST_CHECK_CLOSE(out0["wiener"].toObject().value("coef").toDouble(), 0.6, 1e-4);
    BOOST_CHECK_EQUAL(out0["wiener"].toObject().value("windowSize").toInt(), 17);
    BOOST_CHECK_CLOSE(out0["subtractBackground"].toObject().value("coef").toDouble(), 0.5, 1e-4);
    BOOST_CHECK_EQUAL(out0["subtractBackground"].toObject().value("radius").toInt(), 100);
    BOOST_CHECK_EQUAL(out0["subtractBackground"].toObject().value("white").toBool(), true);
    BOOST_CHECK_EQUAL(out0["chromaDenoise"].toObject().value("enabled").toBool(), true);
    BOOST_CHECK_EQUAL(out0["chromaDenoise"].toObject().value("radius").toInt(), 5);
    BOOST_CHECK_EQUAL(out0["chromaDenoise"].toObject().value("grayLimit").toInt(), 60);
    BOOST_CHECK_CLOSE(out0["knn"].toObject().value("coef").toDouble(), 0.4, 1e-4);
    BOOST_CHECK_EQUAL(out0["knn"].toObject().value("radius").toInt(), 18);
    BOOST_CHECK_CLOSE(out0["sharpen"].toObject().value("coef").toDouble(), 2.5, 1e-4);
    BOOST_CHECK_EQUAL(out0["sharpen"].toObject().value("radius").toInt(), 6);
    BOOST_CHECK_EQUAL(out0["posterization"].toObject().value("enabled").toBool(), true);
    BOOST_CHECK_EQUAL(out0["posterization"].toObject().value("level").toInt(), 32);
    BOOST_CHECK_EQUAL(out0["posterization"].toObject().value("normalizationEnabled").toBool(), true);
    BOOST_CHECK_EQUAL(out0["posterization"].toObject().value("forceBlackAndWhite").toBool(), false);
    BOOST_CHECK_EQUAL(out0["savitzkyGolaySmoothing"].toBool(), false);
    BOOST_CHECK_EQUAL(out0["morphologicalSmoothing"].toBool(), true);
    BOOST_CHECK_EQUAL(out0["binarizationMethod"].toString().toStdString(), "wolf");
    BOOST_CHECK_CLOSE(out0["methodCoef"].toDouble(), 0.77, 1e-4);
    BOOST_CHECK_EQUAL(out0["methodWindowSize"].toInt(), 64);
    BOOST_CHECK_EQUAL(out0["lowerBound"].toInt(), 18);
    BOOST_CHECK_EQUAL(out0["upperBound"].toInt(), 245);
    BOOST_CHECK_CLOSE(out0["coloredDimming"].toDouble(), 0.5, 1e-4);
    const QJsonObject cs0 = out0["colorSegmenter"].toObject();
    BOOST_CHECK_EQUAL(cs0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["noiseReduction"].toInt(), 20);
    BOOST_CHECK_EQUAL(cs0["redThresholdAdjustment"].toInt(), 15);
    BOOST_CHECK_EQUAL(cs0["greenThresholdAdjustment"].toInt(), -10);
    BOOST_CHECK_EQUAL(cs0["blueThresholdAdjustment"].toInt(), -33);
    BOOST_CHECK_EQUAL(cs0["posterize"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["kmeans"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["kmeansColors"].toInt(), 7);
    BOOST_CHECK_EQUAL(cs0["kmeansBlackFixed"].toBool(), false);
  }

  // Switching back to sauvola without methodCoef/methodWindowSize preserves sauvola's stored values,
  // and setting knn.coef = 0.01 keeps knn.radius intact across XML roundtrip.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [
        {
          "pages": "1",
          "output": {
            "binarizationMethod": "sauvola",
            "knn": { "coef": 0.01 }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject out0 = QJsonDocument::fromJson(infoOut.toUtf8())
                                 .object()
                                 .value("pages")
                                 .toArray()[0]
                                 .toObject()
                                 .value("output")
                                 .toObject();
    BOOST_CHECK_EQUAL(out0["binarizationMethod"].toString().toStdString(), "sauvola");
    BOOST_CHECK_CLOSE(out0["methodCoef"].toDouble(), 0.65, 1e-4);
    BOOST_CHECK_EQUAL(out0["methodWindowSize"].toInt(), 150);
    BOOST_CHECK_CLOSE(out0["knn"].toObject().value("coef").toDouble(), 0.01, 1e-4);
    BOOST_CHECK_EQUAL(out0["knn"].toObject().value("radius").toInt(), 18);
  }

  // Setting knn.coef = 0.0 disables knn cleanly.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [
        {
          "pages": "1",
          "output": {
            "knn": { "coef": 0.0 }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject out0 = QJsonDocument::fromJson(infoOut.toUtf8())
                                 .object()
                                 .value("pages")
                                 .toArray()[0]
                                 .toObject()
                                 .value("output")
                                 .toObject();
    BOOST_CHECK_CLOSE(out0["knn"].toObject().value("coef").toDouble(), 0.0, 1e-4);
  }
}

BOOST_AUTO_TEST_CASE(apply_color_segmenter_contracts_and_error_order) {
  // 1. Validation order: unknown key beats value error; value errors follow field order.
  const std::vector<std::pair<QByteArray, QString>> orderedErrorCases = {
      {R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"enabled":1,"unknownKey":true}}}]})json",
       QStringLiteral("unknownKey")},
      {R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"noiseReduction":-1,"kmeansColors":99}}}]})json",
       QStringLiteral("noiseReduction")},
      {R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"redThresholdAdjustment":100,"blueThresholdAdjustment":-100}}}]})json",
       QStringLiteral("redThresholdAdjustment")},
      {R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"posterize":1,"kmeansBlackFixed":0}}}]})json",
       QStringLiteral("posterize")},
  };
  for (const auto& [json, expectedField] : orderedErrorCases) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(json, &doc, &err), json.constData());
    BOOST_CHECK_MESSAGE(err.contains(expectedField), err.toStdString() << " expected " << expectedField.toStdString());
  }

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath(QStringLiteral("book_seg_contract"));
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  const QString projectFile = inputDir + QStringLiteral("/book_seg_contract.ScanTailor");

  // 2. Default project outputs all 9 keys even when inactive.
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    QString out, err;
    QTextStream outStream(&out), errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut, infoErr;
    QTextStream infoOutStream(&infoOut), infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    const QJsonObject defCs = info["defaults"].toObject().value("output").toObject().value("colorSegmenter").toObject();
    const QJsonObject pageCs
        = info["pages"].toArray()[0].toObject().value("output").toObject().value("colorSegmenter").toObject();
    for (const QJsonObject& cs : {defCs, pageCs}) {
      BOOST_CHECK_EQUAL(cs.size(), 9);
      BOOST_CHECK_EQUAL(cs["enabled"].toBool(), false);
      BOOST_CHECK_EQUAL(cs["noiseReduction"].toInt(), 7);
      BOOST_CHECK_EQUAL(cs["redThresholdAdjustment"].toInt(), 0);
      BOOST_CHECK_EQUAL(cs["greenThresholdAdjustment"].toInt(), 0);
      BOOST_CHECK_EQUAL(cs["blueThresholdAdjustment"].toInt(), 0);
      BOOST_CHECK_EQUAL(cs["posterize"].toBool(), false);
      BOOST_CHECK_EQUAL(cs["kmeans"].toBool(), false);
      BOOST_CHECK_EQUAL(cs["kmeansColors"].toInt(), 6);
      BOOST_CHECK_EQUAL(cs["kmeansBlackFixed"].toBool(), true);
    }
  }

  // 3. Apply all 9 keys with distinct RGB values (-17, 29, -43), then test empty {} no-op.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "colorSegmenter": {
            "enabled": true,
            "noiseReduction": 999,
            "redThresholdAdjustment": -99,
            "greenThresholdAdjustment": 99,
            "blueThresholdAdjustment": -43,
            "posterize": true,
            "kmeans": true,
            "kmeansColors": 2,
            "kmeansBlackFixed": false
          }
        }
      },
      "edits": [
        {
          "pages": "1",
          "output": {
            "colorSegmenter": {
              "enabled": true,
              "noiseReduction": 0,
              "redThresholdAdjustment": -17,
              "greenThresholdAdjustment": 29,
              "blueThresholdAdjustment": -43,
              "posterize": true,
              "kmeans": true,
              "kmeansColors": 16,
              "kmeansBlackFixed": false
            }
          }
        }
      ]
    })json";
    QString out, err;
    QTextStream outStream(&out), errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": { "output": { "colorSegmenter": {} } },
      "edits": [{ "pages": "1", "output": { "colorSegmenter": {} } }]
    })json";
    out.clear();
    err.clear();
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    // 4. Invalid patch must leave the project completely unmodified (atomicity).
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [{
        "pages": "1",
        "output": {
          "colorSegmenter": { "noiseReduction": 55, "kmeansColors": 8, "unknownKey": 1 }
        }
      }]
    })json";
    out.clear();
    err.clear();
    BOOST_CHECK(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) != CommandLineRun::SUCCESS);

    QString infoOut, infoErr;
    QTextStream infoOutStream(&infoOut), infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    const QJsonObject defCs = info["defaults"].toObject().value("output").toObject().value("colorSegmenter").toObject();
    BOOST_CHECK_EQUAL(defCs["noiseReduction"].toInt(), 999);
    BOOST_CHECK_EQUAL(defCs["redThresholdAdjustment"].toInt(), -99);
    BOOST_CHECK_EQUAL(defCs["greenThresholdAdjustment"].toInt(), 99);
    BOOST_CHECK_EQUAL(defCs["blueThresholdAdjustment"].toInt(), -43);
    BOOST_CHECK_EQUAL(defCs["kmeansColors"].toInt(), 2);

    const QJsonObject cs0
        = info["pages"].toArray()[0].toObject().value("output").toObject().value("colorSegmenter").toObject();
    BOOST_CHECK_EQUAL(cs0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["noiseReduction"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["redThresholdAdjustment"].toInt(), -17);
    BOOST_CHECK_EQUAL(cs0["greenThresholdAdjustment"].toInt(), 29);
    BOOST_CHECK_EQUAL(cs0["blueThresholdAdjustment"].toInt(), -43);
    BOOST_CHECK_EQUAL(cs0["posterize"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["kmeans"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["kmeansColors"].toInt(), 16);
    BOOST_CHECK_EQUAL(cs0["kmeansBlackFixed"].toBool(), false);
  }

  // 5. Explicit false and 0 overwrite non-default values while missing fields preserve theirs.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "colorSegmenter": {
            "enabled": false,
            "redThresholdAdjustment": 0,
            "greenThresholdAdjustment": 0,
            "blueThresholdAdjustment": 0,
            "posterize": false,
            "kmeans": false
          }
        }
      },
      "edits": [
        {
          "pages": "1",
          "output": {
            "colorSegmenter": {
              "enabled": false,
              "redThresholdAdjustment": 0,
              "greenThresholdAdjustment": 0,
              "blueThresholdAdjustment": 0,
              "posterize": false,
              "kmeans": false
            }
          }
        }
      ]
    })json";
    QString out, err;
    QTextStream outStream(&out), errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut, infoErr;
    QTextStream infoOutStream(&infoOut), infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    const QJsonObject defCs = info["defaults"].toObject().value("output").toObject().value("colorSegmenter").toObject();
    BOOST_CHECK_EQUAL(defCs["enabled"].toBool(), false);
    BOOST_CHECK_EQUAL(defCs["noiseReduction"].toInt(), 999);
    BOOST_CHECK_EQUAL(defCs["redThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(defCs["greenThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(defCs["blueThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(defCs["posterize"].toBool(), false);
    BOOST_CHECK_EQUAL(defCs["kmeans"].toBool(), false);
    BOOST_CHECK_EQUAL(defCs["kmeansColors"].toInt(), 2);
    BOOST_CHECK_EQUAL(defCs["kmeansBlackFixed"].toBool(), false);

    const QJsonObject cs0
        = info["pages"].toArray()[0].toObject().value("output").toObject().value("colorSegmenter").toObject();
    BOOST_CHECK_EQUAL(cs0["enabled"].toBool(), false);
    BOOST_CHECK_EQUAL(cs0["noiseReduction"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["redThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["greenThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["blueThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["posterize"].toBool(), false);
    BOOST_CHECK_EQUAL(cs0["kmeans"].toBool(), false);
    BOOST_CHECK_EQUAL(cs0["kmeansColors"].toInt(), 16);
    BOOST_CHECK_EQUAL(cs0["kmeansBlackFixed"].toBool(), false);
  }
}

BOOST_AUTO_TEST_CASE(apply_project_settings_validation_and_defaults) {
  // Invalid project settings are rejected with a hard parse error.
  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"project":{"ocr":{"pageLayout":"invalid"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"ocr":{"pageLayout":0}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"ocr":{"unknown":true}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"colorCompression":"ccitt-g4"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"paletteCompression":"jbig2"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"bitonalCompression":"jpeg"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"colorQuality":9}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"colorQuality":101}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"colorQuality":85.5}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"paletteQuality":5}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"paletteQuality":120}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"backgroundScale":0}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"backgroundScale":4}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"backgroundScale":1.5}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"pdfA":1}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"textLayer":"yes"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"unknownKey":1}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"bw":"jpeg"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"color":"ccitt-g4"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"palette":"jpeg"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"jpegQuality":9}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"jpegQuality":101}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"extra":1}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"blackOnWhiteDetection":1}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"blackOnWhiteAtOutput":"false"}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"ownTargetSize":"no"}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"targetSizeMM":{"width":-1.0,"height":10.0}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"targetSizeMM":{"width":100000.0,"height":10.0}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"targetSizeMM":{"width":10.0}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"targetSizeMM":{"width":10.0,"height":10.0,"depth":1.0}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"maxEnlargePercent":99}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"maxEnlargePercent":1001}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"minReducePercent":0}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"minReducePercent":101}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"unknown":true}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pageDetection":{"tolerance":1.01}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pageDetection":{"tolerance":-0.01}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pageDetection":{"tolerance":"0.1"}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"pageDetection":{"boxMM":{"width":10.0,"height":-1.0}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"pageDetection":{"boxMM":{"width":10.0,"height":20.0,"extra":0}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pageDetection":{"unknown":1}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"unknownSection":{}}})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  // Default invalid targetSizeMM serializes to {0.0, 0.0} in --project-info, and partial patches merge cleanly.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString infoOut;
  QString infoErr;
  QTextStream infoOutStream(&infoOut);
  QTextStream infoErrStream(&infoErr);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
  const QJsonObject initialProj = QJsonDocument::fromJson(infoOut.toUtf8()).object().value("project").toObject();
  const QJsonObject initialTarget = initialProj["outputSizeOptions"].toObject().value("targetSizeMM").toObject();
  BOOST_CHECK_CLOSE(initialTarget["width"].toDouble(), 0.0, 1e-6);
  BOOST_CHECK_CLOSE(initialTarget["height"].toDouble(), 0.0, 1e-6);
  BOOST_CHECK_EQUAL(initialProj["ocr"].toObject().value("pageLayout").toString().toStdString(), "auto");

  // applyToStartValues sets outputSizeOptions and pageDetection.boxMM on DefaultParams.
  const QByteArray patchJson = R"json({
    "schemaVersion": 1,
    "project": {
      "ocr": { "pageLayout": "single-block" },
      "pdf": { "colorQuality": 90 },
      "outputSizeOptions": { "maxEnlargePercent": 180 },
      "pageDetection": { "boxMM": { "width": 150.0, "height": 220.0 }, "tolerance": 0.2 }
    }
  })json";
  ProjectEditApplier::Document doc;
  QString parseErr;
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(patchJson, &doc, &parseErr), parseErr.toStdString());
  ProjectProfile startValues;
  ProjectEditApplier::applyToStartValues(doc, startValues);
  BOOST_CHECK_EQUAL(startValues.processingOptions.ocr.pageLayout, static_cast<int>(OcrEngine::SINGLE_BLOCK));
  BOOST_CHECK_EQUAL(startValues.processingOptions.pdf.colorQuality, 90);
  BOOST_CHECK_EQUAL(startValues.defaults.pageLayout.outputSizeOptions.maxEnlargePercent(), 180);
  BOOST_CHECK_CLOSE(startValues.defaults.selectContent.getPageDetectionBox().width(), 150.0, 1e-4);
  BOOST_CHECK_CLOSE(startValues.defaults.selectContent.getPageDetectionBox().height(), 220.0, 1e-4);
  BOOST_CHECK_CLOSE(startValues.defaults.selectContent.getPageDetectionTolerance(), 0.2, 1e-4);
}

BOOST_AUTO_TEST_CASE(test_render_contact_sheet_builds_grid_manifest_and_png) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  for (int i = 1; i <= 3; ++i) {
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p%1.png").arg(i), 300).imageInfo().empty());
  }
  QString out;
  QString err;
  BOOST_CHECK_EQUAL(
      runFolder(inputDir, &out, &err, std::nullopt, std::nullopt, std::nullopt, QStringLiteral("Default")),
      CommandLineRun::SUCCESS);
  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");

  const QString sheetPath = dir.filePath("sheet.png");
  CommandLineRun::ContactSheetOptions opts;
  opts.projectFile = projectFile;
  opts.outputFile = sheetPath;
  opts.columns = 2;
  opts.tileSize = 200;
  opts.step = PreviewRenderer::SELECT_CONTENT;

  QString cOut;
  QString cErr;
  QTextStream outStream(&cOut);
  QTextStream errStream(&cErr);
  BOOST_CHECK_EQUAL(CommandLineRun::renderContactSheet(opts, outStream, errStream), CommandLineRun::SUCCESS);

  const QJsonObject manifest = QJsonDocument::fromJson(cOut.toUtf8()).object();
  BOOST_CHECK_EQUAL(manifest["columns"].toInt(), 2);
  BOOST_CHECK_EQUAL(manifest["rows"].toInt(), 2);
  BOOST_CHECK_EQUAL(manifest["tiles"].toArray().size(), 3);
  const QImage img(sheetPath);
  BOOST_CHECK(!img.isNull());
  BOOST_CHECK_EQUAL(img.width(), manifest["width"].toInt());
  BOOST_CHECK_EQUAL(img.height(), manifest["height"].toInt());
}

BOOST_AUTO_TEST_CASE(test_first_step_skips_earlier_passes_on_existing_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

  // Initial run up to margins
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
  }

  // Second run starting at output: only the output pass runs (no split-pages or margins pass-start events).
  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.firstStep = CommandLineRun::Options::OUTPUT;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    QString out;
    QString err;
    QString progress;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    QTextStream progressStream(&progress);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel, &progressStream),
                      CommandLineRun::SUCCESS);
    BOOST_CHECK(progress.contains(QStringLiteral("\"event\":\"pass-start\"")));
    BOOST_CHECK(progress.contains(QStringLiteral("\"step\":\"output\"")));
    BOOST_CHECK(!progress.contains(QStringLiteral("\"step\":\"split-pages\"")));
    BOOST_CHECK(!progress.contains(QStringLiteral("\"step\":\"margins\"")));
    BOOST_CHECK_EQUAL(QDir(inputDir + QStringLiteral("/out")).entryList({QStringLiteral("*.tif")}, QDir::Files).size(),
                      1);
  }
}

BOOST_AUTO_TEST_CASE(test_color_detect_options_validation) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/page.png"), 300).imageInfo().empty());

  const auto runWith = [&](const CommandLineRun::Options& opts) {
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const CommandLineRun::ExitCode code = CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false));
    return std::pair(code, err);
  };

  // Any colorDetect* override without colorModeDetect -> USAGE_ERROR.
  for (int i = 0; i < 3; ++i) {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.projectFile = dir.filePath(QStringLiteral("req_%1.ScanTailor").arg(i));
    opts.outputFolder = dir.filePath(QStringLiteral("out_req_%1").arg(i));
    if (i == 0) {
      opts.colorDetectMinColor = 0.5;
    } else if (i == 1) {
      opts.colorDetectUsePictureZones = true;
    } else {
      opts.colorDetectMinPicture = 0.25;
    }
    const auto [code, err] = runWith(opts);
    BOOST_CHECK_EQUAL(code, CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(err.contains(QStringLiteral("--color-detect-* options require --color-mode-detect.")));
  }

  // Invalid colorDetectMinColor values -> USAGE_ERROR.
  for (const double badMinColor :
       {-0.1, 1.5, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.projectFile = dir.filePath("bad_min_color.ScanTailor");
    opts.outputFolder = dir.filePath("out_bad_min_color");
    opts.colorModeDetect = true;
    opts.colorDetectMinColor = badMinColor;
    const auto [code, err] = runWith(opts);
    BOOST_CHECK_EQUAL(code, CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(!err.isEmpty());
  }

  // Invalid colorDetectMinPicture values -> USAGE_ERROR.
  for (const double badMinPicture :
       {0.0, 0.99, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.projectFile = dir.filePath("bad_min_picture.ScanTailor");
    opts.outputFolder = dir.filePath("out_bad_min_picture");
    opts.colorModeDetect = true;
    opts.colorDetectMinPicture = badMinPicture;
    const auto [code, err] = runWith(opts);
    BOOST_CHECK_EQUAL(code, CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(!err.isEmpty());
  }
}

BOOST_AUTO_TEST_CASE(test_color_detect_options_override_without_persisting) {
  struct ScopedColorDetectionSettingsRestore {
    ApplicationSettings& settings = ApplicationSettings::getInstance();
    double savedMinColor = settings.get(ApplicationSettings::ColorDetectionMinColorShare);
    bool savedZones = settings.get(ApplicationSettings::ColorDetectionUsePictureZones);
    double savedMinPicture = settings.get(ApplicationSettings::ColorDetectionMinPictureShare);
    ~ScopedColorDetectionSettingsRestore() {
      settings.set(ApplicationSettings::ColorDetectionMinColorShare, savedMinColor);
      settings.set(ApplicationSettings::ColorDetectionUsePictureZones, savedZones);
      settings.set(ApplicationSettings::ColorDetectionMinPictureShare, savedMinPicture);
    }
  } restore;

  restore.settings.set(ApplicationSettings::ColorDetectionMinColorShare, 0.11);
  restore.settings.set(ApplicationSettings::ColorDetectionUsePictureZones, false);
  restore.settings.set(ApplicationSettings::ColorDetectionMinPictureShare, 0.22);

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("in");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!saveColorPageScan(inputDir + QStringLiteral("/page.png")).isEmpty());

  const QString projectFile = dir.filePath("project.ScanTailor");

  CommandLineRun::Options opts;
  opts.inputFolder = inputDir;
  opts.projectFile = projectFile;
  opts.colorModeDetect = true;
  opts.colorDetectMinColor = 0.5;
  opts.colorDetectUsePictureZones = true;
  opts.colorDetectMinPicture = 0.25;

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)), CommandLineRun::SUCCESS);
  BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());
  BOOST_CHECK(out.contains(QStringLiteral("Color mode detected for 1 page(s)")));

  const QByteArray projectXml = Tests::readFile(projectFile);
  BOOST_CHECK(!projectXml.contains("<color-detection"));

  BOOST_CHECK_CLOSE(restore.settings.get(ApplicationSettings::ColorDetectionMinColorShare), 0.11, 1e-9);
  BOOST_CHECK_EQUAL(restore.settings.get(ApplicationSettings::ColorDetectionUsePictureZones), false);
  BOOST_CHECK_CLOSE(restore.settings.get(ApplicationSettings::ColorDetectionMinPictureShare), 0.22, 1e-9);
}

BOOST_AUTO_TEST_CASE(test_deviation_thresholds_ignore_application_settings) {
  struct ScopedDeskewThresholdRestore {
    ApplicationSettings& settings = ApplicationSettings::getInstance();
    double savedThreshold = settings.get(ApplicationSettings::DeskewDeviationThreshold);
    double savedCoef = settings.get(ApplicationSettings::DeskewDeviationCoef);
    ~ScopedDeskewThresholdRestore() {
      settings.set(ApplicationSettings::DeskewDeviationThreshold, savedThreshold);
      settings.set(ApplicationSettings::DeskewDeviationCoef, savedCoef);
    }
  } restore;

  restore.settings.set(ApplicationSettings::DeskewDeviationThreshold, 9.5);
  restore.settings.set(ApplicationSettings::DeskewDeviationCoef, 4.2);

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  // Without CLI override, deterministic defaults (1.5 / 1.0) are used, ignoring ApplicationSettings.
  {
    const QString reportFile = dir.filePath("default_thresh_report.json");
    QString out;
    QString err;
    BOOST_CHECK_EQUAL(run(projectFile, &out, &err, std::nullopt, std::nullopt, std::nullopt, std::atomic<bool>(false),
                          CommandLineRun::Options::MARGINS, reportFile),
                      CommandLineRun::SUCCESS);
    const QJsonObject thresholds
        = readReport(reportFile).value("run").toObject().value("deviationThresholds").toObject();
    BOOST_CHECK_CLOSE(thresholds["deskew"].toObject().value("coef").toDouble(), 1.5, 1e-6);
    BOOST_CHECK_CLOSE(thresholds["deskew"].toObject().value("threshold").toDouble(), 1.0, 1e-6);
  }

  // With CLI override, options.deskewDeviation takes effect.
  {
    const QString reportFile = dir.filePath("override_thresh_report.json");
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.reportFile = reportFile;
    opts.deskewDeviation = CommandLineRun::Options::DeviationThreshold{2.25, 0.75};
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
    const QJsonObject thresholds
        = readReport(reportFile).value("run").toObject().value("deviationThresholds").toObject();
    BOOST_CHECK_CLOSE(thresholds["deskew"].toObject().value("coef").toDouble(), 2.25, 1e-6);
    BOOST_CHECK_CLOSE(thresholds["deskew"].toObject().value("threshold").toDouble(), 0.75, 1e-6);
  }
}

BOOST_AUTO_TEST_CASE(test_export_formats_and_apply_export_formats_rejected) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QByteArray originalBytes = Tests::readFile(projectFile);

  CommandLineRun::Options opts;
  opts.projectFile = projectFile;
  opts.lastStep = CommandLineRun::Options::EXPORT;
  opts.formats = QStringLiteral("pdf");
  opts.applyJson = QByteArray(R"json({
    "schemaVersion": 1,
    "project": { "exportFormats": ["txt"] }
  })json");

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(err.contains(QStringLiteral("--export-formats")));
  BOOST_CHECK(err.contains(QStringLiteral("exportFormats")));
  // Project file and output folder remain completely untouched.
  BOOST_CHECK(Tests::readFile(projectFile) == originalBytes);
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_folder_mode_image_edits_dpi_before_validation) {
  // 1. Image without DPI header gets DPI from imageEdits[].dpi (without --dpi / --dpi-fix) -> SUCCESS,
  // dpiSource="apply".
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString inputDir = dir.filePath("in");
    BOOST_REQUIRE(QDir().mkpath(inputDir));
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/no_dpi.png"), 0).imageInfo().empty());
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/has_dpi.png"), 300).imageInfo().empty());

    const QString reportFile = dir.filePath("report.json");
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.projectFile = dir.filePath("p.ScanTailor");
    opts.outputFolder = dir.filePath("out");
    opts.lastStep = CommandLineRun::Options::FIX_ORIENTATION;
    opts.reportFile = reportFile;
    opts.applyJson = QByteArray(R"json({
      "schemaVersion": 1,
      "imageEdits": [
        { "images": [{ "file": "no_dpi.png" }], "dpi": 300 }
      ]
    })json");

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
    BOOST_CHECK_MESSAGE(err.isEmpty(), err.toStdString());

    const QJsonArray pages = readReport(reportFile).value("pages").toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 2);
    for (const QJsonValue& v : pages) {
      const QJsonObject p = v.toObject();
      if (p["file"].toString().endsWith(QStringLiteral("no_dpi.png"))) {
        BOOST_CHECK_EQUAL(p["dpi"].toObject().value("horizontal").toInt(), 300);
        BOOST_CHECK_EQUAL(p["dpiSource"].toString().toStdString(), "apply");
      } else {
        BOOST_CHECK_EQUAL(p["dpi"].toObject().value("horizontal").toInt(), 300);
        BOOST_CHECK_EQUAL(p["dpiSource"].toString().toStdString(), "file");
      }
    }
  }

  // 2. --dpi-fix does not overwrite valid imageEdits[].dpi, and --dpi leaves matched imageEdits[].dpi victorious.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString inputDir = dir.filePath("in");
    BOOST_REQUIRE(QDir().mkpath(inputDir));
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 0).imageInfo().empty());
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p2.png"), 0).imageInfo().empty());

    const QString reportFix = dir.filePath("report_fix.json");
    CommandLineRun::Options optsFix;
    optsFix.inputFolder = inputDir;
    optsFix.projectFile = dir.filePath("p_fix.ScanTailor");
    optsFix.outputFolder = dir.filePath("out_fix");
    optsFix.dpiFix = Dpi(300, 300);
    optsFix.lastStep = CommandLineRun::Options::FIX_ORIENTATION;
    optsFix.reportFile = reportFix;
    optsFix.applyJson = QByteArray(R"json({
      "schemaVersion": 1,
      "imageEdits": [
        { "images": [{ "file": "p1.png" }], "dpi": 400 }
      ]
    })json");

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(optsFix, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
    const QJsonArray fixPages = readReport(reportFix).value("pages").toArray();
    BOOST_REQUIRE_EQUAL(fixPages.size(), 2);
    BOOST_CHECK_EQUAL(fixPages[0].toObject().value("dpi").toObject().value("horizontal").toInt(), 400);
    BOOST_CHECK_EQUAL(fixPages[0].toObject().value("dpiSource").toString().toStdString(), "apply");
    BOOST_CHECK_EQUAL(fixPages[1].toObject().value("dpi").toObject().value("horizontal").toInt(), 300);
    BOOST_CHECK_EQUAL(fixPages[1].toObject().value("dpiSource").toString().toStdString(), "command-line");

    const QString reportDpi = dir.filePath("report_dpi.json");
    CommandLineRun::Options optsDpi;
    optsDpi.inputFolder = inputDir;
    optsDpi.projectFile = dir.filePath("p_dpi.ScanTailor");
    optsDpi.outputFolder = dir.filePath("out_dpi");
    optsDpi.dpi = Dpi(300, 300);
    optsDpi.lastStep = CommandLineRun::Options::FIX_ORIENTATION;
    optsDpi.reportFile = reportDpi;
    optsDpi.applyJson = optsFix.applyJson;
    out.clear();
    err.clear();
    BOOST_CHECK_EQUAL(CommandLineRun::run(optsDpi, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
    const QJsonArray dpiPages = readReport(reportDpi).value("pages").toArray();
    BOOST_REQUIRE_EQUAL(dpiPages.size(), 2);
    BOOST_CHECK_EQUAL(dpiPages[0].toObject().value("dpi").toObject().value("horizontal").toInt(), 400);
    BOOST_CHECK_EQUAL(dpiPages[0].toObject().value("dpiSource").toString().toStdString(), "apply");
    BOOST_CHECK_EQUAL(dpiPages[1].toObject().value("dpi").toObject().value("horizontal").toInt(), 300);
    BOOST_CHECK_EQUAL(dpiPages[1].toObject().value("dpiSource").toString().toStdString(), "command-line");
  }
}

BOOST_AUTO_TEST_CASE(test_apply_select_content_mode_disabled_and_page_rect_size_validation) {
  // 1. Parse validation: disabled + contentBox rejected, defaults mode "disabled" rejected,
  // edits[].selectContent.pageRectSize rejected, invalid pageRectSize rejected.
  {
    ProjectEditApplier::Document doc;
    QString err;
    const QByteArray disabledWithBox
        = R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"mode":"disabled","contentBox":{"x":0.1,"y":0.1,"w":0.8,"h":0.8}}}]})json";
    BOOST_CHECK(!ProjectEditApplier::parse(disabledWithBox, &doc, &err));
    BOOST_CHECK(err.contains(QStringLiteral("contentBox cannot be combined with mode \"disabled\"")));

    err.clear();
    const QByteArray editPageRectSize
        = R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageRectSize":{"width":210,"height":297}}}]})json";
    BOOST_CHECK(!ProjectEditApplier::parse(editPageRectSize, &doc, &err));
    BOOST_CHECK(err.contains(QStringLiteral("pageRect")));
  }

  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"defaults":{"selectContent":{"mode":"disabled"}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":0,"height":297}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":210,"height":0}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":-10,"height":297}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":100000,"height":297}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":210}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":210,"height":297,"extra":1}}}})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  // 2. Apply edits[].selectContent.mode = "disabled" to a page that previously had a contentBox.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [
        {
          "pages": "1",
          "selectContent": { "mode": "manual", "contentBox": { "x": 0.1, "y": 0.1, "w": 0.8, "h": 0.8 } }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_REQUIRE_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                        CommandLineRun::SUCCESS);
  }

  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
  for (const CommandLineRun::Options::LastStep step :
       {CommandLineRun::Options::DESKEW, CommandLineRun::Options::MARGINS}) {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = step;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [
        {
          "pages": "1",
          "selectContent": { "mode": "disabled" }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 1);
    const QJsonObject sc = pages[0].toObject().value("selectContent").toObject();
    BOOST_CHECK_EQUAL(sc["mode"].toString().toStdString(), "disabled");
    BOOST_CHECK(!sc.contains(QStringLiteral("contentBox")));
  }
}

BOOST_AUTO_TEST_CASE(test_apply_non_mm_profile_unit_conversion) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  const QString profilesDir = dir.filePath("profiles");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(QDir().mkpath(profilesDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

  ProjectProfile cmProfile;
  cmProfile.defaults = DefaultParams().inUnits(CENTIMETRES);
  BOOST_REQUIRE(cmProfile.defaults.units == CENTIMETRES);
  BOOST_REQUIRE(DefaultParamsProfileManager(profilesDir).writeProfile(cmProfile, QStringLiteral("cm_profile")));
  const QString profilePath = profilesDir + QStringLiteral("/cm_profile.stp");

  const QByteArray applyJson = R"json({
    "schemaVersion": 1,
    "project": {
      "outputSizeOptions": {
        "ownTargetSize": true,
        "targetSizeMM": { "width": 150.0, "height": 220.0 }
      },
      "pageDetection": {
        "boxMM": { "width": 140.0, "height": 210.0 }
      }
    },
    "defaults": {
      "selectContent": {
        "pageRectSize": { "width": 190.0, "height": 270.0 }
      },
      "margins": {
        "top": 15.0,
        "bottom": 20.0,
        "left": 10.0,
        "right": 25.0
      }
    }
  })json";

  // 1. Direct check on applyToStartValues with CENTIMETRES and INCHES profiles.
  {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(applyJson, &doc, &err), err.toStdString());

    ProjectProfile startCm;
    startCm.defaults = DefaultParams().inUnits(CENTIMETRES);
    ProjectEditApplier::applyToStartValues(doc, startCm);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.hardMargins.top(), 1.5, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.hardMargins.bottom(), 2.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.hardMargins.left(), 1.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.hardMargins.right(), 2.5, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.outputSizeOptions.targetSizeMM().width(), 15.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.outputSizeOptions.targetSizeMM().height(), 22.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.selectContent.pageRectSize.width(), 19.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.selectContent.pageRectSize.height(), 27.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.selectContent.getPageDetectionBox().width(), 14.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.selectContent.getPageDetectionBox().height(), 21.0, 1e-4);

    ProjectProfile startIn;
    startIn.defaults = DefaultParams().inUnits(INCHES);
    ProjectEditApplier::applyToStartValues(doc, startIn);
    BOOST_CHECK_CLOSE(startIn.defaults.pageLayout.hardMargins.left(), 10.0 / 25.4, 1e-4);
    BOOST_CHECK_CLOSE(startIn.defaults.pageLayout.outputSizeOptions.targetSizeMM().width(), 150.0 / 25.4, 1e-4);
    BOOST_CHECK_CLOSE(startIn.defaults.selectContent.pageRectSize.width(), 190.0 / 25.4, 1e-4);
  }

  // 2. End-to-end folder run with cm_profile.stp + --project-info returns mm everywhere.
  CommandLineRun::Options opts;
  opts.inputFolder = inputDir;
  opts.profile = profilePath;
  opts.lastStep = CommandLineRun::Options::MARGINS;
  opts.applyJson = applyJson;

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_MESSAGE(
      CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
      err.toStdString());

  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
  QString infoOut;
  QString infoErr;
  QTextStream infoOutStream(&infoOut);
  QTextStream infoErrStream(&infoErr);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
  const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

  const QJsonObject oso = info["project"].toObject().value("outputSizeOptions").toObject();
  BOOST_CHECK_CLOSE(oso["targetSizeMM"].toObject().value("width").toDouble(), 150.0, 1e-4);
  BOOST_CHECK_CLOSE(oso["targetSizeMM"].toObject().value("height").toDouble(), 220.0, 1e-4);

  const QJsonObject pd = info["project"].toObject().value("pageDetection").toObject();
  BOOST_CHECK_CLOSE(pd["boxMM"].toObject().value("width").toDouble(), 140.0, 1e-4);
  BOOST_CHECK_CLOSE(pd["boxMM"].toObject().value("height").toDouble(), 210.0, 1e-4);

  const QJsonObject def = info["defaults"].toObject();
  const QJsonObject defPageRectSize = def["selectContent"].toObject().value("pageRectSize").toObject();
  BOOST_CHECK_CLOSE(defPageRectSize["width"].toDouble(), 190.0, 1e-4);
  BOOST_CHECK_CLOSE(defPageRectSize["height"].toDouble(), 270.0, 1e-4);

  const QJsonObject defMargins = def["margins"].toObject();
  BOOST_CHECK_CLOSE(defMargins["top"].toDouble(), 15.0, 1e-4);
  BOOST_CHECK_CLOSE(defMargins["bottom"].toDouble(), 20.0, 1e-4);
  BOOST_CHECK_CLOSE(defMargins["left"].toDouble(), 10.0, 1e-4);
  BOOST_CHECK_CLOSE(defMargins["right"].toDouble(), 25.0, 1e-4);

  const QJsonObject pageMargins = info["pages"].toArray()[0].toObject().value("margins").toObject();
  BOOST_CHECK_CLOSE(pageMargins["top"].toDouble(), 15.0, 1e-4);
  BOOST_CHECK_CLOSE(pageMargins["bottom"].toDouble(), 20.0, 1e-4);
  BOOST_CHECK_CLOSE(pageMargins["left"].toDouble(), 10.0, 1e-4);
  BOOST_CHECK_CLOSE(pageMargins["right"].toDouble(), 25.0, 1e-4);
}

BOOST_AUTO_TEST_CASE(test_output_batch_cache_hit_and_missing_file_rerender) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
  }

  const QDir outDir(inputDir + QStringLiteral("/out"));
  const QStringList tifs = outDir.entryList({QStringLiteral("*.tif")}, QDir::Files);
  BOOST_REQUIRE_EQUAL(tifs.size(), 1);
  const QString outFile = outDir.filePath(tifs[0]);
  const QFileInfo firstInfo(outFile);
  const QDateTime firstMtime = firstInfo.lastModified();
  const qint64 firstSize = firstInfo.size();
  BOOST_REQUIRE(firstSize > 0);

  // Advance past the 1-second mtime boundary so an accidental rewrite would produce a newer timestamp.
  while (QDateTime::currentSecsSinceEpoch() <= firstMtime.toSecsSinceEpoch()) {
    QThread::msleep(50);
  }

  // Second run on unchanged project: cache hit skips re-rendering and leaves the existing TIFF untouched.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
  }
  const QFileInfo secondInfo(outFile);
  BOOST_CHECK(secondInfo.exists());
  BOOST_CHECK_EQUAL(secondInfo.size(), firstSize);
  BOOST_CHECK(secondInfo.lastModified() == firstMtime);

  // Delete the output TIFF: cache check detects the missing file and cleanly re-renders it.
  BOOST_REQUIRE(QFile::remove(outFile));
  BOOST_REQUIRE(!QFileInfo::exists(outFile));
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
  }
  const QFileInfo thirdInfo(outFile);
  BOOST_CHECK(thirdInfo.exists());
  BOOST_CHECK_EQUAL(thirdInfo.size(), firstSize);
}

BOOST_AUTO_TEST_CASE(test_save_as_in_project_mode) {
  // 1. --save-as leaves a read-only source project untouched, writes the target project, and
  // reports the target path as run.projectFile.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString sourceProject
        = createProject(dir, 300, QStringList(), QStringLiteral("out"), formatsOf(true, false, false, false));
    BOOST_REQUIRE(!sourceProject.isEmpty());
    const QByteArray sourceBytesBefore = Tests::readFile(sourceProject);
    const ScopedReadOnlyFile readOnlySource(sourceProject);
    BOOST_REQUIRE(readOnlySource.ok());

    const QString copyDir = dir.filePath("saved");
    BOOST_REQUIRE(QDir().mkpath(copyDir));
    const QString targetProject = copyDir + QStringLiteral("/renamed.ScanTailor");
    const QString reportFile = dir.filePath("report.json");

    CommandLineRun::Options opts;
    opts.projectFile = sourceProject;
    opts.saveAs = targetProject;
    opts.lastStep = CommandLineRun::Options::EXPORT;
    opts.formats = QStringLiteral("pdf");
    opts.reportFile = reportFile;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    BOOST_CHECK_EQUAL(Tests::readFile(sourceProject).toStdString(), sourceBytesBefore.toStdString());
    BOOST_CHECK(QFileInfo::exists(targetProject));
    // Default export uses targetProject's folder and base name.
    BOOST_CHECK(QFileInfo::exists(copyDir + QStringLiteral("/renamed.pdf")));
    BOOST_CHECK(!QFileInfo::exists(dir.filePath("project.pdf")));

    const QJsonObject report = readReport(reportFile);
    const QJsonObject runObj = report["run"].toObject();
    BOOST_CHECK_EQUAL(runObj["projectFile"].toString().toStdString(),
                      QDir::toNativeSeparators(QFileInfo(targetProject).absoluteFilePath()).toStdString());
    BOOST_CHECK(runObj["saved"].toBool());

    const ProjectReader::FileResult saved = ProjectReader::readFile(targetProject);
    BOOST_REQUIRE(saved.reader);
    const ProjectSession loaded = ProjectSession::load(*saved.reader, ProjectProfile());
    const PageId page(ImageId(dir.filePath("page.png")), PageId::SINGLE_PAGE);
    BOOST_CHECK(loaded.stages->outputFilter()->settings()->getOutputParams(page) != nullptr);
  }

  // 2. Overwriting an existing writable .ScanTailor target succeeds and leaves source untouched.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString sourceProject = createProject(dir, 300);
    BOOST_REQUIRE(!sourceProject.isEmpty());
    const QByteArray sourceBytesBefore = Tests::readFile(sourceProject);
    const QString targetProject = dir.filePath("existing_target.ScanTailor");
    BOOST_REQUIRE(Tests::writeFile(targetProject, "<project/>"));

    CommandLineRun::Options opts;
    opts.projectFile = sourceProject;
    opts.saveAs = targetProject;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);
    BOOST_CHECK_EQUAL(Tests::readFile(sourceProject).toStdString(), sourceBytesBefore.toStdString());
    const ProjectReader::FileResult saved = ProjectReader::readFile(targetProject);
    BOOST_REQUIRE(saved.reader);
    BOOST_CHECK_EQUAL(saved.reader->pages()->numImages(), 1);
  }

  // 3. ProjectLock is acquired on targetProjectFile.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString sourceProject = createProject(dir, 300);
    BOOST_REQUIRE(!sourceProject.isEmpty());
    const QString targetProject = dir.filePath("locked_target.ScanTailor");

    ProjectLock externalLock;
    BOOST_REQUIRE(externalLock.acquire(targetProject));

    CommandLineRun::Options opts;
    opts.projectFile = sourceProject;
    opts.saveAs = targetProject;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::PROJECT_LOCKED);
    BOOST_CHECK(!QFileInfo::exists(targetProject));
  }

  // 3b. ProjectLock on sourceProject also blocks --save-as so shared outputDirectory is protected.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString sourceProject = createProject(dir, 300);
    BOOST_REQUIRE(!sourceProject.isEmpty());
    const QString targetProject = dir.filePath("copy_while_source_locked.ScanTailor");
    const QString sourceOutDir = dir.filePath("out");

    ProjectLock sourceLock;
    BOOST_REQUIRE(sourceLock.acquire(sourceProject));

    CommandLineRun::Options opts;
    opts.projectFile = sourceProject;
    opts.saveAs = targetProject;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::PROJECT_LOCKED);
    BOOST_CHECK(!QFileInfo::exists(targetProject));
    BOOST_CHECK(QDir(sourceOutDir).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty());
  }

  // 4. Usage errors and unwritable target checks.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString inputDir = dir.filePath("in");
    BOOST_REQUIRE(QDir().mkpath(inputDir));
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
    const QString sourceProject = createProject(dir, 300);
    BOOST_REQUIRE(!sourceProject.isEmpty());

    auto runWith = [](const CommandLineRun::Options& opts) {
      QString out;
      QString err;
      QTextStream outStream(&out);
      QTextStream errStream(&err);
      return CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false));
    };

    // Forbidden in folder mode.
    {
      CommandLineRun::Options opts;
      opts.inputFolder = inputDir;
      opts.saveAs = dir.filePath("copy.ScanTailor");
      BOOST_CHECK_EQUAL(runWith(opts), CommandLineRun::USAGE_ERROR);
    }
    // Forbidden with --no-save.
    {
      CommandLineRun::Options opts;
      opts.projectFile = sourceProject;
      opts.saveAs = dir.filePath("copy.ScanTailor");
      opts.saveProject = false;
      opts.lastStep = CommandLineRun::Options::MARGINS;
      BOOST_CHECK_EQUAL(runWith(opts), CommandLineRun::USAGE_ERROR);
    }
    // Requires .ScanTailor extension.
    {
      CommandLineRun::Options opts;
      opts.projectFile = sourceProject;
      opts.saveAs = dir.filePath("copy.txt");
      BOOST_CHECK_EQUAL(runWith(opts), CommandLineRun::USAGE_ERROR);
    }
    // Empty value rejected.
    {
      CommandLineRun::Options opts;
      opts.projectFile = sourceProject;
      opts.saveAs = QStringLiteral("   ");
      BOOST_CHECK_EQUAL(runWith(opts), CommandLineRun::USAGE_ERROR);
    }
    // Missing parent folder rejected before processing.
    {
      CommandLineRun::Options opts;
      opts.projectFile = sourceProject;
      opts.saveAs = dir.filePath("no_such_dir/copy.ScanTailor");
      BOOST_CHECK_EQUAL(runWith(opts), CommandLineRun::PROJECT_UNUSABLE);
      BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
    }
    // Read-only existing target rejected before processing.
    {
      const QString roTarget = dir.filePath("ro_target.ScanTailor");
      BOOST_REQUIRE(Tests::writeFile(roTarget, "<project/>"));
      const ScopedReadOnlyFile readOnlyTarget(roTarget);
      BOOST_REQUIRE(readOnlyTarget.ok());
      CommandLineRun::Options opts;
      opts.projectFile = sourceProject;
      opts.saveAs = roTarget;
      BOOST_CHECK_EQUAL(runWith(opts), CommandLineRun::PROJECT_UNUSABLE);
      BOOST_CHECK(QDir(dir.filePath("out")).entryList({"*.tif"}, QDir::Files).isEmpty());
    }
  }
}

BOOST_AUTO_TEST_CASE(test_project_mode_dpi_repair) {
  auto makeTwoImageProject = [](const QTemporaryDir& dir, const int dpi1, const int dpi2) -> QString {
    const std::vector<ImageFileInfo> files{
        Tests::saveTextPageScan(dir.filePath("p1.png"), dpi1),
        Tests::saveTextPageScan(dir.filePath("p2.png"), dpi2),
    };
    if (files[0].imageInfo().empty() || files[1].imageInfo().empty()) {
      return QString();
    }
    const QString outDir = dir.filePath("out");
    QDir().mkpath(outDir);
    const ProjectProfile startValues;
    const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
    const QString projectFile = dir.filePath("project.ScanTailor");
    return session.write(projectFile) ? projectFile : QString();
  };

  // 1. --dpi-fix repairs both red (0) and yellow (72) DPIs in an existing project, saves them,
  // and reports dpiSource="command-line". Read-only projectInfo still refuses missing DPI.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString projectFile = makeTwoImageProject(dir, 0, 72);
    BOOST_REQUIRE(!projectFile.isEmpty());

    // Without --dpi-fix or --apply, run and projectInfo both refuse.
    {
      QString out;
      QString err;
      BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
      out.clear();
      err.clear();
      QTextStream infoOut(&out);
      QTextStream infoErr(&err);
      BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOut, infoErr), CommandLineRun::PROJECT_UNUSABLE);
    }

    // --no-save with --dpi-fix processes without modifying the project file on disk.
    {
      const QByteArray bytesBefore = Tests::readFile(projectFile);
      CommandLineRun::Options dryOpts;
      dryOpts.projectFile = projectFile;
      dryOpts.dpiFix = Dpi(300, 300);
      dryOpts.saveProject = false;
      dryOpts.lastStep = CommandLineRun::Options::MARGINS;
      QString out;
      QString err;
      QTextStream outStream(&out);
      QTextStream errStream(&err);
      BOOST_CHECK_EQUAL(CommandLineRun::run(dryOpts, outStream, errStream, std::atomic<bool>(false)),
                        CommandLineRun::SUCCESS);
      BOOST_CHECK_EQUAL(Tests::readFile(projectFile).toStdString(), bytesBefore.toStdString());
    }

    // Red --dpi-fix value is refused.
    {
      CommandLineRun::Options badOpts;
      badOpts.projectFile = projectFile;
      badOpts.dpiFix = Dpi(10, 10);
      badOpts.lastStep = CommandLineRun::Options::MARGINS;
      QString out;
      QString err;
      QTextStream outStream(&out);
      QTextStream errStream(&err);
      BOOST_CHECK_EQUAL(CommandLineRun::run(badOpts, outStream, errStream, std::atomic<bool>(false)),
                        CommandLineRun::PROJECT_UNUSABLE);
      BOOST_CHECK(err.contains(QStringLiteral("red")));
    }

    // Saving --dpi-fix run persists the fixed DPIs.
    const QString reportFile = dir.filePath("report_fix.json");
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.dpiFix = Dpi(300, 300);
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.reportFile = reportFile;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    BOOST_CHECK(out.contains(QStringLiteral("Fixed the DPI of 2 files to 300 dpi:")));

    const QJsonArray pages = readReport(reportFile).value("pages").toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 2);
    for (const QJsonValue& v : pages) {
      const QJsonObject p = v.toObject();
      BOOST_CHECK_EQUAL(p["dpi"].toObject().value("horizontal").toInt(), 300);
      BOOST_CHECK_EQUAL(p["dpiSource"].toString().toStdString(), "command-line");
    }

    // projectInfo now succeeds on the repaired project.
    out.clear();
    err.clear();
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::SUCCESS);
  }

  // 2. --apply imageEdits[].dpi repairs missing DPIs in existing projects, and combines cleanly
  // with --dpi-fix.
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString projectFile = makeTwoImageProject(dir, 0, 0);
    BOOST_REQUIRE(!projectFile.isEmpty());

    // Invalid image selector in imageEdits[].dpi -> USAGE_ERROR.
    {
      CommandLineRun::Options opts;
      opts.projectFile = projectFile;
      opts.lastStep = CommandLineRun::Options::MARGINS;
      opts.applyJson = QByteArray(R"json({
        "schemaVersion": 1,
        "imageEdits": [ { "images": [{ "file": "no_such_image.png" }], "dpi": 300 } ]
      })json");
      QString out;
      QString err;
      QTextStream outStream(&out);
      QTextStream errStream(&err);
      BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                        CommandLineRun::USAGE_ERROR);
    }

    // Partial fix without --dpi-fix leaves second image red -> PROJECT_UNUSABLE.
    {
      CommandLineRun::Options opts;
      opts.projectFile = projectFile;
      opts.lastStep = CommandLineRun::Options::MARGINS;
      opts.applyJson = QByteArray(R"json({
        "schemaVersion": 1,
        "imageEdits": [ { "images": [{ "file": "p1.png" }], "dpi": 400 } ]
      })json");
      QString out;
      QString err;
      QTextStream outStream(&out);
      QTextStream errStream(&err);
      BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                        CommandLineRun::PROJECT_UNUSABLE);
    }

    // --apply fixes p1.png to 400 DPI and --dpi-fix fixes remaining p2.png to 300 DPI.
    {
      const QString reportFile = dir.filePath("report_combo.json");
      CommandLineRun::Options opts;
      opts.projectFile = projectFile;
      opts.dpiFix = Dpi(300, 300);
      opts.lastStep = CommandLineRun::Options::MARGINS;
      opts.reportFile = reportFile;
      opts.applyJson = QByteArray(R"json({
        "schemaVersion": 1,
        "imageEdits": [ { "images": [{ "file": "p1.png" }], "dpi": 400 } ]
      })json");
      QString out;
      QString err;
      QTextStream outStream(&out);
      QTextStream errStream(&err);
      BOOST_CHECK_MESSAGE(
          CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
          err.toStdString());
      BOOST_CHECK(out.contains(QStringLiteral("Fixed the DPI of 1 file to 300 dpi:")));

      const QJsonArray pages = readReport(reportFile).value("pages").toArray();
      BOOST_REQUIRE_EQUAL(pages.size(), 2);
      BOOST_CHECK_EQUAL(pages[0].toObject().value("dpi").toObject().value("horizontal").toInt(), 400);
      BOOST_CHECK_EQUAL(pages[0].toObject().value("dpiSource").toString().toStdString(), "apply");
      BOOST_CHECK_EQUAL(pages[1].toObject().value("dpi").toObject().value("horizontal").toInt(), 300);
      BOOST_CHECK_EQUAL(pages[1].toObject().value("dpiSource").toString().toStdString(), "command-line");
    }
  }
}

BOOST_AUTO_TEST_CASE(test_apply_layout_direction_renames_output_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath(QStringLiteral("book.png")), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile startValues;
  startValues.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  const QString projectFile = dir.filePath(QStringLiteral("project.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  // Initial LTR run creates book_1L.tif and book_2R.tif.
  {
    QString out;
    QString err;
    BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::SUCCESS);
  }
  const QString ltrLeft = outDir + QStringLiteral("/book_1L.tif");
  const QString ltrRight = outDir + QStringLiteral("/book_2R.tif");
  const QString rtlLeft = outDir + QStringLiteral("/book_2L.tif");
  const QString rtlRight = outDir + QStringLiteral("/book_1R.tif");
  BOOST_REQUIRE(QFileInfo::exists(ltrLeft));
  BOOST_REQUIRE(QFileInfo::exists(ltrRight));
  const QByteArray leftBytes = Tests::readFile(ltrLeft);
  const QByteArray rightBytes = Tests::readFile(ltrRight);

  // Under --no-save, changing layoutDirection to RTL must NOT rename existing output files.
  {
    const QString probeOut = dir.filePath(QStringLiteral("probe_out"));
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.saveProject = false;
    opts.outputFolder = probeOut;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.applyJson = QByteArray(R"json({
      "schemaVersion": 1,
      "project": { "layoutDirection": "RTL" }
    })json");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    BOOST_CHECK(QFileInfo::exists(ltrLeft));
    BOOST_CHECK(QFileInfo::exists(ltrRight));
    BOOST_CHECK(!QFileInfo::exists(rtlLeft));
    BOOST_CHECK(!QFileInfo::exists(rtlRight));
    BOOST_CHECK(QFileInfo::exists(probeOut + QStringLiteral("/book_2L.tif")));
    BOOST_CHECK(QFileInfo::exists(probeOut + QStringLiteral("/book_1R.tif")));
  }

  // When saving (even stopping at margins before Output), changing LTR -> RTL renames _1L/_2R to _2L/_1R.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = QByteArray(R"json({
      "schemaVersion": 1,
      "project": { "layoutDirection": "RTL" }
    })json");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    BOOST_CHECK(!QFileInfo::exists(ltrLeft));
    BOOST_CHECK(!QFileInfo::exists(ltrRight));
    BOOST_CHECK(QFileInfo::exists(rtlLeft));
    BOOST_CHECK(QFileInfo::exists(rtlRight));
    BOOST_CHECK(Tests::readFile(rtlLeft) == leftBytes);
    BOOST_CHECK(Tests::readFile(rtlRight) == rightBytes);

    const ProjectReader::FileResult saved = ProjectReader::readFile(projectFile);
    BOOST_REQUIRE(saved.reader);
    BOOST_CHECK(saved.reader->pages()->layoutDirection() == Qt::RightToLeft);
  }
}

BOOST_AUTO_TEST_CASE(test_insert_image_positions_and_empty_project) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> initialFiles{
      Tests::saveTextPageScan(dir.filePath(QStringLiteral("p1.png")), 300),
      Tests::saveTextPageScan(dir.filePath(QStringLiteral("p2.png")), 300),
  };
  BOOST_REQUIRE(!initialFiles[0].imageInfo().empty() && !initialFiles[1].imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(initialFiles, outDir, QString(), startValues);
  const QString projectFile = dir.filePath(QStringLiteral("project.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  const QString p3 = dir.filePath(QStringLiteral("p3.png"));
  const QString p4 = dir.filePath(QStringLiteral("p4.png"));
  const QString b1 = dir.filePath(QStringLiteral("b1.png"));
  const QString b2 = dir.filePath(QStringLiteral("b2.png"));
  const QString a1 = dir.filePath(QStringLiteral("a1.png"));
  const QString a2 = dir.filePath(QStringLiteral("a2.png"));
  for (const QString& path : {p3, p4, b1, b2, a1, a2}) {
    BOOST_REQUIRE(!Tests::saveTextPageScan(path, 300).imageInfo().empty());
  }

  auto pageFileNames = [](const QString& proj) {
    const ProjectReader::FileResult res = ProjectReader::readFile(proj);
    BOOST_REQUIRE(res.reader);
    QStringList names;
    for (const PageInfo& info : res.reader->pages()->toPageSequence(PAGE_VIEW)) {
      names.append(QFileInfo(info.imageId().filePath()).fileName());
    }
    return names;
  };

  // 1. Insert at end (default, no anchor).
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {p3, p4};
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    const QStringList expected{QStringLiteral("p1.png"), QStringLiteral("p2.png"), QStringLiteral("p3.png"),
                               QStringLiteral("p4.png")};
    BOOST_CHECK(pageFileNames(projectFile) == expected);
  }

  // 2. Insert before filename "p2.png" preserves command-line order.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {b1, b2};
    opts.insertBefore = QStringLiteral("p2.png");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    const QStringList expected{QStringLiteral("p1.png"), QStringLiteral("b1.png"), QStringLiteral("b2.png"),
                               QStringLiteral("p2.png"), QStringLiteral("p3.png"), QStringLiteral("p4.png")};
    BOOST_CHECK(pageFileNames(projectFile) == expected);
  }

  // 3. Insert after 1-based index "1" (p1.png) preserves command-line order.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {a1, a2};
    opts.insertAfter = QStringLiteral("1");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    const QStringList expected{QStringLiteral("p1.png"), QStringLiteral("a1.png"), QStringLiteral("a2.png"),
                               QStringLiteral("b1.png"), QStringLiteral("b2.png"), QStringLiteral("p2.png"),
                               QStringLiteral("p3.png"), QStringLiteral("p4.png")};
    BOOST_CHECK(pageFileNames(projectFile) == expected);
  }

  // 4. Invalid anchors return USAGE_ERROR.
  for (const QString& badAnchor : {QStringLiteral("0"), QStringLiteral("99"), QStringLiteral("no_such.png")}) {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {dir.filePath(QStringLiteral("unused.png"))};
    opts.insertBefore = badAnchor;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);
  }

  // 5. Empty project (0 images) fails normally, but succeeds when inserting an image.
  {
    const QString emptyOut = dir.filePath(QStringLiteral("empty_out"));
    BOOST_REQUIRE(QDir().mkpath(emptyOut));
    const ProjectSession emptySession
        = ProjectSession::createNew(std::make_shared<ProjectPages>(), emptyOut, dir.path(), startValues);
    const QString emptyProject = dir.filePath(QStringLiteral("empty.ScanTailor"));
    BOOST_REQUIRE(emptySession.write(emptyProject));

    {
      QString out;
      QString err;
      BOOST_CHECK_EQUAL(run(emptyProject, &out, &err), CommandLineRun::PROJECT_UNUSABLE);
    }

    CommandLineRun::Options opts;
    opts.projectFile = emptyProject;
    opts.insertImages = {dir.filePath(QStringLiteral("p1.png"))};
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    BOOST_CHECK(pageFileNames(emptyProject) == QStringList({QStringLiteral("p1.png")}));
    BOOST_CHECK(QFileInfo::exists(emptyOut + QStringLiteral("/p1.tif")));
  }
}

BOOST_AUTO_TEST_CASE(test_insert_multipage_tiff_and_duplicate_rejection) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString p1 = dir.filePath(QStringLiteral("p1.png"));
  const QString p2 = dir.filePath(QStringLiteral("p2.png"));
  const std::vector<ImageFileInfo> initialFiles{Tests::saveTextPageScan(p1, 300), Tests::saveTextPageScan(p2, 300)};
  BOOST_REQUIRE(!initialFiles[0].imageInfo().empty() && !initialFiles[1].imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(initialFiles, outDir, QString(), startValues);
  const QString projectFile = dir.filePath(QStringLiteral("project.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  const QString multiTiff = dir.filePath(QStringLiteral("multi.tif"));
  QImage pageA(400, 600, QImage::Format_RGB888);
  pageA.fill(Qt::white);
  QImage pageB(400, 600, QImage::Format_RGB888);
  pageB.fill(Qt::white);
  BOOST_REQUIRE(writeTwoPageTiff(multiTiff, pageA, pageB));

  // Reject inserting duplicate already in project.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {p1};
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);
  }

  // Reject duplicates within insertImages itself.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {multiTiff, multiTiff};
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);
  }

  // Reject missing file with PROJECT_UNUSABLE.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {dir.filePath(QStringLiteral("does_not_exist.png"))};
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::PROJECT_UNUSABLE);
  }

  // Insert multi-page TIFF after p1.png -> expands all pages in order.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.insertImages = {multiTiff};
    opts.insertAfter = QStringLiteral("p1.png");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    const ProjectReader::FileResult saved = ProjectReader::readFile(projectFile);
    BOOST_REQUIRE(saved.reader);
    const PageSequence seq = saved.reader->pages()->toPageSequence(PAGE_VIEW);
    BOOST_REQUIRE_EQUAL(seq.numPages(), 4);
    BOOST_CHECK_EQUAL(QFileInfo(seq.pageAt(0).imageId().filePath()).fileName().toStdString(), "p1.png");
    BOOST_CHECK_EQUAL(QFileInfo(seq.pageAt(1).imageId().filePath()).fileName().toStdString(), "multi.tif");
    BOOST_CHECK_EQUAL(seq.pageAt(1).imageId().page(), 1);
    BOOST_CHECK_EQUAL(QFileInfo(seq.pageAt(2).imageId().filePath()).fileName().toStdString(), "multi.tif");
    BOOST_CHECK_EQUAL(seq.pageAt(2).imageId().page(), 2);
    BOOST_CHECK_EQUAL(QFileInfo(seq.pageAt(3).imageId().filePath()).fileName().toStdString(), "p2.png");
  }

  // Ambiguous filename anchor ("multi.tif" matches 2 images) is rejected with USAGE_ERROR,
  // while 1-based index ("2") resolves cleanly.
  {
    const QString extra = dir.filePath(QStringLiteral("extra.png"));
    BOOST_REQUIRE(!Tests::saveTextPageScan(extra, 300).imageInfo().empty());
    CommandLineRun::Options badOpts;
    badOpts.projectFile = projectFile;
    badOpts.lastStep = CommandLineRun::Options::MARGINS;
    badOpts.insertImages = {extra};
    badOpts.insertAfter = QStringLiteral("multi.tif");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(badOpts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);

    CommandLineRun::Options okOpts;
    okOpts.projectFile = projectFile;
    okOpts.lastStep = CommandLineRun::Options::MARGINS;
    okOpts.insertImages = {extra};
    okOpts.insertAfter = QStringLiteral("2");
    out.clear();
    err.clear();
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(okOpts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    const ProjectReader::FileResult saved = ProjectReader::readFile(projectFile);
    BOOST_REQUIRE(saved.reader);
    const PageSequence seq = saved.reader->pages()->toPageSequence(PAGE_VIEW);
    BOOST_REQUIRE_EQUAL(seq.numPages(), 5);
    BOOST_CHECK_EQUAL(QFileInfo(seq.pageAt(2).imageId().filePath()).fileName().toStdString(), "extra.png");
  }
}

BOOST_AUTO_TEST_CASE(test_insert_image_dpi_validation_and_repair) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QString noDpiImg = dir.filePath(QStringLiteral("nodpi.png"));
  BOOST_REQUIRE(!Tests::saveTextPageScan(noDpiImg, 1).imageInfo().empty());

  // 1. Without --dpi-fix, missing DPI on inserted image fails with PROJECT_UNUSABLE.
  {
    const QByteArray bytesBefore = Tests::readFile(projectFile);
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {noDpiImg};
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK_EQUAL(Tests::readFile(projectFile).toStdString(), bytesBefore.toStdString());
  }

  // 2. Red --dpi-fix value is rejected with PROJECT_UNUSABLE.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {noDpiImg};
    opts.dpiFix = Dpi(1, 1);
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::PROJECT_UNUSABLE);
  }

  // 3. With valid --dpi-fix, inserted image is repaired and reported with dpiSource="command-line".
  {
    const QString reportFile = dir.filePath(QStringLiteral("report.json"));
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.insertImages = {noDpiImg};
    opts.dpiFix = Dpi(300, 300);
    opts.reportFile = reportFile;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    const QJsonArray pages = readReport(reportFile).value(QStringLiteral("pages")).toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 2);
    BOOST_CHECK_EQUAL(
        pages[1].toObject().value(QStringLiteral("dpi")).toObject().value(QStringLiteral("horizontal")).toInt(), 300);
    BOOST_CHECK_EQUAL(pages[1].toObject().value(QStringLiteral("dpiSource")).toString().toStdString(), "command-line");
  }
}

BOOST_AUTO_TEST_CASE(test_remove_pages_whole_and_no_save) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{
      Tests::saveTextPageScan(dir.filePath(QStringLiteral("p1.png")), 300),
      Tests::saveTextPageScan(dir.filePath(QStringLiteral("p2.png")), 300),
  };
  BOOST_REQUIRE(!files[0].imageInfo().empty() && !files[1].imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  const QString projectFile = dir.filePath(QStringLiteral("project.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  {
    QString out;
    QString err;
    BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::SUCCESS);
  }
  const QString out1 = outDir + QStringLiteral("/p1.tif");
  const QString out2 = outDir + QStringLiteral("/p2.tif");
  BOOST_REQUIRE(QFileInfo::exists(out1));
  BOOST_REQUIRE(QFileInfo::exists(out2));

  // 1. Under --no-save, removing p1.png leaves project and output TIFFs untouched.
  {
    const QByteArray bytesBefore = Tests::readFile(projectFile);
    CommandLineRun::Options dryOpts;
    dryOpts.projectFile = projectFile;
    dryOpts.saveProject = false;
    dryOpts.lastStep = CommandLineRun::Options::MARGINS;
    dryOpts.removePages = QStringLiteral("1");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(dryOpts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    BOOST_CHECK_EQUAL(Tests::readFile(projectFile).toStdString(), bytesBefore.toStdString());
    BOOST_CHECK(QFileInfo::exists(out1));
    BOOST_CHECK(QFileInfo::exists(out2));
  }

  // 2. Saving run removes p1.png from project AND erases p1.tif while keeping p2.tif.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.removePages = QStringLiteral("p1.png");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    BOOST_CHECK(!QFileInfo::exists(out1));
    BOOST_CHECK(QFileInfo::exists(out2));

    const ProjectReader::FileResult saved = ProjectReader::readFile(projectFile);
    BOOST_REQUIRE(saved.reader);
    const PageSequence seq = saved.reader->pages()->toPageSequence(PAGE_VIEW);
    BOOST_REQUIRE_EQUAL(seq.numPages(), 1);
    BOOST_CHECK_EQUAL(QFileInfo(seq.pageAt(0).imageId().filePath()).fileName().toStdString(), "p2.png");
  }
}

BOOST_AUTO_TEST_CASE(test_remove_split_half_page_keeps_other_half) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath(QStringLiteral("spread.png")), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath(QStringLiteral("out"));
  BOOST_REQUIRE(QDir().mkpath(outDir));
  ProjectProfile startValues;
  startValues.defaults.pageSplit.layoutType = page_split::TWO_PAGES;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  const QString projectFile = dir.filePath(QStringLiteral("project.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  {
    QString out;
    QString err;
    BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::SUCCESS);
  }
  const QString leftTiff = outDir + QStringLiteral("/spread_1L.tif");
  const QString rightTiff = outDir + QStringLiteral("/spread_2R.tif");
  BOOST_REQUIRE(QFileInfo::exists(leftTiff));
  BOOST_REQUIRE(QFileInfo::exists(rightTiff));

  CommandLineRun::Options opts;
  opts.projectFile = projectFile;
  opts.lastStep = CommandLineRun::Options::MARGINS;
  opts.removePages = QStringLiteral("spread.png:L");
  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_MESSAGE(
      CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
      err.toStdString());

  BOOST_CHECK(!QFileInfo::exists(leftTiff));
  BOOST_CHECK(QFileInfo::exists(rightTiff));

  const ProjectReader::FileResult saved = ProjectReader::readFile(projectFile);
  BOOST_REQUIRE(saved.reader);
  const PageSequence seq = saved.reader->pages()->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(seq.numPages(), 1);
  BOOST_CHECK(seq.pageAt(0).id().subPage() == PageId::RIGHT_PAGE);
  BOOST_CHECK(seq.pageAt(0).leftHalfRemoved());
  BOOST_CHECK(!seq.pageAt(0).rightHalfRemoved());
}

BOOST_AUTO_TEST_CASE(test_remove_and_insert_combined_with_save_as_and_empty_guard) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  {
    QString out;
    QString err;
    BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::SUCCESS);
  }
  const QString oldOutTiff = dir.filePath(QStringLiteral("out/page.tif"));
  BOOST_REQUIRE(QFileInfo::exists(oldOutTiff));
  const QByteArray sourceBytesBefore = Tests::readFile(projectFile);

  // 1. Removing all pages without inserting a replacement fails with PROJECT_UNUSABLE and keeps files intact.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.removePages = QStringLiteral("1");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK_EQUAL(Tests::readFile(projectFile).toStdString(), sourceBytesBefore.toStdString());
    BOOST_CHECK(QFileInfo::exists(oldOutTiff));
  }

  // 2. Combined --remove-pages + --insert-image + --save-as leaves source project untouched and writes target.
  const QString replacement = dir.filePath(QStringLiteral("replacement.png"));
  BOOST_REQUIRE(!Tests::saveTextPageScan(replacement, 300).imageInfo().empty());
  const QString targetProject = dir.filePath(QStringLiteral("updated.ScanTailor"));
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.saveAs = targetProject;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.removePages = QStringLiteral("1");
    opts.insertImages = {replacement};
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    BOOST_CHECK_EQUAL(Tests::readFile(projectFile).toStdString(), sourceBytesBefore.toStdString());
    BOOST_CHECK(!QFileInfo::exists(oldOutTiff));
    BOOST_CHECK(QFileInfo::exists(dir.filePath(QStringLiteral("out/replacement.tif"))));

    const ProjectReader::FileResult saved = ProjectReader::readFile(targetProject);
    BOOST_REQUIRE(saved.reader);
    const PageSequence seq = saved.reader->pages()->toPageSequence(PAGE_VIEW);
    BOOST_REQUIRE_EQUAL(seq.numPages(), 1);
    BOOST_CHECK_EQUAL(QFileInfo(seq.pageAt(0).imageId().filePath()).fileName().toStdString(), "replacement.png");
  }
}

BOOST_AUTO_TEST_CASE(test_project_relinker_unit_semantics) {
  ProjectRelinker relinker;
  relinker.addPath(RelinkablePath(QStringLiteral("/old/a.tif"), RelinkablePath::File));
  relinker.addPath(RelinkablePath(QStringLiteral("/old/a.tif"), RelinkablePath::File));  // deduplicated
  relinker.addPath(RelinkablePath(QStringLiteral("/old2/c.tif"), RelinkablePath::File));
  relinker.addPath(RelinkablePath(QStringLiteral("/old/out"), RelinkablePath::Dir));
  relinker.addPath(RelinkablePath(QStringLiteral("/ignored/out2"), RelinkablePath::Dir));

  BOOST_REQUIRE_EQUAL(relinker.files().size(), 2U);
  BOOST_CHECK_EQUAL(relinker.origOutputDir().toStdString(), "/old/out");
  BOOST_CHECK_EQUAL(relinker.outputDir().toStdString(), "/old/out");

  // Prefix replacement respects directory boundary (/old does not match /old2).
  ProjectRelinker::Merge merge;
  BOOST_REQUIRE(relinker.replacePrefix(QStringLiteral("/old"), QStringLiteral("/new"), &merge));
  BOOST_CHECK_EQUAL(merge.count, 0);
  BOOST_CHECK_EQUAL(relinker.files()[0].origPath.toStdString(), "/old/a.tif");
  BOOST_CHECK_EQUAL(relinker.files()[0].path.toStdString(), "/new/a.tif");
  BOOST_CHECK_EQUAL(relinker.files()[1].path.toStdString(), "/old2/c.tif");
  BOOST_CHECK_EQUAL(relinker.outputDir().toStdString(), "/new/out");

  // Merge collision leaves state untouched.
  BOOST_CHECK(!relinker.replacePrefix(QStringLiteral("/old2/c.tif"), QStringLiteral("/new/a.tif"), &merge));
  BOOST_CHECK_EQUAL(merge.count, 1);
  BOOST_CHECK_EQUAL(merge.newPath.toStdString(), "/new/a.tif");
  BOOST_CHECK((merge.origPath1 == QStringLiteral("/old/a.tif") && merge.origPath2 == QStringLiteral("/old2/c.tif"))
              || (merge.origPath1 == QStringLiteral("/old2/c.tif") && merge.origPath2 == QStringLiteral("/old/a.tif")));
  BOOST_CHECK_EQUAL(relinker.files()[1].path.toStdString(), "/old2/c.tif");

  // Unmapped path matching a relinked target gets "|removed" marker.
  const std::shared_ptr<AbstractRelinker> abstractRelinker = relinker.buildRelinker();
  BOOST_CHECK_EQUAL(
      abstractRelinker->substitutionPathFor(RelinkablePath(QStringLiteral("/old/a.tif"), RelinkablePath::File))
          .toStdString(),
      "/new/a.tif");
  BOOST_CHECK_EQUAL(
      abstractRelinker->substitutionPathFor(RelinkablePath(QStringLiteral("/new/a.tif"), RelinkablePath::File))
          .toStdString(),
      "/new/a.tif|removed");
}

BOOST_AUTO_TEST_CASE(test_relink_moved_project_no_save_then_save_and_run) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString oldScansDir = dir.filePath(QStringLiteral("old_scans"));
  const QString newScansDir = dir.filePath(QStringLiteral("new_scans"));
  const QString oldOutDir = dir.filePath(QStringLiteral("old_out"));
  const QString newOutDir = dir.filePath(QStringLiteral("new_out"));
  QDir().mkpath(oldScansDir);
  QDir().mkpath(oldOutDir);
  QDir().mkpath(newOutDir);

  const std::vector<ImageFileInfo> files{
      Tests::saveTextPageScan(QDir(oldScansDir).filePath(QStringLiteral("page1.png")), 300),
      Tests::saveTextPageScan(QDir(oldScansDir).filePath(QStringLiteral("page2.png")), 300)};
  BOOST_REQUIRE(!files[0].imageInfo().empty());
  BOOST_REQUIRE(!files[1].imageInfo().empty());

  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(files, oldOutDir, QString(), startValues);
  session.stages->processingOptions()->ocr.languages = QStringList();
  session.stages->processingOptions()->pdf.textLayer = false;
  const QString projectFile = dir.filePath(QStringLiteral("book.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  // Move scans folder and remove old output folder.
  BOOST_REQUIRE(QDir().rename(oldScansDir, newScansDir));
  BOOST_REQUIRE(QDir(oldOutDir).removeRecursively());

  // --project-info refuses because project needs relinking.
  {
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::PROJECT_UNUSABLE);
    BOOST_CHECK(err.contains(QStringLiteral("relink")));
  }

  const QByteArray bytesBefore = Tests::readFile(projectFile);

  // --relink --no-save inspects missing files and original paths without modifying the project file.
  {
    CommandLineRun::RelinkOptions opts;
    opts.projectFile = projectFile;
    opts.saveProject = false;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(CommandLineRun::relinkProject(opts, outStream, errStream) == CommandLineRun::SUCCESS,
                        err.toStdString());
    BOOST_CHECK_EQUAL(Tests::readFile(projectFile).toStdString(), bytesBefore.toStdString());

    const QJsonDocument doc = QJsonDocument::fromJson(out.toUtf8());
    BOOST_REQUIRE(doc.isObject());
    const QJsonObject root = doc.object();
    BOOST_CHECK_EQUAL(root["schemaVersion"].toInt(), 1);
    BOOST_CHECK_EQUAL(root["saved"].toBool(), false);
    BOOST_CHECK_EQUAL(root["outputFolderExists"].toBool(), false);
    BOOST_CHECK_EQUAL(root["missingCount"].toInt(), 2);
    BOOST_CHECK_EQUAL(root["relinkedCount"].toInt(), 0);
    const QJsonArray jsonFiles = root["files"].toArray();
    BOOST_REQUIRE_EQUAL(jsonFiles.size(), 2);
    BOOST_CHECK_EQUAL(
        jsonFiles[0].toObject().value("origPath").toString().toStdString(),
        QDir::toNativeSeparators(RelinkablePath::normalize(QDir(oldScansDir).filePath("page1.png"))).toStdString());
    BOOST_CHECK_EQUAL(jsonFiles[0].toObject().value("exists").toBool(), false);
    BOOST_CHECK_EQUAL(jsonFiles[0].toObject().value("changed").toBool(), false);
  }

  // --relink --relink-prefix old=new --output-folder newOut persists changes and makes project runnable.
  {
    CommandLineRun::RelinkOptions opts;
    opts.projectFile = projectFile;
    opts.prefixMappings.emplace_back(oldScansDir, newScansDir);
    opts.outputFolder = newOutDir;
    opts.saveProject = true;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(CommandLineRun::relinkProject(opts, outStream, errStream) == CommandLineRun::SUCCESS,
                        err.toStdString());

    const QJsonDocument doc = QJsonDocument::fromJson(out.toUtf8());
    BOOST_REQUIRE(doc.isObject());
    const QJsonObject root = doc.object();
    BOOST_CHECK_EQUAL(root["schemaVersion"].toInt(), 1);
    BOOST_CHECK_EQUAL(root["saved"].toBool(), true);
    BOOST_CHECK_EQUAL(root["outputFolder"].toString().toStdString(),
                      QDir::toNativeSeparators(RelinkablePath::normalize(newOutDir)).toStdString());
    BOOST_CHECK_EQUAL(root["outputFolderExists"].toBool(), true);
    BOOST_CHECK_EQUAL(root["missingCount"].toInt(), 0);
    BOOST_CHECK_EQUAL(root["relinkedCount"].toInt(), 2);
    const QJsonArray jsonFiles = root["files"].toArray();
    BOOST_REQUIRE_EQUAL(jsonFiles.size(), 2);
    BOOST_CHECK_EQUAL(jsonFiles[0].toObject().value("exists").toBool(), true);
    BOOST_CHECK_EQUAL(jsonFiles[0].toObject().value("changed").toBool(), true);
  }

  // Subsequent --project-info and run succeed, writing outputs into newOutDir.
  {
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream) == CommandLineRun::SUCCESS,
        infoErr.toStdString());
    const QJsonObject infoRoot = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    BOOST_CHECK_EQUAL(infoRoot["outputFolder"].toString().toStdString(),
                      QDir::toNativeSeparators(RelinkablePath::normalize(newOutDir)).toStdString());

    QString runOut;
    QString runErr;
    BOOST_CHECK_MESSAGE(run(projectFile, &runOut, &runErr) == CommandLineRun::SUCCESS, runErr.toStdString());
    BOOST_CHECK(QFileInfo::exists(QDir(newOutDir).filePath(QStringLiteral("page1.tif"))));
    BOOST_CHECK(QFileInfo::exists(QDir(newOutDir).filePath(QStringLiteral("page2.tif"))));
  }
}

BOOST_AUTO_TEST_CASE(test_relink_single_file_merge_collision_and_save_as) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString scansDir = dir.filePath(QStringLiteral("scans"));
  const QString altDir = dir.filePath(QStringLiteral("alt"));
  const QString outDir = dir.filePath(QStringLiteral("out"));
  QDir().mkpath(scansDir);
  QDir().mkpath(altDir);
  QDir().mkpath(outDir);

  const QString fileA = QDir(scansDir).filePath(QStringLiteral("a.png"));
  const QString fileB = QDir(scansDir).filePath(QStringLiteral("b.png"));
  const QString fileMovedA = QDir(altDir).filePath(QStringLiteral("a_renamed.png"));
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(fileA, 300), Tests::saveTextPageScan(fileB, 300)};
  BOOST_REQUIRE(!files[0].imageInfo().empty());
  BOOST_REQUIRE(!files[1].imageInfo().empty());

  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);
  const ImageId idA(fileA);
  session.stages->fixOrientationFilter()->settings()->applyRotation(idA, OrthogonalRotation(90));
  const QString projectFile = dir.filePath(QStringLiteral("single.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));

  // Move only a.png to alt/a_renamed.png.
  BOOST_REQUIRE(QFile::rename(fileA, fileMovedA));
  const QByteArray origBytes = Tests::readFile(projectFile);

  // 1. Merge collision (mapping a.png to b.png) returns USAGE_ERROR and leaves project untouched.
  {
    CommandLineRun::RelinkOptions opts;
    opts.projectFile = projectFile;
    opts.prefixMappings.emplace_back(fileA, fileB);
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::relinkProject(opts, outStream, errStream), CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(out.isEmpty());
    BOOST_CHECK(!err.isEmpty());
    BOOST_CHECK_EQUAL(Tests::readFile(projectFile).toStdString(), origBytes.toStdString());
  }

  // 2. Single-file relink with --save-as leaves original .ScanTailor untouched and preserves per-image settings.
  const QString copyProject = dir.filePath(QStringLiteral("copy.ScanTailor"));
  {
    CommandLineRun::RelinkOptions opts;
    opts.projectFile = projectFile;
    opts.prefixMappings.emplace_back(fileA, fileMovedA);
    opts.saveAs = copyProject;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(CommandLineRun::relinkProject(opts, outStream, errStream) == CommandLineRun::SUCCESS,
                        err.toStdString());
    BOOST_CHECK_EQUAL(Tests::readFile(projectFile).toStdString(), origBytes.toStdString());

    const QJsonObject root = QJsonDocument::fromJson(out.toUtf8()).object();
    BOOST_CHECK_EQUAL(root["projectFile"].toString().toStdString(),
                      QDir::toNativeSeparators(QFileInfo(copyProject).absoluteFilePath()).toStdString());
    BOOST_CHECK_EQUAL(root["saved"].toBool(), true);
    BOOST_CHECK_EQUAL(root["missingCount"].toInt(), 0);
    BOOST_CHECK_EQUAL(root["relinkedCount"].toInt(), 1);

    const ProjectReader::FileResult saved = ProjectReader::readFile(copyProject);
    BOOST_REQUIRE(saved.reader);
    const ProjectSession loaded
        = ProjectSession::load(*saved.reader, ProjectProfile(), ProjectSession::LoadMode::WithoutSideEffects, false);
    BOOST_CHECK_EQUAL(
        loaded.stages->fixOrientationFilter()->settings()->getRotationFor(ImageId(fileMovedA)).toDegrees(), 90);
  }
}

BOOST_AUTO_TEST_CASE(test_relink_allows_missing_dpi_and_respects_project_lock) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString oldDir = dir.filePath(QStringLiteral("old"));
  const QString newDir = dir.filePath(QStringLiteral("new"));
  const QString outDir = dir.filePath(QStringLiteral("out"));
  QDir().mkpath(oldDir);
  QDir().mkpath(outDir);

  ImageFileInfo noDpiFile = Tests::saveTextPageScan(QDir(oldDir).filePath(QStringLiteral("nodpi.png")), 0);
  BOOST_REQUIRE(!noDpiFile.imageInfo().empty());
  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles({noDpiFile}, outDir, QString(), startValues);
  const QString projectFile = dir.filePath(QStringLiteral("nodpi.ScanTailor"));
  BOOST_REQUIRE(session.write(projectFile));
  BOOST_REQUIRE(QDir().rename(oldDir, newDir));

  // Locked project refuses relink with PROJECT_LOCKED.
  {
    ProjectLock lock;
    BOOST_REQUIRE(lock.acquire(projectFile));
    CommandLineRun::RelinkOptions opts;
    opts.projectFile = projectFile;
    opts.prefixMappings.emplace_back(oldDir, newDir);
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::relinkProject(opts, outStream, errStream), CommandLineRun::PROJECT_LOCKED);
    BOOST_CHECK(out.isEmpty());
  }

  // Unlocked project relinks cleanly even though DPI is missing.
  {
    CommandLineRun::RelinkOptions opts;
    opts.projectFile = projectFile;
    opts.prefixMappings.emplace_back(oldDir, newDir);
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(CommandLineRun::relinkProject(opts, outStream, errStream) == CommandLineRun::SUCCESS,
                        err.toStdString());
    const QJsonObject root = QJsonDocument::fromJson(out.toUtf8()).object();
    BOOST_CHECK_EQUAL(root["missingCount"].toInt(), 0);
    BOOST_CHECK_EQUAL(root["relinkedCount"].toInt(), 1);
  }
}

BOOST_AUTO_TEST_CASE(test_render_contact_sheet_rejects_oversized_and_overflow_geometry) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  const ProjectReader::FileResult readRes = ProjectReader::readFile(projectFile);
  BOOST_REQUIRE(readRes.reader);
  const ProjectSession session
      = ProjectSession::load(*readRes.reader, ProjectProfile(), ProjectSession::LoadMode::WithoutSideEffects, false);
  const PageSequence seq = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_GT(seq.numPages(), 0);

  std::vector<std::pair<int, PageInfo>> manyPages;
  manyPages.reserve(2000);
  for (int i = 0; i < 2000; ++i) {
    manyPages.emplace_back(i, seq.pageAt(0));
  }

  PreviewRenderer::ContactSheetOptions oversized;
  oversized.columns = 4;
  oversized.tileSize = 800;
  const PreviewRenderer::ContactSheetResult res1 = PreviewRenderer::renderContactSheet(session, manyPages, oversized);
  BOOST_CHECK(!res1.ok());
  BOOST_CHECK(!res1.error.isEmpty());
  BOOST_CHECK(res1.image.isNull());

  PreviewRenderer::ContactSheetOptions maxTile;
  maxTile.columns = 1;
  maxTile.tileSize = std::numeric_limits<int>::max();
  const PreviewRenderer::ContactSheetResult res2
      = PreviewRenderer::renderContactSheet(session, {{0, seq.pageAt(0)}}, maxTile);
  BOOST_CHECK(!res2.ok());
  BOOST_CHECK(!res2.error.isEmpty());
  BOOST_CHECK(res2.image.isNull());
}

BOOST_AUTO_TEST_CASE(test_command_line_warns_on_unc_project_paths) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = QDir(dir.path()).absoluteFilePath("unc.ScanTailor");
  QFile f(projectFile);
  BOOST_REQUIRE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
  f.write(R"xml(
<project version="3" outputDirectory="//nonexistent.invalid/share/out" layoutDirection="LTR">
  <directories>
    <directory id="1" path="\\nonexistent.invalid\share\scans"/>
  </directories>
  <files/>
  <images/>
  <pages/>
</project>
)xml");
  f.close();

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, outStream, errStream), CommandLineRun::PROJECT_UNUSABLE);
  BOOST_CHECK(err.contains(QLatin1String("network (UNC) paths")));
  BOOST_CHECK(err.contains(QLatin1String("nonexistent.invalid")));
}

BOOST_AUTO_TEST_CASE(test_relink_hardening_unc_case_and_cli_validation) {
  // Invalid paths normalizing to empty are ignored by ProjectRelinker::addPath.
  ProjectRelinker relinker;
  relinker.addPath(RelinkablePath(QStringLiteral("../invalid"), RelinkablePath::File));
  BOOST_CHECK(relinker.files().empty());

#ifdef _WIN32
  BOOST_CHECK(RelinkablePath::normalize(QStringLiteral("//server/share/..")).isEmpty());
  BOOST_CHECK_EQUAL(RelinkablePath::normalize(QStringLiteral("//server/share/sub/..")).toStdString(), "//server/share");

  relinker.addPath(RelinkablePath(QStringLiteral("C:/Scans/A.tif"), RelinkablePath::File));
  relinker.addPath(RelinkablePath(QStringLiteral("D:/Archiv/a.tif"), RelinkablePath::File));
  ProjectRelinker::Merge merge;
  BOOST_CHECK(!relinker.replacePrefix(QStringLiteral("c:/scans"), QStringLiteral("d:/archiv"), &merge));
  BOOST_CHECK_EQUAL(merge.count, 1);

  ProjectRelinker winCase;
  winCase.addPath(RelinkablePath(QStringLiteral("C:/Scans/Page1.tif"), RelinkablePath::File));
  winCase.addPath(RelinkablePath(QStringLiteral("C:/Scans/out"), RelinkablePath::Dir));
  BOOST_REQUIRE(winCase.replacePrefix(QStringLiteral("c:/scans"), QStringLiteral("E:/Moved"), &merge));
  BOOST_CHECK_EQUAL(winCase.files()[0].path.toStdString(), "E:/Moved/Page1.tif");
  BOOST_CHECK_EQUAL(winCase.outputDir().toStdString(), "E:/Moved/out");
#endif

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString regularFile = dir.filePath("not_a_dir.txt");
  BOOST_REQUIRE(Tests::writeFile(regularFile, "file"));
  const QString dummyProj = dir.filePath("dummy.ScanTailor");
  BOOST_REQUIRE(Tests::writeFile(dummyProj, "<project version=\"3\"/>"));

  {
    CommandLineRun::RelinkOptions opts;
    opts.projectFile = dummyProj;
    opts.outputFolder = regularFile;
    opts.saveProject = false;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::relinkProject(opts, outStream, errStream), CommandLineRun::USAGE_ERROR);
  }
  {
    CommandLineRun::RelinkOptions opts;
    opts.projectFile = dummyProj;
    opts.prefixMappings.emplace_back(dir.path(), QStringLiteral("relative/target"));
    opts.saveProject = false;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::relinkProject(opts, outStream, errStream), CommandLineRun::USAGE_ERROR);
  }
}

BOOST_AUTO_TEST_CASE(apply_despeckle_validation_accepts_grid_and_names_and_rejects_invalid_values) {
  const auto parseOne
      = [](const QString& key, const QString& jsonValue, ProjectEditApplier::Document* doc, QString* error) {
          const QByteArray payload
              = QStringLiteral(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"%1":%2}}]})json")
                    .arg(key, jsonValue)
                    .toUtf8();
          return ProjectEditApplier::parse(payload, doc, error);
        };

  for (const auto& [jsonValue, expected] : std::vector<std::pair<QString, double>>{
           {QStringLiteral("0"), 0.0},
           {QStringLiteral("0.0"), 0.0},
           {QStringLiteral("0.5"), 0.5},
           {QStringLiteral("0.6"), 0.6},
           {QStringLiteral("1.0"), 1.0},
           {QStringLiteral("2.0"), 2.0},
           {QStringLiteral("3.0"), 3.0},
           {QStringLiteral("3.1"), 3.1},
           {QStringLiteral("3.5"), 3.5},
           {QStringLiteral("\"off\""), 0.0},
           {QStringLiteral("\" Off \""), 0.0},
           {QStringLiteral("\"cautious\""), 1.0},
           {QStringLiteral("\"CAUTIOUS\""), 1.0},
           {QStringLiteral("\"normal\""), 2.0},
           {QStringLiteral("\" Normal \""), 2.0},
           {QStringLiteral("\"aggressive\""), 3.0},
           {QStringLiteral("\" AGGRESSIVE \""), 3.0},
       }) {
    for (const QString& key : {QStringLiteral("despeckle"), QStringLiteral("despeckleLevel")}) {
      ProjectEditApplier::Document doc;
      QString err;
      BOOST_REQUIRE_MESSAGE(parseOne(key, jsonValue, &doc, &err), err.toStdString());
      BOOST_REQUIRE_EQUAL(doc.edits.size(), 1u);
      BOOST_REQUIRE(doc.edits[0].patches.output.has_value());
      output::OutputOptions options;
      doc.edits[0].patches.output->applyTo(options);
      BOOST_CHECK_EQUAL(options.despeckleLevel, expected);
    }
  }

  for (const QString& outOfRange : {QStringLiteral("-0.1"), QStringLiteral("0.1"), QStringLiteral("0.4"),
                                    QStringLiteral("3.55"), QStringLiteral("3.6"), QStringLiteral("10.0")}) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!parseOne(QStringLiteral("despeckle"), outOfRange, &doc, &err), outOfRange.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("out of range")), err.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("0, 0.5..3.5 in 0.1 steps, or off/cautious/normal/aggressive")),
                        err.toStdString());
  }

  for (const QString& badStep : {QStringLiteral("0.55"), QStringLiteral("1.25"), QStringLiteral("3.45")}) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!parseOne(QStringLiteral("despeckleLevel"), badStep, &doc, &err), badStep.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("Invalid despeckle step")), err.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("0, 0.5..3.5 in 0.1 steps, or off/cautious/normal/aggressive")),
                        err.toStdString());
  }

  for (const QString& badTypeOrName : {QStringLiteral("\"strong\""), QStringLiteral("true"), QStringLiteral("null")}) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!parseOne(QStringLiteral("despeckle"), badTypeOrName, &doc, &err), badTypeOrName.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("Invalid despeckle value")), err.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("0, 0.5..3.5 in 0.1 steps, or off/cautious/normal/aggressive")),
                        err.toStdString());
  }

  {
    ProjectEditApplier::Document doc;
    QString err;
    const QByteArray bothKeys
        = R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"despeckle":"normal","despeckleLevel":2.0}}]})json";
    BOOST_CHECK(!ProjectEditApplier::parse(bothKeys, &doc, &err));
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("either despeckle or despeckleLevel")), err.toStdString());
  }
}

BOOST_AUTO_TEST_SUITE_END()
