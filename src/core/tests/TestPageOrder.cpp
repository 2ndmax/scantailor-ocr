// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <DefaultParams.h>
#include <Dpi.h>
#include <FileNameDisambiguator.h>
#include <ImageId.h>
#include <ImageInfo.h>
#include <ImageMetadata.h>
#include <OutputFileNameGenerator.h>
#include <PageId.h>
#include <PageInfo.h>
#include <PageSequence.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectSession.h>

#include <QDateTime>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTimeZone>
#include <boost/test/unit_test.hpp>
#include <memory>
#include <vector>

#include "TestHelpers.h"

namespace Tests {

namespace {
ProjectSession spreadProject(const QDir& root) {
  const ImageInfo image(ImageId(root.filePath("scan.png")), ImageMetadata(QSize(2000, 1000), Dpi(300, 300)), 2, false,
                        false);
  auto pages = std::make_shared<ProjectPages>(std::vector<ImageInfo>{image}, Qt::LeftToRight);
  return ProjectSession::createNew(pages, root.path(), QString(), ProjectProfile(), false);
}

std::vector<PageId::SubPage> subPagesInOrder(const ProjectPages& pages) {
  std::vector<PageId::SubPage> subPages;
  for (const PageInfo& page : pages.toPageSequence(PAGE_VIEW)) {
    subPages.push_back(page.id().subPage());
  }
  return subPages;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(PageOrderTestSuite)

BOOST_AUTO_TEST_CASE(halves_follow_the_layout_direction) {
  const ImageInfo image(ImageId("/scan.png"), ImageMetadata(QSize(2000, 1000), Dpi(300, 300)), 2, false, false);
  ProjectPages pages({image}, Qt::LeftToRight);
  BOOST_CHECK(subPagesInOrder(pages) == (std::vector<PageId::SubPage>{PageId::LEFT_PAGE, PageId::RIGHT_PAGE}));

  pages.setLayoutDirection(Qt::RightToLeft);
  BOOST_CHECK(pages.layoutDirection() == Qt::RightToLeft);
  BOOST_CHECK(subPagesInOrder(pages) == (std::vector<PageId::SubPage>{PageId::RIGHT_PAGE, PageId::LEFT_PAGE}));
}

BOOST_AUTO_TEST_CASE(signal_only_on_a_real_change) {
  ProjectPages pages(Qt::LeftToRight);
  std::vector<Qt::LayoutDirection> received;
  int modifiedCount = 0;
  QObject::connect(&pages, &ProjectPages::layoutDirectionChanged,
                   [&](const Qt::LayoutDirection dir) { received.push_back(dir); });
  QObject::connect(&pages, &ProjectPages::modified, [&]() { ++modifiedCount; });

  pages.setLayoutDirection(Qt::LeftToRight);
  BOOST_CHECK(received.empty());
  BOOST_CHECK_EQUAL(modifiedCount, 0);

  pages.setLayoutDirection(Qt::RightToLeft);
  pages.setLayoutDirection(Qt::RightToLeft);
  BOOST_REQUIRE_EQUAL(received.size(), 1u);
  BOOST_CHECK(received[0] == Qt::RightToLeft);
  BOOST_CHECK_EQUAL(modifiedCount, 1);
}

BOOST_AUTO_TEST_CASE(file_names_follow_the_layout_direction) {
  OutputFileNameGenerator generator(std::make_shared<FileNameDisambiguator>(), "/out", Qt::LeftToRight);
  const ImageId imageId("/in/scan.png");
  BOOST_CHECK_EQUAL(generator.fileNameFor(PageId(imageId, PageId::SINGLE_PAGE)).toStdString(), "scan.tif");
  BOOST_CHECK_EQUAL(generator.fileNameFor(PageId(imageId, PageId::LEFT_PAGE)).toStdString(), "scan_1L.tif");
  BOOST_CHECK_EQUAL(generator.fileNameFor(PageId(imageId, PageId::RIGHT_PAGE)).toStdString(), "scan_2R.tif");

  generator.setLayoutDirection(Qt::RightToLeft);
  BOOST_CHECK_EQUAL(generator.fileNameFor(PageId(imageId, PageId::LEFT_PAGE)).toStdString(), "scan_2L.tif");
  BOOST_CHECK_EQUAL(generator.fileNameFor(PageId(imageId, PageId::RIGHT_PAGE)).toStdString(), "scan_1R.tif");
}

BOOST_AUTO_TEST_CASE(switching_renames_the_output_files) {
  QTemporaryDir tmp;
  BOOST_REQUIRE(tmp.isValid());
  const QDir outDir(tmp.path());
  BOOST_REQUIRE(outDir.mkpath("foreground"));
  const QDir foregroundDir(outDir.filePath("foreground"));

  BOOST_REQUIRE(Tests::writeFile(outDir.filePath("scan_1L.tif"), "left"));
  BOOST_REQUIRE(Tests::writeFile(outDir.filePath("scan_2R.tif"), "right"));
  BOOST_REQUIRE(Tests::writeFile(foregroundDir.filePath("scan_1L.tif"), "left foreground"));
  // Left over from earlier, to be replaced.
  BOOST_REQUIRE(Tests::writeFile(outDir.filePath("scan_2L.tif"), "stale"));
  const QDateTime leftModified = QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::utc());
  const QDateTime staleModified = QDateTime::fromSecsSinceEpoch(1700003600, QTimeZone::utc());
  {
    QFile leftFile(outDir.filePath("scan_1L.tif"));
    BOOST_REQUIRE(leftFile.open(QIODevice::ReadWrite));
    BOOST_REQUIRE(leftFile.setFileTime(leftModified, QFileDevice::FileModificationTime));
  }
  {
    QFile staleFile(outDir.filePath("scan_2L.tif"));
    BOOST_REQUIRE(staleFile.open(QIODevice::ReadWrite));
    BOOST_REQUIRE(staleFile.setFileTime(staleModified, QFileDevice::FileModificationTime));
  }
  BOOST_REQUIRE(QFileInfo(outDir.filePath("scan_1L.tif")).lastModified() == leftModified);

  auto session = spreadProject(outDir);

  session.setLayoutDirection(Qt::RightToLeft);
  BOOST_CHECK(session.outFileNameGen.layoutDirection() == Qt::RightToLeft);
  BOOST_CHECK(Tests::readFile(outDir.filePath("scan_2L.tif")) == "left");
  BOOST_CHECK(Tests::readFile(outDir.filePath("scan_1R.tif")) == "right");
  BOOST_CHECK(Tests::readFile(foregroundDir.filePath("scan_2L.tif")) == "left foreground");
  BOOST_CHECK(!QFile::exists(outDir.filePath("scan_1L.tif")));
  BOOST_CHECK(!QFile::exists(outDir.filePath("scan_2R.tif")));
  BOOST_CHECK(!QFile::exists(foregroundDir.filePath("scan_1L.tif")));
  BOOST_CHECK(QFileInfo(outDir.filePath("scan_2L.tif")).lastModified() == leftModified);

  session.setLayoutDirection(Qt::LeftToRight);
  BOOST_CHECK(Tests::readFile(outDir.filePath("scan_1L.tif")) == "left");
  BOOST_CHECK(Tests::readFile(outDir.filePath("scan_2R.tif")) == "right");
  BOOST_CHECK(Tests::readFile(foregroundDir.filePath("scan_1L.tif")) == "left foreground");
  BOOST_CHECK_EQUAL(outDir.entryList(QDir::Files).size(), 2);
}

BOOST_AUTO_TEST_CASE(renaming_and_removing_cover_all_page_files) {
  QTemporaryDir tmp;
  BOOST_REQUIRE(tmp.isValid());
  const QDir root(tmp.path());
  auto session = spreadProject(root);
  const auto& generator = session.outFileNameGen;
  const ImageId image(root.filePath("scan.png"));
  const PageId left(image, PageId::LEFT_PAGE);
  const auto paths = generator.pathsFor(left);
  BOOST_CHECK(paths.mainFile == generator.filePathFor(left));
  BOOST_CHECK(paths.foreground == root.filePath("foreground/scan_1L.tif"));
  BOOST_CHECK(paths.background == root.filePath("background/scan_1L.tif"));
  BOOST_CHECK(paths.originalBackground == root.filePath("original_background/scan_1L.tif"));
  BOOST_CHECK(paths.automask == root.filePath("cache/automask/scan_1L.tif"));
  BOOST_CHECK(paths.speckles == root.filePath("cache/speckles/scan_1L.tif"));

  const QStringList folders{".", "foreground", "background", "original_background", "cache/automask", "cache/speckles"};
  for (const auto& folder : folders) {
    BOOST_REQUIRE(root.mkpath(folder));
    const QDir dir(root.filePath(folder));
    BOOST_REQUIRE(Tests::writeFile(dir.filePath("scan_1L.tif"), "left"));
    BOOST_REQUIRE(Tests::writeFile(dir.filePath("scan_2R.tif"), "right"));
  }
  session.setLayoutDirection(Qt::RightToLeft);
  for (const auto& folder : folders) {
    const QDir dir(root.filePath(folder));
    BOOST_CHECK(!QFile::exists(dir.filePath("scan_1L.tif")));
    BOOST_CHECK(Tests::readFile(dir.filePath("scan_2L.tif")) == "left");
  }
  generator.pathsFor(left).remove();
  for (const auto& folder : folders) {
    const QDir dir(root.filePath(folder));
    BOOST_CHECK(!QFile::exists(dir.filePath("scan_2L.tif")));
    BOOST_CHECK(Tests::readFile(dir.filePath("scan_1R.tif")) == "right");
  }
}

BOOST_AUTO_TEST_CASE(default_page_order_roundtrip_xml) {
  DefaultParams::PageSplitParams original;
  BOOST_CHECK(original.pageOrder == Qt::LeftToRight);
  original.pageOrder = Qt::RightToLeft;

  QDomDocument doc;
  const QDomElement el = original.toXml(doc, "page-split-params");
  doc.appendChild(el);
  BOOST_CHECK(el.attribute("pageOrder") == "RTL");

  const DefaultParams::PageSplitParams restored(doc.documentElement());
  BOOST_CHECK(restored.pageOrder == Qt::RightToLeft);
}

BOOST_AUTO_TEST_CASE(default_page_order_missing_in_old_profiles) {
  QDomDocument doc;
  QDomElement el = doc.createElement("page-split-params");
  el.setAttribute("layoutType", "two-pages");
  doc.appendChild(el);

  const DefaultParams::PageSplitParams restored(doc.documentElement());
  BOOST_CHECK(restored.pageOrder == Qt::LeftToRight);
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
