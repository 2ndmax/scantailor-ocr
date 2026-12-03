// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// Fuzzes the lower-coverage imageproc modules:
//   group 0: RastLineFinder (arbitrary point clouds & polar search params)
//   group 1: SubtractBackground (gray & color in-place background subtraction)
//   group 2: Posterizer (palette building, indexed conversion, posterization)
//   group 3: ImageCombination (combineImages overloads & applyMask across QImage formats)

#include <BinaryImage.h>
#include <GrayImage.h>
#include <Grayscale.h>
#include <ImageCombination.h>
#include <Posterizer.h>
#include <RastLineFinder.h>
#include <SubtractBackground.h>

#include <QImage>
#include <QLineF>
#include <QPointF>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "FuzzSetup.h"

using namespace imageproc;

namespace {

uint8_t byteAt(const uint8_t* data, const size_t size, const size_t idx, const uint8_t fallback = 0) {
  return (idx < size) ? data[idx] : fallback;
}

QImage buildQImage(const uint8_t fmtSel, const int w, const int h, const uint8_t* px, const size_t pxSize) {
  size_t pos = 0;
  auto next = [&]() -> uint8_t {
    if (pxSize == 0) {
      return 0;
    }
    const uint8_t v = px[pos % pxSize];
    ++pos;
    return v;
  };

  switch (fmtSel % 6) {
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
      QImage img(w, h, QImage::Format_MonoLSB);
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
      QImage img(w, h, QImage::Format_Indexed8);
      img.setColorTable(createGrayscalePalette());
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.scanLine(y)[x] = next();
        }
      }
      return img;
    }
    case 3: {
      QImage img(w, h, QImage::Format_Grayscale8);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          img.scanLine(y)[x] = next();
        }
      }
      return img;
    }
    case 4: {
      QImage img(w, h, QImage::Format_RGB32);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          const uint8_t r = next();
          const uint8_t g = next();
          const uint8_t b = next();
          img.setPixel(x, y, qRgb(r, g, b));
        }
      }
      return img;
    }
    default: {
      QImage img(w, h, QImage::Format_ARGB32);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          const uint8_t r = next();
          const uint8_t g = next();
          const uint8_t b = next();
          const uint8_t a = next();
          img.setPixel(x, y, qRgba(r, g, b, a));
        }
      }
      return img;
    }
  }
}

BinaryImage buildBinary(const int w, const int h, const uint8_t* px, const size_t pxSize) {
  BinaryImage bin(w, h, WHITE);
  if (pxSize == 0) {
    return bin;
  }
  size_t pos = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if ((px[pos % pxSize] & 1u) != 0) {
        bin.setPixel(x, y, BLACK);
      }
      ++pos;
    }
  }
  return bin;
}

void fuzzRastLineFinder(const uint8_t* data, const size_t size) {
  if (size < 10) {
    return;
  }
  RastLineFinderParams params;
  params.setOrigin(QPointF(static_cast<int8_t>(data[1]) * 2.0, static_cast<int8_t>(data[2]) * 2.0));
  const double minDeg = static_cast<double>(data[3]) * (360.0 / 255.0);
  const double maxDeg = static_cast<double>(data[4]) * (360.0 / 255.0);
  params.setAngleRangeDeg(minDeg, maxDeg);
  // Keep tolerances bounded so branch-and-bound terminates quickly.
  params.setAngleToleranceDeg(0.5 + (static_cast<double>(data[5]) / 255.0) * 9.5);
  params.setMaxDistFromLine(0.5 + (static_cast<double>(data[6]) / 255.0) * 15.0);
  params.setMinSupportPoints(2u + (data[7] % 5u));

  const size_t maxPoints = 48;
  std::vector<QPointF> points;
  for (size_t i = 8; (i + 1) < size && points.size() < maxPoints; i += 2) {
    points.emplace_back(static_cast<int8_t>(data[i]) * 2.0, static_cast<int8_t>(data[i + 1]) * 2.0);
  }
  if (points.size() < 2) {
    return;
  }

  try {
    RastLineFinder finder(points, params);
    for (int iter = 0; iter < 6; ++iter) {
      std::vector<unsigned> support;
      const QLineF line = finder.findNext(&support);
      if (line.isNull()) {
        break;
      }
      if (!std::isfinite(line.x1()) || !std::isfinite(line.y1()) || !std::isfinite(line.x2())
          || !std::isfinite(line.y2())) {
        std::abort();
      }
    }
  } catch (const std::invalid_argument&) {
  }
}

void fuzzSubtractBackground(const uint8_t* data, const size_t size) {
  if (size < 8) {
    return;
  }
  const int w = 1 + (data[1] % 64);
  const int h = 1 + (data[2] % 64);
  const int radius = data[3] % 20;
  const double coef = (static_cast<double>(data[4]) / 200.0) - 0.1;  // [-0.1, 1.175]
  const bool whitePaper = (data[5] & 1u) != 0;
  const uint8_t fmtSel = data[6];

  const uint8_t* px = data + 7;
  const size_t pxSize = size - 7;

  QImage img = buildQImage(fmtSel, w, h, px, pxSize);
  GrayImage gray(img);
  subtractBackgroundInPlace(gray, radius, coef);
  subtractBackgroundColorInPlace(img, radius, coef, whitePaper);
}

void fuzzPosterizer(const uint8_t* data, const size_t size) {
  if (size < 9) {
    return;
  }
  const int w = 1 + (data[1] % 64);
  const int h = 1 + (data[2] % 64);
  const int level = 2 + (data[3] % 24);
  const bool normalize = (data[4] & 1u) != 0;
  const bool forceBw = (data[4] & 2u) != 0;
  const int blackLevel = data[5];
  const int whiteLevel = data[6];
  // Posterizer accepts Format_Indexed8 (2), Format_RGB32 (4), and Format_ARGB32 (5).
  static const uint8_t kPosterizerFmts[] = {2, 4, 5};
  const uint8_t fmtSel = kPosterizerFmts[data[7] % 3];

  const uint8_t* px = data + 8;
  const size_t pxSize = size - 8;

  const QImage img = buildQImage(fmtSel, w, h, px, pxSize);
  const Posterizer posterizer(level, normalize, forceBw, blackLevel, whiteLevel);
  const QImage out = posterizer.posterize(img);
  if (!out.isNull()) {
    const QVector<QRgb> pal = Posterizer::buildPalette(out);
    (void) Posterizer::convertToIndexed(out);
    if (!pal.isEmpty()) {
      (void) Posterizer::convertToIndexed(out, pal);
    }
  }
}

void fuzzImageCombination(const uint8_t* data, const size_t size) {
  if (size < 8) {
    return;
  }
  const int w = 1 + (data[1] % 65);
  const int h = 1 + (data[2] % 33);
  const uint8_t fmtA = data[3];
  const uint8_t fmtB = data[4];
  const uint8_t op = data[5];
  const BWColor fillColor = (data[6] & 1u) ? BLACK : WHITE;

  const uint8_t* px = data + 7;
  const size_t pxSize = size - 7;

  QImage mixed = buildQImage(fmtA, w, h, px, pxSize);
  const BinaryImage fgBin = buildBinary(w, h, px, pxSize);
  const BinaryImage mask = buildBinary(w, h, px + (pxSize / 2), pxSize - (pxSize / 2));

  try {
    switch (op % 5) {
      case 0:
        combineImages(mixed, fgBin);
        break;
      case 1:
        combineImages(mixed, fgBin, mask);
        break;
      case 2: {
        const QImage fgImg = buildQImage(fmtB, w, h, px, pxSize);
        combineImages(mixed, fgImg);
        break;
      }
      case 3: {
        const QImage fgImg = buildQImage(fmtB, w, h, px, pxSize);
        combineImages(mixed, fgImg, mask);
        break;
      }
      default:
        applyMask(mixed, mask, fillColor);
        break;
    }
  } catch (const std::invalid_argument&) {
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, const size_t size) {
  if (size < 2) {
    return 0;
  }
  switch (byteAt(data, size, 0) % 4) {
    case 0:
      fuzzRastLineFinder(data, size);
      break;
    case 1:
      fuzzSubtractBackground(data, size);
      break;
    case 2:
      fuzzPosterizer(data, size);
      break;
    default:
      fuzzImageCombination(data, size);
      break;
  }
  return 0;
}
