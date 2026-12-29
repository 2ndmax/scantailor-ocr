// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PdfWriterTestHelpers.h"

namespace pdf_writer_test {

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

}  // namespace pdf_writer_test
