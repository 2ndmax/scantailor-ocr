// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ImageId.h>
#include <PageId.h>
#include <ProjectIdReader.h>
#include <ProjectIdWriter.h>
#include <ProjectRelinker.h>
#include <PropertySet.h>
#include <RelinkablePath.h>
#include <RelinkedKeys.h>
#include <filters/deskew/Filter.h>
#include <filters/deskew/Settings.h>
#include <filters/fix_orientation/Filter.h>
#include <filters/fix_orientation/Settings.h>
#include <filters/output/Settings.h>
#include <filters/select_content/Settings.h>
#include <zones/SerializableSpline.h>
#include <zones/Zone.h>
#include <zones/ZoneSet.h>

#include <QDomDocument>
#include <QDomElement>
#include <QPolygonF>
#include <QRectF>
#include <boost/test/unit_test.hpp>
#include <map>
#include <memory>
#include <stdexcept>
#include <unordered_map>

#include "TestHelpers.h"

BOOST_AUTO_TEST_SUITE(RelinkedKeysTestSuite)

BOOST_AUTO_TEST_CASE(test_deviations_follow_relinked_pages_and_disappear_on_clear) {
  const PageId original(ImageId("/original.tif"));
  const PageId moved(ImageId("/moved.tif"));
  const Tests::RenamingRelinker relinker("/original.tif", "/moved.tif");

  deskew::Settings angles;
  angles.setPageParams(original, deskew::Params(1.0, 0, deskew::Dependencies(), MODE_MANUAL, MODE_AUTO));
  angles.setPendingAutoOblique(original, false);
  angles.performRelinking(relinker);
  BOOST_CHECK_EQUAL(angles.deviationProvider().getDeviationValue(original), -1.0);
  BOOST_CHECK_EQUAL(angles.deviationProvider().getDeviationValue(moved), 0.0);
  BOOST_CHECK(!angles.takePendingAutoOblique(original));
  BOOST_CHECK(!angles.takePendingAutoOblique(moved).value_or(true));
  angles.clear();
  BOOST_CHECK_EQUAL(angles.deviationProvider().getDeviationValue(moved), -1.0);

  select_content::Settings content;
  select_content::Params params{select_content::Dependencies()};
  content.setPageParams(original, params);
  BOOST_CHECK_EQUAL(content.deviationProvider().getDeviationValue(original), -1.0);
  params.setContentSizeMM(QSizeF(30, 40));
  content.setPageParams(original, params);
  content.performRelinking(relinker);
  BOOST_CHECK_EQUAL(content.deviationProvider().getDeviationValue(original), -1.0);
  BOOST_CHECK_EQUAL(content.deviationProvider().getDeviationValue(moved), 0.0);
  content.clearPageParams(moved);
  BOOST_CHECK(content.isParamsNull(moved));
  BOOST_CHECK_EQUAL(content.deviationProvider().getDeviationValue(moved), -1.0);
}

BOOST_AUTO_TEST_CASE(test_page_keys_follow_the_moved_file) {
  const ImageId scan("/a/scan.tif", 2);
  const ImageId other("/b/other.tif");
  const std::map<PageId, int> perPage{
      {PageId(scan, PageId::LEFT_PAGE), 1}, {PageId(scan, PageId::RIGHT_PAGE), 2}, {PageId(other), 3}};

  const std::map<PageId, int> relinked
      = relinkedKeys(perPage, Tests::RenamingRelinker("/a/scan.tif", "/c/scan_new.tif"));

  // The page number in the file and the half of the page stay; only the path changes.
  const ImageId moved("/c/scan_new.tif", 2);
  const std::map<PageId, int> expected{
      {PageId(moved, PageId::LEFT_PAGE), 1}, {PageId(moved, PageId::RIGHT_PAGE), 2}, {PageId(other), 3}};
  BOOST_TEST((relinked == expected));
}

BOOST_AUTO_TEST_CASE(test_image_keys_follow_the_moved_file) {
  const std::unordered_map<ImageId, int> perImage{{ImageId("/a/scan.tif"), 1}, {ImageId("/b/other.tif"), 2}};

  const std::unordered_map<ImageId, int> relinked
      = relinkedKeys(perImage, Tests::RenamingRelinker("/a/scan.tif", "/c/scan_new.tif"));

  const std::unordered_map<ImageId, int> expected{{ImageId("/c/scan_new.tif"), 1}, {ImageId("/b/other.tif"), 2}};
  BOOST_TEST((relinked == expected));
}


BOOST_AUTO_TEST_CASE(test_output_settings_relink_every_table) {
  const PageId page(ImageId("/a/scan.tif"));
  const PageId moved(ImageId("/c/scan_new.tif"));
  ZoneSet zones;
  zones.add(Zone(SerializableSpline(QPolygonF(QRectF(10, 10, 50, 50))), PropertySet()));
  output::OutputProcessingParams processingParams;
  processingParams.setBlackOnWhiteSetManually(true);
  // The stored output of the page, read from XML: only its despeckle level is set.
  QDomDocument doc;
  QDomElement outputEl(doc.createElement("output"));
  QDomElement imageEl(doc.createElement("image"));
  imageEl.setAttribute("despeckleLevel", 1.5);
  outputEl.appendChild(imageEl);

  output::Settings settings;
  settings.setDespeckleLevel(page, 2.5);
  settings.setPictureZones(page, zones);
  settings.setFillZones(page, zones);
  settings.setOutputProcessingParams(page, processingParams);
  settings.setOutputParams(page, output::OutputParams(outputEl));

  settings.performRelinking(Tests::RenamingRelinker("/a/scan.tif", "/c/scan_new.tif"));

  BOOST_TEST(settings.isParamsNull(page));
  BOOST_TEST(settings.getParams(moved).despeckleLevel() == 2.5);
  BOOST_TEST(settings.pictureZonesForPage(page).empty());
  BOOST_TEST(!settings.pictureZonesForPage(moved).empty());
  BOOST_TEST(!settings.fillZonesForPage(moved).empty());
  BOOST_TEST(settings.getOutputProcessingParams(moved).isBlackOnWhiteSetManually());
  // Without the stored output, the moved page would count as out of date and be processed again.
  BOOST_TEST(!settings.getOutputParams(page));
  const std::unique_ptr<output::OutputParams> movedOutput(settings.getOutputParams(moved));
  BOOST_REQUIRE(movedOutput);
  BOOST_TEST(movedOutput->outputImageParams().params().despeckleLevel() == 1.5);
}

namespace {
struct SplitIds final : ProjectIdReader, ProjectIdWriter {
  ImageId imageId(int id) const override { return id == 1 ? ImageId("/scan.tif", 2) : ImageId(); }
  PageId pageId(int id) const override {
    if (id == 0 || id == 1) {
      return PageId(imageId(1), id == 0 ? PageId::LEFT_PAGE : PageId::RIGHT_PAGE);
    }
    return PageId();
  }
  void enumImagesImpl(const std::function<void(const ImageId&, int)>& out) const override { out(imageId(1), 1); }
  void enumPagesImpl(const std::function<void(const PageId&, int)>& out) const override {
    out(pageId(0), 0);
    out(pageId(1), 1);
  }
};
}  // namespace

BOOST_AUTO_TEST_CASE(filters_save_only_present_pages_and_keep_image_settings_separate) {
  const SplitIds ids;
  QDomDocument doc;
  BOOST_REQUIRE(doc.setContent(QStringLiteral(R"xml(
    <filters>
      <fix-orientation><image-settings>
        <page id="0"><image-params bwThreshold="101"/></page>
      </image-settings></fix-orientation>
      <deskew algoContentBased="0">
        <page id="0"><params angle="2"/></page>
        <image-settings><page id="1"><image-params bwThreshold="147"/></page></image-settings>
      </deskew>
    </filters>)xml")));
  fix_orientation::Filter orientation;
  deskew::Filter skew(nullptr);
  BOOST_CHECK(orientation.getView() == IMAGE_VIEW);
  BOOST_CHECK(skew.getView() == PAGE_VIEW);
  const auto save = [&](AbstractFilter& filter) {
    filter.loadSettings(ids, doc.documentElement());
    return filter.saveSettings(ids, doc);
  };
  const auto checkImage = [](const QDomElement& el, int id, int threshold) {
    const auto pages = el.firstChildElement("image-settings").elementsByTagName("page");
    BOOST_REQUIRE_EQUAL(pages.size(), 1);
    const auto page = pages.at(0).toElement();
    BOOST_CHECK(page.attribute("id") == QString::number(id));
    BOOST_CHECK(page.firstChildElement("image-params").attribute("bwThreshold") == QString::number(threshold));
  };
  checkImage(save(orientation), 0, 101);
  const auto el = save(skew);
  checkImage(el, 1, 147);
  BOOST_CHECK(el.attribute("algoContentBased") == "0");
  const auto page = el.firstChildElement("page");
  BOOST_CHECK(page.attribute("id") == "0");
  BOOST_CHECK(!page.firstChildElement("params").isNull());
  BOOST_CHECK(page.nextSiblingElement("page").isNull());
}

BOOST_AUTO_TEST_CASE(filter_settings_load_only_known_direct_children_in_document_order) {
  const SplitIds reader;
  QDomDocument doc;
  BOOST_REQUIRE(doc.setContent(QStringLiteral(R"xml(
    <filter algoContentBased="0">
      <page id="0"><params angle="1"/></page>
      <page id="1"><processing-params autoZonesFound="1"/></page>
      <image id="1"><trim enabled="1" left="23"/><params angle="9"/></image>
      <page id="0"><params angle="2"/></page>
      <page id="0"/>
      <page id="bad"><params angle="3"/></page>
      <page><params angle="4"/></page>
      <page id="77"><params angle="5"/></page>
      <other><page id="0"><params angle="6"/></page></other>
    </filter>)xml")));
  const PageId left = reader.pageId(0);
  const PageId right = reader.pageId(1);
  deskew::Settings deskewSettings;
  deskewSettings.load(reader, doc.documentElement());
  const auto params = deskewSettings.getPageParams(left);
  BOOST_REQUIRE(params);
  BOOST_CHECK_EQUAL(params->deskewAngle(), 2.0);
  BOOST_CHECK(params->detection() == deskew::DETECT_TOP_EDGE);
  BOOST_CHECK(deskewSettings.isParamsNull(right));
  BOOST_CHECK(deskewSettings.isParamsNull(PageId()));

  fix_orientation::Settings orientation;
  orientation.load(reader, doc.documentElement());
  BOOST_CHECK_EQUAL(orientation.getTrim(reader.imageId(1)).left, 23);
  output::Settings outputSettings;
  outputSettings.load(reader, doc.documentElement());
  BOOST_CHECK(outputSettings.isParamsNull(right));
  BOOST_CHECK(outputSettings.getOutputProcessingParams(right).isAutoZonesFound());
  BOOST_CHECK(!outputSettings.getOutputProcessingParams(left).isAutoZonesFound());
}

BOOST_AUTO_TEST_CASE(output_cache_removal_preserves_partial_page_state) {
  const PageId left(ImageId("/scan.tif"), PageId::LEFT_PAGE);
  const PageId right(left.imageId(), PageId::RIGHT_PAGE);
  output::Settings settings;
  ZoneSet zones;
  zones.add(Zone(SerializableSpline(QPolygonF(QRectF(1, 2, 30, 40))), PropertySet()));
  settings.setPictureZones(left, zones);
  settings.setFillZones(right, zones);
  settings.setAutoZonesFound(left, true);
  const output::OutputParams cached(QDomDocument().createElement("output"));
  settings.setOutputParams(left, cached);
  settings.setOutputParams(right, cached);
  BOOST_CHECK(settings.isParamsNull(left));
  BOOST_CHECK(settings.isParamsNull(right));
  settings.removeOutputParams(left);
  BOOST_CHECK(!settings.getOutputParams(left));
  BOOST_CHECK(settings.getOutputParams(right));
  settings.setDespeckleLevel(right, 2.5);
  settings.removeAllOutputParams();
  BOOST_CHECK(!settings.getOutputParams(right));
  BOOST_CHECK(settings.isParamsNull(left));
  BOOST_CHECK(settings.getOutputProcessingParams(left).isAutoZonesFound());
  BOOST_CHECK(!settings.pictureZonesForPage(left).empty());
  BOOST_CHECK(!settings.fillZonesForPage(right).empty());
  BOOST_CHECK_EQUAL(settings.getParams(right).despeckleLevel(), 2.5);
  settings.clear();
  BOOST_CHECK(settings.isParamsNull(right));
  BOOST_CHECK(settings.pictureZonesForPage(left).empty());
  BOOST_CHECK(settings.fillZonesForPage(right).empty());
  BOOST_CHECK(!settings.getOutputProcessingParams(left).isAutoZonesFound());
}

BOOST_AUTO_TEST_CASE(output_relinks_each_page_once_and_forgets_removed_cache_only_pages) {
  struct CountingRelinker final : AbstractRelinker {
    mutable int calls = 0;
    QString substitutionPathFor(const RelinkablePath&) const override {
      ++calls;
      return QStringLiteral("/new.tif");
    }
  } relinker;
  const PageId page(ImageId("/original.tif"));
  const PageId cacheOnly(ImageId("/cached.tif"));
  output::Settings settings;
  const output::OutputParams cached(QDomDocument().createElement("output"));
  settings.setOutputParams(cacheOnly, cached);
  settings.removeOutputParams(cacheOnly);
  settings.performRelinking(relinker);
  BOOST_CHECK_EQUAL(relinker.calls, 0);
  settings.setOutputParams(cacheOnly, cached);
  settings.setAutoZonesFound(page, true);
  settings.setDespeckleLevel(page, 2.5);
  settings.removeAllOutputParams();
  settings.performRelinking(relinker);
  BOOST_CHECK_EQUAL(relinker.calls, 1);
  const PageId moved(ImageId("/new.tif"));
  BOOST_CHECK(settings.getOutputProcessingParams(moved).isAutoZonesFound());
  BOOST_CHECK_EQUAL(settings.getParams(moved).despeckleLevel(), 2.5);
}

BOOST_AUTO_TEST_CASE(settings_keep_all_tables_on_failed_relink) {
  struct FailingRelinker final : AbstractRelinker {
    mutable int calls = 0;
    QString substitutionPathFor(const RelinkablePath&) const override {
      if (++calls == 2) {
        throw std::runtime_error("second substitution failed");
      }
      return QStringLiteral("/new.tif");
    }
  } relinker;
  const PageId page(ImageId("/original.tif"));
  output::Settings settings;
  settings.setDespeckleLevel(page, 2.5);
  settings.setAutoZonesFound(page, true);
  // Output now substitutes each page once, even if it has several kinds of settings.
  const PageId other(ImageId("/other.tif"));
  settings.setManualBlackOnWhite(other, false);
  BOOST_CHECK_THROW(settings.performRelinking(relinker), std::runtime_error);
  BOOST_CHECK(settings.getOutputProcessingParams(other).isBlackOnWhiteSetManually());
  BOOST_CHECK(!settings.getParams(other).isBlackOnWhite());
  BOOST_CHECK_EQUAL(settings.getParams(page).despeckleLevel(), 2.5);
  BOOST_CHECK(settings.getOutputProcessingParams(page).isAutoZonesFound());
  BOOST_CHECK(settings.isParamsNull(PageId(ImageId("/new.tif"))));

  fix_orientation::Settings orientation;
  orientation.applyRotation(page.imageId(), OrthogonalRotation(90));
  fix_orientation::ImageTrim trim;
  trim.enabled = true;
  trim.left = 13;
  orientation.setTrim(page.imageId(), trim);
  BOOST_CHECK_THROW(orientation.performRelinking(FailingRelinker()), std::runtime_error);
  BOOST_CHECK_EQUAL(orientation.getRotationFor(page.imageId()).toDegrees(), 90);
  BOOST_CHECK_EQUAL(orientation.getTrim(page.imageId()).left, 13);
}

BOOST_AUTO_TEST_CASE(reading_defaults_does_not_create_settings_and_updates_preserve_other_fields) {
  const PageId left(ImageId("/a.tif"), PageId::LEFT_PAGE);
  const PageId right(left.imageId(), PageId::RIGHT_PAGE);
  output::Settings settings;
  BOOST_CHECK_EQUAL(settings.getParams(left).despeckleLevel(), output::Params().despeckleLevel());
  BOOST_CHECK(settings.isParamsNull(left));
  BOOST_CHECK(!settings.getOutputParams(left));
  settings.setDpi(left, Dpi(300, 400));
  settings.setBlackOnWhite(left, false);
  settings.setDespeckleLevel(left, 0.0);
  settings.setDewarpingResult(left, 1.5, true);
  const auto params = settings.getParams(left);
  BOOST_CHECK(params.outputDpi() == Dpi(300, 400));
  BOOST_CHECK(!params.isBlackOnWhite());
  BOOST_CHECK_EQUAL(params.despeckleLevel(), 0.0);
  BOOST_CHECK_EQUAL(params.dewarpingOptions().getPostDeskewAngle(), 1.5);
  BOOST_CHECK(settings.isParamsNull(right));
}

BOOST_AUTO_TEST_CASE(project_relinker_prefix_modes_and_merge_rejection) {
  ProjectRelinker planner;
  BOOST_CHECK(planner.addPath(RelinkablePath(QStringLiteral("/old/scans/a.tif"), RelinkablePath::File)));
  BOOST_CHECK(!planner.addPath(RelinkablePath(QStringLiteral("/old/scans/a.tif"), RelinkablePath::File)));
  BOOST_CHECK(planner.addPath(RelinkablePath(QStringLiteral("/old/scans/b.tif"), RelinkablePath::File)));
  BOOST_CHECK(planner.addPath(RelinkablePath(QStringLiteral("/old/scans/out"), RelinkablePath::Dir)));
  BOOST_CHECK(!planner.addPath(RelinkablePath(QStringLiteral("/old/other_out"), RelinkablePath::Dir)));
  BOOST_CHECK(!planner.addPath(RelinkablePath(QString(), RelinkablePath::File)));

  ProjectRelinker::Merge merge;
  std::vector<size_t> changed;

  // PrefixMatch::File only matches exact file paths and leaves outputDir untouched.
  BOOST_CHECK(planner.replacePrefix(QStringLiteral("/old/scans/b.tif"), QStringLiteral("/old/scans/b_moved.tif"),
                                    &merge, ProjectRelinker::PrefixMatch::File, &changed));
  BOOST_REQUIRE_EQUAL(changed.size(), 1);
  BOOST_CHECK_EQUAL(changed[0], 1U);
  BOOST_CHECK(planner.outputDir() == QStringLiteral("/old/scans/out"));

  // Collision check rejects mapping a.tif onto b_moved.tif without mutating state.
  BOOST_CHECK(!planner.replacePrefix(QStringLiteral("/old/scans/a.tif"), QStringLiteral("/old/scans/b_moved.tif"),
                                     &merge, ProjectRelinker::PrefixMatch::File, &changed));
  BOOST_CHECK_EQUAL(merge.count, 1);
  BOOST_CHECK(merge.newPath == QStringLiteral("/old/scans/b_moved.tif"));
  BOOST_CHECK(planner.files()[0].path == QStringLiteral("/old/scans/a.tif"));

  // PrefixMatch::Dir rewrites directory prefix across files and outputDir.
  BOOST_CHECK(planner.replacePrefix(QStringLiteral("/old/scans"), QStringLiteral("/new/book"), &merge,
                                    ProjectRelinker::PrefixMatch::Dir, &changed));
  BOOST_REQUIRE_EQUAL(changed.size(), 2);
  BOOST_CHECK(planner.files()[0].path == QStringLiteral("/new/book/a.tif"));
  BOOST_CHECK(planner.files()[1].path == QStringLiteral("/new/book/b_moved.tif"));
  BOOST_CHECK(planner.outputDir() == QStringLiteral("/new/book/out"));

  // PrefixMatch::Auto matches exact file without moving outputDir, even if outputDir shares that prefix.
  ProjectRelinker autoPlanner;
  BOOST_CHECK(autoPlanner.addPath(RelinkablePath(QStringLiteral("/root/scans/out"), RelinkablePath::Dir)));
  BOOST_CHECK(autoPlanner.addPath(RelinkablePath(QStringLiteral("/root/scans"), RelinkablePath::File)));
  BOOST_CHECK(autoPlanner.replacePrefix(QStringLiteral("/root/scans"), QStringLiteral("/root/moved.tif"), &merge,
                                        ProjectRelinker::PrefixMatch::Auto));
  BOOST_REQUIRE_EQUAL(autoPlanner.files().size(), 1U);
  BOOST_CHECK(autoPlanner.files()[0].path == QStringLiteral("/root/moved.tif"));
  BOOST_CHECK(autoPlanner.outputDir() == QStringLiteral("/root/scans/out"));

  // buildRelinker protects relinked target paths from unmapped collisions via |removed.
  const std::shared_ptr<AbstractRelinker> relinker = planner.buildRelinker();
  BOOST_CHECK(relinker->substitutionPathFor(RelinkablePath(QStringLiteral("/old/scans/a.tif"), RelinkablePath::File))
              == QStringLiteral("/new/book/a.tif"));
  BOOST_CHECK(relinker->substitutionPathFor(RelinkablePath(QStringLiteral("/new/book/a.tif"), RelinkablePath::File))
              == QStringLiteral("/new/book/a.tif|removed"));
}

BOOST_AUTO_TEST_SUITE_END()
