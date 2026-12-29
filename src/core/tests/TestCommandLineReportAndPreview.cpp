// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineTestHelpers.h"

using namespace cli_test;

BOOST_FIXTURE_TEST_SUITE(CommandLineReportAndPreviewTestSuite, ScopedDefaultProfile)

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

BOOST_AUTO_TEST_SUITE_END()
