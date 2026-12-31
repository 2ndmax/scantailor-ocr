// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SavGolFilter.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>

#include "Grayscale.h"
#include "ParallelFor.h"
#include "SavGolKernel.h"
#include "SimdDispatch.h"

#if SCANTAILOR_X86_64
#include <emmintrin.h>
#include <immintrin.h>
#endif

namespace imageproc {
namespace {
int64_t calcNumTerms(const int horDegree, const int vertDegree) {
  return static_cast<int64_t>(horDegree + 1) * static_cast<int64_t>(vertDegree + 1);
}

class Kernel : public SavGolKernel {
 public:
  Kernel(const QSize& size, const QPoint& origin, int horDegree, int vertDegree)
      : SavGolKernel(size, origin, horDegree, vertDegree) {}

  void convolve(uint8_t* dst, const uint8_t* srcTopLeft, qsizetype srcBpl) const;
};


inline void Kernel::convolve(uint8_t* dst, const uint8_t* srcTopLeft, qsizetype srcBpl) const {
  const float* pKernel = data();
  float sum = 0.5;  // For rounding purposes.
  const int w = width();
  const int h = height();

  for (int y = 0; y < h; ++y) {
    const uint8_t* const pSrc = srcTopLeft + static_cast<ptrdiff_t>(y) * srcBpl;
    for (int x = 0; x < w; ++x) {
      sum += pSrc[x] * *pKernel;
      ++pKernel;
    }
  }

  const auto val = static_cast<int>(sum);
  *dst = static_cast<uint8_t>(qBound(0, val, 255));
}

void computeHorRowScalar(const uint8_t* const rowSrc,
                         float* const dstRow,
                         const int xBegin,
                         const int width,
                         const float* const horData,
                         const int kw) {
  for (int x = xBegin; x < width; ++x) {
    float acc = static_cast<float>(rowSrc[x]) * horData[0];
    for (int j = 1; j < kw; ++j) {
      acc += static_cast<float>(rowSrc[x + j]) * horData[j];
    }
    dstRow[x] = acc;
  }
}

void computeVertRowScalar(const float* const* const ringRows,
                          uint8_t* const dstPixels,
                          const int xBegin,
                          const int width,
                          const float* const vertData,
                          const int kh) {
  for (int x = xBegin; x < width; ++x) {
    float acc = 0.5f + ringRows[0][x] * vertData[0];
    for (int j = 1; j < kh; ++j) {
      acc += ringRows[j][x] * vertData[j];
    }
    const auto val = static_cast<int>(acc);
    dstPixels[x] = static_cast<uint8_t>(qBound(0, val, 255));
  }
}

#if SCANTAILOR_X86_64
inline __m128 loadU8x4AsFloat(const uint8_t* const p) {
  uint32_t raw = 0;
  std::memcpy(&raw, p, sizeof(raw));
  const __m128i zero = _mm_setzero_si128();
  const __m128i v = _mm_cvtsi32_si128(static_cast<int>(raw));
  return _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(v, zero), zero));
}

void computeHorRowSse2(const uint8_t* const rowSrc,
                       float* const dstRow,
                       const int width,
                       const float* const horData,
                       const int kw) {
  int x = 0;
  const int vecEnd = width & ~3;
  for (; x < vecEnd; x += 4) {
    __m128 acc = _mm_mul_ps(loadU8x4AsFloat(rowSrc + x), _mm_set1_ps(horData[0]));
    for (int j = 1; j < kw; ++j) {
      acc = _mm_add_ps(acc, _mm_mul_ps(loadU8x4AsFloat(rowSrc + x + j), _mm_set1_ps(horData[j])));
    }
    _mm_storeu_ps(dstRow + x, acc);
  }
  computeHorRowScalar(rowSrc, dstRow, x, width, horData, kw);
}

void computeVertRowSse2(const float* const* const ringRows,
                        uint8_t* const dstPixels,
                        const int width,
                        const float* const vertData,
                        const int kh) {
  const __m128 half = _mm_set1_ps(0.5f);
  const __m128i zero = _mm_setzero_si128();
  const __m128i maxVal = _mm_set1_epi32(255);
  int x = 0;
  const int vecEnd = width & ~3;
  for (; x < vecEnd; x += 4) {
    __m128 acc = _mm_add_ps(half, _mm_mul_ps(_mm_loadu_ps(ringRows[0] + x), _mm_set1_ps(vertData[0])));
    for (int j = 1; j < kh; ++j) {
      acc = _mm_add_ps(acc, _mm_mul_ps(_mm_loadu_ps(ringRows[j] + x), _mm_set1_ps(vertData[j])));
    }
    const __m128i iVal = _mm_cvttps_epi32(acc);
    // Clamp in signed 32-bit using SSE2 comparisons (portable without SSE4.1 _mm_max_epi32).
    const __m128i nonNeg = _mm_andnot_si128(_mm_cmplt_epi32(iVal, zero), iVal);
    const __m128i over = _mm_cmpgt_epi32(nonNeg, maxVal);
    const __m128i clamped = _mm_or_si128(_mm_and_si128(over, maxVal), _mm_andnot_si128(over, nonNeg));
    const __m128i packed16 = _mm_packs_epi32(clamped, clamped);
    const __m128i packed8 = _mm_packus_epi16(packed16, packed16);
    const uint32_t out = static_cast<uint32_t>(_mm_cvtsi128_si32(packed8));
    std::memcpy(dstPixels + x, &out, sizeof(out));
  }
  computeVertRowScalar(ringRows, dstPixels, x, width, vertData, kh);
}

SCANTAILOR_NOINLINE SCANTAILOR_TARGET_AVX2 void computeHorRowAvx2(const uint8_t* const rowSrc,
                                                                  float* const dstRow,
                                                                  const int width,
                                                                  const float* const horData,
                                                                  const int kw) {
  int x = 0;
  const int vecEnd = width & ~7;
  for (; x < vecEnd; x += 8) {
    const __m256 p0
        = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(rowSrc + x))));
    __m256 acc = _mm256_mul_ps(p0, _mm256_set1_ps(horData[0]));
    for (int j = 1; j < kw; ++j) {
      const __m256 pj
          = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(rowSrc + x + j))));
      acc = _mm256_add_ps(acc, _mm256_mul_ps(pj, _mm256_set1_ps(horData[j])));
    }
    _mm256_storeu_ps(dstRow + x, acc);
  }
  computeHorRowScalar(rowSrc, dstRow, x, width, horData, kw);
}

SCANTAILOR_NOINLINE SCANTAILOR_TARGET_AVX2 void computeVertRowAvx2(const float* const* const ringRows,
                                                                   uint8_t* const dstPixels,
                                                                   const int width,
                                                                   const float* const vertData,
                                                                   const int kh) {
  const __m256 half = _mm256_set1_ps(0.5f);
  const __m256i zero = _mm256_setzero_si256();
  const __m256i maxVal = _mm256_set1_epi32(255);
  int x = 0;
  const int vecEnd = width & ~7;
  for (; x < vecEnd; x += 8) {
    __m256 acc = _mm256_add_ps(half, _mm256_mul_ps(_mm256_loadu_ps(ringRows[0] + x), _mm256_set1_ps(vertData[0])));
    for (int j = 1; j < kh; ++j) {
      acc = _mm256_add_ps(acc, _mm256_mul_ps(_mm256_loadu_ps(ringRows[j] + x), _mm256_set1_ps(vertData[j])));
    }
    const __m256i clamped = _mm256_min_epi32(_mm256_max_epi32(_mm256_cvttps_epi32(acc), zero), maxVal);
    const __m128i lo = _mm256_castsi256_si128(clamped);
    const __m128i hi = _mm256_extracti128_si256(clamped, 1);
    const __m128i packed16 = _mm_packus_epi32(lo, hi);
    const __m128i packed8 = _mm_packus_epi16(packed16, packed16);
    _mm_storel_epi64(reinterpret_cast<__m128i*>(dstPixels + x), packed8);
  }
  computeVertRowScalar(ringRows, dstPixels, x, width, vertData, kh);
}
#endif

QImage savGolFilterGrayToGray(const QImage& src, const QSize& windowSize, const int horDegree, const int vertDegree) {
  const int width = src.width();
  const int height = src.height();

  // Kernel width and height.
  const int kw = windowSize.width();
  const int kh = windowSize.height();

  if ((kw > width) || (kh > height)) {
    return src;
  }

  /*
   * Consider a 5x5 kernel:
   * |x|x|T|x|x|
   * |x|x|T|x|x|
   * |L|L|C|R|R|
   * |x|x|B|x|x|
   * |x|x|B|x|x|
   */

  // Co-ordinates of the central point (C) of the kernel.
  const QPoint kCenter(kw / 2, kh / 2);

  // Origin is the current hot spot of the kernel.
  // Normally it's at kCenter, but sometimes we move
  // it to other locations to avoid parts of the kernel
  // from going outside of the image area.
  QPoint kOrigin;

  // Length of the top segment (T) of the kernel.
  const int kTop = kCenter.y();

  // Length of the bottom segment (B) of the kernel.
  const int kBottom = kh - kTop - 1;

  // Length of the left segment (L) of the kernel.
  const int kLeft = kCenter.x();
  // Length of the right segment (R) of the kernel.
  const int kRight = kw - kLeft - 1;

  const uint8_t* const srcData = src.bits();
  const qsizetype srcBpl = src.bytesPerLine();

  QImage dst(width, height, QImage::Format_Indexed8);
  dst.setColorTable(createGrayscalePalette());
  if ((width > 0) && (height > 0) && dst.isNull()) {
    throw std::bad_alloc();
  }

  uint8_t* const dstData = dst.bits();
  const qsizetype dstBpl = dst.bytesPerLine();
  // Top-left corner.
  const uint8_t* srcLine = srcData;
  uint8_t* dstLine = dstData;
  Kernel kernel(windowSize, QPoint(0, 0), horDegree, vertDegree);
  for (int y = 0; y < kTop; ++y, dstLine += dstBpl) {
    kOrigin.setY(y);
    for (int x = 0; x < kLeft; ++x) {
      kOrigin.setX(x);
      kernel.recalcForOrigin(kOrigin);
      kernel.convolve(dstLine + x, srcLine, srcBpl);
    }
  }

  // Top area between two corners.
  kOrigin.setX(kCenter.x());
  srcLine = srcData;
  dstLine = dstData;
  for (int y = 0; y < kTop; ++y, dstLine += dstBpl) {
    kOrigin.setY(y);
    kernel.recalcForOrigin(kOrigin);
    for (int x = kLeft; x < width - kRight; ++x) {
      kernel.convolve(dstLine + x, srcLine + (x - kLeft), srcBpl);
    }
  }
  // Top-right corner.
  kOrigin.setY(0);
  srcLine = srcData + width - kw;
  dstLine = dstData;
  for (int y = 0; y < kTop; ++y, dstLine += dstBpl) {
    kOrigin.setX(kCenter.x() + 1);
    for (int x = width - kRight; x < width; ++x) {
      kernel.recalcForOrigin(kOrigin);
      kernel.convolve(dstLine + x, srcLine, srcBpl);
      kOrigin.rx() += 1;
    }
    kOrigin.ry() += 1;
  }
  // Central area (Savitzky-Golay filter is separable).
  {
    const SavGolKernel horKernel(QSize(windowSize.width(), 1), QPoint(kCenter.x(), 0), horDegree, 0);
    const SavGolKernel vertKernel(QSize(1, windowSize.height()), QPoint(0, kCenter.y()), 0, vertDegree);

    const int shift = kw - 1;
    const int centralWidth = width - shift;
    const int centralHeight = height - kTop - kBottom;

    const size_t ringStride = static_cast<size_t>((centralWidth + 7) & ~7);
    const float* const horData = horKernel.data();
    const float* const vertData = vertKernel.data();
#if SCANTAILOR_X86_64
    const bool useAvx2 = hasAvx2();
#endif

    // Fuse horizontal and vertical separable passes into one parallel pass over output rows.
    // Each slice keeps a kh-row ring buffer in L2 cache and accumulates each lane directly in
    // SIMD registers in exact left-to-right non-FMA order, avoiding any full-row scratch buffer.
    parallelFor(
        centralHeight,
        [&](const int rowBegin, const int rowEnd) {
          std::unique_ptr<float[]> ring(new float[static_cast<size_t>(kh) * ringStride]);
          const float* stackRows[32];
          std::vector<const float*> heapRows;
          const float** ringRows = stackRows;
          if (kh > 32) {
            heapRows.resize(static_cast<size_t>(kh));
            ringRows = heapRows.data();
          }

          const auto computeHorRow = [&](const int srcY, float* const dstRow) {
            const uint8_t* const rowSrc = srcData + static_cast<ptrdiff_t>(srcY) * srcBpl;
#if SCANTAILOR_X86_64
            if (useAvx2) {
              computeHorRowAvx2(rowSrc, dstRow, centralWidth, horData, kw);
            } else {
              computeHorRowSse2(rowSrc, dstRow, centralWidth, horData, kw);
            }
#else
            computeHorRowScalar(rowSrc, dstRow, 0, centralWidth, horData, kw);
#endif
          };

          for (int j = 0; j < kh - 1; ++j) {
            const int y = rowBegin + j;
            computeHorRow(y, ring.get() + static_cast<size_t>(y % kh) * ringStride);
          }

          uint8_t* rowDst = dstData + static_cast<ptrdiff_t>(kTop + rowBegin) * dstBpl;
          for (int r = rowBegin; r < rowEnd; ++r) {
            const int newY = r + kh - 1;
            computeHorRow(newY, ring.get() + static_cast<size_t>(newY % kh) * ringStride);

            for (int j = 0; j < kh; ++j) {
              ringRows[j] = ring.get() + static_cast<size_t>((r + j) % kh) * ringStride;
            }
            uint8_t* const dstPixels = rowDst + kLeft;
#if SCANTAILOR_X86_64
            if (useAvx2) {
              computeVertRowAvx2(ringRows, dstPixels, centralWidth, vertData, kh);
            } else {
              computeVertRowSse2(ringRows, dstPixels, centralWidth, vertData, kh);
            }
#else
            computeVertRowScalar(ringRows, dstPixels, 0, centralWidth, vertData, kh);
#endif
            rowDst += dstBpl;
          }
        },
        std::max(32, kh));
  }

  // Left area between two corners.
  kOrigin.setX(0);
  kOrigin.setY(kCenter.y());
  for (int x = 0; x < kLeft; ++x) {
    srcLine = srcData;
    dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * kTop;

    kernel.recalcForOrigin(kOrigin);
    for (int y = kTop; y < height - kBottom; ++y) {
      kernel.convolve(dstLine + x, srcLine, srcBpl);
      srcLine += srcBpl;
      dstLine += dstBpl;
    }
    kOrigin.rx() += 1;
  }
  // Right area between two corners.
  kOrigin.setX(kCenter.x() + 1);
  kOrigin.setY(kCenter.y());
  for (int x = width - kRight; x < width; ++x) {
    srcLine = srcData;
    dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * kTop;

    kernel.recalcForOrigin(kOrigin);
    for (int y = kTop; y < height - kBottom; ++y) {
      kernel.convolve(dstLine + x, srcLine + (width - kw), srcBpl);
      srcLine += srcBpl;
      dstLine += dstBpl;
    }
    kOrigin.rx() += 1;
  }

  // Bottom-left corner.
  kOrigin.setY(kCenter.y() + 1);
  srcLine = srcData + static_cast<ptrdiff_t>(srcBpl) * (height - kh);
  dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * (height - kBottom);
  for (int y = height - kBottom; y < height; ++y, dstLine += dstBpl) {
    for (int x = 0; x < kLeft; ++x) {
      kOrigin.setX(x);
      kernel.recalcForOrigin(kOrigin);
      kernel.convolve(dstLine + x, srcLine, srcBpl);
    }
    kOrigin.ry() += 1;
  }

  // Bottom area between two corners.
  kOrigin.setX(kCenter.x());
  kOrigin.setY(kCenter.y() + 1);
  srcLine = srcData + static_cast<ptrdiff_t>(srcBpl) * (height - kh);
  dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * (height - kBottom);
  for (int y = height - kBottom; y < height; ++y, dstLine += dstBpl) {
    kernel.recalcForOrigin(kOrigin);
    for (int x = kLeft; x < width - kRight; ++x) {
      kernel.convolve(dstLine + x, srcLine + (x - kLeft), srcBpl);
    }
    kOrigin.ry() += 1;
  }
  // Bottom-right corner.
  kOrigin.setY(kCenter.y() + 1);
  srcLine = srcData + static_cast<ptrdiff_t>(srcBpl) * (height - kh) + (width - kw);
  dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * (height - kBottom);
  for (int y = height - kBottom; y < height; ++y, dstLine += dstBpl) {
    kOrigin.setX(kCenter.x() + 1);
    for (int x = width - kRight; x < width; ++x) {
      kernel.recalcForOrigin(kOrigin);
      kernel.convolve(dstLine + x, srcLine, srcBpl);
      kOrigin.rx() += 1;
    }
    kOrigin.ry() += 1;
  }
  dst.setDotsPerMeterX(src.dotsPerMeterX());
  dst.setDotsPerMeterY(src.dotsPerMeterY());
  return dst;
}  // savGolFilterGrayToGray
}  // namespace

QImage savGolFilter(const QImage& src, const QSize& windowSize, const int horDegree, const int vertDegree) {
  if ((horDegree < 0) || (vertDegree < 0)) {
    throw std::invalid_argument("savGolFilter: invalid polynomial degree");
  }
  if (windowSize.isEmpty()) {
    throw std::invalid_argument("savGolFilter: invalid window size");
  }

  if (calcNumTerms(horDegree, vertDegree) > static_cast<int64_t>(windowSize.width()) * windowSize.height()) {
    throw std::invalid_argument("savGolFilter: order is too big for that window");
  }
  return savGolFilterGrayToGray(toGrayscale(src), windowSize, horDegree, vertDegree);
}
}  // namespace imageproc
