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
#include "SimdDispatch.h"

#if SCANTAILOR_X86_64
#include <emmintrin.h>
#include <immintrin.h>
#endif

namespace imageproc {
namespace {
struct BrightnessWeights {
  double wr;
  double wg;
  double wb;
  double wu;
  double wv;
  double rWg;
  double rWu;
  double rWv;
};

inline void adjustBrightnessScalar(uint32_t* const rgbLine,
                                   const uint8_t* const brLine,
                                   const int xBegin,
                                   const int width,
                                   const BrightnessWeights& w) {
  for (int x = xBegin; x < width; ++x) {
    uint32_t RGB = rgbLine[x];
    const double R = (RGB >> 16) & 0xFF;
    const double G = (RGB >> 8) & 0xFF;
    const double B = RGB & 0xFF;

    const double Y = w.wr * R + w.wg * G + w.wb * B;
    const double U = (B - Y) * w.rWu;
    const double V = (R - Y) * w.rWv;

    const double new_Y = brLine[x];
    const double new_R = new_Y + V * w.wv;
    const double new_B = new_Y + U * w.wu;
    const double new_G = (new_Y - new_R * w.wr - new_B * w.wb) * w.rWg;

    RGB &= 0xFF000000;  // preserve alpha
    RGB |= uint32_t(qBound(0, int(new_R + 0.5), 255)) << 16;
    RGB |= uint32_t(qBound(0, int(new_G + 0.5), 255)) << 8;
    RGB |= uint32_t(qBound(0, int(new_B + 0.5), 255));
    rgbLine[x] = RGB;
  }
}

#if SCANTAILOR_X86_64
inline void adjustBrightnessSse2(uint32_t* const rgbLine,
                                 const uint8_t* const brLine,
                                 const int width,
                                 const BrightnessWeights& w) {
  const __m128d vWr = _mm_set1_pd(w.wr);
  const __m128d vWg = _mm_set1_pd(w.wg);
  const __m128d vWb = _mm_set1_pd(w.wb);
  const __m128d vWu = _mm_set1_pd(w.wu);
  const __m128d vWv = _mm_set1_pd(w.wv);
  const __m128d vRwg = _mm_set1_pd(w.rWg);
  const __m128d vRwu = _mm_set1_pd(w.rWu);
  const __m128d vRwv = _mm_set1_pd(w.rWv);
  const __m128d vHalf = _mm_set1_pd(0.5);
  const __m128d vZero = _mm_setzero_pd();
  const __m128d vMax = _mm_set1_pd(255.0);

  int x = 0;
  for (; x <= width - 2; x += 2) {
    const uint32_t p0 = rgbLine[x];
    const uint32_t p1 = rgbLine[x + 1];
    const __m128d R = _mm_setr_pd(static_cast<double>((p0 >> 16) & 0xFFu), static_cast<double>((p1 >> 16) & 0xFFu));
    const __m128d G = _mm_setr_pd(static_cast<double>((p0 >> 8) & 0xFFu), static_cast<double>((p1 >> 8) & 0xFFu));
    const __m128d B = _mm_setr_pd(static_cast<double>(p0 & 0xFFu), static_cast<double>(p1 & 0xFFu));

    const __m128d Y = _mm_add_pd(_mm_add_pd(_mm_mul_pd(vWr, R), _mm_mul_pd(vWg, G)), _mm_mul_pd(vWb, B));
    const __m128d U = _mm_mul_pd(_mm_sub_pd(B, Y), vRwu);
    const __m128d V = _mm_mul_pd(_mm_sub_pd(R, Y), vRwv);

    const __m128d newY = _mm_setr_pd(static_cast<double>(brLine[x]), static_cast<double>(brLine[x + 1]));
    const __m128d newR = _mm_add_pd(newY, _mm_mul_pd(V, vWv));
    const __m128d newB = _mm_add_pd(newY, _mm_mul_pd(U, vWu));
    const __m128d newG = _mm_mul_pd(_mm_sub_pd(_mm_sub_pd(newY, _mm_mul_pd(newR, vWr)), _mm_mul_pd(newB, vWb)), vRwg);

    const __m128i iR = _mm_cvttpd_epi32(_mm_min_pd(_mm_max_pd(_mm_add_pd(newR, vHalf), vZero), vMax));
    const __m128i iG = _mm_cvttpd_epi32(_mm_min_pd(_mm_max_pd(_mm_add_pd(newG, vHalf), vZero), vMax));
    const __m128i iB = _mm_cvttpd_epi32(_mm_min_pd(_mm_max_pd(_mm_add_pd(newB, vHalf), vZero), vMax));

    alignas(16) int32_t outR[2], outG[2], outB[2];
    _mm_storel_epi64(reinterpret_cast<__m128i*>(outR), iR);
    _mm_storel_epi64(reinterpret_cast<__m128i*>(outG), iG);
    _mm_storel_epi64(reinterpret_cast<__m128i*>(outB), iB);

    rgbLine[x] = (p0 & 0xFF000000u) | (uint32_t(outR[0]) << 16) | (uint32_t(outG[0]) << 8) | uint32_t(outB[0]);
    rgbLine[x + 1] = (p1 & 0xFF000000u) | (uint32_t(outR[1]) << 16) | (uint32_t(outG[1]) << 8) | uint32_t(outB[1]);
  }
  adjustBrightnessScalar(rgbLine, brLine, x, width, w);
}

SCANTAILOR_NOINLINE SCANTAILOR_TARGET_AVX2 void adjustBrightnessAvx2(uint32_t* const rgbLine,
                                                                     const uint8_t* const brLine,
                                                                     const int width,
                                                                     const BrightnessWeights& w) {
  const __m256d vWr = _mm256_set1_pd(w.wr);
  const __m256d vWg = _mm256_set1_pd(w.wg);
  const __m256d vWb = _mm256_set1_pd(w.wb);
  const __m256d vWu = _mm256_set1_pd(w.wu);
  const __m256d vWv = _mm256_set1_pd(w.wv);
  const __m256d vRwg = _mm256_set1_pd(w.rWg);
  const __m256d vRwu = _mm256_set1_pd(w.rWu);
  const __m256d vRwv = _mm256_set1_pd(w.rWv);
  const __m256d vHalf = _mm256_set1_pd(0.5);
  const __m256d vZero = _mm256_setzero_pd();
  const __m256d vMax = _mm256_set1_pd(255.0);
  const __m128i maskFF = _mm_set1_epi32(0xFF);

  int x = 0;
  for (; x <= width - 4; x += 4) {
    const __m128i px = _mm_loadu_si128(reinterpret_cast<const __m128i*>(rgbLine + x));
    const __m128i alpha = _mm_and_si128(px, _mm_set1_epi32(static_cast<int32_t>(0xFF000000u)));
    const __m256d R = _mm256_cvtepi32_pd(_mm_and_si128(_mm_srli_epi32(px, 16), maskFF));
    const __m256d G = _mm256_cvtepi32_pd(_mm_and_si128(_mm_srli_epi32(px, 8), maskFF));
    const __m256d B = _mm256_cvtepi32_pd(_mm_and_si128(px, maskFF));

    const __m256d Y = _mm256_add_pd(_mm256_add_pd(_mm256_mul_pd(vWr, R), _mm256_mul_pd(vWg, G)), _mm256_mul_pd(vWb, B));
    const __m256d U = _mm256_mul_pd(_mm256_sub_pd(B, Y), vRwu);
    const __m256d V = _mm256_mul_pd(_mm256_sub_pd(R, Y), vRwv);

    const __m128i br = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(*reinterpret_cast<const int32_t*>(brLine + x)));
    const __m256d newY = _mm256_cvtepi32_pd(br);
    const __m256d newR = _mm256_add_pd(newY, _mm256_mul_pd(V, vWv));
    const __m256d newB = _mm256_add_pd(newY, _mm256_mul_pd(U, vWu));
    const __m256d newG
        = _mm256_mul_pd(_mm256_sub_pd(_mm256_sub_pd(newY, _mm256_mul_pd(newR, vWr)), _mm256_mul_pd(newB, vWb)), vRwg);

    const __m128i iR = _mm256_cvttpd_epi32(_mm256_min_pd(_mm256_max_pd(_mm256_add_pd(newR, vHalf), vZero), vMax));
    const __m128i iG = _mm256_cvttpd_epi32(_mm256_min_pd(_mm256_max_pd(_mm256_add_pd(newG, vHalf), vZero), vMax));
    const __m128i iB = _mm256_cvttpd_epi32(_mm256_min_pd(_mm256_max_pd(_mm256_add_pd(newB, vHalf), vZero), vMax));
    const __m128i out
        = _mm_or_si128(_mm_or_si128(alpha, _mm_slli_epi32(iR, 16)), _mm_or_si128(_mm_slli_epi32(iG, 8), iB));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(rgbLine + x), out);
  }
  adjustBrightnessScalar(rgbLine, brLine, x, width, w);
}
#endif
}  // namespace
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

  const BrightnessWeights weights{wr, wg, wb, wu, wv, rWg, rWu, rWv};
#if SCANTAILOR_X86_64
  const bool useAvx2 = hasAvx2();
#endif
  const auto processRows = [&](const int yBegin, const int yEnd) {
    uint32_t* rgbLine = rgbData + static_cast<std::ptrdiff_t>(yBegin) * rgbWpl;
    const uint8_t* brLine = brData + static_cast<std::ptrdiff_t>(yBegin) * brBpl;
    for (int y = yBegin; y < yEnd; ++y) {
#if SCANTAILOR_X86_64
      if (useAvx2) {
        adjustBrightnessAvx2(rgbLine, brLine, width, weights);
      } else {
        adjustBrightnessSse2(rgbLine, brLine, width, weights);
      }
#else
      adjustBrightnessScalar(rgbLine, brLine, 0, width, weights);
#endif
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
    // Overlapping buffers must process pixel-by-pixel in order so reads observe prior writes.
    uint32_t* rgbLine = rgbData;
    const uint8_t* brLine = brData;
    for (int y = 0; y < height; ++y) {
      adjustBrightnessScalar(rgbLine, brLine, 0, width, weights);
      rgbLine += rgbWpl;
      brLine += brBpl;
    }
  }
}  // adjustBrightness

void adjustBrightnessYUV(QImage& rgbImage, const QImage& brightness) {
  adjustBrightness(rgbImage, brightness, 0.299, 0.114);
}

void adjustBrightnessGrayscale(QImage& rgbImage, const QImage& brightness) {
  adjustBrightness(rgbImage, brightness, 11.0 / 32.0, 5.0 / 32.0);
}
}  // namespace imageproc
