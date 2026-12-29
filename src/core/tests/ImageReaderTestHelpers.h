// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_TESTS_IMAGEREADERTESTHELPERS_H_
#define SCANTAILOR_CORE_TESTS_IMAGEREADERTESTHELPERS_H_

#include <ImageId.h>
#include <ImageLoadErrors.h>
#include <ImageLoader.h>
#include <ImageMetadata.h>
#include <ImageMetadataLoader.h>
#include <ImageSizeLimit.h>
#include <Jp2Reader.h>
#include <TiffDevice.h>
#include <TiffReader.h>
#include <TiffWriter.h>
#include <openjpeg.h>
#include <tiffio.h>

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <vector>

extern "C" {
#include <jpeglib.h>
}

#include "TestHelpers.h"
#include "TestTiffFile.h"

namespace image_reader_test {

struct TiffSpec {
  int width = 0;
  int height = 0;
  uint16_t bitsPerSample = 8;
  uint16_t samplesPerPixel = 1;
  uint16_t sampleFormat = SAMPLEFORMAT_UINT;
  uint16_t photometric = PHOTOMETRIC_MINISBLACK;
  uint16_t compression = COMPRESSION_NONE;
  uint16_t planarConfig = PLANARCONFIG_CONTIG;
  uint32_t tileSize = 0;  // 0 means stripped.
  uint32_t rowsPerStrip = 8;
  bool bigEndian = false;
  std::vector<uint16_t> colormap;  // 3 * 2^bitsPerSample entries for palette images.
  int extraSample = -1;            // The kind of the last sample (EXTRASAMPLE_*), -1 for none.
  uint16_t resolutionUnit = RESUNIT_INCH;
};

// Returns the value of one sample of the image to be written.
using SampleFunc = std::function<double(int x, int y, int sample)>;

void packSample(const TiffSpec& spec, double value, uint8_t* row, size_t index);

bool writeTiffPage(TIFF* tif, const TiffSpec& spec, const SampleFunc& sample);

bool writeTiff(const QString& path, const TiffSpec& spec, const SampleFunc& sample, int numPages = 1);

uint32_t readLe(const QByteArray& data, uint32_t offset, int bytes);

void writeLe(QByteArray& data, uint32_t offset, int bytes, uint32_t value);

uint32_t ifdOffset(const QByteArray& data, int page);

bool setTiffTag(QByteArray& data, uint32_t ifd, uint16_t tag, uint32_t value);

bool claimTiffSize(QByteArray& data, const QSize& size);

QStringList readTiffMetadata(const QString& path,
                             std::vector<ImageMetadata>& pages,
                             ImageMetadataLoader::Status& status);

QImage readTiff(const QString& path, QStringList* messages = nullptr);

int grayAt(const QImage& image, int x, int y);

bool writeJp2(const QString& path,
              int width,
              int height,
              int numComps,
              bool codestream,
              int tileSize = 0,
              int imageOffset = 0);

void writeGrayJpeg(const QString& path,
                   int width,
                   int height,
                   int xDpi,
                   int yDpi,
                   bool progressive,
                   int exifOrientation = 0);

QStringList loadMessages(const QString& path, QImage& image, const QSize& minSize = QSize());

QStringList metadataMessages(const QString& path, ImageMetadataLoader::Status& status);

void checkRefusedAsTooLarge(const QString& path, const QSize& size);

inline const QSize TOO_WIDE(ImageSizeLimit::MAX_SIDE + 1, 64);

}  // namespace image_reader_test

#endif  // ifndef SCANTAILOR_CORE_TESTS_IMAGEREADERTESTHELPERS_H_
