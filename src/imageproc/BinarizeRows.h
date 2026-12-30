// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_BINARIZEROWS_H_
#define SCANTAILOR_IMAGEPROC_BINARIZEROWS_H_

#include <QImage>
#include <cstddef>
#include <cstdint>

#include "BinaryImage.h"
#include "ParallelFor.h"

namespace imageproc {
// Assemble each output word once, most significant pixel first. Coordinates are relative to the crop.
template <typename Pixel, typename IsBlack>
BinaryImage binarizeRows(const QImage& image, const QRect& rect, const IsBlack& isBlack) {
  BinaryImage result(rect.size());
  const int width = rect.width();
  const int height = rect.height();
  const uint8_t* const baseBits = image.constBits();
  const qsizetype bpl = image.bytesPerLine();
  uint32_t* const outputBase = result.data();
  const int wpl = result.wordsPerLine();

  parallelFor(height, [&](const int yBegin, const int yEnd) {
    for (int y = yBegin; y < yEnd; ++y) {
      const auto* const input
          = reinterpret_cast<const Pixel*>(baseBits + static_cast<qsizetype>(rect.top() + y) * bpl) + rect.left();
      uint32_t* const output = outputBase + static_cast<size_t>(y) * static_cast<size_t>(wpl);
      // A fixed trip count lets the compiler unroll the common case.
      const auto pack = [&](const int x, const int count) {
        uint32_t word = 0;
        for (int i = 0; i < count; ++i) {
          word = (word << 1) | static_cast<uint32_t>(isBlack(input[x + i], x + i, y));
        }
        return word << (32 - count);
      };
      int x = 0;
      for (; x <= width - 32; x += 32) {
        output[x >> 5] = pack(x, 32);
      }
      if (x < width) {
        output[x >> 5] = pack(x, width - x);
      }
    }
  });
  return result;
}

template <typename IsBlack>
BinaryImage binarizeRows(const QImage& gray, const IsBlack& isBlack) {
  return binarizeRows<uint8_t>(gray, gray.rect(), isBlack);
}
}  // namespace imageproc
#endif  // SCANTAILOR_IMAGEPROC_BINARIZEROWS_H_
