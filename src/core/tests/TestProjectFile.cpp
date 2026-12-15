// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <DefaultParams.h>
#include <DefaultParamsProfileManager.h>
#include <FileNameDisambiguator.h>
#include <ImageFileInfo.h>
#include <ImageInfo.h>
#include <ImageSettings.h>
#include <OrthogonalRotation.h>
#include <OutputFileNameGenerator.h>
#include <PageInfo.h>
#include <PageSequence.h>
#include <ProjectPages.h>
#include <ProjectReader.h>
#include <ProjectWriter.h>
#include <StageSequence.h>
#include <filters/deskew/Params.h>
#include <filters/output/DewarpingOptions.h>
#include <filters/output/Filter.h>
#include <filters/output/Params.h>
#include <filters/output/Settings.h>
#include <filters/select_content/Filter.h>
#include <filters/select_content/Settings.h>
#include <version.h>

#include <QBuffer>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <limits>
#include <list>
#include <memory>
#include <utility>
#include <vector>

namespace {
QDomDocument readDocument(const QString& filePath) {
  QDomDocument doc;
  QFile file(filePath);
  if (file.open(QIODevice::ReadOnly)) {
    doc.setContent(&file);
  }
  return doc;
}

QDomDocument parse(const QString& xml) {
  QDomDocument doc;
  doc.setContent(xml);
  return doc;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(ProjectFileTestSuite)

BOOST_AUTO_TEST_CASE(test_empty_project_keeps_input_dir) {
  QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  const QDir root(tempDir.path());
  BOOST_REQUIRE(root.mkdir("Buch"));
  const QString inputDir = root.absoluteFilePath("Buch");
  const QString projectFile = QDir(inputDir).absoluteFilePath("Buch.ScanTailor");

  auto pages = std::make_shared<ProjectPages>();
  const OutputFileNameGenerator outGen(std::make_shared<FileNameDisambiguator>(),
                                       QDir(inputDir).absoluteFilePath("out"), Qt::LeftToRight);
  const ProjectWriter writer(pages, SelectedPage(), outGen, inputDir);
  BOOST_REQUIRE(writer.write(projectFile, {}, ProcessingOptions(), DefaultParams()));

  const ProjectReader reader(readDocument(projectFile), projectFile);
  BOOST_REQUIRE(reader.success());
  BOOST_CHECK_EQUAL(reader.pages()->numImages(), 0);
  BOOST_CHECK(reader.outputDirectory() == QDir(inputDir).absoluteFilePath("out"));
  BOOST_REQUIRE_EQUAL(reader.directories().size(), 1u);
  BOOST_CHECK(QDir(reader.directories().front()) == QDir(inputDir));
  // The folder of the project file is stored as "."; the path must not end in "/." then,
  // because image paths are compared as text (e.g. after the Fix DPI dialog).
  BOOST_CHECK(reader.directories().front() == inputDir);
}

// A folder whose name merely starts with two dots is inside the project folder, not above it.
BOOST_AUTO_TEST_CASE(test_folder_starting_with_dots_is_stored_relative) {
  QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  const QDir root(tempDir.path());
  BOOST_REQUIRE(root.mkdir("..scans"));
  const QString projectFile = root.absoluteFilePath("Buch.ScanTailor");

  auto pages = std::make_shared<ProjectPages>();
  const OutputFileNameGenerator outGen(std::make_shared<FileNameDisambiguator>(), root.absoluteFilePath("..out"),
                                       Qt::LeftToRight);
  BOOST_REQUIRE(ProjectWriter(pages, SelectedPage(), outGen, root.absoluteFilePath("..scans"))
                    .write(projectFile, {}, ProcessingOptions(), DefaultParams()));

  const QDomDocument doc = readDocument(projectFile);
  BOOST_CHECK(doc.documentElement().attribute("outputDirectory") == "..out");
  const QDomElement dirEl = doc.documentElement().firstChildElement("directories").firstChildElement("directory");
  BOOST_CHECK(dirEl.attribute("path") == "..scans");
}

// A compression code the writer does not know would make every output page fail without a hint.
BOOST_AUTO_TEST_CASE(test_unknown_tiff_compression_falls_back) {
  ProcessingOptions fallback;
  fallback.tiffCompression = {COMPRESSION_LZW, COMPRESSION_DEFLATE, 70, COMPRESSION_LZW};

  const QDomDocument unknown = parse("<processing><tiff bw=\"12345\" color=\"12345\" palette=\"12345\"/></processing>");
  const ProcessingOptions read(unknown.documentElement(), fallback);
  BOOST_CHECK_EQUAL(read.tiffCompression.bw, COMPRESSION_LZW);
  BOOST_CHECK_EQUAL(read.tiffCompression.color, COMPRESSION_DEFLATE);
  BOOST_CHECK_EQUAL(read.tiffCompression.palette, COMPRESSION_LZW);

  // Known codes that do not fit the kind of image: G4 is for black and white only, JPEG can't store a palette.
  const QDomDocument misplaced = parse("<processing><tiff bw=\"7\" color=\"4\" palette=\"7\"/></processing>");
  const ProcessingOptions readMisplaced(misplaced.documentElement(), fallback);
  BOOST_CHECK_EQUAL(readMisplaced.tiffCompression.bw, COMPRESSION_LZW);
  BOOST_CHECK_EQUAL(readMisplaced.tiffCompression.color, COMPRESSION_DEFLATE);
  BOOST_CHECK_EQUAL(readMisplaced.tiffCompression.palette, COMPRESSION_LZW);

  const QDomDocument valid = parse("<processing><tiff bw=\"4\" color=\"7\" palette=\"5\"/></processing>");
  const ProcessingOptions readValid(valid.documentElement(), fallback);
  BOOST_CHECK_EQUAL(readValid.tiffCompression.bw, COMPRESSION_CCITTFAX4);
  BOOST_CHECK_EQUAL(readValid.tiffCompression.color, COMPRESSION_JPEG);
  BOOST_CHECK_EQUAL(readValid.tiffCompression.palette, COMPRESSION_LZW);
}

BOOST_AUTO_TEST_CASE(test_invalid_pdf_compression_falls_back) {
  ProcessingOptions fallback;
  fallback.pdf.colorCompression = PdfCompression::DEFLATE;
  fallback.pdf.paletteCompression = PdfCompression::JPEG2000;
  fallback.pdf.bitonalCompression = PdfCompression::CCITT_G4;

  // Misplaced codes across categories (JBIG2/CCITT_G4 for color/palette, JPEG for bitonal).
  const QDomDocument misplaced = parse(
      "<processing><pdf colorCompression=\"5\" paletteCompression=\"4\" bitonalCompression=\"2\"/></processing>");
  const ProcessingOptions readMisplaced(misplaced.documentElement(), fallback);
  BOOST_CHECK(readMisplaced.pdf.colorCompression == PdfCompression::DEFLATE);
  BOOST_CHECK(readMisplaced.pdf.paletteCompression == PdfCompression::JPEG2000);
  BOOST_CHECK(readMisplaced.pdf.bitonalCompression == PdfCompression::CCITT_G4);

  // Out-of-range codes fall back rather than clamping into enum values.
  const QDomDocument outOfRange = parse(
      "<processing><pdf colorCompression=\"-1\" paletteCompression=\"99\" bitonalCompression=\"99\"/></processing>");
  const ProcessingOptions readOutOfRange(outOfRange.documentElement(), fallback);
  BOOST_CHECK(readOutOfRange.pdf.colorCompression == PdfCompression::DEFLATE);
  BOOST_CHECK(readOutOfRange.pdf.paletteCompression == PdfCompression::JPEG2000);
  BOOST_CHECK(readOutOfRange.pdf.bitonalCompression == PdfCompression::CCITT_G4);

  const QDomDocument valid = parse(
      "<processing><pdf colorCompression=\"3\" paletteCompression=\"1\" bitonalCompression=\"5\"/></processing>");
  const ProcessingOptions readValid(valid.documentElement(), fallback);
  BOOST_CHECK(readValid.pdf.colorCompression == PdfCompression::JPEG2000);
  BOOST_CHECK(readValid.pdf.paletteCompression == PdfCompression::DEFLATE);
  BOOST_CHECK(readValid.pdf.bitonalCompression == PdfCompression::JBIG2);
}

BOOST_AUTO_TEST_CASE(test_processing_options_are_stored_in_the_project) {
  QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  const QString projectFile = QDir(tempDir.path()).absoluteFilePath("Buch.ScanTailor");

  ProcessingOptions options;
  options.tiffCompression = {COMPRESSION_LZW, COMPRESSION_JPEG, 70, COMPRESSION_DEFLATE};
  options.blackOnWhiteDetection = false;
  options.blackOnWhiteAtOutput = false;
  options.pdf.colorCompression = PdfCompression::JPEG2000;
  options.pdf.colorQuality = 60;
  options.pdf.backgroundScale = 3;
  options.pdf.paletteCompression = PdfCompression::NONE;
  options.pdf.paletteQuality = 50;
  options.pdf.bitonalCompression = PdfCompression::CCITT_G4;
  options.pdf.pdfA = false;
  options.pdf.textLayer = false;
  options.ocr.languages = QStringList{"fra", "lat"};
  options.ocr.pageLayout = 2;

  auto pages = std::make_shared<ProjectPages>();
  const OutputFileNameGenerator outGen(std::make_shared<FileNameDisambiguator>(), tempDir.path(), Qt::LeftToRight);
  BOOST_REQUIRE(
      ProjectWriter(pages, SelectedPage(), outGen, tempDir.path()).write(projectFile, {}, options, DefaultParams()));

  const QDomDocument doc = readDocument(projectFile);
  BOOST_CHECK(doc.elementsByTagName("color-detection").isEmpty());

  const ProjectReader reader(doc, projectFile);
  BOOST_REQUIRE(reader.success());
  // The fallback must not show through.
  const ProcessingOptions read = reader.readProcessingOptions(ProcessingOptions());
  BOOST_CHECK_EQUAL(read.tiffCompression.bw, COMPRESSION_LZW);
  BOOST_CHECK_EQUAL(read.tiffCompression.color, COMPRESSION_JPEG);
  BOOST_CHECK_EQUAL(read.tiffCompression.jpegQuality, 70);
  BOOST_CHECK_EQUAL(read.tiffCompression.palette, COMPRESSION_DEFLATE);
  BOOST_CHECK(!read.blackOnWhiteDetection);
  BOOST_CHECK(!read.blackOnWhiteAtOutput);
  BOOST_CHECK(read.pdf.colorCompression == PdfCompression::JPEG2000);
  BOOST_CHECK_EQUAL(read.pdf.colorQuality, 60);
  BOOST_CHECK_EQUAL(read.pdf.backgroundScale, 3);
  BOOST_CHECK(read.pdf.paletteCompression == PdfCompression::NONE);
  BOOST_CHECK_EQUAL(read.pdf.paletteQuality, 50);
  BOOST_CHECK(read.pdf.bitonalCompression == PdfCompression::CCITT_G4);
  BOOST_CHECK(!read.pdf.pdfA);
  BOOST_CHECK(!read.pdf.textLayer);
  BOOST_CHECK(read.ocr.languages == (QStringList{"fra", "lat"}));
  BOOST_CHECK_EQUAL(read.ocr.pageLayout, 2);
}

BOOST_AUTO_TEST_CASE(test_formats_and_text_layer_are_read_back) {
  ProcessingOptions::Formats oneOfEach;
  oneOfEach.pdf = false;
  oneOfEach.txt = true;
  oneOfEach.hocr = false;
  oneOfEach.alto = true;
  ProcessingOptions::Formats theOthers;
  theOthers.pdf = true;
  theOthers.txt = false;
  theOthers.hocr = true;
  theOthers.alto = false;

  for (const ProcessingOptions::Formats& formats : {oneOfEach, theOthers}) {
    for (const bool textLayer : {false, true}) {
      ProcessingOptions options;
      options.formats = formats;
      options.pdf.textLayer = textLayer;

      // The fallback holds the opposite values, so it can't show through.
      ProcessingOptions fallback;
      fallback.formats = (formats == oneOfEach) ? theOthers : oneOfEach;
      fallback.pdf.textLayer = !textLayer;

      QDomDocument doc;
      const ProcessingOptions read(options.toXml(doc, "processing-options"), fallback);
      BOOST_CHECK(read.formats == formats);
      BOOST_CHECK_EQUAL(read.pdf.textLayer, textLayer);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_new_files_store_the_text_layer_only_with_the_pdf) {
  QDomDocument doc;
  const QDomElement el = ProcessingOptions().toXml(doc, "processing-options");
  const QDomElement ocrEl = el.namedItem("ocr").toElement();
  BOOST_CHECK(!ocrEl.hasAttribute("enabled"));
  BOOST_CHECK(ocrEl.hasAttribute("languages"));
  BOOST_CHECK(ocrEl.hasAttribute("pageLayout"));
  BOOST_CHECK(el.namedItem("pdf").toElement().hasAttribute("textLayer"));
  BOOST_CHECK(!el.namedItem("formats").isNull());
}

BOOST_AUTO_TEST_CASE(test_text_layer_of_older_versions_is_read) {
  const auto textLayerOf = [](const char* children, const bool fallbackValue) {
    const QDomDocument doc
        = parse(QStringLiteral("<processing-options>%1</processing-options>").arg(QString::fromLatin1(children)));
    ProcessingOptions fallback;
    fallback.pdf.textLayer = fallbackValue;
    return ProcessingOptions(doc.documentElement(), fallback).pdf.textLayer;
  };

  // As written by version 1.0.x.
  BOOST_CHECK(!textLayerOf("<pdf pdfA=\"1\"/><ocr enabled=\"0\" languages=\"deu\"/>", true));
  BOOST_CHECK(textLayerOf("<pdf pdfA=\"1\"/><ocr enabled=\"1\" languages=\"deu\"/>", false));
  // The new attribute wins.
  BOOST_CHECK(textLayerOf("<pdf textLayer=\"1\"/><ocr enabled=\"0\"/>", false));
  BOOST_CHECK(!textLayerOf("<pdf textLayer=\"0\"/><ocr enabled=\"1\"/>", true));
  // Neither of them.
  BOOST_CHECK(textLayerOf("", true));
  BOOST_CHECK(!textLayerOf("", false));
}

BOOST_AUTO_TEST_CASE(test_projects_without_formats_element_keep_fallback_formats) {
  const QDomDocument doc = parse(QStringLiteral(
      "<processing-options><pdf pdfA=\"1\"/><ocr enabled=\"1\" languages=\"deu\"/></processing-options>"));

  // Default fallback has only PDF enabled.
  const ProcessingOptions defaultFallback;
  const ProcessingOptions fromDefault(doc.documentElement(), defaultFallback);
  BOOST_CHECK(fromDefault.formats == defaultFallback.formats);

  // Without a <formats> element, custom fallback formats stay preserved.
  ProcessingOptions altoFallback;
  altoFallback.formats.pdf = false;
  altoFallback.formats.alto = true;
  BOOST_CHECK(ProcessingOptions(doc.documentElement(), altoFallback).formats == altoFallback.formats);

  ProcessingOptions textHocrFallback;
  textHocrFallback.formats.pdf = false;
  textHocrFallback.formats.txt = true;
  textHocrFallback.formats.hocr = true;
  BOOST_CHECK(ProcessingOptions(doc.documentElement(), textHocrFallback).formats == textHocrFallback.formats);

  // An explicit <formats> element overrides the fallback.
  const QDomDocument withFormats = parse(
      QStringLiteral("<processing-options><formats pdf=\"0\" txt=\"1\"/><pdf pdfA=\"1\"/></processing-options>"));
  ProcessingOptions::Formats expectedOverride;
  expectedOverride.pdf = false;
  expectedOverride.txt = true;
  BOOST_CHECK(ProcessingOptions(withFormats.documentElement(), defaultFallback).formats == expectedOverride);
}

BOOST_AUTO_TEST_CASE(test_profiles_store_formats_and_read_older_versions) {
  ProcessingOptions options;
  options.formats.pdf = false;
  options.formats.hocr = true;
  options.pdf.textLayer = false;
  DefaultParams profile;
  profile.setProcessingOptions(options);
  QDomDocument doc;
  const DefaultParams read(profile.toXml(doc, "profile"));
  BOOST_CHECK(read.getProcessingOptions().formats == options.formats);
  BOOST_CHECK(!read.getProcessingOptions().pdf.textLayer);

  // A profile of version 1.0.x.
  const QDomDocument oldDoc
      = parse(QStringLiteral("<profile><processing-options><ocr enabled=\"0\"/></processing-options></profile>"));
  const DefaultParams oldProfile(oldDoc.documentElement());
  BOOST_CHECK(!oldProfile.getProcessingOptions().pdf.textLayer);
  BOOST_CHECK(oldProfile.getProcessingOptions().formats == ProcessingOptions::Formats());
}

BOOST_AUTO_TEST_CASE(test_text_recognition_is_needed_if_a_format_uses_the_text) {
  ProcessingOptions options;
  options.formats.pdf = false;
  options.pdf.textLayer = true;
  BOOST_CHECK(!options.needsTextRecognition());  // Nothing chosen; the text layer belongs to the PDF.

  options.formats.pdf = true;
  BOOST_CHECK(options.needsTextRecognition());
  options.pdf.textLayer = false;
  BOOST_CHECK(!options.needsTextRecognition());

  options.formats.txt = true;
  BOOST_CHECK(options.needsTextRecognition());
  options.formats.txt = false;
  options.formats.hocr = true;
  BOOST_CHECK(options.needsTextRecognition());
  options.formats.hocr = false;
  options.formats.alto = true;
  BOOST_CHECK(options.needsTextRecognition());
}

BOOST_AUTO_TEST_CASE(test_start_values_are_stored_in_the_project) {
  QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  const QString projectFile = QDir(tempDir.path()).absoluteFilePath("Buch.ScanTailor");

  DefaultParams startValues;
  DefaultParams::DeskewParams deskewParams;
  deskewParams.setAutoOblique(true);
  startValues.setDeskewParams(deskewParams);
  DefaultParams::PageSplitParams pageSplitParams;
  pageSplitParams.setPageOrder(Qt::RightToLeft);
  startValues.setPageSplitParams(pageSplitParams);
  DefaultParams::SelectContentParams selectContentParams;
  selectContentParams.setDetectionOptions(select_content::DetectionOptions(80, 20, true));
  startValues.setSelectContentParams(selectContentParams);

  auto pages = std::make_shared<ProjectPages>();
  const OutputFileNameGenerator outGen(std::make_shared<FileNameDisambiguator>(), tempDir.path(), Qt::LeftToRight);
  BOOST_REQUIRE(ProjectWriter(pages, SelectedPage(), outGen, tempDir.path())
                    .write(projectFile, {}, ProcessingOptions(), startValues));

  const QDomDocument doc = readDocument(projectFile);
  // The processing options are stored once, for the project.
  BOOST_CHECK(doc.documentElement().namedItem("default-params").namedItem("processing-options").isNull());
  const ProjectReader reader(doc, projectFile);
  const std::unique_ptr<DefaultParams> read = reader.readDefaultParams();
  BOOST_REQUIRE(read);
  BOOST_CHECK(read->getDeskewParams().isAutoOblique());
  BOOST_CHECK(read->getPageSplitParams().getPageOrder() == Qt::RightToLeft);
  BOOST_CHECK(read->getSelectContentParams().getDetectionOptions() == select_content::DetectionOptions(80, 20, true));

  // Projects from before have none; they take the active profile.
  BOOST_CHECK(!ProjectReader(parse(QStringLiteral("<project version=\"10\"/>"))).readDefaultParams());
}

BOOST_AUTO_TEST_CASE(test_projects_without_processing_options_take_the_fallback) {
  // As a project of ScanTailor Advanced or from before these settings were stored.
  const QDomDocument doc = parse(QStringLiteral("<project version=\"10\"/>"));
  const ProjectReader reader(doc);

  ProcessingOptions fallback;
  fallback.tiffCompression.color = COMPRESSION_JPEG;
  fallback.blackOnWhiteAtOutput = false;
  fallback.ocr.languages = QStringList{"ita"};
  const ProcessingOptions read = reader.readProcessingOptions(fallback);
  BOOST_CHECK_EQUAL(read.tiffCompression.color, COMPRESSION_JPEG);
  BOOST_CHECK(!read.blackOnWhiteAtOutput);
  BOOST_CHECK(read.ocr.languages == QStringList{"ita"});

  // Old project files containing <color-detection> must still load without error.
  const QDomDocument legacyDoc
      = parse(QStringLiteral("<project version=\"10\">"
                             "<processing-options>"
                             "<color-detection minColor=\"7\" pictureZones=\"1\" minPicture=\"12\"/>"
                             "<black-on-white detection=\"0\" output=\"1\"/>"
                             "</processing-options>"
                             "</project>"));
  const ProjectReader legacyReader(legacyDoc);
  const ProcessingOptions legacyRead = legacyReader.readProcessingOptions(ProcessingOptions());
  BOOST_CHECK(!legacyRead.blackOnWhiteDetection);
  BOOST_CHECK(legacyRead.blackOnWhiteAtOutput);
}

BOOST_AUTO_TEST_CASE(test_metadata_update_keeps_pages_of_multi_page_files) {
  const QString multiPage = QDir(QDir::tempPath()).absoluteFilePath("multi.tif");
  const QString singlePage = QDir(QDir::tempPath()).absoluteFilePath("single.png");
  const ImageMetadata metadata(QSize(2000, 3000), Dpi(300, 300));
  // Pages of a multi-page file count from 1, a single-page file has 0.
  ProjectPages pages({ImageInfo(ImageId(multiPage, 1), metadata, 1, false, false),
                      ImageInfo(ImageId(multiPage, 2), metadata, 1, false, false),
                      ImageInfo(ImageId(multiPage, 3), metadata, 1, false, false),
                      ImageInfo(ImageId(singlePage, 0), metadata, 1, false, false)},
                     Qt::LeftToRight);

  // As the Fix DPI dialog does: change the second page of the multi-page file.
  std::vector<ImageFileInfo> files = pages.toImageFileInfo();
  BOOST_REQUIRE_EQUAL(files.size(), 2u);
  BOOST_REQUIRE_EQUAL(files[0].imageInfo().size(), 3u);
  files[0].imageInfo()[1] = ImageMetadata(QSize(2000, 3000), Dpi(600, 600));
  pages.updateMetadataFrom(files);

  for (const PageInfo& page : pages.toPageSequence(IMAGE_VIEW)) {
    const bool changed = (page.imageId() == ImageId(multiPage, 2));
    BOOST_CHECK_EQUAL(page.metadata().dpi().horizontal(), changed ? 600 : 300);
  }
}

BOOST_AUTO_TEST_CASE(test_empty_project_without_input_dir) {
  const ProjectReader reader(
      parse("<project version=\"4\" outputDirectory=\"/out\"><directories/><files/><images/><pages/></project>"));
  BOOST_REQUIRE(reader.success());
  BOOST_CHECK_EQUAL(reader.pages()->numImages(), 0);
  BOOST_CHECK(reader.directories().empty());
}

BOOST_AUTO_TEST_CASE(test_unreadable_images_are_an_error) {
  // The image refers to a file that is not listed, so it can't be read.
  const ProjectReader reader(
      parse("<project version=\"4\" outputDirectory=\"/out\"><directories/><files/>"
            "<images><image id=\"3\" subPages=\"1\" fileId=\"2\" fileImage=\"0\"/></images><pages/></project>"));
  BOOST_CHECK(!reader.success());
}

namespace {
// Writes \p content into a file in \p dir and reads it as a project file.
ProjectReader::FileResult readProjectText(const QDir& dir, const QByteArray& content) {
  const QString path = dir.absoluteFilePath("Buch.ScanTailor");
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || (file.write(content) != content.size())) {
    BOOST_FAIL("Unable to write the project file.");
  }
  file.close();
  return ProjectReader::readFile(path);
}
}  // namespace

// Each reason for not opening a project file has its own message in the app.
BOOST_AUTO_TEST_CASE(test_read_file_tells_why_it_failed) {
  QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  const QDir root(tempDir.path());
  using Error = ProjectReader::FileError;

  const ProjectReader::FileResult good = readProjectText(
      root, "<project version=\"4\" outputDirectory=\"/out\"><directories/><files/><images/><pages/></project>");
  BOOST_CHECK(good.error == Error::NONE);
  BOOST_REQUIRE(good.reader);
  BOOST_CHECK(good.reader->success());

  const ProjectReader::FileResult missing = ProjectReader::readFile(root.absoluteFilePath("missing.ScanTailor"));
  BOOST_CHECK(!missing.reader);
  BOOST_CHECK(missing.error == Error::CANNOT_OPEN);

  BOOST_CHECK(readProjectText(root, "<project version=\"4\"><directories>").error == Error::DAMAGED);
  BOOST_CHECK(readProjectText(root, "<project version=\"999\"/>").error == Error::INCOMPATIBLE_VERSION);
  BOOST_CHECK(readProjectText(root, "<project version=\"4\"/>").error == Error::UNREADABLE);
  // Without a version it is not a project file of any version.
  BOOST_CHECK(readProjectText(root, "<html/>").error == Error::UNREADABLE);
}

namespace {
const QString kProjectStart(
    "<project version=\"4\" outputDirectory=\"/out\"><directories><directory id=\"1\" path=\"/in\"/></directories>"
    "<files><file id=\"2\" dirId=\"1\" name=\"a.png\"/></files>");
}  // namespace

BOOST_AUTO_TEST_CASE(test_missing_pages_are_an_error) {
  // Without <pages>, the settings of all pages would be lost unnoticed.
  const ProjectReader reader(parse(
      kProjectStart + "<images><image id=\"3\" subPages=\"1\" fileId=\"2\" fileImage=\"0\"/></images></project>"));
  BOOST_CHECK(!reader.success());
}

BOOST_AUTO_TEST_CASE(test_duplicate_images_are_skipped) {
  const ProjectReader reader(parse(kProjectStart
                                   + "<images><image id=\"3\" subPages=\"1\" fileId=\"2\" fileImage=\"0\"/>"
                                     "<image id=\"4\" subPages=\"1\" fileId=\"2\" fileImage=\"0\"/></images>"
                                     "<pages/></project>"));
  BOOST_REQUIRE(reader.success());
  BOOST_CHECK_EQUAL(reader.pages()->numImages(), 1);
}

BOOST_AUTO_TEST_CASE(test_images_with_invalid_sub_pages_are_skipped) {
  // ProjectPages only takes one or two sub pages; with no other image the file is broken.
  const ProjectReader reader(
      parse(kProjectStart
            + "<images><image id=\"3\" subPages=\"3\" fileId=\"2\" fileImage=\"0\"/></images><pages/></project>"));
  BOOST_CHECK(!reader.success());
}

BOOST_AUTO_TEST_CASE(test_inserted_half_page_has_the_id_of_its_page) {
  // Right to left, an image whose right half was removed shows its left half. insertImage()
  // returned the right one, a page that doesn't exist.
  const ImageMetadata metadata(QSize(3000, 2000), Dpi(300, 300));
  ProjectPages pages({ImageInfo(ImageId("/in/a.png"), metadata, 1, false, false)}, Qt::RightToLeft);
  const std::vector<PageInfo> inserted = pages.insertImage(ImageInfo(ImageId("/in/b.png"), metadata, 1, false, true),
                                                           AFTER, ImageId("/in/a.png"), PAGE_VIEW);
  BOOST_REQUIRE_EQUAL(inserted.size(), 1u);
  bool found = false;
  for (const PageInfo& page : pages.toPageSequence(PAGE_VIEW)) {
    found = found || (page.id() == inserted[0].id());
  }
  BOOST_CHECK(found);
}

BOOST_AUTO_TEST_CASE(test_removing_a_half_that_isnt_there_keeps_the_image) {
  // A selection from before the layout changed can name a half the image doesn't have (any more).
  const ImageMetadata metadata(QSize(3000, 2000), Dpi(300, 300));
  ProjectPages pages({ImageInfo(ImageId("/in/single.png"), metadata, 1, false, false),
                      ImageInfo(ImageId("/in/half.png"), metadata, 1, true, false)},
                     Qt::LeftToRight);
  pages.removePages(
      {PageId(ImageId("/in/single.png"), PageId::LEFT_PAGE), PageId(ImageId("/in/half.png"), PageId::LEFT_PAGE)});
  BOOST_CHECK_EQUAL(pages.numImages(), 2);

  // The half that is left can still be removed, and then the image goes.
  pages.removePages({PageId(ImageId("/in/half.png"), PageId::RIGHT_PAGE)});
  BOOST_CHECK_EQUAL(pages.numImages(), 1);
}

BOOST_AUTO_TEST_CASE(test_metadata_update_reports_a_change) {
  // Without modified(), a DPI correction wasn't saved automatically.
  const QString file = QDir(QDir::tempPath()).absoluteFilePath("dpi.png");
  ProjectPages pages({ImageInfo(ImageId(file), ImageMetadata(QSize(2000, 3000), Dpi(300, 300)), 1, false, false)},
                     Qt::LeftToRight);
  int modifications = 0;
  QObject::connect(&pages, &ProjectPages::modified, [&modifications] { ++modifications; });

  std::vector<ImageFileInfo> files = pages.toImageFileInfo();
  pages.updateMetadataFrom(files);
  BOOST_CHECK_EQUAL(modifications, 0);
  files[0].imageInfo()[0] = ImageMetadata(QSize(2000, 3000), Dpi(600, 600));
  pages.updateMetadataFrom(files);
  BOOST_CHECK_EQUAL(modifications, 1);
}

BOOST_AUTO_TEST_CASE(test_image_file_info_keeps_the_page_numbers) {
  // With page 1 removed, the DPI dialog must still call the others pages 2 and 3.
  const QString multiPage = QDir(QDir::tempPath()).absoluteFilePath("pages.tif");
  const ImageMetadata metadata(QSize(2000, 3000), Dpi(300, 300));
  const ProjectPages pages({ImageInfo(ImageId(multiPage, 2), metadata, 1, false, false),
                            ImageInfo(ImageId(multiPage, 3), metadata, 1, false, false)},
                           Qt::LeftToRight);
  const std::vector<ImageFileInfo> files = pages.toImageFileInfo();
  BOOST_REQUIRE_EQUAL(files.size(), 1u);
  BOOST_CHECK(files[0].pageNumbers() == std::vector<int>({2, 3}));
}

// Only 0, 90, 180 and 270 are valid; anything else from a project file is brought back to them.
BOOST_AUTO_TEST_CASE(test_rotation_from_xml_is_normalized) {
  const std::vector<std::pair<QString, int>> cases
      = {{"90", 90}, {"360", 0}, {"-90", 270}, {"450", 90}, {"45", 0}, {"abc", 0}};
  for (const auto& [degrees, expected] : cases) {
    QDomDocument doc;
    QDomElement el = doc.createElement("rotation");
    el.setAttribute("degrees", degrees);
    BOOST_CHECK_MESSAGE(OrthogonalRotation(el).toDegrees() == expected, degrees.toStdString());
  }
}

// A malformed value in a profile must not switch despeckling off.
BOOST_AUTO_TEST_CASE(test_malformed_despeckle_level_falls_back) {
  QDomDocument doc;
  QDomElement el = doc.createElement("output");
  el.setAttribute("despeckleLevel", "strong");
  BOOST_CHECK_EQUAL(DefaultParams::OutputParams::fromXml(el, output::OutputOptions::Format::Profile).despeckleLevel,
                    1.0);
}

namespace {
bool writeTextFile(const QString& path, const QByteArray& content) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && (file.write(content) == content.size());
}

QByteArray profileXml(const int version) {
  return "<profile version=\"" + QByteArray::number(version) + "\"><default-params/></profile>";
}
}  // namespace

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

BOOST_AUTO_TEST_CASE(test_deskew_mode_disabled_round_trip) {
  QDomDocument doc;
  const DefaultParams::DeskewParams params(0.0, MODE_DISABLED);
  const DefaultParams::DeskewParams read(params.toXml(doc, "deskew"));
  BOOST_CHECK(read.getMode() == MODE_DISABLED);
}

BOOST_AUTO_TEST_CASE(test_bw_threshold_out_of_range_falls_back) {
  // A damaged project file must not black out or white out the page.
  for (const char* value : {"300", "-5", "257", "-1"}) {
    const QDomDocument doc = parse(QString("<image bwThreshold=\"%1\" blackOnWhite=\"1\"/>").arg(value));
    const ImageSettings::PageParams params(doc.documentElement());
    BOOST_CHECK_EQUAL(int(params.getBwThreshold()), 128);
  }
  for (const int value : {0, 140, 256}) {
    const QDomDocument doc = parse(QString("<image bwThreshold=\"%1\" blackOnWhite=\"1\"/>").arg(value));
    const ImageSettings::PageParams params(doc.documentElement());
    BOOST_CHECK_EQUAL(int(params.getBwThreshold()), value);
  }
}

BOOST_AUTO_TEST_CASE(test_default_params_omit_dewarping_runtime_results) {
  output::DewarpingOptions dewarp(output::AUTO);
  dewarp.setPostDeskewAngle(3.25);
  dewarp.setNoModelFound(true);

  DefaultParams profile;
  DefaultParams::OutputParams out = profile.getOutputParams();
  out.dewarpingOptions = dewarp;
  profile.setOutputParams(out);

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

BOOST_AUTO_TEST_CASE(test_select_content_page_detection_roundtrip_units_and_stage_sequence) {
  DefaultParams profile;
  DefaultParams::SelectContentParams sc = profile.getSelectContentParams();
  sc.setPageDetectMode(MODE_AUTO);
  sc.setPageDetectionBox(QSizeF(148.5, 210.0));
  sc.setPageDetectionTolerance(0.25);
  profile.setSelectContentParams(sc);

  QDomDocument doc;
  const QDomElement xml = profile.toXml(doc, "default-params");
  const QDomElement scEl = xml.namedItem("select-content-params").toElement();
  BOOST_REQUIRE(!scEl.isNull());
  BOOST_CHECK(!scEl.namedItem("page-detection-box").isNull());
  BOOST_CHECK_EQUAL(scEl.attribute("pageDetectionTolerance").toDouble(), 0.25);

  const DefaultParams restored(xml);
  BOOST_CHECK(restored.getSelectContentParams() == sc);
  BOOST_CHECK_CLOSE(restored.getSelectContentParams().getPageDetectionBox().width(), 148.5, 1e-6);
  BOOST_CHECK_CLOSE(restored.getSelectContentParams().getPageDetectionBox().height(), 210.0, 1e-6);
  BOOST_CHECK_CLOSE(restored.getSelectContentParams().getPageDetectionTolerance(), 0.25, 1e-6);

  // Unit conversion mm <-> cm <-> in.
  const DefaultParams inCm = restored.inUnits(CENTIMETRES);
  BOOST_CHECK_CLOSE(inCm.getSelectContentParams().getPageDetectionBox().width(), 14.85, 1e-6);
  BOOST_CHECK_CLOSE(inCm.getSelectContentParams().getPageDetectionBox().height(), 21.0, 1e-6);
  const DefaultParams inInches = restored.inUnits(INCHES);
  BOOST_CHECK_CLOSE(inInches.getSelectContentParams().getPageDetectionBox().width(), 148.5 / 25.4, 1e-6);
  BOOST_CHECK_CLOSE(inInches.getSelectContentParams().getPageDetectionBox().height(), 210.0 / 25.4, 1e-6);
  const DefaultParams backToMm = inCm.inUnits(MILLIMETRES);
  BOOST_CHECK_CLOSE(backToMm.getSelectContentParams().getPageDetectionBox().width(), 148.5, 1e-6);
  BOOST_CHECK_CLOSE(backToMm.getSelectContentParams().getPageDetectionBox().height(), 210.0, 1e-6);

  // StageSequence::startNewProject converts profile units to millimetres and applies to select_content::Settings.
  auto pages = std::make_shared<ProjectPages>();
  StageSequence stages(pages);
  stages.startNewProject(inCm);
  const auto scSettings = stages.selectContentFilter()->settings();
  BOOST_CHECK_CLOSE(scSettings->pageDetectionBox().width(), 148.5, 1e-6);
  BOOST_CHECK_CLOSE(scSettings->pageDetectionBox().height(), 210.0, 1e-6);
  BOOST_CHECK_CLOSE(scSettings->pageDetectionTolerance(), 0.25, 1e-6);

  // Default 0x0 box is omitted from XML and restores safely; out-of-range tolerance is clamped.
  DefaultParams::SelectContentParams emptyBox;
  emptyBox.setPageDetectionTolerance(1.5);
  BOOST_CHECK_CLOSE(emptyBox.getPageDetectionTolerance(), 1.0, 1e-9);
  emptyBox.setPageDetectionTolerance(-0.5);
  BOOST_CHECK_CLOSE(emptyBox.getPageDetectionTolerance(), 0.0, 1e-9);
  BOOST_CHECK(emptyBox.toXml(doc, "select-content-params").namedItem("page-detection-box").isNull());
  const DefaultParams::SelectContentParams fromEmptyXml(doc.createElement("select-content-params"));
  BOOST_CHECK_EQUAL(fromEmptyXml.getPageDetectionBox().width(), 0.0);
  BOOST_CHECK_EQUAL(fromEmptyXml.getPageDetectionBox().height(), 0.0);
  BOOST_CHECK_CLOSE(fromEmptyXml.getPageDetectionTolerance(), 0.1, 1e-9);
  BOOST_CHECK(emptyBox != sc);
}

BOOST_AUTO_TEST_CASE(test_project_xml_save_load_save_idempotency) {
  QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  const QString inDir = QDir(tempDir.path()).absoluteFilePath("scans");
  const QString outDir = QDir(tempDir.path()).absoluteFilePath("out");
  QDir().mkpath(inDir);
  QDir().mkpath(outDir);

  const ImageMetadata meta(QSize(1600, 2400), Dpi(300, 300));
  auto pages = std::make_shared<ProjectPages>(
      std::vector<ImageInfo>{ImageInfo(ImageId(QDir(inDir).absoluteFilePath("p01.tif")), meta, 1, false, false),
                             ImageInfo(ImageId(QDir(inDir).absoluteFilePath("p02.tif")), meta, 2, false, false)},
      Qt::LeftToRight);

  ProcessingOptions options;
  options.formats.pdf = true;
  options.formats.txt = true;
  options.pdf.textLayer = true;
  options.ocr.languages = QStringList{"deu", "eng"};

  DefaultParams defaults;
  DefaultParams::DeskewParams deskew;
  deskew.setAutoOblique(true);
  defaults.setDeskewParams(deskew);

  const OutputFileNameGenerator outGen(std::make_shared<FileNameDisambiguator>(), outDir, Qt::LeftToRight);
  const QString file1 = QDir(tempDir.path()).absoluteFilePath("pass1.ScanTailor");
  const QString file2 = QDir(tempDir.path()).absoluteFilePath("pass2.ScanTailor");
  const PageId selected = pages->toPageSequence(PAGE_VIEW).pageAt(0).id();

  BOOST_REQUIRE(ProjectWriter(pages, SelectedPage(selected, IMAGE_VIEW), outGen, tempDir.path())
                    .write(file1, {}, options, defaults));

  const QDomDocument doc1 = readDocument(file1);
  const ProjectReader reader(doc1, file1);
  BOOST_REQUIRE(reader.success());
  const std::unique_ptr<DefaultParams> readDefaults = reader.readDefaultParams();
  BOOST_REQUIRE(readDefaults);
  const ProcessingOptions readOptions = reader.readProcessingOptions(ProcessingOptions());
  const OutputFileNameGenerator outGen2(reader.namingDisambiguator(), reader.outputDirectory(),
                                        reader.pages()->layoutDirection());

  BOOST_REQUIRE(ProjectWriter(reader.pages(), reader.selectedPage(), outGen2, tempDir.path())
                    .write(file2, {}, readOptions, *readDefaults));

  BOOST_CHECK(readDocument(file1).toByteArray() == readDocument(file2).toByteArray());
}

BOOST_AUTO_TEST_CASE(test_project_reader_rejects_traversal_file_name_and_invalid_file_image) {
  QDomDocument doc;
  const QByteArray xml = R"xml(
    <project version="3" outputDirectory="/tmp/out" layoutDirection="LTR">
      <directories>
        <directory id="1" path="/tmp/scans"/>
      </directories>
      <files>
        <file id="1" dirId="1" name="../../outside.png"/>
        <file id="2" dirId="1" name="sub/page.png"/>
        <file id="3" dirId="1" name="valid.png"/>
      </files>
      <images>
        <image id="1" fileId="1" fileImage="0" subPages="1"/>
        <image id="2" fileId="2" fileImage="0" subPages="1"/>
        <image id="3" fileId="3" fileImage="-1" subPages="1"/>
        <image id="4" fileId="3" fileImage="2147483647" subPages="1"/>
        <image id="5" fileId="3" fileImage="0" subPages="1"/>
      </images>
      <pages/>
    </project>
  )xml";
  BOOST_REQUIRE(doc.setContent(xml));
  const ProjectReader reader(doc, QString());
  BOOST_REQUIRE(reader.success());
  BOOST_REQUIRE(reader.pages());
  BOOST_CHECK_EQUAL(reader.pages()->numImages(), 1);
  BOOST_CHECK(reader.pages()->toImageFileInfo().at(0).fileInfo().fileName() == QLatin1String("valid.png"));
}

BOOST_AUTO_TEST_CASE(test_project_reader_detects_unc_paths) {
  BOOST_CHECK(ProjectReader::isUncPath(QStringLiteral("//server/share")));
  BOOST_CHECK(ProjectReader::isUncPath(QStringLiteral("\\\\server\\share")));
  BOOST_CHECK(ProjectReader::isUncPath(QStringLiteral("\\\\?\\UNC\\server\\share")));
  BOOST_CHECK(!ProjectReader::isUncPath(QStringLiteral("///local/path")));
  BOOST_CHECK(!ProjectReader::isUncPath(QStringLiteral("/local/path")));
  BOOST_CHECK(!ProjectReader::isUncPath(QStringLiteral("C:\\local\\path")));
  BOOST_CHECK(!ProjectReader::isUncPath(QStringLiteral("relative/path")));
  BOOST_CHECK(!ProjectReader::isUncPath(QString()));

  QDomDocument doc;
  const QByteArray xml = R"xml(
    <project version="3" outputDirectory="//server-a/share/out" layoutDirection="LTR">
      <directories>
        <directory id="1" path="\\server-b\scans"/>
        <directory id="2" path="//server-a/share/out"/>
        <directory id="3" path="/local/scans"/>
      </directories>
      <files/>
      <images/>
      <pages/>
    </project>
  )xml";
  BOOST_REQUIRE(doc.setContent(xml));
  const ProjectReader reader(doc, QString());
  const QStringList unc = reader.uncPaths();
  BOOST_REQUIRE_EQUAL(unc.size(), 2);
  BOOST_CHECK(unc.at(0) == QLatin1String("//server-a/share/out"));
  BOOST_CHECK(unc.at(1) == QLatin1String("\\\\server-b\\scans"));

  QDomDocument localDoc;
  BOOST_REQUIRE(localDoc.setContent(QByteArray(R"xml(
    <project version="3" outputDirectory="/tmp/out" layoutDirection="LTR">
      <directories><directory id="1" path="/tmp/scans"/></directories>
      <files/><images/><pages/>
    </project>
  )xml")));
  const ProjectReader localReader(localDoc, QString());
  BOOST_CHECK(localReader.uncPaths().isEmpty());
}

BOOST_AUTO_TEST_CASE(test_profile_manager_rejects_reserved_names_and_oversized_streams) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const DefaultParamsProfileManager manager(dir.path());
  const DefaultParams defaults;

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
    const output::OutputOptions& opts = emptyDefaults.getOutputParams();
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
  profile.setOutputParams(custom);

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
  const output::OutputOptions& r = reloaded.getOutputParams();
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
    BOOST_CHECK_EQUAL(p.getImageRotation().toDegrees(), turns * 90);
    const QDomElement el = p.toXml(doc, QStringLiteral("fix-orientation-params"));
    BOOST_CHECK(!el.firstChildElement(QStringLiteral("imageRotation")).isNull());
    const DefaultParams::FixOrientationParams restored(el);
    BOOST_CHECK_EQUAL(restored.getImageRotation().toDegrees(), turns * 90);
  }
  BOOST_CHECK_EQUAL(DefaultParams::FixOrientationParams().getImageRotation().toDegrees(), 0);
  BOOST_CHECK_EQUAL(
      DefaultParams::FixOrientationParams(doc.createElement(QStringLiteral("empty"))).getImageRotation().toDegrees(),
      0);

  // 2. PageSplitParams: layouts, LTR/RTL, detectionMethod, and missing detectionMethod fallback.
  {
    const DefaultParams::PageSplitParams def;
    BOOST_CHECK(def.getLayoutType() == page_split::AUTO_LAYOUT_TYPE);
    BOOST_CHECK(def.getPageOrder() == Qt::LeftToRight);
    BOOST_CHECK(def.getDetectionMethod() == page_split::SPINE_LINE_DETECTION);

    for (const page_split::LayoutType lt : {page_split::AUTO_LAYOUT_TYPE, page_split::SINGLE_PAGE_UNCUT,
                                            page_split::PAGE_PLUS_OFFCUT, page_split::TWO_PAGES}) {
      for (const Qt::LayoutDirection dir : {Qt::LeftToRight, Qt::RightToLeft}) {
        for (const page_split::SplitDetectionMethod m :
             {page_split::EDGES_DETECTION, page_split::SPINE_LINE_DETECTION}) {
          DefaultParams::PageSplitParams ps(lt);
          ps.setPageOrder(dir);
          ps.setDetectionMethod(m);
          const QDomElement el = ps.toXml(doc, QStringLiteral("page-split-params"));
          const DefaultParams::PageSplitParams restored(el);
          BOOST_CHECK(restored.getLayoutType() == lt);
          BOOST_CHECK(restored.getPageOrder() == dir);
          BOOST_CHECK(restored.getDetectionMethod() == m);
        }
      }
    }

    QDomElement legacySplit = doc.createElement(QStringLiteral("page-split-params"));
    legacySplit.setAttribute(QStringLiteral("layoutType"), QStringLiteral("two-pages"));
    const DefaultParams::PageSplitParams fromLegacy(legacySplit);
    BOOST_CHECK(fromLegacy.getLayoutType() == page_split::TWO_PAGES);
    BOOST_CHECK(fromLegacy.getPageOrder() == Qt::LeftToRight);
    BOOST_CHECK(fromLegacy.getDetectionMethod() == page_split::SPINE_LINE_DETECTION);
  }

  // 3. DeskewParams: 0, +3.75, -4.25, modes, autoOblique, detection, XML clamping vs value ctor, CLI sign.
  {
    const DefaultParams::DeskewParams def;
    BOOST_CHECK_EQUAL(def.getDeskewAngleDeg(), 0.0);
    BOOST_CHECK(def.getMode() == MODE_AUTO);
    BOOST_CHECK(!def.isAutoOblique());
    BOOST_CHECK(def.getDetection() == deskew::DETECT_CONTENT);

    for (const double angle : {0.0, 3.75, -4.25}) {
      for (const AutoManualMode mode : {MODE_AUTO, MODE_MANUAL, MODE_DISABLED}) {
        for (const bool oblique : {false, true}) {
          for (const deskew::SkewDetection det : {deskew::DETECT_CONTENT, deskew::DETECT_TOP_EDGE}) {
            DefaultParams::DeskewParams dk(angle, mode, oblique);
            dk.setDetection(det);
            const QDomElement el = dk.toXml(doc, QStringLiteral("deskew-params"));
            const DefaultParams::DeskewParams restored(el);
            BOOST_CHECK_CLOSE(restored.getDeskewAngleDeg(), angle, 1e-9);
            BOOST_CHECK(restored.getMode() == mode);
            BOOST_CHECK_EQUAL(restored.isAutoOblique(), oblique);
            BOOST_CHECK(restored.getDetection() == det);
            BOOST_CHECK_CLOSE(deskew::spinBoxToDegrees(deskew::degreesToSpinBox(restored.getDeskewAngleDeg())), angle,
                              1e-9);
          }
        }
      }
    }

    // XML clamps to [-MAX_DESKEW_ANGLE_DEG, MAX_DESKEW_ANGLE_DEG], non-finite -> 0.
    for (const char* bad : {"nan", "inf", "-inf", "not-a-num"}) {
      QDomElement el = doc.createElement(QStringLiteral("deskew-params"));
      el.setAttribute(QStringLiteral("deskewAngleDeg"), QString::fromLatin1(bad));
      BOOST_CHECK_EQUAL(DefaultParams::DeskewParams(el).getDeskewAngleDeg(), 0.0);
    }
    {
      QDomElement el = doc.createElement(QStringLiteral("deskew-params"));
      el.setAttribute(QStringLiteral("deskewAngleDeg"), QStringLiteral("-100"));
      BOOST_CHECK_EQUAL(DefaultParams::DeskewParams(el).getDeskewAngleDeg(), -deskew::MAX_DESKEW_ANGLE_DEG);
      el.setAttribute(QStringLiteral("deskewAngleDeg"), QStringLiteral("100"));
      BOOST_CHECK_EQUAL(DefaultParams::DeskewParams(el).getDeskewAngleDeg(), deskew::MAX_DESKEW_ANGLE_DEG);
    }
  }

  // 4. SelectContentParams: all 7 fields, distinct pageRectSize vs pageDetectionBox, equality, validation.
  {
    const DefaultParams::SelectContentParams def;
    BOOST_CHECK_CLOSE(def.getPageRectSize().width(), 210.0, 1e-9);
    BOOST_CHECK_CLOSE(def.getPageRectSize().height(), 297.0, 1e-9);
    BOOST_CHECK(def.isContentDetectEnabled());
    BOOST_CHECK(def.getPageDetectMode() == MODE_DISABLED);
    BOOST_CHECK(!def.isFineTuneCorners());
    BOOST_CHECK(def.getDetectionOptions() == select_content::DetectionOptions());
    BOOST_CHECK_EQUAL(def.getPageDetectionBox().width(), 0.0);
    BOOST_CHECK_EQUAL(def.getPageDetectionBox().height(), 0.0);
    BOOST_CHECK_CLOSE(def.getPageDetectionTolerance(), 0.1, 1e-9);

    DefaultParams::SelectContentParams sc(QSizeF(148.5, 210.25), false, MODE_MANUAL, true);
    sc.setDetectionOptions(select_content::DetectionOptions(73, 19, true));
    sc.setPageDetectionBox(QSizeF(123.5, 198.25));
    sc.setPageDetectionTolerance(0.37);

    const QDomElement el = sc.toXml(doc, QStringLiteral("select-content-params"));
    const DefaultParams::SelectContentParams restored(el);
    BOOST_CHECK(restored == sc);
    BOOST_CHECK(!(restored != sc));
    BOOST_CHECK_CLOSE(restored.getPageRectSize().width(), 148.5, 1e-9);
    BOOST_CHECK_CLOSE(restored.getPageRectSize().height(), 210.25, 1e-9);
    BOOST_CHECK(!restored.isContentDetectEnabled());
    BOOST_CHECK(restored.getPageDetectMode() == MODE_MANUAL);
    BOOST_CHECK(restored.isFineTuneCorners());
    BOOST_CHECK(restored.getDetectionOptions() == select_content::DetectionOptions(73, 19, true));
    BOOST_CHECK_CLOSE(restored.getPageDetectionBox().width(), 123.5, 1e-9);
    BOOST_CHECK_CLOSE(restored.getPageDetectionBox().height(), 198.25, 1e-9);
    BOOST_CHECK_CLOSE(restored.getPageDetectionTolerance(), 0.37, 1e-9);

    // Every single one of the 7 fields participates in operator== / operator!=.
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.setPageRectSize(QSizeF(149.5, 210.25));
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.setContentDetectEnabled(true);
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.setPageDetectMode(MODE_AUTO);
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.setFineTuneCorners(false);
      BOOST_CHECK(diff != sc);
    }
    {
      DefaultParams::SelectContentParams diff = sc;
      diff.setDetectionOptions(select_content::DetectionOptions(74, 19, true));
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
    BOOST_CHECK_EQUAL(def.getHardMargins().left(), 10.0);
    BOOST_CHECK_EQUAL(def.getHardMargins().top(), 5.0);
    BOOST_CHECK_EQUAL(def.getHardMargins().right(), 10.0);
    BOOST_CHECK_EQUAL(def.getHardMargins().bottom(), 5.0);
    BOOST_CHECK(!def.isAutoMargins());
    BOOST_CHECK(def.getOutputSizeOptions().isDefault());
    BOOST_CHECK(def.toXml(doc, QStringLiteral("page-layout-params")).namedItem(QStringLiteral("output-size")).isNull());

    const DefaultParams::PageLayoutParams fromEmpty(doc.createElement(QStringLiteral("page-layout-params")));
    BOOST_CHECK_EQUAL(fromEmpty.getHardMargins().left(), 0.0);
    BOOST_CHECK_EQUAL(fromEmpty.getHardMargins().top(), 0.0);
    BOOST_CHECK_EQUAL(fromEmpty.getHardMargins().right(), 0.0);
    BOOST_CHECK_EQUAL(fromEmpty.getHardMargins().bottom(), 0.0);

    page_layout::Alignment align(page_layout::Alignment::BOTTOM, page_layout::Alignment::LEFT);
    align.setScaleToFit(true);
    DefaultParams::PageLayoutParams pl(Margins(11.5, 7.25, 14.75, 9.5), align, true);
    page_layout::OutputSizeOptions oso;
    oso.setOwnTargetSize(true);
    oso.setTargetSizeMM(QSizeF(142.5, 218.25));
    oso.setMaxEnlargePercent(175);
    oso.setMinReducePercent(65);
    pl.setOutputSizeOptions(oso);

    const QDomElement el = pl.toXml(doc, QStringLiteral("page-layout-params"));
    BOOST_CHECK(!el.namedItem(QStringLiteral("output-size")).isNull());
    const DefaultParams::PageLayoutParams restored(el);
    BOOST_CHECK_CLOSE(restored.getHardMargins().left(), 11.5, 1e-9);
    BOOST_CHECK_CLOSE(restored.getHardMargins().top(), 7.25, 1e-9);
    BOOST_CHECK_CLOSE(restored.getHardMargins().right(), 14.75, 1e-9);
    BOOST_CHECK_CLOSE(restored.getHardMargins().bottom(), 9.5, 1e-9);
    BOOST_CHECK(restored.getAlignment() == align);
    BOOST_CHECK(restored.isAutoMargins());
    BOOST_CHECK(restored.getOutputSizeOptions() == oso);
  }
}

BOOST_AUTO_TEST_CASE(test_default_params_profile_structure_constructors_and_variants) {
  OrthogonalRotation rot90;
  rot90.nextClockwiseDirection();
  const DefaultParams::FixOrientationParams fo(rot90);

  DefaultParams::DeskewParams dk(-3.5, MODE_MANUAL, true);
  dk.setDetection(deskew::DETECT_TOP_EDGE);

  DefaultParams::PageSplitParams ps(page_split::TWO_PAGES);
  ps.setPageOrder(Qt::RightToLeft);
  ps.setDetectionMethod(page_split::EDGES_DETECTION);

  DefaultParams::SelectContentParams sc(QSizeF(185.0, 260.0), false, MODE_AUTO, true);
  sc.setDetectionOptions(select_content::DetectionOptions(72, 14, true));
  sc.setPageDetectionBox(QSizeF(132.5, 196.25));
  sc.setPageDetectionTolerance(0.28);

  page_layout::Alignment align(page_layout::Alignment::TOP, page_layout::Alignment::RIGHT);
  align.setScaleToFit(true);
  DefaultParams::PageLayoutParams pl(Margins(11.0, 6.0, 13.0, 8.0), align, true);
  page_layout::OutputSizeOptions oso;
  oso.setOwnTargetSize(true);
  oso.setTargetSizeMM(QSizeF(140.0, 210.0));
  pl.setOutputSizeOptions(oso);

  DefaultParams::OutputParams out;
  out.dpi = Dpi(350, 350);
  out.despeckleLevel = 1.8;

  // Value constructor order: FixOrientation, Deskew, PageSplit, SelectContent, PageLayout, Output.
  DefaultParams custom(fo, dk, ps, sc, pl, out);
  BOOST_CHECK(custom.getUnits() == MILLIMETRES);
  custom.setUnits(CENTIMETRES);
  ProcessingOptions proc;
  proc.blackOnWhiteDetection = false;
  proc.formats.txt = true;
  custom.setProcessingOptions(proc);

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

  const DefaultParams restored(root);
  BOOST_CHECK_EQUAL(restored.getFixOrientationParams().getImageRotation().toDegrees(), 90);
  BOOST_CHECK_CLOSE(restored.getDeskewParams().getDeskewAngleDeg(), -3.5, 1e-9);
  BOOST_CHECK(restored.getDeskewParams().getMode() == MODE_MANUAL);
  BOOST_CHECK(restored.getDeskewParams().isAutoOblique());
  BOOST_CHECK(restored.getDeskewParams().getDetection() == deskew::DETECT_TOP_EDGE);
  BOOST_CHECK(restored.getPageSplitParams().getLayoutType() == page_split::TWO_PAGES);
  BOOST_CHECK(restored.getPageSplitParams().getPageOrder() == Qt::RightToLeft);
  BOOST_CHECK(restored.getPageSplitParams().getDetectionMethod() == page_split::EDGES_DETECTION);
  BOOST_CHECK(restored.getSelectContentParams() == sc);
  BOOST_CHECK_CLOSE(restored.getPageLayoutParams().getHardMargins().left(), 11.0, 1e-9);
  BOOST_CHECK_CLOSE(restored.getPageLayoutParams().getHardMargins().bottom(), 8.0, 1e-9);
  BOOST_CHECK(restored.getPageLayoutParams().getOutputSizeOptions() == oso);
  BOOST_CHECK(restored.getOutputParams().dpi == Dpi(350, 350));
  BOOST_CHECK(restored.getUnits() == CENTIMETRES);
  BOOST_CHECK(!restored.getProcessingOptions().blackOnWhiteDetection);
  BOOST_CHECK(restored.getProcessingOptions().formats.txt);

  // Built-in Minimal profile + legacy profile round-trip via DefaultParamsProfileManager.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  DefaultParamsProfileManager mgr(dir.path());
  const std::unique_ptr<DefaultParams> minimal = mgr.createMinimalProfile();
  BOOST_REQUIRE(minimal != nullptr);
  BOOST_CHECK(minimal->getDeskewParams().getMode() == MODE_MANUAL);
  BOOST_CHECK(minimal->getPageSplitParams().getLayoutType() == page_split::SINGLE_PAGE_UNCUT);
  BOOST_CHECK(!minimal->getSelectContentParams().isContentDetectEnabled());
  BOOST_CHECK(minimal->getPageLayoutParams().getAlignment().isNull());
  BOOST_CHECK(minimal->getOutputParams().colorParams.colorMode() == output::COLOR_GRAYSCALE);
  BOOST_CHECK(mgr.writeProfile(*minimal, QStringLiteral("MinimalCopy")));
  const std::unique_ptr<DefaultParams> minimalRead = mgr.readProfile(QStringLiteral("MinimalCopy"));
  BOOST_REQUIRE(minimalRead != nullptr);
  BOOST_CHECK(minimalRead->getDeskewParams().getMode() == MODE_MANUAL);
  BOOST_CHECK(minimalRead->getPageSplitParams().getLayoutType() == page_split::SINGLE_PAGE_UNCUT);
  BOOST_CHECK(minimalRead->getPageLayoutParams().getAlignment().isNull());
}

BOOST_AUTO_TEST_SUITE_END()
