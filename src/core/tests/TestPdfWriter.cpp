// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ExportJob.h>
#include <ExportPage.h>
#include <GlyphLessFont.h>
#include <Jp2Reader.h>
#include <PdfImageEncoder.h>
#include <PdfWriter.h>
#include <TiffReader.h>
#include <TiffWriter.h>
#include <tiffio.h>

#include <QBuffer>
#include <QDateTime>
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "TestHelpers.h"
#include "TestTiffFile.h"

namespace {
const double kMetersPerInch = 0.0254;

QImage makeBitonal(const int width, const int height, const int dpi) {
  QImage image = Tests::whiteMonoImage(width, height);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      // A pattern with long and short runs, like text.
      if (((x / 7 + y / 5) % 3 == 0) || ((x * y) % 11 == 0)) {
        image.setPixel(x, y, 1);
      }
    }
  }
  image.setDotsPerMeterX(static_cast<int>(std::lround(dpi / kMetersPerInch)));
  image.setDotsPerMeterY(static_cast<int>(std::lround(dpi / kMetersPerInch)));
  return image;
}

QImage makeGray(const int width, const int height, const int dpi) {
  QImage image(width, height, QImage::Format_Grayscale8);
  image.fill(255);
  image.setDotsPerMeterX(static_cast<int>(std::lround(dpi / kMetersPerInch)));
  image.setDotsPerMeterY(static_cast<int>(std::lround(dpi / kMetersPerInch)));
  return image;
}

/** Wraps raw G4 data into a TIFF file, so that libtiff can decode it again. */
bool writeG4Tiff(const QString& path, const QByteArray& g4, const int width, const int height) {
  TIFF* tif = Tests::openTiffFile(path, "w");
  if (!tif) {
    return false;
  }
  TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, static_cast<uint32_t>(width));
  TIFFSetField(tif, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(height));
  TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, static_cast<uint16_t>(1));
  TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(1));
  TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE);
  TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4);
  TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, static_cast<uint32_t>(height));
  const bool ok = TIFFWriteRawStrip(tif, 0, const_cast<char*>(g4.constData()), g4.size()) == g4.size();
  TIFFClose(tif);
  return ok;
}

/** A TIFF header with the given width and a few bytes of image data, far too little for it. */
bool writeTiffWithWidth(const QString& path, const uint32_t width) {
  TIFF* tif = Tests::openTiffFile(path, "w");
  if (!tif) {
    return false;
  }
  TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
  TIFFSetField(tif, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(1));
  TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, static_cast<uint16_t>(1));
  TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(1));
  TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE);
  TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
  TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, static_cast<uint32_t>(1));
  char data[16] = {};
  const bool ok = TIFFWriteRawStrip(tif, 0, data, sizeof(data)) == sizeof(data);
  TIFFClose(tif);
  return ok;
}

/** Checks that every object the cross-reference table points to starts there. */
void checkStructure(const QByteArray& pdf, const int expectedPages) {
  BOOST_REQUIRE(pdf.startsWith("%PDF-1.4\n"));
  BOOST_REQUIRE(pdf.endsWith("%%EOF\n"));

  const qsizetype startxrefPos = pdf.lastIndexOf("startxref\n");
  BOOST_REQUIRE(startxrefPos > 0);
  const QByteArray offsetLine = pdf.mid(startxrefPos + 10).split('\n').first();
  const int xrefPos = offsetLine.toInt();
  BOOST_REQUIRE(pdf.mid(xrefPos, 5) == "xref\n");

  const QList<QByteArray> header = pdf.mid(xrefPos + 5).split('\n').first().split(' ');
  BOOST_REQUIRE(header.size() == 2);
  const int objectCount = header[1].toInt();
  BOOST_REQUIRE(objectCount > 1);

  const qsizetype entriesPos = pdf.indexOf('\n', xrefPos + 5) + 1;
  BOOST_CHECK(pdf.mid(entriesPos, 20) == "0000000000 65535 f \n");
  for (int id = 1; id < objectCount; ++id) {
    const QByteArray entry = pdf.mid(entriesPos + id * 20, 20);
    BOOST_REQUIRE(entry.endsWith(" 00000 n \n"));
    const int offset = entry.left(10).toInt();
    const QByteArray expected = QByteArray::number(id) + " 0 obj\n";
    BOOST_CHECK_MESSAGE(pdf.mid(offset, expected.size()) == expected, "object " << id);
  }

  BOOST_CHECK(pdf.contains("/Size " + QByteArray::number(objectCount) + ' '));
  BOOST_CHECK(pdf.contains("/Count " + QByteArray::number(expectedPages) + " >>"));
  BOOST_CHECK_EQUAL(pdf.count("/Type /Page "), expectedPages);
}

/** A palette image with three colours, as posterizing produces. */
QImage makePalette(const int width, const int height, const int dpi) {
  QImage image(width, height, QImage::Format_Indexed8);
  image.setColorTable({qRgb(255, 255, 255), qRgb(200, 0, 0), qRgb(0, 0, 160)});
  image.fill(0);
  image.setDotsPerMeterX(static_cast<int>(std::lround(dpi / kMetersPerInch)));
  image.setDotsPerMeterY(static_cast<int>(std::lround(dpi / kMetersPerInch)));
  return image;
}

/** Writes a TIFF file losslessly, whatever compression the user has chosen. */
bool writeLosslessTiff(const QString& path, const QImage& image) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly)
         && TiffWriter::writeImage(file, image, {COMPRESSION_CCITTFAX4, COMPRESSION_LZW, 85});
}

/** Unpacks a zlib stream of FlateDecode. */
QByteArray inflate(const QByteArray& zlib, const int size) {
  // qUncompress() expects the uncompressed size in front, big endian.
  QByteArray data;
  data.append(static_cast<char>((size >> 24) & 0xFF));
  data.append(static_cast<char>((size >> 16) & 0xFF));
  data.append(static_cast<char>((size >> 8) & 0xFF));
  data.append(static_cast<char>(size & 0xFF));
  data.append(zlib);
  return qUncompress(data);
}

/** Reverses the PNG predictors of rows with a leading filter type byte. */
QByteArray unpredict(const QByteArray& filtered, const int bytesPerRow, const int bytesPerPixel, const int height) {
  BOOST_REQUIRE_GE(bytesPerRow, 0);
  BOOST_REQUIRE_GE(bytesPerPixel, 0);
  BOOST_REQUIRE_GE(height, 0);
  BOOST_REQUIRE_EQUAL(filtered.size(), static_cast<qsizetype>(height) * (bytesPerRow + 1));

  QByteArray out(static_cast<qsizetype>(bytesPerRow) * height, 0);
  for (int y = 0; y < height; ++y) {
    const auto* src = reinterpret_cast<const uchar*>(filtered.constData()) + y * (bytesPerRow + 1);
    auto* cur = reinterpret_cast<uchar*>(out.data()) + y * bytesPerRow;
    const uchar* up = (y > 0) ? cur - bytesPerRow : nullptr;
    for (int i = 0; i < bytesPerRow; ++i) {
      const int a = (i >= bytesPerPixel) ? cur[i - bytesPerPixel] : 0;
      const int b = up ? up[i] : 0;
      const int c = (up && (i >= bytesPerPixel)) ? up[i - bytesPerPixel] : 0;
      int prediction = 0;
      switch (src[0]) {
        case 1:
          prediction = a;
          break;
        case 2:
          prediction = b;
          break;
        case 3:
          prediction = (a + b) / 2;
          break;
        case 4: {
          const int p = a + b - c;
          const int pa = std::abs(p - a);
          const int pb = std::abs(p - b);
          const int pc = std::abs(p - c);
          prediction = ((pa <= pb) && (pa <= pc)) ? a : (pb <= pc) ? b : c;
          break;
        }
        default:
          break;
      }
      cur[i] = static_cast<uchar>(src[1 + i] + prediction);
    }
  }
  return out;
}

// Unpacks the compressed stream whose "/Length " entry starts at or after \p from.
QByteArray inflateStream(const QByteArray& pdf, const qsizetype from) {
  BOOST_REQUIRE_GE(from, 0);
  const QByteArray lengthKey = "/Length ";
  const qsizetype lengthPos = pdf.indexOf(lengthKey, from);
  BOOST_REQUIRE_GE(lengthPos, 0);
  const qsizetype lengthStart = lengthPos + lengthKey.size();
  const qsizetype lengthEnd = pdf.indexOf(' ', lengthStart);
  BOOST_REQUIRE_GT(lengthEnd, lengthStart);
  bool ok = false;
  const int length = pdf.mid(lengthStart, lengthEnd - lengthStart).toInt(&ok);
  BOOST_REQUIRE(ok && (length >= 0));
  const QByteArray streamKey = "stream\n";
  const qsizetype streamPos = pdf.indexOf(streamKey, lengthStart);
  BOOST_REQUIRE_GE(streamPos, 0);
  const qsizetype dataStart = streamPos + streamKey.size();
  BOOST_REQUIRE_LE(dataStart + length, pdf.size());
  // inflate() needs the uncompressed size; a generous upper bound will do.
  return inflate(pdf.mid(dataStart, length), 1 << 20);
}

// The content stream of the first page, written right before the page.
QByteArray firstPageContent(const QByteArray& pdf) {
  const qsizetype pagePos = pdf.indexOf("/Type /Page ");
  if (pagePos < 0) {
    return QByteArray();
  }
  const qsizetype contentPos = pdf.lastIndexOf("/Filter /FlateDecode /Length ", pagePos);
  return (contentPos >= 0) ? inflateStream(pdf, contentPos) : QByteArray();
}

boost::test_tools::assertion_result hasVerapdf(boost::unit_test::test_unit_id /*id*/) {
  if (!qEnvironmentVariable("VERAPDF").isEmpty()) {
    return true;
  }
  boost::test_tools::assertion_result result(false);
  result.message() << "VERAPDF environment variable is not set";
  return result;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(PdfWriterTestSuite)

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
