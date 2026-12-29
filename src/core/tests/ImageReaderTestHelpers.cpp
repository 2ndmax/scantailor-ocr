// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ImageReaderTestHelpers.h"

namespace image_reader_test {

void packSample(const TiffSpec& spec, const double value, uint8_t* row, const size_t index) {
  if (spec.bitsPerSample < 8) {
    const auto v = static_cast<unsigned>(value);
    const size_t bit = index * spec.bitsPerSample;
    const int shift = 8 - spec.bitsPerSample - static_cast<int>(bit % 8);
    row[bit / 8] |= static_cast<uint8_t>(v << shift);
    return;
  }
  uint8_t* dst = row + index * (spec.bitsPerSample / 8);
  if (spec.sampleFormat == SAMPLEFORMAT_IEEEFP) {
    if (spec.bitsPerSample == 32) {
      const auto f = static_cast<float>(value);
      std::memcpy(dst, &f, sizeof(f));
    } else {
      std::memcpy(dst, &value, sizeof(value));
    }
  } else if (spec.sampleFormat == SAMPLEFORMAT_INT) {
    if (spec.bitsPerSample == 16) {
      const auto v = static_cast<int16_t>(value);
      std::memcpy(dst, &v, sizeof(v));
    } else {
      const auto v = static_cast<int32_t>(value);
      std::memcpy(dst, &v, sizeof(v));
    }
  } else {
    if (spec.bitsPerSample == 8) {
      *dst = static_cast<uint8_t>(value);
    } else if (spec.bitsPerSample == 16) {
      const auto v = static_cast<uint16_t>(value);
      std::memcpy(dst, &v, sizeof(v));
    } else {
      const auto v = static_cast<uint32_t>(value);
      std::memcpy(dst, &v, sizeof(v));
    }
  }
}

// Writes the tags and the data of the current directory.
bool writeTiffPage(TIFF* tif, const TiffSpec& spec, const SampleFunc& sample) {
  TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, static_cast<uint32_t>(spec.width));
  TIFFSetField(tif, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(spec.height));
  TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, spec.bitsPerSample);
  TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, spec.samplesPerPixel);
  TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, spec.sampleFormat);
  TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, spec.photometric);
  TIFFSetField(tif, TIFFTAG_COMPRESSION, spec.compression);
  TIFFSetField(tif, TIFFTAG_PLANARCONFIG, spec.planarConfig);
  TIFFSetField(tif, TIFFTAG_XRESOLUTION, 300.0f);
  TIFFSetField(tif, TIFFTAG_YRESOLUTION, 300.0f);
  TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, spec.resolutionUnit);
  if (!spec.colormap.empty()) {
    const size_t n = spec.colormap.size() / 3;
    TIFFSetField(tif, TIFFTAG_COLORMAP, spec.colormap.data(), spec.colormap.data() + n, spec.colormap.data() + 2 * n);
  }
  if (spec.extraSample >= 0) {
    const auto extra = static_cast<uint16_t>(spec.extraSample);
    TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, uint16_t(1), &extra);
  }

  const bool separate = spec.planarConfig == PLANARCONFIG_SEPARATE;
  const int numPlanes = separate ? spec.samplesPerPixel : 1;
  const int samplesPerRowPixel = separate ? 1 : spec.samplesPerPixel;

  bool ok = true;
  if (spec.tileSize) {
    TIFFSetField(tif, TIFFTAG_TILEWIDTH, spec.tileSize);
    TIFFSetField(tif, TIFFTAG_TILELENGTH, spec.tileSize);
    const size_t tileRowBytes = (static_cast<size_t>(spec.tileSize) * samplesPerRowPixel * spec.bitsPerSample + 7) / 8;
    std::vector<uint8_t> tile(TIFFTileSize(tif));
    for (int p = 0; p < numPlanes && ok; ++p) {
      for (uint32_t y0 = 0; y0 < static_cast<uint32_t>(spec.height); y0 += spec.tileSize) {
        for (uint32_t x0 = 0; x0 < static_cast<uint32_t>(spec.width); x0 += spec.tileSize) {
          std::fill(tile.begin(), tile.end(), 0);
          for (uint32_t ty = 0; ty < spec.tileSize; ++ty) {
            for (uint32_t tx = 0; tx < spec.tileSize; ++tx) {
              const int x = static_cast<int>(x0 + tx);
              const int y = static_cast<int>(y0 + ty);
              if ((x >= spec.width) || (y >= spec.height)) {
                continue;
              }
              for (int s = 0; s < samplesPerRowPixel; ++s) {
                const int sampleIdx = separate ? p : s;
                packSample(spec, sample(x, y, sampleIdx), tile.data() + ty * tileRowBytes, tx * samplesPerRowPixel + s);
              }
            }
          }
          if (TIFFWriteTile(tif, tile.data(), x0, y0, 0, static_cast<uint16_t>(p)) < 0) {
            ok = false;
          }
        }
      }
    }
  } else {
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, spec.rowsPerStrip);
    std::vector<uint8_t> row(TIFFScanlineSize(tif));
    for (int p = 0; p < numPlanes && ok; ++p) {
      for (int y = 0; y < spec.height && ok; ++y) {
        std::fill(row.begin(), row.end(), 0);
        for (int x = 0; x < spec.width; ++x) {
          for (int s = 0; s < samplesPerRowPixel; ++s) {
            packSample(spec, sample(x, y, separate ? p : s), row.data(),
                       static_cast<size_t>(x) * samplesPerRowPixel + s);
          }
        }
        if (TIFFWriteScanline(tif, row.data(), static_cast<uint32_t>(y), static_cast<uint16_t>(p)) < 0) {
          ok = false;
        }
      }
    }
  }
  return ok;
}

// Writes \p numPages identical pages.
bool writeTiff(const QString& path, const TiffSpec& spec, const SampleFunc& sample, const int numPages) {
  TIFF* tif = Tests::openTiffFile(path, spec.bigEndian ? "wb" : "wl");
  if (!tif) {
    return false;
  }
  bool ok = true;
  for (int page = 0; (page < numPages) && ok; ++page) {
    ok = writeTiffPage(tif, spec, sample) && TIFFWriteDirectory(tif);
  }
  TIFFClose(tif);
  return ok;
}

/*
 * Little-endian TIFF files only: helpers that damage the file in a controlled way.
 */
uint32_t readLe(const QByteArray& data, const uint32_t offset, const int bytes) {
  uint32_t value = 0;
  for (int i = bytes - 1; i >= 0; --i) {
    value = (value << 8) | static_cast<uint8_t>(data[offset + i]);
  }
  return value;
}

void writeLe(QByteArray& data, const uint32_t offset, const int bytes, uint32_t value) {
  for (int i = 0; i < bytes; ++i, value >>= 8) {
    data[offset + i] = static_cast<char>(value & 0xff);
  }
}

// The offset of the directory of page \p page.
uint32_t ifdOffset(const QByteArray& data, const int page) {
  uint32_t offset = readLe(data, 4, 4);
  for (int i = 0; i < page; ++i) {
    const uint32_t entryCount = readLe(data, offset, 2);
    offset = readLe(data, offset + 2 + 12 * entryCount, 4);
  }
  return offset;
}

// Replaces the value of \p tag in the directory at \p ifd by a single LONG.
bool setTiffTag(QByteArray& data, const uint32_t ifd, const uint16_t tag, const uint32_t value) {
  const uint32_t entryCount = readLe(data, ifd, 2);
  for (uint32_t i = 0; i < entryCount; ++i) {
    const uint32_t entry = ifd + 2 + 12 * i;
    if (readLe(data, entry, 2) == tag) {
      writeLe(data, entry + 2, 2, TIFF_LONG);
      writeLe(data, entry + 4, 4, 1);
      writeLe(data, entry + 8, 4, value);
      return true;
    }
  }
  return false;
}

// Makes the first directory of a small file claim \p size. Its one strip then holds all rows, as
// in a real file with one strip: with the rows per strip of the small image, libtiff 4.5 (Ubuntu
// 24.04) refuses the directory, as the file is far too small for that many strips.
bool claimTiffSize(QByteArray& data, const QSize& size) {
  const uint32_t ifd = ifdOffset(data, 0);
  return setTiffTag(data, ifd, TIFFTAG_IMAGEWIDTH, size.width())
         && setTiffTag(data, ifd, TIFFTAG_IMAGELENGTH, size.height())
         && setTiffTag(data, ifd, TIFFTAG_ROWSPERSTRIP, size.height());
}

QStringList readTiffMetadata(const QString& path,
                             std::vector<ImageMetadata>& pages,
                             ImageMetadataLoader::Status& status) {
  ImageLoadErrorCapture capture;
  status = ImageMetadataLoader::load(path, [&](const ImageMetadata& metadata) { pages.push_back(metadata); });
  return capture.messages();
}

QImage readTiff(const QString& path, QStringList* messages) {
  ImageLoadErrorCapture capture;
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return QImage();
  }
  QImage image = TiffReader::readImage(file, 0);
  if (messages) {
    *messages = capture.messages();
  }
  return image;
}

int grayAt(const QImage& image, const int x, const int y) {
  return qGray(image.pixel(x, y));
}

// tileSize 0 writes a single tile. imageOffset moves the image on the reference grid; the tile
// grid stays at 0.
bool writeJp2(const QString& path,
              const int width,
              const int height,
              const int numComps,
              const bool codestream,
              const int tileSize,
              const int imageOffset) {
  std::vector<opj_image_cmptparm_t> params(numComps);
  for (auto& p : params) {
    std::memset(&p, 0, sizeof(p));
    p.dx = 1;
    p.dy = 1;
    p.x0 = imageOffset;
    p.y0 = imageOffset;
    p.w = width;
    p.h = height;
    p.prec = 8;
    p.sgnd = 0;
  }
  opj_image_t* image = opj_image_create(numComps, params.data(), numComps == 1 ? OPJ_CLRSPC_GRAY : OPJ_CLRSPC_SRGB);
  if (!image) {
    return false;
  }
  image->x0 = imageOffset;
  image->y0 = imageOffset;
  image->x1 = imageOffset + width;
  image->y1 = imageOffset + height;
  for (int c = 0; c < numComps; ++c) {
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        image->comps[c].data[y * width + x] = (x * 4 + y * 2 + c * 60) % 256;
      }
    }
  }

  auto cparams = std::make_unique<opj_cparameters_t>();
  opj_set_default_encoder_parameters(cparams.get());
  cparams->tcp_numlayers = 1;
  cparams->tcp_rates[0] = 0;  // Lossless.
  cparams->cp_disto_alloc = 1;
  cparams->numresolution = 4;
  if (tileSize > 0) {
    cparams->tile_size_on = OPJ_TRUE;
    cparams->cp_tdx = tileSize;
    cparams->cp_tdy = tileSize;
  }

  opj_codec_t* codec = opj_create_compress(codestream ? OPJ_CODEC_J2K : OPJ_CODEC_JP2);
  bool ok = codec && opj_setup_encoder(codec, cparams.get(), image);
  // REVIEW-NOTE (2026-10): OpenJPEG opens the file in the ANSI code page -> with a temporary folder
  // outside it (e.g. a Cyrillic user name on a German Windows) the JPEG 2000 tests fail. Not fixed
  // because only the test setup is affected (Jp2Reader reads through QIODevice) and a memory stream
  // here would copy the one in PdfImageEncoder.
  opj_stream_t* stream
      = ok ? opj_stream_create_default_file_stream(QFile::encodeName(path).constData(), OPJ_FALSE) : nullptr;
  ok = ok && stream && opj_start_compress(codec, image, stream) && opj_encode(codec, stream)
       && opj_end_compress(codec, stream);
  if (stream) {
    opj_stream_destroy(stream);
  }
  if (codec) {
    opj_destroy_codec(codec);
  }
  opj_image_destroy(image);
  return ok;
}

// Writes a gray JPEG; exifOrientation 0 writes no EXIF segment.
void writeGrayJpeg(const QString& path,
                   const int width,
                   const int height,
                   const int xDpi,
                   const int yDpi,
                   const bool progressive,
                   const int exifOrientation) {
  jpeg_compress_struct cinfo{};
  jpeg_error_mgr jerr{};
  cinfo.err = jpeg_std_error(&jerr);
  jpeg_create_compress(&cinfo);
  unsigned char* buffer = nullptr;
  unsigned long size = 0;
  jpeg_mem_dest(&cinfo, &buffer, &size);
  cinfo.image_width = width;
  cinfo.image_height = height;
  cinfo.input_components = 1;
  cinfo.in_color_space = JCS_GRAYSCALE;
  jpeg_set_defaults(&cinfo);
  if (progressive) {
    jpeg_simple_progression(&cinfo);
  }
  cinfo.density_unit = 1;  // dpi
  cinfo.X_density = static_cast<UINT16>(xDpi);
  cinfo.Y_density = static_cast<UINT16>(yDpi);
  jpeg_start_compress(&cinfo, TRUE);
  if (exifOrientation != 0) {
    // "Exif\0\0", a big-endian TIFF header and an IFD0 holding only Orientation (0x0112, SHORT).
    const unsigned char exif[]
        = {'E', 'x', 'i', 'f',  0,    0, 'M', 'M', 0, 0x2a, 0, 0, 0,
           8,   0,   1,   0x01, 0x12, 0, 3,   0,   0, 0,    1, 0, static_cast<unsigned char>(exifOrientation),
           0,   0,   0,   0,    0,    0};
    jpeg_write_marker(&cinfo, JPEG_APP0 + 1, exif, sizeof(exif));
  }
  std::vector<JSAMPLE> row(width, 128);
  while (cinfo.next_scanline < cinfo.image_height) {
    JSAMPROW rowPtr = row.data();
    jpeg_write_scanlines(&cinfo, &rowPtr, 1);
  }
  jpeg_finish_compress(&cinfo);
  jpeg_destroy_compress(&cinfo);
  std::unique_ptr<unsigned char, decltype(&std::free)> bufferGuard(buffer, &std::free);
  QFile file(path);
  BOOST_REQUIRE(file.open(QIODevice::WriteOnly));
  BOOST_REQUIRE_EQUAL(file.write(reinterpret_cast<const char*>(buffer), static_cast<qint64>(size)),
                      static_cast<qint64>(size));
}

QStringList loadMessages(const QString& path, QImage& image, const QSize& minSize) {
  ImageLoadErrorCapture capture;
  QFile file(path);
  BOOST_REQUIRE(file.open(QIODevice::ReadOnly));
  image = ImageLoader::load(file, 0, minSize);
  return capture.messages();
}

QStringList metadataMessages(const QString& path, ImageMetadataLoader::Status& status) {
  std::vector<ImageMetadata> pages;
  return readTiffMetadata(path, pages, status);  // Works for all formats.
}

// Neither decoding nor reading the metadata accepts the image, and both say why.
void checkRefusedAsTooLarge(const QString& path, const QSize& size) {
  const QString expected = ImageSizeLimit::errorMessage(size);
  QImage image;
  BOOST_CHECK(loadMessages(path, image).contains(expected));
  BOOST_CHECK(image.isNull());
  BOOST_CHECK(loadMessages(path, image, QSize(100, 100)).contains(expected));
  BOOST_CHECK(image.isNull());

  ImageMetadataLoader::Status status;
  BOOST_CHECK(metadataMessages(path, status).contains(expected));
  BOOST_CHECK(status != ImageMetadataLoader::LOADED);
}

// Sizes over the limit whose pixels are still cheap to hold, should a check be missing.

}  // namespace image_reader_test
