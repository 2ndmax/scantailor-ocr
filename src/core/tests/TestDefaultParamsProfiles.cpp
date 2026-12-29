// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectFileTestHelpers.h"

using namespace project_file_test;

namespace {
bool writeTextFile(const QString& path, const QByteArray& content) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && (file.write(content) == content.size());
}

QByteArray profileXml(const int version) {
  return "<profile version=\"" + QByteArray::number(version) + "\"><default-params/></profile>";
}
}  // namespace

BOOST_AUTO_TEST_SUITE(DefaultParamsProfilesTestSuite)

BOOST_AUTO_TEST_CASE(test_profiles_store_formats_and_read_older_versions) {
  ProcessingOptions options;
  options.formats.pdf = false;
  options.formats.hocr = true;
  options.pdf.textLayer = false;
  ProjectProfile profile;
  profile.processingOptions = options;
  QDomDocument doc;
  const ProjectProfile read(profile.toXml(doc, "profile"));
  BOOST_CHECK(read.processingOptions.formats == options.formats);
  BOOST_CHECK(!read.processingOptions.pdf.textLayer);

  // A profile of version 1.0.x.
  const QDomDocument oldDoc
      = parse(QStringLiteral("<profile><processing-options><ocr enabled=\"0\"/></processing-options></profile>"));
  const ProjectProfile oldProfile(oldDoc.documentElement());
  BOOST_CHECK(!oldProfile.processingOptions.pdf.textLayer);
  BOOST_CHECK(oldProfile.processingOptions.formats == ProcessingOptions::Formats());
}

// A profile file that can't be read right now (locked, damaged, from a newer version) falls back
// for this session only; the choice in the settings is kept for the next start.
BOOST_AUTO_TEST_CASE(test_unreadable_start_profile_keeps_the_choice) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const DefaultParamsProfileManager manager(dir.path());
  BOOST_REQUIRE(writeTextFile(dir.filePath("Damaged.stp"), "<profile version="));
  BOOST_REQUIRE(writeTextFile(dir.filePath("Newer.stp"), profileXml(PROJECT_VERSION + 1)));

  for (const char* const rawName : {"Damaged", "Newer"}) {
    const QString name = QString::fromLatin1(rawName);
    const DefaultParamsProfileManager::StartProfile start = manager.startProfile(name);
    BOOST_CHECK(start.params != nullptr);
    BOOST_CHECK(start.name == "Default");
    BOOST_CHECK_MESSAGE(start.storedName == name, name.toStdString());
  }

  // A profile that is gone for good is replaced in the settings.
  const DefaultParamsProfileManager::StartProfile missing = manager.startProfile("Missing");
  BOOST_CHECK(missing.name == "Default");
  BOOST_CHECK(missing.storedName == "Default");
}

// Missing values come from the defaults, so older profiles are fine; only newer ones are refused.
BOOST_AUTO_TEST_CASE(test_profiles_of_older_versions_are_read) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const DefaultParamsProfileManager manager(dir.path());
  for (const int version :
       {PROJECT_VERSION_UPSTREAM_OLD, PROJECT_VERSION_UPSTREAM, PROJECT_VERSION - 1, PROJECT_VERSION}) {
    BOOST_REQUIRE(writeTextFile(dir.filePath("Old.stp"), profileXml(version)));
    BOOST_CHECK_MESSAGE(manager.readProfile("Old") != nullptr, version);
  }
  BOOST_REQUIRE(writeTextFile(dir.filePath("Old.stp"), profileXml(PROJECT_VERSION + 1)));
  DefaultParamsProfileManager::LoadStatus status = DefaultParamsProfileManager::SUCCESS;
  BOOST_CHECK(manager.readProfile("Old", &status) == nullptr);
  BOOST_CHECK(status == DefaultParamsProfileManager::INCOMPATIBLE_VERSION_ERROR);
}

// A profile saved in the current format next to its old .xml file.
BOOST_AUTO_TEST_CASE(test_profile_with_stp_and_xml_file) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const DefaultParamsProfileManager manager(dir.path());
  BOOST_REQUIRE(writeTextFile(dir.filePath("Both.stp"), profileXml(PROJECT_VERSION)));
  BOOST_REQUIRE(writeTextFile(dir.filePath("Both.xml"), profileXml(PROJECT_VERSION_UPSTREAM)));

  const std::list<QString> profiles = manager.getProfileList();
  BOOST_CHECK_EQUAL(std::count(profiles.begin(), profiles.end(), QString("Both")), 1);

  BOOST_CHECK(manager.deleteProfile("Both"));
  BOOST_CHECK(manager.readProfile("Both") == nullptr);
  BOOST_CHECK(manager.getProfileList().empty());
}

BOOST_AUTO_TEST_CASE(test_default_params_omit_dewarping_runtime_results) {
  output::DewarpingOptions dewarp(output::AUTO);
  dewarp.setPostDeskewAngle(3.25);
  dewarp.setNoModelFound(true);

  DefaultParams profile;
  profile.outputOptions.dewarpingOptions = dewarp;

  QDomDocument doc;
  const QDomElement root = profile.toXml(doc, "default-params");
  const QDomElement dewarpEl = root.namedItem("output-params").toElement().namedItem("dewarpingOptions").toElement();
  BOOST_REQUIRE(!dewarpEl.isNull());
  BOOST_CHECK(!dewarpEl.hasAttribute("postDeskewAngle"));
  BOOST_CHECK(!dewarpEl.hasAttribute("noModelFound"));

  // Per-page serialization (default includeResults=true) still preserves runtime results.
  const QDomElement pageDewarpEl = dewarp.toXml(doc, "dewarpingOptions");
  BOOST_CHECK(pageDewarpEl.hasAttribute("postDeskewAngle"));
  BOOST_CHECK(pageDewarpEl.hasAttribute("noModelFound"));
}

BOOST_AUTO_TEST_CASE(test_profile_manager_rejects_reserved_names_and_oversized_streams) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const DefaultParamsProfileManager manager(dir.path());
  const ProjectProfile defaults;

  for (const QString& badName :
       {QStringLiteral("CON"), QStringLiteral("nul"), QStringLiteral("COM1"), QStringLiteral("trail."),
        QStringLiteral("trail "), QStringLiteral("../escape"), QStringLiteral("a/b")}) {
    BOOST_CHECK_MESSAGE(!manager.writeProfile(defaults, badName), badName.toStdString());
    DefaultParamsProfileManager::LoadStatus status = DefaultParamsProfileManager::SUCCESS;
    BOOST_CHECK_MESSAGE(manager.readProfile(badName, &status) == nullptr, badName.toStdString());
    BOOST_CHECK(status == DefaultParamsProfileManager::IO_ERROR);
  }

  QByteArray oversized(16 * 1024 * 1024 + 1, ' ');
  QBuffer buf(&oversized);
  BOOST_REQUIRE(buf.open(QIODevice::ReadOnly));
  DefaultParamsProfileManager::LoadStatus status = DefaultParamsProfileManager::SUCCESS;
  BOOST_CHECK(manager.readProfile(buf, &status) == nullptr);
  BOOST_CHECK(status == DefaultParamsProfileManager::IO_ERROR);
}

BOOST_AUTO_TEST_CASE(test_output_options_profile_roundtrip_and_page_preservation) {
  // 1. Empty/incomplete <output-params/> defaults all seven fields identically to built-in OutputOptions.
  {
    const QDomDocument emptyDoc = parse(QStringLiteral("<default-params><output-params/></default-params>"));
    const DefaultParams emptyDefaults(emptyDoc.documentElement());
    const output::OutputOptions& opts = emptyDefaults.outputOptions;
    BOOST_CHECK(opts.dpi == Dpi(600, 600));
    BOOST_CHECK(opts.colorParams.colorMode() == output::BLACK_AND_WHITE);
    BOOST_CHECK(!opts.splittingOptions.isSplitOutput());
    BOOST_CHECK(opts.pictureShapeOptions.getPictureShape() == output::FREE_SHAPE);
    BOOST_CHECK_CLOSE(opts.depthPerception.value(), 2.0, 1e-9);
    BOOST_CHECK(opts.dewarpingOptions.dewarpingMode() == output::OFF);
    BOOST_CHECK_CLOSE(opts.despeckleLevel, 1.0, 1e-9);
  }

  // 2. Distinct non-default values across all seven fields roundtrip cleanly via Profile XML.
  output::BlackWhiteOptions bw;
  bw.setBinarizationMethod(output::T_SAUVOLA);
  output::BlackWhiteOptions::MethodValues mv = bw.values(output::T_SAUVOLA);
  mv.thresholdAdjustment = 12;
  bw.setValues(output::T_SAUVOLA, mv);
  bw.setLowerBound(15);
  bw.setUpperBound(240);
  bw.setColoredDimming(0.5);
  bw.segmenter().enabled = true;
  bw.segmenter().noiseReduction = 11;

  output::ColorCommonOptions cc;
  cc.setFillMargins(false);
  cc.setFillOffcut(false);
  cc.setFillOutsidePageBox(true);
  cc.setFillingColor(output::FILL_WHITE);
  cc.setGrayscaleOutput(true);

  output::ColorParams cp;
  cp.setColorMode(output::MIXED);
  cp.setBlackWhiteOptions(bw);
  cp.setColorCommonOptions(cc);

  output::SplittingOptions split;
  split.setSplitOutput(true);
  split.setSplittingMode(output::COLOR_FOREGROUND);
  split.setOriginalBackgroundEnabled(true);

  output::PictureShapeOptions shape;
  shape.setPictureShape(output::RECTANGULAR_SHAPE);
  shape.setSensitivity(85);
  shape.setHigherSearchSensitivity(true);

  output::DewarpingOptions dewarp(output::AUTO);
  dewarp.setPostDeskew(false);
  dewarp.setEvenOutLetterWidths(true);
  dewarp.setPostDeskewAngle(4.25);
  dewarp.setNoModelFound(true);

  const output::OutputOptions custom{Dpi(300, 450), cp, split, shape, output::DepthPerception(2.7), dewarp, 2.7};
  DefaultParams profile;
  profile.outputOptions = custom;

  QDomDocument doc;
  const QDomElement root = profile.toXml(doc, QStringLiteral("default-params"));
  const QDomElement outEl = root.namedItem(QStringLiteral("output-params")).toElement();
  BOOST_REQUIRE(!outEl.isNull());
  BOOST_CHECK(!outEl.firstChildElement(QStringLiteral("colorParams")).isNull());
  BOOST_CHECK(outEl.firstChildElement(QStringLiteral("color-params")).isNull());
  BOOST_CHECK(!outEl.firstChildElement(QStringLiteral("splittingOptions")).isNull());
  BOOST_CHECK(!outEl.firstChildElement(QStringLiteral("pictureShapeOptions")).isNull());
  BOOST_CHECK(!outEl.firstChildElement(QStringLiteral("dewarpingOptions")).isNull());

  const DefaultParams reloaded(root);
  const output::OutputOptions& r = reloaded.outputOptions;
  BOOST_CHECK(r.dpi == Dpi(300, 450));
  BOOST_CHECK(r.colorParams.colorMode() == output::MIXED);
  BOOST_CHECK(r.colorParams.blackWhiteOptions().getBinarizationMethod() == output::T_SAUVOLA);
  BOOST_CHECK_EQUAL(r.colorParams.blackWhiteOptions().values().thresholdAdjustment, 12);
  BOOST_CHECK_EQUAL(r.colorParams.blackWhiteOptions().segmenter().noiseReduction, 11);
  BOOST_CHECK(!r.colorParams.colorCommonOptions().fillMargins());
  BOOST_CHECK(r.colorParams.colorCommonOptions().fillOutsidePageBox());
  BOOST_CHECK(r.colorParams.colorCommonOptions().getFillingColor() == output::FILL_WHITE);
  BOOST_CHECK(r.splittingOptions.isSplitOutput());
  BOOST_CHECK(r.splittingOptions.getSplittingMode() == output::COLOR_FOREGROUND);
  BOOST_CHECK(r.splittingOptions.isOriginalBackgroundEnabled());
  BOOST_CHECK(r.pictureShapeOptions.getPictureShape() == output::RECTANGULAR_SHAPE);
  BOOST_CHECK_EQUAL(r.pictureShapeOptions.getSensitivity(), 85);
  BOOST_CHECK(r.pictureShapeOptions.isHigherSearchSensitivity());
  BOOST_CHECK_CLOSE(r.depthPerception.value(), 2.7, 1e-9);
  BOOST_CHECK(r.dewarpingOptions.dewarpingMode() == output::AUTO);
  BOOST_CHECK(!r.dewarpingOptions.needPostDeskew());
  BOOST_CHECK(r.dewarpingOptions.evenOutLetterWidths());
  // Profile format discards per-page runtime results.
  BOOST_CHECK_CLOSE(r.dewarpingOptions.getPostDeskewAngle(), 0.0, 1e-9);
  BOOST_CHECK(!r.dewarpingOptions.noModelFound());
  BOOST_CHECK_CLOSE(r.despeckleLevel, 2.7, 1e-9);

  // 3. Invalid DPI and despeckle edge cases differ cleanly between Profile and Page formats.
  const QDomDocument badDpiDoc
      = parse(QStringLiteral("<output-params><dpi horizontal=\"71\" vertical=\"300\"/></output-params>"));
  BOOST_CHECK(output::OutputOptions::fromXml(badDpiDoc.documentElement(), output::OutputOptions::Format::Profile).dpi
              == Dpi(600, 600));
  const QDomDocument negDespeckleDoc = parse(QStringLiteral("<output-params despeckleLevel=\"-1\"/>"));
  BOOST_CHECK_SMALL(
      output::OutputOptions::fromXml(negDespeckleDoc.documentElement(), output::OutputOptions::Format::Profile)
          .despeckleLevel,
      1e-9);
  BOOST_CHECK_SMALL(output::Params(negDespeckleDoc.documentElement()).despeckleLevel(), 1e-9);
  const QDomDocument overDespeckleDoc = parse(QStringLiteral("<output-params despeckleLevel=\"25\"/>"));
  BOOST_CHECK_CLOSE(
      output::OutputOptions::fromXml(overDespeckleDoc.documentElement(), output::OutputOptions::Format::Profile)
          .despeckleLevel,
      output::OutputOptions::MAX_DESPECKLE, 1e-9);
  const QDomDocument namedDespeckleDoc = parse(QStringLiteral("<output-params despeckleLevel=\"off\"/>"));
  BOOST_CHECK_CLOSE(
      output::OutputOptions::fromXml(namedDespeckleDoc.documentElement(), output::OutputOptions::Format::Profile)
          .despeckleLevel,
      output::OutputOptions::DEFAULT_DESPECKLE, 1e-9);
  BOOST_CHECK_SMALL(output::Params(namedDespeckleDoc.documentElement()).despeckleLevel(), 1e-9);

  // 4. Filter::loadDefaultSettings initializes new pages without overwriting already edited pages.
  output::Filter filter(std::make_shared<ProcessingOptions>());
  const PageInfo pageA(PageId(ImageId(QStringLiteral("a.png"))), ImageMetadata(QSize(100, 100), Dpi(300, 300)), 1,
                       false, false);
  const PageInfo pageB(PageId(ImageId(QStringLiteral("b.png"))), ImageMetadata(QSize(100, 100), Dpi(300, 300)), 1,
                       false, false);
  filter.loadDefaultSettings(pageA, r);
  const output::Params pageAParams = filter.settings()->getParams(pageA.id());
  BOOST_CHECK(pageAParams.outputDpi() == Dpi(300, 450));
  BOOST_CHECK_CLOSE(pageAParams.despeckleLevel(), 2.7, 1e-9);
  BOOST_CHECK(pageAParams.splittingOptions().isSplitOutput());

  // Modify defaults, re-apply to pageA (must keep existing settings) and apply to new pageB (must adopt new defaults).
  output::OutputOptions updated = r;
  updated.dpi = Dpi(400, 400);
  updated.despeckleLevel = 1.4;
  filter.loadDefaultSettings(pageA, updated);
  filter.loadDefaultSettings(pageB, updated);
  BOOST_CHECK(filter.settings()->getParams(pageA.id()).outputDpi() == Dpi(300, 450));
  BOOST_CHECK_CLOSE(filter.settings()->getParams(pageA.id()).despeckleLevel(), 2.7, 1e-9);
  BOOST_CHECK(filter.settings()->getParams(pageB.id()).outputDpi() == Dpi(400, 400));
  BOOST_CHECK_CLOSE(filter.settings()->getParams(pageB.id()).despeckleLevel(), 1.4, 1e-9);
}

BOOST_AUTO_TEST_CASE(test_profile_subtypes_fields_values_and_xml_matrix) {
  QDomDocument doc;

  // 1. FixOrientationParams: all 4 quarter turns, value ctor, empty XML ctor.
  for (int turns = 0; turns < 4; ++turns) {
    OrthogonalRotation rot;
    for (int i = 0; i < turns; ++i) {
      rot.nextClockwiseDirection();
    }
    const DefaultParams::FixOrientationParams p(rot);
    BOOST_CHECK_EQUAL(p.imageRotation.toDegrees(), turns * 90);
    const QDomElement el = p.toXml(doc, QStringLiteral("fix-orientation-params"));
    BOOST_CHECK(!el.firstChildElement(QStringLiteral("imageRotation")).isNull());
    const DefaultParams::FixOrientationParams restored(el);
    BOOST_CHECK_EQUAL(restored.imageRotation.toDegrees(), turns * 90);
  }
  BOOST_CHECK_EQUAL(DefaultParams::FixOrientationParams().imageRotation.toDegrees(), 0);
  BOOST_CHECK_EQUAL(
      DefaultParams::FixOrientationParams(doc.createElement(QStringLiteral("empty"))).imageRotation.toDegrees(), 0);

  // 2. PageSplitParams: layouts, LTR/RTL, detectionMethod, and missing detectionMethod fallback.
  {
    const DefaultParams::PageSplitParams def;
    BOOST_CHECK(def.layoutType == page_split::AUTO_LAYOUT_TYPE);
    BOOST_CHECK(def.pageOrder == Qt::LeftToRight);
    BOOST_CHECK(def.detectionMethod == page_split::SPINE_LINE_DETECTION);

    for (const page_split::LayoutType lt : {page_split::AUTO_LAYOUT_TYPE, page_split::SINGLE_PAGE_UNCUT,
                                            page_split::PAGE_PLUS_OFFCUT, page_split::TWO_PAGES}) {
      for (const Qt::LayoutDirection dir : {Qt::LeftToRight, Qt::RightToLeft}) {
        for (const page_split::SplitDetectionMethod m :
             {page_split::EDGES_DETECTION, page_split::SPINE_LINE_DETECTION}) {
          DefaultParams::PageSplitParams ps(lt);
          ps.pageOrder = dir;
          ps.detectionMethod = m;
          const QDomElement el = ps.toXml(doc, QStringLiteral("page-split-params"));
          const DefaultParams::PageSplitParams restored(el);
          BOOST_CHECK(restored.layoutType == lt);
          BOOST_CHECK(restored.pageOrder == dir);
          BOOST_CHECK(restored.detectionMethod == m);
        }
      }
    }

    QDomElement legacySplit = doc.createElement(QStringLiteral("page-split-params"));
    legacySplit.setAttribute(QStringLiteral("layoutType"), QStringLiteral("two-pages"));
    const DefaultParams::PageSplitParams fromLegacy(legacySplit);
    BOOST_CHECK(fromLegacy.layoutType == page_split::TWO_PAGES);
    BOOST_CHECK(fromLegacy.pageOrder == Qt::LeftToRight);
    BOOST_CHECK(fromLegacy.detectionMethod == page_split::SPINE_LINE_DETECTION);
  }

  // 3. DeskewParams: 0, +3.75, -4.25, modes, autoOblique, detection, XML clamping vs value ctor, CLI sign.
  {
    const DefaultParams::DeskewParams def;
    BOOST_CHECK_EQUAL(def.deskewAngleDeg, 0.0);
    BOOST_CHECK(def.mode == MODE_AUTO);
    BOOST_CHECK(!def.autoOblique);
    BOOST_CHECK(def.detection == deskew::DETECT_CONTENT);

    for (const double angle : {0.0, 3.75, -4.25}) {
      for (const AutoManualMode mode : {MODE_AUTO, MODE_MANUAL, MODE_DISABLED}) {
        for (const bool oblique : {false, true}) {
          for (const deskew::SkewDetection det : {deskew::DETECT_CONTENT, deskew::DETECT_TOP_EDGE}) {
            DefaultParams::DeskewParams dk(angle, mode, oblique);
            dk.detection = det;
            const QDomElement el = dk.toXml(doc, QStringLiteral("deskew-params"));
            const DefaultParams::DeskewParams restored(el);
            BOOST_CHECK_CLOSE(restored.deskewAngleDeg, angle, 1e-9);
            BOOST_CHECK(restored.mode == mode);
            BOOST_CHECK_EQUAL(restored.autoOblique, oblique);
            BOOST_CHECK(restored.detection == det);
            BOOST_CHECK_CLOSE(deskew::spinBoxToDegrees(deskew::degreesToSpinBox(restored.deskewAngleDeg)), angle, 1e-9);
          }
        }
      }
    }

    // XML clamps to [-MAX_DESKEW_ANGLE_DEG, MAX_DESKEW_ANGLE_DEG], non-finite -> 0.
    for (const char* bad : {"nan", "inf", "-inf", "not-a-num"}) {
      QDomElement el = doc.createElement(QStringLiteral("deskew-params"));
      el.setAttribute(QStringLiteral("deskewAngleDeg"), QString::fromLatin1(bad));
      BOOST_CHECK_EQUAL(DefaultParams::DeskewParams(el).deskewAngleDeg, 0.0);
    }
    {
      QDomElement el = doc.createElement(QStringLiteral("deskew-params"));
      el.setAttribute(QStringLiteral("deskewAngleDeg"), QStringLiteral("-100"));
      BOOST_CHECK_EQUAL(DefaultParams::DeskewParams(el).deskewAngleDeg, -deskew::MAX_DESKEW_ANGLE_DEG);
      el.setAttribute(QStringLiteral("deskewAngleDeg"), QStringLiteral("100"));
      BOOST_CHECK_EQUAL(DefaultParams::DeskewParams(el).deskewAngleDeg, deskew::MAX_DESKEW_ANGLE_DEG);
    }
  }

  // 4. SelectContentParams: all 7 fields, distinct pageRectSize vs pageDetectionBox, equality, validation.
  {
    const DefaultParams::SelectContentParams def;
    BOOST_CHECK_CLOSE(def.pageRectSize.width(), 210.0, 1e-9);
    BOOST_CHECK_CLOSE(def.pageRectSize.height(), 297.0, 1e-9);
    BOOST_CHECK(def.contentDetectEnabled);
    BOOST_CHECK(def.pageDetectMode == MODE_DISABLED);
    BOOST_CHECK(!def.fineTuneCorners);
    BOOST_CHECK(def.detectionOptions == select_content::DetectionOptions());
    BOOST_CHECK_EQUAL(def.getPageDetectionBox().width(), 0.0);
    BOOST_CHECK_EQUAL(def.getPageDetectionBox().height(), 0.0);
    BOOST_CHECK_CLOSE(def.getPageDetectionTolerance(), 0.1, 1e-9);

    DefaultParams::SelectContentParams sc(QSizeF(148.5, 210.25), false, MODE_MANUAL, true);
    sc.detectionOptions = select_content::DetectionOptions(73, 19, true);
    sc.setPageDetectionBox(QSizeF(123.5, 198.25));
    sc.setPageDetectionTolerance(0.37);

    const QDomElement el = sc.toXml(doc, QStringLiteral("select-content-params"));
    const DefaultParams::SelectContentParams restored(el);
    BOOST_CHECK(restored == sc);
    BOOST_CHECK(!(restored != sc));
    BOOST_CHECK_CLOSE(restored.pageRectSize.width(), 148.5, 1e-9);
    BOOST_CHECK_CLOSE(restored.pageRectSize.height(), 210.25, 1e-9);
    BOOST_CHECK(!restored.contentDetectEnabled);
    BOOST_CHECK(restored.pageDetectMode == MODE_MANUAL);
    BOOST_CHECK(restored.fineTuneCorners);
    BOOST_CHECK(restored.detectionOptions == select_content::DetectionOptions(73, 19, true));
    BOOST_CHECK_CLOSE(restored.getPageDetectionBox().width(), 123.5, 1e-9);
    BOOST_CHECK_CLOSE(restored.getPageDetectionBox().height(), 198.25, 1e-9);
    BOOST_CHECK_CLOSE(restored.getPageDetectionTolerance(), 0.37, 1e-9);

    // Every single one of the 7 fields participates in operator== / operator!=.
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.pageRectSize = QSizeF(149.5, 210.25);
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.contentDetectEnabled = true;
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.pageDetectMode = MODE_AUTO;
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.fineTuneCorners = false;
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.detectionOptions = select_content::DetectionOptions(74, 19, true);
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.setPageDetectionBox(QSizeF(124.5, 198.25));
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.setPageDetectionTolerance(0.38);
      BOOST_CHECK(diff != sc);
    }

    // Page detection box: single free axis, negative, NaN, +/-Inf via setter AND XML separately.
    DefaultParams::SelectContentParams boxOnly;
    boxOnly.setPageDetectionBox(QSizeF(150.0, 0.0));
    BOOST_CHECK_EQUAL(boxOnly.getPageDetectionBox().width(), 150.0);
    BOOST_CHECK_EQUAL(boxOnly.getPageDetectionBox().height(), 0.0);
    BOOST_CHECK(!boxOnly.toXml(doc, QStringLiteral("sc")).namedItem(QStringLiteral("page-detection-box")).isNull());

    boxOnly.setPageDetectionBox(QSizeF(0.0, 210.0));
    BOOST_CHECK_EQUAL(boxOnly.getPageDetectionBox().width(), 0.0);
    BOOST_CHECK_EQUAL(boxOnly.getPageDetectionBox().height(), 210.0);
    BOOST_CHECK(!boxOnly.toXml(doc, QStringLiteral("sc")).namedItem(QStringLiteral("page-detection-box")).isNull());

    const double qnan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    boxOnly.setPageDetectionBox(QSizeF(-10.0, 200.0));
    BOOST_CHECK(boxOnly.getPageDetectionBox() == QSizeF(0.0, 200.0));
    boxOnly.setPageDetectionBox(QSizeF(150.0, -5.0));
    BOOST_CHECK(boxOnly.getPageDetectionBox() == QSizeF(150.0, 0.0));
    boxOnly.setPageDetectionBox(QSizeF(qnan, 120.0));
    BOOST_CHECK(boxOnly.getPageDetectionBox() == QSizeF(0.0, 120.0));
    boxOnly.setPageDetectionBox(QSizeF(130.0, qnan));
    BOOST_CHECK(boxOnly.getPageDetectionBox() == QSizeF(130.0, 0.0));
    boxOnly.setPageDetectionBox(QSizeF(inf, 120.0));
    BOOST_CHECK(boxOnly.getPageDetectionBox() == QSizeF(0.0, 120.0));
    boxOnly.setPageDetectionBox(QSizeF(130.0, -inf));
    BOOST_CHECK(boxOnly.getPageDetectionBox() == QSizeF(130.0, 0.0));
    boxOnly.setPageDetectionBox(QSizeF(1e8, 50.0));
    BOOST_CHECK_CLOSE(boxOnly.getPageDetectionBox().width(), 1e8, 1e-9);

    auto boxFromXml = [&doc](const QString& w, const QString& h) {
      QDomElement p = doc.createElement(QStringLiteral("select-content-params"));
      QDomElement b = doc.createElement(QStringLiteral("page-detection-box"));
      b.setAttribute(QStringLiteral("width"), w);
      b.setAttribute(QStringLiteral("height"), h);
      p.appendChild(b);
      return DefaultParams::SelectContentParams(p).getPageDetectionBox();
    };
    BOOST_CHECK(boxFromXml(QStringLiteral("-10"), QStringLiteral("200")) == QSizeF(0.0, 200.0));
    BOOST_CHECK(boxFromXml(QStringLiteral("150"), QStringLiteral("-5")) == QSizeF(150.0, 0.0));
    BOOST_CHECK(boxFromXml(QStringLiteral("nan"), QStringLiteral("120")) == QSizeF(0.0, 120.0));
    BOOST_CHECK(boxFromXml(QStringLiteral("inf"), QStringLiteral("-inf")) == QSizeF(0.0, 0.0));
    BOOST_CHECK_CLOSE(boxFromXml(QStringLiteral("1e8"), QStringLiteral("50")).width(), 1e7, 1e-9);

    // Tolerance validation via setter AND XML separately.
    DefaultParams::SelectContentParams tolTest;
    tolTest.setPageDetectionTolerance(-0.25);
    BOOST_CHECK_EQUAL(tolTest.getPageDetectionTolerance(), 0.0);
    tolTest.setPageDetectionTolerance(0.0);
    BOOST_CHECK_EQUAL(tolTest.getPageDetectionTolerance(), 0.0);
    tolTest.setPageDetectionTolerance(1.0);
    BOOST_CHECK_EQUAL(tolTest.getPageDetectionTolerance(), 1.0);
    tolTest.setPageDetectionTolerance(1.75);
    BOOST_CHECK_EQUAL(tolTest.getPageDetectionTolerance(), 1.0);
    tolTest.setPageDetectionTolerance(qnan);
    BOOST_CHECK_CLOSE(tolTest.getPageDetectionTolerance(), 0.1, 1e-9);
    tolTest.setPageDetectionTolerance(inf);
    BOOST_CHECK_CLOSE(tolTest.getPageDetectionTolerance(), 0.1, 1e-9);
    tolTest.setPageDetectionTolerance(-inf);
    BOOST_CHECK_CLOSE(tolTest.getPageDetectionTolerance(), 0.1, 1e-9);

    auto tolFromXml = [&doc](const QString& val) {
      QDomElement p = doc.createElement(QStringLiteral("select-content-params"));
      p.setAttribute(QStringLiteral("pageDetectionTolerance"), val);
      return DefaultParams::SelectContentParams(p).getPageDetectionTolerance();
    };
    BOOST_CHECK_EQUAL(tolFromXml(QStringLiteral("-0.25")), 0.0);
    BOOST_CHECK_EQUAL(tolFromXml(QStringLiteral("0")), 0.0);
    BOOST_CHECK_CLOSE(tolFromXml(QStringLiteral("0.37")), 0.37, 1e-9);
    BOOST_CHECK_EQUAL(tolFromXml(QStringLiteral("1")), 1.0);
    BOOST_CHECK_EQUAL(tolFromXml(QStringLiteral("1.75")), 1.0);
    BOOST_CHECK_CLOSE(tolFromXml(QStringLiteral("nan")), 0.1, 1e-9);
    BOOST_CHECK_CLOSE(tolFromXml(QStringLiteral("inf")), 0.1, 1e-9);
    BOOST_CHECK_CLOSE(tolFromXml(QStringLiteral("-inf")), 0.1, 1e-9);
    BOOST_CHECK_CLOSE(tolFromXml(QStringLiteral("bogus")), 0.1, 1e-9);
  }

  // 5. PageLayoutParams: default margins (10,5,10,5) vs empty XML (0,0,0,0), asymmetric margins, alignment,
  // output-size.
  {
    const DefaultParams::PageLayoutParams def;
    BOOST_CHECK_EQUAL(def.hardMargins.left(), 10.0);
    BOOST_CHECK_EQUAL(def.hardMargins.top(), 5.0);
    BOOST_CHECK_EQUAL(def.hardMargins.right(), 10.0);
    BOOST_CHECK_EQUAL(def.hardMargins.bottom(), 5.0);
    BOOST_CHECK(!def.autoMargins);
    BOOST_CHECK(def.outputSizeOptions.isDefault());
    BOOST_CHECK(def.toXml(doc, QStringLiteral("page-layout-params")).namedItem(QStringLiteral("output-size")).isNull());

    const DefaultParams::PageLayoutParams fromEmpty(doc.createElement(QStringLiteral("page-layout-params")));
    BOOST_CHECK_EQUAL(fromEmpty.hardMargins.left(), 0.0);
    BOOST_CHECK_EQUAL(fromEmpty.hardMargins.top(), 0.0);
    BOOST_CHECK_EQUAL(fromEmpty.hardMargins.right(), 0.0);
    BOOST_CHECK_EQUAL(fromEmpty.hardMargins.bottom(), 0.0);

    page_layout::Alignment align(page_layout::Alignment::BOTTOM, page_layout::Alignment::LEFT);
    align.setScaleToFit(true);
    DefaultParams::PageLayoutParams pl(Margins(11.5, 7.25, 14.75, 9.5), align, true);
    page_layout::OutputSizeOptions oso;
    oso.setOwnTargetSize(true);
    oso.setTargetSizeMM(QSizeF(142.5, 218.25));
    oso.setMaxEnlargePercent(175);
    oso.setMinReducePercent(65);
    pl.outputSizeOptions = oso;

    const QDomElement el = pl.toXml(doc, QStringLiteral("page-layout-params"));
    BOOST_CHECK(!el.namedItem(QStringLiteral("output-size")).isNull());
    const DefaultParams::PageLayoutParams restored(el);
    BOOST_CHECK_CLOSE(restored.hardMargins.left(), 11.5, 1e-9);
    BOOST_CHECK_CLOSE(restored.hardMargins.top(), 7.25, 1e-9);
    BOOST_CHECK_CLOSE(restored.hardMargins.right(), 14.75, 1e-9);
    BOOST_CHECK_CLOSE(restored.hardMargins.bottom(), 9.5, 1e-9);
    BOOST_CHECK(restored.alignment == align);
    BOOST_CHECK(restored.autoMargins);
    BOOST_CHECK(restored.outputSizeOptions == oso);
  }
}

BOOST_AUTO_TEST_CASE(test_default_params_profile_structure_constructors_and_variants) {
  OrthogonalRotation rot90;
  rot90.nextClockwiseDirection();
  const DefaultParams::FixOrientationParams fo(rot90);

  DefaultParams::DeskewParams dk(-3.5, MODE_MANUAL, true);
  dk.detection = deskew::DETECT_TOP_EDGE;

  DefaultParams::PageSplitParams ps(page_split::TWO_PAGES);
  ps.pageOrder = Qt::RightToLeft;
  ps.detectionMethod = page_split::EDGES_DETECTION;

  DefaultParams::SelectContentParams sc(QSizeF(185.0, 260.0), false, MODE_AUTO, true);
  sc.detectionOptions = select_content::DetectionOptions(72, 14, true);
  sc.setPageDetectionBox(QSizeF(132.5, 196.25));
  sc.setPageDetectionTolerance(0.28);

  page_layout::Alignment align(page_layout::Alignment::TOP, page_layout::Alignment::RIGHT);
  align.setScaleToFit(true);
  DefaultParams::PageLayoutParams pl(Margins(11.0, 6.0, 13.0, 8.0), align, true);
  page_layout::OutputSizeOptions oso;
  oso.setOwnTargetSize(true);
  oso.setTargetSizeMM(QSizeF(140.0, 210.0));
  pl.outputSizeOptions = oso;

  DefaultParams::OutputParams out;
  out.dpi = Dpi(350, 350);
  out.despeckleLevel = 1.8;

  // Value constructor order: FixOrientation, Deskew, PageSplit, SelectContent, PageLayout, Output.
  ProjectProfile custom;
  custom.defaults = DefaultParams(fo, dk, ps, sc, pl, out);
  BOOST_CHECK(custom.defaults.units == MILLIMETRES);
  custom.defaults.units = CENTIMETRES;
  custom.processingOptions.blackOnWhiteDetection = false;
  custom.processingOptions.formats.txt = true;

  QDomDocument doc;
  const QDomElement root = custom.toXml(doc, QStringLiteral("default-params"));
  BOOST_CHECK_EQUAL(root.attribute(QStringLiteral("units")).toStdString(), "cm");

  // Exact XML child element order must stay preserved.
  std::vector<QString> tagOrder;
  for (QDomElement child = root.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
    tagOrder.push_back(child.tagName());
  }
  const std::vector<QString> expectedOrder{
      QStringLiteral("fix-orientation-params"), QStringLiteral("deskew-params"),
      QStringLiteral("page-split-params"),      QStringLiteral("select-content-params"),
      QStringLiteral("page-layout-params"),     QStringLiteral("output-params"),
      QStringLiteral("processing-options")};
  BOOST_CHECK(tagOrder == expectedOrder);

  const ProjectProfile restoredProfile(root);
  const DefaultParams& restored = restoredProfile.defaults;
  BOOST_CHECK_EQUAL(restored.fixOrientation.imageRotation.toDegrees(), 90);
  BOOST_CHECK_CLOSE(restored.deskew.deskewAngleDeg, -3.5, 1e-9);
  BOOST_CHECK(restored.deskew.mode == MODE_MANUAL);
  BOOST_CHECK(restored.deskew.autoOblique);
  BOOST_CHECK(restored.deskew.detection == deskew::DETECT_TOP_EDGE);
  BOOST_CHECK(restored.pageSplit.layoutType == page_split::TWO_PAGES);
  BOOST_CHECK(restored.pageSplit.pageOrder == Qt::RightToLeft);
  BOOST_CHECK(restored.pageSplit.detectionMethod == page_split::EDGES_DETECTION);
  BOOST_CHECK(restored.selectContent == sc);
  BOOST_CHECK_CLOSE(restored.pageLayout.hardMargins.left(), 11.0, 1e-9);
  BOOST_CHECK_CLOSE(restored.pageLayout.hardMargins.bottom(), 8.0, 1e-9);
  BOOST_CHECK(restored.pageLayout.outputSizeOptions == oso);
  BOOST_CHECK(restored.outputOptions.dpi == Dpi(350, 350));
  BOOST_CHECK(restored.units == CENTIMETRES);
  BOOST_CHECK(!restoredProfile.processingOptions.blackOnWhiteDetection);
  BOOST_CHECK(restoredProfile.processingOptions.formats.txt);

  // Built-in Minimal profile + legacy profile round-trip via DefaultParamsProfileManager.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  DefaultParamsProfileManager mgr(dir.path());
  const std::unique_ptr<ProjectProfile> minimal = mgr.createMinimalProfile();
  BOOST_REQUIRE(minimal != nullptr);
  BOOST_CHECK(minimal->defaults.deskew.mode == MODE_MANUAL);
  BOOST_CHECK(minimal->defaults.pageSplit.layoutType == page_split::SINGLE_PAGE_UNCUT);
  BOOST_CHECK(!minimal->defaults.selectContent.contentDetectEnabled);
  BOOST_CHECK(minimal->defaults.pageLayout.alignment.isNull());
  BOOST_CHECK(minimal->defaults.outputOptions.colorParams.colorMode() == output::COLOR_GRAYSCALE);
  BOOST_CHECK(mgr.writeProfile(*minimal, QStringLiteral("MinimalCopy")));
  const std::unique_ptr<ProjectProfile> minimalRead = mgr.readProfile(QStringLiteral("MinimalCopy"));
  BOOST_REQUIRE(minimalRead != nullptr);
  BOOST_CHECK(minimalRead->defaults.deskew.mode == MODE_MANUAL);
  BOOST_CHECK(minimalRead->defaults.pageSplit.layoutType == page_split::SINGLE_PAGE_UNCUT);
  BOOST_CHECK(minimalRead->defaults.pageLayout.alignment.isNull());
}

BOOST_AUTO_TEST_CASE(test_profile_manager_builtin_listing_and_resolution) {
  BOOST_CHECK(DefaultParamsProfileManager::isBuiltinProfileName(QStringLiteral("Default")));
  BOOST_CHECK(DefaultParamsProfileManager::isBuiltinProfileName(QStringLiteral("Minimal")));
  BOOST_CHECK(DefaultParamsProfileManager::isBuiltinProfileName(QStringLiteral("Source")));
  BOOST_CHECK(!DefaultParamsProfileManager::isBuiltinProfileName(QStringLiteral("default")));
  BOOST_CHECK(!DefaultParamsProfileManager::isBuiltinProfileName(QStringLiteral("Custom")));

  BOOST_CHECK(DefaultParamsProfileManager::canonicalBuiltinProfileName(QStringLiteral("Default"))
              == QLatin1String("Default"));
  BOOST_CHECK(DefaultParamsProfileManager::canonicalBuiltinProfileName(QStringLiteral("Minimal"))
              == QLatin1String("Minimal"));
  BOOST_CHECK(DefaultParamsProfileManager::canonicalBuiltinProfileName(QStringLiteral("Source"))
              == QLatin1String("Minimal"));
  BOOST_CHECK(DefaultParamsProfileManager::canonicalBuiltinProfileName(QStringLiteral("Custom")).isEmpty());

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  DefaultParamsProfileManager mgr(dir.path());
  BOOST_CHECK(mgr.createBuiltinProfile(QStringLiteral("Unknown")) == nullptr);

  ProjectProfile zeta;
  zeta.defaults.deskew.deskewAngleDeg = 4.25;
  BOOST_REQUIRE(mgr.writeProfile(zeta, QStringLiteral("Zeta")));

  ProjectProfile alpha;
  alpha.defaults.deskew.deskewAngleDeg = -1.5;
  BOOST_REQUIRE(mgr.writeProfile(alpha, QStringLiteral("Alpha")));

  // Shadowed by built-in names and corrupted files must be skipped by listAvailableProfiles().
  BOOST_REQUIRE(mgr.writeProfile(zeta, QStringLiteral("Default")));
  BOOST_REQUIRE(mgr.writeProfile(zeta, QStringLiteral("Source")));
  {
    QFile broken(dir.filePath(QStringLiteral("Broken.stp")));
    BOOST_REQUIRE(broken.open(QIODevice::WriteOnly));
    broken.write("<not-a-profile/>");
  }

  const std::vector<DefaultParamsProfileManager::ProfileEntry> available = mgr.listAvailableProfiles();
  BOOST_REQUIRE_EQUAL(available.size(), 4u);
  BOOST_CHECK(available[0].name == QLatin1String("Default") && available[0].builtin);
  BOOST_CHECK(available[1].name == QLatin1String("Minimal") && available[1].builtin);
  BOOST_CHECK(available[2].name == QLatin1String("Alpha") && !available[2].builtin);
  BOOST_CHECK(available[3].name == QLatin1String("Zeta") && !available[3].builtin);

  const DefaultParamsProfileManager::ResolvedProfile sourceResolved = mgr.resolveProfile(QStringLiteral("Source"));
  BOOST_REQUIRE(sourceResolved.params != nullptr);
  BOOST_CHECK(!sourceResolved.isFile);
  BOOST_CHECK(sourceResolved.canonicalName == QLatin1String("Minimal"));
  BOOST_CHECK(sourceResolved.params->defaults.deskew.mode == MODE_MANUAL);

  const DefaultParamsProfileManager::ResolvedProfile namedResolved = mgr.resolveProfile(QStringLiteral("Zeta"));
  BOOST_REQUIRE(namedResolved.params != nullptr);
  BOOST_CHECK(!namedResolved.isFile);
  BOOST_CHECK(namedResolved.canonicalName == QLatin1String("Zeta"));
  BOOST_CHECK_CLOSE(namedResolved.params->defaults.deskew.deskewAngleDeg, 4.25, 1e-9);

  const DefaultParamsProfileManager::ResolvedProfile missingNamed = mgr.resolveProfile(QStringLiteral("NoSuchProfile"));
  BOOST_CHECK(missingNamed.params == nullptr);
  BOOST_CHECK(!missingNamed.isFile);

  const QString stpPath = dir.filePath(QStringLiteral("Alpha.stp"));
  const DefaultParamsProfileManager::ResolvedProfile fileResolved = mgr.resolveProfile(stpPath);
  BOOST_REQUIRE(fileResolved.params != nullptr);
  BOOST_CHECK(fileResolved.isFile);
  BOOST_CHECK(fileResolved.canonicalName == stpPath);
  BOOST_CHECK_CLOSE(fileResolved.params->defaults.deskew.deskewAngleDeg, -1.5, 1e-9);

  const DefaultParamsProfileManager::ResolvedProfile missingFile
      = mgr.resolveProfile(dir.filePath(QStringLiteral("Missing.stp")));
  BOOST_CHECK(missingFile.params == nullptr);
  BOOST_CHECK(missingFile.isFile);
}

BOOST_AUTO_TEST_SUITE_END()
