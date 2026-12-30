// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PdfImageEncoder.h"

#include <imageproc/BadAllocIfNull.h>
#include <openjpeg.h>
#include <tiffio.h>

#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QImage>
#include <QSemaphore>
#include <algorithm>
#include <atomic>
#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <vector>

#include "ImageLoadErrors.h"
#include "JpegErrorManager.h"
#include "NonCopyable.h"
#include "ThreadBudget.h"
#include "TiffDevice.h"
#include "TiffReader.h"
#include "jbig2enc/jbig2arith.h"

extern "C" {
#include <jpeglib.h>
// After jpeglib.h: the error codes and ERREXIT.
#include <jerror.h>
}

namespace {
/*============================ libtiff I/O on a QIODevice ============================*/

TIFF* openTiff(QIODevice& device, const char* mode, const tiff_device::Access access) {
  TiffReader::installMessageHandlers();
  return tiff_device::open(device, "PdfImageEncoder", mode, access);
}

/*================================= libjpeg helpers =================================*/

class JpegDestination : public jpeg_destination_mgr {
  DECLARE_NON_COPYABLE(JpegDestination)

 public:
  explicit JpegDestination(QByteArray& out) : jpeg_destination_mgr(), m_out(out), m_buffer(64 * 1024) {
    init_destination = &JpegDestination::initDestination;
    empty_output_buffer = &JpegDestination::emptyOutputBuffer;
    term_destination = &JpegDestination::termDestination;
  }

 private:
  static JpegDestination* object(j_compress_ptr cinfo) { return static_cast<JpegDestination*>(cinfo->dest); }

  static void initDestination(j_compress_ptr cinfo) {
    JpegDestination* self = object(cinfo);
    self->next_output_byte = self->m_buffer.data();
    self->free_in_buffer = self->m_buffer.size();
  }

  static boolean emptyOutputBuffer(j_compress_ptr cinfo) {
    // libjpeg ignores free_in_buffer here: the whole buffer is full.
    JpegDestination* self = object(cinfo);
    self->appendToOutput(cinfo, self->m_buffer.size());
    self->next_output_byte = self->m_buffer.data();
    self->free_in_buffer = self->m_buffer.size();
    return TRUE;
  }

  static void termDestination(j_compress_ptr cinfo) {
    JpegDestination* self = object(cinfo);
    self->appendToOutput(cinfo, self->m_buffer.size() - self->free_in_buffer);
  }

  /**
   * An exception must not pass through the C code of libjpeg. Running out of memory goes the way
   * of libjpeg's own errors instead: its error exit jumps back to the encoder, which cleans up.
   */
  void appendToOutput(j_compress_ptr cinfo, const size_t bytes) {
    bool outOfMemory = false;
    try {
      m_out.append(reinterpret_cast<const char*>(m_buffer.data()), static_cast<qsizetype>(bytes));
    } catch (const std::bad_alloc&) {
      outOfMemory = true;
    }
    if (outOfMemory) {
      // Outside the catch block, as it doesn't return.
      ERREXIT(cinfo, JERR_OUT_OF_MEMORY);
    }
  }

  QByteArray& m_out;
  std::vector<JOCTET> m_buffer;
};

/**
 * Converts the image to 1 bit if necessary. \a oneIsBlack tells whether bit
 * value 1 is the darker of the two colours, which depends on the colour table.
 */
QImage toMono(const QImage& image, bool* oneIsBlack) {
  QImage mono = image;
  if (!mono.isNull() && (mono.format() != QImage::Format_Mono)) {
    mono = imageproc::badAllocIfNull(mono.convertToFormat(QImage::Format_Mono, Qt::ThresholdDither));
  }
  *oneIsBlack = true;
  if (mono.colorCount() >= 2) {
    *oneIsBlack = qGray(mono.color(1)) < qGray(mono.color(0));
  }
  return mono;
}

/*============================ JBIG2 segments ============================*/

void appendU32(QByteArray& out, const uint32_t value) {
  out.append(static_cast<char>((value >> 24) & 0xFF));
  out.append(static_cast<char>((value >> 16) & 0xFF));
  out.append(static_cast<char>((value >> 8) & 0xFF));
  out.append(static_cast<char>(value & 0xFF));
}

/** A segment header (T.88, 7.2) on page 1 without referred-to segments. */
void appendSegmentHeader(QByteArray& out, const uint32_t number, const int type, const uint32_t dataLength) {
  appendU32(out, number);
  out.append(static_cast<char>(type));  // Flags: segment type, 1 byte page association.
  out.append(static_cast<char>(0));     // No referred-to segments.
  out.append(static_cast<char>(1));     // Page association: page 1.
  appendU32(out, dataLength);
}

/*============================ rawSamples & deflate helpers ============================*/

QByteArray rawBitonalSamples(const QImage& image, int* bitsPerComponent) {
  bool oneIsBlack = true;
  const QImage mono = toMono(image, &oneIsBlack);
  const int width = image.width();
  const int height = image.height();
  const int bytesPerRow = (width + 7) / 8;
  QByteArray out(static_cast<qsizetype>(bytesPerRow) * height, Qt::Uninitialized);
  for (int y = 0; y < height; ++y) {
    const uchar* src = mono.constScanLine(y);
    auto* dst = reinterpret_cast<uchar*>(out.data()) + static_cast<qsizetype>(y) * bytesPerRow;
    for (int i = 0; i < bytesPerRow; ++i) {
      // PDF's gray has black as 0.
      dst[i] = oneIsBlack ? static_cast<uchar>(~src[i]) : src[i];
    }
  }
  *bitsPerComponent = 1;
  return out;
}

int usedPaletteColorCount(const QImage& image) {
  // TIFF files always have a palette of 256 colours, even if only a few are used.
  // Leaving out the unused ones at the end allows fewer bits per pixel.
  const int width = image.width();
  const int height = image.height();
  int maxIndex = 0;
  for (int y = 0; (y < height) && (maxIndex < 255); ++y) {
    const uchar* src = image.constScanLine(y);
    maxIndex = std::max<int>(maxIndex, *std::max_element(src, src + width));
  }
  return std::min({image.colorCount(), 256, maxIndex + 1});
}

QByteArray rawPaletteSamples(const QImage& image, int* bitsPerComponent, QByteArray* palette) {
  const int width = image.width();
  const int height = image.height();
  const int colorCount = usedPaletteColorCount(image);
  const int bits = (colorCount <= 2) ? 1 : (colorCount <= 4) ? 2 : (colorCount <= 16) ? 4 : 8;
  for (int i = 0; i < colorCount; ++i) {
    const QRgb rgb = image.color(i);
    palette->append(static_cast<char>(qRed(rgb)));
    palette->append(static_cast<char>(qGreen(rgb)));
    palette->append(static_cast<char>(qBlue(rgb)));
  }
  const int bytesPerRow = (width * bits + 7) / 8;
  QByteArray out(static_cast<qsizetype>(bytesPerRow) * height, 0);
  for (int y = 0; y < height; ++y) {
    const uchar* src = image.constScanLine(y);
    auto* dst = reinterpret_cast<uchar*>(out.data()) + static_cast<qsizetype>(y) * bytesPerRow;
    for (int x = 0; x < width; ++x) {
      const int index = std::min<int>(src[x], colorCount - 1);
      const int bitPos = x * bits;
      dst[bitPos / 8] |= static_cast<uchar>(index << (8 - bits - bitPos % 8));
    }
  }
  *bitsPerComponent = bits;
  return out;
}

QByteArray rawColorOrGraySamples(const QImage& image, int* components) {
  const int width = image.width();
  const int height = image.height();
  const bool gray = image.isGrayscale();
  const QImage::Format format = image.format();
  const int bytesPerRow = width * (gray ? 1 : 3);
  QByteArray out(static_cast<qsizetype>(bytesPerRow) * height, Qt::Uninitialized);
  const auto copyRows = [&](const QImage& src) {
    for (int y = 0; y < height; ++y) {
      std::memcpy(out.data() + static_cast<qsizetype>(y) * bytesPerRow, src.constScanLine(y), bytesPerRow);
    }
  };

  if (gray) {
    if (format == QImage::Format_Grayscale8) {
      copyRows(image);
    } else if ((format == QImage::Format_RGB32) || (format == QImage::Format_ARGB32)) {
      for (int y = 0; y < height; ++y) {
        const auto* srcRow = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        auto* dst = reinterpret_cast<uchar*>(out.data()) + static_cast<qsizetype>(y) * bytesPerRow;
        for (int x = 0; x < width; ++x) {
          dst[x] = static_cast<uchar>(qRed(srcRow[x]));
        }
      }
    } else {
      copyRows(imageproc::badAllocIfNull(image.convertToFormat(QImage::Format_Grayscale8)));
    }
    *components = 1;
    return out;
  }

  if ((format == QImage::Format_RGB32) || (format == QImage::Format_ARGB32)) {
    for (int y = 0; y < height; ++y) {
      const auto* srcRow = reinterpret_cast<const QRgb*>(image.constScanLine(y));
      auto* dst = reinterpret_cast<uchar*>(out.data()) + static_cast<qsizetype>(y) * bytesPerRow;
      for (int x = 0; x < width; ++x) {
        const QRgb px = srcRow[x];
        dst[x * 3] = static_cast<uchar>(qRed(px));
        dst[x * 3 + 1] = static_cast<uchar>(qGreen(px));
        dst[x * 3 + 2] = static_cast<uchar>(qBlue(px));
      }
    }
  } else if (format == QImage::Format_RGB888) {
    copyRows(image);
  } else {
    copyRows(imageproc::badAllocIfNull(image.convertToFormat(QImage::Format_RGB888)));
  }
  *components = 3;
  return out;
}

QByteArray compressZlib(const QByteArray& input, const int level) {
  // qCompress() prepends the uncompressed size as 4 bytes, the rest is a zlib stream.
  QByteArray out = qCompress(input, level);
  return (out.size() <= 4) ? QByteArray() : out.remove(0, 4);
}

bool computePredictedRowLayout(const qsizetype sampleSize,
                               const int width,
                               const int height,
                               const int components,
                               const int bitsPerComponent,
                               qsizetype* bytesPerRow,
                               int* bytesPerPixel) {
  if (components > (std::numeric_limits<int64_t>::max() / bitsPerComponent)) {
    return false;
  }
  const int64_t bitsPerPixel = static_cast<int64_t>(components) * bitsPerComponent;
  if (width > ((std::numeric_limits<int64_t>::max() - 7) / bitsPerPixel)) {
    return false;
  }
  const int64_t bytesPerRow64 = (static_cast<int64_t>(width) * bitsPerPixel + 7) / 8;
  if ((bytesPerRow64 <= 0) || (bytesPerRow64 > std::numeric_limits<int>::max() - 1)) {
    return false;
  }
  const qsizetype rowBytes = static_cast<qsizetype>(bytesPerRow64);
  if (static_cast<qsizetype>(height) > (std::numeric_limits<qsizetype>::max() / (rowBytes + 1))) {
    return false;
  }
  if (sampleSize < rowBytes * static_cast<qsizetype>(height)) {
    return false;
  }
  *bytesPerRow = rowBytes;
  *bytesPerPixel = static_cast<int>(std::max<int64_t>(1, bitsPerPixel / 8));
  return true;
}

int paethPredictor(const int a, const int b, const int c) {
  const int p = a + b - c;
  const int pa = std::abs(p - a);
  const int pb = std::abs(p - b);
  const int pc = std::abs(p - c);
  if ((pa <= pb) && (pa <= pc)) {
    return a;
  }
  return (pb <= pc) ? b : c;
}

int pngPrediction(const int type, const int a, const int b, const int c) {
  switch (type) {
    case 1:
      return a;
    case 2:
      return b;
    case 3:
      return (a + b) / 2;
    case 4:
      return paethPredictor(a, b, c);
    default:
      return 0;
  }
}

long long applyPngFilter(const int type,
                         const uchar* cur,
                         const uchar* up,
                         const qsizetype bytesPerRow,
                         const int bytesPerPixel,
                         std::vector<uchar>* candidate) {
  long long sum = 0;
  for (qsizetype i = 0; i < bytesPerRow; ++i) {
    const int a = (i >= bytesPerPixel) ? cur[i - bytesPerPixel] : 0;
    const int b = up[i];
    const int c = (i >= bytesPerPixel) ? up[i - bytesPerPixel] : 0;
    const int prediction = pngPrediction(type, a, b, c);
    const auto value = static_cast<uchar>(cur[i] - prediction);
    (*candidate)[static_cast<size_t>(i)] = value;
    sum += std::abs(static_cast<signed char>(value));
  }
  return sum;
}

int selectBestPngFilter(const uchar* cur,
                        const uchar* up,
                        const qsizetype bytesPerRow,
                        const int bytesPerPixel,
                        std::vector<uchar>* candidate,
                        std::vector<uchar>* best) {
  int bestType = 0;
  long long bestSum = -1;
  for (int type = 0; type < 5; ++type) {
    const long long sum = applyPngFilter(type, cur, up, bytesPerRow, bytesPerPixel, candidate);
    if ((bestSum < 0) || (sum < bestSum)) {
      bestSum = sum;
      bestType = type;
      best->swap(*candidate);
    }
  }
  return bestType;
}

QByteArray applyPngPredictors(const QByteArray& samples,
                              const int height,
                              const qsizetype bytesPerRow,
                              const int bytesPerPixel) {
  // Each row gets a leading byte with its predictor (PNG filter type), chosen by the
  // usual heuristic: the smallest sum of the absolute (signed) differences.
  QByteArray filtered((bytesPerRow + 1) * static_cast<qsizetype>(height), Qt::Uninitialized);
  const std::vector<uchar> zeroRow(bytesPerRow, 0);
  std::vector<uchar> candidate(bytesPerRow);
  std::vector<uchar> best(bytesPerRow);
  for (int y = 0; y < height; ++y) {
    const auto* cur = reinterpret_cast<const uchar*>(samples.constData()) + static_cast<qsizetype>(y) * bytesPerRow;
    const uchar* up = (y > 0) ? cur - bytesPerRow : zeroRow.data();
    const int bestType = selectBestPngFilter(cur, up, bytesPerRow, bytesPerPixel, &candidate, &best);
    char* dst = filtered.data() + static_cast<qsizetype>(y) * (bytesPerRow + 1);
    dst[0] = static_cast<char>(bestType);
    std::memcpy(dst + 1, best.data(), bytesPerRow);
  }
  return filtered;
}

}  // namespace

bool PdfImageEncoder::isBitonal(const QImage& image) {
  return (image.depth() == 1) && image.allGray();
}

bool PdfImageEncoder::isPalette(const QImage& image) {
  return (image.format() == QImage::Format_Indexed8) && (image.colorCount() > 0) && !image.isGrayscale();
}

QByteArray PdfImageEncoder::rawSamples(const QImage& image,
                                       int* components,
                                       int* bitsPerComponent,
                                       QByteArray* palette) {
  palette->clear();
  *components = 1;
  *bitsPerComponent = 8;
  if (image.isNull()) {
    return QByteArray();
  }
  if (isBitonal(image)) {
    return rawBitonalSamples(image, bitsPerComponent);
  }
  if (isPalette(image)) {
    return rawPaletteSamples(image, bitsPerComponent, palette);
  }
  return rawColorOrGraySamples(image, components);
}  // PdfImageEncoder::rawSamples

QByteArray PdfImageEncoder::deflate(const QByteArray& samples,
                                    const int width,
                                    const int height,
                                    const int components,
                                    const int bitsPerComponent,
                                    const bool pngPredictors) {
  if (samples.isEmpty() || (width <= 0) || (height <= 0) || (components <= 0) || (bitsPerComponent <= 0)) {
    return QByteArray();
  }

  // Level 6 is zlib's usual compromise; 9 is much slower for little gain on images.
  const int level = 6;
  if (!pngPredictors) {
    return compressZlib(samples, level);
  }

  qsizetype bytesPerRow = 0;
  int bytesPerPixel = 1;
  if (!computePredictedRowLayout(samples.size(), width, height, components, bitsPerComponent, &bytesPerRow,
                                 &bytesPerPixel)) {
    return QByteArray();
  }

  const QByteArray filtered = applyPngPredictors(samples, height, bytesPerRow, bytesPerPixel);
  return compressZlib(filtered, level);
}  // PdfImageEncoder::deflate

QByteArray PdfImageEncoder::encodeG4(const QImage& image) {
  if (image.isNull()) {
    return QByteArray();
  }

  // In the encoded data, 1 means black.
  bool oneIsBlack = true;
  const QImage mono = toMono(image, &oneIsBlack);

  const int width = mono.width();
  const int height = mono.height();
  const int bytesPerRow = (width + 7) / 8;

  QBuffer buffer;
  buffer.open(QIODevice::ReadWrite);
  {
    TIFF* tif = openTiff(buffer, "wm", tiff_device::Access::WRITE);
    if (!tif) {
      return QByteArray();
    }
    tiff_device::TiffHandle closer(tif);

    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, static_cast<uint32_t>(width));
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(height));
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, static_cast<uint16_t>(1));
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(1));
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE);
    TIFFSetField(tif, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4);
    // A single strip, so that its raw data is exactly the G4 stream PDF expects.
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, static_cast<uint32_t>(height));

    std::vector<uint8_t> row(static_cast<size_t>(bytesPerRow));
    for (int y = 0; y < height; ++y) {
      const uchar* line = mono.constScanLine(y);
      for (int i = 0; i < bytesPerRow; ++i) {
        row[i] = oneIsBlack ? line[i] : static_cast<uint8_t>(~line[i]);
      }
      if (TIFFWriteScanline(tif, row.data(), static_cast<uint32_t>(y), 0) < 0) {
        return QByteArray();
      }
    }
    if (!TIFFFlush(tif)) {
      return QByteArray();
    }
  }

  buffer.seek(0);
  TIFF* tif = openTiff(buffer, "rm", tiff_device::Access::READ);
  if (!tif) {
    return QByteArray();
  }
  tiff_device::TiffHandle closer(tif);
  if (TIFFNumberOfStrips(tif) != 1) {
    ImageLoadErrorCapture::addError(QCoreApplication::translate("PdfImageEncoder", "Unexpected G4 strip layout."));
    return QByteArray();
  }
  const uint64_t size = TIFFRawStripSize64(tif, 0);
  if ((size == 0) || (size == static_cast<uint64_t>(-1)) || (size > static_cast<uint64_t>(INT32_MAX))) {
    return QByteArray();
  }
  QByteArray data(static_cast<qsizetype>(size), Qt::Uninitialized);
  if (TIFFReadRawStrip(tif, 0, data.data(), static_cast<tmsize_t>(size)) != static_cast<tmsize_t>(size)) {
    return QByteArray();
  }
  return data;
}  // PdfImageEncoder::encodeG4

QByteArray PdfImageEncoder::encodeJbig2(const QImage& image) {
  if (image.isNull()) {
    return QByteArray();
  }

  // In JBIG2, 1 means black.
  bool oneIsBlack = true;
  const QImage mono = toMono(image, &oneIsBlack);

  const int width = mono.width();
  const int height = mono.height();
  const int bytesPerRow = (width + 7) / 8;

  // jbig2enc expects rows of 32 bit words in native byte order, the leftmost
  // pixel in the most significant bit, and the padding bits set to zero.
  // REVIEW-NOTE (2026-10): every page is copied into this word array before coding
  // -> extra memory of one page (about 4 MB at 600 dpi A4) and one pass over it.
  // Not fixed because the pass takes about 1.3 % of the coding time (1.8 of 144 ms
  // at 600 dpi A4), and reading QImage rows inside the coder would change
  // jbig2enc's innermost loop.
  const int wordsPerRow = (width + 31) / 32;
  const uint32_t lastWordMask = (width % 32 == 0) ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> (width % 32));
  std::vector<uint32_t> words(static_cast<size_t>(wordsPerRow) * static_cast<size_t>(height));
  for (int y = 0; y < height; ++y) {
    const uchar* line = mono.constScanLine(y);
    uint32_t* row = &words[static_cast<size_t>(y) * static_cast<size_t>(wordsPerRow)];
    for (int w = 0; w < wordsPerRow; ++w) {
      uint32_t word = 0;
      for (int b = 0; b < 4; ++b) {
        const int i = w * 4 + b;
        uint8_t byte = 0;
        if (i < bytesPerRow) {
          byte = oneIsBlack ? line[i] : static_cast<uint8_t>(~line[i]);
        }
        word = (word << 8) | byte;
      }
      row[w] = word;
    }
    row[wordsPerRow - 1] &= lastWordMask;
  }

  QByteArray coded;
  {
    // The context holds about 64 KiB, too much for the stack.
    const auto ctx = std::make_unique<jbig2enc_ctx>();
    jbig2enc_init(ctx.get());
    // Typical prediction (TPGDON) skips rows that repeat the previous one, like blank lines.
    jbig2enc_bitimage(ctx.get(), reinterpret_cast<const uint8_t*>(words.data()), width, height, true);
    jbig2enc_final(ctx.get());
    coded.resize(static_cast<qsizetype>(jbig2enc_datasize(ctx.get())));
    jbig2enc_tobuffer(ctx.get(), reinterpret_cast<uint8_t*>(coded.data()));
  }

  QByteArray out;
  // Page information segment (T.88, 7.4.8).
  const int pageInfoLength = 19;
  appendSegmentHeader(out, 0, 48, pageInfoLength);
  appendU32(out, static_cast<uint32_t>(width));
  appendU32(out, static_cast<uint32_t>(height));
  appendU32(out, 0);                    // Horizontal resolution: unknown.
  appendU32(out, 0);                    // Vertical resolution: unknown.
  out.append(static_cast<char>(0x01));  // Flags: lossless, default pixel 0, combination OR.
  out.append(static_cast<char>(0));     // Striping: none.
  out.append(static_cast<char>(0));

  // Immediate generic region segment (T.88, 7.4.6), as written by jbig2enc.
  const int regionHeaderLength = 17 + 1 + 8;
  appendSegmentHeader(out, 1, 38, static_cast<uint32_t>(regionHeaderLength + coded.size()));
  appendU32(out, static_cast<uint32_t>(width));
  appendU32(out, static_cast<uint32_t>(height));
  appendU32(out, 0);                    // x
  appendU32(out, 0);                    // y
  out.append(static_cast<char>(0));     // External combination operator: OR.
  out.append(static_cast<char>(0x08));  // MMR off, template 0, TPGDON on.
  // The adaptive template pixels in their nominal positions.
  const signed char at[] = {3, -1, -3, -1, 2, -2, -2, -2};
  out.append(reinterpret_cast<const char*>(at), sizeof(at));
  out.append(coded);
  return out;
}  // PdfImageEncoder::encodeJbig2

namespace {
#ifdef _MSC_VER
// Keeps setjmp() in a frame without C++ objects that have destructors; MSVC still emits C4611
// for any setjmp() under /EHsc even when the frame holds only POD types.
#pragma warning(push)
#pragma warning(disable : 4611)
#endif
bool encodeJpegImpl(jpeg_compress_struct* cinfo,
                    JpegErrorManager* errorManager,
                    JpegDestination* destination,
                    const uchar* bits,
                    const qsizetype bytesPerLine,
                    const int width,
                    const int height,
                    const int numComponents,
                    const bool gray,
                    const int quality) {
  if (setjmp(errorManager->jmpBuf())) {
    jpeg_destroy_compress(cinfo);
    return false;
  }

  jpeg_create_compress(cinfo);
  cinfo->dest = destination;
  cinfo->image_width = static_cast<JDIMENSION>(width);
  cinfo->image_height = static_cast<JDIMENSION>(height);
  cinfo->input_components = numComponents;
  cinfo->in_color_space = gray ? JCS_GRAYSCALE : JCS_RGB;
  jpeg_set_defaults(cinfo);
  jpeg_set_quality(cinfo, qBound(1, quality, 100), TRUE);
  cinfo->optimize_coding = TRUE;

  jpeg_start_compress(cinfo, TRUE);
  while (cinfo->next_scanline < cinfo->image_height) {
    auto* row = const_cast<JSAMPROW>(bits + static_cast<qsizetype>(cinfo->next_scanline) * bytesPerLine);
    jpeg_write_scanlines(cinfo, &row, 1);
  }
  jpeg_finish_compress(cinfo);
  jpeg_destroy_compress(cinfo);
  return true;
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif
}  // namespace

QByteArray PdfImageEncoder::encodeJpeg(const QImage& image, const int quality, int* components) {
  if (image.isNull()) {
    return QByteArray();
  }

  const bool gray = image.isGrayscale();
  const QImage src
      = imageproc::badAllocIfNull(image.convertToFormat(gray ? QImage::Format_Grayscale8 : QImage::Format_RGB888));
  const int numComponents = gray ? 1 : 3;

  // Everything with a destructor lives in this outer frame, not in encodeJpegImpl() with setjmp().
  QByteArray out;
  JpegErrorManager errorManager(false);
  JpegDestination destination(out);
  jpeg_compress_struct cinfo{};
  cinfo.err = &errorManager;

  if (!encodeJpegImpl(&cinfo, &errorManager, &destination, src.constBits(), src.bytesPerLine(), src.width(),
                      src.height(), numComponents, gray, quality)) {
    return QByteArray();
  }

  if (components) {
    *components = numComponents;
  }
  return out;
}  // PdfImageEncoder::encodeJpeg

namespace {
/*============================ JPEG 2000 ============================*/

struct Jp2StreamDeleter {
  void operator()(opj_stream_t* stream) const { opj_stream_destroy(stream); }
};

struct Jp2CodecDeleter {
  void operator()(opj_codec_t* codec) const { opj_destroy_codec(codec); }
};

struct Jp2ImageDeleter {
  void operator()(opj_image_t* image) const { opj_image_destroy(image); }
};

/** Where OpenJPEG writes the file. Writing a JP2 file seeks back to fill in box lengths. */
struct Jp2Output {
  QByteArray data;
  qint64 pos = 0;
};

/**
 * Makes the output at least \p size bytes long; new bytes are zero. Returns false if memory runs
 * out: an exception must not pass through the C code of OpenJPEG, which gets an error instead.
 */
bool jp2Grow(Jp2Output* out, const qint64 size) {
  const qint64 oldSize = out->data.size();
  if (size > oldSize) {
    try {
      out->data.resize(static_cast<qsizetype>(size));
    } catch (const std::bad_alloc&) {
      return false;
    }
    std::memset(out->data.data() + oldSize, 0, static_cast<size_t>(size - oldSize));
  }
  return true;
}

OPJ_SIZE_T jp2Write(void* buffer, const OPJ_SIZE_T size, void* userData) {
  auto* out = static_cast<Jp2Output*>(userData);
  const qint64 end = out->pos + static_cast<qint64>(size);
  if (!jp2Grow(out, end)) {
    return static_cast<OPJ_SIZE_T>(-1);
  }
  std::memcpy(out->data.data() + out->pos, buffer, size);
  out->pos = end;
  return size;
}

OPJ_OFF_T jp2Skip(const OPJ_OFF_T bytes, void* userData) {
  auto* out = static_cast<Jp2Output*>(userData);
  const qint64 end = out->pos + bytes;
  if ((end < 0) || !jp2Grow(out, end)) {
    return -1;
  }
  out->pos = end;
  return bytes;
}

OPJ_BOOL jp2Seek(const OPJ_OFF_T pos, void* userData) {
  auto* out = static_cast<Jp2Output*>(userData);
  if ((pos < 0) || !jp2Grow(out, pos)) {
    return OPJ_FALSE;
  }
  out->pos = pos;
  return OPJ_TRUE;
}

void jp2ErrorHandler(const char* msg, void* /*client_data*/) {
  ImageLoadErrorCapture::addError(QLatin1String("OpenJPEG: ") + QString::fromUtf8(msg).trimmed());
}

void jp2SilentHandler(const char* /*msg*/, void* /*client_data*/) {}

/**
 * The image quality (PSNR in dB) for a quality value like JPEG's. The values are chosen
 * so that JPEG 2000 looks about as good as JPEG with the same value: 85 gives about 42 dB.
 */
float jp2Psnr(const int quality) {
  return 25.0f + static_cast<float>(std::clamp(quality, 10, 99) - 10) * 20.0f / 89.0f;
}

/**
 * An encoder holds the whole image several times over, a large colour page takes some
 * hundred MB. So only a few encode at the same time. They share the thread limit (see
 * ThreadBudget): each gets the limit divided by the encodes running when it starts, so a
 * single encode uses all threads and four use a quarter each.
 */
const int kMaxParallelJp2Encodes = 4;

std::atomic<int> g_runningJp2Encodes{0};

QSemaphore& jp2EncodeSlots() {
  static QSemaphore semaphore(kMaxParallelJp2Encodes);
  return semaphore;
}
}  // namespace

QByteArray PdfImageEncoder::encodeJpeg2000(const QImage& image, const int quality, int* components) {
  if (image.isNull()) {
    return QByteArray();
  }

  const bool gray = image.isGrayscale();
  const int numComponents = gray ? 1 : 3;
  const int width = image.width();
  const int height = image.height();

  // REVIEW-NOTE (2026-10): waiting for a JPEG 2000 slot and the encoding itself ignore
  // cancellation -> "Cancel" can take a while with large color pages. Not fixed because the
  // export still stops and discards the file.
  jp2EncodeSlots().acquire();
  const std::unique_ptr<QSemaphore, void (*)(QSemaphore*)> slot(&jp2EncodeSlots(), [](QSemaphore* s) {
    --g_runningJp2Encodes;
    s->release();
  });
  const int runningEncodes = ++g_runningJp2Encodes;

  const auto parameters = std::make_unique<opj_cparameters_t>();
  opj_set_default_encoder_parameters(parameters.get());
  parameters->tcp_numlayers = 1;
  if (quality >= 100) {
    // The reversible wavelet transform without quantization: lossless.
    parameters->irreversible = 0;
    parameters->tcp_rates[0] = 0;
    parameters->cp_disto_alloc = 1;
  } else {
    parameters->irreversible = 1;
    parameters->tcp_distoratio[0] = jp2Psnr(quality);
    parameters->cp_fixed_quality = 1;
  }
  parameters->tcp_mct = (numComponents == 3) ? 1 : 0;
  // Each resolution level halves the image; very small images allow fewer levels.
  while ((parameters->numresolution > 1) && ((1 << (parameters->numresolution - 1)) > std::min(width, height))) {
    --parameters->numresolution;
  }

  std::unique_ptr<opj_image_t, Jp2ImageDeleter> jp2Image;
  {
    std::vector<opj_image_cmptparm_t> componentParameters(numComponents);
    for (opj_image_cmptparm_t& p : componentParameters) {
      std::memset(&p, 0, sizeof(p));
      p.dx = 1;
      p.dy = 1;
      p.w = static_cast<OPJ_UINT32>(width);
      p.h = static_cast<OPJ_UINT32>(height);
      p.prec = 8;
      p.sgnd = 0;
    }
    jp2Image.reset(opj_image_create(static_cast<OPJ_UINT32>(numComponents), componentParameters.data(),
                                    gray ? OPJ_CLRSPC_GRAY : OPJ_CLRSPC_SRGB));
    if (!jp2Image) {
      return QByteArray();
    }
    jp2Image->x0 = 0;
    jp2Image->y0 = 0;
    jp2Image->x1 = static_cast<OPJ_UINT32>(width);
    jp2Image->y1 = static_cast<OPJ_UINT32>(height);

    const QImage::Format format = image.format();
    const auto unpackRgb888 = [&](const QImage& src) {
      for (int y = 0; y < height; ++y) {
        const uchar* line = src.constScanLine(y);
        const qsizetype rowStart = static_cast<qsizetype>(y) * width;
        OPJ_INT32* dstR = jp2Image->comps[0].data + rowStart;
        OPJ_INT32* dstG = jp2Image->comps[1].data + rowStart;
        OPJ_INT32* dstB = jp2Image->comps[2].data + rowStart;
        for (int x = 0; x < width; ++x) {
          dstR[x] = line[x * 3];
          dstG[x] = line[x * 3 + 1];
          dstB[x] = line[x * 3 + 2];
        }
      }
    };
    const auto unpackGray8 = [&](const QImage& src) {
      for (int y = 0; y < height; ++y) {
        const uchar* line = src.constScanLine(y);
        OPJ_INT32* dst = jp2Image->comps[0].data + static_cast<qsizetype>(y) * width;
        for (int x = 0; x < width; ++x) {
          dst[x] = line[x];
        }
      }
    };

    if (gray) {
      if (format == QImage::Format_Grayscale8) {
        unpackGray8(image);
      } else if ((format == QImage::Format_RGB32) || (format == QImage::Format_ARGB32)) {
        for (int y = 0; y < height; ++y) {
          const auto* srcRow = reinterpret_cast<const QRgb*>(image.constScanLine(y));
          OPJ_INT32* dst = jp2Image->comps[0].data + static_cast<qsizetype>(y) * width;
          for (int x = 0; x < width; ++x) {
            dst[x] = qRed(srcRow[x]);
          }
        }
      } else {
        unpackGray8(imageproc::badAllocIfNull(image.convertToFormat(QImage::Format_Grayscale8)));
      }
    } else if ((format == QImage::Format_RGB32) || (format == QImage::Format_ARGB32)) {
      for (int y = 0; y < height; ++y) {
        const auto* srcRow = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        const qsizetype rowStart = static_cast<qsizetype>(y) * width;
        OPJ_INT32* dstR = jp2Image->comps[0].data + rowStart;
        OPJ_INT32* dstG = jp2Image->comps[1].data + rowStart;
        OPJ_INT32* dstB = jp2Image->comps[2].data + rowStart;
        for (int x = 0; x < width; ++x) {
          const QRgb px = srcRow[x];
          dstR[x] = qRed(px);
          dstG[x] = qGreen(px);
          dstB[x] = qBlue(px);
        }
      }
    } else if (format == QImage::Format_RGB888) {
      unpackRgb888(image);
    } else {
      unpackRgb888(imageproc::badAllocIfNull(image.convertToFormat(QImage::Format_RGB888)));
    }
  }

  const std::unique_ptr<opj_codec_t, Jp2CodecDeleter> codec(opj_create_compress(OPJ_CODEC_JP2));
  if (!codec) {
    return QByteArray();
  }
  opj_set_error_handler(codec.get(), &jp2ErrorHandler, nullptr);
  opj_set_warning_handler(codec.get(), &jp2SilentHandler, nullptr);
  opj_set_info_handler(codec.get(), &jp2SilentHandler, nullptr);
  // Without thread support in OpenJPEG, this fails and it encodes with one thread.
  // Its share of the thread limit, see kMaxParallelJp2Encodes.
  opj_codec_set_threads(codec.get(), std::max(1, ThreadBudget::maxThreads() / runningEncodes));
  if (!opj_setup_encoder(codec.get(), parameters.get(), jp2Image.get())) {
    return QByteArray();
  }

  Jp2Output output;
  const std::unique_ptr<opj_stream_t, Jp2StreamDeleter> stream(opj_stream_create(OPJ_J2K_STREAM_CHUNK_SIZE, OPJ_FALSE));
  if (!stream) {
    return QByteArray();
  }
  opj_stream_set_user_data(stream.get(), &output, nullptr);
  opj_stream_set_write_function(stream.get(), &jp2Write);
  opj_stream_set_skip_function(stream.get(), &jp2Skip);
  opj_stream_set_seek_function(stream.get(), &jp2Seek);

  const bool ok = opj_start_compress(codec.get(), jp2Image.get(), stream.get()) && opj_encode(codec.get(), stream.get())
                  && opj_end_compress(codec.get(), stream.get());
  if (!ok) {
    return QByteArray();
  }
  *components = numComponents;
  return output.data;
}  // PdfImageEncoder::encodeJpeg2000

QRect PdfImageEncoder::contentRect(const QImage& image) {
  if (image.isNull()) {
    return QRect();
  }
  // Pixels at least this bright in every channel count as paper.
  const int threshold = 250;

  const bool gray = image.isGrayscale();
  const QImage img
      = imageproc::badAllocIfNull(image.convertToFormat(gray ? QImage::Format_Grayscale8 : QImage::Format_RGB32));
  const int width = img.width();
  const int height = img.height();

  auto isContent = [&](const uchar* line, const int x) -> bool {
    if (gray) {
      return line[x] < threshold;
    }
    const QRgb rgb = reinterpret_cast<const QRgb*>(line)[x];
    return (qRed(rgb) < threshold) || (qGreen(rgb) < threshold) || (qBlue(rgb) < threshold);
  };

  int left = width;
  int right = -1;
  int top = height;
  int bottom = -1;
  for (int y = 0; y < height; ++y) {
    const uchar* line = img.constScanLine(y);
    int x = 0;
    while ((x < width) && !isContent(line, x)) {
      ++x;
    }
    if (x == width) {
      continue;
    }
    left = std::min(left, x);
    int xr = width - 1;
    while (!isContent(line, xr)) {
      --xr;
    }
    right = std::max(right, xr);
    top = std::min(top, y);
    bottom = y;
  }

  if (right < 0) {
    return QRect();
  }
  return QRect(QPoint(left, top), QPoint(right, bottom));
}  // PdfImageEncoder::contentRect

bool PdfImageEncoder::readTiffInfo(const QString& filePath,
                                   QSize* size,
                                   int* bitsPerPixel,
                                   bool* palette,
                                   int* compression) {
  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly)) {
    return false;
  }
  TIFF* tif = openTiff(file, "rm", tiff_device::Access::READ);
  if (!tif) {
    return false;
  }
  tiff_device::TiffHandle closer(tif);

  uint32_t width = 0;
  uint32_t height = 0;
  uint16_t bitsPerSample = 1;
  uint16_t samplesPerPixel = 1;
  if (!TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width) || !TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &height)) {
    return false;
  }
  // Only a replaced output file can be that large; as an int its size would be negative.
  constexpr auto maxInt = static_cast<uint32_t>(std::numeric_limits<int>::max());
  if ((width > maxInt) || (height > maxInt)) {
    return false;
  }
  TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bitsPerSample);
  TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &samplesPerPixel);

  if (size) {
    *size = QSize(static_cast<int>(width), static_cast<int>(height));
  }
  if (bitsPerPixel) {
    *bitsPerPixel = bitsPerSample * samplesPerPixel;
  }
  if (palette) {
    uint16_t photometric = PHOTOMETRIC_MINISBLACK;
    TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photometric);
    *palette = (photometric == PHOTOMETRIC_PALETTE);
  }
  if (compression) {
    uint16_t value = COMPRESSION_NONE;
    TIFFGetFieldDefaulted(tif, TIFFTAG_COMPRESSION, &value);
    *compression = value;
  }
  return true;
}
