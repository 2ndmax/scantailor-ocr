// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Jp2Reader.h"

#include <openjpeg.h>

#include <QCoreApplication>
#include <QIODevice>
#include <QImage>
#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <vector>

#include "Dpm.h"
#include "ImageLoadErrors.h"
#include "ImageMetadata.h"
#include "ImageSizeLimit.h"
#include "ThreadBudget.h"

namespace {
enum class Jp2Format { NONE, JP2, J2K };

// The JP2 signature box, shared by JP2, JPX (JPF) and JPH files.
const unsigned char JP2_SIGNATURE[12] = {0x00, 0x00, 0x00, 0x0C, 0x6A, 0x50, 0x20, 0x20, 0x0D, 0x0A, 0x87, 0x0A};
// SOC followed by SIZ: a raw codestream (J2K, J2C, JPC, JHC).
const unsigned char J2K_SIGNATURE[4] = {0xFF, 0x4F, 0xFF, 0x51};

Jp2Format detectFormat(QIODevice& device) {
  if (!device.isReadable() || device.isSequential()) {
    return Jp2Format::NONE;
  }
  unsigned char data[sizeof(JP2_SIGNATURE)];
  const qint64 numRead = device.peek(reinterpret_cast<char*>(data), sizeof(data));
  if ((numRead >= static_cast<qint64>(sizeof(JP2_SIGNATURE)))
      && (std::memcmp(data, JP2_SIGNATURE, sizeof(JP2_SIGNATURE)) == 0)) {
    return Jp2Format::JP2;
  }
  if ((numRead >= static_cast<qint64>(sizeof(J2K_SIGNATURE)))
      && (std::memcmp(data, J2K_SIGNATURE, sizeof(J2K_SIGNATURE)) == 0)) {
    return Jp2Format::J2K;
  }
  return Jp2Format::NONE;
}

/*============================== Header parsing ==============================*/

uint16_t readBe16(const unsigned char* p) {
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

uint32_t readBe32(const unsigned char* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8)
         | static_cast<uint32_t>(p[3]);
}

uint64_t readBe64(const unsigned char* p) {
  return (static_cast<uint64_t>(readBe32(p)) << 32) | readBe32(p + 4);
}

constexpr uint32_t boxType(const char (&name)[5]) {
  return (static_cast<uint32_t>(static_cast<unsigned char>(name[0])) << 24)
         | (static_cast<uint32_t>(static_cast<unsigned char>(name[1])) << 16)
         | (static_cast<uint32_t>(static_cast<unsigned char>(name[2])) << 8)
         | static_cast<uint32_t>(static_cast<unsigned char>(name[3]));
}

bool readAt(QIODevice& device, const qint64 pos, unsigned char* buf, const qint64 len) {
  return device.seek(pos) && (device.read(reinterpret_cast<char*>(buf), len) == len);
}

struct Box {
  uint32_t type = 0;
  qint64 dataPos = 0;
  qint64 dataEnd = 0;
};

/**
 * Reads the header of the box starting at \p pos, which has to end
 * no later than \p limit.
 */
bool readBox(QIODevice& device, const qint64 pos, const qint64 limit, Box& box) {
  unsigned char header[16];
  if ((pos + 8 > limit) || !readAt(device, pos, header, 8)) {
    return false;
  }
  uint64_t length = readBe32(header);
  box.type = readBe32(header + 4);
  qint64 headerLength = 8;
  if (length == 1) {
    // 64-bit extended length.
    if ((pos + 16 > limit) || !readAt(device, pos + 8, header + 8, 8)) {
      return false;
    }
    length = readBe64(header + 8);
    headerLength = 16;
  } else if (length == 0) {
    // The box extends to the end of its container.
    length = static_cast<uint64_t>(limit - pos);
  }
  if (length < static_cast<uint64_t>(headerLength)) {
    return false;
  }
  // Be lenient with boxes claiming to extend past their container.
  const qint64 end = (length > static_cast<uint64_t>(limit - pos)) ? limit : pos + static_cast<qint64>(length);
  box.dataPos = pos + headerLength;
  box.dataEnd = end;
  return true;
}

/**
 * Parses a 'resc' or 'resd' box: the resolution in grid points per meter,
 * each coordinate stored as numerator, denominator and a power of ten.
 */
Dpm parseResolution(const unsigned char* data) {
  const uint16_t vNum = readBe16(data);
  const uint16_t vDen = readBe16(data + 2);
  const uint16_t hNum = readBe16(data + 4);
  const uint16_t hDen = readBe16(data + 6);
  const auto vExp = static_cast<int8_t>(data[8]);
  const auto hExp = static_cast<int8_t>(data[9]);
  if ((vNum == 0) || (vDen == 0) || (hNum == 0) || (hDen == 0)) {
    return Dpm();
  }
  const double vertical = double(vNum) / vDen * std::pow(10.0, vExp);
  const double horizontal = double(hNum) / hDen * std::pow(10.0, hExp);
  if ((vertical < 1.0) || (vertical >= INT_MAX) || (horizontal < 1.0) || (horizontal >= INT_MAX)) {
    return Dpm();
  }
  return Dpm(static_cast<int>(std::lround(horizontal)), static_cast<int>(std::lround(vertical)));
}

struct HeaderInfo {
  QSize size;
  Dpm dpm;  // Null if not specified.
};

void parseImageHeaderBox(QIODevice& device, const Box& ihdrBox, QSize& size) {
  unsigned char data[8];
  if ((ihdrBox.dataEnd - ihdrBox.dataPos >= 8) && readAt(device, ihdrBox.dataPos, data, 8)) {
    const uint32_t height = readBe32(data);
    const uint32_t width = readBe32(data + 4);
    if ((width > 0) && (height > 0) && (width <= INT_MAX) && (height <= INT_MAX)) {
      size = QSize(static_cast<int>(width), static_cast<int>(height));
    }
  }
}

void parseResolutionBox(QIODevice& device, const Box& resSuperBox, Dpm& captureDpm, Dpm& displayDpm) {
  Box resBox;
  for (qint64 resPos = resSuperBox.dataPos; readBox(device, resPos, resSuperBox.dataEnd, resBox);
       resPos = resBox.dataEnd) {
    unsigned char data[10];
    if ((resBox.dataEnd - resBox.dataPos < 10) || !readAt(device, resBox.dataPos, data, 10)) {
      continue;
    }
    if (resBox.type == boxType("resc")) {
      captureDpm = parseResolution(data);
    } else if (resBox.type == boxType("resd")) {
      displayDpm = parseResolution(data);
    }
  }
}

bool parseJp2hBox(QIODevice& device, const Box& jp2hBox, HeaderInfo& info) {
  Dpm captureDpm;
  Dpm displayDpm;
  Box child;
  for (qint64 childPos = jp2hBox.dataPos; readBox(device, childPos, jp2hBox.dataEnd, child); childPos = child.dataEnd) {
    if (child.type == boxType("ihdr")) {
      parseImageHeaderBox(device, child, info.size);
    } else if (child.type == boxType("res ")) {
      parseResolutionBox(device, child, captureDpm, displayDpm);
    }
  }
  // The capture resolution is what a scanner writes.
  info.dpm = !captureDpm.isNull() ? captureDpm : displayDpm;
  return !info.size.isEmpty();
}

bool parseJp2Header(QIODevice& device, HeaderInfo& info) {
  const qint64 fileSize = device.size();
  Box box;
  for (qint64 pos = 0; readBox(device, pos, fileSize, box); pos = box.dataEnd) {
    if (box.type == boxType("jp2c")) {
      // The header box has to come before the codestream.
      break;
    }
    if (box.type == boxType("jp2h")) {
      return parseJp2hBox(device, box, info);
    }
  }
  return false;
}

struct CodestreamInfo {
  int64_t width = 0;
  int64_t height = 0;
  uint32_t x1 = 0;
  uint32_t y1 = 0;
  // 0 if the tile grid is invalid or the marker is truncated.
  uint64_t numTiles = 0;
  uint32_t numComps = 0;
};

/**
 * Reads the SIZ marker of the codestream starting at \p pos.
 */
bool readCodestreamInfo(QIODevice& device, const qint64 pos, CodestreamInfo& info) {
  // SOC (2), SIZ marker (2), Lsiz (2), Rsiz (2), Xsiz (4), Ysiz (4), XOsiz (4), YOsiz (4),
  // XTsiz (4), YTsiz (4), XTOsiz (4), YTOsiz (4), Csiz (2)
  unsigned char data[42];
  if (!readAt(device, pos, data, 24) || (std::memcmp(data, J2K_SIGNATURE, sizeof(J2K_SIGNATURE)) != 0)) {
    return false;
  }
  const uint32_t xSiz = readBe32(data + 8);
  const uint32_t ySiz = readBe32(data + 12);
  const uint32_t xOffset = readBe32(data + 16);
  const uint32_t yOffset = readBe32(data + 20);
  if ((xSiz <= xOffset) || (ySiz <= yOffset)) {
    return false;
  }
  info.width = static_cast<int64_t>(xSiz) - xOffset;
  info.height = static_cast<int64_t>(ySiz) - yOffset;
  info.x1 = xSiz;
  info.y1 = ySiz;

  info.numTiles = 0;
  info.numComps = 0;
  if (!readAt(device, pos + 24, data + 24, sizeof(data) - 24)) {
    // The size is all that is needed for the metadata.
    return true;
  }
  const uint64_t tileWidth = readBe32(data + 24);
  const uint64_t tileHeight = readBe32(data + 28);
  const uint32_t tileXOffset = readBe32(data + 32);
  const uint32_t tileYOffset = readBe32(data + 36);
  if ((tileWidth > 0) && (tileHeight > 0) && (tileXOffset < xSiz) && (tileYOffset < ySiz)) {
    // Both factors are below 2^32.
    info.numTiles
        = ((xSiz - tileXOffset + tileWidth - 1) / tileWidth) * ((ySiz - tileYOffset + tileHeight - 1) / tileHeight);
  }
  info.numComps = readBe16(data + 40);
  return true;
}

bool parseJ2kHeader(QIODevice& device, HeaderInfo& info) {
  CodestreamInfo codestream;
  if (!readCodestreamInfo(device, 0, codestream) || (codestream.width > INT_MAX) || (codestream.height > INT_MAX)) {
    return false;
  }
  info.size = QSize(static_cast<int>(codestream.width), static_cast<int>(codestream.height));
  return true;
}

bool parseHeader(QIODevice& device, const Jp2Format format, HeaderInfo& info) {
  const qint64 origPos = device.pos();
  const bool ok = (format == Jp2Format::JP2) ? parseJp2Header(device, info) : parseJ2kHeader(device, info);
  device.seek(origPos);
  return ok;
}

// OpenJPEG decodes every component, 4 bytes per pixel each. An image may hold as many
// samples as one of the largest size with 4 components.
constexpr int64_t MAX_SAMPLES = int64_t(ImageSizeLimit::MAX_PIXELS) * 4;
// OpenJPEG allocates about 5.7 KB per tile and 1.1 KB per tile and component while reading the header.
// Tiles of this size on average keep that well below the memory needed for decoding.
constexpr int64_t MIN_AVERAGE_TILE_SIDE = 32;

/**
 * Whether the codestream is known to exceed the limits on size, components and tiles,
 * which then is reported. OpenJPEG allocates its parameters for every tile and component
 * while reading the header, up to terabytes for a forged one, so this has to be checked
 * before. What can't be read here is left to OpenJPEG.
 */
bool codestreamExceedsLimits(QIODevice& device, const Jp2Format format) {
  qint64 codestreamPos = 0;
  if (format == Jp2Format::JP2) {
    // The size of the codestream, not that of the JP2 header, as OpenJPEG allocates by this one.
    codestreamPos = -1;
    Box box;
    for (qint64 pos = 0; readBox(device, pos, device.size(), box); pos = box.dataEnd) {
      if (box.type == boxType("jp2c")) {
        codestreamPos = box.dataPos;
        break;
      }
    }
  }
  CodestreamInfo info;
  if ((codestreamPos < 0) || !readCodestreamInfo(device, codestreamPos, info)) {
    return false;
  }
  if ((info.x1 > static_cast<uint32_t>(INT32_MAX)) || (info.y1 > static_cast<uint32_t>(INT32_MAX))) {
    ImageLoadErrorCapture::addError(
        QCoreApplication::translate("Jp2Reader", "The JPEG 2000 file header is damaged or incomplete."));
    return true;
  }
  if (ImageSizeLimit::exceeds(info.width, info.height)) {
    ImageLoadErrorCapture::addError(ImageSizeLimit::errorMessage(info.width, info.height));
    return true;
  }

  // Within the size limit, the products below fit in 64 bits.
  const int64_t numPixels = info.width * info.height;
  const int64_t maxComps = std::max<int64_t>(1, MAX_SAMPLES / numPixels);
  if (info.numComps > maxComps) {
    ImageLoadErrorCapture::addError(
        QCoreApplication::translate("Jp2Reader",
                                    "The image has too many components (%1). At its size of %2 × %3 pixels, at "
                                    "most %4 components are possible.")
            .arg(info.numComps)
            .arg(info.width)
            .arg(info.height)
            .arg(maxComps));
    return true;
  }

  // One tile more per direction: the tile grid may start before the image, and a small image may
  // have tiles smaller than the average, each giving a partial tile at both edges.
  const int64_t maxTiles = ((info.width + MIN_AVERAGE_TILE_SIDE - 1) / MIN_AVERAGE_TILE_SIDE + 1)
                           * ((info.height + MIN_AVERAGE_TILE_SIDE - 1) / MIN_AVERAGE_TILE_SIDE + 1);
  if (info.numTiles > static_cast<uint64_t>(maxTiles)) {
    ImageLoadErrorCapture::addError(
        QCoreApplication::translate("Jp2Reader",
                                    "The image is divided into too many tiles (%1). At its size of %2 × %3 "
                                    "pixels, at most %4 tiles are possible.")
            .arg(info.numTiles)
            .arg(info.width)
            .arg(info.height)
            .arg(maxTiles));
    return true;
  }
  return false;
}

/*================================ OpenJPEG ==================================*/

struct OpjMessageCollector {
  std::mutex mutex;
  QStringList errors;
  QStringList warnings;

  void flush() {
    QStringList errs;
    QStringList warns;
    {
      const std::lock_guard<std::mutex> lock(mutex);
      errs.swap(errors);
      warns.swap(warnings);
    }
    for (const QString& msg : errs) {
      ImageLoadErrorCapture::addError(msg);
    }
    for (const QString& msg : warns) {
      ImageLoadErrorCapture::addWarning(msg);
    }
  }
};

struct OpjMessageFlusher {
  OpjMessageCollector& collector;

  ~OpjMessageFlusher() { collector.flush(); }
};

constexpr int MAX_COLLECTED_MESSAGES = 32;

void opjErrorHandler(const char* msg, void* clientData) {
  const QString formatted = QLatin1String("OpenJPEG: ") + QString::fromUtf8(msg);
  if (auto* collector = static_cast<OpjMessageCollector*>(clientData)) {
    const std::lock_guard<std::mutex> lock(collector->mutex);
    if (collector->errors.size() < MAX_COLLECTED_MESSAGES) {
      collector->errors.append(formatted);
    }
  } else {
    ImageLoadErrorCapture::addError(formatted);
  }
}

void opjWarningHandler(const char* msg, void* clientData) {
  const QString formatted = QLatin1String("OpenJPEG: ") + QString::fromUtf8(msg);
  if (auto* collector = static_cast<OpjMessageCollector*>(clientData)) {
    const std::lock_guard<std::mutex> lock(collector->mutex);
    if (collector->warnings.size() < MAX_COLLECTED_MESSAGES) {
      collector->warnings.append(formatted);
    }
  } else {
    ImageLoadErrorCapture::addWarning(formatted);
  }
}

OPJ_SIZE_T streamRead(void* buffer, OPJ_SIZE_T numBytes, void* userData) {
  auto* device = static_cast<QIODevice*>(userData);
  const qint64 numRead = device->read(static_cast<char*>(buffer), static_cast<qint64>(numBytes));
  return (numRead > 0) ? static_cast<OPJ_SIZE_T>(numRead) : static_cast<OPJ_SIZE_T>(-1);
}

OPJ_OFF_T streamSkip(OPJ_OFF_T numBytes, void* userData) {
  auto* device = static_cast<QIODevice*>(userData);
  const qint64 pos = device->pos();
  const qint64 size = device->size();
  if ((pos < 0) || (size < 0)) {
    return -1;
  }
  qint64 target = pos;
  if (numBytes >= 0) {
    target = (numBytes > size - pos) ? size : (pos + numBytes);
  } else {
    target = (numBytes < -pos) ? -1 : (pos + numBytes);
  }
  // At the end of a truncated file, report what was really skipped, so that
  // OpenJPEG doesn't believe it is further on than it is.
  const qint64 skipped = target - pos;
  if ((target < 0) || !device->seek(target)) {
    return -1;
  }
  if ((skipped == 0) && (numBytes > 0)) {
    return -1;
  }
  return skipped;
}

OPJ_BOOL streamSeek(OPJ_OFF_T pos, void* userData) {
  auto* device = static_cast<QIODevice*>(userData);
  return device->seek(pos) ? OPJ_TRUE : OPJ_FALSE;
}

struct StreamDeleter {
  void operator()(opj_stream_t* stream) const { opj_stream_destroy(stream); }
};

struct CodecDeleter {
  void operator()(opj_codec_t* codec) const { opj_destroy_codec(codec); }
};

struct ImageDeleter {
  void operator()(opj_image_t* image) const { opj_image_destroy(image); }
};

using StreamPtr = std::unique_ptr<opj_stream_t, StreamDeleter>;
using CodecPtr = std::unique_ptr<opj_codec_t, CodecDeleter>;
using ImagePtr = std::unique_ptr<opj_image_t, ImageDeleter>;

/**
 * Reads one component of the decoded image, scaled to 8 bits
 * and resampled (nearest neighbour) to the output size.
 */
class Channel {
 public:
  Channel(const opj_image_comp_t& comp, const int outWidth, const int outHeight)
      : m_data(comp.data),
        m_width(static_cast<int>(comp.w)),
        m_height(static_cast<int>(comp.h)),
        m_outHeight(outHeight) {
    const int prec = static_cast<int>(comp.prec);
    m_offset = comp.sgnd ? (1 << (prec - 1)) : 0;
    m_shift = std::max(0, prec - 8);
    m_maxValue = (1 << std::min(prec, 8)) - 1;

    m_columns.resize(outWidth);
    for (int x = 0; x < outWidth; ++x) {
      m_columns[x] = std::min(static_cast<int>(static_cast<int64_t>(x) * m_width / outWidth), m_width - 1);
    }
  }

  const OPJ_INT32* row(const int y) const {
    const int srcY = std::min(static_cast<int>(static_cast<int64_t>(y) * m_height / m_outHeight), m_height - 1);
    return m_data + static_cast<size_t>(srcY) * m_width;
  }

  int value(const OPJ_INT32* row, const int x) const {
    const int64_t shifted = (static_cast<int64_t>(row[m_columns[x]]) + m_offset) >> m_shift;
    const auto v = static_cast<int>(std::min<int64_t>(std::max<int64_t>(shifted, 0), m_maxValue));
    // Precisions below 8 bits are stretched to the full range.
    return (m_maxValue == 255) ? v : v * 255 / m_maxValue;
  }

 private:
  const OPJ_INT32* m_data;
  int m_width;
  int m_height;
  int m_outHeight;
  int m_offset;
  int m_shift;
  int m_maxValue;
  std::vector<int> m_columns;
};

int clampTo8Bit(const int v) {
  return std::min(std::max(v, 0), 255);
}

enum class ColorModel { GRAY, RGB, YCC, CMYK };

bool validateComponents(const opj_image_t& image) {
  const auto numComps = static_cast<int>(image.numcomps);
  for (int i = 0; i < numComps; ++i) {
    const opj_image_comp_t& comp = image.comps[i];
    if (!comp.data || (comp.w == 0) || (comp.h == 0) || (comp.w > INT_MAX) || (comp.h > INT_MAX) || (comp.prec < 1)
        || (comp.prec > 31)) {
      ImageLoadErrorCapture::addError(
          QCoreApplication::translate("Jp2Reader", "The image contains a component that could not be decoded."));
      return false;
    }
  }
  return true;
}

ColorModel detectColorModel(const opj_image_t& image, const int numComps) {
  if ((numComps < 3) || (image.color_space == OPJ_CLRSPC_GRAY)) {
    return ColorModel::GRAY;
  }
  if ((image.color_space == OPJ_CLRSPC_SYCC) || (image.color_space == OPJ_CLRSPC_EYCC)) {
    return ColorModel::YCC;
  }
  if ((image.color_space == OPJ_CLRSPC_CMYK) && (numComps >= 4)) {
    return ColorModel::CMYK;
  }
  return ColorModel::RGB;
}

int channelCountFor(const ColorModel model, const bool hasAlpha) {
  if (model == ColorModel::GRAY) {
    return 1;
  }
  return ((model == ColorModel::CMYK) || hasAlpha) ? 4 : 3;
}

QImage::Format qImageFormatFor(const ColorModel model, const bool hasAlpha) {
  if (model == ColorModel::GRAY) {
    return QImage::Format_Indexed8;
  }
  return hasAlpha ? QImage::Format_ARGB32 : QImage::Format_RGB32;
}

QImage createGrayQImage(const Channel& grayChannel, const int outWidth, const int outHeight) {
  QImage result(outWidth, outHeight, QImage::Format_Indexed8);
  if (result.isNull()) {
    throw std::bad_alloc();
  }
  result.setColorCount(256);
  for (int i = 0; i < 256; ++i) {
    result.setColor(i, qRgb(i, i, i));
  }
  for (int y = 0; y < outHeight; ++y) {
    const OPJ_INT32* src = grayChannel.row(y);
    uint8_t* dst = result.scanLine(y);
    for (int x = 0; x < outWidth; ++x) {
      dst[x] = static_cast<uint8_t>(grayChannel.value(src, x));
    }
  }
  return result;
}

void fillColorScanline(const ColorModel model,
                       const bool hasAlpha,
                       const std::vector<Channel>& channels,
                       const std::vector<const OPJ_INT32*>& rows,
                       const int outWidth,
                       QRgb* dst) {
  for (int x = 0; x < outWidth; ++x) {
    const int v0 = channels[0].value(rows[0], x);
    const int v1 = channels[1].value(rows[1], x);
    const int v2 = channels[2].value(rows[2], x);
    switch (model) {
      case ColorModel::YCC: {
        // ITU-R BT.601 (JFIF) YCbCr to RGB, in 16.16 fixed point.
        const int cb = v1 - 128;
        const int cr = v2 - 128;
        const int r = v0 + ((91881 * cr + 32768) >> 16);
        const int g = v0 - ((22554 * cb + 46802 * cr + 32768) >> 16);
        const int b = v0 + ((116130 * cb + 32768) >> 16);
        dst[x] = qRgb(clampTo8Bit(r), clampTo8Bit(g), clampTo8Bit(b));
        break;
      }
      case ColorModel::CMYK: {
        const int k = 255 - channels[3].value(rows[3], x);
        dst[x] = qRgb((255 - v0) * k / 255, (255 - v1) * k / 255, (255 - v2) * k / 255);
        break;
      }
      default:
        if (hasAlpha) {
          dst[x] = qRgba(v0, v1, v2, channels[3].value(rows[3], x));
        } else {
          dst[x] = qRgb(v0, v1, v2);
        }
        break;
    }
  }
}

QImage toQImage(const opj_image_t& image) {
  const auto numComps = static_cast<int>(image.numcomps);
  if ((numComps < 1) || !validateComponents(image)) {
    return QImage();
  }

  const opj_image_comp_t& first = image.comps[0];
  const uint64_t outWidth64 = static_cast<uint64_t>(first.w) * std::max<OPJ_UINT32>(first.dx, 1);
  const uint64_t outHeight64 = static_cast<uint64_t>(first.h) * std::max<OPJ_UINT32>(first.dy, 1);
  if ((outWidth64 > INT_MAX) || (outHeight64 > INT_MAX)
      || ImageSizeLimit::exceeds(static_cast<qint64>(outWidth64), static_cast<qint64>(outHeight64))) {
    ImageLoadErrorCapture::addError(
        ImageSizeLimit::errorMessage(static_cast<qint64>(std::min<uint64_t>(outWidth64, INT_MAX)),
                                     static_cast<qint64>(std::min<uint64_t>(outHeight64, INT_MAX))));
    return QImage();
  }
  const auto outWidth = static_cast<int>(outWidth64);
  const auto outHeight = static_cast<int>(outHeight64);

  const ColorModel model = detectColorModel(image, numComps);
  const bool hasAlpha = (model == ColorModel::RGB) && (numComps >= 4) && (image.comps[3].alpha != 0);
  const int numChannels = channelCountFor(model, hasAlpha);

  std::vector<Channel> channels;
  channels.reserve(numChannels);
  for (int i = 0; i < numChannels; ++i) {
    channels.emplace_back(image.comps[i], outWidth, outHeight);
  }

  if (model == ColorModel::GRAY) {
    return createGrayQImage(channels[0], outWidth, outHeight);
  }

  QImage result(outWidth, outHeight, qImageFormatFor(model, hasAlpha));
  if (result.isNull()) {
    throw std::bad_alloc();
  }

  std::vector<const OPJ_INT32*> rows(numChannels);
  for (int y = 0; y < outHeight; ++y) {
    for (int c = 0; c < numChannels; ++c) {
      rows[c] = channels[c].row(y);
    }
    fillColorScanline(model, hasAlpha, channels, rows, outWidth, reinterpret_cast<QRgb*>(result.scanLine(y)));
  }
  return result;
}  // toQImage

/**
 * The number of resolution levels that can be discarded when decoding.
 */
int maxReduceFactor(opj_codec_t* codec, const int numComps) {
  opj_codestream_info_v2_t* info = opj_get_cstr_info(codec);
  if (!info) {
    return 0;
  }
  int minResolutions = INT_MAX;
  if (info->m_default_tile_info.tccp_info) {
    for (int i = 0; i < numComps; ++i) {
      minResolutions = std::min<int>(minResolutions, info->m_default_tile_info.tccp_info[i].numresolutions);
    }
  }
  opj_destroy_cstr_info(&info);
  return (minResolutions == INT_MAX) ? 0 : std::max(0, minResolutions - 1);
}

// OpenJPEG keeps every decoded sample as a 32-bit integer. Images needing more
// than this for a full decode are decoded in horizontal strips instead. Strips
// cost some speed (code-blocks at strip boundaries are decoded twice), so only
// really huge images (e.g. large maps or 1200 DPI scans of big originals) take
// that path, while ordinary scans are decoded in one go.
std::atomic<uint64_t> g_stripDecodingThreshold{uint64_t(1) << 30};  // 1 GiB
// The sample memory aimed at per strip.
std::atomic<uint64_t> g_stripBytes{uint64_t(128) << 20};  // 128 MiB
// Strips are at least this high, to limit the overhead at strip boundaries.
std::atomic<uint32_t> g_minStripRows{256};
// Counts the strips decoded so far, so that tests can see the strip path was taken.
std::atomic<uint64_t> g_decodedStrips{0};

// The memory OpenJPEG needs for the samples of a full decode, or nothing if that
// doesn't even fit into 64 bits, which only a forged header can cause.
std::optional<uint64_t> fullDecodeBytes(const opj_image_t& image) {
  uint64_t bytes = sizeof(OPJ_INT32);
  for (const uint64_t factor : {static_cast<uint64_t>(image.x1 - image.x0), static_cast<uint64_t>(image.y1 - image.y0),
                                static_cast<uint64_t>(image.numcomps)}) {
    if ((factor != 0) && (bytes > UINT64_MAX / factor)) {
      return std::nullopt;
    }
    bytes *= factor;
  }
  return bytes;
}

bool isSingleTile(opj_codec_t* codec) {
  opj_codestream_info_v2_t* info = opj_get_cstr_info(codec);
  if (!info) {
    return false;
  }
  const bool singleTile = (info->tw == 1) && (info->th == 1);
  opj_destroy_cstr_info(&info);
  return singleTile;
}

bool hasSubsampledComponents(const opj_image_t& image) {
  for (OPJ_UINT32 i = 0; i < image.numcomps; ++i) {
    if ((image.comps[i].dx != 1) || (image.comps[i].dy != 1)) {
      return true;
    }
  }
  return false;
}

bool hasValidImageBounds(const opj_image_t& image) {
  const auto maxCoord = static_cast<OPJ_UINT32>(INT32_MAX);
  return (image.x0 < image.x1) && (image.y0 < image.y1) && (image.x1 <= maxCoord) && (image.y1 <= maxCoord);
}

bool hasChannelAlpha(const opj_image_t& image, const OPJ_UINT32 numComps) {
  for (OPJ_UINT32 i = 0; i < numComps; ++i) {
    if (image.comps[i].alpha) {
      return true;
    }
  }
  return false;
}

struct StripImageMeta {
  OPJ_UINT32 x0;
  OPJ_UINT32 y0;
  OPJ_UINT32 x1;
  OPJ_UINT32 y1;
  OPJ_UINT32 numComps;
};

bool decodeNextStrip(opj_codec_t* codec,
                     opj_stream_t* stream,
                     opj_image_t* image,
                     const StripImageMeta& meta,
                     const OPJ_UINT32 stripY0,
                     const OPJ_UINT32 stripY1,
                     QImage& result) {
  if (!opj_set_decode_area(codec, image, static_cast<OPJ_INT32>(meta.x0), static_cast<OPJ_INT32>(stripY0),
                           static_cast<OPJ_INT32>(meta.x1), static_cast<OPJ_INT32>(stripY1))
      || !opj_decode(codec, stream, image)) {
    return false;
  }
  // Palettes or channel definitions reorder/expand components unpredictably across strips.
  if ((image->numcomps != meta.numComps) || hasChannelAlpha(*image, meta.numComps)) {
    return false;
  }

  const QImage strip = toQImage(*image);
  if (strip.isNull()) {
    return false;
  }
  if (result.isNull()) {
    result = QImage(static_cast<int>(meta.x1 - meta.x0), static_cast<int>(meta.y1 - meta.y0), strip.format());
    if (result.isNull()) {
      throw std::bad_alloc();
    }
    result.setColorTable(strip.colorTable());
  }
  if ((strip.format() != result.format()) || (strip.width() != result.width())
      || (strip.height() != static_cast<int>(stripY1 - stripY0))) {
    return false;
  }

  const auto bytesToCopy = static_cast<size_t>(std::min(strip.bytesPerLine(), result.bytesPerLine()));
  for (int y = 0; y < strip.height(); ++y) {
    std::memcpy(result.scanLine(static_cast<int>(stripY0 - meta.y0) + y), strip.constScanLine(y), bytesToCopy);
  }
  return true;
}

/**
 * \brief Decodes a single-tiled image strip by strip into the final QImage.
 *
 * OpenJPEG (2.3+) allows repeated opj_set_decode_area() / opj_decode() calls
 * for single-tiled images, allocating memory for the requested area only.
 *
 * \param fallbackNeeded Set if the image turns out to be unsuitable for this
 *        (palettes and channel definitions are applied to each strip by OpenJPEG,
 *        which doesn't combine well with repeated decoding), or if anything fails.
 */
QImage decodeInStrips(opj_codec_t* codec, opj_stream_t* stream, opj_image_t* image, bool& fallbackNeeded) {
  fallbackNeeded = true;
  if (!hasValidImageBounds(*image)) {
    return QImage();
  }

  const StripImageMeta meta{image->x0, image->y0, image->x1, image->y1, image->numcomps};
  const uint64_t bytesPerRow = static_cast<uint64_t>(meta.x1 - meta.x0) * meta.numComps * sizeof(OPJ_INT32);
  const auto rowsPerStrip = static_cast<OPJ_UINT32>(
      std::max<uint64_t>(g_minStripRows.load(), g_stripBytes.load() / std::max<uint64_t>(bytesPerRow, 1)));

  QImage result;
  for (OPJ_UINT32 stripY0 = meta.y0; stripY0 < meta.y1;) {
    const OPJ_UINT32 stripY1 = (meta.y1 - stripY0 > rowsPerStrip) ? stripY0 + rowsPerStrip : meta.y1;
    if (!decodeNextStrip(codec, stream, image, meta, stripY0, stripY1, result)) {
      return QImage();
    }
    ++g_decodedStrips;
    stripY0 = stripY1;
  }

  if (!opj_end_decompress(codec, stream)) {
    return QImage();
  }
  fallbackNeeded = false;
  return result;
}  // decodeInStrips

int applyThumbnailReduceFactor(opj_codec_t* codec,
                               const opj_image_t& image,
                               const int64_t fullWidth,
                               const int64_t fullHeight,
                               const QSize& minSize) {
  if (!minSize.isValid() || minSize.isEmpty()) {
    return 0;
  }
  int reduce = 0;
  const int maxReduce = maxReduceFactor(codec, static_cast<int>(image.numcomps));
  while ((reduce < maxReduce) && (((fullWidth + (int64_t(1) << (reduce + 1)) - 1) >> (reduce + 1)) >= minSize.width())
         && (((fullHeight + (int64_t(1) << (reduce + 1)) - 1) >> (reduce + 1)) >= minSize.height())) {
    ++reduce;
  }
  if ((reduce > 0) && !opj_set_decoded_resolution_factor(codec, static_cast<OPJ_UINT32>(reduce))) {
    return 0;
  }
  return reduce;
}

/**
 * \param allowStrips Whether huge images may be decoded in strips.
 * \param reduce Set to the number of discarded resolution levels.
 * \param stripsFailed Set if strip decoding was attempted and failed,
 *        in which case the caller should retry with allowStrips = false.
 */
QImage decode(QIODevice& device,
              const Jp2Format format,
              const QSize& minSize,
              const bool allowStrips,
              int& reduce,
              bool& stripsFailed) {
  reduce = 0;
  stripsFailed = false;
  if (!device.seek(0)) {
    return QImage();
  }

  StreamPtr stream(opj_stream_create(1 << 20, OPJ_TRUE));
  if (!stream) {
    return QImage();
  }
  opj_stream_set_user_data(stream.get(), &device, nullptr);
  opj_stream_set_user_data_length(stream.get(), static_cast<OPJ_UINT64>(device.size()));
  opj_stream_set_read_function(stream.get(), &streamRead);
  opj_stream_set_skip_function(stream.get(), &streamSkip);
  opj_stream_set_seek_function(stream.get(), &streamSeek);

  OpjMessageCollector messages;
  OpjMessageFlusher flusher{messages};

  CodecPtr codec(opj_create_decompress(format == Jp2Format::JP2 ? OPJ_CODEC_JP2 : OPJ_CODEC_J2K));
  if (!codec) {
    return QImage();
  }
  opj_set_error_handler(codec.get(), &opjErrorHandler, &messages);
  opj_set_warning_handler(codec.get(), &opjWarningHandler, &messages);

  opj_dparameters_t parameters;
  opj_set_default_decoder_parameters(&parameters);
  if (!opj_setup_decoder(codec.get(), &parameters)) {
    return QImage();
  }
  // Decoding is by far the most expensive part, and OpenJPEG parallelizes it well.
  // Its share of the threads (see ThreadBudget), so that pages decoded side by side don't overbook.
  // Failure just means OpenJPEG was built without thread support.
  opj_codec_set_threads(codec.get(), ThreadBudget::threadsForCurrentTask());

  opj_image_t* rawImage = nullptr;
  if (!opj_read_header(stream.get(), codec.get(), &rawImage)) {
    if (rawImage) {
      opj_image_destroy(rawImage);
    }
    return QImage();
  }
  ImagePtr image(rawImage);

  // The size of the codestream, not that of the JP2 header, as OpenJPEG allocates by this one.
  // Components with subsampling are scaled up to it by toQImage(). Checked again here for the
  // codestreams codestreamExceedsLimits() couldn't read.
  if (!hasValidImageBounds(*image)) {
    ImageLoadErrorCapture::addError(
        QCoreApplication::translate("Jp2Reader", "The JPEG 2000 file header is damaged or incomplete."));
    return QImage();
  }
  const int64_t fullWidth = static_cast<int64_t>(image->x1) - image->x0;
  const int64_t fullHeight = static_cast<int64_t>(image->y1) - image->y0;
  if (ImageSizeLimit::exceeds(fullWidth, fullHeight)) {
    ImageLoadErrorCapture::addError(ImageSizeLimit::errorMessage(fullWidth, fullHeight));
    return QImage();
  }

  reduce = applyThumbnailReduceFactor(codec.get(), *image, fullWidth, fullHeight, minSize);

  if (allowStrips && (reduce == 0)) {
    const std::optional<uint64_t> decodeBytes = fullDecodeBytes(*image);
    if (!decodeBytes) {
      return QImage();
    }
    if ((*decodeBytes > g_stripDecodingThreshold.load()) && !hasSubsampledComponents(*image)
        && isSingleTile(codec.get())) {
      return decodeInStrips(codec.get(), stream.get(), image.get(), stripsFailed);
    }
  }

  if (!opj_decode(codec.get(), stream.get(), image.get()) || !opj_end_decompress(codec.get(), stream.get())) {
    return QImage();
  }

  return toQImage(*image);
}  // decode
}  // namespace

Jp2Reader::StripDecodingOverride::StripDecodingOverride(const uint64_t thresholdBytes,
                                                        const uint64_t stripBytes,
                                                        const uint32_t minStripRows)
    : m_oldThresholdBytes(g_stripDecodingThreshold.exchange(thresholdBytes)),
      m_oldStripBytes(g_stripBytes.exchange(stripBytes)),
      m_oldMinStripRows(g_minStripRows.exchange(std::max<uint32_t>(minStripRows, 1))),
      m_decodedStripsAtStart(g_decodedStrips.load()) {}

Jp2Reader::StripDecodingOverride::~StripDecodingOverride() {
  g_stripDecodingThreshold = m_oldThresholdBytes;
  g_stripBytes = m_oldStripBytes;
  g_minStripRows = m_oldMinStripRows;
}

uint64_t Jp2Reader::StripDecodingOverride::decodedStrips() const {
  return g_decodedStrips.load() - m_decodedStripsAtStart;
}

bool Jp2Reader::canRead(QIODevice& device) {
  return detectFormat(device) != Jp2Format::NONE;
}

ImageMetadataLoader::Status Jp2Reader::readMetadata(QIODevice& device,
                                                    const VirtualFunction<void, const ImageMetadata&>& out) {
  const Jp2Format format = detectFormat(device);
  if (format == Jp2Format::NONE) {
    return ImageMetadataLoader::FORMAT_NOT_RECOGNIZED;
  }

  // The same limits as for decoding, so that a file is refused when added, not only when its page
  // is loaded. In a JP2 file they apply to the codestream, whose size may differ from the header's.
  const qint64 origPos = device.pos();
  const bool exceedsLimits = codestreamExceedsLimits(device, format);
  device.seek(origPos);
  if (exceedsLimits) {
    return ImageMetadataLoader::GENERIC_ERROR;
  }

  HeaderInfo info;
  if (!parseHeader(device, format, info)) {
    ImageLoadErrorCapture::addError(
        QCoreApplication::translate("Jp2Reader", "The JPEG 2000 file header is damaged or incomplete."));
    return ImageMetadataLoader::GENERIC_ERROR;
  }

  out(ImageMetadata(info.size, Dpi(info.dpm)));
  return ImageMetadataLoader::LOADED;
}

QImage Jp2Reader::readImage(QIODevice& device, const QSize& minSize) {
  // The signature has to be checked at the beginning of the file,
  // wherever the device was left by a previous read.
  if (!device.seek(0)) {
    return QImage();
  }
  const Jp2Format format = detectFormat(device);
  if (format == Jp2Format::NONE) {
    return QImage();
  }

  if (codestreamExceedsLimits(device, format)) {
    return QImage();
  }
  HeaderInfo info;
  parseHeader(device, format, info);

  int reduce = 0;
  auto decodeWithFallback = [&](const QSize& min) {
    bool stripsFailed = false;
    QImage decoded = decode(device, format, min, true, reduce, stripsFailed);
    if (decoded.isNull() && stripsFailed) {
      // Strip decoding isn't possible for this file. Try in one go.
      decoded = decode(device, format, min, false, reduce, stripsFailed);
    }
    return decoded;
  };

  QImage image = decodeWithFallback(minSize);
  if (image.isNull() && (reduce > 0)) {
    // Some files have tiles with fewer resolution levels than announced
    // in the main header. Try again at full resolution.
    image = decodeWithFallback(QSize());
  }
  if (image.isNull()) {
    return QImage();
  }

  if (!info.dpm.isNull()) {
    image.setDotsPerMeterX(std::max(1, info.dpm.horizontal() >> reduce));
    image.setDotsPerMeterY(std::max(1, info.dpm.vertical() >> reduce));
  }
  return image;
}
