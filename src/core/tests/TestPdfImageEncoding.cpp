// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PdfWriterTestHelpers.h"

using namespace pdf_writer_test;

BOOST_AUTO_TEST_SUITE(PdfImageEncodingTestSuite)

BOOST_AUTO_TEST_CASE(test_format_number) {
  BOOST_CHECK(PdfWriter::formatNumber(0) == "0");
  BOOST_CHECK(PdfWriter::formatNumber(12) == "12");
  BOOST_CHECK(PdfWriter::formatNumber(286.08) == "286.08");
  BOOST_CHECK(PdfWriter::formatNumber(0.12345) == "0.123");
  BOOST_CHECK(PdfWriter::formatNumber(-0.0001) == "0");
  BOOST_CHECK(PdfWriter::formatNumber(-3.5) == "-3.5");
  BOOST_CHECK(PdfWriter::textString("A") == "<FEFF0041>");
}

BOOST_AUTO_TEST_CASE(test_g4_round_trip) {
  const QImage original = makeBitonal(333, 211, 300);
  const QByteArray g4 = PdfImageEncoder::encodeG4(original);
  BOOST_REQUIRE(!g4.isEmpty());

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("g4.tif");
  BOOST_REQUIRE(writeG4Tiff(path, g4, original.width(), original.height()));
  QFile file(path);
  BOOST_REQUIRE(file.open(QIODevice::ReadOnly));
  const QImage decoded = TiffReader::readImage(file);
  BOOST_REQUIRE(!decoded.isNull());
  BOOST_REQUIRE(decoded.size() == original.size());

  bool allMatch = true;
  for (int y = 0; y < original.height(); ++y) {
    for (int x = 0; x < original.width(); ++x) {
      allMatch = allMatch && (Tests::isBlack(decoded, x, y) == Tests::isBlack(original, x, y));
    }
  }
  BOOST_CHECK(allMatch);

  // The colour table decides which pixels are black, not the bit values.
  QImage inverted = original;
  inverted.invertPixels();
  inverted.setColorTable({qRgb(0, 0, 0), qRgb(255, 255, 255)});
  BOOST_CHECK(PdfImageEncoder::encodeG4(inverted) == g4);
}

BOOST_AUTO_TEST_CASE(test_jpeg) {
  int components = 0;
  QImage gray = makeGray(64, 48, 300);
  const QByteArray grayJpeg = PdfImageEncoder::encodeJpeg(gray, 75, &components);
  BOOST_REQUIRE(grayJpeg.size() > 4);
  BOOST_CHECK(grayJpeg.startsWith("\xFF\xD8"));
  BOOST_CHECK(grayJpeg.endsWith("\xFF\xD9"));
  BOOST_CHECK_EQUAL(components, 1);

  QImage color(64, 48, QImage::Format_RGB32);
  color.fill(qRgb(200, 30, 40));
  const QByteArray colorJpeg = PdfImageEncoder::encodeJpeg(color, 75, &components);
  BOOST_REQUIRE(!colorJpeg.isEmpty());
  BOOST_CHECK_EQUAL(components, 3);
}

BOOST_AUTO_TEST_CASE(test_content_rect) {
  QImage image = makeGray(100, 80, 300);
  BOOST_CHECK(PdfImageEncoder::contentRect(image).isNull());

  for (int y = 20; y < 30; ++y) {
    for (int x = 10; x < 45; ++x) {
      image.setPixel(x, y, qRgb(100, 100, 100));
    }
  }
  BOOST_CHECK(PdfImageEncoder::contentRect(image) == QRect(10, 20, 35, 10));
}

BOOST_AUTO_TEST_CASE(test_prepare_split_page) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString mainFile = dir.filePath("page.tif");
  const QString fgFile = dir.filePath("fg.tif");
  const QString bgFile = dir.filePath("bg.tif");

  // A page with a picture in the middle and text below it.
  QImage background = makeGray(400, 600, 600);
  for (int y = 100; y < 300; ++y) {
    for (int x = 50; x < 350; ++x) {
      background.setPixel(x, y, qRgb((x + y) % 200, (x + y) % 200, (x + y) % 200));
    }
  }
  const QImage foreground = makeBitonal(400, 600, 600);
  BOOST_REQUIRE(TiffWriter::writeImage(fgFile, foreground));
  BOOST_REQUIRE(TiffWriter::writeImage(bgFile, background));
  BOOST_REQUIRE(TiffWriter::writeImage(mainFile, background));

  ExportPage page(mainFile, fgFile, bgFile, true);
  page.analyze();
  BOOST_REQUIRE_EQUAL(page.kind(), ExportPage::MRC);
  BOOST_CHECK(page.warning().isEmpty());

  ExportOptions options;
  options.pdf.backgroundScale = 2;
  PdfWriter::Page result;
  QStringList errors;
  BOOST_REQUIRE(ExportJob::preparePage(page, options, &result, &errors));
  BOOST_CHECK(errors.isEmpty());
  BOOST_CHECK(std::abs(result.size.width() - 48.0) < 0.01);
  BOOST_CHECK(std::abs(result.size.height() - 72.0) < 0.01);
  BOOST_REQUIRE_EQUAL(result.images.size(), 2u);

  // Only the picture area of the background, at half resolution.
  const PdfWriter::Image& picture = result.images[0];
  BOOST_CHECK(picture.encoding == PdfWriter::Image::Encoding::JPEG);
  BOOST_CHECK_EQUAL(picture.width, 150);
  BOOST_CHECK_EQUAL(picture.height, 100);
  BOOST_CHECK(std::abs(picture.rect.x() - 50 * 72.0 / 600) < 0.01);
  BOOST_CHECK(std::abs(picture.rect.y() - 100 * 72.0 / 600) < 0.01);

  const PdfWriter::Image& text = result.images[1];
  BOOST_CHECK(text.encoding == PdfWriter::Image::Encoding::JBIG2);
  BOOST_CHECK(text.isMask);
  BOOST_CHECK_EQUAL(text.width, 400);

  // The same with G4 instead of JBIG2.
  options.pdf.bitonalCompression = PdfCompression::CCITT_G4;
  PdfWriter::Page g4Result;
  BOOST_REQUIRE(ExportJob::preparePage(page, options, &g4Result, &errors));
  BOOST_CHECK(errors.isEmpty());
  BOOST_REQUIRE_EQUAL(g4Result.images.size(), 2u);
  BOOST_CHECK(g4Result.images[1].encoding == PdfWriter::Image::Encoding::CCITT_G4);
  BOOST_CHECK(g4Result.images[1].isMask);

  // The background written again in another size after the check: an error instead of a misplaced picture.
  BOOST_REQUIRE(TiffWriter::writeImage(bgFile, background.scaled(200, 300)));
  PdfWriter::Page staleResult;
  errors.clear();
  BOOST_CHECK(!ExportJob::preparePage(page, options, &staleResult, &errors));
  BOOST_CHECK_EQUAL(errors.size(), 1);
  BOOST_REQUIRE(TiffWriter::writeImage(bgFile, background));

  BOOST_CHECK(!page.isWithoutSplitOutput());

  // Without the split files, the mixed page is stored as one image. The Export step tells about it.
  QFile::remove(fgFile);
  page.analyze();
  BOOST_CHECK_EQUAL(page.kind(), ExportPage::IMAGE);
  BOOST_CHECK(page.warning().isEmpty());
  BOOST_CHECK(page.isWithoutSplitOutput());

  // A missing output file.
  ExportPage missing(dir.filePath("none.tif"), fgFile, bgFile, false);
  missing.analyze();
  BOOST_CHECK_EQUAL(missing.kind(), ExportPage::MISSING);
}

BOOST_AUTO_TEST_CASE(test_pages_to_output) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString outputFile = dir.filePath("output.tif");
  BOOST_REQUIRE(writeLosslessTiff(outputFile, makeGray(40, 30, 300)));

  const auto makePage = [](const QString& file, const PageId& pageId) {
    ExportPage page(file, QString(), QString(), false);
    page.setPageId(pageId);
    page.analyze();
    return page;
  };
  const PageId done(ImageId("a.tif"), PageId::SINGLE_PAGE);
  const PageId missing(ImageId("b.tif"), PageId::LEFT_PAGE);
  const PageId outdated(ImageId("b.tif"), PageId::RIGHT_PAGE);
  std::vector<ExportPage> pages{makePage(outputFile, done), makePage(dir.filePath("none.tif"), missing),
                                makePage(outputFile, outdated)};
  pages[2].setOutdated(true);

  // Found by their page, not by their place in the list.
  BOOST_CHECK(ExportPage::pagesToOutput(pages) == std::set<PageId>({missing, outdated}));
  std::reverse(pages.begin(), pages.end());
  BOOST_CHECK(ExportPage::pagesToOutput(pages) == std::set<PageId>({missing, outdated}));
  BOOST_CHECK(ExportPage::pagesToOutput({}).empty());
}

BOOST_AUTO_TEST_CASE(test_raw_samples) {
  int components = 0;
  int bits = 0;
  QByteArray palette;

  // Black and white: black is 0, as in PDF's gray.
  QImage bitonal = Tests::whiteMonoImage(10, 1);
  bitonal.setPixel(0, 0, 1);
  QByteArray samples = PdfImageEncoder::rawSamples(bitonal, &components, &bits, &palette);
  BOOST_REQUIRE_EQUAL(samples.size(), 2);
  BOOST_CHECK_EQUAL(bits, 1);
  BOOST_CHECK(palette.isEmpty());
  BOOST_CHECK_EQUAL(static_cast<uchar>(samples[0]) & 0xC0, 0x40);

  // Three colours fit into 2 bits per pixel.
  QImage indexed = makePalette(5, 1, 300);
  const uchar indexes[] = {0, 1, 2, 1, 0};
  std::memcpy(indexed.scanLine(0), indexes, 5);
  BOOST_CHECK(PdfImageEncoder::isPalette(indexed));
  samples = PdfImageEncoder::rawSamples(indexed, &components, &bits, &palette);
  BOOST_CHECK_EQUAL(bits, 2);
  BOOST_CHECK(palette == QByteArray::fromHex("ffffffc800000000a0"));
  BOOST_REQUIRE_EQUAL(samples.size(), 2);
  BOOST_CHECK_EQUAL(static_cast<uchar>(samples[0]), 0x19);
  BOOST_CHECK_EQUAL(static_cast<uchar>(samples[1]), 0x00);

  // Gray and RGB with 8 bits.
  QImage gray(3, 1, QImage::Format_Grayscale8);
  const uchar grays[] = {10, 20, 30};
  std::memcpy(gray.scanLine(0), grays, 3);
  BOOST_CHECK(!PdfImageEncoder::isPalette(gray));
  samples = PdfImageEncoder::rawSamples(gray, &components, &bits, &palette);
  BOOST_CHECK_EQUAL(components, 1);
  BOOST_CHECK_EQUAL(bits, 8);
  BOOST_CHECK(samples == QByteArray::fromHex("0a141e"));

  QImage rgb(2, 1, QImage::Format_RGB32);
  rgb.setPixel(0, 0, qRgb(1, 2, 3));
  rgb.setPixel(1, 0, qRgb(4, 5, 6));
  samples = PdfImageEncoder::rawSamples(rgb, &components, &bits, &palette);
  BOOST_CHECK_EQUAL(components, 3);
  BOOST_CHECK(samples == QByteArray::fromHex("010203040506"));
}

BOOST_AUTO_TEST_CASE(test_direct_unpack_matches_rgb888_and_gray8) {
  const int w = 17;
  const int h = 13;
  QImage rgb32(w, h, QImage::Format_RGB32);
  QImage argb32(w, h, QImage::Format_ARGB32);
  QImage grayRgb32(w, h, QImage::Format_RGB32);
  QImage gray8(w, h, QImage::Format_Grayscale8);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int r = (x * 19 + y * 7) & 0xFF;
      const int g = (x * 11 + y * 23) & 0xFF;
      const int b = (x * 31 ^ y * 13) & 0xFF;
      const int a = 32 + ((x * 5 + y * 17) & 0xDF);
      rgb32.setPixel(x, y, qRgb(r, g, b));
      argb32.setPixel(x, y, qRgba(r, g, b, a));
      grayRgb32.setPixel(x, y, qRgb(r, r, r));
      gray8.scanLine(y)[x] = static_cast<uchar>(r);
    }
  }
  const QImage rgb888 = rgb32.convertToFormat(QImage::Format_RGB888);

  int c1 = 0;
  int b1 = 0;
  int c2 = 0;
  int b2 = 0;
  QByteArray pal;
  const QByteArray fromRgb32 = PdfImageEncoder::rawSamples(rgb32, &c1, &b1, &pal);
  const QByteArray fromRgb888 = PdfImageEncoder::rawSamples(rgb888, &c2, &b2, &pal);
  const QByteArray fromArgb32 = PdfImageEncoder::rawSamples(argb32, &c2, &b2, &pal);
  BOOST_CHECK_EQUAL(c1, 3);
  BOOST_CHECK_EQUAL(b1, 8);
  BOOST_CHECK(fromRgb32 == fromRgb888);
  BOOST_CHECK(fromArgb32 == fromRgb888);

  const QByteArray fromGrayRgb32 = PdfImageEncoder::rawSamples(grayRgb32, &c1, &b1, &pal);
  const QByteArray fromGray8 = PdfImageEncoder::rawSamples(gray8, &c2, &b2, &pal);
  BOOST_CHECK_EQUAL(c1, 1);
  BOOST_CHECK_EQUAL(c2, 1);
  BOOST_CHECK(fromGrayRgb32 == fromGray8);

  BOOST_CHECK(PdfImageEncoder::encodeJpeg2000(rgb32, 100, &c1) == PdfImageEncoder::encodeJpeg2000(rgb888, 100, &c2));
  BOOST_CHECK_EQUAL(c1, 3);
  BOOST_CHECK(PdfImageEncoder::encodeJpeg2000(argb32, 100, &c1) == PdfImageEncoder::encodeJpeg2000(rgb888, 100, &c2));
  BOOST_CHECK(PdfImageEncoder::encodeJpeg2000(grayRgb32, 100, &c1) == PdfImageEncoder::encodeJpeg2000(gray8, 100, &c2));
  BOOST_CHECK_EQUAL(c1, 1);
}

BOOST_AUTO_TEST_CASE(test_deflate_round_trip) {
  // A photo-like RGB image.
  const int width = 37;
  const int height = 23;
  const int sampleCount = width * 3 * height;
  QByteArray samples(sampleCount, 0);
  for (int i = 0; i < samples.size(); ++i) {
    samples[i] = static_cast<char>((i * 7 + (i / 111) * 13) & 0xFF);
  }

  const QByteArray plain = PdfImageEncoder::deflate(samples, width, height, 3, 8, false);
  BOOST_REQUIRE(!plain.isEmpty());
  BOOST_CHECK(inflate(plain, sampleCount) == samples);

  const QByteArray predicted = PdfImageEncoder::deflate(samples, width, height, 3, 8, true);
  BOOST_REQUIRE(!predicted.isEmpty());
  const QByteArray filtered = inflate(predicted, (width * 3 + 1) * height);
  BOOST_REQUIRE_EQUAL(filtered.size(), (width * 3 + 1) * height);
  BOOST_CHECK(unpredict(filtered, width * 3, 3, height) == samples);
}

BOOST_AUTO_TEST_CASE(test_prepare_lossless_pages) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  ExportOptions options;
  PdfWriter::Page result;
  QStringList errors;

  // A posterized page keeps its palette with Deflate, the default.
  QImage posterized = makePalette(40, 30, 300);
  for (int y = 0; y < 30; ++y) {
    for (int x = 0; x < 40; ++x) {
      posterized.scanLine(y)[x] = static_cast<uchar>((x / 10) % 3);
    }
  }
  const QString paletteFile = dir.filePath("palette.tif");
  BOOST_REQUIRE(writeLosslessTiff(paletteFile, posterized));
  ExportPage palettePage(paletteFile, QString(), QString(), false);
  palettePage.analyze();
  BOOST_REQUIRE_EQUAL(palettePage.kind(), ExportPage::PALETTE);
  BOOST_REQUIRE(ExportJob::preparePage(palettePage, options, &result, &errors));
  BOOST_REQUIRE_EQUAL(result.images.size(), 1u);
  const PdfWriter::Image paletteImage = result.images[0];
  BOOST_CHECK(paletteImage.encoding == PdfWriter::Image::Encoding::FLATE);
  BOOST_CHECK_EQUAL(paletteImage.bitsPerComponent, 2);
  BOOST_CHECK_EQUAL(paletteImage.palette.size(), 9);
  BOOST_CHECK(!paletteImage.pngPredictors);

  // With JPEG, it's converted to RGB.
  options.pdf.paletteCompression = PdfCompression::JPEG;
  BOOST_REQUIRE(ExportJob::preparePage(palettePage, options, &result, &errors));
  BOOST_CHECK(result.images[0].encoding == PdfWriter::Image::Encoding::JPEG);
  BOOST_CHECK_EQUAL(result.images[0].components, 3);

  // Grayscale with Deflate uses the predictors, uncompressed it's just the samples.
  const QString grayFile = dir.filePath("gray.tif");
  BOOST_REQUIRE(writeLosslessTiff(grayFile, makeGray(40, 30, 300)));
  ExportPage grayPage(grayFile, QString(), QString(), false);
  grayPage.analyze();
  BOOST_REQUIRE_EQUAL(grayPage.kind(), ExportPage::IMAGE);
  options.pdf.colorCompression = PdfCompression::DEFLATE;
  BOOST_REQUIRE(ExportJob::preparePage(grayPage, options, &result, &errors));
  const PdfWriter::Image grayImage = result.images[0];
  BOOST_CHECK(grayImage.encoding == PdfWriter::Image::Encoding::FLATE);
  BOOST_CHECK(grayImage.pngPredictors);
  BOOST_CHECK_EQUAL(grayImage.components, 1);
  options.pdf.colorCompression = PdfCompression::NONE;
  BOOST_REQUIRE(ExportJob::preparePage(grayPage, options, &result, &errors));
  BOOST_CHECK(result.images[0].encoding == PdfWriter::Image::Encoding::RAW);
  BOOST_CHECK_EQUAL(result.images[0].data.size(), 40 * 30);

  // Black and white with Deflate and uncompressed.
  const QString bitonalFile = dir.filePath("bitonal.tif");
  BOOST_REQUIRE(writeLosslessTiff(bitonalFile, makeBitonal(40, 30, 300)));
  ExportPage bitonalPage(bitonalFile, QString(), QString(), false);
  bitonalPage.analyze();
  options.pdf.bitonalCompression = PdfCompression::DEFLATE;
  BOOST_REQUIRE(ExportJob::preparePage(bitonalPage, options, &result, &errors));
  const PdfWriter::Image bitonalImage = result.images[0];
  BOOST_CHECK(bitonalImage.encoding == PdfWriter::Image::Encoding::FLATE);
  BOOST_CHECK_EQUAL(bitonalImage.bitsPerComponent, 1);
  options.pdf.bitonalCompression = PdfCompression::NONE;
  BOOST_REQUIRE(ExportJob::preparePage(bitonalPage, options, &result, &errors));
  BOOST_CHECK(result.images[0].encoding == PdfWriter::Image::Encoding::RAW);
  BOOST_CHECK_EQUAL(result.images[0].data.size(), 5 * 30);

  // How the PDF describes these images.
  QBuffer buffer;
  BOOST_REQUIRE(buffer.open(QIODevice::WriteOnly));
  PdfWriter writer(buffer);
  BOOST_REQUIRE(writer.begin());
  const QSizeF pageSize(40, 30);
  BOOST_REQUIRE(writer.addPage({pageSize, {paletteImage}, {}}));
  BOOST_REQUIRE(writer.addPage({pageSize, {grayImage}, {}}));
  BOOST_REQUIRE(writer.addPage({pageSize, {bitonalImage}, {}}));
  BOOST_REQUIRE(writer.finish());
  const QByteArray pdf = buffer.data();
  checkStructure(pdf, 3);
  BOOST_CHECK(
      pdf.contains("/ColorSpace [/Indexed /DeviceRGB 2 <ffffffc800000000a0>] /BitsPerComponent 2 "
                   "/Filter /FlateDecode /Length "));
  BOOST_CHECK(
      pdf.contains("/ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode /DecodeParms "
                   "<< /Predictor 15 /Colors 1 /BitsPerComponent 8 /Columns 40 >>"));
  BOOST_CHECK(pdf.contains("/ColorSpace /DeviceGray /BitsPerComponent 1 /Filter /FlateDecode /Length "));
}

BOOST_AUTO_TEST_CASE(test_prepare_split_page_with_palette_picture) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString mainFile = dir.filePath("page.tif");
  const QString fgFile = dir.filePath("fg.tif");
  const QString bgFile = dir.filePath("bg.tif");

  // A posterized picture in the middle.
  QImage background = makePalette(400, 600, 600);
  for (int y = 100; y < 300; ++y) {
    for (int x = 50; x < 350; ++x) {
      background.scanLine(y)[x] = static_cast<uchar>(1 + (x / 20) % 2);
    }
  }
  BOOST_REQUIRE(writeLosslessTiff(fgFile, makeBitonal(400, 600, 600)));
  BOOST_REQUIRE(writeLosslessTiff(bgFile, background));
  BOOST_REQUIRE(writeLosslessTiff(mainFile, background));

  ExportPage page(mainFile, fgFile, bgFile, true);
  page.analyze();
  BOOST_REQUIRE_EQUAL(page.kind(), ExportPage::MRC);
  BOOST_CHECK(page.hasPalettePicture());

  ExportOptions options;
  options.pdf.bitonalCompression = PdfCompression::DEFLATE;
  PdfWriter::Page result;
  QStringList errors;
  BOOST_REQUIRE(ExportJob::preparePage(page, options, &result, &errors));
  BOOST_REQUIRE_EQUAL(result.images.size(), 2u);

  // The picture keeps its palette, at half resolution without new colours.
  const PdfWriter::Image& picture = result.images[0];
  BOOST_CHECK(picture.encoding == PdfWriter::Image::Encoding::FLATE);
  BOOST_CHECK_EQUAL(picture.palette.size(), 9);
  BOOST_CHECK_EQUAL(picture.width, 150);
  BOOST_CHECK_EQUAL(picture.height, 100);

  // The text is a Deflate mask.
  const PdfWriter::Image& text = result.images[1];
  BOOST_CHECK(text.encoding == PdfWriter::Image::Encoding::FLATE);
  BOOST_CHECK(text.isMask);
  BOOST_CHECK_EQUAL(text.bitsPerComponent, 1);
}

BOOST_AUTO_TEST_CASE(test_jpeg2000) {
  // A photo-like image, so that the quality makes a difference.
  QImage rgb(96, 64, QImage::Format_RGB32);
  for (int y = 0; y < rgb.height(); ++y) {
    for (int x = 0; x < rgb.width(); ++x) {
      rgb.setPixel(x, y, qRgb((x * 37 + y * 11) & 255, (x * 13 ^ y * 29) & 255, (x * y) & 255));
    }
  }
  const QImage gray = rgb.convertToFormat(QImage::Format_Grayscale8);
  auto decode = [](const QByteArray& jp2) {
    QBuffer buffer;
    buffer.setData(jp2);
    buffer.open(QIODevice::ReadOnly);
    return Jp2Reader::readImage(buffer);
  };
  const QByteArray jp2Signature = QByteArray::fromHex("0000000c6a5020200d0a870a");

  // 100 is lossless.
  int components = 0;
  QByteArray data = PdfImageEncoder::encodeJpeg2000(rgb, 100, &components);
  BOOST_REQUIRE(data.startsWith(jp2Signature));
  BOOST_CHECK_EQUAL(components, 3);
  QImage decoded = decode(data);
  BOOST_REQUIRE(decoded.size() == rgb.size());
  BOOST_CHECK(decoded.convertToFormat(QImage::Format_RGB32) == rgb);

  data = PdfImageEncoder::encodeJpeg2000(gray, 100, &components);
  BOOST_REQUIRE(!data.isEmpty());
  BOOST_CHECK_EQUAL(components, 1);
  decoded = decode(data);
  BOOST_REQUIRE(decoded.size() == gray.size());
  BOOST_CHECK(decoded.convertToFormat(QImage::Format_Grayscale8) == gray);

  // Lower quality makes smaller files.
  const QByteArray low = PdfImageEncoder::encodeJpeg2000(rgb, 20, &components);
  const QByteArray high = PdfImageEncoder::encodeJpeg2000(rgb, 90, &components);
  BOOST_REQUIRE(!low.isEmpty());
  BOOST_REQUIRE(!high.isEmpty());
  BOOST_CHECK(low.size() < high.size());
  BOOST_CHECK(high.size() < PdfImageEncoder::encodeJpeg2000(rgb, 100, &components).size());

  // Tiny images work, too.
  QImage tiny(1, 1, QImage::Format_RGB32);
  tiny.fill(Qt::white);
  BOOST_CHECK(!PdfImageEncoder::encodeJpeg2000(tiny, 85, &components).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_prepare_jpeg2000_page) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString grayFile = dir.filePath("gray.tif");
  BOOST_REQUIRE(writeLosslessTiff(grayFile, makeGray(40, 30, 300)));
  ExportPage page(grayFile, QString(), QString(), false);
  page.analyze();

  ExportOptions options;
  options.pdf.colorCompression = PdfCompression::JPEG2000;
  PdfWriter::Page result;
  QStringList errors;
  BOOST_REQUIRE(ExportJob::preparePage(page, options, &result, &errors));
  BOOST_REQUIRE_EQUAL(result.images.size(), 1u);
  BOOST_CHECK(result.images[0].encoding == PdfWriter::Image::Encoding::JPX);
  BOOST_CHECK_EQUAL(result.images[0].components, 1);

  // JPEG 2000 needs PDF 1.5, which the catalog then states.
  QBuffer buffer;
  BOOST_REQUIRE(buffer.open(QIODevice::WriteOnly));
  PdfWriter writer(buffer);
  BOOST_REQUIRE(writer.begin());
  BOOST_REQUIRE(writer.addPage(result));
  BOOST_REQUIRE(writer.finish());
  const QByteArray pdf = buffer.data();
  checkStructure(pdf, 1);
  BOOST_CHECK(pdf.contains("/ColorSpace /DeviceGray /Filter /JPXDecode /Length "));
  BOOST_CHECK(pdf.contains("/Version /1.5 >>"));

  // Without JPEG 2000, there is no version in the catalog.
  options.pdf.colorCompression = PdfCompression::JPEG;
  BOOST_REQUIRE(ExportJob::preparePage(page, options, &result, &errors));
  QBuffer jpegBuffer;
  BOOST_REQUIRE(jpegBuffer.open(QIODevice::WriteOnly));
  PdfWriter jpegWriter(jpegBuffer);
  BOOST_REQUIRE(jpegWriter.begin());
  BOOST_REQUIRE(jpegWriter.addPage(result));
  BOOST_REQUIRE(jpegWriter.finish());
  BOOST_CHECK(!jpegBuffer.data().contains("/Version"));
}

BOOST_AUTO_TEST_CASE(test_lossy_compressions) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  auto write = [](const QString& path, const QImage& image, const int colorCompression) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly)
           && TiffWriter::writeImage(file, image, {COMPRESSION_CCITTFAX4, colorCompression, 85});
  };

  // The compression of the output file is read from the file.
  const QString lzwFile = dir.filePath("lzw.tif");
  BOOST_REQUIRE(write(lzwFile, makeGray(40, 30, 300), COMPRESSION_LZW));
  ExportPage lzwPage(lzwFile, QString(), QString(), false);
  lzwPage.analyze();
  BOOST_CHECK_EQUAL(lzwPage.pictureCompression(), COMPRESSION_LZW);
  BOOST_CHECK(!ExportPage::isLossyTiffCompression(lzwPage.pictureCompression()));

  const QString jpegFile = dir.filePath("jpeg.tif");
  BOOST_REQUIRE(write(jpegFile, makeGray(40, 30, 300), COMPRESSION_JPEG));
  ExportPage jpegPage(jpegFile, QString(), QString(), false);
  jpegPage.analyze();
  BOOST_REQUIRE_EQUAL(jpegPage.kind(), ExportPage::IMAGE);
  BOOST_CHECK_EQUAL(jpegPage.pictureCompression(), COMPRESSION_JPEG);
  BOOST_CHECK(ExportPage::isLossyTiffCompression(jpegPage.pictureCompression()));

  // With split output, the picture is the background layer and the text the foreground layer.
  const QString mainFile = dir.filePath("page.tif");
  const QString fgFile = dir.filePath("fg.tif");
  const QString bgFile = dir.filePath("bg.tif");
  BOOST_REQUIRE(write(fgFile, makeBitonal(40, 30, 300), COMPRESSION_LZW));
  BOOST_REQUIRE(write(bgFile, makeGray(40, 30, 300), COMPRESSION_JPEG));
  BOOST_REQUIRE(write(mainFile, makeGray(40, 30, 300), COMPRESSION_LZW));
  ExportPage splitPage(mainFile, fgFile, bgFile, true);
  splitPage.analyze();
  BOOST_REQUIRE_EQUAL(splitPage.kind(), ExportPage::MRC);
  BOOST_CHECK_EQUAL(splitPage.pictureCompression(), COMPRESSION_JPEG);
  BOOST_CHECK_EQUAL(splitPage.textCompression(), COMPRESSION_CCITTFAX4);
  BOOST_CHECK(!splitPage.isWithoutSplitOutput());

  // Split output files that don't match: the page is a single image with the compression of its output file.
  const QString smallFgFile = dir.filePath("small_fg.tif");
  BOOST_REQUIRE(write(smallFgFile, makeBitonal(20, 15, 300), COMPRESSION_LZW));
  ExportPage staleSplitPage(mainFile, smallFgFile, bgFile, true);
  staleSplitPage.analyze();
  BOOST_REQUIRE_EQUAL(staleSplitPage.kind(), ExportPage::IMAGE);
  BOOST_CHECK_EQUAL(staleSplitPage.pictureCompression(), COMPRESSION_LZW);
  BOOST_CHECK(!staleSplitPage.warning().isEmpty());
  BOOST_CHECK(!staleSplitPage.isWithoutSplitOutput());

  // Only a mixed page without split output files is told so.
  ExportPage mixedPage(mainFile, dir.filePath("none_fg.tif"), dir.filePath("none_bg.tif"), true);
  mixedPage.analyze();
  BOOST_CHECK(mixedPage.isWithoutSplitOutput());
  BOOST_CHECK(mixedPage.warning().isEmpty());
  ExportPage colorPage(mainFile, dir.filePath("none_fg.tif"), dir.filePath("none_bg.tif"), false);
  colorPage.analyze();
  BOOST_CHECK(!colorPage.isWithoutSplitOutput());

  // A black and white output file has no split output, whatever the color mode.
  const QString bitonalFile = dir.filePath("bitonal.tif");
  BOOST_REQUIRE(write(bitonalFile, makeBitonal(40, 30, 300), COMPRESSION_LZW));
  ExportPage bitonalPage(bitonalFile, QString(), QString(), true);
  bitonalPage.analyze();
  BOOST_REQUIRE_EQUAL(bitonalPage.kind(), ExportPage::BITONAL);
  BOOST_CHECK_EQUAL(bitonalPage.pictureCompression(), COMPRESSION_CCITTFAX4);
  BOOST_CHECK(!bitonalPage.isWithoutSplitOutput());

  // A page that isn't output yet has no compression.
  ExportPage missingPage(dir.filePath("missing.tif"), QString(), QString(), true);
  missingPage.analyze();
  BOOST_CHECK_EQUAL(missingPage.kind(), ExportPage::MISSING);
  BOOST_CHECK_EQUAL(missingPage.pictureCompression(), 0);
  BOOST_CHECK_EQUAL(missingPage.textCompression(), 0);
  BOOST_CHECK(!missingPage.isWithoutSplitOutput());

  // The names as in the TIFF Compression panel of the Output step.
  BOOST_CHECK_EQUAL(ExportPage::tiffCompressionName(COMPRESSION_OJPEG).toStdString(), "JPEG");
  BOOST_CHECK_EQUAL(ExportPage::tiffCompressionName(COMPRESSION_ADOBE_DEFLATE).toStdString(), "Deflate");
  BOOST_CHECK_EQUAL(ExportPage::tiffCompressionName(COMPRESSION_DEFLATE).toStdString(), "Deflate");
  BOOST_CHECK_EQUAL(ExportPage::tiffCompressionName(COMPRESSION_CCITTRLEW).toStdString(), "CCITT RLE");
  BOOST_CHECK_EQUAL(ExportPage::tiffCompressionName(12345).toStdString(), "method 12345");

  // The lossless methods.
  for (const int compression : {COMPRESSION_NONE, COMPRESSION_CCITTRLE, COMPRESSION_CCITTFAX3, COMPRESSION_PACKBITS,
                                COMPRESSION_LZMA, COMPRESSION_ZSTD}) {
    BOOST_CHECK(!ExportPage::isLossyTiffCompression(compression));
  }

  // Unknown methods count as lossy.
  BOOST_CHECK(ExportPage::isLossyTiffCompression(COMPRESSION_OJPEG));
  BOOST_CHECK(ExportPage::isLossyTiffCompression(12345));
  BOOST_CHECK(!ExportPage::isLossyTiffCompression(COMPRESSION_ADOBE_DEFLATE));

  // In the PDF, JPEG is lossy even at quality 100; JPEG 2000 is lossless there.
  BOOST_CHECK(isLossyPdfCompression(PdfCompression::JPEG, 100));
  BOOST_CHECK(!isLossyPdfCompression(PdfCompression::JPEG2000, 100));
  BOOST_CHECK(isLossyPdfCompression(PdfCompression::JPEG2000, 99));
  BOOST_CHECK(!isLossyPdfCompression(PdfCompression::DEFLATE, 50));
  BOOST_CHECK(!isLossyPdfCompression(PdfCompression::JBIG2, 50));
  BOOST_CHECK(!isLossyPdfCompression(PdfCompression::CCITT_G4, 50));
}

// The export reads only its own output files back; a replaced one with a width beyond int gave a
// negative size.
BOOST_AUTO_TEST_CASE(a_tiff_wider_than_int_is_not_read_as_a_negative_size) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("wide.tif");
  BOOST_REQUIRE(writeTiffWithWidth(path, 0x80000001u));
  QSize size;
  int bitsPerPixel = 0;
  const bool read = PdfImageEncoder::readTiffInfo(path, &size, &bitsPerPixel);
  BOOST_CHECK(!read);
}

BOOST_AUTO_TEST_CASE(test_deflate_rejects_non_positive_or_overflowing_dimensions) {
  const QByteArray samples(16, '\x7f');
  for (const bool predictors : {false, true}) {
    BOOST_CHECK(PdfImageEncoder::deflate(QByteArray(), 4, 4, 1, 8, predictors).isEmpty());
    BOOST_CHECK(PdfImageEncoder::deflate(samples, 0, 4, 1, 8, predictors).isEmpty());
    BOOST_CHECK(PdfImageEncoder::deflate(samples, -1, 4, 1, 8, predictors).isEmpty());
    BOOST_CHECK(PdfImageEncoder::deflate(samples, 4, 0, 1, 8, predictors).isEmpty());
    BOOST_CHECK(PdfImageEncoder::deflate(samples, 4, 4, 0, 8, predictors).isEmpty());
    BOOST_CHECK(PdfImageEncoder::deflate(samples, 4, 4, 1, 0, predictors).isEmpty());
  }
  BOOST_CHECK(PdfImageEncoder::deflate(samples, std::numeric_limits<int>::max(), 1, 1, 8, true).isEmpty());
}

BOOST_AUTO_TEST_SUITE_END()
