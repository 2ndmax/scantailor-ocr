// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CommandLineTestHelpers.h"

using namespace cli_test;

BOOST_FIXTURE_TEST_SUITE(CommandLineApplyTestSuite, ScopedDefaultProfile)

BOOST_AUTO_TEST_CASE(test_apply_json_defaults_edits_cascade_and_validation) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p2.png"), 300).imageInfo().empty());

  // 1. Folder mode with project + defaults + imageEdits + edits (applied before processing, D-05/D-12/D-17)
  {
    const QByteArray applyJson = R"json({
      "schemaVersion": 1,
      "project": {
        "layoutDirection": "RTL",
        "ocr": { "languages": ["deu"] }
      },
      "defaults": {
        "fixOrientation": { "rotation": 270 },
        "pageSplit": { "layoutType": "single-uncut" },
        "output": { "dpi": 400, "colorMode": "black-and-white" }
      },
      "imageEdits": [
        {
          "images": [{ "file": "p2.png" }],
          "fixOrientation": { "rotation": 90 }
        }
      ],
      "edits": [
        {
          "pages": [{ "file": "p1.png" }],
          "deskew": { "angleDeg": 1.5 },
          "margins": { "top": 12.0, "bottom": 12.0, "left": 10.0, "right": 10.0 },
          "output": { "colorMode": "color-grayscale", "despeckle": "cautious" }
        }
      ]
    })json";

    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.applyJson = applyJson;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);

    const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    BOOST_CHECK_EQUAL(info["project"].toObject().value("layoutDirection").toString().toStdString(), "RTL");
    BOOST_REQUIRE_EQUAL(info["project"].toObject().value("ocr").toObject().value("languages").toArray().size(), 1);
    BOOST_CHECK_EQUAL(
        info["project"].toObject().value("ocr").toObject().value("languages").toArray()[0].toString().toStdString(),
        "deu");

    const QJsonArray images = info["images"].toArray();
    BOOST_REQUIRE_EQUAL(images.size(), 2);
    BOOST_CHECK_EQUAL(images[0].toObject().value("fixOrientation").toObject().value("rotation").toInt(), 270);
    BOOST_CHECK_EQUAL(images[1].toObject().value("fixOrientation").toObject().value("rotation").toInt(), 90);

    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 2);
    const QJsonObject p1 = pages[0].toObject();
    const QJsonObject p2 = pages[1].toObject();
    BOOST_CHECK_CLOSE(p1["deskew"].toObject().value("angleDeg").toDouble(), 1.5, 1e-4);
    BOOST_CHECK_EQUAL(p1["deskew"].toObject().value("mode").toString().toStdString(), "manual");
    BOOST_CHECK_EQUAL(p1["output"].toObject().value("dpi").toInt(), 400);
    BOOST_CHECK_EQUAL(p1["output"].toObject().value("colorMode").toString().toStdString(), "color-grayscale");
    BOOST_CHECK_EQUAL(p2["output"].toObject().value("colorMode").toString().toStdString(), "black-and-white");
  }

  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");

  // 2. Existing project: cascade ("all" then specific) + shadowed defaults warning (D-13/D-18) + relative contentBox
  {
    const QString reportFile = dir.filePath("apply_report.json");
    const QByteArray applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "fixOrientation": { "rotation": 90 }
      },
      "edits": [
        { "pages": "all", "output": { "colorMode": "black-and-white" } },
        {
          "pages": [{ "file": "p1.png" }],
          "selectContent": { "contentBox": { "x": 0.1, "y": 0.1, "w": 0.8, "h": 0.8 } },
          "output": { "colorMode": "mixed" }
        }
      ]
    })json";

    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = applyJson;
    opts.reportFile = reportFile;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::SUCCESS);
    BOOST_CHECK(err.contains(QStringLiteral("defaults")));

    const QJsonObject report = readReport(reportFile);
    BOOST_CHECK_EQUAL(report["run"].toObject().value("defaultsShadowedPages").toArray().size(), 2);

    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonArray pages = QJsonDocument::fromJson(infoOut.toUtf8()).object().value("pages").toArray();
    BOOST_CHECK_EQUAL(pages[0].toObject().value("output").toObject().value("colorMode").toString().toStdString(),
                      "mixed");
    BOOST_CHECK_EQUAL(pages[1].toObject().value("output").toObject().value("colorMode").toString().toStdString(),
                      "black-and-white");
    BOOST_CHECK_EQUAL(pages[0].toObject().value("selectContent").toObject().value("mode").toString().toStdString(),
                      "manual");
  }

  // 3. Rejects image-level keys in edits[], side suffixes in imageEdits[], splitLine+splitLines, and bad selectors
  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","deskew":{"mode":"auto","angleDeg":2.0}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","fixOrientation":{"rotation":90}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","pageSplit":{"layoutType":"single-uncut"}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"p1.png:L","fixOrientation":{"rotation":90}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"1:R","fixOrientation":{"rotation":90}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","pageSplit":{"layoutType":"two-pages","splitLine":0.5,"splitLines":[0.5]}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","pageSplit":{"layoutType":"two-pages","splitLines":[0.2,0.8]}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","deskew":{"obliqueMode":"auto","obliqueDeg":1.0}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"unknownKey":{}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"99","deskew":{"angleDeg":1.0}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"99","fixOrientation":{"rotation":90}}]})json"),
      }) {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = badJson;
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    const std::atomic<bool> cancel(false);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, cancel), CommandLineRun::USAGE_ERROR);
  }
}

BOOST_AUTO_TEST_CASE(apply_file_targets_preserve_paths_sides_and_repeated_matches) {
  const ImageId first(QDir::current().absoluteFilePath("a/book.tif"), 1);
  const ImageId second(first.filePath(), 2);
  const ImageId other(QDir::current().absoluteFilePath("b/book.tif"), 2);
  PageSequence pages;
  for (const ImageId& id : {first, second, other}) {
    for (auto side : {PageId::LEFT_PAGE, PageId::RIGHT_PAGE}) {
      pages.append(PageInfo(PageId(id, side), ImageMetadata(), 2, false, false));
    }
  }

  std::set<ImageId> images;
  BOOST_CHECK(page_spec::matchImages(pages, "book.tif", 2, &images));
  BOOST_CHECK_EQUAL(images.size(), 2u);
  BOOST_CHECK(images.count(second) && images.count(other));
  BOOST_CHECK(page_spec::matchImages(pages, "a/../a/book.tif", 2, &images));
  BOOST_CHECK(!page_spec::matchImages(pages, "book.tif", 3, &images));
  BOOST_CHECK(!page_spec::matchImages(pages, QString("book.tif") + QChar(0), 2, &images));

  std::set<PageId> selected;
  BOOST_CHECK(page_spec::matchPages(pages, first.filePath(), PageId::RIGHT_PAGE, &selected));
  BOOST_CHECK_EQUAL(selected.size(), 2u);
  BOOST_CHECK(selected.count(PageId(first, PageId::RIGHT_PAGE)));
  BOOST_CHECK(selected.count(PageId(second, PageId::RIGHT_PAGE)));
#ifdef Q_OS_WIN
  BOOST_CHECK(page_spec::matchPages(pages, "A/BOOK.TIF", PageId::RIGHT_PAGE, &selected));
#endif
}

BOOST_AUTO_TEST_CASE(apply_json_aliases_and_group_validation_order) {
  const QByteArray valid = R"json({
    "schemaVersion":1,
    "project":{"pdf":{"colorCompression":" JPEG2000 ","bitonalCompression":"jbig2"},
               "tiffCompression":{"bw":"ccitt-g4","color":"jpeg","palette":"lzma"}},
    "defaults":{"margins":{"alignment":{"vertical":" center ","horizontal":"CENTER"}},
                "output":{"colorMode":"color","pictureShape":{},"splitting":{"mode":"bw"}}}
  })json";
  ProjectEditApplier::Document doc;
  QString error;
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(valid, &doc, &error), error.toStdString());
  BOOST_REQUIRE(doc.defaults && doc.defaults->margins && doc.defaults->margins->alignment);
  const auto& alignment = *doc.defaults->margins->alignment;
  BOOST_CHECK(alignment.vertical == page_layout::Alignment::VCENTER);
  BOOST_CHECK(alignment.horizontal == page_layout::Alignment::HCENTER);
  BOOST_REQUIRE(doc.defaults->output);
  output::OutputOptions defaultOut;
  doc.defaults->output->applyTo(defaultOut);
  BOOST_CHECK(defaultOut.colorParams.colorMode() == output::COLOR_GRAYSCALE);
  BOOST_CHECK(defaultOut.splittingOptions.getSplittingMode() == output::BLACK_AND_WHITE_FOREGROUND);
  BOOST_CHECK(defaultOut.colorParams.photoAdjustments() == output::PhotoAdjustments());

  auto reject = [&](const char* from, const char* to, const char* message) {
    QByteArray bad = valid;
    bad.replace(from, to);
    BOOST_REQUIRE(!ProjectEditApplier::parse(bad, &doc, &error));
    BOOST_CHECK_EQUAL(error.toStdString(), message);
  };
  reject(" JPEG2000 ", "jbig2", "Unknown value \"jbig2\" in project.pdf.colorCompression.");
  reject("jbig2", "jpeg", "Unknown value \"jpeg\" in project.pdf.bitonalCompression.");
  reject("lzma", "jpeg", "Unknown value \"jpeg\" in project.tiffCompression.palette.");
  reject("ccitt-g4", "jpeg", "Unknown value \"jpeg\" in project.tiffCompression.bw.");
  reject(" center ", "left", "Invalid vertical alignment \"left\" in defaults.");
  reject("{}", "null", "defaults.output.pictureShape must be an object.");
  reject("{}", R"({"sensitivity":-1,"typo":true})", "Unknown field \"typo\" in defaults.output.pictureShape.");
}

BOOST_AUTO_TEST_CASE(apply_partial_groups_keep_each_profiles_unspecified_values) {
  const QByteArray json = R"json({
    "schemaVersion": 1,
    "project": {
      "pdf": {"colorQuality": 10, "textLayer": false},
      "tiffCompression": {"jpegQuality": 100}
    },
    "defaults": {"output": {
      "knn": {"coef": 0.0},
      "colorSegmenter": {"enabled": false, "redThresholdAdjustment": -99}
    }}
  })json";
  ProjectEditApplier::Document doc;
  QString error;
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(json, &doc, &error), error.toStdString());

  for (const int radius : {1, 20}) {
    ProjectProfile profile;
    auto& options = profile.processingOptions;
    options.pdf.paletteQuality = 50 + radius;
    options.pdf.textLayer = true;
    options.tiffCompression.color = radius == 1 ? COMPRESSION_LZW : COMPRESSION_JPEG;
    const int compression = options.tiffCompression.color;
    auto& color = profile.defaults.outputOptions.colorParams;
    auto common = color.colorCommonOptions();
    common.setKnnRadius(radius);
    common.setKnnCoef(0.5);
    color.setColorCommonOptions(common);
    auto bw = color.blackWhiteOptions();
    bw.segmenter().enabled = true;
    bw.segmenter().noiseReduction = radius;
    color.setBlackWhiteOptions(bw);

    ProjectEditApplier::applyToStartValues(doc, profile);
    BOOST_CHECK_EQUAL(options.pdf.colorQuality, 10);
    BOOST_CHECK(!options.pdf.textLayer);
    BOOST_CHECK_EQUAL(options.pdf.paletteQuality, 50 + radius);
    BOOST_CHECK_EQUAL(options.tiffCompression.jpegQuality, 100);
    BOOST_CHECK_EQUAL(options.tiffCompression.color, compression);
    BOOST_CHECK_EQUAL(color.colorCommonOptions().knnCoef(), 0.0);
    BOOST_CHECK_EQUAL(color.colorCommonOptions().knnRadius(), radius);
    const auto& segmenter = color.blackWhiteOptions().segmenter();
    BOOST_CHECK(!segmenter.enabled);
    BOOST_CHECK_EQUAL(segmenter.redThresholdAdjustment, -99);
    BOOST_CHECK_EQUAL(segmenter.noiseReduction, radius);
  }
}

BOOST_AUTO_TEST_CASE(apply_export_formats_replace_only_when_specified) {
  ProjectProfile values;
  auto apply = [&](const QByteArray& project) {
    ProjectEditApplier::Document doc;
    QString error;
    const QByteArray json = R"({"schemaVersion":1,"project":)" + project + "}";
    BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(json, &doc, &error), error.toStdString());
    ProjectEditApplier::applyToStartValues(doc, values);
    return values.processingOptions.formats;
  };
  const auto text = apply(R"({"exportFormats":[" TXT ","txt","hocr"]})");
  BOOST_CHECK(!text.pdf && text.txt && text.hocr && !text.alto);
  BOOST_CHECK(apply("{}") == text);
  BOOST_CHECK(!apply(R"({"exportFormats":[]})").any());
}

BOOST_AUTO_TEST_CASE(apply_selector_types_rounding_and_errors) {
  ProjectEditApplier::Document doc;
  QString error;
  const QByteArray valid = R"json({
    "schemaVersion":1,
    "imageEdits":[{"images":[{"file":" scan.tif ","page":2.0000001}],"dpi":{"horizontal":72,"vertical":600}}],
    "edits":[{"pages":[{"file":"scan.tif","side":" R "}],"output":{"dpi":300.0000001,"thresholdAdjustment":-50}}]
  })json";
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(valid, &doc, &error), error.toStdString());
  const auto& image = doc.imageEdits.at(0);
  BOOST_CHECK(image.images.fileTargets.at(0).file == QStringLiteral("scan.tif"));
  BOOST_CHECK(image.images.fileTargets.at(0).page == 2);
  BOOST_CHECK(image.patches.dpi == Dpi(72, 600));
  const auto& page = doc.edits.at(0);
  BOOST_CHECK(page.pages.fileTargets.at(0).side == PageId::RIGHT_PAGE);
  BOOST_REQUIRE(page.patches.output);
  output::OutputOptions pageOut;
  page.patches.output->applyTo(pageOut);
  BOOST_CHECK(pageOut.dpi == Dpi(300, 300));
  BOOST_CHECK(pageOut.colorParams.blackWhiteOptions().values().thresholdAdjustment == -50);

  auto reject = [&](const char* from, const char* to, const char* message) {
    QByteArray bad = valid;
    bad.replace(from, to);
    BOOST_REQUIRE(!ProjectEditApplier::parse(bad, &doc, &error));
    BOOST_CHECK_EQUAL(error.toStdString(), message);
    BOOST_CHECK_EQUAL(doc.edits.size(), 1u);
    BOOST_CHECK_EQUAL(doc.imageEdits.size(), 1u);
  };
  reject("2.0000001", "2.1", "imageEdits[0].images[0].page must be an integer >= 1.");
  reject("2.0000001", "2147483648", "imageEdits[0].images[0].page must be an integer >= 1.");
  reject("72", "71.9999999", "imageEdits[0].dpi.horizontal must be an integer >= 72.");
  reject("300.0000001", "300.01", "edits[0].output.dpi must be an integer >= 72.");
  reject("-50", "-50.0000001", "edits[0].output.thresholdAdjustment must be an integer in [-50, 50].");
  reject("-50", "null", "edits[0].output.thresholdAdjustment must be an integer.");
  reject("\"side\"", "\"page\"", "Unknown field \"page\" in edits[0].pages[0].");
  reject("\"page\"", "\"side\"", "Unknown field \"side\" in imageEdits[0].images[0].");
}

BOOST_AUTO_TEST_CASE(apply_project_info_roundtrip_parity) {
  // Test A: project + defaults roundtrip
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString inputDir = dir.filePath("book_a");
    BOOST_REQUIRE(QDir().mkpath(inputDir));
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

    const QByteArray applyJson = R"json({
      "schemaVersion": 1,
      "project": {
        "layoutDirection": "RTL",
        "ocr": { "languages": ["deu", "eng"], "pageLayout": "single-column" },
        "exportFormats": ["pdf", "txt", "hocr", "alto"],
        "pdf": {
          "colorCompression": "jpeg2000",
          "colorQuality": 72,
          "backgroundScale": 3,
          "paletteCompression": "jpeg",
          "paletteQuality": 64,
          "bitonalCompression": "ccitt-g4",
          "pdfA": false,
          "textLayer": false
        },
        "tiffCompression": {
          "bw": "deflate",
          "color": "jpeg",
          "jpegQuality": 77,
          "palette": "lzma"
        },
        "blackOnWhiteDetection": false,
        "blackOnWhiteAtOutput": false,
        "outputSizeOptions": {
          "ownTargetSize": true,
          "targetSizeMM": { "width": 148.5, "height": 210.0 },
          "maxEnlargePercent": 220,
          "minReducePercent": 40
        },
        "pageDetection": {
          "boxMM": { "width": 140.0, "height": 205.5 },
          "tolerance": 0.25
        }
      },
      "defaults": {
        "fixOrientation": { "rotation": 90 },
        "pageSplit": { "layoutType": "single-uncut", "detectionMethod": "edges" },
        "deskew": { "mode": "manual", "angleDeg": 1.25, "obliqueMode": "manual", "detection": "top-edge" },
        "selectContent": {
          "mode": "manual",
          "pageDetectionMode": "auto",
          "pageRectSize": { "width": 180.0, "height": 260.5 },
          "fineTuneCorners": true,
          "detectionOptions": { "fillFactor": 75, "borderTolerance": 20, "ignorePageBox": true }
        },
        "margins": {
          "top": 11.5,
          "bottom": 12.5,
          "left": 8.0,
          "right": 9.0,
          "autoMargins": true,
          "alignment": { "vertical": "top", "horizontal": "left", "null": false, "scaleToFit": true }
        },
        "output": {
          "dpi": 400,
          "dpiY": 450,
          "colorMode": "mixed",
          "binarizationMethod": "sauvola",
          "thresholdAdjustment": -7,
          "despeckleLevel": 1.0,
          "dewarpingMode": "marginal",
          "fillOffcut": false,
          "fillOutsidePageBox": true,
          "fillMargins": false,
          "fillingColor": "black",
          "normalizeIlluminationBW": true,
          "normalizeIlluminationColor": true,
          "grayscaleOutput": true,
          "dewarpingPostDeskew": false,
          "dewarpingEvenOutLetterWidths": true,
          "depthPerception": 1.5,
          "pictureShape": { "shape": "rectangular", "sensitivity": 72, "higherSearchSensitivity": true },
          "splitting": { "splitOutput": true, "mode": "color", "originalBackground": true },
          "photoAdjustments": {
            "temperature": 15,
            "tint": -20,
            "exposure": 0.75,
            "contrast": 25,
            "highlights": -30,
            "shadows": 40,
            "whites": -10,
            "blacks": 12,
            "keepWhite": true
          },
          "wiener": { "coef": 0.45, "windowSize": 9 },
          "subtractBackground": { "coef": 0.6, "radius": 80, "white": true },
          "chromaDenoise": { "enabled": true, "radius": 6, "grayLimit": 32 },
          "knn": { "coef": 0.35, "radius": 11 },
          "sharpen": { "coef": 1.25, "radius": 4 },
          "posterization": { "enabled": true, "level": 12, "normalizationEnabled": true, "forceBlackAndWhite": false },
          "savitzkyGolaySmoothing": false,
          "morphologicalSmoothing": false,
          "methodCoef": 0.55,
          "methodWindowSize": 120,
          "lowerBound": 15,
          "upperBound": 240,
          "coloredDimming": 0.75,
          "colorSegmenter": {
            "enabled": true,
            "noiseReduction": 15,
            "redThresholdAdjustment": -12,
            "greenThresholdAdjustment": 18,
            "blueThresholdAdjustment": -24,
            "posterize": true,
            "kmeans": true,
            "kmeansColors": 9,
            "kmeansBlackFixed": false
          }
        }
      }
    })json";

    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = applyJson;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::SUCCESS);

    const QString projectFile = inputDir + QStringLiteral("/book_a.ScanTailor");
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

    const QJsonObject proj = info["project"].toObject();
    BOOST_CHECK_EQUAL(proj["layoutDirection"].toString().toStdString(), "RTL");
    const QJsonObject ocr = proj["ocr"].toObject();
    BOOST_REQUIRE_EQUAL(ocr["languages"].toArray().size(), 2);
    BOOST_CHECK_EQUAL(ocr["languages"].toArray()[0].toString().toStdString(), "deu");
    BOOST_CHECK_EQUAL(ocr["languages"].toArray()[1].toString().toStdString(), "eng");
    BOOST_CHECK_EQUAL(ocr["pageLayout"].toString().toStdString(), "single-column");
    BOOST_CHECK_EQUAL(proj["exportFormats"].toArray().size(), 4);

    const QJsonObject pdf = proj["pdf"].toObject();
    BOOST_CHECK_EQUAL(pdf["colorCompression"].toString().toStdString(), "jpeg2000");
    BOOST_CHECK_EQUAL(pdf["colorQuality"].toInt(), 72);
    BOOST_CHECK_EQUAL(pdf["backgroundScale"].toInt(), 3);
    BOOST_CHECK_EQUAL(pdf["paletteCompression"].toString().toStdString(), "jpeg");
    BOOST_CHECK_EQUAL(pdf["paletteQuality"].toInt(), 64);
    BOOST_CHECK_EQUAL(pdf["bitonalCompression"].toString().toStdString(), "ccitt-g4");
    BOOST_CHECK_EQUAL(pdf["pdfA"].toBool(), false);
    BOOST_CHECK_EQUAL(pdf["textLayer"].toBool(), false);

    const QJsonObject tc = proj["tiffCompression"].toObject();
    BOOST_CHECK_EQUAL(tc["bw"].toString().toStdString(), "deflate");
    BOOST_CHECK_EQUAL(tc["color"].toString().toStdString(), "jpeg");
    BOOST_CHECK_EQUAL(tc["jpegQuality"].toInt(), 77);
    BOOST_CHECK_EQUAL(tc["palette"].toString().toStdString(), "lzma");

    BOOST_CHECK_EQUAL(proj["blackOnWhiteDetection"].toBool(), false);
    BOOST_CHECK_EQUAL(proj["blackOnWhiteAtOutput"].toBool(), false);

    const QJsonObject oso = proj["outputSizeOptions"].toObject();
    BOOST_CHECK_EQUAL(oso["ownTargetSize"].toBool(), true);
    BOOST_CHECK_CLOSE(oso["targetSizeMM"].toObject().value("width").toDouble(), 148.5, 1e-4);
    BOOST_CHECK_CLOSE(oso["targetSizeMM"].toObject().value("height").toDouble(), 210.0, 1e-4);
    BOOST_CHECK_EQUAL(oso["maxEnlargePercent"].toInt(), 220);
    BOOST_CHECK_EQUAL(oso["minReducePercent"].toInt(), 40);

    const QJsonObject pd = proj["pageDetection"].toObject();
    BOOST_CHECK_CLOSE(pd["boxMM"].toObject().value("width").toDouble(), 140.0, 1e-4);
    BOOST_CHECK_CLOSE(pd["boxMM"].toObject().value("height").toDouble(), 205.5, 1e-4);
    BOOST_CHECK_CLOSE(pd["tolerance"].toDouble(), 0.25, 1e-4);

    const QJsonObject def = info["defaults"].toObject();
    BOOST_CHECK_EQUAL(def["fixOrientation"].toObject().value("rotation").toInt(), 90);
    BOOST_CHECK_EQUAL(def["pageSplit"].toObject().value("layoutType").toString().toStdString(), "single-uncut");
    BOOST_CHECK_EQUAL(def["pageSplit"].toObject().value("detectionMethod").toString().toStdString(), "edges");
    BOOST_CHECK_EQUAL(def["deskew"].toObject().value("mode").toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(def["deskew"].toObject().value("angleDeg").toDouble(), 1.25, 1e-4);
    BOOST_CHECK_EQUAL(def["deskew"].toObject().value("obliqueMode").toString().toStdString(), "manual");
    BOOST_CHECK_EQUAL(def["deskew"].toObject().value("detection").toString().toStdString(), "top-edge");
    const QJsonObject defSc = def["selectContent"].toObject();
    BOOST_CHECK_EQUAL(defSc["mode"].toString().toStdString(), "manual");
    BOOST_CHECK_EQUAL(defSc["pageDetectionMode"].toString().toStdString(), "auto");
    BOOST_CHECK_CLOSE(defSc["pageRectSize"].toObject().value("width").toDouble(), 180.0, 1e-4);
    BOOST_CHECK_CLOSE(defSc["pageRectSize"].toObject().value("height").toDouble(), 260.5, 1e-4);
    BOOST_CHECK_EQUAL(defSc["fineTuneCorners"].toBool(), true);
    BOOST_CHECK_EQUAL(defSc["detectionOptions"].toObject().value("fillFactor").toInt(), 75);
    BOOST_CHECK_EQUAL(defSc["detectionOptions"].toObject().value("borderTolerance").toInt(), 20);
    BOOST_CHECK_EQUAL(defSc["detectionOptions"].toObject().value("ignorePageBox").toBool(), true);
    const QJsonObject mg = def["margins"].toObject();
    BOOST_CHECK_CLOSE(mg["top"].toDouble(), 11.5, 1e-4);
    BOOST_CHECK_CLOSE(mg["bottom"].toDouble(), 12.5, 1e-4);
    BOOST_CHECK_CLOSE(mg["left"].toDouble(), 8.0, 1e-4);
    BOOST_CHECK_CLOSE(mg["right"].toDouble(), 9.0, 1e-4);
    BOOST_CHECK_EQUAL(mg["autoMargins"].toBool(), true);
    BOOST_CHECK_EQUAL(mg["alignment"].toObject().value("vertical").toString().toStdString(), "top");
    BOOST_CHECK_EQUAL(mg["alignment"].toObject().value("horizontal").toString().toStdString(), "left");
    BOOST_CHECK_EQUAL(mg["alignment"].toObject().value("null").toBool(), false);
    BOOST_CHECK_EQUAL(mg["alignment"].toObject().value("scaleToFit").toBool(), true);
    const QJsonObject op = def["output"].toObject();
    BOOST_CHECK_EQUAL(op["dpi"].toInt(), 400);
    BOOST_CHECK_EQUAL(op["dpiY"].toInt(), 450);
    BOOST_CHECK_EQUAL(op["colorMode"].toString().toStdString(), "mixed");
    BOOST_CHECK_EQUAL(op["binarizationMethod"].toString().toStdString(), "sauvola");
    BOOST_CHECK_EQUAL(op["thresholdAdjustment"].toInt(), -7);
    BOOST_CHECK_CLOSE(op["despeckleLevel"].toDouble(), 1.0, 1e-4);
    BOOST_CHECK_EQUAL(op["dewarpingMode"].toString().toStdString(), "marginal");
    BOOST_CHECK_EQUAL(op["fillOffcut"].toBool(), false);
    BOOST_CHECK_EQUAL(op["fillOutsidePageBox"].toBool(), true);
    BOOST_CHECK_EQUAL(op["fillMargins"].toBool(), false);
    BOOST_CHECK_EQUAL(op["fillingColor"].toString().toStdString(), "black");
    BOOST_CHECK_EQUAL(op["normalizeIlluminationBW"].toBool(), true);
    BOOST_CHECK_EQUAL(op["normalizeIlluminationColor"].toBool(), true);
    BOOST_CHECK_EQUAL(op["grayscaleOutput"].toBool(), true);
    BOOST_CHECK_EQUAL(op["dewarpingPostDeskew"].toBool(), false);
    BOOST_CHECK_EQUAL(op["dewarpingEvenOutLetterWidths"].toBool(), true);
    BOOST_CHECK_CLOSE(op["depthPerception"].toDouble(), 1.5, 1e-4);
    BOOST_CHECK(!op.contains(QStringLiteral("blackOnWhite")));
    const QJsonObject defPs = op["pictureShape"].toObject();
    BOOST_CHECK_EQUAL(defPs["shape"].toString().toStdString(), "rectangular");
    BOOST_CHECK_EQUAL(defPs["sensitivity"].toInt(), 72);
    BOOST_CHECK_EQUAL(defPs["higherSearchSensitivity"].toBool(), true);
    const QJsonObject defSp = op["splitting"].toObject();
    BOOST_CHECK_EQUAL(defSp["splitOutput"].toBool(), true);
    BOOST_CHECK_EQUAL(defSp["mode"].toString().toStdString(), "color");
    BOOST_CHECK_EQUAL(defSp["originalBackground"].toBool(), true);
    const QJsonObject defPa = op["photoAdjustments"].toObject();
    BOOST_CHECK_EQUAL(defPa["temperature"].toInt(), 15);
    BOOST_CHECK_EQUAL(defPa["tint"].toInt(), -20);
    BOOST_CHECK_CLOSE(defPa["exposure"].toDouble(), 0.75, 1e-4);
    BOOST_CHECK_EQUAL(defPa["contrast"].toInt(), 25);
    BOOST_CHECK_EQUAL(defPa["highlights"].toInt(), -30);
    BOOST_CHECK_EQUAL(defPa["shadows"].toInt(), 40);
    BOOST_CHECK_EQUAL(defPa["whites"].toInt(), -10);
    BOOST_CHECK_EQUAL(defPa["blacks"].toInt(), 12);
    BOOST_CHECK_EQUAL(defPa["keepWhite"].toBool(), true);
    const QJsonObject defWiener = op["wiener"].toObject();
    BOOST_CHECK_CLOSE(defWiener["coef"].toDouble(), 0.45, 1e-4);
    BOOST_CHECK_EQUAL(defWiener["windowSize"].toInt(), 9);
    const QJsonObject defSubBg = op["subtractBackground"].toObject();
    BOOST_CHECK_CLOSE(defSubBg["coef"].toDouble(), 0.6, 1e-4);
    BOOST_CHECK_EQUAL(defSubBg["radius"].toInt(), 80);
    BOOST_CHECK_EQUAL(defSubBg["white"].toBool(), true);
    const QJsonObject defChroma = op["chromaDenoise"].toObject();
    BOOST_CHECK_EQUAL(defChroma["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(defChroma["radius"].toInt(), 6);
    BOOST_CHECK_EQUAL(defChroma["grayLimit"].toInt(), 32);
    const QJsonObject defKnn = op["knn"].toObject();
    BOOST_CHECK_CLOSE(defKnn["coef"].toDouble(), 0.35, 1e-4);
    BOOST_CHECK_EQUAL(defKnn["radius"].toInt(), 11);
    const QJsonObject defSharpen = op["sharpen"].toObject();
    BOOST_CHECK_CLOSE(defSharpen["coef"].toDouble(), 1.25, 1e-4);
    BOOST_CHECK_EQUAL(defSharpen["radius"].toInt(), 4);
    const QJsonObject defPost = op["posterization"].toObject();
    BOOST_CHECK_EQUAL(defPost["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(defPost["level"].toInt(), 12);
    BOOST_CHECK_EQUAL(defPost["normalizationEnabled"].toBool(), true);
    BOOST_CHECK_EQUAL(defPost["forceBlackAndWhite"].toBool(), false);
    BOOST_CHECK_EQUAL(op["savitzkyGolaySmoothing"].toBool(), false);
    BOOST_CHECK_EQUAL(op["morphologicalSmoothing"].toBool(), false);
    BOOST_CHECK_CLOSE(op["methodCoef"].toDouble(), 0.55, 1e-4);
    BOOST_CHECK_EQUAL(op["methodWindowSize"].toInt(), 120);
    BOOST_CHECK_EQUAL(op["lowerBound"].toInt(), 15);
    BOOST_CHECK_EQUAL(op["upperBound"].toInt(), 240);
    BOOST_CHECK_CLOSE(op["coloredDimming"].toDouble(), 0.75, 1e-4);
    const QJsonObject defCs = op["colorSegmenter"].toObject();
    BOOST_CHECK_EQUAL(defCs["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(defCs["noiseReduction"].toInt(), 15);
    BOOST_CHECK_EQUAL(defCs["redThresholdAdjustment"].toInt(), -12);
    BOOST_CHECK_EQUAL(defCs["greenThresholdAdjustment"].toInt(), 18);
    BOOST_CHECK_EQUAL(defCs["blueThresholdAdjustment"].toInt(), -24);
    BOOST_CHECK_EQUAL(defCs["posterize"].toBool(), true);
    BOOST_CHECK_EQUAL(defCs["kmeans"].toBool(), true);
    BOOST_CHECK_EQUAL(defCs["kmeansColors"].toInt(), 9);
    BOOST_CHECK_EQUAL(defCs["kmeansBlackFixed"].toBool(), false);

    QJsonObject roundtrip;
    roundtrip["schemaVersion"] = 1;
    roundtrip["project"] = proj;
    roundtrip["defaults"] = def;
    ProjectEditApplier::Document reparsed;
    QString parseErr;
    BOOST_CHECK_MESSAGE(ProjectEditApplier::parse(QJsonDocument(roundtrip).toJson(), &reparsed, &parseErr),
                        parseErr.toStdString());
  }

  // Test B: imageEdits <-> images & edits <-> pages roundtrip (+ imageEdits layout/half-removal before edits)
  {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString inputDir = dir.filePath("book_b");
    BOOST_REQUIRE(QDir().mkpath(inputDir));
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p2.png"), 300).imageInfo().empty());
    BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p3.png"), 300).imageInfo().empty());

    const QByteArray applyJson = R"json({
      "schemaVersion": 1,
      "imageEdits": [
        {
          "images": "1",
          "dpi": { "horizontal": 350, "vertical": 400 },
          "fixOrientation": {
            "rotation": 90,
            "trim": { "enabled": true, "left": 10, "top": 12, "right": 14, "bottom": 16 }
          },
          "pageSplit": {
            "layoutType": "page-plus-offcut",
            "detectionMethod": "edges",
            "mode": "manual",
            "splitLines": [
              { "p1": { "x": 0.1, "y": 0.0 }, "p2": { "x": 0.1, "y": 1.0 } },
              { "p1": { "x": 0.9, "y": 0.0 }, "p2": { "x": 0.9, "y": 1.0 } }
            ]
          }
        },
        {
          "images": "2",
          "dpi": 400,
          "pageSplit": {
            "layoutType": "two-pages",
            "mode": "manual",
            "splitLines": [0.5]
          }
        },
        {
          "images": "3",
          "pageSplit": {
            "layoutType": "two-pages",
            "mode": "manual",
            "splitLines": [0.5]
          },
          "leftHalfRemoved": true
        }
      ],
      "edits": [
        {
          "pages": "1",
          "deskew": {
            "mode": "manual",
            "angleDeg": -2.5,
            "obliqueMode": "manual",
            "obliqueDeg": 1.5,
            "detection": "top-edge"
          },
          "selectContent": {
            "mode": "manual",
            "contentBox": { "x": 0.15, "y": 0.2, "w": 0.7, "h": 0.6 },
            "pageDetectionMode": "manual",
            "pageRect": { "x": 0.05, "y": 0.05, "w": 0.9, "h": 0.9 },
            "fineTuneCorners": true,
            "detectionOptions": { "fillFactor": 80, "borderTolerance": 15, "ignorePageBox": true }
          },
          "margins": {
            "top": 12.0,
            "bottom": 14.0,
            "left": 9.0,
            "right": 11.0,
            "autoMargins": false,
            "alignment": { "vertical": "bottom", "horizontal": "right", "null": false, "scaleToFit": true }
          },
          "output": {
            "dpi": 350,
            "dpiY": 400,
            "colorMode": "color-grayscale",
            "binarizationMethod": "wolf",
            "thresholdAdjustment": 8,
            "despeckleLevel": 2.0,
            "dewarpingMode": "trapezoid",
            "fillOffcut": false,
            "fillOutsidePageBox": true,
            "fillMargins": false,
            "fillingColor": "white",
            "normalizeIlluminationBW": true,
            "normalizeIlluminationColor": true,
            "grayscaleOutput": true,
            "dewarpingPostDeskew": false,
            "dewarpingEvenOutLetterWidths": true,
            "depthPerception": 2.5,
            "blackOnWhite": false,
            "pictureShape": { "shape": "off", "sensitivity": 35, "higherSearchSensitivity": true },
            "splitting": { "splitOutput": true, "mode": "color", "originalBackground": true },
            "photoAdjustments": {
              "temperature": -25,
              "tint": 18,
              "exposure": -1.25,
              "contrast": -15,
              "highlights": 35,
              "shadows": -45,
              "whites": 20,
              "blacks": -30,
              "keepWhite": true
            },
            "wiener": { "coef": 0.75, "windowSize": 15 },
            "subtractBackground": { "coef": 0.4, "radius": 120, "white": true },
            "chromaDenoise": { "enabled": true, "radius": 8, "grayLimit": 45 },
            "knn": { "coef": 0.85, "radius": 14 },
            "sharpen": { "coef": 2.1, "radius": 7 },
            "posterization": { "enabled": true, "level": 24, "normalizationEnabled": true, "forceBlackAndWhite": false },
            "savitzkyGolaySmoothing": false,
            "morphologicalSmoothing": false,
            "methodCoef": 0.42,
            "methodWindowSize": 85,
            "lowerBound": 20,
            "upperBound": 235,
            "coloredDimming": -0.5,
            "colorSegmenter": {
              "enabled": true,
              "noiseReduction": 22,
              "redThresholdAdjustment": 10,
              "greenThresholdAdjustment": -15,
              "blueThresholdAdjustment": 30,
              "posterize": true,
              "kmeans": true,
              "kmeansColors": 4,
              "kmeansBlackFixed": false
            }
          }
        },
        {
          "pages": "p2.png:R",
          "deskew": { "obliqueMode": "manual", "obliqueDeg": -1.0 }
        },
        {
          "pages": "p3.png:R",
          "deskew": { "obliqueMode": "manual", "obliqueDeg": 2.0 }
        }
      ]
    })json";

    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = applyJson;

    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    const QString projectFile = inputDir + QStringLiteral("/book_b.ScanTailor");
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

    const QJsonArray images = info["images"].toArray();
    BOOST_REQUIRE_EQUAL(images.size(), 3);
    const QJsonObject img0 = images[0].toObject();
    BOOST_CHECK_EQUAL(img0["dpi"].toObject().value("horizontal").toInt(), 350);
    BOOST_CHECK_EQUAL(img0["dpi"].toObject().value("vertical").toInt(), 400);
    BOOST_CHECK_EQUAL(img0["leftHalfRemoved"].toBool(), false);
    BOOST_CHECK_EQUAL(img0["rightHalfRemoved"].toBool(), false);
    BOOST_CHECK_EQUAL(img0["fixOrientation"].toObject().value("rotation").toInt(), 90);
    const QJsonObject trim0 = img0["fixOrientation"].toObject().value("trim").toObject();
    BOOST_CHECK_EQUAL(trim0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(trim0["left"].toInt(), 10);
    BOOST_CHECK_EQUAL(trim0["top"].toInt(), 12);
    BOOST_CHECK_EQUAL(trim0["right"].toInt(), 14);
    BOOST_CHECK_EQUAL(trim0["bottom"].toInt(), 16);
    const QJsonObject ps0 = img0["pageSplit"].toObject();
    BOOST_CHECK_EQUAL(ps0["layoutType"].toString().toStdString(), "page-plus-offcut");
    BOOST_CHECK_EQUAL(ps0["detectionMethod"].toString().toStdString(), "edges");
    BOOST_CHECK_EQUAL(ps0["mode"].toString().toStdString(), "manual");
    BOOST_REQUIRE_EQUAL(ps0["splitLines"].toArray().size(), 2);
    BOOST_CHECK_CLOSE(ps0["splitLines"].toArray()[0].toObject().value("p1").toObject().value("x").toDouble(), 0.1,
                      1e-3);
    BOOST_CHECK_CLOSE(ps0["splitLines"].toArray()[1].toObject().value("p1").toObject().value("x").toDouble(), 0.9,
                      1e-3);

    BOOST_CHECK_EQUAL(images[1].toObject().value("dpi").toObject().value("horizontal").toInt(), 400);
    BOOST_CHECK_EQUAL(images[1].toObject().value("dpi").toObject().value("vertical").toInt(), 400);
    BOOST_CHECK_EQUAL(images[2].toObject().value("leftHalfRemoved").toBool(), true);
    BOOST_CHECK_EQUAL(images[2].toObject().value("rightHalfRemoved").toBool(), false);

    const QJsonArray pages = info["pages"].toArray();
    // Image 1 -> 1 page, Image 2 -> 2 pages, Image 3 -> 1 page (leftHalfRemoved) => 4 pages total.
    BOOST_REQUIRE_EQUAL(pages.size(), 4);
    const QJsonObject page0 = pages[0].toObject();
    const QJsonObject dk0 = page0["deskew"].toObject();
    BOOST_CHECK_EQUAL(dk0["mode"].toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(dk0["angleDeg"].toDouble(), -2.5, 1e-4);
    BOOST_CHECK_EQUAL(dk0["obliqueMode"].toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(dk0["obliqueDeg"].toDouble(), 1.5, 1e-4);
    BOOST_CHECK_EQUAL(dk0["detection"].toString().toStdString(), "top-edge");

    const QJsonObject sc0 = page0["selectContent"].toObject();
    BOOST_CHECK_EQUAL(sc0["mode"].toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(sc0["contentBox"].toObject().value("x").toDouble(), 0.15, 1e-4);
    BOOST_CHECK_CLOSE(sc0["contentBox"].toObject().value("y").toDouble(), 0.2, 1e-4);
    BOOST_CHECK_CLOSE(sc0["contentBox"].toObject().value("w").toDouble(), 0.7, 1e-4);
    BOOST_CHECK_CLOSE(sc0["contentBox"].toObject().value("h").toDouble(), 0.6, 1e-4);
    BOOST_CHECK_EQUAL(sc0["pageDetectionMode"].toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(sc0["pageRect"].toObject().value("x").toDouble(), 0.05, 1e-4);
    BOOST_CHECK_CLOSE(sc0["pageRect"].toObject().value("y").toDouble(), 0.05, 1e-4);
    BOOST_CHECK_CLOSE(sc0["pageRect"].toObject().value("w").toDouble(), 0.9, 1e-4);
    BOOST_CHECK_CLOSE(sc0["pageRect"].toObject().value("h").toDouble(), 0.9, 1e-4);
    BOOST_CHECK_EQUAL(sc0["fineTuneCorners"].toBool(), true);
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("fillFactor").toInt(), 80);
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("borderTolerance").toInt(), 15);
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("ignorePageBox").toBool(), true);

    const QJsonObject mg0 = page0["margins"].toObject();
    BOOST_CHECK_CLOSE(mg0["top"].toDouble(), 12.0, 1e-4);
    BOOST_CHECK_CLOSE(mg0["bottom"].toDouble(), 14.0, 1e-4);
    BOOST_CHECK_CLOSE(mg0["left"].toDouble(), 9.0, 1e-4);
    BOOST_CHECK_CLOSE(mg0["right"].toDouble(), 11.0, 1e-4);
    BOOST_CHECK_EQUAL(mg0["autoMargins"].toBool(), false);
    BOOST_CHECK_EQUAL(mg0["alignment"].toObject().value("vertical").toString().toStdString(), "bottom");
    BOOST_CHECK_EQUAL(mg0["alignment"].toObject().value("horizontal").toString().toStdString(), "right");
    BOOST_CHECK_EQUAL(mg0["alignment"].toObject().value("null").toBool(), false);
    BOOST_CHECK_EQUAL(mg0["alignment"].toObject().value("scaleToFit").toBool(), true);

    const QJsonObject op0 = page0["output"].toObject();
    BOOST_CHECK_EQUAL(op0["dpi"].toInt(), 350);
    BOOST_CHECK_EQUAL(op0["dpiY"].toInt(), 400);
    BOOST_CHECK_EQUAL(op0["colorMode"].toString().toStdString(), "color-grayscale");
    BOOST_CHECK_EQUAL(op0["binarizationMethod"].toString().toStdString(), "wolf");
    BOOST_CHECK_EQUAL(op0["thresholdAdjustment"].toInt(), 8);
    BOOST_CHECK_CLOSE(op0["despeckleLevel"].toDouble(), 2.0, 1e-4);
    BOOST_CHECK_EQUAL(op0["dewarpingMode"].toString().toStdString(), "trapezoid");
    BOOST_CHECK_EQUAL(op0["fillOffcut"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["fillOutsidePageBox"].toBool(), true);
    BOOST_CHECK_EQUAL(op0["fillMargins"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["fillingColor"].toString().toStdString(), "white");
    BOOST_CHECK_EQUAL(op0["normalizeIlluminationBW"].toBool(), true);
    BOOST_CHECK_EQUAL(op0["normalizeIlluminationColor"].toBool(), true);
    BOOST_CHECK_EQUAL(op0["grayscaleOutput"].toBool(), true);
    BOOST_CHECK_EQUAL(op0["dewarpingPostDeskew"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["dewarpingEvenOutLetterWidths"].toBool(), true);
    BOOST_CHECK_CLOSE(op0["depthPerception"].toDouble(), 2.5, 1e-4);
    BOOST_CHECK_EQUAL(op0["blackOnWhite"].toBool(), false);
    const QJsonObject psOut0 = op0["pictureShape"].toObject();
    BOOST_CHECK_EQUAL(psOut0["shape"].toString().toStdString(), "off");
    BOOST_CHECK_EQUAL(psOut0["sensitivity"].toInt(), 35);
    BOOST_CHECK_EQUAL(psOut0["higherSearchSensitivity"].toBool(), true);
    const QJsonObject spOut0 = op0["splitting"].toObject();
    BOOST_CHECK_EQUAL(spOut0["splitOutput"].toBool(), true);
    BOOST_CHECK_EQUAL(spOut0["mode"].toString().toStdString(), "color");
    BOOST_CHECK_EQUAL(spOut0["originalBackground"].toBool(), true);
    const QJsonObject paOut0 = op0["photoAdjustments"].toObject();
    BOOST_CHECK_EQUAL(paOut0["temperature"].toInt(), -25);
    BOOST_CHECK_EQUAL(paOut0["tint"].toInt(), 18);
    BOOST_CHECK_CLOSE(paOut0["exposure"].toDouble(), -1.25, 1e-4);
    BOOST_CHECK_EQUAL(paOut0["contrast"].toInt(), -15);
    BOOST_CHECK_EQUAL(paOut0["highlights"].toInt(), 35);
    BOOST_CHECK_EQUAL(paOut0["shadows"].toInt(), -45);
    BOOST_CHECK_EQUAL(paOut0["whites"].toInt(), 20);
    BOOST_CHECK_EQUAL(paOut0["blacks"].toInt(), -30);
    BOOST_CHECK_EQUAL(paOut0["keepWhite"].toBool(), true);
    const QJsonObject wienerOut0 = op0["wiener"].toObject();
    BOOST_CHECK_CLOSE(wienerOut0["coef"].toDouble(), 0.75, 1e-4);
    BOOST_CHECK_EQUAL(wienerOut0["windowSize"].toInt(), 15);
    const QJsonObject subBgOut0 = op0["subtractBackground"].toObject();
    BOOST_CHECK_CLOSE(subBgOut0["coef"].toDouble(), 0.4, 1e-4);
    BOOST_CHECK_EQUAL(subBgOut0["radius"].toInt(), 120);
    BOOST_CHECK_EQUAL(subBgOut0["white"].toBool(), true);
    const QJsonObject chromaOut0 = op0["chromaDenoise"].toObject();
    BOOST_CHECK_EQUAL(chromaOut0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(chromaOut0["radius"].toInt(), 8);
    BOOST_CHECK_EQUAL(chromaOut0["grayLimit"].toInt(), 45);
    const QJsonObject knnOut0 = op0["knn"].toObject();
    BOOST_CHECK_CLOSE(knnOut0["coef"].toDouble(), 0.85, 1e-4);
    BOOST_CHECK_EQUAL(knnOut0["radius"].toInt(), 14);
    const QJsonObject sharpenOut0 = op0["sharpen"].toObject();
    BOOST_CHECK_CLOSE(sharpenOut0["coef"].toDouble(), 2.1, 1e-4);
    BOOST_CHECK_EQUAL(sharpenOut0["radius"].toInt(), 7);
    const QJsonObject postOut0 = op0["posterization"].toObject();
    BOOST_CHECK_EQUAL(postOut0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(postOut0["level"].toInt(), 24);
    BOOST_CHECK_EQUAL(postOut0["normalizationEnabled"].toBool(), true);
    BOOST_CHECK_EQUAL(postOut0["forceBlackAndWhite"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["savitzkyGolaySmoothing"].toBool(), false);
    BOOST_CHECK_EQUAL(op0["morphologicalSmoothing"].toBool(), false);
    BOOST_CHECK_CLOSE(op0["methodCoef"].toDouble(), 0.42, 1e-4);
    BOOST_CHECK_EQUAL(op0["methodWindowSize"].toInt(), 85);
    BOOST_CHECK_EQUAL(op0["lowerBound"].toInt(), 20);
    BOOST_CHECK_EQUAL(op0["upperBound"].toInt(), 235);
    BOOST_CHECK_CLOSE(op0["coloredDimming"].toDouble(), -0.5, 1e-4);
    const QJsonObject csOut0 = op0["colorSegmenter"].toObject();
    BOOST_CHECK_EQUAL(csOut0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(csOut0["noiseReduction"].toInt(), 22);
    BOOST_CHECK_EQUAL(csOut0["redThresholdAdjustment"].toInt(), 10);
    BOOST_CHECK_EQUAL(csOut0["greenThresholdAdjustment"].toInt(), -15);
    BOOST_CHECK_EQUAL(csOut0["blueThresholdAdjustment"].toInt(), 30);
    BOOST_CHECK_EQUAL(csOut0["posterize"].toBool(), true);
    BOOST_CHECK_EQUAL(csOut0["kmeans"].toBool(), true);
    BOOST_CHECK_EQUAL(csOut0["kmeansColors"].toInt(), 4);
    BOOST_CHECK_EQUAL(csOut0["kmeansBlackFixed"].toBool(), false);

    // Verify 2:R and 3:R oblique patches preserved from imageEdits -> edits resolution
    const QJsonObject page2Right = pages[2].toObject();
    BOOST_CHECK_EQUAL(page2Right["subPage"].toString().toStdString(), "right");
    BOOST_CHECK_EQUAL(page2Right["deskew"].toObject().value("obliqueMode").toString().toStdString(), "manual");
    BOOST_CHECK_CLOSE(page2Right["deskew"].toObject().value("obliqueDeg").toDouble(), -1.0, 1e-4);

    const QJsonObject page3Right = pages[3].toObject();
    BOOST_CHECK_EQUAL(page3Right["subPage"].toString().toStdString(), "right");
    BOOST_CHECK_CLOSE(page3Right["deskew"].toObject().value("obliqueDeg").toDouble(), 2.0, 1e-4);

    // Strip explicit read-only allowlist from images[0] (dpi is now writable!) and pages[0], and re-parse
    QJsonObject imageEdit0 = img0;
    for (const QString& roKey :
         {QStringLiteral("file"), QStringLiteral("page"), QStringLiteral("imageIndex"), QStringLiteral("dpiSource")}) {
      imageEdit0.remove(roKey);
    }
    imageEdit0["images"] = QStringLiteral("1");

    QJsonObject pageEdit0 = page0;
    for (const QString& roKey : {QStringLiteral("file"), QStringLiteral("page"), QStringLiteral("subPage"),
                                 QStringLiteral("dpi"), QStringLiteral("dpiSource"), QStringLiteral("colorMode"),
                                 QStringLiteral("outputFile"), QStringLiteral("pageIndex")}) {
      pageEdit0.remove(roKey);
    }
    QJsonObject scEdit0 = pageEdit0["selectContent"].toObject();
    scEdit0.remove(QStringLiteral("widthMM"));
    scEdit0.remove(QStringLiteral("heightMM"));
    pageEdit0["selectContent"] = scEdit0;
    pageEdit0["pages"] = QStringLiteral("1");

    QJsonObject roundtrip;
    roundtrip["schemaVersion"] = 1;
    roundtrip["imageEdits"] = QJsonArray{imageEdit0};
    roundtrip["edits"] = QJsonArray{pageEdit0};
    ProjectEditApplier::Document reparsed;
    QString parseErr;
    BOOST_CHECK_MESSAGE(ProjectEditApplier::parse(QJsonDocument(roundtrip).toJson(), &reparsed, &parseErr),
                        parseErr.toStdString());
  }
}

BOOST_AUTO_TEST_CASE(apply_p1b_validation_and_partial_patches) {
  // 1. Parse-time validation errors
  for (
      const QByteArray& badJson : {
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","leftHalfRemoved":true,"rightHalfRemoved":true}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":71}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":300.5}]})json"),
          QByteArray(R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":{"horizontal":300}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":{"horizontal":300,"vertical":70}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","dpi":{"horizontal":300,"vertical":300,"extra":1}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","fixOrientation":{"trim":{"left":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","fixOrientation":{"trim":{"top":1.5}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"imageEdits":[{"images":"1","fixOrientation":{"trim":{"unknown":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"fixOrientation":{"trim":{"enabled":true}}}} )json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"pageSplit":{"detectionMethod":"invalid"}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageDetectionMode":"invalid"}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageDetectionMode":"auto","pageRect":{"x":0.1,"y":0.1,"w":0.8,"h":0.8}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageDetectionMode":"disabled","pageRect":{"x":0.1,"y":0.1,"w":0.8,"h":0.8}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRect":{"x":0.1,"y":0.1,"w":0.8,"h":0.8}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageRect":{"x":-0.1,"y":0.1,"w":0.8,"h":0.8}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"fillFactor":29}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"fillFactor":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"borderTolerance":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"borderTolerance":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"detectionOptions":{"ignorePageBox":"yes"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"fillingColor":"red"}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"depthPerception":0.99}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"depthPerception":3.01}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"blackOnWhite":false}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"blackOnWhite":1}}]})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  // 2. Session-level checks: single-page half-removal error, half-removal toggle, partial trim/detectionOptions,
  // implicit manual pageDetectionMode for pageRect, and blackOnWhiteSetManually.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p2.png"), 300).imageInfo().empty());

  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "imageEdits": [
        {
          "images": "1",
          "fixOrientation": { "trim": { "enabled": true, "left": 10 } },
          "pageSplit": { "layoutType": "single-uncut" }
        },
        {
          "images": "2",
          "pageSplit": { "layoutType": "two-pages", "mode": "manual", "splitLines": [0.5] },
          "leftHalfRemoved": true
        }
      ],
      "edits": [
        {
          "pages": "1",
          "selectContent": {
            "pageRect": { "x": 0.1, "y": 0.1, "w": 0.8, "h": 0.8 },
            "detectionOptions": { "fillFactor": 82 }
          },
          "output": { "blackOnWhite": false }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  // Cannot remove half of a single-page image
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "imageEdits": [{ "images": "1", "leftHalfRemoved": true }]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                      CommandLineRun::USAGE_ERROR);
    BOOST_CHECK(err.contains(QStringLiteral("cannot remove half of single-page image")));
  }

  // Partial patch on trim & detectionOptions, plus switching leftHalfRemoved -> rightHalfRemoved
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "imageEdits": [
        { "images": "1", "fixOrientation": { "trim": { "top": 20 } } },
        { "images": "2", "leftHalfRemoved": false, "rightHalfRemoved": true }
      ],
      "edits": [
        { "pages": "1", "selectContent": { "detectionOptions": { "ignorePageBox": true } } }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  // Verify via --project-info and ProjectSession
  {
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

    const QJsonArray images = info["images"].toArray();
    BOOST_REQUIRE_EQUAL(images.size(), 2);
    const QJsonObject trim0 = images[0].toObject().value("fixOrientation").toObject().value("trim").toObject();
    BOOST_CHECK_EQUAL(trim0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(trim0["left"].toInt(), 10);
    BOOST_CHECK_EQUAL(trim0["top"].toInt(), 20);
    BOOST_CHECK_EQUAL(images[1].toObject().value("leftHalfRemoved").toBool(), false);
    BOOST_CHECK_EQUAL(images[1].toObject().value("rightHalfRemoved").toBool(), true);

    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 2);
    const QJsonObject sc0 = pages[0].toObject().value("selectContent").toObject();
    BOOST_CHECK_EQUAL(sc0["pageDetectionMode"].toString().toStdString(), "manual");
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("fillFactor").toInt(), 82);
    BOOST_CHECK_EQUAL(sc0["detectionOptions"].toObject().value("ignorePageBox").toBool(), true);
    BOOST_CHECK_EQUAL(pages[1].toObject().value("subPage").toString().toStdString(), "left");

    const ProjectReader::FileResult read = ProjectReader::readFile(projectFile);
    BOOST_REQUIRE(read.reader);
    const ProjectSession session = ProjectSession::load(*read.reader, ProjectProfile());
    const PageId p1Id(ImageId(inputDir + QStringLiteral("/p1.png")), PageId::SINGLE_PAGE);
    BOOST_CHECK_EQUAL(session.stages->outputFilter()->settings()->getParams(p1Id).isBlackOnWhite(), false);
    BOOST_CHECK_EQUAL(
        session.stages->outputFilter()->settings()->getOutputProcessingParams(p1Id).isBlackOnWhiteSetManually(), true);
  }
}

BOOST_AUTO_TEST_CASE(apply_p2a_validation_and_partial_patches) {
  // 1. Parse-time validation errors for P2-A fields
  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"defaults":{"deskew":{"detection":"invalid"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","deskew":{"detection":"bottom-edge"}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","deskew":{"detection":1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":"free"}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"shape":"circle"}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"sensitivity":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"sensitivity":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"sensitivity":50.5}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"pictureShape":{"higherSearchSensitivity":"yes"}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"output":{"pictureShape":{"shape":"free","extra":1}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"splitting":true}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"splitting":{"mode":"gray"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"splitting":{"splitOutput":1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"splitting":{"originalBackground":"no"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"splitting":{"unknownKey":false}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":[]}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"temperature":-101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"temperature":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"temperature":1.5}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"tint":-101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"contrast":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"highlights":-101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"shadows":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"whites":-101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"blacks":101}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"exposure":2.01}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"exposure":-2.01}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"photoAdjustments":{"keepWhite":1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"photoAdjustments":{"saturation":10}}}})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  // 2. Partial patching & preservation of deskew.detection, pictureShape, splitting, and photoAdjustments
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book_p2a");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  const QString projectFile = inputDir + QStringLiteral("/book_p2a.ScanTailor");

  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "deskew": { "detection": "top-edge" },
        "output": {
          "photoAdjustments": { "temperature": 12, "exposure": 0.5, "keepWhite": true }
        }
      },
      "edits": [
        {
          "pages": "1",
          "deskew": { "detection": "top-edge" },
          "output": {
            "pictureShape": { "shape": "rectangular", "sensitivity": 80, "higherSearchSensitivity": true },
            "splitting": { "splitOutput": true, "mode": "color", "originalBackground": true },
            "photoAdjustments": { "temperature": 20, "tint": -10, "exposure": 0.5, "contrast": 15, "keepWhite": true }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  // Partial update: omit deskew.detection, patch subset of pictureShape/splitting/photoAdjustments
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "photoAdjustments": { "contrast": -20 }
        }
      },
      "edits": [
        {
          "pages": "1",
          "deskew": { "mode": "manual", "angleDeg": 1.0 },
          "output": {
            "pictureShape": { "sensitivity": 45 },
            "splitting": { "originalBackground": false },
            "photoAdjustments": { "contrast": -30, "shadows": 50 }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  QString infoOut;
  QString infoErr;
  QTextStream infoOutStream(&infoOut);
  QTextStream infoErrStream(&infoErr);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
  const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

  const QJsonObject def = info["defaults"].toObject();
  BOOST_CHECK_EQUAL(def["deskew"].toObject().value("detection").toString().toStdString(), "top-edge");
  const QJsonObject defPa = def["output"].toObject().value("photoAdjustments").toObject();
  BOOST_CHECK_EQUAL(defPa["temperature"].toInt(), 12);
  BOOST_CHECK_CLOSE(defPa["exposure"].toDouble(), 0.5, 1e-4);
  BOOST_CHECK_EQUAL(defPa["contrast"].toInt(), -20);
  BOOST_CHECK_EQUAL(defPa["keepWhite"].toBool(), true);

  const QJsonArray pages = info["pages"].toArray();
  BOOST_REQUIRE_EQUAL(pages.size(), 1);
  const QJsonObject page0 = pages[0].toObject();
  BOOST_CHECK_EQUAL(page0["deskew"].toObject().value("detection").toString().toStdString(), "top-edge");
  BOOST_CHECK_CLOSE(page0["deskew"].toObject().value("angleDeg").toDouble(), 1.0, 1e-4);

  const QJsonObject out0 = page0["output"].toObject();
  const QJsonObject ps0 = out0["pictureShape"].toObject();
  BOOST_CHECK_EQUAL(ps0["shape"].toString().toStdString(), "rectangular");
  BOOST_CHECK_EQUAL(ps0["sensitivity"].toInt(), 45);
  BOOST_CHECK_EQUAL(ps0["higherSearchSensitivity"].toBool(), true);

  const QJsonObject sp0 = out0["splitting"].toObject();
  BOOST_CHECK_EQUAL(sp0["splitOutput"].toBool(), true);
  BOOST_CHECK_EQUAL(sp0["mode"].toString().toStdString(), "color");
  BOOST_CHECK_EQUAL(sp0["originalBackground"].toBool(), false);

  const QJsonObject pa0 = out0["photoAdjustments"].toObject();
  BOOST_CHECK_EQUAL(pa0["temperature"].toInt(), 20);
  BOOST_CHECK_EQUAL(pa0["tint"].toInt(), -10);
  BOOST_CHECK_CLOSE(pa0["exposure"].toDouble(), 0.5, 1e-4);
  BOOST_CHECK_EQUAL(pa0["contrast"].toInt(), -30);
  BOOST_CHECK_EQUAL(pa0["shadows"].toInt(), 50);
  BOOST_CHECK_EQUAL(pa0["keepWhite"].toBool(), true);
}

BOOST_AUTO_TEST_CASE(apply_p2b_validation_and_partial_patches) {
  // 1. Parse-time validation errors for P2-B fields
  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"coef":-0.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"coef":1.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"windowSize":2}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"windowSize":100}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"wiener":{"windowSize":5.5}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"wiener":{"unknown":1}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":true}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"coef":-0.1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"coef":1.1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"radius":0}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"radius":301}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"subtractBackground":{"white":1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"subtractBackground":{"extra":0}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":false}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"enabled":"yes"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"radius":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"radius":11}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"grayLimit":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"chromaDenoise":{"grayLimit":256}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"chromaDenoise":{"extra":1}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":[]}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":0.005}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":0.0099}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":-0.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":1.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"radius":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"radius":21}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"knn":{"unknown":true}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":0}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":{"coef":-0.1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":{"coef":3.01}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":{"radius":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"sharpen":{"radius":11}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"sharpen":{"extra":1}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":"on"}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"enabled":1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"level":1}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"level":256}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"level":4.5}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"normalizationEnabled":"no"}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"posterization":{"forceBlackAndWhite":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"posterization":{"unknown":true}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"savitzkyGolaySmoothing":1}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"morphologicalSmoothing":"false"}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"methodCoef":-1000.1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"methodCoef":1000.1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"methodWindowSize":2}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"methodWindowSize":10.5}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"lowerBound":-1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"lowerBound":256}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"upperBound":-1}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"upperBound":256}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"coloredDimming":-1.01}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"coloredDimming":2.01}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":false}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"enabled":1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"noiseReduction":-1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"noiseReduction":1000}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"redThresholdAdjustment":-100}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"redThresholdAdjustment":100}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"greenThresholdAdjustment":-100}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"blueThresholdAdjustment":100}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"posterize":"yes"}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"kmeans":1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"kmeansColors":1}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"kmeansColors":17}}}]})json"),
          QByteArray(
              R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"kmeansBlackFixed":0}}}]})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"output":{"colorSegmenter":{"unknownKey":true}}}})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  for (const QByteArray& goodKnn : {
           QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":0.0}}}]})json"),
           QByteArray(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"knn":{"coef":0.01}}}]})json"),
       }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(ProjectEditApplier::parse(goodKnn, &doc, &err), err.toStdString());
  }

  // 2. Partial patching & binarizationMethod switch with methodCoef/methodWindowSize
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book_p2b");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  const QString projectFile = inputDir + QStringLiteral("/book_p2b.ScanTailor");

  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "wiener": { "coef": 0.25, "windowSize": 7 },
          "posterization": { "enabled": true, "level": 10, "normalizationEnabled": true, "forceBlackAndWhite": false },
          "binarizationMethod": "sauvola",
          "methodCoef": 0.48,
          "methodWindowSize": 95,
          "colorSegmenter": { "enabled": true, "noiseReduction": 12, "kmeans": true, "kmeansColors": 8 }
        }
      },
      "edits": [
        {
          "pages": "1",
          "output": {
            "wiener": { "coef": 0.6, "windowSize": 11 },
            "subtractBackground": { "coef": 0.5, "radius": 100, "white": false },
            "chromaDenoise": { "enabled": true, "radius": 5, "grayLimit": 40 },
            "knn": { "coef": 0.4, "radius": 12 },
            "sharpen": { "coef": 1.5, "radius": 6 },
            "posterization": { "enabled": true, "level": 16, "normalizationEnabled": true, "forceBlackAndWhite": false },
            "savitzkyGolaySmoothing": false,
            "morphologicalSmoothing": true,
            "binarizationMethod": "sauvola",
            "methodCoef": 0.65,
            "methodWindowSize": 150,
            "lowerBound": 10,
            "upperBound": 245,
            "coloredDimming": 0.5,
            "colorSegmenter": {
              "enabled": true,
              "noiseReduction": 20,
              "redThresholdAdjustment": 15,
              "greenThresholdAdjustment": -10,
              "blueThresholdAdjustment": 5,
              "posterize": true,
              "kmeans": true,
              "kmeansColors": 10,
              "kmeansBlackFixed": false
            }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  // Partial update on defaults and page 1, including switching binarizationMethod -> wolf + methodCoef/methodWindowSize
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "wiener": { "windowSize": 13 },
          "colorSegmenter": { "kmeansColors": 5 }
        }
      },
      "edits": [
        {
          "pages": "1",
          "output": {
            "wiener": { "windowSize": 17 },
            "subtractBackground": { "white": true },
            "chromaDenoise": { "grayLimit": 60 },
            "knn": { "radius": 18 },
            "sharpen": { "coef": 2.5 },
            "posterization": { "level": 32 },
            "binarizationMethod": "wolf",
            "methodCoef": 0.77,
            "methodWindowSize": 64,
            "lowerBound": 18,
            "colorSegmenter": { "blueThresholdAdjustment": -33, "kmeansColors": 7 }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
  }

  {
    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

    const QJsonObject defOut = info["defaults"].toObject().value("output").toObject();
    BOOST_CHECK_CLOSE(defOut["wiener"].toObject().value("coef").toDouble(), 0.25, 1e-4);
    BOOST_CHECK_EQUAL(defOut["wiener"].toObject().value("windowSize").toInt(), 13);
    BOOST_CHECK_EQUAL(defOut["colorSegmenter"].toObject().value("enabled").toBool(), true);
    BOOST_CHECK_EQUAL(defOut["colorSegmenter"].toObject().value("noiseReduction").toInt(), 12);
    BOOST_CHECK_EQUAL(defOut["colorSegmenter"].toObject().value("kmeansColors").toInt(), 5);

    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 1);
    const QJsonObject out0 = pages[0].toObject().value("output").toObject();
    BOOST_CHECK_CLOSE(out0["wiener"].toObject().value("coef").toDouble(), 0.6, 1e-4);
    BOOST_CHECK_EQUAL(out0["wiener"].toObject().value("windowSize").toInt(), 17);
    BOOST_CHECK_CLOSE(out0["subtractBackground"].toObject().value("coef").toDouble(), 0.5, 1e-4);
    BOOST_CHECK_EQUAL(out0["subtractBackground"].toObject().value("radius").toInt(), 100);
    BOOST_CHECK_EQUAL(out0["subtractBackground"].toObject().value("white").toBool(), true);
    BOOST_CHECK_EQUAL(out0["chromaDenoise"].toObject().value("enabled").toBool(), true);
    BOOST_CHECK_EQUAL(out0["chromaDenoise"].toObject().value("radius").toInt(), 5);
    BOOST_CHECK_EQUAL(out0["chromaDenoise"].toObject().value("grayLimit").toInt(), 60);
    BOOST_CHECK_CLOSE(out0["knn"].toObject().value("coef").toDouble(), 0.4, 1e-4);
    BOOST_CHECK_EQUAL(out0["knn"].toObject().value("radius").toInt(), 18);
    BOOST_CHECK_CLOSE(out0["sharpen"].toObject().value("coef").toDouble(), 2.5, 1e-4);
    BOOST_CHECK_EQUAL(out0["sharpen"].toObject().value("radius").toInt(), 6);
    BOOST_CHECK_EQUAL(out0["posterization"].toObject().value("enabled").toBool(), true);
    BOOST_CHECK_EQUAL(out0["posterization"].toObject().value("level").toInt(), 32);
    BOOST_CHECK_EQUAL(out0["posterization"].toObject().value("normalizationEnabled").toBool(), true);
    BOOST_CHECK_EQUAL(out0["posterization"].toObject().value("forceBlackAndWhite").toBool(), false);
    BOOST_CHECK_EQUAL(out0["savitzkyGolaySmoothing"].toBool(), false);
    BOOST_CHECK_EQUAL(out0["morphologicalSmoothing"].toBool(), true);
    BOOST_CHECK_EQUAL(out0["binarizationMethod"].toString().toStdString(), "wolf");
    BOOST_CHECK_CLOSE(out0["methodCoef"].toDouble(), 0.77, 1e-4);
    BOOST_CHECK_EQUAL(out0["methodWindowSize"].toInt(), 64);
    BOOST_CHECK_EQUAL(out0["lowerBound"].toInt(), 18);
    BOOST_CHECK_EQUAL(out0["upperBound"].toInt(), 245);
    BOOST_CHECK_CLOSE(out0["coloredDimming"].toDouble(), 0.5, 1e-4);
    const QJsonObject cs0 = out0["colorSegmenter"].toObject();
    BOOST_CHECK_EQUAL(cs0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["noiseReduction"].toInt(), 20);
    BOOST_CHECK_EQUAL(cs0["redThresholdAdjustment"].toInt(), 15);
    BOOST_CHECK_EQUAL(cs0["greenThresholdAdjustment"].toInt(), -10);
    BOOST_CHECK_EQUAL(cs0["blueThresholdAdjustment"].toInt(), -33);
    BOOST_CHECK_EQUAL(cs0["posterize"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["kmeans"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["kmeansColors"].toInt(), 7);
    BOOST_CHECK_EQUAL(cs0["kmeansBlackFixed"].toBool(), false);
  }

  // Switching back to sauvola without methodCoef/methodWindowSize preserves sauvola's stored values,
  // and setting knn.coef = 0.01 keeps knn.radius intact across XML roundtrip.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [
        {
          "pages": "1",
          "output": {
            "binarizationMethod": "sauvola",
            "knn": { "coef": 0.01 }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject out0 = QJsonDocument::fromJson(infoOut.toUtf8())
                                 .object()
                                 .value("pages")
                                 .toArray()[0]
                                 .toObject()
                                 .value("output")
                                 .toObject();
    BOOST_CHECK_EQUAL(out0["binarizationMethod"].toString().toStdString(), "sauvola");
    BOOST_CHECK_CLOSE(out0["methodCoef"].toDouble(), 0.65, 1e-4);
    BOOST_CHECK_EQUAL(out0["methodWindowSize"].toInt(), 150);
    BOOST_CHECK_CLOSE(out0["knn"].toObject().value("coef").toDouble(), 0.01, 1e-4);
    BOOST_CHECK_EQUAL(out0["knn"].toObject().value("radius").toInt(), 18);
  }

  // Setting knn.coef = 0.0 disables knn cleanly.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [
        {
          "pages": "1",
          "output": {
            "knn": { "coef": 0.0 }
          }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject out0 = QJsonDocument::fromJson(infoOut.toUtf8())
                                 .object()
                                 .value("pages")
                                 .toArray()[0]
                                 .toObject()
                                 .value("output")
                                 .toObject();
    BOOST_CHECK_CLOSE(out0["knn"].toObject().value("coef").toDouble(), 0.0, 1e-4);
  }
}

BOOST_AUTO_TEST_CASE(apply_color_segmenter_contracts_and_error_order) {
  // 1. Validation order: unknown key beats value error; value errors follow field order.
  const std::vector<std::pair<QByteArray, QString>> orderedErrorCases = {
      {R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"enabled":1,"unknownKey":true}}}]})json",
       QStringLiteral("unknownKey")},
      {R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"noiseReduction":-1,"kmeansColors":99}}}]})json",
       QStringLiteral("noiseReduction")},
      {R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"redThresholdAdjustment":100,"blueThresholdAdjustment":-100}}}]})json",
       QStringLiteral("redThresholdAdjustment")},
      {R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"colorSegmenter":{"posterize":1,"kmeansBlackFixed":0}}}]})json",
       QStringLiteral("posterize")},
  };
  for (const auto& [json, expectedField] : orderedErrorCases) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(json, &doc, &err), json.constData());
    BOOST_CHECK_MESSAGE(err.contains(expectedField), err.toStdString() << " expected " << expectedField.toStdString());
  }

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath(QStringLiteral("book_seg_contract"));
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());
  const QString projectFile = inputDir + QStringLiteral("/book_seg_contract.ScanTailor");

  // 2. Default project outputs all 9 keys even when inactive.
  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    QString out, err;
    QTextStream outStream(&out), errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut, infoErr;
    QTextStream infoOutStream(&infoOut), infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    const QJsonObject defCs = info["defaults"].toObject().value("output").toObject().value("colorSegmenter").toObject();
    const QJsonObject pageCs
        = info["pages"].toArray()[0].toObject().value("output").toObject().value("colorSegmenter").toObject();
    for (const QJsonObject& cs : {defCs, pageCs}) {
      BOOST_CHECK_EQUAL(cs.size(), 9);
      BOOST_CHECK_EQUAL(cs["enabled"].toBool(), false);
      BOOST_CHECK_EQUAL(cs["noiseReduction"].toInt(), 7);
      BOOST_CHECK_EQUAL(cs["redThresholdAdjustment"].toInt(), 0);
      BOOST_CHECK_EQUAL(cs["greenThresholdAdjustment"].toInt(), 0);
      BOOST_CHECK_EQUAL(cs["blueThresholdAdjustment"].toInt(), 0);
      BOOST_CHECK_EQUAL(cs["posterize"].toBool(), false);
      BOOST_CHECK_EQUAL(cs["kmeans"].toBool(), false);
      BOOST_CHECK_EQUAL(cs["kmeansColors"].toInt(), 6);
      BOOST_CHECK_EQUAL(cs["kmeansBlackFixed"].toBool(), true);
    }
  }

  // 3. Apply all 9 keys with distinct RGB values (-17, 29, -43), then test empty {} no-op.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "colorSegmenter": {
            "enabled": true,
            "noiseReduction": 999,
            "redThresholdAdjustment": -99,
            "greenThresholdAdjustment": 99,
            "blueThresholdAdjustment": -43,
            "posterize": true,
            "kmeans": true,
            "kmeansColors": 2,
            "kmeansBlackFixed": false
          }
        }
      },
      "edits": [
        {
          "pages": "1",
          "output": {
            "colorSegmenter": {
              "enabled": true,
              "noiseReduction": 0,
              "redThresholdAdjustment": -17,
              "greenThresholdAdjustment": 29,
              "blueThresholdAdjustment": -43,
              "posterize": true,
              "kmeans": true,
              "kmeansColors": 16,
              "kmeansBlackFixed": false
            }
          }
        }
      ]
    })json";
    QString out, err;
    QTextStream outStream(&out), errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": { "output": { "colorSegmenter": {} } },
      "edits": [{ "pages": "1", "output": { "colorSegmenter": {} } }]
    })json";
    out.clear();
    err.clear();
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    // 4. Invalid patch must leave the project completely unmodified (atomicity).
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [{
        "pages": "1",
        "output": {
          "colorSegmenter": { "noiseReduction": 55, "kmeansColors": 8, "unknownKey": 1 }
        }
      }]
    })json";
    out.clear();
    err.clear();
    BOOST_CHECK(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) != CommandLineRun::SUCCESS);

    QString infoOut, infoErr;
    QTextStream infoOutStream(&infoOut), infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    const QJsonObject defCs = info["defaults"].toObject().value("output").toObject().value("colorSegmenter").toObject();
    BOOST_CHECK_EQUAL(defCs["noiseReduction"].toInt(), 999);
    BOOST_CHECK_EQUAL(defCs["redThresholdAdjustment"].toInt(), -99);
    BOOST_CHECK_EQUAL(defCs["greenThresholdAdjustment"].toInt(), 99);
    BOOST_CHECK_EQUAL(defCs["blueThresholdAdjustment"].toInt(), -43);
    BOOST_CHECK_EQUAL(defCs["kmeansColors"].toInt(), 2);

    const QJsonObject cs0
        = info["pages"].toArray()[0].toObject().value("output").toObject().value("colorSegmenter").toObject();
    BOOST_CHECK_EQUAL(cs0["enabled"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["noiseReduction"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["redThresholdAdjustment"].toInt(), -17);
    BOOST_CHECK_EQUAL(cs0["greenThresholdAdjustment"].toInt(), 29);
    BOOST_CHECK_EQUAL(cs0["blueThresholdAdjustment"].toInt(), -43);
    BOOST_CHECK_EQUAL(cs0["posterize"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["kmeans"].toBool(), true);
    BOOST_CHECK_EQUAL(cs0["kmeansColors"].toInt(), 16);
    BOOST_CHECK_EQUAL(cs0["kmeansBlackFixed"].toBool(), false);
  }

  // 5. Explicit false and 0 overwrite non-default values while missing fields preserve theirs.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "defaults": {
        "output": {
          "colorSegmenter": {
            "enabled": false,
            "redThresholdAdjustment": 0,
            "greenThresholdAdjustment": 0,
            "blueThresholdAdjustment": 0,
            "posterize": false,
            "kmeans": false
          }
        }
      },
      "edits": [
        {
          "pages": "1",
          "output": {
            "colorSegmenter": {
              "enabled": false,
              "redThresholdAdjustment": 0,
              "greenThresholdAdjustment": 0,
              "blueThresholdAdjustment": 0,
              "posterize": false,
              "kmeans": false
            }
          }
        }
      ]
    })json";
    QString out, err;
    QTextStream outStream(&out), errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut, infoErr;
    QTextStream infoOutStream(&infoOut), infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    const QJsonObject defCs = info["defaults"].toObject().value("output").toObject().value("colorSegmenter").toObject();
    BOOST_CHECK_EQUAL(defCs["enabled"].toBool(), false);
    BOOST_CHECK_EQUAL(defCs["noiseReduction"].toInt(), 999);
    BOOST_CHECK_EQUAL(defCs["redThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(defCs["greenThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(defCs["blueThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(defCs["posterize"].toBool(), false);
    BOOST_CHECK_EQUAL(defCs["kmeans"].toBool(), false);
    BOOST_CHECK_EQUAL(defCs["kmeansColors"].toInt(), 2);
    BOOST_CHECK_EQUAL(defCs["kmeansBlackFixed"].toBool(), false);

    const QJsonObject cs0
        = info["pages"].toArray()[0].toObject().value("output").toObject().value("colorSegmenter").toObject();
    BOOST_CHECK_EQUAL(cs0["enabled"].toBool(), false);
    BOOST_CHECK_EQUAL(cs0["noiseReduction"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["redThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["greenThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["blueThresholdAdjustment"].toInt(), 0);
    BOOST_CHECK_EQUAL(cs0["posterize"].toBool(), false);
    BOOST_CHECK_EQUAL(cs0["kmeans"].toBool(), false);
    BOOST_CHECK_EQUAL(cs0["kmeansColors"].toInt(), 16);
    BOOST_CHECK_EQUAL(cs0["kmeansBlackFixed"].toBool(), false);
  }
}

BOOST_AUTO_TEST_CASE(apply_project_settings_validation_and_defaults) {
  // Invalid project settings are rejected with a hard parse error.
  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"project":{"ocr":{"pageLayout":"invalid"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"ocr":{"pageLayout":0}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"ocr":{"unknown":true}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"colorCompression":"ccitt-g4"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"paletteCompression":"jbig2"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"bitonalCompression":"jpeg"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"colorQuality":9}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"colorQuality":101}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"colorQuality":85.5}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"paletteQuality":5}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"paletteQuality":120}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"backgroundScale":0}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"backgroundScale":4}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"backgroundScale":1.5}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"pdfA":1}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"textLayer":"yes"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pdf":{"unknownKey":1}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"bw":"jpeg"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"color":"ccitt-g4"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"palette":"jpeg"}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"jpegQuality":9}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"jpegQuality":101}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"tiffCompression":{"extra":1}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"blackOnWhiteDetection":1}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"blackOnWhiteAtOutput":"false"}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"ownTargetSize":"no"}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"targetSizeMM":{"width":-1.0,"height":10.0}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"targetSizeMM":{"width":100000.0,"height":10.0}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"targetSizeMM":{"width":10.0}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"targetSizeMM":{"width":10.0,"height":10.0,"depth":1.0}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"maxEnlargePercent":99}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"maxEnlargePercent":1001}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"minReducePercent":0}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"minReducePercent":101}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"outputSizeOptions":{"unknown":true}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pageDetection":{"tolerance":1.01}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pageDetection":{"tolerance":-0.01}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pageDetection":{"tolerance":"0.1"}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"pageDetection":{"boxMM":{"width":10.0,"height":-1.0}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"project":{"pageDetection":{"boxMM":{"width":10.0,"height":20.0,"extra":0}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"pageDetection":{"unknown":1}}})json"),
          QByteArray(R"json({"schemaVersion":1,"project":{"unknownSection":{}}})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  // Default invalid targetSizeMM serializes to {0.0, 0.0} in --project-info, and partial patches merge cleanly.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());

  QString infoOut;
  QString infoErr;
  QTextStream infoOutStream(&infoOut);
  QTextStream infoErrStream(&infoErr);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
  const QJsonObject initialProj = QJsonDocument::fromJson(infoOut.toUtf8()).object().value("project").toObject();
  const QJsonObject initialTarget = initialProj["outputSizeOptions"].toObject().value("targetSizeMM").toObject();
  BOOST_CHECK_CLOSE(initialTarget["width"].toDouble(), 0.0, 1e-6);
  BOOST_CHECK_CLOSE(initialTarget["height"].toDouble(), 0.0, 1e-6);
  BOOST_CHECK_EQUAL(initialProj["ocr"].toObject().value("pageLayout").toString().toStdString(), "auto");

  // applyToStartValues sets outputSizeOptions and pageDetection.boxMM on DefaultParams.
  const QByteArray patchJson = R"json({
    "schemaVersion": 1,
    "project": {
      "ocr": { "pageLayout": "single-block" },
      "pdf": { "colorQuality": 90 },
      "outputSizeOptions": { "maxEnlargePercent": 180 },
      "pageDetection": { "boxMM": { "width": 150.0, "height": 220.0 }, "tolerance": 0.2 }
    }
  })json";
  ProjectEditApplier::Document doc;
  QString parseErr;
  BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(patchJson, &doc, &parseErr), parseErr.toStdString());
  ProjectProfile startValues;
  ProjectEditApplier::applyToStartValues(doc, startValues);
  BOOST_CHECK_EQUAL(startValues.processingOptions.ocr.pageLayout, static_cast<int>(OcrEngine::SINGLE_BLOCK));
  BOOST_CHECK_EQUAL(startValues.processingOptions.pdf.colorQuality, 90);
  BOOST_CHECK_EQUAL(startValues.defaults.pageLayout.outputSizeOptions.maxEnlargePercent(), 180);
  BOOST_CHECK_CLOSE(startValues.defaults.selectContent.getPageDetectionBox().width(), 150.0, 1e-4);
  BOOST_CHECK_CLOSE(startValues.defaults.selectContent.getPageDetectionBox().height(), 220.0, 1e-4);
  BOOST_CHECK_CLOSE(startValues.defaults.selectContent.getPageDetectionTolerance(), 0.2, 1e-4);
}

BOOST_AUTO_TEST_CASE(test_export_formats_and_apply_export_formats_rejected) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString projectFile = createProject(dir, 300);
  BOOST_REQUIRE(!projectFile.isEmpty());
  const QByteArray originalBytes = Tests::readFile(projectFile);

  CommandLineRun::Options opts;
  opts.projectFile = projectFile;
  opts.lastStep = CommandLineRun::Options::EXPORT;
  opts.formats = QStringLiteral("pdf");
  opts.applyJson = QByteArray(R"json({
    "schemaVersion": 1,
    "project": { "exportFormats": ["txt"] }
  })json");

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                    CommandLineRun::USAGE_ERROR);
  BOOST_CHECK(err.contains(QStringLiteral("--export-formats")));
  BOOST_CHECK(err.contains(QStringLiteral("exportFormats")));
  // Project file and output folder remain completely untouched.
  BOOST_CHECK(Tests::readFile(projectFile) == originalBytes);
  BOOST_CHECK(QDir(dir.filePath("out")).entryList({QStringLiteral("*.tif")}, QDir::Files).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_apply_select_content_mode_disabled_and_page_rect_size_validation) {
  // 1. Parse validation: disabled + contentBox rejected, defaults mode "disabled" rejected,
  // edits[].selectContent.pageRectSize rejected, invalid pageRectSize rejected.
  {
    ProjectEditApplier::Document doc;
    QString err;
    const QByteArray disabledWithBox
        = R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"mode":"disabled","contentBox":{"x":0.1,"y":0.1,"w":0.8,"h":0.8}}}]})json";
    BOOST_CHECK(!ProjectEditApplier::parse(disabledWithBox, &doc, &err));
    BOOST_CHECK(err.contains(QStringLiteral("contentBox cannot be combined with mode \"disabled\"")));

    err.clear();
    const QByteArray editPageRectSize
        = R"json({"schemaVersion":1,"edits":[{"pages":"1","selectContent":{"pageRectSize":{"width":210,"height":297}}}]})json";
    BOOST_CHECK(!ProjectEditApplier::parse(editPageRectSize, &doc, &err));
    BOOST_CHECK(err.contains(QStringLiteral("pageRect")));
  }

  for (
      const QByteArray& badJson : {
          QByteArray(R"json({"schemaVersion":1,"defaults":{"selectContent":{"mode":"disabled"}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":0,"height":297}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":210,"height":0}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":-10,"height":297}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":100000,"height":297}}}})json"),
          QByteArray(R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":210}}}})json"),
          QByteArray(
              R"json({"schemaVersion":1,"defaults":{"selectContent":{"pageRectSize":{"width":210,"height":297,"extra":1}}}})json"),
      }) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!ProjectEditApplier::parse(badJson, &doc, &err), badJson.constData());
    BOOST_CHECK(!err.isEmpty());
  }

  // 2. Apply edits[].selectContent.mode = "disabled" to a page that previously had a contentBox.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

  {
    CommandLineRun::Options opts;
    opts.inputFolder = inputDir;
    opts.profile = QStringLiteral("Default");
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [
        {
          "pages": "1",
          "selectContent": { "mode": "manual", "contentBox": { "x": 0.1, "y": 0.1, "w": 0.8, "h": 0.8 } }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_REQUIRE_EQUAL(CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)),
                        CommandLineRun::SUCCESS);
  }

  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
  for (const CommandLineRun::Options::LastStep step :
       {CommandLineRun::Options::DESKEW, CommandLineRun::Options::MARGINS}) {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = step;
    opts.applyJson = R"json({
      "schemaVersion": 1,
      "edits": [
        {
          "pages": "1",
          "selectContent": { "mode": "disabled" }
        }
      ]
    })json";
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());

    QString infoOut;
    QString infoErr;
    QTextStream infoOutStream(&infoOut);
    QTextStream infoErrStream(&infoErr);
    BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
    const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();
    const QJsonArray pages = info["pages"].toArray();
    BOOST_REQUIRE_EQUAL(pages.size(), 1);
    const QJsonObject sc = pages[0].toObject().value("selectContent").toObject();
    BOOST_CHECK_EQUAL(sc["mode"].toString().toStdString(), "disabled");
    BOOST_CHECK(!sc.contains(QStringLiteral("contentBox")));
  }
}

BOOST_AUTO_TEST_CASE(test_apply_non_mm_profile_unit_conversion) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString inputDir = dir.filePath("book");
  const QString profilesDir = dir.filePath("profiles");
  BOOST_REQUIRE(QDir().mkpath(inputDir));
  BOOST_REQUIRE(QDir().mkpath(profilesDir));
  BOOST_REQUIRE(!Tests::saveTextPageScan(inputDir + QStringLiteral("/p1.png"), 300).imageInfo().empty());

  ProjectProfile cmProfile;
  cmProfile.defaults = DefaultParams().inUnits(CENTIMETRES);
  BOOST_REQUIRE(cmProfile.defaults.units == CENTIMETRES);
  BOOST_REQUIRE(DefaultParamsProfileManager(profilesDir).writeProfile(cmProfile, QStringLiteral("cm_profile")));
  const QString profilePath = profilesDir + QStringLiteral("/cm_profile.stp");

  const QByteArray applyJson = R"json({
    "schemaVersion": 1,
    "project": {
      "outputSizeOptions": {
        "ownTargetSize": true,
        "targetSizeMM": { "width": 150.0, "height": 220.0 }
      },
      "pageDetection": {
        "boxMM": { "width": 140.0, "height": 210.0 }
      }
    },
    "defaults": {
      "selectContent": {
        "pageRectSize": { "width": 190.0, "height": 270.0 }
      },
      "margins": {
        "top": 15.0,
        "bottom": 20.0,
        "left": 10.0,
        "right": 25.0
      }
    }
  })json";

  // 1. Direct check on applyToStartValues with CENTIMETRES and INCHES profiles.
  {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_REQUIRE_MESSAGE(ProjectEditApplier::parse(applyJson, &doc, &err), err.toStdString());

    ProjectProfile startCm;
    startCm.defaults = DefaultParams().inUnits(CENTIMETRES);
    ProjectEditApplier::applyToStartValues(doc, startCm);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.hardMargins.top(), 1.5, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.hardMargins.bottom(), 2.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.hardMargins.left(), 1.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.hardMargins.right(), 2.5, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.outputSizeOptions.targetSizeMM().width(), 15.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.pageLayout.outputSizeOptions.targetSizeMM().height(), 22.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.selectContent.pageRectSize.width(), 19.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.selectContent.pageRectSize.height(), 27.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.selectContent.getPageDetectionBox().width(), 14.0, 1e-4);
    BOOST_CHECK_CLOSE(startCm.defaults.selectContent.getPageDetectionBox().height(), 21.0, 1e-4);

    ProjectProfile startIn;
    startIn.defaults = DefaultParams().inUnits(INCHES);
    ProjectEditApplier::applyToStartValues(doc, startIn);
    BOOST_CHECK_CLOSE(startIn.defaults.pageLayout.hardMargins.left(), 10.0 / 25.4, 1e-4);
    BOOST_CHECK_CLOSE(startIn.defaults.pageLayout.outputSizeOptions.targetSizeMM().width(), 150.0 / 25.4, 1e-4);
    BOOST_CHECK_CLOSE(startIn.defaults.selectContent.pageRectSize.width(), 190.0 / 25.4, 1e-4);
  }

  // 2. End-to-end folder run with cm_profile.stp + --project-info returns mm everywhere.
  CommandLineRun::Options opts;
  opts.inputFolder = inputDir;
  opts.profile = profilePath;
  opts.lastStep = CommandLineRun::Options::MARGINS;
  opts.applyJson = applyJson;

  QString out;
  QString err;
  QTextStream outStream(&out);
  QTextStream errStream(&err);
  BOOST_CHECK_MESSAGE(
      CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
      err.toStdString());

  const QString projectFile = inputDir + QStringLiteral("/book.ScanTailor");
  QString infoOut;
  QString infoErr;
  QTextStream infoOutStream(&infoOut);
  QTextStream infoErrStream(&infoErr);
  BOOST_CHECK_EQUAL(CommandLineRun::projectInfo(projectFile, infoOutStream, infoErrStream), CommandLineRun::SUCCESS);
  const QJsonObject info = QJsonDocument::fromJson(infoOut.toUtf8()).object();

  const QJsonObject oso = info["project"].toObject().value("outputSizeOptions").toObject();
  BOOST_CHECK_CLOSE(oso["targetSizeMM"].toObject().value("width").toDouble(), 150.0, 1e-4);
  BOOST_CHECK_CLOSE(oso["targetSizeMM"].toObject().value("height").toDouble(), 220.0, 1e-4);

  const QJsonObject pd = info["project"].toObject().value("pageDetection").toObject();
  BOOST_CHECK_CLOSE(pd["boxMM"].toObject().value("width").toDouble(), 140.0, 1e-4);
  BOOST_CHECK_CLOSE(pd["boxMM"].toObject().value("height").toDouble(), 210.0, 1e-4);

  const QJsonObject def = info["defaults"].toObject();
  const QJsonObject defPageRectSize = def["selectContent"].toObject().value("pageRectSize").toObject();
  BOOST_CHECK_CLOSE(defPageRectSize["width"].toDouble(), 190.0, 1e-4);
  BOOST_CHECK_CLOSE(defPageRectSize["height"].toDouble(), 270.0, 1e-4);

  const QJsonObject defMargins = def["margins"].toObject();
  BOOST_CHECK_CLOSE(defMargins["top"].toDouble(), 15.0, 1e-4);
  BOOST_CHECK_CLOSE(defMargins["bottom"].toDouble(), 20.0, 1e-4);
  BOOST_CHECK_CLOSE(defMargins["left"].toDouble(), 10.0, 1e-4);
  BOOST_CHECK_CLOSE(defMargins["right"].toDouble(), 25.0, 1e-4);

  const QJsonObject pageMargins = info["pages"].toArray()[0].toObject().value("margins").toObject();
  BOOST_CHECK_CLOSE(pageMargins["top"].toDouble(), 15.0, 1e-4);
  BOOST_CHECK_CLOSE(pageMargins["bottom"].toDouble(), 20.0, 1e-4);
  BOOST_CHECK_CLOSE(pageMargins["left"].toDouble(), 10.0, 1e-4);
  BOOST_CHECK_CLOSE(pageMargins["right"].toDouble(), 25.0, 1e-4);
}

BOOST_AUTO_TEST_CASE(test_apply_layout_direction_renames_output_files) {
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

  // Initial LTR run creates book_1L.tif and book_2R.tif.
  {
    QString out;
    QString err;
    BOOST_CHECK_EQUAL(run(projectFile, &out, &err), CommandLineRun::SUCCESS);
  }
  const QString ltrLeft = outDir + QStringLiteral("/book_1L.tif");
  const QString ltrRight = outDir + QStringLiteral("/book_2R.tif");
  const QString rtlLeft = outDir + QStringLiteral("/book_2L.tif");
  const QString rtlRight = outDir + QStringLiteral("/book_1R.tif");
  BOOST_REQUIRE(QFileInfo::exists(ltrLeft));
  BOOST_REQUIRE(QFileInfo::exists(ltrRight));
  const QByteArray leftBytes = Tests::readFile(ltrLeft);
  const QByteArray rightBytes = Tests::readFile(ltrRight);

  // Under --no-save, changing layoutDirection to RTL must NOT rename existing output files.
  {
    const QString probeOut = dir.filePath(QStringLiteral("probe_out"));
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.saveProject = false;
    opts.outputFolder = probeOut;
    opts.lastStep = CommandLineRun::Options::OUTPUT;
    opts.applyJson = QByteArray(R"json({
      "schemaVersion": 1,
      "project": { "layoutDirection": "RTL" }
    })json");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    BOOST_CHECK(QFileInfo::exists(ltrLeft));
    BOOST_CHECK(QFileInfo::exists(ltrRight));
    BOOST_CHECK(!QFileInfo::exists(rtlLeft));
    BOOST_CHECK(!QFileInfo::exists(rtlRight));
    BOOST_CHECK(QFileInfo::exists(probeOut + QStringLiteral("/book_2L.tif")));
    BOOST_CHECK(QFileInfo::exists(probeOut + QStringLiteral("/book_1R.tif")));
  }

  // When saving (even stopping at margins before Output), changing LTR -> RTL renames _1L/_2R to _2L/_1R.
  {
    CommandLineRun::Options opts;
    opts.projectFile = projectFile;
    opts.lastStep = CommandLineRun::Options::MARGINS;
    opts.applyJson = QByteArray(R"json({
      "schemaVersion": 1,
      "project": { "layoutDirection": "RTL" }
    })json");
    QString out;
    QString err;
    QTextStream outStream(&out);
    QTextStream errStream(&err);
    BOOST_CHECK_MESSAGE(
        CommandLineRun::run(opts, outStream, errStream, std::atomic<bool>(false)) == CommandLineRun::SUCCESS,
        err.toStdString());
    BOOST_CHECK(!QFileInfo::exists(ltrLeft));
    BOOST_CHECK(!QFileInfo::exists(ltrRight));
    BOOST_CHECK(QFileInfo::exists(rtlLeft));
    BOOST_CHECK(QFileInfo::exists(rtlRight));
    BOOST_CHECK(Tests::readFile(rtlLeft) == leftBytes);
    BOOST_CHECK(Tests::readFile(rtlRight) == rightBytes);

    const ProjectReader::FileResult saved = ProjectReader::readFile(projectFile);
    BOOST_REQUIRE(saved.reader);
    BOOST_CHECK(saved.reader->pages()->layoutDirection() == Qt::RightToLeft);
  }
}

BOOST_AUTO_TEST_CASE(apply_despeckle_validation_accepts_grid_and_names_and_rejects_invalid_values) {
  const auto parseOne
      = [](const QString& key, const QString& jsonValue, ProjectEditApplier::Document* doc, QString* error) {
          const QByteArray payload
              = QStringLiteral(R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"%1":%2}}]})json")
                    .arg(key, jsonValue)
                    .toUtf8();
          return ProjectEditApplier::parse(payload, doc, error);
        };

  for (const auto& [jsonValue, expected] : std::vector<std::pair<QString, double>>{
           {QStringLiteral("0"), 0.0},
           {QStringLiteral("0.0"), 0.0},
           {QStringLiteral("0.5"), 0.5},
           {QStringLiteral("0.6"), 0.6},
           {QStringLiteral("1.0"), 1.0},
           {QStringLiteral("2.0"), 2.0},
           {QStringLiteral("3.0"), 3.0},
           {QStringLiteral("3.1"), 3.1},
           {QStringLiteral("3.5"), 3.5},
           {QStringLiteral("\"off\""), 0.0},
           {QStringLiteral("\" Off \""), 0.0},
           {QStringLiteral("\"cautious\""), 1.0},
           {QStringLiteral("\"CAUTIOUS\""), 1.0},
           {QStringLiteral("\"normal\""), 2.0},
           {QStringLiteral("\" Normal \""), 2.0},
           {QStringLiteral("\"aggressive\""), 3.0},
           {QStringLiteral("\" AGGRESSIVE \""), 3.0},
       }) {
    for (const QString& key : {QStringLiteral("despeckle"), QStringLiteral("despeckleLevel")}) {
      ProjectEditApplier::Document doc;
      QString err;
      BOOST_REQUIRE_MESSAGE(parseOne(key, jsonValue, &doc, &err), err.toStdString());
      BOOST_REQUIRE_EQUAL(doc.edits.size(), 1u);
      BOOST_REQUIRE(doc.edits[0].patches.output.has_value());
      output::OutputOptions options;
      doc.edits[0].patches.output->applyTo(options);
      BOOST_CHECK_EQUAL(options.despeckleLevel, expected);
    }
  }

  for (const QString& outOfRange : {QStringLiteral("-0.1"), QStringLiteral("0.1"), QStringLiteral("0.4"),
                                    QStringLiteral("3.55"), QStringLiteral("3.6"), QStringLiteral("10.0")}) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!parseOne(QStringLiteral("despeckle"), outOfRange, &doc, &err), outOfRange.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("out of range")), err.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("0, 0.5..3.5 in 0.1 steps, or off/cautious/normal/aggressive")),
                        err.toStdString());
  }

  for (const QString& badStep : {QStringLiteral("0.55"), QStringLiteral("1.25"), QStringLiteral("3.45")}) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!parseOne(QStringLiteral("despeckleLevel"), badStep, &doc, &err), badStep.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("Invalid despeckle step")), err.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("0, 0.5..3.5 in 0.1 steps, or off/cautious/normal/aggressive")),
                        err.toStdString());
  }

  for (const QString& badTypeOrName : {QStringLiteral("\"strong\""), QStringLiteral("true"), QStringLiteral("null")}) {
    ProjectEditApplier::Document doc;
    QString err;
    BOOST_CHECK_MESSAGE(!parseOne(QStringLiteral("despeckle"), badTypeOrName, &doc, &err), badTypeOrName.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("Invalid despeckle value")), err.toStdString());
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("0, 0.5..3.5 in 0.1 steps, or off/cautious/normal/aggressive")),
                        err.toStdString());
  }

  {
    ProjectEditApplier::Document doc;
    QString err;
    const QByteArray bothKeys
        = R"json({"schemaVersion":1,"edits":[{"pages":"1","output":{"despeckle":"normal","despeckleLevel":2.0}}]})json";
    BOOST_CHECK(!ProjectEditApplier::parse(bothKeys, &doc, &err));
    BOOST_CHECK_MESSAGE(err.contains(QStringLiteral("either despeckle or despeckleLevel")), err.toStdString());
  }
}

BOOST_AUTO_TEST_SUITE_END()
