// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PdfWriterTestHelpers.h"

using namespace pdf_writer_test;

BOOST_AUTO_TEST_SUITE(PdfWriterTestSuite)

BOOST_AUTO_TEST_CASE(test_pdf_structure_and_page_size) {
  // The size of the test pages: 2384 x 4064 pixels at 600 dpi.
  const QImage page = makeBitonal(2384, 4064, 600);
  const QSizeF pageSize(2384 * 72.0 / 600, 4064 * 72.0 / 600);

  PdfWriter::Image bitonal;
  bitonal.encoding = PdfWriter::Image::Encoding::CCITT_G4;
  bitonal.data = PdfImageEncoder::encodeG4(page);
  bitonal.width = page.width();
  bitonal.height = page.height();
  bitonal.rect = QRectF(QPointF(0, 0), pageSize);
  BOOST_REQUIRE(!bitonal.data.isEmpty());

  PdfWriter::Image picture;
  picture.encoding = PdfWriter::Image::Encoding::JPEG;
  picture.data = PdfImageEncoder::encodeJpeg(makeGray(100, 50, 300), 75, &picture.components);
  picture.width = 100;
  picture.height = 50;
  picture.rect = QRectF(10, 20, 24, 12);

  PdfWriter::Image mask = bitonal;
  mask.isMask = true;

  QBuffer buffer;
  buffer.open(QIODevice::WriteOnly);
  PdfWriter writer(buffer);
  writer.setProducer("Test");
  BOOST_REQUIRE(writer.begin());
  BOOST_REQUIRE(writer.addPage({pageSize, {bitonal}, {}}));
  BOOST_REQUIRE(writer.addPage({pageSize, {picture, mask}, {}}));
  BOOST_REQUIRE(writer.finish());
  BOOST_CHECK_EQUAL(writer.pageCount(), 2);

  const QByteArray pdf = buffer.data();
  checkStructure(pdf, 2);
  // 2384 x 4064 pixels at 600 dpi are 286.08 x 487.68 points.
  BOOST_CHECK(pdf.contains("/MediaBox [0 0 286.08 487.68]"));
  BOOST_CHECK(pdf.contains("/Filter /CCITTFaxDecode /DecodeParms << /K -1 /Columns 2384 /Rows 4064 >>"));
  BOOST_CHECK(pdf.contains("/ImageMask true"));
  BOOST_CHECK(pdf.contains("/ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /DCTDecode"));
  BOOST_CHECK(pdf.contains("/Producer <FEFF0054006500730074>"));
  BOOST_CHECK(!pdf.contains("/Metadata"));
  BOOST_CHECK(!pdf.contains("/OutputIntents"));
}

BOOST_AUTO_TEST_CASE(test_pdf_a) {
  const QSizeF pageSize(200, 100);
  PdfWriter::Image picture;
  picture.encoding = PdfWriter::Image::Encoding::JPEG;
  picture.data = PdfImageEncoder::encodeJpeg(makeGray(100, 50, 300), 75, &picture.components);
  picture.width = 100;
  picture.height = 50;
  picture.rect = QRectF(QPointF(0, 0), pageSize);

  QBuffer buffer;
  buffer.open(QIODevice::WriteOnly);
  PdfWriter writer(buffer);
  writer.setProducer("A & B");
  writer.setPdfA(true);
  BOOST_REQUIRE(writer.begin());
  BOOST_REQUIRE(writer.addPage({pageSize, {picture}, {}}));
  BOOST_REQUIRE(writer.finish());

  const QByteArray pdf = buffer.data();
  checkStructure(pdf, 1);
  BOOST_CHECK(pdf.contains("/OutputIntents [ << /Type /OutputIntent /S /GTS_PDFA1 "));
  BOOST_CHECK(pdf.contains("/N 3 /Filter /FlateDecode"));
  // The metadata stream must not be compressed.
  BOOST_CHECK(pdf.contains("/Type /Metadata /Subtype /XML /Length "));
  BOOST_CHECK(pdf.contains("<pdfaid:part>2</pdfaid:part>"));
  BOOST_CHECK(pdf.contains("<pdfaid:conformance>B</pdfaid:conformance>"));
  BOOST_CHECK(pdf.contains("<pdf:Producer>A &amp; B</pdf:Producer>"));

  // The creation date is the same in the info dictionary and in the metadata.
  const qsizetype infoDate = pdf.indexOf("/CreationDate (D:");
  const qsizetype xmpDate = pdf.indexOf("<xmp:CreateDate>");
  BOOST_REQUIRE((infoDate >= 0) && (xmpDate >= 0));
  const QByteArray info = pdf.mid(infoDate + 17, 14);
  const QDateTime xmp = QDateTime::fromString(QString::fromLatin1(pdf.mid(xmpDate + 16, 19)), Qt::ISODate);
  BOOST_CHECK_EQUAL(info.toStdString(), xmp.toString("yyyyMMddHHmmss").toStdString());
}

// Runs only if CMake found veraPDF, see CMakeLists.txt.
BOOST_AUTO_TEST_CASE(test_pdf_a_with_verapdf, *boost::unit_test::precondition(hasVerapdf)) {
  const QString verapdf = qEnvironmentVariable("VERAPDF");
  BOOST_REQUIRE(!verapdf.isEmpty());

  // Every kind of image the writer knows, and a text layer.
  const QSizeF pageSize(300, 200);
  QImage color(120, 80, QImage::Format_RGB888);
  for (int y = 0; y < color.height(); ++y) {
    for (int x = 0; x < color.width(); ++x) {
      color.setPixel(x, y, qRgb(x * 2, y * 3, 128));
    }
  }
  const QImage bitonal = makeBitonal(300, 200, 72);
  const QImage palette = makePalette(60, 40, 72);
  std::vector<PdfWriter::Image> images;
  auto addImage = [&images](PdfWriter::Image image, const QImage& source, const QRectF& rect) {
    image.width = source.width();
    image.height = source.height();
    image.rect = rect;
    BOOST_REQUIRE(!image.data.isEmpty());
    images.push_back(image);
  };
  PdfWriter::Image image;
  image.encoding = PdfWriter::Image::Encoding::JPEG;
  image.data = PdfImageEncoder::encodeJpeg(color, 80, &image.components);
  addImage(image, color, QRectF(0, 0, 100, 100));
  image = PdfWriter::Image();
  image.encoding = PdfWriter::Image::Encoding::JPX;
  image.data = PdfImageEncoder::encodeJpeg2000(color, 80, &image.components);
  addImage(image, color, QRectF(100, 0, 100, 100));
  image = PdfWriter::Image();
  image.encoding = PdfWriter::Image::Encoding::JPX;
  const QImage gray = makeGray(40, 40, 72);
  image.data = PdfImageEncoder::encodeJpeg2000(gray, 80, &image.components);
  addImage(image, gray, QRectF(200, 0, 100, 100));
  image = PdfWriter::Image();
  image.encoding = PdfWriter::Image::Encoding::FLATE;
  const QByteArray samples
      = PdfImageEncoder::rawSamples(palette, &image.components, &image.bitsPerComponent, &image.palette);
  image.data = PdfImageEncoder::deflate(samples, palette.width(), palette.height(), image.components,
                                        image.bitsPerComponent, false);
  addImage(image, palette, QRectF(0, 100, 100, 100));
  image = PdfWriter::Image();
  image.encoding = PdfWriter::Image::Encoding::CCITT_G4;
  image.data = PdfImageEncoder::encodeG4(bitonal);
  addImage(image, bitonal, QRectF(100, 100, 100, 100));
  image = PdfWriter::Image();
  image.encoding = PdfWriter::Image::Encoding::JBIG2;
  image.data = PdfImageEncoder::encodeJbig2(bitonal);
  image.isMask = true;
  addImage(image, bitonal, QRectF(0, 0, 300, 200));

  PdfWriter::Page page{pageSize, images, {}};
  page.words.push_back({QStringLiteral(u"Grüße "), QPointF(10, 50), 60, 12});
  page.words.push_back({QStringLiteral("ScanTailor"), QPointF(75, 50), 70, 12});

  QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  const QString path = tempDir.filePath("pdfa.pdf");
  QFile file(path);
  BOOST_REQUIRE(file.open(QIODevice::WriteOnly));
  PdfWriter writer(file);
  writer.setProducer("ScanTailor OCR");
  writer.setPdfA(true);
  BOOST_REQUIRE(writer.begin());
  BOOST_REQUIRE(writer.addPage(page));
  BOOST_REQUIRE(writer.finish());
  file.close();

  QProcess process;
  process.setProcessChannelMode(QProcess::MergedChannels);
  process.start(verapdf, {"--flavour", "2b", "--format", "text", path});
  BOOST_REQUIRE(process.waitForFinished(300000));
  const QString output = QString::fromLocal8Bit(process.readAll());
  BOOST_CHECK_MESSAGE(process.exitStatus() == QProcess::NormalExit, output.toStdString());
  BOOST_CHECK_MESSAGE(process.exitCode() == 0,
                      ("veraPDF exited with code " + std::to_string(process.exitCode()) + ": " + output.toStdString()));
  BOOST_CHECK_MESSAGE(output.startsWith("PASS "), output.toStdString());
}

BOOST_AUTO_TEST_CASE(test_text_layer) {
  const QSizeF pageSize(200, 300);
  PdfWriter::Image image;
  image.encoding = PdfWriter::Image::Encoding::CCITT_G4;
  const QImage bitonal = makeBitonal(100, 150, 36);
  image.data = PdfImageEncoder::encodeG4(bitonal);
  image.width = bitonal.width();
  image.height = bitonal.height();
  image.rect = QRectF(QPointF(0, 0), pageSize);

  PdfWriter::Word word;
  // "Grüße ", spelled out so the source file encoding doesn't matter.
  word.text = QString("Gr") + QChar(0x00FC) + QChar(0x00DF) + QString("e ");
  word.origin = QPointF(20, 100);
  word.width = 60;
  word.fontSize = 10;
  PdfWriter::Word second = word;
  second.text = "Ab";
  second.origin = QPointF(90, 100);

  QBuffer buffer;
  buffer.open(QIODevice::WriteOnly);
  PdfWriter writer(buffer);
  BOOST_REQUIRE(writer.begin());
  BOOST_REQUIRE(writer.addPage({pageSize, {image}, {word, second}}));
  BOOST_REQUIRE(writer.addPage({pageSize, {image}, {word}}));
  BOOST_REQUIRE(writer.addPage({pageSize, {image}, {}}));
  BOOST_REQUIRE(writer.finish());

  const QByteArray pdf = buffer.data();
  checkStructure(pdf, 3);
  // The font is embedded once and used by the pages with text only.
  BOOST_CHECK_EQUAL(pdf.count("/Subtype /Type0"), 1);
  BOOST_CHECK_EQUAL(pdf.count("/FontFile2 "), 1);
  BOOST_CHECK_EQUAL(pdf.count("/Font << /F0 "), 2);
  BOOST_CHECK(pdf.contains("/ToUnicode "));
  // The embedded font file is the GlyphLessFont, and /Length1 gives its uncompressed size.
  const QByteArray font = glyphLessFontData();
  const qsizetype fontPos = pdf.indexOf("/Length1 ");
  BOOST_REQUIRE(fontPos > 0);
  BOOST_CHECK(pdf.mid(fontPos).startsWith("/Length1 " + QByteArray::number(font.size()) + " "));
  BOOST_CHECK(inflateStream(pdf, fontPos) == font);

  // The content streams are compressed.
  const QByteArray content = firstPageContent(pdf);
  BOOST_REQUIRE(!content.isEmpty());
  BOOST_CHECK(content.contains("BT\n3 Tr\n/F0 10 Tf\n"));
  // "Grüße" is 5 characters, half an em each: 25 points stretched to 60 points. The trailing space comes after.
  BOOST_CHECK(content.contains("240 Tz\n1 0 0 1 20 200 Tm\n<0047007200FC00DF00650020> Tj\n"));
  // "Ab" without a space: 10 points stretched to 60 points.
  BOOST_CHECK(content.contains("600 Tz\n1 0 0 1 90 200 Tm\n<00410062> Tj\nET\n"));
}

// ISO 32000-1, 9.10.3: a bfrange may only count up the last byte of its destination,
// so <0000> <FFFF> <0000> leaves every character from U+0100 on undefined.
BOOST_AUTO_TEST_CASE(test_to_unicode_cmap_follows_bfrange_rule) {
  PdfWriter::Word word;
  word.text = "A";
  word.origin = QPointF(20, 100);
  word.width = 10;
  word.fontSize = 10;
  QBuffer buffer;
  buffer.open(QIODevice::WriteOnly);
  PdfWriter writer(buffer);
  BOOST_REQUIRE(writer.begin());
  BOOST_REQUIRE(writer.addPage({QSizeF(200, 300), {}, {word}}));
  BOOST_REQUIRE(writer.finish());
  const QByteArray pdf = buffer.data();

  const QByteArray ref = "/ToUnicode ";
  const qsizetype refPos = pdf.indexOf(ref);
  BOOST_REQUIRE(refPos > 0);
  const qsizetype idStart = refPos + ref.size();
  const QByteArray id = pdf.mid(idStart, pdf.indexOf(' ', idStart) - idStart);
  const qsizetype objectPos = pdf.indexOf("\n" + id + " 0 obj\n");
  BOOST_REQUIRE(objectPos > 0);
  const QString cmap = QString::fromLatin1(inflateStream(pdf, objectPos));
  BOOST_REQUIRE(cmap.contains("endcmap"));

  // Every block holds at most 100 entries, and together they map each code to itself.
  static const QRegularExpression block("(\\d+) beginbfrange\\n(.*?)endbfrange",
                                        QRegularExpression::DotMatchesEverythingOption);
  static const QRegularExpression entry("<([0-9A-F]{4})> <([0-9A-F]{4})> <([0-9A-F]{4})>");
  std::vector<bool> mapped(0x10000, false);
  for (auto blocks = block.globalMatch(cmap); blocks.hasNext();) {
    const auto b = blocks.next();
    int entries = 0;
    for (auto it = entry.globalMatch(b.captured(2)); it.hasNext(); ++entries) {
      const auto e = it.next();
      const int lo = e.captured(1).toInt(nullptr, 16);
      const int hi = e.captured(2).toInt(nullptr, 16);
      const int dst = e.captured(3).toInt(nullptr, 16);
      BOOST_CHECK_EQUAL(dst, lo);
      BOOST_CHECK_LE((dst & 0xff) + (hi - lo), 255);
      for (int code = lo; code <= hi; ++code) {
        mapped[code] = true;
      }
    }
    BOOST_CHECK_EQUAL(b.captured(1).toInt(), entries);
    BOOST_CHECK_LE(entries, 100);
  }
  BOOST_CHECK(std::all_of(mapped.begin(), mapped.end(), [](bool m) { return m; }));
}

// A NaN or infinite value would put "nan" or "inf" into the content stream.
BOOST_AUTO_TEST_CASE(test_non_finite_numbers) {
  BOOST_CHECK(PdfWriter::formatNumber(std::numeric_limits<double>::quiet_NaN()) == "0");
  BOOST_CHECK(PdfWriter::formatNumber(std::numeric_limits<double>::infinity()) == "0");
  BOOST_CHECK(PdfWriter::formatNumber(-std::numeric_limits<double>::infinity()) == "0");

  PdfWriter::Word word;
  word.text = "A";
  word.origin = QPointF(20, 100);
  word.width = std::numeric_limits<double>::quiet_NaN();
  word.fontSize = std::numeric_limits<double>::quiet_NaN();
  PdfWriter::Word infinite = word;
  infinite.width = 10;
  infinite.fontSize = std::numeric_limits<double>::infinity();
  QBuffer buffer;
  buffer.open(QIODevice::WriteOnly);
  PdfWriter writer(buffer);
  BOOST_REQUIRE(writer.begin());
  BOOST_REQUIRE(writer.addPage({QSizeF(200, 300), {}, {word, infinite}}));
  BOOST_REQUIRE(writer.finish());

  // The words are skipped, so the content stream holds no text operators.
  const QByteArray content = firstPageContent(buffer.data());
  BOOST_REQUIRE(!content.isEmpty());
  BOOST_CHECK(!content.contains("nan"));
  BOOST_CHECK(!content.contains("inf"));
  BOOST_CHECK(!content.contains(" Tj"));
}

BOOST_AUTO_TEST_CASE(test_export_job) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  std::vector<ExportPage> pages;
  for (int i = 0; i < 5; ++i) {
    const QString file = dir.filePath(QString("p%1.tif").arg(i));
    BOOST_REQUIRE(TiffWriter::writeImage(file, makeBitonal(200 + i, 300, 300)));
    pages.emplace_back(file, QString(), QString(), false);
    pages.back().analyze();
    BOOST_REQUIRE_EQUAL(pages.back().kind(), ExportPage::BITONAL);
  }

  ExportOptions options;
  options.threadCount = 3;
  const QString pdfFile = dir.filePath("out.pdf");
  ExportJob job(pages, ExportPaths::forPdfFile(pdfFile), options);
  job.run();
  BOOST_REQUIRE(job.succeeded());

  QFile file(pdfFile);
  BOOST_REQUIRE(file.open(QIODevice::ReadOnly));
  const QByteArray pdf = file.readAll();
  checkStructure(pdf, 5);
  // The pages are written in the given order, even though they are prepared in parallel. Each page
  // is searched after the previous one; a missing page stops the check, since a search from -1
  // would start at the end of the file and report every following page as well.
  qsizetype pos = 0;
  for (int i = 0; i < 5; ++i) {
    pos = pdf.indexOf("/Subtype /Image /Width " + QByteArray::number(200 + i) + ' ', pos);
    BOOST_REQUIRE_MESSAGE(pos >= 0, "page " << i << " missing or out of order");
    ++pos;
  }
  // JBIG2 is the default.
  BOOST_CHECK_EQUAL(pdf.count("/Filter /JBIG2Decode"), 5);

  // A missing page makes the export fail without leaving a file behind.
  pages.emplace_back(dir.filePath("missing.tif"), QString(), QString(), false);
  pages.back().analyze();
  const QString failedFile = dir.filePath("failed.pdf");
  ExportJob failing(pages, ExportPaths::forPdfFile(failedFile), options);
  failing.run();
  BOOST_CHECK(!failing.succeeded());
  BOOST_CHECK(!failing.errors().isEmpty());
  BOOST_CHECK(!QFile::exists(failedFile));
}

BOOST_AUTO_TEST_CASE(test_empty_page_writes_uncompressed_content_stream) {
  QBuffer buffer;
  BOOST_REQUIRE(buffer.open(QIODevice::WriteOnly));
  PdfWriter writer(buffer);
  BOOST_REQUIRE(writer.begin());
  BOOST_REQUIRE(writer.addPage(PdfWriter::Page{QSizeF(200, 300), {}, {}}));
  BOOST_REQUIRE(writer.finish());

  const QByteArray pdf = buffer.data();
  BOOST_CHECK(pdf.contains("<< /Length 0 >>\nstream\n\nendstream\n"));
  BOOST_CHECK(!pdf.contains("/Filter /FlateDecode"));
}

BOOST_AUTO_TEST_SUITE_END()
