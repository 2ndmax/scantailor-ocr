// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineTestHelpers.h"

using namespace cli_test;

BOOST_FIXTURE_TEST_SUITE(CommandLineFolderModeTestSuite, ScopedDefaultProfile)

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

BOOST_AUTO_TEST_SUITE_END()
