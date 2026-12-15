#include <DefaultParams.h>
#include <FileNameDisambiguator.h>
#include <ImageFileInfo.h>
#include <ImageMetadata.h>
#include <OrthogonalRotation.h>
#include <OutputFileNameGenerator.h>
#include <PageInfo.h>
#include <ProjectPages.h>
#include <ProjectReader.h>
#include <ProjectWriter.h>
#include <SelectedPage.h>
#include <StageSequence.h>

#include <filters/deskew/Filter.h>
#include <filters/deskew/Params.h>
#include <filters/deskew/Settings.h>
#include <filters/deskew/SkewDetection.h>
#include <filters/fix_orientation/Filter.h>
#include <filters/fix_orientation/Settings.h>
#include <filters/output/Filter.h>
#include <filters/output/Settings.h>
#include <filters/page_layout/Filter.h>
#include <filters/page_layout/Params.h>
#include <filters/page_layout/Settings.h>
#include <filters/page_split/Filter.h>
#include <filters/page_split/Settings.h>
#include <filters/select_content/DetectionOptions.h>
#include <filters/select_content/Filter.h>
#include <filters/select_content/Params.h>
#include <filters/select_content/Settings.h>
#include <QDir>
#include <QDomDocument>
#include <QTemporaryDir>

#include <boost/test/unit_test.hpp>

#include "TestHelpers.h"

BOOST_AUTO_TEST_SUITE(SharedDefaultParamsSuite)

BOOST_AUTO_TEST_CASE(start_new_project_propagates_deskew_and_select_content_params) {
  DefaultParams startValues;
  DefaultParams::DeskewParams deskewParams;
  deskewParams.setAutoOblique(true);
  deskewParams.setDeskewAngleDeg(7.0);
  deskewParams.setDetection(deskew::DETECT_TOP_EDGE);
  startValues.setDeskewParams(deskewParams);

  DefaultParams::SelectContentParams selectParams;
  selectParams.setContentDetectEnabled(false);
  selectParams.setDetectionOptions(select_content::DetectionOptions(42, 7, false));
  startValues.setSelectContentParams(selectParams);

  auto pages = std::make_shared<ProjectPages>();
  StageSequence stages(pages);
  stages.startNewProject(startValues);

  BOOST_CHECK(stages.deskewFilter()->defaultParams()->isAutoOblique());
  BOOST_CHECK_CLOSE(stages.deskewFilter()->defaultParams()->getDeskewAngleDeg(), 7.0, 1e-9);
  BOOST_CHECK(stages.deskewFilter()->defaultParams()->getDetection() == deskew::DETECT_TOP_EDGE);
  BOOST_CHECK(!stages.selectContentFilter()->defaultParams()->isContentDetectEnabled());
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams()->getDetectionOptions().fillFactor(), 42);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams()->getDetectionOptions().borderTolerance(), 7);
}

BOOST_AUTO_TEST_CASE(profile_change_propagates_deskew_and_select_content_params) {
  DefaultParams startValues;
  auto pages = std::make_shared<ProjectPages>();
  StageSequence stages(pages);
  stages.startNewProject(startValues);

  // Mutate the shared default params (as a profile change would).
  DefaultParams::DeskewParams updated = stages.defaultParams()->getDeskewParams();
  updated.setAutoOblique(true);
  updated.setDeskewAngleDeg(9.0);
  updated.setDetection(deskew::DETECT_TOP_EDGE);
  stages.defaultParams()->setDeskewParams(updated);

  DefaultParams::SelectContentParams updatedSel = stages.defaultParams()->getSelectContentParams();
  updatedSel.setContentDetectEnabled(false);
  updatedSel.setDetectionOptions(select_content::DetectionOptions(13, 31, false));
  stages.defaultParams()->setSelectContentParams(updatedSel);

  BOOST_CHECK(stages.deskewFilter()->defaultParams()->isAutoOblique());
  BOOST_CHECK_CLOSE(stages.deskewFilter()->defaultParams()->getDeskewAngleDeg(), 9.0, 1e-9);
  BOOST_CHECK(stages.deskewFilter()->defaultParams()->getDetection() == deskew::DETECT_TOP_EDGE);
  BOOST_CHECK(!stages.selectContentFilter()->defaultParams()->isContentDetectEnabled());
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams()->getDetectionOptions().fillFactor(), 13);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams()->getDetectionOptions().borderTolerance(), 31);
}

BOOST_AUTO_TEST_CASE(address_stability_across_new_and_load_project_and_load_default_settings) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const std::vector<ImageFileInfo> files{Tests::saveTextPageScan(dir.filePath(QStringLiteral("p0.png")), 300),
                                         Tests::saveTextPageScan(dir.filePath(QStringLiteral("p1.png")), 300)};
  auto pages = ProjectPages::createNew(files, Qt::LeftToRight);
  StageSequence stages(pages);

  const deskew::DeskewParams* const initialDeskewAddr = stages.deskewFilter()->defaultParams().get();
  const select_content::SelectContentParams* const initialScAddr = stages.selectContentFilter()->defaultParams().get();
  BOOST_CHECK_EQUAL(initialDeskewAddr, &stages.defaultParams()->getDeskewParams());
  BOOST_CHECK_EQUAL(initialScAddr, &stages.defaultParams()->getSelectContentParams());

  DefaultParams profileA;
  {
    DefaultParams::DeskewParams dk(2.5, MODE_MANUAL, true);
    dk.setDetection(deskew::DETECT_TOP_EDGE);
    profileA.setDeskewParams(dk);
    DefaultParams::SelectContentParams sc(QSizeF(180.0, 250.0), false, MODE_MANUAL, true);
    sc.setDetectionOptions(select_content::DetectionOptions(55, 12, false));
    profileA.setSelectContentParams(sc);
  }
  stages.startNewProject(profileA);
  BOOST_CHECK_EQUAL(stages.deskewFilter()->defaultParams().get(), initialDeskewAddr);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams().get(), initialScAddr);
  BOOST_CHECK_CLOSE(stages.deskewFilter()->defaultParams()->getDeskewAngleDeg(), 2.5, 1e-9);
  BOOST_CHECK(stages.deskewFilter()->defaultParams()->getDetection() == deskew::DETECT_TOP_EDGE);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams()->getDetectionOptions().fillFactor(), 55);

  DefaultParams profileB;
  {
    DefaultParams::DeskewParams dk(-3.25, MODE_AUTO, false);
    dk.setDetection(deskew::DETECT_CONTENT);
    profileB.setDeskewParams(dk);
    DefaultParams::SelectContentParams sc(QSizeF(195.0, 275.0), true, MODE_AUTO, false);
    sc.setDetectionOptions(select_content::DetectionOptions(88, 22, true));
    profileB.setSelectContentParams(sc);
    DefaultParams::PageLayoutParams pl(
        Margins(14.0, 8.0, 16.0, 12.0),
        page_layout::Alignment(page_layout::Alignment::TOP, page_layout::Alignment::LEFT), true);
    profileB.setPageLayoutParams(pl);
  }
  stages.startNewProject(profileB);
  BOOST_CHECK_EQUAL(stages.deskewFilter()->defaultParams().get(), initialDeskewAddr);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams().get(), initialScAddr);
  BOOST_CHECK_CLOSE(stages.deskewFilter()->defaultParams()->getDeskewAngleDeg(), -3.25, 1e-9);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams()->getDetectionOptions().fillFactor(), 88);

  // Save project with profileA defaults, then load into the same StageSequence -> addresses stay identical!
  const QString projPath = dir.filePath(QStringLiteral("proj_with_defaults.ScanTailor"));
  const OutputFileNameGenerator outGen(std::make_shared<FileNameDisambiguator>(), dir.path(), Qt::LeftToRight);
  BOOST_REQUIRE(
      ProjectWriter(pages, SelectedPage(), outGen, dir.path()).write(projPath, {}, ProcessingOptions(), profileA));
  QDomDocument docWithDefaults;
  {
    QFile f(projPath);
    BOOST_REQUIRE(f.open(QIODevice::ReadOnly) && docWithDefaults.setContent(&f));
  }
  const ProjectReader readerWithDefaults(docWithDefaults, projPath);
  stages.loadProject(readerWithDefaults, profileB);
  BOOST_CHECK_EQUAL(stages.deskewFilter()->defaultParams().get(), initialDeskewAddr);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams().get(), initialScAddr);
  BOOST_CHECK_CLOSE(stages.deskewFilter()->defaultParams()->getDeskewAngleDeg(), 2.5, 1e-9);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams()->getDetectionOptions().fillFactor(), 55);

  // Load legacy project without <default-params> -> fallbackB is used, addresses stay identical!
  QDomDocument docWithoutDefaults;
  docWithoutDefaults.setContent(
      QStringLiteral("<project version=\"10\" outputDirectory=\"\" layoutDirection=\"LTR\"/>"));
  const ProjectReader readerWithoutDefaults(docWithoutDefaults);
  stages.loadProject(readerWithoutDefaults, profileB);
  BOOST_CHECK_EQUAL(stages.deskewFilter()->defaultParams().get(), initialDeskewAddr);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams().get(), initialScAddr);
  BOOST_CHECK_CLOSE(stages.deskewFilter()->defaultParams()->getDeskewAngleDeg(), -3.25, 1e-9);
  BOOST_CHECK_EQUAL(stages.selectContentFilter()->defaultParams()->getDetectionOptions().fillFactor(), 88);

  // loadDefaultSettings initializes unconfigured p0 while preserving explicit per-page settings on p1.
  const PageSequence seq = pages->toPageSequence(PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(seq.numPages(), 2u);
  const PageInfo p0 = seq.pageAt(0);
  const PageInfo p1 = seq.pageAt(1);

  OrthogonalRotation rot180;
  rot180.nextClockwiseDirection();
  rot180.nextClockwiseDirection();
  stages.fixOrientationFilter()->settings()->applyRotation(p1.imageId(), rot180);
  page_split::Settings::UpdateAction psManual;
  psManual.setLayoutType(page_split::SINGLE_PAGE_UNCUT);
  stages.pageSplitFilter()->settings()->updatePage(p1.imageId(), psManual);
  stages.deskewFilter()->settings()->setPageParams(
      p1.id(), deskew::Params(4.5, 0.0, deskew::Dependencies(), MODE_MANUAL, MODE_MANUAL, deskew::DETECT_TOP_EDGE));
  stages.selectContentFilter()->settings()->setPageParams(
      p1.id(), select_content::Params(QRectF(0, 0, 50, 50), QSizeF(), QRectF(0, 0, 50, 50),
                                      select_content::Dependencies(), MODE_MANUAL, MODE_MANUAL, true));
  stages.pageLayoutFilter()->settings()->setPageParams(
      p1.id(), page_layout::Params(Margins(1, 2, 3, 4), QRectF(), QRectF(), QSizeF(), page_layout::Alignment(), false));
  output::Params p1Out;
  p1Out.setOutputDpi(Dpi(450, 450));
  stages.outputFilter()->settings()->setParams(p1.id(), p1Out);

  stages.loadDefaultSettings(p0);
  stages.loadDefaultSettings(p1);

  BOOST_CHECK_CLOSE(stages.deskewFilter()->settings()->getPageParams(p0.id())->deskewAngle(), -3.25, 1e-9);
  BOOST_CHECK(stages.pageLayoutFilter()->settings()->getPageParams(p0.id())->isAutoMarginsEnabled());
  BOOST_CHECK_EQUAL(stages.fixOrientationFilter()->settings()->getRotationFor(p1.imageId()).toDegrees(), 180);
  BOOST_CHECK(*stages.pageSplitFilter()->settings()->getPageRecord(p1.imageId()).layoutType()
              == page_split::SINGLE_PAGE_UNCUT);
  BOOST_CHECK_CLOSE(stages.deskewFilter()->settings()->getPageParams(p1.id())->deskewAngle(), 4.5, 1e-9);
  BOOST_CHECK(stages.selectContentFilter()->settings()->getPageParams(p1.id())->isFineTuningEnabled());
  BOOST_CHECK_CLOSE(stages.pageLayoutFilter()->settings()->getPageParams(p1.id())->hardMarginsMM().left(), 1.0, 1e-9);
  BOOST_CHECK(stages.outputFilter()->settings()->getParams(p1.id()).outputDpi() == Dpi(450, 450));
}

BOOST_AUTO_TEST_SUITE_END()