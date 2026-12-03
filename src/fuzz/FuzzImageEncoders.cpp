// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// Fuzzes PdfImageEncoder (rawSamples, deflate, CCITT G4, JBIG2, JPEG, JPEG 2000), TiffWriter +
// TiffReader roundtrip, and GrayscaleHistogram invariants across arbitrary QImage formats,
// palettes, and odd dimensions.

#include <BinaryImage.h>
#include <Grayscale.h>
#include <PdfImageEncoder.h>
#include <TiffReader.h>
#include <TiffWriter.h>
#include <tiff.h>

#include <QBuffer>
#include <QImage>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "FuzzSetup.h"

using namespace imageproc;

namespace {

QImage buildImage(const uint8_t fmtSel, const int w, const int h, const uint8_t* px, const size_t pxSize) {
  size_t pos = 0;
  auto next = [&]() -> uint8_t {
    if (pxSize == 0) {
      return 0;
    }
    const uint8_t v = px[pos % pxSize];
    ++pos;
    return v;
  };

  switch (fmtSel % 8) {
    case 0: {
      QImage img(w, h, QImage::Format_Mono);
      std::memset(img.bits(), 0, static_cast<size_t>(img.sizeInBytes()));
      img.setColorTable({qRgb(255, 255, 255), qRgb(0, 0, 0)});
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.setPixel(x, y, next() & 1u);
        }
      }
      return img;
    }
    case 1: {
      QImage img(w, h, QImage::Format_Mono);
      std::memset(img.bits(), 0, static_cast<size_t>(img.sizeInBytes()));
      img.setColorTable({qRgb(0, 0, 0), qRgb(255, 255, 255)});
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.setPixel(x, y, next() & 1u);
        }
      }
      return img;
    }
    case 2: {
      QImage img(w, h, QImage::Format_MonoLSB);
      std::memset(img.bits(), 0, static_cast<size_t>(img.sizeInBytes()));
      img.setColorTable({qRgb(255, 255, 255), qRgb(0, 0, 0)});
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.setPixel(x, y, next() & 1u);
        }
      }
      return img;
    }
    case 3: {
      QImage img(w, h, QImage::Format_Indexed8);
      img.setColorTable(createGrayscalePalette());
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.scanLine(y)[x] = next();
        }
      }
      return img;
    }
    case 4: {
      QImage img(w, h, QImage::Format_Indexed8);
      const int colors = 2 + (next() % 15);
      QList<QRgb> pal;
      pal.reserve(colors);
      for (int i = 0; i < colors; ++i) {
        pal.append(qRgb(next(), next(), next()));
      }
      img.setColorTable(pal);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.scanLine(y)[x] = static_cast<uint8_t>(next() % colors);
        }
      }
      return img;
    }
    case 5: {
      QImage img(w, h, QImage::Format_Grayscale8);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.scanLine(y)[x] = next();
        }
      }
      return img;
    }
    case 6: {
      QImage img(w, h, QImage::Format_RGB32);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.setPixel(x, y, qRgb(next(), next(), next()));
        }
      }
      return img;
    }
    default: {
      QImage img(w, h, QImage::Format_ARGB32);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.setPixel(x, y, qRgba(next(), next(), next(), next()));
        }
      }
      return img;
    }
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, const size_t size) {
  if (size < 6) {
    return 0;
  }
  const uint8_t op = data[0];
  const uint8_t fmtSel = data[1];
  const int w = 1 + (data[2] % 65);
  const int h = 1 + (data[3] % 49);
  const int quality = 1 + (data[4] % 100);
  const uint8_t* px = data + 5;
  const size_t pxSize = size - 5;

  const QImage img = buildImage(fmtSel, w, h, px, pxSize);

  switch (op % 6) {
    case 0: {
      int components = 0;
      int bpc = 0;
      QByteArray palette;
      const QByteArray raw = PdfImageEncoder::rawSamples(img, &components, &bpc, &palette);
      if (!raw.isEmpty()) {
        (void) PdfImageEncoder::deflate(raw, w, h, components, bpc, false);
        if (bpc == 8) {
          (void) PdfImageEncoder::deflate(raw, w, h, components, bpc, true);
        }
      }
      break;
    }
    case 1:
      (void) PdfImageEncoder::encodeG4(img);
      break;
    case 2:
      (void) PdfImageEncoder::encodeJbig2(img);
      break;
    case 3: {
      int components = 0;
      (void) PdfImageEncoder::encodeJpeg(img, quality, &components);
      break;
    }
    case 4: {
      int components = 0;
      (void) PdfImageEncoder::encodeJpeg2000(img, quality, &components);
      break;
    }
    default: {
      // TIFF write -> read roundtrip in memory + GrayscaleHistogram full-mask invariant.
      static const uint16_t kMonoComps[] = {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_CCITTFAX4};
      static const uint16_t kColorComps[] = {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_ADOBE_DEFLATE};
      const TiffWriter::Compression comp{kMonoComps[quality % 3], kColorComps[(quality / 3) % 3], quality};
      QBuffer buf;
      if (buf.open(QIODevice::ReadWrite) && TiffWriter::writeImage(buf, img, comp)) {
        buf.seek(0);
        const QImage decoded = TiffReader::readImage(buf);
        if (decoded.isNull() || decoded.size() != img.size()) {
          std::abort();
        }
      }

      const GrayscaleHistogram unmasked(img);
      const GrayscaleHistogram fullMasked(img, BinaryImage(w, h, BLACK));
      for (int i = 0; i < 256; ++i) {
        if (unmasked[i] != fullMasked[i]) {
          std::abort();
        }
      }
      break;
    }
  }
  return 0;
}
