// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineTestHelpers.h"

using namespace cli_test;

BOOST_FIXTURE_TEST_SUITE(CommandLinePageEditsAndRelinkTestSuite, ScopedDefaultProfile)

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

BOOST_AUTO_TEST_SUITE_END()
