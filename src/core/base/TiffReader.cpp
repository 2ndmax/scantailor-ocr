// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "TiffReader.h"

#include <tiff.h>
#include <tiffio.h>

#include <QCoreApplication>
#include <QDebug>
#include <QIODevice>
#include <QImage>
#include <algorithm>
#include <cassert>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <vector>

#include "Dpm.h"
#include "ImageLoadErrors.h"
#include "ImageMetadata.h"
#include "ImageSizeLimit.h"
#include "TiffDevice.h"

class TiffReader::TiffHeader {
 public:
  enum Signature { INVALID_SIGNATURE, TIFF_BIG_ENDIAN, TIFF_LITTLE_ENDIAN };

  TiffHeader() : m_signature(INVALID_SIGNATURE), m_version(0) {}

  TiffHeader(Signature signature, int version) : m_signature(signature), m_version(version) {}

  Signature signature() const { return m_signature; }

  int version() const { return m_version; }

 private:
  Signature m_signature;
  int m_version;
};


struct TiffReader::TiffInfo {
  int width;
  int height;
  uint16_t bitsPerSample;
  uint16_t samplesPerPixel;
  uint16_t sampleFormat;
  uint16_t photometric;
  uint16_t compression;
  uint16_t planarConfig;

  explicit TiffInfo(const TiffHandle& tif);

  bool mapsToBinaryOrIndexed8() const;

  bool needsNumericConversion() const;
};


TiffReader::TiffInfo::TiffInfo(const TiffHandle& tif)
    : width(0),
      height(0),
      bitsPerSample(1),
      samplesPerPixel(1),
      sampleFormat(SAMPLEFORMAT_UINT),
      photometric(PHOTOMETRIC_MINISBLACK),
      compression(COMPRESSION_NONE),
      planarConfig(PLANARCONFIG_CONTIG) {
  TIFFGetField(tif.handle(), TIFFTAG_COMPRESSION, &compression);
  switch (compression) {
    case COMPRESSION_CCITTFAX3:
    case COMPRESSION_CCITTFAX4:
    case COMPRESSION_CCITTRLE:
    case COMPRESSION_CCITTRLEW:
      photometric = PHOTOMETRIC_MINISWHITE;
      break;
    default:
      break;
  }

  uint32_t w = 0;
  uint32_t h = 0;
  TIFFGetField(tif.handle(), TIFFTAG_IMAGEWIDTH, &w);
  TIFFGetField(tif.handle(), TIFFTAG_IMAGELENGTH, &h);
  if ((w <= static_cast<uint32_t>(INT_MAX)) && (h <= static_cast<uint32_t>(INT_MAX))) {
    width = static_cast<int>(w);
    height = static_cast<int>(h);
  }

  TIFFGetField(tif.handle(), TIFFTAG_BITSPERSAMPLE, &bitsPerSample);
  TIFFGetField(tif.handle(), TIFFTAG_SAMPLESPERPIXEL, &samplesPerPixel);
  TIFFGetField(tif.handle(), TIFFTAG_SAMPLEFORMAT, &sampleFormat);
  TIFFGetField(tif.handle(), TIFFTAG_PHOTOMETRIC, &photometric);
  TIFFGetFieldDefaulted(tif.handle(), TIFFTAG_PLANARCONFIG, &planarConfig);

  if (sampleFormat == SAMPLEFORMAT_VOID) {
    // "Untyped data" is treated as unsigned integers by libtiff as well.
    sampleFormat = SAMPLEFORMAT_UINT;
  }
}

bool TiffReader::TiffInfo::mapsToBinaryOrIndexed8() const {
  // Note: bitsPerSample == 0 has to be rejected as well. Not only is it
  // meaningless, it would also lead to a division by zero when building the
  // color table in extractBinaryOrIndexed8Image().
  if ((samplesPerPixel != 1) || (sampleFormat != SAMPLEFORMAT_UINT) || (bitsPerSample < 1) || (bitsPerSample > 8)) {
    return false;
  }

  switch (photometric) {
    case PHOTOMETRIC_PALETTE:
    case PHOTOMETRIC_MINISBLACK:
    case PHOTOMETRIC_MINISWHITE:
      return true;
    default:
      break;
  }
  return false;
}

bool TiffReader::TiffInfo::needsNumericConversion() const {
  switch (photometric) {
    case PHOTOMETRIC_MINISBLACK:
    case PHOTOMETRIC_MINISWHITE:
      if (samplesPerPixel < 1) {
        return false;
      }
      break;
    case PHOTOMETRIC_RGB:
      if (samplesPerPixel < 3) {
        return false;
      }
      break;
    default:
      return false;
  }

  switch (sampleFormat) {
    case SAMPLEFORMAT_IEEEFP:
      return (bitsPerSample == 16) || (bitsPerSample == 32) || (bitsPerSample == 64);
    case SAMPLEFORMAT_INT:
      return (bitsPerSample == 8) || (bitsPerSample == 16) || (bitsPerSample == 32);
    case SAMPLEFORMAT_UINT:
      // Up to 16 bits are handled by the RGBA interface.
      return bitsPerSample == 32;
    default:
      break;
  }
  return false;
}

namespace {
QString formatTiffMessage(const char* module, const char* fmt, va_list ap) {
  char buf[1024];
  std::vsnprintf(buf, sizeof(buf), fmt, ap);
  QString message = QString::fromLocal8Bit(buf);
  if (module && *module) {
    message = QString::fromLocal8Bit(module) + QLatin1String(": ") + message;
  }
  return message;
}

void tiffErrorHandler(const char* module, const char* fmt, va_list ap) {
  ImageLoadErrorCapture::addError(formatTiffMessage(module, fmt, ap));
}

void tiffWarningHandler(const char* module, const char* fmt, va_list ap) {
  ImageLoadErrorCapture::addWarning(formatTiffMessage(module, fmt, ap));
}

/**
 * libtiff's default handlers print to stderr, which is invisible in a GUI
 * application. Ours forward the messages to ImageLoadErrorCapture, so they
 * can be shown to the user.
 */
void ensureTiffHandlersInstalled() {
  static const bool installed = []() {
    TIFFSetErrorHandler(&tiffErrorHandler);
    TIFFSetWarningHandler(&tiffWarningHandler);
    return true;
  }();
  (void) installed;
}

QString unsupportedCompressionMessage(const uint16_t compression) {
  return QCoreApplication::translate("TiffReader",
                                     "The compression method \"%1\" is not supported by the libtiff library "
                                     "ScanTailor OCR was built with.")
      .arg(TiffReader::compressionName(compression));
}

QString invalidDimensionsMessage() {
  return QCoreApplication::translate("TiffReader", "The image dimensions are missing or invalid.");
}

/**
 * libtiff decides which extra sample is alpha, and also takes an unspecified one
 * of an RGB image for it. Asking it keeps gray and CMYK pages opaque.
 */
bool rgbaImageHasAlpha(TIFF* tif) {
  TIFFRGBAImage rgba;
  char message[1024] = "";
  if (!TIFFRGBAImageBegin(&rgba, tif, 0, message)) {
    // TIFFReadRGBAImageOriented() fails the same way and reports the reason.
    return false;
  }
  const bool hasAlpha = (rgba.alpha != 0);
  TIFFRGBAImageEnd(&rgba);
  return hasAlpha;
}

constexpr uint64_t MAX_TILE_BYTES = 256ULL * 1024 * 1024;
constexpr uint16_t MAX_SAMPLES_PER_PIXEL = 16;

size_t checkedBandBytes(const uint64_t rows, const uint64_t rowBytes64) {
  const uint64_t bytes = rows * rowBytes64;
  if ((rowBytes64 != 0) && ((bytes / rowBytes64 != rows) || (bytes > std::numeric_limits<size_t>::max() / 2))) {
    throw std::bad_alloc();
  }
  return static_cast<size_t>(bytes);
}

// REVIEW-NOTE (2026-10): p >= numPlanes -> planes[p] and planeRows[p] are out of bounds
// (cppcheck objectIndex). Not fixed because both vectors are created with numPlanes entries
// and the loop stops at numPlanes.
template <typename RowFunc>
void emitBandRows(const uint32_t y0,
                  const uint32_t rows,
                  const int numPlanes,
                  const size_t rowBytes,
                  const std::vector<std::vector<uint8_t>>& planes,
                  std::vector<const uint8_t*>& planeRows,
                  RowFunc& rowFunc) {
  for (uint32_t r = 0; r < rows; ++r) {
    for (int p = 0; p < numPlanes; ++p) {
      planeRows[p] = planes[p].data() + r * rowBytes;
    }
    rowFunc(static_cast<int>(y0 + r), planeRows.data());
  }
}

bool readTiledBand(TIFF* tif,
                   const uint32_t y0,
                   const uint32_t rows,
                   const uint32_t width,
                   const uint32_t tileWidth,
                   const uint64_t tileRowBytes,
                   const uint64_t rowBytes64,
                   const int numPlanes,
                   const int bitsPerPixel,
                   std::vector<uint8_t>& tile,
                   std::vector<std::vector<uint8_t>>& planes) {
  const auto rowBytes = static_cast<size_t>(rowBytes64);
  for (int p = 0; p < numPlanes; ++p) {
    for (uint32_t x0 = 0; x0 < width; x0 += tileWidth) {
      if (TIFFReadTile(tif, tile.data(), x0, y0, 0, static_cast<uint16_t>(p)) < 0) {
        return false;
      }
      // Tile widths are multiples of 16, so a tile always starts at a byte boundary.
      const uint64_t offset = static_cast<uint64_t>(x0) * bitsPerPixel / 8;
      if (offset >= rowBytes64) {
        break;
      }
      const auto numBytes = static_cast<size_t>(std::min<uint64_t>(tileRowBytes, rowBytes64 - offset));
      for (uint32_t r = 0; r < rows; ++r) {
        std::memcpy(planes[p].data() + r * rowBytes + offset, tile.data() + r * tileRowBytes, numBytes);
      }
    }
  }
  return true;
}

template <typename RowFunc>
bool readTiledRasterRows(TIFF* tif,
                         const int width,
                         const int height,
                         const int numPlanes,
                         const int bitsPerPixel,
                         const uint64_t rowBytes64,
                         std::vector<std::vector<uint8_t>>& planes,
                         std::vector<const uint8_t*>& planeRows,
                         RowFunc& rowFunc) {
  uint32_t tileWidth = 0;
  uint32_t tileHeight = 0;
  TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
  TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileHeight);
  const tmsize_t tileSize = TIFFTileSize(tif);
  const uint64_t tileRowBytes = TIFFTileRowSize64(tif);
  if ((tileWidth == 0) || (tileHeight == 0) || (tileWidth > static_cast<uint32_t>(ImageSizeLimit::MAX_SIDE))
      || (tileHeight > static_cast<uint32_t>(ImageSizeLimit::MAX_SIDE)) || (tileSize <= 0) || (tileRowBytes == 0)
      || (static_cast<uint64_t>(tileSize) > MAX_TILE_BYTES)
      || (static_cast<uint64_t>(tileSize) < tileRowBytes * std::min<uint64_t>(tileHeight, height))) {
    ImageLoadErrorCapture::addError(QCoreApplication::translate("TiffReader", "Invalid tile layout."));
    return false;
  }
  const uint32_t bandRows = std::min<uint32_t>(tileHeight, static_cast<uint32_t>(height));

  std::vector<uint8_t> tile(static_cast<size_t>(tileSize));
  for (auto& plane : planes) {
    plane.resize(checkedBandBytes(bandRows, rowBytes64));
  }

  const auto rowBytes = static_cast<size_t>(rowBytes64);
  for (uint32_t y0 = 0; y0 < static_cast<uint32_t>(height); y0 += tileHeight) {
    const uint32_t rows = std::min<uint32_t>(tileHeight, static_cast<uint32_t>(height) - y0);
    if (!readTiledBand(tif, y0, rows, static_cast<uint32_t>(width), tileWidth, tileRowBytes, rowBytes64, numPlanes,
                       bitsPerPixel, tile, planes)) {
      return false;
    }
    emitBandRows(y0, rows, numPlanes, rowBytes, planes, planeRows, rowFunc);
  }
  return true;
}

template <typename RowFunc>
bool readStripedRasterRows(TIFF* tif,
                           const int height,
                           const int numPlanes,
                           const uint64_t rowBytes64,
                           std::vector<std::vector<uint8_t>>& planes,
                           std::vector<const uint8_t*>& planeRows,
                           RowFunc& rowFunc) {
  uint32_t rowsPerStrip = 0;
  TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &rowsPerStrip);
  if ((rowsPerStrip == 0) || (rowsPerStrip > static_cast<uint32_t>(height))) {
    rowsPerStrip = static_cast<uint32_t>(height);
  }

  for (auto& plane : planes) {
    plane.resize(checkedBandBytes(rowsPerStrip, rowBytes64));
  }

  const auto rowBytes = static_cast<size_t>(rowBytes64);
  for (uint32_t y0 = 0; y0 < static_cast<uint32_t>(height); y0 += rowsPerStrip) {
    const uint32_t rows = std::min<uint32_t>(rowsPerStrip, static_cast<uint32_t>(height) - y0);
    const tmsize_t expected = static_cast<tmsize_t>(checkedBandBytes(rows, rowBytes64));
    for (int p = 0; p < numPlanes; ++p) {
      const uint32_t strip = TIFFComputeStrip(tif, y0, static_cast<uint16_t>(p));
      const tmsize_t numRead = TIFFReadEncodedStrip(tif, strip, planes[p].data(), expected);
      if (numRead < 0) {
        return false;
      }
      if (numRead < expected) {
        // A short strip. Don't expose whatever was left in the buffer.
        std::memset(planes[p].data() + numRead, 0, static_cast<size_t>(expected - numRead));
      }
    }
    emitBandRows(y0, rows, numPlanes, rowBytes, planes, planeRows, rowFunc);
  }
  return true;
}

/**
 * \brief Decodes the image row by row, regardless of whether it's stored
 *        in strips or in tiles.
 *
 * Unlike TIFFReadScanline(), this works with tiled images and doesn't
 * degrade to quadratic complexity with separate sample planes, because
 * whole strips / tiles are decoded at once.
 *
 * \param numPlanes The number of sample planes to deliver. Must be 1 for
 *        PLANARCONFIG_CONTIG, and at most SamplesPerPixel otherwise.
 * \param bitsPerPixel The number of bits per pixel within one plane.
 * \param rowFunc Called as rowFunc(y, planeRows) for each row, top to bottom.
 *        planeRows[p] points to the packed samples of plane p.
 */
template <typename RowFunc>
bool readRasterRows(TIFF* tif,
                    const int width,
                    const int height,
                    const int numPlanes,
                    const int bitsPerPixel,
                    RowFunc rowFunc) {
  const uint64_t rowBytes64 = TIFFScanlineSize64(tif);
  if (rowBytes64 == 0) {
    return false;
  }
  // Make sure a row really holds enough bits for a full row of pixels,
  // or the callers would read past the end of the buffer.
  if (rowBytes64 * 8 < static_cast<uint64_t>(width) * static_cast<uint64_t>(bitsPerPixel)) {
    ImageLoadErrorCapture::addError(QCoreApplication::translate("TiffReader", "Inconsistent image layout."));
    return false;
  }

  std::vector<std::vector<uint8_t>> planes(numPlanes);
  std::vector<const uint8_t*> planeRows(numPlanes);
  if (TIFFIsTiled(tif)) {
    return readTiledRasterRows(tif, width, height, numPlanes, bitsPerPixel, rowBytes64, planes, planeRows, rowFunc);
  }
  return readStripedRasterRows(tif, height, numPlanes, rowBytes64, planes, planeRows, rowFunc);
}  // readRasterRows

using SampleReader = double (*)(const uint8_t* row, size_t index);

template <typename T>
double readTypedSample(const uint8_t* row, const size_t index) {
  T value;
  std::memcpy(&value, row + index * sizeof(T), sizeof(T));
  return static_cast<double>(value);
}

double halfToDouble(const uint16_t half) {
  const bool negative = (half & 0x8000) != 0;
  const int exponent = (half >> 10) & 0x1f;
  const int mantissa = half & 0x3ff;
  double value;
  if (exponent == 0) {
    value = std::ldexp(static_cast<double>(mantissa), -24);
  } else if (exponent == 0x1f) {
    value = (mantissa != 0) ? std::numeric_limits<double>::quiet_NaN() : std::numeric_limits<double>::infinity();
  } else {
    value = std::ldexp(static_cast<double>(mantissa | 0x400), exponent - 25);
  }
  return negative ? -value : value;
}

double readHalfSample(const uint8_t* row, const size_t index) {
  uint16_t half;
  std::memcpy(&half, row + index * sizeof(half), sizeof(half));
  return halfToDouble(half);
}

SampleReader sampleReaderFor(const uint16_t sampleFormat, const uint16_t bitsPerSample) {
  switch (sampleFormat) {
    case SAMPLEFORMAT_IEEEFP:
      switch (bitsPerSample) {
        case 16:
          return &readHalfSample;
        case 32:
          return &readTypedSample<float>;
        case 64:
          return &readTypedSample<double>;
        default:
          break;
      }
      break;
    case SAMPLEFORMAT_INT:
      switch (bitsPerSample) {
        case 8:
          return &readTypedSample<int8_t>;
        case 16:
          return &readTypedSample<int16_t>;
        case 32:
          return &readTypedSample<int32_t>;
        default:
          break;
      }
      break;
    case SAMPLEFORMAT_UINT:
      switch (bitsPerSample) {
        case 8:
          return &readTypedSample<uint8_t>;
        case 16:
          return &readTypedSample<uint16_t>;
        case 32:
          return &readTypedSample<uint32_t>;
        default:
          break;
      }
      break;
    default:
      break;
  }
  return nullptr;
}

bool applyPaletteColorMap(TIFF* tif, const int numColors, QImage& image) {
  uint16_t* pr = nullptr;
  uint16_t* pg = nullptr;
  uint16_t* pb = nullptr;
  TIFFGetField(tif, TIFFTAG_COLORMAP, &pr, &pg, &pb);
  if (!pr || !pg || !pb) {
    ImageLoadErrorCapture::addError(
        QCoreApplication::translate("TiffReader", "The color palette of the image is missing."));
    return false;
  }
  // Note: libtiff delivers the colormap already converted to the host
  // byte order, so no byte swapping must be done here.

  // Some writers store 8-bit instead of 16-bit palette entries. Detect
  // that the same way libtiff's RGBA interface does.
  bool eightBitPalette = true;
  for (int i = 0; i < numColors; ++i) {
    if ((pr[i] >= 256) || (pg[i] >= 256) || (pb[i] >= 256)) {
      eightBitPalette = false;
      break;
    }
  }

  const double f = eightBitPalette ? 1.0 : 255.0 / 65535.0;
  for (int i = 0; i < numColors; ++i) {
    const auto r = (uint32_t) std::lround(pr[i] * f);
    const auto g = (uint32_t) std::lround(pg[i] * f);
    const auto b = (uint32_t) std::lround(pb[i] * f);
    const uint32_t a = 0xFF000000;
    image.setColor(i, a | (r << 16) | (g << 8) | b);
  }
  return true;
}

bool applyBinaryOrIndexed8ColorTable(TIFF* tif, const uint16_t photometric, const int numColors, QImage& image) {
  if (photometric == PHOTOMETRIC_PALETTE) {
    return applyPaletteColorMap(tif, numColors, image);
  }
  if (photometric == PHOTOMETRIC_MINISBLACK) {
    const double f = 255.0 / (numColors - 1);
    for (int i = 0; i < numColors; ++i) {
      const auto gray = (int) std::lround(i * f);
      image.setColor(i, qRgb(gray, gray, gray));
    }
    return true;
  }
  if (photometric == PHOTOMETRIC_MINISWHITE) {
    const double f = 255.0 / (numColors - 1);
    int c = numColors - 1;
    for (int i = 0; i < numColors; ++i, --c) {
      const auto gray = (int) std::lround(c * f);
      image.setColor(i, qRgb(gray, gray, gray));
    }
    return true;
  }
  return false;
}

void unpackBinaryOrIndexed8Row(const uint8_t* src,
                               uint8_t* dst,
                               const int width,
                               const int bitsPerSample,
                               const unsigned dstMask) {
  if (bitsPerSample == 1) {
    std::memcpy(dst, src, static_cast<size_t>((width + 7) / 8));
    return;
  }
  if (bitsPerSample == 8) {
    std::memcpy(dst, src, static_cast<size_t>(width));
    return;
  }
  unsigned accum = 0;
  int bitsInAccum = 0;
  for (int i = width; i > 0; --i, ++dst) {
    while (bitsInAccum < bitsPerSample) {
      accum <<= 8;
      accum |= *src;
      bitsInAccum += 8;
      ++src;
    }
    bitsInAccum -= bitsPerSample;
    *dst = static_cast<uint8_t>((accum >> bitsInAccum) & dstMask);
  }
}

struct NumericLayout {
  SampleReader readSample;
  bool separate;
  int pixelStride;
  int channels;

  double sampleAt(const uint8_t* const* planeRows, const int x, const int c) const {
    if (separate) {
      return readSample(planeRows[c], static_cast<size_t>(x));
    }
    return readSample(planeRows[0], static_cast<size_t>(x) * pixelStride + c);
  }
};

struct NumericScaler {
  double lo;
  double hi;
  double halfLo;
  double span;
  bool useHalf;
  bool invert;

  static NumericScaler create(const double lo, const double hi, const bool invert) {
    // If hi - lo overflows double (e.g. float64 spanning [-1e308, +1e308]), work in halves
    // to avoid +inf / NaN in (v - lo) * scale.
    const double fullSpan = hi - lo;
    const bool useHalf = !std::isfinite(fullSpan);
    const double halfLo = lo * 0.5;
    const double span = useHalf ? (hi * 0.5 - halfLo) : fullSpan;
    return {lo, hi, halfLo, span, useHalf, invert};
  }

  int to8Bit(double v) const {
    if (std::isnan(v)) {
      v = lo;
    }
    v = std::min(std::max(v, lo), hi);
    const double offset = useHalf ? (v * 0.5 - halfLo) : (v - lo);
    const double t = (span > 0.0) ? (offset / span) : 0.0;
    const int level = std::clamp(static_cast<int>(std::lround(t * 255.0)), 0, 255);
    return invert ? 255 - level : level;
  }
};

bool scanNumericMinMax(TIFF* tif,
                       const int width,
                       const int height,
                       const int numPlanes,
                       const int bitsPerPixel,
                       const NumericLayout& layout,
                       double& minValue,
                       double& maxValue) {
  minValue = std::numeric_limits<double>::infinity();
  maxValue = -std::numeric_limits<double>::infinity();
  return readRasterRows(tif, width, height, numPlanes, bitsPerPixel, [&](int, const uint8_t* const* rows) {
    for (int x = 0; x < width; ++x) {
      for (int c = 0; c < layout.channels; ++c) {
        const double v = layout.sampleAt(rows, x, c);
        if (std::isfinite(v)) {
          minValue = std::min(minValue, v);
          maxValue = std::max(maxValue, v);
        }
      }
    }
  });
}

bool determineNumericRange(TIFF* tif,
                           const int width,
                           const int height,
                           const int numPlanes,
                           const int bitsPerPixel,
                           const uint16_t sampleFormat,
                           const NumericLayout& layout,
                           double& lo,
                           double& hi) {
  double sMin = 0.0;
  double sMax = 0.0;
  bool haveRange = false;
  if (TIFFGetField(tif, TIFFTAG_SMINSAMPLEVALUE, &sMin) && TIFFGetField(tif, TIFFTAG_SMAXSAMPLEVALUE, &sMax)
      && std::isfinite(sMin) && std::isfinite(sMax) && (sMax > sMin)) {
    lo = sMin;
    hi = sMax;
    haveRange = true;
  }

  if (!haveRange) {
    // No usable hints in the file, so we have to look at the data.
    double minValue = 0.0;
    double maxValue = 0.0;
    if (!scanNumericMinMax(tif, width, height, numPlanes, bitsPerPixel, layout, minValue, maxValue)) {
      return false;
    }
    if (!(minValue <= maxValue)) {
      // Not a single finite value.
      minValue = 0.0;
      maxValue = 1.0;
    }
    if ((sampleFormat == SAMPLEFORMAT_IEEEFP) && (minValue >= 0.0) && (maxValue <= 1.0)) {
      // The usual convention for floating point images.
      lo = 0.0;
      hi = 1.0;
    } else {
      lo = minValue;
      hi = maxValue;
    }
  }
  if (!(hi > lo)) {
    hi = lo + 1.0;
  }
  return true;
}

void writeNumericRow(const int y,
                     const uint8_t* const* rows,
                     const NumericLayout& layout,
                     const NumericScaler& scaler,
                     const int width,
                     const bool rgb,
                     QImage& image) {
  if (rgb) {
    auto* dst = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < width; ++x) {
      dst[x] = qRgb(scaler.to8Bit(layout.sampleAt(rows, x, 0)), scaler.to8Bit(layout.sampleAt(rows, x, 1)),
                    scaler.to8Bit(layout.sampleAt(rows, x, 2)));
    }
  } else {
    uint8_t* dst = image.scanLine(y);
    for (int x = 0; x < width; ++x) {
      dst[x] = static_cast<uint8_t>(scaler.to8Bit(layout.sampleAt(rows, x, 0)));
    }
  }
}
}  // namespace

bool TiffReader::canRead(QIODevice& device) {
  if (!device.isReadable()) {
    return false;
  }
  if (device.isSequential()) {
    // libtiff needs to be able to seek.
    return false;
  }

  TiffHeader header(readHeader(device));
  return checkHeader(header);
}

ImageMetadataLoader::Status TiffReader::readMetadata(QIODevice& device,
                                                     const VirtualFunction<void, const ImageMetadata&>& out) {
  if (!device.isReadable()) {
    return ImageMetadataLoader::GENERIC_ERROR;
  }
  if (device.isSequential()) {
    // libtiff needs to be able to seek.
    return ImageMetadataLoader::GENERIC_ERROR;
  }

  if (!checkHeader(TiffHeader(readHeader(device)))) {
    return ImageMetadataLoader::FORMAT_NOT_RECOGNIZED;
  }

  ensureTiffHandlersInstalled();

  TiffHandle tif(tiff_device::open(device, "TIFF", "rBm", tiff_device::Access::READ));
  if (!tif.handle()) {
    return ImageMetadataLoader::GENERIC_ERROR;
  }

  // Pages are only reported once all of them turned out to be readable.
  // A page we would fail to decode later is better rejected right away,
  // while the user is still importing files.
  //
  // REVIEW-NOTE (2026-10): reduced-resolution/mask IFDs (TIFFTAG_SUBFILETYPE) are imported as
  // pages -> an extra small page may appear. Not fixed because skipping them would shift page
  // numbers of existing projects.
  std::vector<ImageMetadata> pages;
  while (true) {
    const TiffInfo info(tif);
    if (!TIFFIsCODECConfigured(info.compression)) {
      ImageLoadErrorCapture::addError(unsupportedCompressionMessage(info.compression));
      return ImageMetadataLoader::GENERIC_ERROR;
    }
    // TiffInfo leaves sizes beyond INT_MAX at 0, so this also catches those.
    if ((info.width <= 0) || (info.height <= 0)) {
      ImageLoadErrorCapture::addError(invalidDimensionsMessage());
      return ImageMetadataLoader::GENERIC_ERROR;
    }
    pages.push_back(currentPageMetadata(tif));

    if (TIFFLastDirectory(tif.handle())) {
      break;
    }
    // A directory chain that loops back also ends here: libtiff detects it and returns 0.
    if (!TIFFReadDirectory(tif.handle())) {
      // Another page is announced but its directory can't be read, so neither it nor any
      // page after it is reachable. The pages so far are taken over, and the caller is told
      // that the file was only read in part, rather than losing the rest without a word.
      ImageLoadErrorCapture::addPartialRead(
          QCoreApplication::translate("TiffReader", "Page %1 of this file is damaged.")
              .arg(static_cast<int>(pages.size()) + 1));
      break;
    }
  }

  for (const ImageMetadata& page : pages) {
    out(page);
  }
  return ImageMetadataLoader::LOADED;
}

static void convertAbgrToArgb(const uint32_t* src, uint32_t* dst, int count) {
  for (int i = 0; i < count; ++i) {
    const uint32_t srcWord = src[i];
    uint32_t dstWord = srcWord & 0xFF000000;  // A
    dstWord |= (srcWord & 0x00FF0000) >> 16;  // B
    dstWord |= srcWord & 0x0000FF00;          // G
    dstWord |= (srcWord & 0x000000FF) << 16;  // R
    dst[i] = dstWord;
  }
}

QImage TiffReader::readImage(QIODevice& device, const int pageNum) {
  if (!device.isReadable()) {
    return QImage();
  }
  if (device.isSequential()) {
    // libtiff needs to be able to seek.
    return QImage();
  }

  TiffHeader header(readHeader(device));
  if (!checkHeader(header)) {
    return QImage();
  }

  ensureTiffHandlersInstalled();

  TiffHandle tif(tiff_device::open(device, "TIFF", "rBm", tiff_device::Access::READ));
  if (!tif.handle()) {
    return QImage();
  }

  // libtiff addresses directories with a 16-bit type, so anything outside
  // that range has to be rejected rather than silently truncated.
  if ((pageNum < 0) || (pageNum > 0xffff)) {
    return QImage();
  }
  if (!TIFFSetDirectory(tif.handle(), static_cast<uint16_t>(pageNum))) {
    // Counting the directories only follows their links, so a page whose directory
    // can't be read still counts.
    if (static_cast<tdir_t>(pageNum) >= TIFFNumberOfDirectories(tif.handle())) {
      ImageLoadErrorCapture::addError(
          QCoreApplication::translate("TiffReader", "Page %1 doesn't exist in this file.").arg(pageNum + 1));
    } else {
      ImageLoadErrorCapture::addError(
          QCoreApplication::translate("TiffReader", "Page %1 of this file is damaged.").arg(pageNum + 1));
    }
    return QImage();
  }

  const TiffInfo info(tif);
  if ((info.width <= 0) || (info.height <= 0)) {
    // Missing or nonsensical ImageWidth / ImageLength tags.
    ImageLoadErrorCapture::addError(invalidDimensionsMessage());
    return QImage();
  }
  if (ImageSizeLimit::exceeds(info.width, info.height)) {
    ImageLoadErrorCapture::addError(ImageSizeLimit::errorMessage(info.width, info.height));
    return QImage();
  }
  if (info.samplesPerPixel > MAX_SAMPLES_PER_PIXEL) {
    ImageLoadErrorCapture::addError(QCoreApplication::translate("TiffReader", "Inconsistent image layout."));
    return QImage();
  }
  if (TIFFIsTiled(tif.handle())) {
    uint32_t tileWidth = 0;
    uint32_t tileHeight = 0;
    TIFFGetField(tif.handle(), TIFFTAG_TILEWIDTH, &tileWidth);
    TIFFGetField(tif.handle(), TIFFTAG_TILELENGTH, &tileHeight);
    const tmsize_t tileSize = TIFFTileSize(tif.handle());
    if ((tileWidth == 0) || (tileHeight == 0) || (tileWidth > static_cast<uint32_t>(ImageSizeLimit::MAX_SIDE))
        || (tileHeight > static_cast<uint32_t>(ImageSizeLimit::MAX_SIDE)) || (tileSize <= 0)
        || (static_cast<uint64_t>(tileSize) > MAX_TILE_BYTES)) {
      ImageLoadErrorCapture::addError(QCoreApplication::translate("TiffReader", "Invalid tile layout."));
      return QImage();
    }
  }

  if (!TIFFIsCODECConfigured(info.compression)) {
    ImageLoadErrorCapture::addError(unsupportedCompressionMessage(info.compression));
    return QImage();
  }

  const ImageMetadata metadata(currentPageMetadata(tif));

  QImage image;

  if (info.mapsToBinaryOrIndexed8()) {
    // Common case optimization.
    image = extractBinaryOrIndexed8Image(tif, info);
    if (image.isNull()) {
      // Last resort: libtiff's RGBA interface copes with a few more exotic
      // layouts and is more lenient with damaged data.
      image = readRgbaImage(tif, info);
    }
  } else if (info.needsNumericConversion()) {
    image = extractNumericImage(tif, info);
  } else {
    // General case.
    image = readRgbaImage(tif, info);
  }

  if (image.isNull()) {
    return QImage();
  }

  if (!metadata.dpi().isNull()) {
    const Dpm dpm(metadata.dpi());
    image.setDotsPerMeterX(dpm.horizontal());
    image.setDotsPerMeterY(dpm.vertical());
  }
  return image;
}  // TiffReader::readImage

void TiffReader::installMessageHandlers() {
  ensureTiffHandlersInstalled();
}

QString TiffReader::compressionName(const unsigned compression) {
  if (compression <= 0xffff) {
    if (const TIFFCodec* codec = TIFFFindCODEC(static_cast<uint16_t>(compression))) {
      if (codec->name && *codec->name) {
        return QString::fromLatin1(codec->name);
      }
    }
  }

  // Schemes libtiff doesn't know about at all.
  switch (compression) {
    case 33003:
    case 33005:
    case 34712:
      return QStringLiteral("JPEG 2000");
    case 34892:
      return QStringLiteral("Lossy JPEG (DNG)");
    case 50002:
    case 52546:
      return QStringLiteral("JPEG XL");
    default:
      break;
  }
  return QStringLiteral("#%1").arg(compression);
}

TiffReader::TiffHeader TiffReader::readHeader(QIODevice& device) {
  unsigned char data[4];
  if (device.peek((char*) data, sizeof(data)) != sizeof(data)) {
    return TiffHeader();
  }

  const uint16_t versionByte0 = data[2];
  const uint16_t versionByte1 = data[3];

  if ((data[0] == 0x4d) && (data[1] == 0x4d)) {
    const uint16_t version = static_cast<uint16_t>((versionByte0 << 8) + versionByte1);
    return TiffHeader(TiffHeader::TIFF_BIG_ENDIAN, version);
  } else if ((data[0] == 0x49) && (data[1] == 0x49)) {
    const uint16_t version = static_cast<uint16_t>((versionByte1 << 8) + versionByte0);
    return TiffHeader(TiffHeader::TIFF_LITTLE_ENDIAN, version);
  } else {
    return TiffHeader();
  }
}

bool TiffReader::checkHeader(const TiffHeader& header) {
  if (header.signature() == TiffHeader::INVALID_SIGNATURE) {
    return false;
  }
  if ((header.version() != 42) && (header.version() != 43)) {
    return false;
  }
  return true;
}

ImageMetadata TiffReader::currentPageMetadata(const TiffHandle& tif) {
  uint32_t width = 0, height = 0;
  float xres = 0, yres = 0;
  uint16_t resUnit = 0;
  TIFFGetField(tif.handle(), TIFFTAG_IMAGEWIDTH, &width);
  TIFFGetField(tif.handle(), TIFFTAG_IMAGELENGTH, &height);
  TIFFGetField(tif.handle(), TIFFTAG_XRESOLUTION, &xres);
  TIFFGetField(tif.handle(), TIFFTAG_YRESOLUTION, &yres);
  TIFFGetFieldDefaulted(tif.handle(), TIFFTAG_RESOLUTIONUNIT, &resUnit);
  return ImageMetadata(QSize(width, height), getDpi(xres, yres, resUnit));
}

Dpi TiffReader::getDpi(float xres, float yres, unsigned resUnit) {
  // The rationals may be anything up to 2^32-1 in a damaged file, and rounding a value
  // beyond INT_MAX to int is undefined. No scanner comes near 100000 dpi.
  static const double maxDpi = 100000;
  const auto plausible = [](const double dpi) { return std::isfinite(dpi) && (dpi >= 0) && (dpi < maxDpi); };
  switch (resUnit) {
    case RESUNIT_INCH:  // inch
      if (!plausible(xres) || !plausible(yres)) {
        return Dpi();
      }
      return Dpi(qRound(xres), qRound(yres));
    case RESUNIT_CENTIMETER:  // cm
      if (!plausible(xres * 2.54) || !plausible(yres * 2.54)) {
        return Dpi();
      }
      return Dpm(qRound(xres * 100), qRound(yres * 100));
    default:
      break;
  }
  return Dpi();
}

// REVIEW-NOTE (2026-10): TIFFTAG_ORIENTATION is ignored on the fast paths and only partly honored
// by TIFFReadRGBAImageOriented -> such pages may load mirrored or rotated. Not fixed because the
// user corrects rotation in Fix Orientation anyway and a fix would turn pages of existing projects.
QImage TiffReader::extractBinaryOrIndexed8Image(const TiffHandle& tif, const TiffInfo& info) {
  QImage::Format format = QImage::Format_Indexed8;
  if (info.bitsPerSample == 1) {
    // Because we specify B option when opening, we can
    // always use Format_Mono, and not Format_MonoLSB.
    format = QImage::Format_Mono;
  }

  QImage image(info.width, info.height, format);
  if (image.isNull()) {
    throw std::bad_alloc();
  }

  const int numColors = 1 << info.bitsPerSample;
  image.setColorCount(numColors);
  if (!applyBinaryOrIndexed8ColorTable(tif.handle(), info.photometric, numColors, image)) {
    return QImage();
  }

  const int width = info.width;
  const int bitsPerSample = info.bitsPerSample;
  const unsigned dstMask = (1u << bitsPerSample) - 1;

  const bool ok = readRasterRows(
      tif.handle(), width, info.height, 1, bitsPerSample, [&](const int y, const uint8_t* const* planeRows) {
        unpackBinaryOrIndexed8Row(planeRows[0], image.scanLine(y), width, bitsPerSample, dstMask);
      });

  if (!ok) {
    // QImage doesn't zero its buffer, so a partially read image would
    // expose uninitialized memory. Report the failure instead.
    return QImage();
  }
  return image;
}  // TiffReader::extractBinaryOrIndexed8Image

QImage TiffReader::extractNumericImage(const TiffHandle& tif, const TiffInfo& info) {
  const SampleReader readSample = sampleReaderFor(info.sampleFormat, info.bitsPerSample);
  if (!readSample) {
    ImageLoadErrorCapture::addError(
        QCoreApplication::translate("TiffReader", "Unsupported sample format (%1 bits per sample, format %2).")
            .arg(info.bitsPerSample)
            .arg(info.sampleFormat));
    return QImage();
  }

  const bool rgb = info.photometric == PHOTOMETRIC_RGB;
  const int channels = rgb ? 3 : 1;
  const bool separate = (info.planarConfig == PLANARCONFIG_SEPARATE) && (info.samplesPerPixel > 1);
  const int numPlanes = separate ? channels : 1;
  const int pixelStride = separate ? 1 : info.samplesPerPixel;
  const int bitsPerPixel = info.bitsPerSample * pixelStride;
  const int width = info.width;
  const int height = info.height;
  const NumericLayout layout{readSample, separate, pixelStride, channels};

  // Figure out the range of values to map onto 0..255.
  double lo = 0.0;
  double hi = 0.0;
  if (!determineNumericRange(tif.handle(), width, height, numPlanes, bitsPerPixel, info.sampleFormat, layout, lo, hi)) {
    return QImage();
  }

  const NumericScaler scaler = NumericScaler::create(lo, hi, info.photometric == PHOTOMETRIC_MINISWHITE);

  QImage image(width, height, rgb ? QImage::Format_RGB32 : QImage::Format_Indexed8);
  if (image.isNull()) {
    throw std::bad_alloc();
  }
  if (!rgb) {
    image.setColorCount(256);
    for (int i = 0; i < 256; ++i) {
      image.setColor(i, qRgb(i, i, i));
    }
  }

  const bool ok = readRasterRows(
      tif.handle(), width, height, numPlanes, bitsPerPixel,
      [&](const int y, const uint8_t* const* rows) { writeNumericRow(y, rows, layout, scaler, width, rgb, image); });
  if (!ok) {
    return QImage();
  }
  return image;
}  // TiffReader::extractNumericImage

QImage TiffReader::readRgbaImage(const TiffHandle& tif, const TiffInfo& info) {
  char emsg[1024] = {};
  if (!TIFFRGBAImageOK(tif.handle(), emsg)) {
    if (emsg[0] != '\0') {
      ImageLoadErrorCapture::addError(QString::fromLocal8Bit(emsg));
    }
    return QImage();
  }

  // libtiff's RGBA interface always returns associated (premultiplied) alpha,
  // converting unassociated alpha if necessary. Without alpha it delivers opaque pixels.
  QImage image(info.width, info.height,
               rgbaImageHasAlpha(tif.handle()) ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32);
  if (image.isNull()) {
    throw std::bad_alloc();
  }

  // The lines of a 32-bit QImage have no padding, so libtiff can write into it directly.
  assert(image.bytesPerLine() == 4 * info.width);
  auto* pixels = reinterpret_cast<uint32_t*>(image.bits());
  if (!TIFFReadRGBAImageOriented(tif.handle(), info.width, info.height, pixels, ORIENTATION_TOPLEFT, 0)) {
    return QImage();
  }
  // libtiff delivers ABGR words.
  for (int y = 0; y < info.height; ++y) {
    uint32_t* line = pixels + static_cast<size_t>(y) * info.width;
    convertAbgrToArgb(line, line, info.width);
  }
  return image;
}  // TiffReader::readRgbaImage
