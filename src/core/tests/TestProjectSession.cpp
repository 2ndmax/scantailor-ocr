// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <AbstractRelinker.h>
#include <BeforeOrAfter.h>
#include <ImageFileInfo.h>
#include <OrthogonalRotation.h>
#include <PageId.h>
#include <PageSequence.h>
#include <PageView.h>
#include <ProcessingOptions.h>
#include <ProjectEditApplier.h>
#include <ProjectFiles.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectReader.h>
#include <ProjectRelinker.h>
#include <ProjectSession.h>
#include <ProjectWriter.h>
#include <RelinkablePath.h>
#include <StageSequence.h>
#include <filters/deskew/Settings.h>
#include <filters/fix_orientation/Settings.h>
#include <filters/page_layout/Settings.h>

#include <QDir>
#include <QDirIterator>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <map>
#include <set>
#include <utility>

#include <boost/test/unit_test.hpp>

#include "TestHelpers.h"

namespace {
QString createProject(const QTemporaryDir& dir) {
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath("page.png"), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());

  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir().mkpath(outDir));

  const ProjectProfile startValues;
  const ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues);

  const QString projectFile = dir.filePath("project.ScanTailor");
  BOOST_REQUIRE(session.write(projectFile));
  return projectFile;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(ProjectSessionTestSuite)

BOOST_AUTO_TEST_CASE(edits_resolve_pages_after_rotation_with_an_explicit_auto_layout) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const auto read = ProjectReader::readFile(createProject(dir));
  BOOST_REQUIRE(read.reader);
  auto session = ProjectSession::load(*read.reader, ProjectProfile(), ProjectSession::LoadMode::WithoutSideEffects);
  const auto pages = session.pages;
  const ImageId id = pages->toPageSequence(IMAGE_VIEW).pageAt(0).imageId();
  int changes = 0;
  QObject::connect(pages.get(), &ProjectPages::modified, [&] {
    ++changes;
    BOOST_CHECK(pages->layoutDirection() == Qt::RightToLeft);
    BOOST_CHECK(!session.stages->deskewFilter()->settings()->isParamsNull(PageId(id, PageId::LEFT_PAGE)));
  });
  page_split::Settings::UpdateAction action;
  action.setLayoutType(page_split::AUTO_LAYOUT_TYPE);
  session.stages->pageSplitFilter()->settings()->updatePage(id, action);

  // The new default cannot override the stored Auto. Rotating the portrait scan creates two pages.
  ProjectEditApplier::Document doc;
  QString error;
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(R"({
    "schemaVersion":1, "project":{"layoutDirection":"RTL"},
    "defaults":{"pageSplit":{"layoutType":"single-uncut"}},
    "imageEdits":[{"images":"1","dpi":400},{"images":"1","fixOrientation":{"rotation":90}}],
    "edits":[{"pages":"2","deskew":{"angleDeg":2}}]
  })",
                                                  &doc, &error),
                        error.toStdString());
  ProjectEditApplier::ApplyReport report;
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::applyToSession(doc, session, true, &report, &error), error.toStdString());
  BOOST_CHECK(session.pages == pages);
  BOOST_CHECK_EQUAL(changes, 1);
  BOOST_CHECK(session.outFileNameGen.layoutDirection() == Qt::RightToLeft);
  const PageSequence result = pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(result.numPages(), 2);
  BOOST_CHECK(result.pageAt(1).id() == PageId(id, PageId::LEFT_PAGE));
  BOOST_CHECK(result.pageAt(1).metadata().dpi() == Dpi(400, 400));
  const auto params = session.stages->deskewFilter()->settings()->getPageParams(result.pageAt(1).id());
  BOOST_REQUIRE(params);
  BOOST_CHECK_EQUAL(params->deskewAngle(), -2.0);
  BOOST_CHECK_EQUAL(report.explicitOrientationImages.count(id), 1u);
  BOOST_CHECK_EQUAL(report.explicitDpiImages.count(id), 1u);
  BOOST_REQUIRE(ProjectEditApplier::applyToSession(doc, session, true, nullptr, &error));
  BOOST_CHECK_EQUAL(changes, 1);
}

BOOST_AUTO_TEST_CASE(rejected_edits_leave_session_and_report_untouched) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = createProject(dir);
  const auto read = ProjectReader::readFile(path);
  BOOST_REQUIRE(read.reader);
  auto session = ProjectSession::load(*read.reader, ProjectProfile(), ProjectSession::LoadMode::WithoutSideEffects);
  BOOST_REQUIRE(session.write(path));
  int changes = 0;
  QObject::connect(session.pages.get(), &ProjectPages::modified, [&] { ++changes; });
  ProjectEditApplier::Document doc;
  QString error;
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(R"({
    "schemaVersion":1, "project":{"layoutDirection":"RTL"},
    "defaults":{"deskew":{"angleDeg":3}},
    "imageEdits":[{"images":"1","dpi":400,"fixOrientation":{"rotation":90}},
                  {"images":"1","pageSplit":{"layoutType":"two-pages","splitLine":0.5},"leftHalfRemoved":true}],
    "edits":[{"pages":"1","deskew":{"angleDeg":2}},{"pages":"2","deskew":{"angleDeg":1}}]
  })",
                                                  &doc, &error),
                        error.toStdString());
  ProjectEditApplier::ApplyReport report;
  const ImageId prior(QStringLiteral("prior.png"));
  report.explicitDpiImages.insert(prior);
  BOOST_CHECK(!ProjectEditApplier::applyToSession(doc, session, true, &report, &error));
  BOOST_CHECK_MESSAGE(error.contains("edits[1]"), error.toStdString());
  BOOST_CHECK(session.matchesFile(path));
  BOOST_CHECK_EQUAL(changes, 0);
  BOOST_CHECK(report.explicitOrientationImages.empty());
  BOOST_CHECK(report.explicitDpiImages == std::set<ImageId>{prior});
}

BOOST_AUTO_TEST_CASE(loading_without_side_effects_leaves_deleted_output_folder_absent) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projectFile = createProject(dir);
  const QString outDir = dir.filePath("out");

  QDir(outDir).removeRecursively();
  BOOST_REQUIRE(!QDir(outDir).exists());

  const ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
  BOOST_REQUIRE(read.error == ProjectReader::FileError::NONE);
  BOOST_REQUIRE(read.reader);

  const ProjectSession withoutSideEffects
      = ProjectSession::load(*read.reader, ProjectProfile(), ProjectSession::LoadMode::WithoutSideEffects);
  BOOST_CHECK(!QDir(outDir).exists());
  BOOST_CHECK(!withoutSideEffects.thumbnailCache);

  const ProjectSession normal = ProjectSession::load(*read.reader, ProjectProfile(), ProjectSession::LoadMode::Normal);
  BOOST_CHECK(QDir(outDir).exists());
  BOOST_CHECK(normal.thumbnailCache);
  BOOST_CHECK(QDir(outDir + QStringLiteral("/cache")).exists());
}

BOOST_AUTO_TEST_CASE(loading_without_side_effects_does_not_create_cache) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projectFile = createProject(dir);
  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir(outDir).exists());
  QDir(outDir + QStringLiteral("/cache")).removeRecursively();
  BOOST_REQUIRE(!QDir(outDir + QStringLiteral("/cache")).exists());

  const ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
  BOOST_REQUIRE(read.error == ProjectReader::FileError::NONE);
  BOOST_REQUIRE(read.reader);

  const ProjectSession withoutSideEffects
      = ProjectSession::load(*read.reader, ProjectProfile(), ProjectSession::LoadMode::WithoutSideEffects);
  BOOST_CHECK(!QDir(outDir + QStringLiteral("/cache")).exists());
  BOOST_CHECK(!withoutSideEffects.thumbnailCache);

  const ProjectSession normal = ProjectSession::load(*read.reader, ProjectProfile(), ProjectSession::LoadMode::Normal);
  BOOST_CHECK(QDir(outDir + QStringLiteral("/cache")).exists());
  BOOST_CHECK(normal.thumbnailCache);
}

BOOST_AUTO_TEST_CASE(loading_both_modes_has_the_same_content) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projectFile = createProject(dir);

  const ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
  BOOST_REQUIRE(read.error == ProjectReader::FileError::NONE);
  BOOST_REQUIRE(read.reader);

  const ProjectSession withoutSideEffects
      = ProjectSession::load(*read.reader, ProjectProfile(), ProjectSession::LoadMode::WithoutSideEffects);
  const ProjectSession normal = ProjectSession::load(*read.reader, ProjectProfile(), ProjectSession::LoadMode::Normal);

  const PageSequence withoutPages = withoutSideEffects.pages->toPageSequence(PAGE_VIEW);
  const PageSequence normalPages = normal.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(withoutPages.numPages(), normalPages.numPages());

  for (size_t i = 0; i < withoutPages.numPages(); ++i) {
    BOOST_CHECK(withoutPages.pageAt(i).imageId() == normalPages.pageAt(i).imageId());
    BOOST_CHECK(withoutSideEffects.outFileNameGen.filePathFor(withoutPages.pageAt(i).id())
                == normal.outFileNameGen.filePathFor(normalPages.pageAt(i).id()));
  }

  BOOST_CHECK(withoutSideEffects.selectedPage.get(PAGE_VIEW) == normal.selectedPage.get(PAGE_VIEW));
  BOOST_CHECK(withoutSideEffects.outFileNameGen.outDir() == normal.outFileNameGen.outDir());
}

BOOST_AUTO_TEST_CASE(loading_without_side_effects_leaves_folder_unchanged) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString projectFile = createProject(dir);

  const ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
  BOOST_REQUIRE(read.error == ProjectReader::FileError::NONE);
  BOOST_REQUIRE(read.reader);

  const QByteArray beforeProject = Tests::readFile(projectFile);
  const auto before = Tests::snapshotDirectory(dir.path());

  ProjectSession::load(*read.reader, ProjectProfile(), ProjectSession::LoadMode::WithoutSideEffects);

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

  for (const QString& path : beforePaths) {
    if (!before.at(path).second) {
      BOOST_CHECK(before.at(path).first == after.at(path).first);
    }
  }
}

BOOST_AUTO_TEST_CASE(empty_session_is_not_loaded_and_has_valid_components) {
  const ProjectSession empty = ProjectSession::createEmpty();
  BOOST_CHECK(!empty.isLoaded());
  BOOST_REQUIRE(empty.pages);
  BOOST_REQUIRE(empty.stages);
  BOOST_CHECK(!empty.thumbnailCache);
  BOOST_CHECK_EQUAL(empty.pages->numImages(), 0);
}

BOOST_AUTO_TEST_CASE(matches_file_tracks_saved_state_without_modifying_disk) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath("page.png"), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir().mkpath(outDir));

  const ProjectProfile startValues;
  ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues, false);
  const QString projectFile = dir.filePath("project.ScanTailor");

  BOOST_CHECK(!session.matchesFile(projectFile));
  BOOST_REQUIRE(session.write(projectFile));
  BOOST_CHECK(session.isLoaded());

  const auto snapshotBefore = Tests::snapshotDirectory(dir.path());
  BOOST_CHECK(session.matchesFile(projectFile));
  BOOST_CHECK(Tests::snapshotDirectory(dir.path()) == snapshotBefore);

  const ImageId imageId = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0).imageId();
  OrthogonalRotation rot;
  rot.nextClockwiseDirection();
  session.stages->fixOrientationFilter()->settings()->applyRotation(imageId, rot);
  BOOST_CHECK(!session.matchesFile(projectFile));

  BOOST_REQUIRE(session.write(projectFile));
  BOOST_CHECK(session.matchesFile(projectFile));

  session.selectedPage.set(PageId(imageId, PageId::SINGLE_PAGE), PAGE_VIEW);
  BOOST_CHECK(!session.matchesFile(projectFile));
  BOOST_REQUIRE(session.write(projectFile));
  BOOST_CHECK(session.matchesFile(projectFile));
}

BOOST_AUTO_TEST_CASE(perform_relinking_updates_all_session_components) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString oldDir = dir.filePath("old");
  const QString newDir = dir.filePath("new");
  BOOST_REQUIRE(QDir().mkpath(oldDir));
  BOOST_REQUIRE(QDir().mkpath(newDir));

  const QString oldImage = oldDir + QStringLiteral("/page.png");
  const QString newImage = newDir + QStringLiteral("/page.png");
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(oldImage, 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString oldOutDir = oldDir + QStringLiteral("/out");
  const QString newOutDir = newDir + QStringLiteral("/out");
  BOOST_REQUIRE(QDir().mkpath(oldOutDir));
  BOOST_REQUIRE(QDir().mkpath(newOutDir));

  const ProjectProfile startValues;
  ProjectSession session = ProjectSession::fromFiles(files, oldOutDir, QString(), startValues, false,
                                                     ProjectSession::LoadMode::WithoutSideEffects);
  const ImageId oldImageId = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0).imageId();
  session.selectedPage.set(PageId(oldImageId, PageId::SINGLE_PAGE), PAGE_VIEW);
  OrthogonalRotation rot;
  rot.nextClockwiseDirection();
  session.stages->fixOrientationFilter()->settings()->applyRotation(oldImageId, rot);

  ProjectRelinker relinker;
  session.pages->listRelinkablePaths([&](const RelinkablePath& path) { relinker(path); });
  relinker.addPath(RelinkablePath(session.outFileNameGen.outDir(), RelinkablePath::Dir));
  BOOST_REQUIRE(relinker.replacePrefix(oldDir, newDir));

  session.performRelinking(*relinker.buildRelinker(), false);
  BOOST_CHECK(!QDir(newOutDir + QStringLiteral("/cache")).exists());
  BOOST_CHECK_EQUAL(session.outFileNameGen.outDir().toStdString(), RelinkablePath::normalize(newOutDir).toStdString());
  const PageSequence pagesAfter = session.pages->toPageSequence(IMAGE_VIEW);
  BOOST_REQUIRE_EQUAL(pagesAfter.numPages(), 1);
  BOOST_CHECK_EQUAL(pagesAfter.pageAt(0).imageId().filePath().toStdString(),
                    RelinkablePath::normalize(newImage).toStdString());
  BOOST_CHECK_EQUAL(session.selectedPage.get(PAGE_VIEW).imageId().filePath().toStdString(),
                    RelinkablePath::normalize(newImage).toStdString());
  BOOST_CHECK_EQUAL(
      session.stages->fixOrientationFilter()->settings()->getRotationFor(pagesAfter.pageAt(0).imageId()).toDegrees(),
      90);

  // With createCacheDir = true on a fresh session, the cache directory is ensured.
  ProjectSession sessionWithCache = ProjectSession::fromFiles(files, oldOutDir, QString(), startValues, false,
                                                              ProjectSession::LoadMode::WithoutSideEffects);
  sessionWithCache.performRelinking(*relinker.buildRelinker(), true);
  BOOST_CHECK(QDir(newOutDir + QStringLiteral("/cache")).exists());
}

BOOST_AUTO_TEST_CASE(set_layout_direction_renames_split_output_files_and_supports_deferred_rename) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath("spread.png"), 300)};
  BOOST_REQUIRE(!files.front().imageInfo().empty());
  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir().mkpath(outDir));

  ProjectProfile startValues;
  startValues.defaults.pageSplit.pageOrder = Qt::LeftToRight;
  const std::shared_ptr<ProjectPages> pages = ProjectPages::createNew(files, Qt::LeftToRight);
  const ImageId imageId = pages->toPageSequence(IMAGE_VIEW).pageAt(0).imageId();
  pages->setLayoutTypeFor(imageId, ProjectPages::TWO_PAGE_LAYOUT);

  ProjectSession session = ProjectSession::createNew(pages, outDir, QString(), startValues, false);

  const PageId leftPage(imageId, PageId::LEFT_PAGE);
  const PageId rightPage(imageId, PageId::RIGHT_PAGE);
  const QString ltrLeft = session.outFileNameGen.filePathFor(leftPage);
  const QString ltrRight = session.outFileNameGen.filePathFor(rightPage);
  BOOST_CHECK(ltrLeft.endsWith(QStringLiteral("_1L.tif")));
  BOOST_CHECK(ltrRight.endsWith(QStringLiteral("_2R.tif")));

  auto touchFile = [](const QString& path, const QByteArray& content) {
    QFile f(path);
    BOOST_REQUIRE(f.open(QIODevice::WriteOnly));
    BOOST_REQUIRE_EQUAL(f.write(content), content.size());
  };
  touchFile(ltrLeft, "left");
  touchFile(ltrRight, "right");

  session.setLayoutDirection(Qt::RightToLeft, true);
  BOOST_CHECK(session.pages->layoutDirection() == Qt::RightToLeft);
  BOOST_CHECK(session.outFileNameGen.layoutDirection() == Qt::RightToLeft);
  const QString rtlLeft = session.outFileNameGen.filePathFor(leftPage);
  const QString rtlRight = session.outFileNameGen.filePathFor(rightPage);
  BOOST_CHECK(rtlLeft.endsWith(QStringLiteral("_2L.tif")));
  BOOST_CHECK(rtlRight.endsWith(QStringLiteral("_1R.tif")));
  BOOST_CHECK(!QFileInfo::exists(ltrLeft));
  BOOST_CHECK(!QFileInfo::exists(ltrRight));
  BOOST_CHECK(Tests::readFile(rtlLeft) == QByteArray("left"));
  BOOST_CHECK(Tests::readFile(rtlRight) == QByteArray("right"));

  // Deferred rename: direction changes in memory first, files stay untouched until explicit rename.
  session.setLayoutDirection(Qt::LeftToRight, false);
  BOOST_CHECK(session.pages->layoutDirection() == Qt::LeftToRight);
  BOOST_CHECK(session.outFileNameGen.layoutDirection() == Qt::LeftToRight);
  BOOST_CHECK(QFileInfo::exists(rtlLeft));
  BOOST_CHECK(QFileInfo::exists(rtlRight));
  BOOST_CHECK(!QFileInfo::exists(ltrLeft));
  BOOST_CHECK(!QFileInfo::exists(ltrRight));

  session.renameOutputFilesForLayoutDirection(Qt::RightToLeft);
  BOOST_CHECK(!QFileInfo::exists(rtlLeft));
  BOOST_CHECK(!QFileInfo::exists(rtlRight));
  BOOST_CHECK(Tests::readFile(ltrLeft) == QByteArray("left"));
  BOOST_CHECK(Tests::readFile(ltrRight) == QByteArray("right"));
}

BOOST_AUTO_TEST_CASE(insert_image_files_expands_multipage_registers_disambiguator_and_respects_anchor) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString dirA = dir.filePath("a");
  const QString dirB = dir.filePath("b");
  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir().mkpath(dirA));
  BOOST_REQUIRE(QDir().mkpath(dirB));
  BOOST_REQUIRE(QDir().mkpath(outDir));

  const ImageMetadata meta(QSize(1200, 1800), Dpi(300, 300));
  const ImageFileInfo baseFile(QFileInfo(dirA + QStringLiteral("/scan.png")), {meta});
  const ImageFileInfo sameNameFile(QFileInfo(dirB + QStringLiteral("/scan.png")), {meta});
  const ImageFileInfo multiPageFile(QFileInfo(dirA + QStringLiteral("/multi.tif")), {meta, meta});
  const ImageFileInfo tailFile(QFileInfo(dirA + QStringLiteral("/tail.png")), {meta});

  const ProjectProfile startValues;
  ProjectSession session = ProjectSession::fromFiles({baseFile}, outDir, dirA, startValues, false);
  const ImageId anchorId = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0).imageId();

  // AFTER inserts multi-page images consecutively right after the anchor, and registers disambiguator labels.
  const std::vector<PageInfo> afterInserted
      = session.insertImageFiles({multiPageFile, sameNameFile}, AFTER, anchorId, PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(afterInserted.size(), 3);
  BOOST_CHECK_EQUAL(afterInserted[0].imageId().page(), 1);
  BOOST_CHECK_EQUAL(afterInserted[1].imageId().page(), 2);

  // BEFORE with null anchor appends at end.
  const std::vector<PageInfo> tailInserted = session.insertImageFiles({tailFile}, BEFORE, ImageId(), PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(tailInserted.size(), 1);

  const PageSequence seq = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(seq.numPages(), 5);
  BOOST_CHECK(seq.pageAt(0).imageId() == anchorId);
  BOOST_CHECK(seq.pageAt(1).imageId() == afterInserted[0].imageId());
  BOOST_CHECK(seq.pageAt(2).imageId() == afterInserted[1].imageId());
  BOOST_CHECK(seq.pageAt(3).imageId() == afterInserted[2].imageId());
  BOOST_CHECK(seq.pageAt(4).imageId() == tailInserted[0].imageId());

  // Same file name in two folders got distinct output file names via disambiguator registration.
  BOOST_CHECK(session.outFileNameGen.filePathFor(seq.pageAt(0).id())
              != session.outFileNameGen.filePathFor(seq.pageAt(3).id()));
}

BOOST_AUTO_TEST_CASE(remove_pages_updates_page_layout_aggregate_and_removes_output_files) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir().mkpath(outDir));

  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath("p1.png"), 300),
                                         Tests::saveTextPageScan(dir.filePath("p2.png"), 300),
                                         Tests::saveTextPageScan(dir.filePath("p3.png"), 300)};
  const ProjectProfile startValues;
  ProjectSession session = ProjectSession::fromFiles(files, outDir, QString(), startValues, false);
  const PageSequence initial = session.pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(initial.numPages(), 3);

  const PageId p1 = initial.pageAt(0).id();
  const PageId p2 = initial.pageAt(1).id();
  const PageId p3 = initial.pageAt(2).id();
  const auto plSettings = session.stages->pageLayoutFilter()->settings();
  for (const PageInfo& info : initial) {
    session.stages->loadDefaultSettings(info);
  }
  plSettings->setContentSizeMM(p1, QSizeF(100.0, 150.0));
  plSettings->setContentSizeMM(p2, QSizeF(220.0, 300.0));
  plSettings->setContentSizeMM(p3, QSizeF(140.0, 200.0));
  // Default hard margins are 10 mm on left and right (+20 mm width).
  BOOST_CHECK_CLOSE(plSettings->getAggregateHardSizeMM().width(), 240.0, 0.5);

  auto touchOutput = [](const QString& path) {
    QFile f(path);
    BOOST_REQUIRE(f.open(QIODevice::WriteOnly));
    BOOST_REQUIRE_EQUAL(f.write("tif", 3), 3);
  };
  const QString out2 = session.outFileNameGen.filePathFor(p2);
  const QString out3 = session.outFileNameGen.filePathFor(p3);
  touchOutput(out2);
  touchOutput(out3);

  // removeFiles = false updates page_layout aggregate immediately while keeping output file on disk.
  session.removePages({p2}, false);
  BOOST_CHECK(plSettings->isParamsNull(p2));
  BOOST_CHECK_CLOSE(plSettings->getAggregateHardSizeMM().width(), 160.0, 0.5);
  BOOST_CHECK(QFileInfo::exists(out2));

  session.removeFilesForRemovedPages({p2});
  BOOST_CHECK(!QFileInfo::exists(out2));

  // removeFiles = true updates aggregate and removes output file in one step.
  session.removePages({p3}, true);
  BOOST_CHECK(plSettings->isParamsNull(p3));
  BOOST_CHECK_CLOSE(plSettings->getAggregateHardSizeMM().width(), 120.0, 0.5);
  BOOST_CHECK(!QFileInfo::exists(out3));
}

BOOST_AUTO_TEST_CASE(insert_image_files_skips_duplicates_and_keeps_project_xml_valid) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString outDir = dir.filePath("out");
  BOOST_REQUIRE(QDir().mkpath(outDir));

  const ImageMetadata meta(QSize(1200, 1800), Dpi(300, 300));
  const ImageFileInfo fileA(QFileInfo(dir.filePath("a.png")), {meta});
  const ImageFileInfo fileB(QFileInfo(dir.filePath("b.png")), {meta});

  ProjectSession session = ProjectSession::fromFiles({fileA}, outDir, dir.path(), ProjectProfile(), false);
  const ImageId idA = session.pages->toPageSequence(IMAGE_VIEW).pageAt(0).imageId();

  BOOST_CHECK(session.insertImageFiles({fileA}, BEFORE, ImageId(), PAGE_VIEW).empty());
  BOOST_CHECK_EQUAL(session.pages->numImages(), 1);

  const std::vector<PageInfo> inserted = session.insertImageFiles({fileA, fileB}, AFTER, idA, PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(inserted.size(), 1u);
  BOOST_CHECK_EQUAL(session.pages->numImages(), 2);
  BOOST_CHECK(inserted[0].imageId() == ImageId(fileB.fileInfo().absoluteFilePath(), 0));

  const QByteArray xml = ProjectWriter(session.pages, session.selectedPage, session.outFileNameGen)
                             .serialize(dir.filePath("proj.ScanTailor"), *session.stages);
  QDomDocument doc;
  BOOST_REQUIRE(doc.setContent(xml));
  const QDomNodeList imageNodes = doc.documentElement().firstChildElement("images").elementsByTagName("image");
  const QDomNodeList pageNodes = doc.documentElement().firstChildElement("pages").elementsByTagName("page");
  BOOST_CHECK_EQUAL(imageNodes.count(), 2);
  BOOST_CHECK_EQUAL(pageNodes.count(), 2);
  std::set<QString> pageIds;
  for (int i = 0; i < pageNodes.count(); ++i) {
    BOOST_CHECK(pageIds.insert(pageNodes.at(i).toElement().attribute("id")).second);
  }
}

BOOST_AUTO_TEST_SUITE_END()
