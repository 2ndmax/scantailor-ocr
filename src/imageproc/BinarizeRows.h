// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_BINARIZEROWS_H_
#define SCANTAILOR_IMAGEPROC_BINARIZEROWS_H_

#include <QImage>
#include <algorithm>
#include <cstdint>

#include "BinaryImage.h"

namespace imageproc {
// For precomputed thresholds, assemble each output word once, most significant pixel first.
template <typename IsBlack>
BinaryImage binarizeRows(const QImage& gray, IsBlack isBlack) {
  BinaryImage result(gray.size());
  const int width = gray.width();
  const int height = gray.height();
  const int stride = gray.bytesPerLine();
  const uint8_t* input = gray.constBits();
  uint32_t* output = result.data();
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width;) {
      const int count = std::min(32, width - x);
      uint32_t word = 0;
      for (int i = 0; i < count; ++i) {
        word = (word << 1) | static_cast<uint32_t>(isBlack(input[x + i], x + i, y));
      }
      output[x >> 5] = word << (32 - count);
      x += count;
    }
    input += stride;
    output += result.wordsPerLine();
  }
  return result;
}
}  // namespace imageproc
#endif  // SCANTAILOR_IMAGEPROC_BINARIZEROWS_H_
