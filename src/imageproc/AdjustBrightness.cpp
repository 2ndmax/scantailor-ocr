// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "AdjustBrightness.h"

#include <QImage>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>

#include "ParallelFor.h"

namespace imageproc {
void adjustBrightness(QImage& rgbImage, const QImage& brightness, const double wr, const double wb) {
  switch (rgbImage.format()) {
    case QImage::Format_RGB32:
    case QImage::Format_ARGB32:
      break;
    default:
      throw std::invalid_argument("adjustBrightness: not (A)RGB32");
  }

  if ((brightness.format() != QImage::Format_Indexed8) || !brightness.isGrayscale()) {
    throw std::invalid_argument("adjustBrightness: brightness not grayscale");
  }

  if (rgbImage.size() != brightness.size()) {
    throw std::invalid_argument("adjustBrightness: image and brightness have different sizes");
  }

  const double wg = 1.0 - wr - wb;
  const double wu = 1.0 - wb;
  const double wv = 1.0 - wr;
  if (!std::isfinite(wr) || !std::isfinite(wb) || (wg == 0.0) || (wu == 0.0) || (wv == 0.0)) {
    throw std::invalid_argument("adjustBrightness: invalid weights");
  }
  const double rWg = 1.0 / wg;
  const double rWu = 1.0 / wu;
  const double rWv = 1.0 / wv;

  const int width = rgbImage.width();
  const int height = rgbImage.height();
  if ((width <= 0) || (height <= 0)) {
    return;
  }

  // Detach rgbImage and extract raw pointers/strides before parallelFor so workers
  // never call mutating Qt methods.
  auto* const rgbData = reinterpret_cast<uint32_t*>(rgbImage.bits());
  const qsizetype rgbBpl = rgbImage.bytesPerLine();
  const qsizetype rgbWpl = rgbBpl / 4;

  const uint8_t* const brData = brightness.constBits();
  const qsizetype brBpl = brightness.bytesPerLine();

  const auto processRows = [&](const int yBegin, const int yEnd) {
    uint32_t* rgbLine = rgbData + static_cast<std::ptrdiff_t>(yBegin) * rgbWpl;
    const uint8_t* brLine = brData + static_cast<std::ptrdiff_t>(yBegin) * brBpl;
    for (int y = yBegin; y < yEnd; ++y) {
      for (int x = 0; x < width; ++x) {
        uint32_t RGB = rgbLine[x];
        const double R = (RGB >> 16) & 0xFF;
        const double G = (RGB >> 8) & 0xFF;
        const double B = RGB & 0xFF;

        const double Y = wr * R + wg * G + wb * B;
        const double U = (B - Y) * rWu;
        const double V = (R - Y) * rWv;

        double new_Y = brLine[x];
        double new_R = new_Y + V * wv;
        double new_B = new_Y + U * wu;
        double new_G = (new_Y - new_R * wr - new_B * wb) * rWg;

        RGB &= 0xFF000000;  // preserve alpha
        RGB |= uint32_t(qBound(0, int(new_R + 0.5), 255)) << 16;
        RGB |= uint32_t(qBound(0, int(new_G + 0.5), 255)) << 8;
        RGB |= uint32_t(qBound(0, int(new_B + 0.5), 255));
        rgbLine[x] = RGB;
      }
      rgbLine += rgbWpl;
      brLine += brBpl;
    }
  };

  // Only parallelize when the accessed byte spans of rgbImage and brightness are
  // strictly disjoint (externally backed QImages may alias overlapping memory).
  const auto rgbRowBytes = static_cast<std::ptrdiff_t>(width) * 4;
  bool buffersDisjoint = false;
  if ((rgbBpl >= rgbRowBytes) && (brBpl >= width)) {
    const auto* const rgbBegin = reinterpret_cast<const unsigned char*>(rgbData);
    const auto* const rgbEnd
        = rgbBegin + static_cast<std::ptrdiff_t>(height - 1) * static_cast<std::ptrdiff_t>(rgbBpl) + rgbRowBytes;
    const auto* const brBegin = brData;
    const auto* const brEnd
        = brBegin + static_cast<std::ptrdiff_t>(height - 1) * static_cast<std::ptrdiff_t>(brBpl) + width;
    const std::less_equal<const unsigned char*> ptrLe;
    buffersDisjoint = ptrLe(rgbEnd, brBegin) || ptrLe(brEnd, rgbBegin);
  }

  if (buffersDisjoint) {
    parallelFor(height, processRows);
  } else {
    processRows(0, height);
  }
}  // adjustBrightness

void adjustBrightnessYUV(QImage& rgbImage, const QImage& brightness) {
  adjustBrightness(rgbImage, brightness, 0.299, 0.114);
}

void adjustBrightnessGrayscale(QImage& rgbImage, const QImage& brightness) {
  adjustBrightness(rgbImage, brightness, 11.0 / 32.0, 5.0 / 32.0);
}
}  // namespace imageproc
