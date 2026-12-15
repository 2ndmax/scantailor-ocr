// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ImageFileInfo.h>
#include <ImageInfo.h>
#include <ImageMetadata.h>
#include <ProjectFiles.h>
#include <ProjectPages.h>

#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <boost/test/unit_test.hpp>

namespace {
bool createFile(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly);
}
}  // namespace

BOOST_AUTO_TEST_SUITE(ProjectFilesTestSuite)

BOOST_AUTO_TEST_CASE(test_extension_is_added_once) {
  BOOST_CHECK(project_files::withProjectExtension("C:/Scans/Buch") == "C:/Scans/Buch.ScanTailor");
  BOOST_CHECK(project_files::withProjectExtension("C:/Scans/Buch.ScanTailor") == "C:/Scans/Buch.ScanTailor");
  BOOST_CHECK(project_files::withProjectExtension("C:/Scans/Buch.scantailor") == "C:/Scans/Buch.scantailor");
  BOOST_CHECK(project_files::withProjectExtension("C:/Scans/Buch.txt") == "C:/Scans/Buch.txt.ScanTailor");
  BOOST_CHECK(project_files::withProjectExtension(QString()).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_new_project_is_named_like_its_folder) {
  BOOST_CHECK(project_files::defaultProjectFile("C:/Scans/Buch/") == "C:/Scans/Buch/Buch.ScanTailor");
  BOOST_CHECK(project_files::defaultOutputDir("C:/Scans/Buch/") == "C:/Scans/Buch/out");
}

BOOST_AUTO_TEST_CASE(test_relative_input_dir_resolves_folder_name) {
  struct CurrentDirGuard {
    CurrentDirGuard() : m_previous(QDir::currentPath()) {}
    ~CurrentDirGuard() { QDir::setCurrent(m_previous); }
    QString m_previous;
  };
  const QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString sub = dir.filePath("mybook/sub");
  BOOST_REQUIRE(QDir().mkpath(sub));

  const CurrentDirGuard guard;
  BOOST_REQUIRE(QDir::setCurrent(sub));
  BOOST_CHECK(project_files::defaultProjectFile(".") == "sub.ScanTailor");
  BOOST_CHECK(project_files::defaultProjectFile("..") == "../mybook.ScanTailor");
}

BOOST_AUTO_TEST_CASE(test_export_goes_next_to_the_project_file) {
  // An absolute path on every system: "C:/Scans" would be relative on Linux and macOS.
  const QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString scans = dir.path();
  BOOST_CHECK(project_files::defaultExportBase(scans + "/Buch.ScanTailor", scans + "/out") == scans + "/Buch");
  BOOST_CHECK(project_files::defaultExportBase(scans + "/Band.1.ScanTailor", scans + "/out") == scans + "/Band.1");
  // Unsaved: next to the output folder, named like the folder containing it.
  BOOST_CHECK(project_files::defaultExportBase(QString(), scans + "/Buch/out") == scans + "/Buch/Buch");
}

#ifdef Q_OS_WIN
// A drive root has no folder name.
BOOST_AUTO_TEST_CASE(test_project_in_drive_root_gets_a_name) {
  BOOST_CHECK(project_files::defaultProjectFile("D:/") == "D:/project.ScanTailor");
}
#endif

BOOST_AUTO_TEST_CASE(test_only_images_directly_in_the_folder_are_listed) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QDir root(dir.path());
  BOOST_REQUIRE(root.mkdir("sub"));
  BOOST_REQUIRE(root.mkdir("folder.png"));
  for (const char* name : {"a.png", "b.TIF", "c.jp2", "d.txt", "e.ScanTailor", "sub/f.png"}) {
    BOOST_REQUIRE(createFile(root.absoluteFilePath(name)));
  }

  QStringList names;
  for (const QFileInfo& file : project_files::importableImagesIn(dir.path())) {
    names.push_back(file.fileName());
  }
  names.sort(Qt::CaseInsensitive);
  BOOST_CHECK(names == QStringList({"a.png", "b.TIF", "c.jp2"}));
}

BOOST_AUTO_TEST_CASE(test_missing_image_means_project_was_moved) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QDir root(dir.path());
  const QString present = root.absoluteFilePath("present.png");
  BOOST_REQUIRE(createFile(present));
  const ImageMetadata metadata(QSize(2000, 3000), Dpi(300, 300));
  const QString outDir = root.absoluteFilePath("out");

  // Both halves of a split image are one file, checked once.
  const ProjectPages inPlace({ImageInfo(ImageId(present), metadata, 2, false, false)}, Qt::LeftToRight);
  BOOST_CHECK(project_files::allImagesExist(inPlace));
  BOOST_CHECK(project_files::isProjectInPlace(inPlace, outDir, QString()));
  // The folder the output folder belongs into is gone.
  BOOST_CHECK(!project_files::isProjectInPlace(inPlace, root.absoluteFilePath("gone/out"), QString()));

  const ProjectPages moved({ImageInfo(ImageId(present), metadata, 1, false, false),
                            ImageInfo(ImageId(root.absoluteFilePath("missing.png")), metadata, 1, false, false)},
                           Qt::LeftToRight);
  BOOST_CHECK(!project_files::allImagesExist(moved));
  BOOST_CHECK(!project_files::isProjectInPlace(moved, outDir, QString()));
}

// Relinking is needed as soon as the output folder or one image is missing.
BOOST_AUTO_TEST_CASE(test_needs_relinking) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QDir root(dir.path());
  const QString present = root.absoluteFilePath("present.png");
  BOOST_REQUIRE(createFile(present));
  const ImageMetadata metadata(QSize(2000, 3000), Dpi(300, 300));
  const QString outDir = root.absoluteFilePath("out");
  BOOST_REQUIRE(root.mkdir("out"));

  const ProjectPages complete({ImageInfo(ImageId(present), metadata, 1, false, false)}, Qt::LeftToRight);
  BOOST_CHECK(!project_files::needsRelinking(complete, outDir));
  BOOST_CHECK(project_files::needsRelinking(complete, root.absoluteFilePath("gone")));

  const ProjectPages moved({ImageInfo(ImageId(root.absoluteFilePath("missing.png")), metadata, 1, false, false)},
                           Qt::LeftToRight);
  BOOST_CHECK(project_files::needsRelinking(moved, outDir));
}

// Without images only the input folder tells whether the project is where it was.
BOOST_AUTO_TEST_CASE(test_empty_project_is_in_place_with_its_input_folder) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QDir root(dir.path());
  const QString outDir = root.absoluteFilePath("out");
  const ProjectPages empty;

  BOOST_CHECK(project_files::isProjectInPlace(empty, outDir, dir.path()));
  BOOST_CHECK(!project_files::isProjectInPlace(empty, outDir, QString()));
  BOOST_CHECK(!project_files::isProjectInPlace(empty, outDir, root.absoluteFilePath("gone")));
}

BOOST_AUTO_TEST_CASE(test_backup_does_not_overwrite_an_earlier_one) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QDir root(dir.path());
  const QString project = root.absoluteFilePath("Buch.ScanTailor");

  BOOST_CHECK(project_files::backupFilePath(project) == root.absoluteFilePath("Buch_BACKUP.ScanTailor"));
  BOOST_REQUIRE(createFile(root.absoluteFilePath("Buch_BACKUP.ScanTailor")));
  BOOST_CHECK(project_files::backupFilePath(project) == root.absoluteFilePath("Buch_BACKUP_2.ScanTailor"));
  BOOST_REQUIRE(createFile(root.absoluteFilePath("Buch_BACKUP_2.ScanTailor")));
  BOOST_CHECK(project_files::backupFilePath(project) == root.absoluteFilePath("Buch_BACKUP_3.ScanTailor"));
}

BOOST_AUTO_TEST_CASE(test_image_path_keys_normalize_and_collect_project_images) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QDir root(dir.path());
  BOOST_REQUIRE(root.mkdir("sub"));

  const QString direct = root.absoluteFilePath("page1.png");
  const QString dotDot = root.absoluteFilePath("sub/../page1.png");
  BOOST_CHECK(project_files::imagePathKey(QString()).isEmpty());
  BOOST_CHECK(project_files::imagePathKey(direct) == project_files::imagePathKey(dotDot));
#ifdef Q_OS_WIN
  BOOST_CHECK(project_files::imagePathKey(direct)
              == project_files::imagePathKey(root.absoluteFilePath("PAGE1.PNG")));
#endif

  const ImageMetadata metadata(QSize(1000, 1500), Dpi(300, 300));
  const ProjectPages pages({ImageInfo(ImageId(dotDot), metadata, 2, false, false),
                            ImageInfo(ImageId(root.absoluteFilePath("page2.png")), metadata, 1, false, false)},
                           Qt::LeftToRight);
  const QSet<QString> keys = project_files::projectImagePathKeys(pages);
  BOOST_CHECK_EQUAL(keys.size(), 2);
  BOOST_CHECK(keys.contains(project_files::imagePathKey(direct)));
  BOOST_CHECK(keys.contains(project_files::imagePathKey(root.absoluteFilePath("page2.png"))));
}

BOOST_AUTO_TEST_CASE(test_dpi_inspection_and_folder_comparison) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QDir root(dir.path());
  BOOST_REQUIRE(root.mkdir("input"));
  BOOST_REQUIRE(root.mkdir("other"));

  const QString inputDir = root.absoluteFilePath("input");
  const QString inputDotDot = root.absoluteFilePath("other/../input");
  const QString missingNonExistent = root.absoluteFilePath("new_out");
  const QString missingNonExistentDotDot = root.absoluteFilePath("other/../new_out");

  BOOST_CHECK(!project_files::isSameFolder(QString(), inputDir));
  BOOST_CHECK(!project_files::isSameFolder(inputDir, QString()));
  BOOST_CHECK(project_files::isSameFolder(inputDir, inputDotDot));
  BOOST_CHECK(project_files::isSameFolder(missingNonExistent, missingNonExistentDotDot));
  BOOST_CHECK(!project_files::isSameFolder(inputDir, root.absoluteFilePath("other")));
#ifdef Q_OS_WIN
  BOOST_CHECK(project_files::isSameFolder(inputDir, root.absoluteFilePath("INPUT")));
#endif

  const QFileInfo okFile(root.absoluteFilePath("ok.png"));
  const QFileInfo yellowFile(root.absoluteFilePath("yellow.png"));
  const QFileInfo mixedMultiFile(root.absoluteFilePath("mixed.tif"));
  const ImageMetadata okMeta(QSize(2000, 3000), Dpi(300, 300));
  const ImageMetadata yellowMeta(QSize(2000, 3000), Dpi(120, 120));
  const ImageMetadata missingMeta(QSize(2000, 3000), Dpi());

  const std::vector<ImageFileInfo> allOk{ImageFileInfo(okFile, {okMeta})};
  BOOST_CHECK(project_files::allDpisOk(allOk));
  const project_files::DpiSummary okSummary = project_files::inspectDpis(allOk);
  BOOST_CHECK(!okSummary.hasMissingOrTooSmall());
  BOOST_CHECK(!okSummary.hasDoubtful());

  // A multi-page file with both a missing DPI and a doubtful DPI appears once in each bucket.
  const std::vector<ImageFileInfo> mixedFiles{ImageFileInfo(okFile, {okMeta}),
                                              ImageFileInfo(yellowFile, {yellowMeta}),
                                              ImageFileInfo(mixedMultiFile, {missingMeta, yellowMeta})};
  BOOST_CHECK(!project_files::allDpisOk(mixedFiles));
  const project_files::DpiSummary mixedSummary = project_files::inspectDpis(mixedFiles);
  BOOST_CHECK(mixedSummary.hasMissingOrTooSmall());
  BOOST_CHECK(mixedSummary.hasDoubtful());
  BOOST_CHECK(mixedSummary.missingOrTooSmallFiles == QStringList{mixedMultiFile.absoluteFilePath()});
  BOOST_CHECK(mixedSummary.doubtfulFiles
              == (QStringList{yellowFile.absoluteFilePath(), mixedMultiFile.absoluteFilePath()}));

  const ProjectPages pages({ImageInfo(ImageId(okFile.absoluteFilePath()), okMeta, 1, false, false),
                            ImageInfo(ImageId(mixedMultiFile.absoluteFilePath(), 1), missingMeta, 1, false, false),
                            ImageInfo(ImageId(mixedMultiFile.absoluteFilePath(), 2), yellowMeta, 1, false, false)},
                           Qt::LeftToRight);
  const project_files::DpiSummary pagesSummary = project_files::inspectDpis(pages);
  BOOST_CHECK(pagesSummary.missingOrTooSmallFiles == QStringList{mixedMultiFile.absoluteFilePath()});
  BOOST_CHECK(pagesSummary.doubtfulFiles == QStringList{mixedMultiFile.absoluteFilePath()});
}

BOOST_AUTO_TEST_SUITE_END()
