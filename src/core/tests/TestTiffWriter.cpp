// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ImageReaderTestHelpers.h"

using namespace image_reader_test;

namespace {
bool writeTiffWith(const QString& path, const QImage& image, const TiffWriter::Compression& compression) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    return false;
  }
  return TiffWriter::writeImage(file, image, compression);
}

struct WrittenTags {
  uint16_t compression = 0;
  uint16_t photometric = 0;
  uint16_t bitsPerSample = 0;
  // Without compression, libtiff has no predictor tag at all and reports 0.
  uint16_t predictor = PREDICTOR_NONE;
};

WrittenTags readWrittenTags(const QString& path) {
  WrittenTags tags;
  TIFF* tif = Tests::openTiffFile(path, "r");
  if (tif) {
    TIFFGetField(tif, TIFFTAG_COMPRESSION, &tags.compression);
    TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &tags.photometric);
    TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &tags.bitsPerSample);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PREDICTOR, &tags.predictor);
    if (tags.predictor == 0) {
      tags.predictor = PREDICTOR_NONE;
    }
    TIFFClose(tif);
  }
  return tags;
}

bool isNear(const QRgb actual, const QRgb expected, const int tolerance) {
  return (std::abs(qRed(actual) - qRed(expected)) <= tolerance)
         && (std::abs(qGreen(actual) - qGreen(expected)) <= tolerance)
         && (std::abs(qBlue(actual) - qBlue(expected)) <= tolerance);
}


QImage makePaletteImage(const int numColors) {
  QImage image(41, 30, QImage::Format_Indexed8);
  image.setColorCount(numColors);
  for (int i = 0; i < numColors; ++i) {
    image.setColor(i, qRgb((i * 53) & 255, (i * 97) & 255, 255 - i * 7));
  }
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      image.scanLine(y)[x] = static_cast<uint8_t>((x + y) % numColors);
    }
  }
  return image;
}

}  // namespace

BOOST_AUTO_TEST_SUITE(TiffWriterTestSuite)

BOOST_AUTO_TEST_CASE(test_tiff_writer_round_trip_and_failure) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  QImage image(50, 30, QImage::Format_Indexed8);
  image.setColorCount(256);
  for (int i = 0; i < 256; ++i) {
    image.setColor(i, qRgb(i, i, i));
  }
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      image.scanLine(y)[x] = static_cast<uint8_t>(x * 5 + y);
    }
  }

  const QString goodPath = dir.filePath("written.tif");
  BOOST_REQUIRE(TiffWriter::writeImage(goodPath, image));
  const QImage readBack = readTiff(goodPath);
  BOOST_REQUIRE(!readBack.isNull());
  BOOST_CHECK_EQUAL(grayAt(readBack, 7, 11), 7 * 5 + 11);

  // Writing into a directory that doesn't exist has to fail, be reported,
  // and must not leave a file behind.
  QStringList reported;
  const auto connection
      = QObject::connect(&ImageLoadErrorReporter::instance(), &ImageLoadErrorReporter::imageWriteFailed,
                         [&](const QString&, const QStringList& messages) { reported = messages; });
  const QString badPath = dir.filePath("missing/written.tif");
  BOOST_CHECK(!TiffWriter::writeImage(badPath, image));
  QObject::disconnect(connection);
  BOOST_CHECK(!reported.isEmpty());
  BOOST_CHECK(!QFile::exists(badPath));
}

BOOST_AUTO_TEST_CASE(test_tiff_writer_marks_alpha) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("alpha.tif");
  QImage image(20, 10, QImage::Format_ARGB32);
  image.fill(qRgba(200, 100, 50, 128));
  BOOST_REQUIRE(TiffWriter::writeImage(path, image));

  uint16_t count = 0;
  const uint16_t* kinds = nullptr;
  TIFF* tif = Tests::openTiffFile(path, "r");
  BOOST_REQUIRE(tif);
  const bool hasTag = TIFFGetField(tif, TIFFTAG_EXTRASAMPLES, &count, &kinds) != 0;
  const uint16_t kind = (hasTag && (count == 1)) ? kinds[0] : uint16_t(EXTRASAMPLE_UNSPECIFIED);
  TIFFClose(tif);
  BOOST_CHECK_EQUAL(kind, EXTRASAMPLE_UNASSALPHA);

  const QImage readBack = readTiff(path);
  BOOST_REQUIRE(!readBack.isNull());
  const QRgb px = readBack.convertToFormat(QImage::Format_ARGB32).pixel(7, 3);
  BOOST_CHECK_EQUAL(qAlpha(px), 128);
  BOOST_CHECK(isNear(px, qRgb(200, 100, 50), 2));
}

BOOST_AUTO_TEST_CASE(test_tiff_writer_jpeg_color_is_ycbcr) {
  if (!TIFFIsCODECConfigured(COMPRESSION_JPEG)) {
    BOOST_TEST_MESSAGE("libtiff has no JPEG support, skipped");
    return;
  }
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QRgb red = qRgb(200, 30, 30);
  const QRgb blue = qRgb(30, 60, 200);
  QImage image(64, 48, QImage::Format_RGB32);
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      image.setPixel(x, y, x < 32 ? red : blue);
    }
  }

  const QString path = dir.filePath("jpeg_color.tif");
  BOOST_REQUIRE(writeTiffWith(path, image, {COMPRESSION_CCITTFAX4, COMPRESSION_JPEG, 85}));
  const WrittenTags tags = readWrittenTags(path);
  BOOST_CHECK_EQUAL(tags.compression, COMPRESSION_JPEG);
  BOOST_CHECK_EQUAL(tags.photometric, PHOTOMETRIC_YCBCR);

  const QImage readBack = readTiff(path);
  BOOST_REQUIRE(!readBack.isNull());
  BOOST_CHECK(readBack.size() == image.size());
  // Lossy, so only roughly.
  BOOST_CHECK(isNear(readBack.pixel(10, 24), red, 16));
  BOOST_CHECK(isNear(readBack.pixel(54, 24), blue, 16));
}

BOOST_AUTO_TEST_CASE(test_tiff_writer_jpeg_quality) {
  if (!TIFFIsCODECConfigured(COMPRESSION_JPEG)) {
    BOOST_TEST_MESSAGE("libtiff has no JPEG support, skipped");
    return;
  }
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  // Fine detail, so the quality makes a difference.
  QImage image(128, 128, QImage::Format_RGB32);
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      image.setPixel(x, y, qRgb((x * 37 + y * 11) & 255, (x * 13 ^ y * 29) & 255, (x * y) & 255));
    }
  }

  const QString lowPath = dir.filePath("low.tif");
  const QString highPath = dir.filePath("high.tif");
  BOOST_REQUIRE(writeTiffWith(lowPath, image, {COMPRESSION_CCITTFAX4, COMPRESSION_JPEG, 20}));
  BOOST_REQUIRE(writeTiffWith(highPath, image, {COMPRESSION_CCITTFAX4, COMPRESSION_JPEG, 95}));
  BOOST_CHECK(QFileInfo(lowPath).size() < QFileInfo(highPath).size());
}

BOOST_AUTO_TEST_CASE(test_tiff_writer_jpeg_gray) {
  if (!TIFFIsCODECConfigured(COMPRESSION_JPEG)) {
    BOOST_TEST_MESSAGE("libtiff has no JPEG support, skipped");
    return;
  }
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  QImage image(64, 48, QImage::Format_Indexed8);
  image.setColorCount(256);
  for (int i = 0; i < 256; ++i) {
    image.setColor(i, qRgb(i, i, i));
  }
  for (int y = 0; y < image.height(); ++y) {
    std::memset(image.scanLine(y), 0, 32);
    std::memset(image.scanLine(y) + 32, 220, 32);
  }

  const QString path = dir.filePath("jpeg_gray.tif");
  BOOST_REQUIRE(writeTiffWith(path, image, {COMPRESSION_CCITTFAX4, COMPRESSION_JPEG, 85}));
  const WrittenTags tags = readWrittenTags(path);
  BOOST_CHECK_EQUAL(tags.compression, COMPRESSION_JPEG);
  BOOST_CHECK_EQUAL(tags.photometric, PHOTOMETRIC_MINISBLACK);

  const QImage readBack = readTiff(path);
  BOOST_REQUIRE(!readBack.isNull());
  BOOST_CHECK(std::abs(grayAt(readBack, 10, 24) - 0) < 12);
  BOOST_CHECK(std::abs(grayAt(readBack, 54, 24) - 220) < 12);
}

BOOST_AUTO_TEST_CASE(test_tiff_writer_jpeg_falls_back_to_lzw) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const TiffWriter::Compression jpeg{COMPRESSION_CCITTFAX4, COMPRESSION_JPEG, 85, COMPRESSION_JPEG};

  // A palette image, as posterizing produces. JPEG can't store it.
  QImage palette(40, 30, QImage::Format_Indexed8);
  palette.setColorCount(3);
  palette.setColor(0, qRgb(255, 255, 255));
  palette.setColor(1, qRgb(200, 0, 0));
  palette.setColor(2, qRgb(0, 0, 160));
  for (int y = 0; y < palette.height(); ++y) {
    for (int x = 0; x < palette.width(); ++x) {
      palette.scanLine(y)[x] = static_cast<uint8_t>((x / 10) % 3);
    }
  }
  const QString palettePath = dir.filePath("palette.tif");
  BOOST_REQUIRE(writeTiffWith(palettePath, palette, jpeg));
  const WrittenTags paletteTags = readWrittenTags(palettePath);
  BOOST_CHECK_EQUAL(paletteTags.compression, COMPRESSION_LZW);
  BOOST_CHECK_EQUAL(paletteTags.photometric, PHOTOMETRIC_PALETTE);
  const QImage paletteBack = readTiff(palettePath);
  BOOST_REQUIRE(!paletteBack.isNull());
  BOOST_CHECK(paletteBack.pixel(15, 5) == qRgb(200, 0, 0));
  BOOST_CHECK(paletteBack.pixel(25, 5) == qRgb(0, 0, 160));

  // JPEG can't store an alpha channel either.
  QImage alpha(20, 10, QImage::Format_ARGB32);
  alpha.fill(qRgba(10, 20, 30, 128));
  const QString alphaPath = dir.filePath("alpha.tif");
  BOOST_REQUIRE(writeTiffWith(alphaPath, alpha, jpeg));
  BOOST_CHECK_EQUAL(readWrittenTags(alphaPath).compression, COMPRESSION_LZW);
}

BOOST_AUTO_TEST_CASE(test_tiff_writer_bitonal_compressions) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  QImage image = Tests::whiteMonoImage(40, 30);
  for (int y = 5; y < 25; ++y) {
    for (int x = 8; x < 20; ++x) {
      image.setPixel(x, y, 1);
    }
  }

  for (const int method :
       {COMPRESSION_CCITTFAX4, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA, COMPRESSION_NONE}) {
    if (!TIFFIsCODECConfigured(uint16_t(method))) {
      continue;
    }
    const QString path = dir.filePath(QStringLiteral("bw_%1.tif").arg(method));
    BOOST_REQUIRE(writeTiffWith(path, image, {method, COMPRESSION_JPEG, 85}));
    BOOST_CHECK_EQUAL(readWrittenTags(path).compression, method);
    const QImage readBack = readTiff(path);
    BOOST_REQUIRE(!readBack.isNull());
    BOOST_CHECK_EQUAL(grayAt(readBack, 10, 10), 0);
    BOOST_CHECK_EQUAL(grayAt(readBack, 30, 10), 255);
  }
}

BOOST_AUTO_TEST_CASE(test_tiff_writer_palette_compression_and_depth) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  // The palette setting applies, not the one for color. An odd width tests the last half byte.
  for (const int method : {COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA, COMPRESSION_NONE}) {
    if (!TIFFIsCODECConfigured(uint16_t(method))) {
      continue;
    }
    for (const int numColors : {3, 16, 17}) {
      const QImage image = makePaletteImage(numColors);
      const QString path = dir.filePath(QStringLiteral("palette_%1_%2.tif").arg(method).arg(numColors));
      BOOST_REQUIRE(writeTiffWith(path, image, {COMPRESSION_CCITTFAX4, COMPRESSION_JPEG, 85, method}));
      const WrittenTags tags = readWrittenTags(path);
      BOOST_CHECK_EQUAL(tags.compression, method);
      BOOST_CHECK_EQUAL(tags.photometric, PHOTOMETRIC_PALETTE);
      BOOST_CHECK_EQUAL(tags.bitsPerSample, (numColors <= 16) ? 4 : 8);
      BOOST_CHECK_EQUAL(tags.predictor, PREDICTOR_NONE);

      const QImage readBack = readTiff(path);
      BOOST_REQUIRE(!readBack.isNull());
      for (const QPoint& p : {QPoint(0, 0), QPoint(1, 0), QPoint(40, 0), QPoint(40, 29), QPoint(17, 11)}) {
        BOOST_CHECK(readBack.pixel(p) == image.pixel(p));
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_tiff_writer_predictor) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  QImage color(64, 40, QImage::Format_RGB32);
  for (int y = 0; y < color.height(); ++y) {
    for (int x = 0; x < color.width(); ++x) {
      color.setPixel(x, y, qRgb(x * 4, y * 6, (x * y) & 255));
    }
  }
  QImage gray(64, 40, QImage::Format_Indexed8);
  gray.setColorCount(256);
  for (int i = 0; i < 256; ++i) {
    gray.setColor(i, qRgb(i, i, i));
  }
  for (int y = 0; y < gray.height(); ++y) {
    for (int x = 0; x < gray.width(); ++x) {
      gray.scanLine(y)[x] = static_cast<uint8_t>(x * 3 + y);
    }
  }

  for (const int method : {COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA, COMPRESSION_NONE}) {
    if (!TIFFIsCODECConfigured(uint16_t(method))) {
      continue;
    }
    const uint16_t expectedPredictor = (method == COMPRESSION_NONE) ? PREDICTOR_NONE : PREDICTOR_HORIZONTAL;

    const QString colorPath = dir.filePath(QStringLiteral("color_%1.tif").arg(method));
    BOOST_REQUIRE(writeTiffWith(colorPath, color, {COMPRESSION_CCITTFAX4, method, 85}));
    BOOST_CHECK_EQUAL(readWrittenTags(colorPath).predictor, expectedPredictor);
    const QImage colorBack = readTiff(colorPath);
    BOOST_REQUIRE(!colorBack.isNull());
    BOOST_CHECK(colorBack.pixel(37, 21) == color.pixel(37, 21));
    BOOST_CHECK(colorBack.pixel(63, 39) == color.pixel(63, 39));

    const QString grayPath = dir.filePath(QStringLiteral("gray_%1.tif").arg(method));
    BOOST_REQUIRE(writeTiffWith(grayPath, gray, {COMPRESSION_CCITTFAX4, method, 85}));
    const WrittenTags grayTags = readWrittenTags(grayPath);
    BOOST_CHECK_EQUAL(grayTags.photometric, PHOTOMETRIC_MINISBLACK);
    BOOST_CHECK_EQUAL(grayTags.predictor, expectedPredictor);
    const QImage grayBack = readTiff(grayPath);
    BOOST_REQUIRE(!grayBack.isNull());
    BOOST_CHECK_EQUAL(grayAt(grayBack, 37, 21), 37 * 3 + 21);
  }

  // Not for black and white images.
  QImage bw = Tests::whiteMonoImage(40, 30);
  const QString bwPath = dir.filePath("bw_lzw.tif");
  BOOST_REQUIRE(writeTiffWith(bwPath, bw, {COMPRESSION_LZW, COMPRESSION_LZW, 85}));
  BOOST_CHECK_EQUAL(readWrittenTags(bwPath).predictor, PREDICTOR_NONE);
}

BOOST_AUTO_TEST_CASE(test_tiff_writer_reader_odd_widths_format_matrix) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  uint32_t seed = 0x5CA1E0E5u;
  auto nextByte = [&seed]() -> uint8_t {
    seed = seed * 1664525u + 1013904223u;
    return static_cast<uint8_t>(seed >> 24);
  };

  for (const int w : {1, 7, 9, 31, 33, 65}) {
    const int h = 5;

    // 1-bit Mono (normal + inverted palette) and MonoLSB across lossless mono compressions.
    QImage mono = Tests::whiteMonoImage(w, h);
    QImage monoInv(w, h, QImage::Format_Mono);
    monoInv.setColorTable({qRgb(0, 0, 0), qRgb(255, 255, 255)});
    std::memset(monoInv.bits(), 0, static_cast<size_t>(monoInv.sizeInBytes()));
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        const bool black = (nextByte() & 1u) != 0;
        mono.setPixel(x, y, black ? 1 : 0);
        monoInv.setPixel(x, y, black ? 0 : 1);
      }
    }
    const QImage monoLsb = mono.convertToFormat(QImage::Format_MonoLSB);

    for (const uint16_t comp :
         {uint16_t(COMPRESSION_NONE), uint16_t(COMPRESSION_LZW), uint16_t(COMPRESSION_CCITTFAX4)}) {
      int idx = 0;
      for (const QImage& src : {mono, monoInv, monoLsb}) {
        const QString path = dir.filePath(QString("mono_%1_%2_%3.tif").arg(w).arg(comp).arg(idx++));
        BOOST_REQUIRE(writeTiffWith(path, src, {comp, COMPRESSION_LZW, 85}));
        const QImage back = readTiff(path);
        BOOST_REQUIRE(!back.isNull());
        BOOST_REQUIRE(back.size() == src.size());
        for (int y = 0; y < h; ++y) {
          for (int x = 0; x < w; ++x) {
            BOOST_REQUIRE_EQUAL(Tests::isBlack(back, x, y), Tests::isBlack(src, x, y));
          }
        }
      }
    }

    // 8-bit grayscale and 32-bit RGB across lossless color compressions.
    QImage gray(w, h, QImage::Format_Grayscale8);
    QImage rgb(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        const uint8_t g = nextByte();
        gray.scanLine(y)[x] = g;
        rgb.setPixel(x, y, qRgb(g, nextByte(), nextByte()));
      }
    }
    for (const uint16_t comp :
         {uint16_t(COMPRESSION_NONE), uint16_t(COMPRESSION_LZW), uint16_t(COMPRESSION_ADOBE_DEFLATE)}) {
      const QString gPath = dir.filePath(QString("gray_%1_%2.tif").arg(w).arg(comp));
      BOOST_REQUIRE(writeTiffWith(gPath, gray, {COMPRESSION_CCITTFAX4, comp, 85}));
      const QImage gBack = readTiff(gPath);
      BOOST_REQUIRE(!gBack.isNull());
      BOOST_REQUIRE(gBack.size() == gray.size());
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          BOOST_REQUIRE_EQUAL(grayAt(gBack, x, y), int(gray.scanLine(y)[x]));
        }
      }

      const QString cPath = dir.filePath(QString("rgb_%1_%2.tif").arg(w).arg(comp));
      BOOST_REQUIRE(writeTiffWith(cPath, rgb, {COMPRESSION_CCITTFAX4, comp, 85}));
      const QImage cBack = readTiff(cPath);
      BOOST_REQUIRE(!cBack.isNull());
      BOOST_REQUIRE(cBack.size() == rgb.size());
      const QImage cRgb = cBack.convertToFormat(QImage::Format_RGB32);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          BOOST_REQUIRE_EQUAL(cRgb.pixel(x, y), rgb.pixel(x, y));
        }
      }
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
