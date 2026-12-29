// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineTestHelpers.h"

using namespace cli_test;

BOOST_FIXTURE_TEST_SUITE(CommandLineRunTestSuite, ScopedDefaultProfile)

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

BOOST_AUTO_TEST_SUITE_END()
