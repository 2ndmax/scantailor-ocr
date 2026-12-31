// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "TiffWriter.h"

#include <BitOps.h>
#include <Constants.h>
#include <Grayscale.h>
#include <tiffio.h>

#include <QCoreApplication>
#include <QDebug>
#include <QSaveFile>
#include <QStringList>
#include <QtCore/QFile>
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>

#include "Dpm.h"
#include "ImageLoadErrors.h"
#include "TiffDevice.h"
#include "TiffReader.h"

namespace {

consteval std::array<uint8_t, 256> makeReverseBitsLut() {
  std::array<uint8_t, 256> lut{};
  for (size_t i = 0; i < lut.size(); ++i) {
    lut[i] = imageproc::reverseBits(static_cast<uint8_t>(i));
  }
  return lut;
}

constexpr std::array<uint8_t, 256> kReverseBitsLut = makeReverseBitsLut();
static_assert(kReverseBitsLut[0x00] == 0x00 && kReverseBitsLut[0x01] == 0x80 && kReverseBitsLut[0xB3] == 0xCD
              && kReverseBitsLut[0xFF] == 0xFF);

}  // namespace


/** The highest color index used by an 8-bit palette image. */
static int maxColorIndex(const QImage& image) {
  int maxIndex = 0;
  for (int y = 0; y < image.height(); ++y) {
    const uint8_t* line = image.scanLine(y);
    maxIndex = std::max(maxIndex, int(*std::max_element(line, line + image.width())));
  }
  return maxIndex;
}

bool TiffWriter::writeImage(const QString& filePath, const QImage& image, const Compression& compression) {
  TiffReader::installMessageHandlers();

  ImageLoadErrorCapture capture;
  const bool ok = writeImageToFile(filePath, image, compression);
  if (!ok) {
    QStringList messages = capture.messages();
    if (messages.isEmpty()) {
      messages.push_back(QCoreApplication::translate("TiffWriter", "Unknown error."));
    }
    ImageLoadErrorReporter::instance().reportWriteFailure(filePath, messages);
  }
  return ok;
}

bool TiffWriter::writeImageToFile(const QString& filePath, const QImage& image, const Compression& compression) {
  if (image.isNull()) {
    ImageLoadErrorCapture::addError(QCoreApplication::translate("TiffWriter", "There is no image to write."));
    return false;
  }

  // Written to a temporary file that replaces the old one only when complete: a failure (e.g. a
  // full disk) or a crash keeps the previous output, and readers never see a half-written file.
  QSaveFile file(filePath);
  if (!file.open(QIODevice::WriteOnly)) {
    ImageLoadErrorCapture::addError(file.errorString());
    return false;
  }

  if (!writeImage(file, image, compression)) {
    file.cancelWriting();
    return false;
  }
  // commit() flushes Qt's write buffer, so a write failure may only show up here.
  if (!file.commit()) {
    ImageLoadErrorCapture::addError(file.errorString());
    return false;
  }
  return true;
}

bool TiffWriter::writeImage(QIODevice& device, const QImage& image, const Compression& compression) {
  if (image.isNull()) {
    return false;
  }
  if (!device.isWritable()) {
    return false;
  }
  if (device.isSequential()) {
    // libtiff needs to be able to seek.
    return false;
  }

  // Libtiff seems to be buggy with L or H flags, so we use B.
  TiffHandle tif(tiff_device::open(device, "file", "wBm", tiff_device::Access::WRITE));
  if (!tif.handle()) {
    return false;
  }

  TIFFSetField(tif.handle(), TIFFTAG_IMAGEWIDTH, uint32_t(image.width()));
  TIFFSetField(tif.handle(), TIFFTAG_IMAGELENGTH, uint32_t(image.height()));
  TIFFSetField(tif.handle(), TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT);
  TIFFSetField(tif.handle(), TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
  setDpm(tif, Dpm(image));

  bool ok;
  switch (image.format()) {
    case QImage::Format_Mono:
    case QImage::Format_MonoLSB:
    case QImage::Format_Indexed8:
      ok = writeBitonalOrIndexed8Image(tif, image, compression);
      break;
    default:
      if (image.hasAlphaChannel()) {
        ok = writeARGB32Image(tif, image.convertToFormat(QImage::Format_ARGB32), compression);
      } else {
        ok = writeRGB32Image(tif, image.convertToFormat(QImage::Format_RGB32), compression);
      }
      break;
  }

  // The last strip and the directory are only written when flushing.
  // TIFFClose() does that as well, but can't report failures.
  if (ok && !TIFFFlush(tif.handle())) {
    ok = false;
  }
  return ok;
}  // TiffWriter::writeImage

/**
 * Set the physical resolution, if it's defined.
 */
void TiffWriter::setDpm(const TiffHandle& tif, const Dpm& dpm) {
  using namespace constants;

  if (dpm.isNull()) {
    return;
  }

  auto xres = 0.01 * dpm.horizontal();  // cm
  auto yres = 0.01 * dpm.vertical();    // cm
  uint16_t unit = RESUNIT_CENTIMETER;

  // If we have a round (or almost round) DPI, then
  // write it as DPI rather than dots per cm.
  const double xdpi = dpm.horizontal() * DPM2DPI;
  const double ydpi = dpm.vertical() * DPM2DPI;
  const double roundedXdpi = std::floor(xdpi + 0.5);
  const double roundedYdpi = std::floor(ydpi + 0.5);
  if ((std::fabs(xdpi - roundedXdpi) < 0.02) && (std::fabs(ydpi - roundedYdpi) < 0.02)) {
    xres = roundedXdpi;
    yres = roundedYdpi;
    unit = RESUNIT_INCH;
  }

  TIFFSetField(tif.handle(), TIFFTAG_XRESOLUTION, xres);
  TIFFSetField(tif.handle(), TIFFTAG_YRESOLUTION, yres);
  TIFFSetField(tif.handle(), TIFFTAG_RESOLUTIONUNIT, unit);
}

void TiffWriter::setCompression(const TiffHandle& tif, const int compression, const int jpegQuality) {
  TIFFSetField(tif.handle(), TIFFTAG_COMPRESSION, uint16_t(compression));
  if (compression == COMPRESSION_JPEG) {
    // A pseudo tag of the JPEG codec, so it has to follow the compression.
    TIFFSetField(tif.handle(), TIFFTAG_JPEGQUALITY,
                 std::clamp(jpegQuality, TiffCompression::MIN_JPEG_QUALITY, TiffCompression::MAX_JPEG_QUALITY));
  }
}

void TiffWriter::setPredictor(const TiffHandle& tif, const int compression) {
  // Storing the difference to the left neighbour makes smooth pictures compress much better.
  // Every reader of these methods knows it. Like the compression, it has to be set first.
  switch (compression) {
    case COMPRESSION_LZW:
    case COMPRESSION_DEFLATE:
    case COMPRESSION_ADOBE_DEFLATE:
    case COMPRESSION_LZMA:
      TIFFSetField(tif.handle(), TIFFTAG_PREDICTOR, uint16_t(PREDICTOR_HORIZONTAL));
      break;
    default:
      break;
  }
}

static uint16_t selectBitonalOrIndexed8Photometric(const QImage& image, const bool isMono) {
  if (!isMono) {
    return image.isGrayscale() ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_PALETTE;
  }
  if (image.colorCount() < 2) {
    // Without a color table Qt treats bit 0 as black and bit 1 as white (MINISBLACK).
    return PHOTOMETRIC_MINISBLACK;
  }
  // Some programs don't understand
  // palettized binary images, so don't
  // use a palette for black and white images.
  const uint32_t c0 = image.color(0);
  const uint32_t c1 = image.color(1);
  if ((c0 == 0xffffffff) && (c1 == 0xff000000)) {
    return PHOTOMETRIC_MINISWHITE;
  }
  if ((c0 == 0xff000000) && (c1 == 0xffffffff)) {
    return PHOTOMETRIC_MINISBLACK;
  }
  return image.isGrayscale() ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_PALETTE;
}

static void writePaletteColorMap(TIFF* tif, const QImage& image, const int bitsPerSample) {
  const int numColors = 1 << bitsPerSample;
  QVector<QRgb> colorTable(image.colorTable());
  if (colorTable.size() > numColors) {
    colorTable.resize(numColors);
  }
  std::vector<uint16_t> pr(numColors, 0);
  std::vector<uint16_t> pg(numColors, 0);
  std::vector<uint16_t> pb(numColors, 0);
  for (int i = 0; i < colorTable.size(); ++i) {
    const QRgb rgb = colorTable[i];
    pr[i] = static_cast<unsigned short>((0xFFFF * qRed(rgb) + 128) / 255);
    pg[i] = static_cast<unsigned short>((0xFFFF * qGreen(rgb) + 128) / 255);
    pb[i] = static_cast<unsigned short>((0xFFFF * qBlue(rgb) + 128) / 255);
  }
  TIFFSetField(tif, TIFFTAG_COLORMAP, &pr[0], &pg[0], &pb[0]);
}

bool TiffWriter::writeBitonalOrIndexed8Image(const TiffHandle& tif,
                                             const QImage& image,
                                             const Compression& compression) {
  TIFFSetField(tif.handle(), TIFFTAG_SAMPLESPERPIXEL, uint16_t(1));

  const bool isMono = (image.format() == QImage::Format_Mono) || (image.format() == QImage::Format_MonoLSB);
  uint16_t bitsPerSample = isMono ? 1 : 8;
  const uint16_t photometric = selectBitonalOrIndexed8Photometric(image, isMono);

  if (isMono) {
    setCompression(tif, compression.bw, compression.jpegQuality);
  } else if (photometric == PHOTOMETRIC_PALETTE) {
    // Palette images, such as posterized ones, have their own setting.
    int method = compression.palette;
    if (method == COMPRESSION_JPEG) {
      // JPEG can't store them.
      method = COMPRESSION_LZW;
    }
    setCompression(tif, method, compression.jpegQuality);
    // Up to 16 colors fit into 4 bits, which every TIFF reader understands.
    if (maxColorIndex(image) < 16) {
      bitsPerSample = 4;
    }
  } else {
    setCompression(tif, compression.color, compression.jpegQuality);
    setPredictor(tif, compression.color);
  }

  TIFFSetField(tif.handle(), TIFFTAG_BITSPERSAMPLE, bitsPerSample);
  TIFFSetField(tif.handle(), TIFFTAG_PHOTOMETRIC, photometric);

  if (photometric == PHOTOMETRIC_PALETTE) {
    writePaletteColorMap(tif.handle(), image, bitsPerSample);
  }

  if (image.format() == QImage::Format_Indexed8) {
    return (bitsPerSample == 4) ? write4bitLines(tif, image) : write8bitLines(tif, image);
  }
  return (image.format() == QImage::Format_MonoLSB) ? writeBinaryLinesReversed(tif, image)
                                                    : writeBinaryLinesAsIs(tif, image);
}  // TiffWriter::writeBitonalOrIndexed8Image

bool TiffWriter::writeRGB32Image(const TiffHandle& tif, const QImage& image, const Compression& compression) {
  assert(image.format() == QImage::Format_RGB32);

  TIFFSetField(tif.handle(), TIFFTAG_SAMPLESPERPIXEL, uint16_t(3));
  setCompression(tif, compression.color, compression.jpegQuality);
  setPredictor(tif, compression.color);
  TIFFSetField(tif.handle(), TIFFTAG_BITSPERSAMPLE, uint16_t(8));
  if (compression.color == COMPRESSION_JPEG) {
    // The usual form of JPEG in TIFF: brightness and color separately, the color
    // at half resolution. This makes the files much smaller than JPEG in RGB.
    // libtiff converts the RGB lines we pass.
    TIFFSetField(tif.handle(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(tif.handle(), TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
  } else {
    TIFFSetField(tif.handle(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
  }

  const int width = image.width();
  const int height = image.height();

  std::vector<uint8_t> tmpLine(static_cast<size_t>(width) * 3);

  // Libtiff expects "RR GG BB" sequences regardless of CPU byte order.

  for (int y = 0; y < height; ++y) {
    const auto* pSrc = reinterpret_cast<const uint32_t*>(image.constScanLine(y));
    uint8_t* pDst = &tmpLine[0];
    for (int x = 0; x < width; ++x) {
      const uint32_t ARGB = *pSrc;
      pDst[0] = static_cast<uint8_t>(ARGB >> 16);
      pDst[1] = static_cast<uint8_t>(ARGB >> 8);
      pDst[2] = static_cast<uint8_t>(ARGB);
      ++pSrc;
      pDst += 3;
    }
    if (TIFFWriteScanline(tif.handle(), &tmpLine[0], y) == -1) {
      return false;
    }
  }
  return true;
}  // TiffWriter::writeRGB32Image

bool TiffWriter::writeARGB32Image(const TiffHandle& tif, const QImage& image, const Compression& compression) {
  assert(image.format() == QImage::Format_ARGB32);

  TIFFSetField(tif.handle(), TIFFTAG_SAMPLESPERPIXEL, uint16_t(4));
  // Without this, readers take the fourth sample for something unspecified (libtiff:
  // premultiplied alpha). QImage::Format_ARGB32 is not premultiplied.
  const uint16_t extraSample = EXTRASAMPLE_UNASSALPHA;
  TIFFSetField(tif.handle(), TIFFTAG_EXTRASAMPLES, uint16_t(1), &extraSample);
  // JPEG can't store the alpha channel.
  const int method = (compression.color == COMPRESSION_JPEG) ? COMPRESSION_LZW : compression.color;
  setCompression(tif, method, compression.jpegQuality);
  setPredictor(tif, method);
  TIFFSetField(tif.handle(), TIFFTAG_BITSPERSAMPLE, uint16_t(8));
  TIFFSetField(tif.handle(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);

  const int width = image.width();
  const int height = image.height();

  std::vector<uint8_t> tmpLine(static_cast<size_t>(width) * 4);

  // Libtiff expects "RR GG BB AA" sequences regardless of CPU byte order.

  for (int y = 0; y < height; ++y) {
    const auto* pSrc = reinterpret_cast<const uint32_t*>(image.constScanLine(y));
    uint8_t* pDst = &tmpLine[0];
    for (int x = 0; x < width; ++x) {
      const uint32_t ARGB = *pSrc;
      pDst[0] = static_cast<uint8_t>(ARGB >> 16);
      pDst[1] = static_cast<uint8_t>(ARGB >> 8);
      pDst[2] = static_cast<uint8_t>(ARGB);
      pDst[3] = static_cast<uint8_t>(ARGB >> 24);
      ++pSrc;
      pDst += 4;
    }
    if (TIFFWriteScanline(tif.handle(), &tmpLine[0], y) == -1) {
      return false;
    }
  }
  return true;
}  // TiffWriter::writeARGB32Image

bool TiffWriter::write8bitLines(const TiffHandle& tif, const QImage& image) {
  const int width = image.width();
  const int height = image.height();

  // TIFFWriteScanline() can actually modify the data you pass it,
  // so we have to use a temporary buffer even when no coversion
  // is required.
  std::vector<uint8_t> tmpLine(width, 0);

  for (int y = 0; y < height; ++y) {
    const uint8_t* srcLine = image.scanLine(y);
    memcpy(&tmpLine[0], srcLine, tmpLine.size());
    if (TIFFWriteScanline(tif.handle(), &tmpLine[0], y) == -1) {
      return false;
    }
  }
  return true;
}

bool TiffWriter::write4bitLines(const TiffHandle& tif, const QImage& image) {
  const int width = image.width();
  const int height = image.height();

  // Two pixels per byte, the left one in the high bits.
  std::vector<uint8_t> tmpLine((width + 1) / 2, 0);

  for (int y = 0; y < height; ++y) {
    const uint8_t* srcLine = image.scanLine(y);
    for (int x = 0; x < width; x += 2) {
      const uint8_t right = (x + 1 < width) ? srcLine[x + 1] : 0;
      tmpLine[x / 2] = static_cast<uint8_t>((srcLine[x] << 4) | (right & 0x0F));
    }
    if (TIFFWriteScanline(tif.handle(), &tmpLine[0], y) == -1) {
      return false;
    }
  }
  return true;
}

bool TiffWriter::writeBinaryLinesAsIs(const TiffHandle& tif, const QImage& image) {
  const int width = image.width();
  const int height = image.height();
  // TIFFWriteScanline() can actually modify the data you pass it,
  // so we have to use a temporary buffer even when no coversion
  // is required.
  const int bpl = (width + 7) / 8;
  std::vector<uint8_t> tmpLine(bpl, 0);

  for (int y = 0; y < height; ++y) {
    const uint8_t* srcLine = image.scanLine(y);
    memcpy(&tmpLine[0], srcLine, bpl);
    if (TIFFWriteScanline(tif.handle(), &tmpLine[0], y) == -1) {
      return false;
    }
  }
  return true;
}

bool TiffWriter::writeBinaryLinesReversed(const TiffHandle& tif, const QImage& image) {
  const int width = image.width();
  const int height = image.height();

  const int bpl = (width + 7) / 8;
  std::vector<uint8_t> tmpLine(bpl, 0);

  for (int y = 0; y < height; ++y) {
    const uint8_t* srcLine = image.scanLine(y);
    for (int i = 0; i < bpl; ++i) {
      tmpLine[i] = kReverseBitsLut[srcLine[i]];
    }
    if (TIFFWriteScanline(tif.handle(), &tmpLine[0], y) == -1) {
      return false;
    }
  }
  return true;
}
