// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ImageReaderTestHelpers.h"

using namespace image_reader_test;

namespace {
// A codestream of just SOC and SIZ with one 8-bit component. Its fields are set by the tests.
struct SizSpec {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t tileWidth = 0;
  uint32_t tileHeight = 0;
  uint16_t numComps = 1;  // Csiz; the length of the marker always fits one component.
};

QByteArray sizOnlyCodestream(const SizSpec& spec) {
  QByteArray data;
  auto put16 = [&](const uint16_t v) {
    data.append(static_cast<char>(v >> 8));
    data.append(static_cast<char>(v & 0xFF));
  };
  auto put32 = [&](const uint32_t v) {
    put16(static_cast<uint16_t>(v >> 16));
    put16(static_cast<uint16_t>(v & 0xFFFF));
  };
  put16(0xFF4F);  // SOC
  put16(0xFF51);  // SIZ
  put16(41);      // Lsiz: 38 + 3 bytes for one component
  put16(0);       // Rsiz
  put32(spec.width);
  put32(spec.height);
  put32(0);  // XOsiz
  put32(0);  // YOsiz
  put32(spec.tileWidth);
  put32(spec.tileHeight);
  put32(0);  // XTOsiz
  put32(0);  // YTOsiz
  put16(spec.numComps);
  data.append("\x07\x01\x01", 3);  // Ssiz: 8 bits, XRsiz, YRsiz
  return data;
}

// Loads the codestream and checks that it was refused with \p expected before OpenJPEG saw it,
// and that reading its metadata refuses it as well.
void checkRefusedBeforeOpenJpeg(const QByteArray& codestream, const QString& expected) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("forged.j2k");
  BOOST_REQUIRE(Tests::writeFile(path, codestream));
  QImage image;
  const QStringList messages = loadMessages(path, image);
  BOOST_CHECK(image.isNull());
  BOOST_CHECK(messages.contains(expected));
  BOOST_CHECK(messages.filter(QStringLiteral("OpenJPEG")).isEmpty());

  // Adding the file refuses it for the same reason.
  ImageMetadataLoader::Status status;
  BOOST_CHECK(metadataMessages(path, status).contains(expected));
  BOOST_CHECK(status != ImageMetadataLoader::LOADED);
}
}  // namespace

// Within the size limit, OpenJPEG still allocates about 5.7 KB per tile and 1.1 KB per tile and
// component while reading the header, and decoding keeps 4 bytes per pixel and component; a forged
// header could ask for terabytes. These headers contain an error OpenJPEG stops at before
// allocating, so its error shows that it was asked.

BOOST_AUTO_TEST_SUITE(Jp2ReaderTestSuite)

BOOST_AUTO_TEST_CASE(test_jp2_gray_and_rgb) {
  for (const int numComps : {1, 3}) {
    for (const bool codestream : {false, true}) {
      QTemporaryDir dir;
      BOOST_REQUIRE(dir.isValid());
      const QString path = dir.filePath(codestream ? "image.j2k" : "image.jp2");
      BOOST_REQUIRE(writeJp2(path, 64, 48, numComps, codestream));

      QFile file(path);
      BOOST_REQUIRE(file.open(QIODevice::ReadOnly));
      BOOST_REQUIRE(Jp2Reader::canRead(file));

      std::vector<ImageMetadata> pages;
      BOOST_REQUIRE(Jp2Reader::readMetadata(file, [&](const ImageMetadata& m) { pages.push_back(m); })
                    == ImageMetadataLoader::LOADED);
      BOOST_REQUIRE_EQUAL(pages.size(), 1u);
      BOOST_CHECK(pages[0].size() == QSize(64, 48));

      const QImage image = Jp2Reader::readImage(file);
      BOOST_REQUIRE(!image.isNull());
      BOOST_CHECK(image.size() == QSize(64, 48));
      const QRgb px = image.pixel(10, 7);
      if (numComps == 1) {
        BOOST_CHECK(image.format() == QImage::Format_Indexed8);
        BOOST_CHECK_EQUAL(qGray(px), (10 * 4 + 7 * 2) % 256);
      } else {
        BOOST_CHECK_EQUAL(qRed(px), (10 * 4 + 7 * 2) % 256);
        BOOST_CHECK_EQUAL(qGreen(px), (10 * 4 + 7 * 2 + 60) % 256);
        BOOST_CHECK_EQUAL(qBlue(px), (10 * 4 + 7 * 2 + 120) % 256);
      }

      // Reduced resolution for thumbnails.
      const QImage reduced = Jp2Reader::readImage(file, QSize(10, 10));
      BOOST_REQUIRE(!reduced.isNull());
      BOOST_CHECK(reduced.size() == QSize(16, 12));
    }
  }
}

BOOST_AUTO_TEST_CASE(test_jp2_strip_decoding) {
  for (const int numComps : {1, 3}) {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString path = dir.filePath("strips.jp2");
    BOOST_REQUIRE(writeJp2(path, 120, 100, numComps, false));

    QFile file(path);
    BOOST_REQUIRE(file.open(QIODevice::ReadOnly));
    const QImage whole = Jp2Reader::readImage(file);
    BOOST_REQUIRE(!whole.isNull());

    // Force strip decoding with strips of 16 rows, the last one being shorter.
    QImage stripped;
    uint64_t decodedStrips = 0;
    {
      const Jp2Reader::StripDecodingOverride stripOverride(0, 1, 16);
      stripped = Jp2Reader::readImage(file);
      decodedStrips = stripOverride.decodedStrips();
    }

    BOOST_REQUIRE(!stripped.isNull());
    BOOST_CHECK_EQUAL(decodedStrips, 7u);  // 100 rows: 6 strips of 16 rows, the last one of 4
    BOOST_CHECK(stripped.format() == whole.format());
    BOOST_CHECK(stripped == whole);
  }
}

BOOST_AUTO_TEST_CASE(test_jp2_not_recognized) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("not_jp2.tif");
  TiffSpec spec;
  spec.width = 4;
  spec.height = 4;
  BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int) { return 0.0; }));
  QFile file(path);
  BOOST_REQUIRE(file.open(QIODevice::ReadOnly));
  BOOST_CHECK(!Jp2Reader::canRead(file));
}

BOOST_AUTO_TEST_CASE(test_jp2_over_size_limit_is_refused) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  for (const bool codestream : {false, true}) {
    const QString path = dir.filePath(codestream ? "too_wide.j2k" : "too_wide.jp2");
    BOOST_REQUIRE(writeJp2(path, TOO_WIDE.width(), TOO_WIDE.height(), 1, codestream));
    checkRefusedAsTooLarge(path, TOO_WIDE);
  }
}

// OpenJPEG allocates its parameters for every tile while reading the header, before Jp2Reader
// knows the size: a 262-byte codestream from fuzzing claiming 16 x 393252 pixels in 32771 tiles
// cost 186 MB. So the size has to be checked before OpenJPEG sees the header. These headers have
// tiles of one pixel, more than OpenJPEG allows; its error shows that it was asked.
BOOST_AUTO_TEST_CASE(test_jp2_over_size_limit_is_refused_before_openjpeg) {
  const QSize size(16, 40000);
  BOOST_REQUIRE(ImageSizeLimit::exceeds(size));
  const unsigned char codestream[] = {
      0xFF, 0x4F,              // SOC
      0xFF, 0x51, 0x00, 0x29,  // SIZ, length 41
      0x00, 0x00,              // Rsiz
      0x00, 0x00, 0x00, 0x10,  // Xsiz: 16
      0x00, 0x00, 0x9C, 0x40,  // Ysiz: 40000
      0x00, 0x00, 0x00, 0x00,  // XOsiz
      0x00, 0x00, 0x00, 0x00,  // YOsiz
      0x00, 0x00, 0x00, 0x01,  // XTsiz: 1
      0x00, 0x00, 0x00, 0x01,  // YTsiz: 1
      0x00, 0x00, 0x00, 0x00,  // XTOsiz
      0x00, 0x00, 0x00, 0x00,  // YTOsiz
      0x00, 0x01,              // Csiz: 1 component
      0x07, 0x01, 0x01,        // Ssiz: 8 bits, XRsiz, YRsiz
  };

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString j2kPath = dir.filePath("forged.j2k");
  BOOST_REQUIRE(Tests::writeFile(
      j2kPath, QByteArray(reinterpret_cast<const char*>(codestream), static_cast<int>(sizeof(codestream)))));

  // In a JP2 file, the codestream's size counts, not the one of the header box (16 x 16 here).
  const QString jp2Path = dir.filePath("forged.jp2");
  BOOST_REQUIRE(writeJp2(jp2Path, 16, 16, 1, false));
  QByteArray jp2 = Tests::readFile(jp2Path);
  const auto sizPos = jp2.indexOf(QByteArray(reinterpret_cast<const char*>(codestream), 4));
  BOOST_REQUIRE(sizPos > 0);
  jp2.replace(sizPos, 36, reinterpret_cast<const char*>(codestream), 36);  // Up to YTOsiz.
  BOOST_REQUIRE(Tests::writeFile(jp2Path, jp2));

  for (const QString& path : {j2kPath, jp2Path}) {
    BOOST_TEST_CONTEXT(path.toStdString()) {
      QImage image;
      const QStringList messages = loadMessages(path, image);
      BOOST_CHECK(image.isNull());
      BOOST_CHECK(messages.contains(ImageSizeLimit::errorMessage(size)));
      BOOST_CHECK(messages.filter(QStringLiteral("OpenJPEG")).isEmpty());

      // Adding the file refuses it as well, by the size of the codestream.
      ImageMetadataLoader::Status status;
      BOOST_CHECK(metadataMessages(path, status).contains(ImageSizeLimit::errorMessage(size)));
      BOOST_CHECK(status != ImageMetadataLoader::LOADED);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_jp2_too_many_components_are_refused_before_openjpeg) {
  SizSpec spec;
  spec.width = 20000;
  spec.height = 20000;
  spec.tileWidth = 20000;
  spec.tileHeight = 20000;
  spec.numComps = 7;  // More than the length of the marker holds.
  BOOST_REQUIRE(!ImageSizeLimit::exceeds(QSize(20000, 20000)));
  checkRefusedBeforeOpenJpeg(sizOnlyCodestream(spec),
                             QStringLiteral("The image has too many components (7). At its size of 20000 × 20000 "
                                            "pixels, at most 6 components are possible."));
}

BOOST_AUTO_TEST_CASE(test_jp2_too_many_tiles_are_refused_before_openjpeg) {
  SizSpec spec;
  spec.width = 300;
  spec.height = 300;
  spec.tileWidth = 1;  // 90000 tiles, more than OpenJPEG allows.
  spec.tileHeight = 1;
  checkRefusedBeforeOpenJpeg(sizOnlyCodestream(spec),
                             QStringLiteral("The image is divided into too many tiles (90000). At its size of "
                                            "300 × 300 pixels, at most 121 tiles are possible."));
}

// The tile grid may start before the image, and small images may have tiles smaller than 32 px:
// both give one partial tile more per direction than the image size divided by 32.
BOOST_AUTO_TEST_CASE(test_jp2_valid_tile_grids_beyond_the_average_are_accepted) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  struct Case {
    const char* name;
    int size;
    int tileSize;
    int imageOffset;
  };
  // 64 x 64 at offset 16 with tiles of 32: 3 x 3 tiles. 20 x 20 with tiles of 16: 2 x 2 tiles.
  for (const Case& c : {Case{"offset.j2k", 64, 32, 16}, Case{"small.j2k", 20, 16, 0}}) {
    const QString path = dir.filePath(QString::fromLatin1(c.name));
    BOOST_REQUIRE(writeJp2(path, c.size, c.size, 1, true, c.tileSize, c.imageOffset));
    QImage image;
    const QStringList messages = loadMessages(path, image);
    BOOST_CHECK_MESSAGE(!image.isNull(), c.name << ": " << messages.join('\n').toStdString());
    BOOST_CHECK(image.size() == QSize(c.size, c.size));
  }
}

// Tiles of 32 x 32 pixels, the smallest allowed on average, with partial tiles at the edges.
BOOST_AUTO_TEST_CASE(test_jp2_small_tiles_are_accepted) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("small_tiles.j2k");
  BOOST_REQUIRE(writeJp2(path, 70, 40, 3, true, 32));
  QImage image;
  const QStringList messages = loadMessages(path, image);
  BOOST_CHECK_MESSAGE(!image.isNull(), messages.join('\n').toStdString());
  BOOST_CHECK(image.size() == QSize(70, 40));
}

BOOST_AUTO_TEST_CASE(test_jp2_multithreaded_damaged_tiles_report_errors) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("damaged_tiles.j2k");
  BOOST_REQUIRE(writeJp2(path, 128, 128, 1, true, 32));

  // Corrupt tile payloads in the second half so header parsing passes and opj_decode fails.
  QByteArray data = Tests::readFile(path);
  BOOST_REQUIRE(data.size() > 64);
  const qsizetype corruptFrom = data.size() / 2;
  std::fill(data.begin() + corruptFrom, data.end(), '\xff');
  BOOST_REQUIRE(Tests::writeFile(path, data));

  QImage image;
  const QStringList messages = loadMessages(path, image);
  BOOST_CHECK(image.isNull());
  BOOST_CHECK_MESSAGE(!messages.filter(QStringLiteral("OpenJPEG")).isEmpty(),
                      messages.join(QLatin1Char('\n')).toStdString());
}

BOOST_AUTO_TEST_SUITE_END()
