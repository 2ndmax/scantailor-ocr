// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ImageReaderTestHelpers.h"

using namespace image_reader_test;

namespace {
struct RawTiffTag {
  uint16_t tag;
  uint16_t type;
  uint32_t count;
  uint32_t value;
};

QByteArray buildMinimalLeTiff(std::vector<RawTiffTag> tags) {
  std::sort(tags.begin(), tags.end(), [](const RawTiffTag& a, const RawTiffTag& b) { return a.tag < b.tag; });
  QByteArray buf;
  auto put16 = [&](const uint16_t v) {
    buf.append(static_cast<char>(v & 0xFF));
    buf.append(static_cast<char>((v >> 8) & 0xFF));
  };
  auto put32 = [&](const uint32_t v) {
    buf.append(static_cast<char>(v & 0xFF));
    buf.append(static_cast<char>((v >> 8) & 0xFF));
    buf.append(static_cast<char>((v >> 16) & 0xFF));
    buf.append(static_cast<char>((v >> 24) & 0xFF));
  };
  // Header: 'II', 42, IFD at offset 8.
  buf.append("II", 2);
  put16(42);
  put32(8);
  const uint32_t payloadOffset = 8 + 2 + static_cast<uint32_t>(tags.size()) * 12 + 4;
  put16(static_cast<uint16_t>(tags.size()));
  for (RawTiffTag& entry : tags) {
    if ((entry.tag == TIFFTAG_STRIPOFFSETS) || (entry.tag == TIFFTAG_TILEOFFSETS)) {
      entry.value = payloadOffset;
    }
    put16(entry.tag);
    put16(entry.type);
    put32(entry.count);
    put32(entry.value);
  }
  put32(0);  // next IFD
  buf.append(QByteArray(16, '\0'));
  return buf;
}
}  // namespace


BOOST_AUTO_TEST_SUITE(CoreImageReadersTestSuite)

BOOST_AUTO_TEST_CASE(test_tiled_bilevel_tiff) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("tiled_bw.tif");
  TiffSpec spec;
  spec.width = 100;
  spec.height = 70;
  spec.bitsPerSample = 1;
  spec.photometric = PHOTOMETRIC_MINISWHITE;
  spec.compression = COMPRESSION_CCITTFAX4;
  spec.tileSize = 32;
  auto black = [](int x, int y) { return (x + y) % 3 == 0; };
  BOOST_REQUIRE(writeTiff(path, spec, [&](int x, int y, int) { return black(x, y) ? 1.0 : 0.0; }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  BOOST_CHECK(image.format() == QImage::Format_Mono);
  BOOST_CHECK(image.size() == QSize(100, 70));
  bool allMatch = true;
  for (int y = 0; y < spec.height; ++y) {
    for (int x = 0; x < spec.width; ++x) {
      allMatch = allMatch && ((grayAt(image, x, y) == 0) == black(x, y));
    }
  }
  BOOST_CHECK(allMatch);
}

BOOST_AUTO_TEST_CASE(test_tiled_jpeg_gray_tiff) {
  if (!TIFFIsCODECConfigured(COMPRESSION_JPEG)) {
    BOOST_TEST_MESSAGE("libtiff has no JPEG support, skipped");
    return;
  }
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("tiled_jpeg.tif");
  TiffSpec spec;
  spec.width = 80;
  spec.height = 50;
  spec.compression = COMPRESSION_JPEG;
  spec.tileSize = 16;
  BOOST_REQUIRE(writeTiff(path, spec, [](int x, int, int) { return x < 40 ? 30.0 : 220.0; }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  // Lossy, so only roughly.
  BOOST_CHECK(std::abs(grayAt(image, 10, 25) - 30) < 12);
  BOOST_CHECK(std::abs(grayAt(image, 70, 25) - 220) < 12);
}

BOOST_AUTO_TEST_CASE(test_4bit_gray_tiff) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("gray4.tif");
  TiffSpec spec;
  spec.width = 37;
  spec.height = 9;
  spec.bitsPerSample = 4;
  spec.compression = COMPRESSION_LZW;
  BOOST_REQUIRE(writeTiff(path, spec, [](int x, int, int) { return x % 16; }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  bool allMatch = true;
  for (int x = 0; x < spec.width; ++x) {
    allMatch = allMatch && (grayAt(image, x, 4) == (x % 16) * 17);
  }
  BOOST_CHECK(allMatch);
}

BOOST_AUTO_TEST_CASE(test_big_endian_palette_tiff) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("palette_be.tif");
  TiffSpec spec;
  spec.width = 16;
  spec.height = 4;
  spec.photometric = PHOTOMETRIC_PALETTE;
  spec.bigEndian = true;
  spec.colormap.resize(3 * 256);
  for (int i = 0; i < 256; ++i) {
    spec.colormap[i] = static_cast<uint16_t>(i * 257);                // red
    spec.colormap[256 + i] = 0;                                       // green
    spec.colormap[512 + i] = static_cast<uint16_t>((255 - i) * 257);  // blue
  }
  BOOST_REQUIRE(writeTiff(path, spec, [](int x, int, int) { return x * 16; }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  const QRgb px = image.pixel(3, 1);
  BOOST_CHECK_EQUAL(qRed(px), 48);
  BOOST_CHECK_EQUAL(qGreen(px), 0);
  BOOST_CHECK_EQUAL(qBlue(px), 255 - 48);
}

BOOST_AUTO_TEST_CASE(test_float_gray_tiff) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("float.tif");
  TiffSpec spec;
  spec.width = 256;
  spec.height = 3;
  spec.bitsPerSample = 32;
  spec.sampleFormat = SAMPLEFORMAT_IEEEFP;
  spec.compression = COMPRESSION_ADOBE_DEFLATE;
  BOOST_REQUIRE(writeTiff(path, spec, [](int x, int, int) { return x / 255.0; }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  BOOST_CHECK_EQUAL(grayAt(image, 0, 1), 0);
  BOOST_CHECK_EQUAL(grayAt(image, 128, 1), 128);
  BOOST_CHECK_EQUAL(grayAt(image, 255, 1), 255);
}

BOOST_AUTO_TEST_CASE(test_signed_int_gray_tiff) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("int16.tif");
  TiffSpec spec;
  spec.width = 11;
  spec.height = 2;
  spec.bitsPerSample = 16;
  spec.sampleFormat = SAMPLEFORMAT_INT;
  BOOST_REQUIRE(writeTiff(path, spec, [](int x, int, int) { return (x - 5) * 200.0; }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  BOOST_CHECK_EQUAL(grayAt(image, 0, 0), 0);
  BOOST_CHECK_EQUAL(grayAt(image, 10, 0), 255);
}

BOOST_AUTO_TEST_CASE(test_float_rgb_separate_planes_tiff) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("float_rgb.tif");
  TiffSpec spec;
  spec.width = 20;
  spec.height = 10;
  spec.bitsPerSample = 32;
  spec.samplesPerPixel = 3;
  spec.sampleFormat = SAMPLEFORMAT_IEEEFP;
  spec.photometric = PHOTOMETRIC_RGB;
  spec.planarConfig = PLANARCONFIG_SEPARATE;
  spec.tileSize = 16;
  BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int s) { return s == 0 ? 1.0 : (s == 1 ? 0.5 : 0.0); }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  const QRgb px = image.pixel(17, 9);
  BOOST_CHECK_EQUAL(qRed(px), 255);
  BOOST_CHECK_EQUAL(qGreen(px), 128);
  BOOST_CHECK_EQUAL(qBlue(px), 0);
}

BOOST_AUTO_TEST_CASE(test_unassociated_alpha_tiff) {
  // libtiff premultiplies unassociated alpha; the image must say so.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("rgba.tif");
  TiffSpec spec;
  spec.width = 20;
  spec.height = 10;
  spec.samplesPerPixel = 4;
  spec.photometric = PHOTOMETRIC_RGB;
  spec.extraSample = EXTRASAMPLE_UNASSALPHA;
  const int rgba[] = {200, 100, 50, 128};
  BOOST_REQUIRE(writeTiff(path, spec, [&rgba](int, int, int s) { return rgba[s]; }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  const QRgb px = image.convertToFormat(QImage::Format_ARGB32).pixel(7, 3);
  BOOST_CHECK_EQUAL(qAlpha(px), 128);
  BOOST_CHECK_LE(std::abs(qRed(px) - 200), 2);
  BOOST_CHECK_LE(std::abs(qGreen(px) - 100), 2);
  BOOST_CHECK_LE(std::abs(qBlue(px) - 50), 2);
}

BOOST_AUTO_TEST_CASE(test_lzma_and_zstd_tiff) {
  for (const uint16_t compression : {uint16_t(COMPRESSION_LZMA), uint16_t(COMPRESSION_ZSTD)}) {
    if (!TIFFIsCODECConfigured(compression)) {
      BOOST_TEST_MESSAGE("libtiff lacks codec " << compression << ", skipped");
      continue;
    }
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString path = dir.filePath("compressed.tif");
    TiffSpec spec;
    spec.width = 40;
    spec.height = 30;
    spec.compression = compression;
    BOOST_REQUIRE(writeTiff(path, spec, [](int x, int y, int) { return (x * y) % 256; }));

    const QImage image = readTiff(path);
    BOOST_REQUIRE(!image.isNull());
    BOOST_CHECK_EQUAL(grayAt(image, 7, 9), 63);
  }
}

BOOST_AUTO_TEST_CASE(test_tiff_metadata) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("meta.tif");
  TiffSpec spec;
  spec.width = 33;
  spec.height = 44;
  BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int) { return 0.0; }));

  std::vector<ImageMetadata> pages;
  const auto status
      = ImageMetadataLoader::load(path, [&](const ImageMetadata& metadata) { pages.push_back(metadata); });
  BOOST_REQUIRE(status == ImageMetadataLoader::LOADED);
  BOOST_REQUIRE_EQUAL(pages.size(), 1u);
  BOOST_CHECK(pages[0].size() == QSize(33, 44));
  BOOST_CHECK_EQUAL(pages[0].dpi().horizontal(), 300);
}

BOOST_AUTO_TEST_CASE(test_progressive_jpeg_metadata) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("progressive.jpg");
  writeGrayJpeg(path, 64, 48, 300, 300, true);

  std::vector<ImageMetadata> pages;
  const auto status
      = ImageMetadataLoader::load(path, [&](const ImageMetadata& metadata) { pages.push_back(metadata); });
  BOOST_REQUIRE(status == ImageMetadataLoader::LOADED);
  BOOST_REQUIRE_EQUAL(pages.size(), 1u);
  BOOST_CHECK(pages[0].size() == QSize(64, 48));
  BOOST_CHECK_EQUAL(pages[0].dpi().horizontal(), 300);
}

// ImageLoader turns JPEGs upright by their EXIF orientation, so the metadata of a photo
// stored landscape with Orientation=6 has to report the upright size and swapped DPI axes.
BOOST_AUTO_TEST_CASE(test_exif_rotated_jpeg_metadata) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("rotated.jpg");
  writeGrayJpeg(path, 64, 48, 300, 200, false, 6);

  std::vector<ImageMetadata> pages;
  const auto status
      = ImageMetadataLoader::load(path, [&](const ImageMetadata& metadata) { pages.push_back(metadata); });
  BOOST_REQUIRE(status == ImageMetadataLoader::LOADED);
  BOOST_REQUIRE_EQUAL(pages.size(), 1u);
  BOOST_CHECK(pages[0].size() == QSize(48, 64));
  BOOST_CHECK_EQUAL(pages[0].dpi().horizontal(), 200);
  BOOST_CHECK_EQUAL(pages[0].dpi().vertical(), 300);
}

// Orientation=3 turns the photo by 180 degrees: the stored size stays.
BOOST_AUTO_TEST_CASE(test_exif_upside_down_jpeg_metadata) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("upside_down.jpg");
  writeGrayJpeg(path, 64, 48, 300, 200, false, 3);

  std::vector<ImageMetadata> pages;
  const auto status
      = ImageMetadataLoader::load(path, [&](const ImageMetadata& metadata) { pages.push_back(metadata); });
  BOOST_REQUIRE(status == ImageMetadataLoader::LOADED);
  BOOST_REQUIRE_EQUAL(pages.size(), 1u);
  BOOST_CHECK(pages[0].size() == QSize(64, 48));
  BOOST_CHECK_EQUAL(pages[0].dpi().horizontal(), 300);
  BOOST_CHECK_EQUAL(pages[0].dpi().vertical(), 200);
}

// The file name says JPEG, the content is a PNG: Qt recognizes it by content, so it has to load.
BOOST_AUTO_TEST_CASE(test_png_named_jpg_loads) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("wrong_name.jpg");
  QImage source(30, 20, QImage::Format_RGB32);
  source.fill(Qt::red);
  BOOST_REQUIRE(source.save(path, "PNG"));

  const QImage image = ImageLoader::load(path);
  BOOST_REQUIRE(!image.isNull());
  BOOST_CHECK(image.size() == QSize(30, 20));
}

BOOST_AUTO_TEST_CASE(test_damaged_jpeg_metadata_reports_errors) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("damaged.jpg");
  {
    // The start of image, then an APP0 marker with an impossible length.
    const char data[] = {'\xff', '\xd8', '\xff', '\xe0', '\x00', '\x01', '\x00', '\x00'};
    QFile file(path);
    BOOST_REQUIRE(file.open(QIODevice::WriteOnly));
    file.write(data, sizeof(data));
  }

  ImageLoadErrorCapture capture;
  const auto status = ImageMetadataLoader::load(path, [](const ImageMetadata&) {});
  BOOST_CHECK(status != ImageMetadataLoader::LOADED);
  // libjpeg's reason reaches the user, not just "damaged".
  BOOST_CHECK(!capture.messages().isEmpty());
}

BOOST_AUTO_TEST_CASE(test_damaged_tiff_reports_errors) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("damaged.tif");
  TiffSpec spec;
  spec.width = 200;
  spec.height = 200;
  spec.compression = COMPRESSION_LZW;
  spec.rowsPerStrip = 200;
  BOOST_REQUIRE(writeTiff(path, spec, [](int x, int y, int) { return (x ^ y) & 0xff; }));

  // The only strip is moved behind the end of the file, so reading it fails for sure.
  QByteArray data = Tests::readFile(path);
  BOOST_REQUIRE(setTiffTag(data, ifdOffset(data, 0), TIFFTAG_STRIPOFFSETS, 0x7fffff00));
  BOOST_REQUIRE(Tests::writeFile(path, data));

  QStringList messages;
  const QImage image = readTiff(path, &messages);
  BOOST_CHECK(image.isNull());
  BOOST_CHECK(!messages.isEmpty());
}

// A 16-bit gray scan takes libtiff's RGBA path, but has no alpha channel.
BOOST_AUTO_TEST_CASE(test_16bit_gray_tiff_is_opaque) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("gray16.tif");
  TiffSpec spec;
  spec.width = 20;
  spec.height = 10;
  spec.bitsPerSample = 16;
  BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int) { return 40000.0; }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  BOOST_CHECK(!image.hasAlphaChannel());
  BOOST_CHECK_LE(std::abs(qGray(image.pixel(7, 3)) - 40000 / 257), 2);
}

// CMYK has four samples, none of them alpha.
BOOST_AUTO_TEST_CASE(test_cmyk_tiff_is_opaque) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("cmyk.tif");
  TiffSpec spec;
  spec.width = 20;
  spec.height = 10;
  spec.samplesPerPixel = 4;
  spec.photometric = PHOTOMETRIC_SEPARATED;
  BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int s) { return s == 0 ? 255.0 : 0.0; }));  // Pure cyan.

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  BOOST_CHECK(!image.hasAlphaChannel());
  const QRgb px = image.pixel(7, 3);
  BOOST_CHECK_LE(qRed(px), 2);
  BOOST_CHECK_GE(qGreen(px), 253);
  BOOST_CHECK_GE(qBlue(px), 253);
}

// libtiff allows rationals up to 2^32-1; rounding that to int is undefined behavior.
BOOST_AUTO_TEST_CASE(test_tiff_huge_resolution_is_ignored) {
  for (const uint16_t unit : {uint16_t(RESUNIT_INCH), uint16_t(RESUNIT_CENTIMETER)}) {
    QTemporaryDir dir;
    BOOST_REQUIRE(dir.isValid());
    const QString path = dir.filePath("huge_dpi.tif");
    TiffSpec spec;
    spec.width = 8;
    spec.height = 8;
    spec.resolutionUnit = unit;
    BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int) { return 0.0; }));
    // libtiff doesn't write such a value itself, so the rationals are set to 4294967295/1.
    QByteArray data = Tests::readFile(path);
    const uint32_t ifd = ifdOffset(data, 0);
    for (uint32_t i = 0; i < readLe(data, ifd, 2); ++i) {
      const uint32_t entry = ifd + 2 + 12 * i;
      const uint32_t tag = readLe(data, entry, 2);
      if ((tag == TIFFTAG_XRESOLUTION) || (tag == TIFFTAG_YRESOLUTION)) {
        const uint32_t rational = readLe(data, entry + 8, 4);
        writeLe(data, rational, 4, 0xffffffffu);
        writeLe(data, rational + 4, 4, 1);
      }
    }
    BOOST_REQUIRE(Tests::writeFile(path, data));

    std::vector<ImageMetadata> pages;
    ImageMetadataLoader::Status status;
    readTiffMetadata(path, pages, status);
    BOOST_REQUIRE(status == ImageMetadataLoader::LOADED);
    BOOST_REQUIRE_EQUAL(pages.size(), 1u);
    BOOST_CHECK_EQUAL(pages[0].dpi().horizontal(), 0);
    BOOST_CHECK_EQUAL(pages[0].dpi().vertical(), 0);
  }
}

// A width beyond INT_MAX would become negative in the page metadata.
BOOST_AUTO_TEST_CASE(test_tiff_width_beyond_int_max_is_rejected) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("huge_width.tif");
  TiffSpec spec;
  spec.width = 8;
  spec.height = 8;
  BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int) { return 0.0; }));
  QByteArray data = Tests::readFile(path);
  BOOST_REQUIRE(setTiffTag(data, ifdOffset(data, 0), TIFFTAG_IMAGEWIDTH, 0x80000001u));
  BOOST_REQUIRE(Tests::writeFile(path, data));

  std::vector<ImageMetadata> pages;
  ImageMetadataLoader::Status status;
  const QStringList messages = readTiffMetadata(path, pages, status);
  BOOST_CHECK(status != ImageMetadataLoader::LOADED);
  for (const ImageMetadata& page : pages) {
    BOOST_CHECK_GE(page.size().width(), 0);
  }
  BOOST_CHECK(!messages.isEmpty());
}

// Page 2 exists, but its directory lacks the required ImageLength tag.
BOOST_AUTO_TEST_CASE(test_tiff_damaged_page_directory_message) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("damaged_page.tif");
  TiffSpec spec;
  spec.width = 8;
  spec.height = 8;
  BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int) { return 0.0; }, 2));
  QByteArray data = Tests::readFile(path);
  // An unknown private tag takes the place of ImageLength.
  const uint32_t ifd = ifdOffset(data, 1);
  for (uint32_t i = 0; i < readLe(data, ifd, 2); ++i) {
    if (readLe(data, ifd + 2 + 12 * i, 2) == TIFFTAG_IMAGELENGTH) {
      writeLe(data, ifd + 2 + 12 * i, 2, 65000);
    }
  }
  BOOST_REQUIRE(Tests::writeFile(path, data));

  ImageLoadErrorCapture capture;
  QFile file(path);
  BOOST_REQUIRE(file.open(QIODevice::ReadOnly));
  BOOST_CHECK(TiffReader::readImage(file, 1).isNull());
  const QString messages = capture.messages().join(QLatin1Char('\n'));
  BOOST_CHECK_MESSAGE(!messages.contains(QLatin1String("doesn't exist")), messages.toStdString());
  BOOST_CHECK_MESSAGE(messages.contains(QLatin1String("Page 2 of this file is damaged.")), messages.toStdString());
}

// The link from page 2 to page 3 points beyond the end of the file.
BOOST_AUTO_TEST_CASE(test_tiff_damaged_next_directory_is_reported) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  TiffSpec spec;
  spec.width = 8;
  spec.height = 8;

  const QString intactPath = dir.filePath("intact.tif");
  BOOST_REQUIRE(writeTiff(intactPath, spec, [](int, int, int) { return 0.0; }, 3));
  {
    ImageLoadErrorCapture capture;
    std::vector<ImageMetadata> pages;
    BOOST_CHECK_EQUAL(
        ImageMetadataLoader::load(intactPath, [&](const ImageMetadata& metadata) { pages.push_back(metadata); }),
        ImageMetadataLoader::LOADED);
    BOOST_CHECK_EQUAL(pages.size(), 3u);
    BOOST_CHECK(capture.partialReads().isEmpty());
  }

  const QString damagedPath = dir.filePath("damaged_link.tif");
  QByteArray data = Tests::readFile(intactPath);
  const uint32_t ifd = ifdOffset(data, 1);
  writeLe(data, ifd + 2 + 12 * readLe(data, ifd, 2), 4, static_cast<uint32_t>(data.size()) + 4096);
  BOOST_REQUIRE(Tests::writeFile(damagedPath, data));

  ImageLoadErrorCapture capture;
  std::vector<ImageMetadata> pages;
  BOOST_CHECK_EQUAL(
      ImageMetadataLoader::load(damagedPath, [&](const ImageMetadata& metadata) { pages.push_back(metadata); }),
      ImageMetadataLoader::LOADED);
  // The readable pages are taken over, and the loss of the rest is reported.
  BOOST_CHECK_EQUAL(pages.size(), 2u);
  BOOST_CHECK_MESSAGE(capture.partialReads().contains(QLatin1String("Page 3 of this file is damaged.")),
                      capture.partialReads().join(QLatin1Char('\n')).toStdString());
}

BOOST_AUTO_TEST_CASE(test_compression_names) {
  BOOST_CHECK(TiffReader::compressionName(COMPRESSION_LZW) == "LZW");
  BOOST_CHECK(TiffReader::compressionName(50002) == "JPEG XL");
  BOOST_CHECK(TiffReader::compressionName(65000) == "#65000");
}

BOOST_AUTO_TEST_CASE(test_error_capture) {
  ImageLoadErrorCapture outer;
  {
    ImageLoadErrorCapture inner;
    ImageLoadErrorCapture::addWarning("warning");
    BOOST_CHECK(inner.messages() == QStringList("warning"));
    ImageLoadErrorCapture::addError("error");
    ImageLoadErrorCapture::addError("error");
    BOOST_CHECK(inner.messages() == QStringList("error"));
  }
  BOOST_CHECK(outer.messages().isEmpty());
}

BOOST_AUTO_TEST_CASE(test_tiff_over_size_limit_is_refused) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  TiffSpec spec;
  spec.width = 8;
  spec.height = 8;
  spec.bitsPerSample = 1;
  // 25000 x 25000 has more pixels than allowed, but both sides are allowed. As 1 bit image,
  // its pixels need 78 MB.
  for (const QSize& size : {TOO_WIDE, QSize(25000, 25000)}) {
    BOOST_REQUIRE(ImageSizeLimit::exceeds(size));
    const QString path = dir.filePath(QStringLiteral("too_large_%1.tif").arg(size.width()));
    BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int) { return 0.0; }));
    QByteArray data = Tests::readFile(path);
    BOOST_REQUIRE(claimTiffSize(data, size));
    BOOST_REQUIRE(Tests::writeFile(path, data));
    checkRefusedAsTooLarge(path, size);
  }
}

BOOST_AUTO_TEST_CASE(test_png_over_size_limit_is_refused) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("too_wide.png");
  QImage image(TOO_WIDE, QImage::Format_Mono);
  image.fill(0);
  BOOST_REQUIRE(image.save(path, "PNG"));
  checkRefusedAsTooLarge(path, TOO_WIDE);
}

BOOST_AUTO_TEST_CASE(test_jpeg_over_size_limit_is_refused) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("too_wide.jpg");
  writeGrayJpeg(path, TOO_WIDE.width(), TOO_WIDE.height(), 300, 300, false);
  checkRefusedAsTooLarge(path, TOO_WIDE);
}

BOOST_AUTO_TEST_CASE(test_image_at_size_limit_is_accepted) {
  // Only the metadata: decoding an image of this size would take too long and too much memory.
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("at_limit.tif");
  TiffSpec spec;
  spec.width = 8;
  spec.height = 8;
  spec.bitsPerSample = 1;
  BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int) { return 0.0; }));
  QByteArray data = Tests::readFile(path);
  BOOST_REQUIRE(claimTiffSize(data, QSize(20000, 30000)));
  BOOST_REQUIRE(Tests::writeFile(path, data));

  std::vector<ImageMetadata> pages;
  ImageMetadataLoader::Status status;
  readTiffMetadata(path, pages, status);
  BOOST_CHECK(status == ImageMetadataLoader::LOADED);
  BOOST_REQUIRE_EQUAL(pages.size(), 1u);
  BOOST_CHECK(pages.front().size() == QSize(20000, 30000));
}

BOOST_AUTO_TEST_CASE(test_tiff_device_seek_rejects_invalid_offsets) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("seek.tif");
  TiffSpec spec;
  spec.width = 4;
  spec.height = 4;
  BOOST_REQUIRE(writeTiff(path, spec, [](int, int, int) { return 0.0; }));

  QByteArray data = Tests::readFile(path);
  QBuffer buf(&data);
  BOOST_REQUIRE(buf.open(QIODevice::ReadOnly));

  const tiff_device::TiffHandle tif(tiff_device::open(buf, "mem", "rBm", tiff_device::Access::READ));
  BOOST_REQUIRE(tif.handle() != nullptr);
  TIFFSeekProc seek = TIFFGetSeekProc(tif.handle());
  thandle_t handle = TIFFClientdata(tif.handle());
  BOOST_REQUIRE(seek != nullptr);

  constexpr auto kInvalid = static_cast<toff_t>(-1);
  BOOST_CHECK_EQUAL(seek(handle, static_cast<toff_t>(std::numeric_limits<qint64>::max()) + 1, SEEK_SET), kInvalid);
  BOOST_CHECK_EQUAL(seek(handle, static_cast<toff_t>(data.size()) + 100, SEEK_SET), kInvalid);
  BOOST_CHECK_EQUAL(seek(handle, static_cast<toff_t>(-static_cast<qint64>(data.size()) - 10), SEEK_END), kInvalid);
  BOOST_CHECK_EQUAL(seek(handle, 0, 999), kInvalid);
  BOOST_CHECK_EQUAL(seek(handle, 0, SEEK_SET), toff_t(0));
}

BOOST_AUTO_TEST_CASE(test_float64_extreme_range_tiff) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("float64_extreme.tif");
  TiffSpec spec;
  spec.width = 3;
  spec.height = 1;
  spec.bitsPerSample = 64;
  spec.samplesPerPixel = 1;
  spec.sampleFormat = SAMPLEFORMAT_IEEEFP;
  spec.photometric = PHOTOMETRIC_MINISBLACK;
  const double values[3] = {-1e308, 0.0, 1e308};
  BOOST_REQUIRE(writeTiff(path, spec, [&values](int x, int, int) { return values[x]; }));

  const QImage image = readTiff(path);
  BOOST_REQUIRE(!image.isNull());
  BOOST_CHECK_EQUAL(grayAt(image, 0, 0), 0);
  BOOST_CHECK_EQUAL(grayAt(image, 1, 0), 128);
  BOOST_CHECK_EQUAL(grayAt(image, 2, 0), 255);
}

BOOST_AUTO_TEST_CASE(test_png_huge_phys_resolution_is_ignored) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString path = dir.filePath("huge_phys.png");
  QImage source(8, 8, QImage::Format_RGB32);
  source.fill(Qt::white);
  source.setDotsPerMeterX(11811);
  source.setDotsPerMeterY(11811);
  BOOST_REQUIRE(source.save(path, "PNG"));

  QByteArray png = Tests::readFile(path);
  const qsizetype physPos = png.indexOf(QByteArrayLiteral("pHYs"));
  BOOST_REQUIRE_GE(physPos, 4);
  BOOST_REQUIRE_GE(png.size(), physPos + 17);

  auto writeBe32 = [&](const qsizetype offset, const uint32_t value) {
    png[offset] = static_cast<char>((value >> 24) & 0xFF);
    png[offset + 1] = static_cast<char>((value >> 16) & 0xFF);
    png[offset + 2] = static_cast<char>((value >> 8) & 0xFF);
    png[offset + 3] = static_cast<char>(value & 0xFF);
  };
  writeBe32(physPos + 4, 0x80000001u);
  writeBe32(physPos + 8, 0x80000001u);

  uint32_t crc = 0xFFFFFFFFu;
  for (qsizetype i = physPos; i < physPos + 13; ++i) {
    crc ^= static_cast<uint8_t>(png[i]);
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
  }
  writeBe32(physPos + 13, crc ^ 0xFFFFFFFFu);
  BOOST_REQUIRE(Tests::writeFile(path, png));

  std::vector<ImageMetadata> pages;
  const auto status
      = ImageMetadataLoader::load(path, [&](const ImageMetadata& metadata) { pages.push_back(metadata); });
  BOOST_REQUIRE(status == ImageMetadataLoader::LOADED);
  BOOST_REQUIRE_EQUAL(pages.size(), 1u);
  BOOST_CHECK(pages[0].size() == QSize(8, 8));
  BOOST_CHECK_EQUAL(pages[0].dpi().horizontal(), 0);
  BOOST_CHECK_EQUAL(pages[0].dpi().vertical(), 0);
}

BOOST_AUTO_TEST_CASE(test_load_for_thumbnail_jpeg_exif_6_and_8_and_nonzero_page_on_non_tiff) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  for (const int orientation : {6, 8}) {
    const QString jpgPath = dir.filePath(QStringLiteral("exif_%1.jpg").arg(orientation));
    writeGrayJpeg(jpgPath, 400, 200, 300, 300, false, orientation);
    const QImage thumb = ImageLoader::loadForThumbnail(ImageId(jpgPath), QSize(100, 100));
    BOOST_REQUIRE(!thumb.isNull());
    // Both EXIF 6 and 8 rotate a 400x200 landscape scan into upright portrait orientation.
    BOOST_CHECK_GT(thumb.height(), thumb.width());
    BOOST_CHECK_LT(thumb.width(), 200);
    BOOST_CHECK_LT(thumb.height(), 400);
    BOOST_CHECK(ImageLoader::load(jpgPath, 1).isNull());
  }

  const QString pngPath = dir.filePath(QStringLiteral("single.png"));
  QImage img(16, 16, QImage::Format_RGB32);
  img.fill(Qt::white);
  BOOST_REQUIRE(img.save(pngPath, "PNG"));
  BOOST_CHECK(ImageLoader::load(pngPath, 1).isNull());
}

BOOST_AUTO_TEST_CASE(test_tiff_rejects_oversized_tiles_and_excessive_samples_per_pixel) {
  // 1. 16x16 tiled 8-bit grayscale with TileWidth=65536, TileLength=65536.
  QByteArray tiledData = buildMinimalLeTiff({
      {TIFFTAG_IMAGEWIDTH, 4, 1, 16},
      {TIFFTAG_IMAGELENGTH, 4, 1, 16},
      {TIFFTAG_BITSPERSAMPLE, 3, 1, 8},
      {TIFFTAG_COMPRESSION, 3, 1, COMPRESSION_NONE},
      {TIFFTAG_PHOTOMETRIC, 3, 1, PHOTOMETRIC_MINISBLACK},
      {TIFFTAG_SAMPLESPERPIXEL, 3, 1, 1},
      {TIFFTAG_PLANARCONFIG, 3, 1, PLANARCONFIG_CONTIG},
      {TIFFTAG_TILEWIDTH, 4, 1, 65536},
      {TIFFTAG_TILELENGTH, 4, 1, 65536},
      {TIFFTAG_TILEOFFSETS, 4, 1, 0},
      {TIFFTAG_TILEBYTECOUNTS, 4, 1, 16},
  });
  {
    ImageLoadErrorCapture capture;
    QBuffer buf(&tiledData);
    BOOST_REQUIRE(buf.open(QIODevice::ReadOnly));
    const QImage img = TiffReader::readImage(buf);
    BOOST_CHECK(img.isNull());
    BOOST_CHECK(!capture.messages().isEmpty());
  }

  // 2. 32767x1 stripped 64-bit IEEEFP with SamplesPerPixel=65535, PLANARCONFIG_CONTIG.
  QByteArray sppData = buildMinimalLeTiff({
      {TIFFTAG_IMAGEWIDTH, 4, 1, 32767},
      {TIFFTAG_IMAGELENGTH, 4, 1, 1},
      {TIFFTAG_BITSPERSAMPLE, 3, 1, 64},
      {TIFFTAG_COMPRESSION, 3, 1, COMPRESSION_NONE},
      {TIFFTAG_PHOTOMETRIC, 3, 1, PHOTOMETRIC_MINISBLACK},
      {TIFFTAG_STRIPOFFSETS, 4, 1, 0},
      {TIFFTAG_SAMPLESPERPIXEL, 3, 1, 65535},
      {TIFFTAG_ROWSPERSTRIP, 4, 1, 1},
      {TIFFTAG_STRIPBYTECOUNTS, 4, 1, 16},
      {TIFFTAG_PLANARCONFIG, 3, 1, PLANARCONFIG_CONTIG},
      {TIFFTAG_SAMPLEFORMAT, 3, 1, SAMPLEFORMAT_IEEEFP},
  });
  {
    ImageLoadErrorCapture capture;
    QBuffer buf(&sppData);
    BOOST_REQUIRE(buf.open(QIODevice::ReadOnly));
    const QImage img = TiffReader::readImage(buf);
    BOOST_CHECK(img.isNull());
    BOOST_CHECK(!capture.messages().isEmpty());
  }
}

BOOST_AUTO_TEST_SUITE_END()
