// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Binarize.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include "BinarizeRows.h"
#include "Grayscale.h"
#include "LocalWindow.h"
#include "SimdDispatch.h"

#if SCANTAILOR_X86_64
#include <emmintrin.h>
#include <immintrin.h>
#endif

namespace imageproc {
namespace {
QImage prepareGray(const QImage& src, QSize windowSize, const char* method) {
  if (windowSize.isEmpty()) {
    throw std::invalid_argument(std::string(method) + ": invalid windowSize");
  }
  return src.isNull() ? QImage() : toGrayscale(src);
}

template <typename Windows>
Windows localStats(const QImage& gray, QSize size) {
  return Windows(gray.constBits(), gray.bytesPerLine(), gray.width(), gray.height(), LocalWindow::ofSize(size));
}

inline bool belowThreshold(uint8_t pixel, double threshold, uint8_t lower, uint8_t upper) {
  // Evaluate all three comparisons without data-dependent branches.
  return (pixel < lower) | ((pixel <= upper) & (pixel < threshold));
}

// Means and deviations have different costs. Only request the statistics the formula uses.
template <typename Windows, typename Formula>
BinaryImage thresholdWindows(const QImage& gray, const Windows& windows, Formula isBlack) {
  BinaryImage result(gray.size());
  const uint8_t* const inputBase = gray.constBits();
  uint32_t* const outputBase = result.data();
  const qsizetype stride = gray.bytesPerLine();
  const int words = result.wordsPerLine();
  const int remaining = gray.width() & 31;
  windows.forEachRowParallel([&](const int y, auto&& visitRow) {
    const uint8_t* const input = inputBase + static_cast<qsizetype>(y) * stride;
    uint32_t* const output = outputBase + static_cast<size_t>(y) * static_cast<size_t>(words);
    uint32_t word = 0;
    visitRow([&](const int x, auto... stats) {
      const uint8_t pixel = input[x];
      word = (word << 1) | static_cast<uint32_t>(isBlack(pixel, stats...));
      if ((x & 31) == 31) {
        output[x >> 5] = word;
      }
    });
    if (remaining) {
      output[words - 1] = word << (32 - remaining);
    }
  });
  return result;
}

uint8_t minGrayLevelOf(const QImage& gray) {
  const uint8_t* grayLine = gray.constBits();
  const qsizetype grayBpl = gray.bytesPerLine();

  uint8_t minGrayLevel = 255;
  for (int y = 0; y < gray.height(); ++y) {
    minGrayLevel = std::min(minGrayLevel, *std::min_element(grayLine, grayLine + gray.width()));
    grayLine += grayBpl;
  }
  return minGrayLevel;
}
}  // namespace

BinaryImage binarizeOtsu(const QImage& src) {
  return BinaryImage(src, BinaryThreshold::otsuThreshold(src));
}

BinaryImage binarizeMokji(const QImage& src, const unsigned maxEdgeWidth, const unsigned minEdgeMagnitude) {
  const BinaryThreshold threshold(BinaryThreshold::mokjiThreshold(src, maxEdgeWidth, minEdgeMagnitude));
  return BinaryImage(src, threshold);
}

/*
 * sauvola = mean * (1.0 + k * (stderr / 128.0 - 1.0)), k = 0.34
 * modification by zvezdochiot:
 * sauvola = base * (1.0 - k * (1.0 - (frac_s + frac_d))), k = 0.30, delta = 0
 *      base = mean, frac_s = stderr / 128.0, frac_d = delta / 128.0
 */
BinaryImage binarizeSauvola(const QImage& src, const QSize windowSize, const double k, const double delta) {
  const QImage gray = prepareGray(src, windowSize, "binarizeSauvola");
  if (gray.isNull()) {
    return BinaryImage();
  }
  const auto windows = localStats<GrayWindowDeviations>(gray, windowSize);
  const double frac_d = delta / 128.0;
  return thresholdWindows(gray, windows, [=](uint8_t pixel, double mean, double deviation) {
    return pixel < mean * (1.0 - k * (1.0 - (deviation / 128.0 + frac_d)));
  });
}  // binarizeSauvola

/*
 * wolf = mean - k * (mean - min_v) * (1.0 - stderr / stdmax), k = 0.3
 * modification by zvezdochiot:
 * wolf = base * (1.0 - k * (1.0 - (frac_sn + frac_d))) + min_v, k = 0.3, delta = 0
 *      base = mean - min_v, frac_sn = stderr / stdmax, frac_d = delta / 128.0
 */
BinaryImage binarizeWolf(const QImage& src,
                         const QSize windowSize,
                         const unsigned char lowerBound,
                         const unsigned char upperBound,
                         const double k,
                         const double delta) {
  const QImage gray = prepareGray(src, windowSize, "binarizeWolf");
  if (gray.isNull()) {
    return BinaryImage();
  }
  const int w = gray.width();
  const int h = gray.height();

  const uint8_t minGrayLevel = minGrayLevelOf(gray);

  // The multiplication is done in size_t to avoid an int overflow, which
  // would silently allocate buffers that are too small for large images.
  // Default-initialized allocation avoids zero-filling large scratch arrays before every element is written.
  const size_t numPixels = static_cast<size_t>(w) * static_cast<size_t>(h);
  std::unique_ptr<float[]> means(new float[numPixels]);
  std::unique_ptr<float[]> deviations(new float[numPixels]);

  double maxDeviation = 0;

  {
    // The integral images (12 bytes per pixel, 16 for a window too large for 32-bit sums) are
    // freed at the end of this block, before the binary image is allocated.
    const auto windows = localStats<GrayWindowDeviations>(gray, windowSize);
    std::vector<double> rowMax(static_cast<size_t>(h), 0.0);

    windows.forEachRowParallel([&](const int y, auto&& visitRow) {
      const size_t rowOffset = static_cast<size_t>(y) * static_cast<size_t>(w);
      double localMax = 0.0;
      visitRow([&](const int x, const double mean, const double deviation) {
        localMax = std::max(localMax, deviation);
        means[rowOffset + x] = static_cast<float>(mean);
        deviations[rowOffset + x] = static_cast<float>(deviation);
      });
      rowMax[static_cast<size_t>(y)] = localMax;
    });
    for (const double value : rowMax) {
      maxDeviation = std::max(maxDeviation, value);
    }
  }
  // A perfectly uniform image (a blank page, for example) has no deviation
  // at all. Without this guard, deviation / maxDeviation below would be
  // 0.0 / 0.0 == NaN, making every threshold comparison false.
  maxDeviation = (maxDeviation > 0.0) ? maxDeviation : 1.0;

  const double frac_d = delta / 128.0;
  return binarizeRows(gray, [&](uint8_t pixel, int x, int y) {
    const size_t index = static_cast<size_t>(y) * w + x;
    const double base = means[index] - minGrayLevel;
    const double frac_sn = deviations[index] / maxDeviation;
    const double threshold = base * (1.0 - k * (1.0 - (frac_sn + frac_d))) + minGrayLevel;
    return belowThreshold(pixel, threshold, lowerBound, upperBound);
  });
}  // binarizeWolf

/*
 * fox= base * (1.0 - k * 0.5 * (1.0 - (frac_sn + frac_d))) +  min_v, k = 0.3, delta = 0
 *      base = mean - min_v, dI = origin - mean, frac_s = dI / (256 - dI), frac_sn = frac_s / max(frac_s), frac_d =
 * delta / 128.0
 */
BinaryImage binarizeFox(const QImage& src,
                        const QSize windowSize,
                        const unsigned char lowerBound,
                        const unsigned char upperBound,
                        const double k,
                        const double delta) {
  const QImage gray = prepareGray(src, windowSize, "binarizeFox");
  if (gray.isNull()) {
    return BinaryImage();
  }
  const auto windows = localStats<GrayWindowMeans>(gray, windowSize);
  const uint8_t minGrayLevel = minGrayLevelOf(gray);
  const auto contrast = [](uint8_t pixel, double mean) {
    const double di = pixel - mean;
    return di / (256.0 - di);
  };
  const uint8_t* const baseBits = gray.constBits();
  const qsizetype stride = gray.bytesPerLine();
  std::vector<double> rowMax(static_cast<size_t>(gray.height()), 0.0);
  windows.forEachRowParallel([&](const int y, auto&& visitRow) {
    const uint8_t* const line = baseBits + static_cast<qsizetype>(y) * stride;
    double localMax = 0.0;
    visitRow([&](const int x, const double mean) { localMax = std::max(localMax, contrast(line[x], mean)); });
    rowMax[static_cast<size_t>(y)] = localMax;
  });
  double maxDeviation = 0.0;
  for (const double value : rowMax) {
    maxDeviation = std::max(maxDeviation, value);
  }
  if (maxDeviation == 0.0) {
    maxDeviation = 1.0;
  }

  const double frac_d = delta / 128.0;
  return thresholdWindows(gray, windows, [=](uint8_t pixel, double mean) {
    const double frac_sn = contrast(pixel, mean) / maxDeviation;
    const double threshold = (mean - minGrayLevel) * (1.0 - k * 0.5 * (1.0 - (frac_sn + frac_d))) + minGrayLevel;
    return belowThreshold(pixel, threshold, lowerBound, upperBound);
  });
}  // binarizeFox

/*
 * window = mean * (1 - k * md / kd), k = 1.0
 * where:
 * md = (mean + 1) / (meanFull + deviation + 1)
 * kd = 1 + kdm * kds
 * kdm = (2 * meanFull + 1) / (deviation + 1)
 * deviationD = deviationMax - deviationMin
 * kds = (deviation - deviationMin) / deviationD if deviationD > 0, 1 if other
 * modification by zvezdochiot:
 * md = (mean + 1 - delta) / (meanFull + deviation + 1), delta = 0
 */
BinaryImage binarizeWindow(const QImage& src,
                           const QSize windowSize,
                           const unsigned char lowerBound,
                           const unsigned char upperBound,
                           const double k,
                           const double delta) {
  const QImage gray = prepareGray(src, windowSize, "binarizeWindow");
  if (gray.isNull()) {
    return BinaryImage();
  }
  const int w = gray.width();
  const int h = gray.height();

  const auto windows = localStats<GrayWindowDeviations>(gray, windowSize);

  const int64_t areaFull = static_cast<int64_t>(w) * h;
  if (areaFull <= 0) {
    return BinaryImage();  // no pixels to average, same result as for a null image
  }
  // The sum of the whole image can exceed 32 bits above about 16.8 million pixels;
  // GrayLevelSums accumulates it in uint64_t during the integral-image pass.
  const uint64_t sumFull = windows.totalGraySum();
  // The threshold uses the truncated whole-image mean.
  const uint64_t truncatedMean = sumFull / static_cast<uint64_t>(areaFull);
  const double meanFull = static_cast<double>(truncatedMean);
  double deviationMax = 0.0;
  double deviationMin = 256.0;
  const double coefw = k * 3.0;  // translate from Wolf to Window coef.

  std::vector<double> rowMin(static_cast<size_t>(h), 256.0);
  std::vector<double> rowMax(static_cast<size_t>(h), 0.0);
  windows.forEachRowParallel([&](const int y, auto&& visitRow) {
    double localMax = 0.0;
    double localMin = 256.0;
    visitRow([&](const int /*x*/, const double /*mean*/, const double deviation) {
      localMax = (deviation > localMax) ? deviation : localMax;
      localMin = (deviation < localMin) ? deviation : localMin;
    });
    rowMax[static_cast<size_t>(y)] = localMax;
    rowMin[static_cast<size_t>(y)] = localMin;
  });
  for (int y = 0; y < h; ++y) {
    const double localMax = rowMax[static_cast<size_t>(y)];
    const double localMin = rowMin[static_cast<size_t>(y)];
    deviationMax = (localMax > deviationMax) ? localMax : deviationMax;
    deviationMin = (localMin < deviationMin) ? localMin : deviationMin;
  }

  const double deviationD = deviationMax - deviationMin;

  return thresholdWindows(gray, windows, [=](uint8_t pixel, double mean, double deviation) {
    const double md = (mean + 1.0 - delta) / (meanFull + deviation + 1.0);
    const double kdm = (meanFull + meanFull + 1.0) / (deviation + 1.0);
    const double kds = deviationD > 0.0 ? (deviation - deviationMin) / deviationD : 1.0;
    const double threshold = mean * (1.0 - coefw * md / (1.0 + kdm * kds));
    return belowThreshold(pixel, threshold, lowerBound, upperBound);
  });
}  // binarizeWindow

/*
 * bradlay = mean * (1 - k) + delta, k = 0.34, delta = 0
 */
BinaryImage binarizeBradley(const QImage& src, const QSize windowSize, const double k, const double delta) {
  const QImage gray = prepareGray(src, windowSize, "binarizeBradley");
  if (gray.isNull()) {
    return BinaryImage();
  }
  const auto windows = localStats<GrayWindowMeans>(gray, windowSize);
  return thresholdWindows(
      gray, windows, [=](uint8_t pixel, double mean) { return pixel < (k < 1.0 ? mean * (1.0 - k) : 0.0) + delta; });
}  // binarizeBradley

/*
 * grad = mean * k + meanG * (1.0 - k), meanG = mean(I * G) / mean(G), G = |I - mean|, k = 0.75
 * modification by zvezdochiot:
 * mean = mean + delta, delta = 0
 */
BinaryImage binarizeGrad(const QImage& src,
                         const QSize windowSize,
                         const unsigned char lowerBound,
                         const unsigned char upperBound,
                         const double k,
                         const double delta) {
  const QImage gray = prepareGray(src, windowSize, "binarizeGrad");
  if (gray.isNull()) {
    return BinaryImage();
  }
  QImage gmean(gray.size(), QImage::Format_Indexed8);
  if (gmean.isNull()) {
    return BinaryImage();
  }
  const qsizetype grayBpl = gray.bytesPerLine();
  const qsizetype gmeanBpl = gmean.bytesPerLine();
  const uint8_t* const grayBase = gray.constBits();
  uint8_t* const gmeanBase = gmean.bits();
  double sumG = 0.0, sumGI = 0.0;
  {
    // Accumulate gradients per row in parallel, then sum row totals sequentially to preserve exact rounding.
    const auto windows = localStats<GrayWindowMeans>(gray, windowSize);
    const int height = gray.height();
    std::vector<double> rowG(static_cast<size_t>(height), 0.0);
    std::vector<double> rowGI(static_cast<size_t>(height), 0.0);
    windows.forEachRowParallel([&](const int y, auto&& visitRow) {
      const uint8_t* const grayLine = grayBase + static_cast<qsizetype>(y) * grayBpl;
      uint8_t* const gmeanLine = gmeanBase + static_cast<qsizetype>(y) * gmeanBpl;
      double localG = 0.0;
      double localGI = 0.0;
      visitRow([&](const int x, const double windowMean) {
        const double mean = windowMean + 0.5 + delta;
        gmeanLine[x] = static_cast<uint8_t>(mean < 0.0 ? 0.0 : mean < 255.0 ? mean : 255.0);
        const int gradient = std::abs(int(gmeanLine[x]) - grayLine[x]);
        localG += gradient;
        localGI += gradient * grayLine[x];
      });
      rowG[static_cast<size_t>(y)] = localG;
      rowGI[static_cast<size_t>(y)] = localGI;
    });
    for (int y = 0; y < height; ++y) {
      sumG += rowG[static_cast<size_t>(y)];
      sumGI += rowGI[static_cast<size_t>(y)];
    }
  }
  const double meanGrad = (sumG > 0.0 ? sumGI / sumG : 127.5) * (1.0 - k);
  const uint8_t* means = gmean.constBits();
  return binarizeRows(gray, [=](uint8_t pixel, int x, int y) {
    const double threshold = meanGrad + means[static_cast<size_t>(y) * gmeanBpl + x] * k;
    return belowThreshold(pixel, threshold, lowerBound, upperBound);
  });
}  // binarizeGrad

namespace {
inline uint8_t evalEdgeDivPixel(const uint8_t srcPixel,
                                const double mean,
                                const double kep,
                                const double oneMinusKep,
                                const double kbd,
                                const double oneMinusKbd) {
  const double origin = srcPixel;
  double retval = origin;
  if (kep > 0.0) {
    const double edge = (retval + 1.0) / (mean + 1.0) - 0.5;
    const double edgeplus = origin * edge;
    retval = kep * edgeplus + oneMinusKep * origin;
  }
  if (kbd > 0.0) {
    if (retval == -1.0) {
      retval = origin;
    } else {
      const double edgeinv = (mean + 1.0) / (retval + 1.0) - 0.5;
      const double edgenorm = kbd * edgeinv + oneMinusKbd;
      retval = (edgenorm > 0.0) ? (origin / edgenorm) : origin;
    }
  }
  retval = (retval < 0.0) ? 0.0 : (retval < 255.0) ? retval : 255.0;
  return static_cast<uint8_t>(retval);
}

#if SCANTAILOR_X86_64
inline void evalEdgeDivInteriorSse2(uint8_t* const grayLine,
                                    const uint32_t* const topRow,
                                    const uint32_t* const bottomRow,
                                    int x,
                                    const int xEnd,
                                    const int toLeft,
                                    const int toRight,
                                    const double rArea,
                                    const double kep,
                                    const double oneMinusKep,
                                    const double kbd,
                                    const double oneMinusKbd,
                                    std::array<int, 256>& localHist) {
  const __m128d vArea = _mm_set1_pd(rArea);
  const __m128d vOne = _mm_set1_pd(1.0);
  const __m128d vHalf = _mm_set1_pd(0.5);
  const __m128d vZero = _mm_setzero_pd();
  const __m128d vNegOne = _mm_set1_pd(-1.0);
  const __m128d v255 = _mm_set1_pd(255.0);
  const __m128d vKep = _mm_set1_pd(kep);
  const __m128d vOmKep = _mm_set1_pd(oneMinusKep);
  const __m128d vKbd = _mm_set1_pd(kbd);
  const __m128d vOmKbd = _mm_set1_pd(oneMinusKbd);

  const auto blend = [](const __m128d a, const __m128d b, const __m128d mask) {
    return _mm_or_pd(_mm_and_pd(mask, b), _mm_andnot_pd(mask, a));
  };

  for (; x <= xEnd - 2; x += 2) {
    const uint32_t s0 = local_window_detail::rowWindowSum(topRow, bottomRow, x - toLeft, x + toRight);
    const uint32_t s1 = local_window_detail::rowWindowSum(topRow, bottomRow, x + 1 - toLeft, x + 1 + toRight);
    const __m128d mean = _mm_mul_pd(_mm_setr_pd(static_cast<double>(s0), static_cast<double>(s1)), vArea);
    const __m128d origin = _mm_setr_pd(static_cast<double>(grayLine[x]), static_cast<double>(grayLine[x + 1]));
    const __m128d meanPlus1 = _mm_add_pd(mean, vOne);

    const __m128d edge = _mm_sub_pd(_mm_div_pd(_mm_add_pd(origin, vOne), meanPlus1), vHalf);
    const __m128d edgeplus = _mm_mul_pd(origin, edge);
    __m128d retval = _mm_add_pd(_mm_mul_pd(vKep, edgeplus), _mm_mul_pd(vOmKep, origin));

    const __m128d isNegOne = _mm_cmpeq_pd(retval, vNegOne);
    const __m128d edgeinv = _mm_sub_pd(_mm_div_pd(meanPlus1, _mm_add_pd(retval, vOne)), vHalf);
    const __m128d edgenorm = _mm_add_pd(_mm_mul_pd(vKbd, edgeinv), vOmKbd);
    const __m128d posMask = _mm_cmpgt_pd(edgenorm, vZero);
    const __m128d bdVal = blend(origin, _mm_div_pd(origin, edgenorm), posMask);
    retval = blend(bdVal, origin, isNegOne);

    retval = blend(vZero, retval, _mm_cmpge_pd(retval, vZero));
    retval = blend(v255, retval, _mm_cmplt_pd(retval, v255));
    alignas(16) int32_t out[2];
    _mm_storel_epi64(reinterpret_cast<__m128i*>(out), _mm_cvttpd_epi32(retval));
    const auto b0 = static_cast<uint8_t>(out[0]);
    const auto b1 = static_cast<uint8_t>(out[1]);
    grayLine[x] = b0;
    grayLine[x + 1] = b1;
    ++localHist[b0];
    ++localHist[b1];
  }
  for (; x < xEnd; ++x) {
    const uint32_t sum = local_window_detail::rowWindowSum(topRow, bottomRow, x - toLeft, x + toRight);
    const uint8_t b
        = evalEdgeDivPixel(grayLine[x], static_cast<double>(sum) * rArea, kep, oneMinusKep, kbd, oneMinusKbd);
    grayLine[x] = b;
    ++localHist[b];
  }
}

SCANTAILOR_NOINLINE SCANTAILOR_TARGET_AVX2 void evalEdgeDivInteriorAvx2(uint8_t* const grayLine,
                                                                        const uint32_t* const topRow,
                                                                        const uint32_t* const bottomRow,
                                                                        int x,
                                                                        const int xEnd,
                                                                        const int toLeft,
                                                                        const int toRight,
                                                                        const double rArea,
                                                                        const double kep,
                                                                        const double oneMinusKep,
                                                                        const double kbd,
                                                                        const double oneMinusKbd,
                                                                        std::array<int, 256>& localHist) {
  const __m256d vArea = _mm256_set1_pd(rArea);
  const __m256d vOne = _mm256_set1_pd(1.0);
  const __m256d vHalf = _mm256_set1_pd(0.5);
  const __m256d vZero = _mm256_setzero_pd();
  const __m256d vNegOne = _mm256_set1_pd(-1.0);
  const __m256d v255 = _mm256_set1_pd(255.0);
  const __m256d vKep = _mm256_set1_pd(kep);
  const __m256d vOmKep = _mm256_set1_pd(oneMinusKep);
  const __m256d vKbd = _mm256_set1_pd(kbd);
  const __m256d vOmKbd = _mm256_set1_pd(oneMinusKbd);

  for (; x <= xEnd - 4; x += 4) {
    const int l = x - toLeft;
    const int r = x + toRight;
    const __m128i br = _mm_loadu_si128(reinterpret_cast<const __m128i*>(bottomRow + r));
    const __m128i tr = _mm_loadu_si128(reinterpret_cast<const __m128i*>(topRow + r));
    const __m128i tl = _mm_loadu_si128(reinterpret_cast<const __m128i*>(topRow + l));
    const __m128i bl = _mm_loadu_si128(reinterpret_cast<const __m128i*>(bottomRow + l));
    // Caller guarantees window sum <= INT32_MAX, so unsigned wrap-around matches exact signed values.
    const __m128i sum32 = _mm_sub_epi32(_mm_add_epi32(_mm_sub_epi32(br, tr), tl), bl);
    const __m256d mean = _mm256_mul_pd(_mm256_cvtepi32_pd(sum32), vArea);

    int32_t rawPx = 0;
    std::memcpy(&rawPx, grayLine + x, sizeof(rawPx));
    const __m256d origin = _mm256_cvtepi32_pd(_mm_cvtepu8_epi32(_mm_cvtsi32_si128(rawPx)));
    const __m256d meanPlus1 = _mm256_add_pd(mean, vOne);

    const __m256d edge = _mm256_sub_pd(_mm256_div_pd(_mm256_add_pd(origin, vOne), meanPlus1), vHalf);
    const __m256d edgeplus = _mm256_mul_pd(origin, edge);
    __m256d retval = _mm256_add_pd(_mm256_mul_pd(vKep, edgeplus), _mm256_mul_pd(vOmKep, origin));

    const __m256d isNegOne = _mm256_cmp_pd(retval, vNegOne, _CMP_EQ_OQ);
    const __m256d edgeinv = _mm256_sub_pd(_mm256_div_pd(meanPlus1, _mm256_add_pd(retval, vOne)), vHalf);
    const __m256d edgenorm = _mm256_add_pd(_mm256_mul_pd(vKbd, edgeinv), vOmKbd);
    const __m256d posMask = _mm256_cmp_pd(edgenorm, vZero, _CMP_GT_OQ);
    const __m256d bdVal = _mm256_blendv_pd(origin, _mm256_div_pd(origin, edgenorm), posMask);
    retval = _mm256_blendv_pd(bdVal, origin, isNegOne);

    retval = _mm256_blendv_pd(vZero, retval, _mm256_cmp_pd(retval, vZero, _CMP_GE_OQ));
    retval = _mm256_blendv_pd(v255, retval, _mm256_cmp_pd(retval, v255, _CMP_LT_OQ));

    alignas(16) int32_t out[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(out), _mm256_cvttpd_epi32(retval));
    const auto b0 = static_cast<uint8_t>(out[0]);
    const auto b1 = static_cast<uint8_t>(out[1]);
    const auto b2 = static_cast<uint8_t>(out[2]);
    const auto b3 = static_cast<uint8_t>(out[3]);
    grayLine[x] = b0;
    grayLine[x + 1] = b1;
    grayLine[x + 2] = b2;
    grayLine[x + 3] = b3;
    ++localHist[b0];
    ++localHist[b1];
    ++localHist[b2];
    ++localHist[b3];
  }
  for (; x < xEnd; ++x) {
    const uint32_t sum = local_window_detail::rowWindowSum(topRow, bottomRow, x - toLeft, x + toRight);
    const uint8_t b
        = evalEdgeDivPixel(grayLine[x], static_cast<double>(sum) * rArea, kep, oneMinusKep, kbd, oneMinusKbd);
    grayLine[x] = b;
    ++localHist[b];
  }
}
#endif
}  // namespace

/*
 * edgediv == EdgeDiv image prefilter before the Otsu threshold
 */
BinaryImage binarizeEdgeDiv(const QImage& src,
                            const QSize windowSize,
                            const double kep,
                            const double kbd,
                            const double delta) {
  QImage gray = prepareGray(src, windowSize, "binarizeEdgeDiv");
  if (gray.isNull()) {
    return BinaryImage();
  }
  // bits() may make a copy of the pixels with another line length, so it goes first.
  uint8_t* const grayBase = gray.bits();
  const qsizetype grayBpl = gray.bytesPerLine();

  // The window sums come from the original image; the loop below replaces its pixels one by one.
  const auto windows = localStats<GrayWindowMeans>(gray, windowSize);
  const double oneMinusKep = 1.0 - kep;
  const double oneMinusKbd = 1.0 - kbd;
  const LocalWindow& win = windows.window();
  const int width = windows.width();
  const int height = windows.height();
  const int toLeft = win.toLeft();
  const int toRight = win.toRight();
  const int leftEnd = std::min(width, toLeft);
  const int rightBegin = std::clamp(width - toRight + 1, leftEnd, width);
#if SCANTAILOR_X86_64
  const bool useAvx2 = hasAvx2();
  const bool canUseSimd = (kep > 0.0) && (kbd > 0.0)
                          && (static_cast<uint64_t>(255) * static_cast<uint64_t>(win.largestArea(width, height))
                              <= static_cast<uint64_t>(std::numeric_limits<int32_t>::max()));
#endif

  GrayscaleHistogram hist;
  std::mutex histMutex;
  windows.forEachRowRangeParallel([&](const int yBegin, const int yEnd, const auto& sums) {
    using SumT = std::remove_cv_t<std::remove_reference_t<decltype(*sums.row(0))>>;
    std::array<int, 256> localHist{};
    for (int y = yBegin; y < yEnd; ++y) {
      uint8_t* const grayLine = grayBase + static_cast<qsizetype>(y) * grayBpl;
      const int top = win.top(y);
      const int bottom = win.bottom(y, height);
      const int rowHeight = bottom - top;
      const SumT* const topRow = sums.row(top);
      const SumT* const bottomRow = sums.row(bottom);

      for (int x = 0; x < leftEnd; ++x) {
        const int right = std::min(width, x + toRight);
        const double rArea = 1.0 / (rowHeight * right);
        const double mean = static_cast<double>(local_window_detail::rowWindowSum(topRow, bottomRow, 0, right)) * rArea;
        const uint8_t b = evalEdgeDivPixel(grayLine[x], mean, kep, oneMinusKep, kbd, oneMinusKbd);
        grayLine[x] = b;
        ++localHist[b];
      }

      if (leftEnd < rightBegin) {
        const double rArea = 1.0 / (rowHeight * (toLeft + toRight));
        bool handled = false;
#if SCANTAILOR_X86_64
        if constexpr (std::is_same_v<SumT, uint32_t>) {
          if (canUseSimd) {
            if (useAvx2) {
              evalEdgeDivInteriorAvx2(grayLine, topRow, bottomRow, leftEnd, rightBegin, toLeft, toRight, rArea, kep,
                                      oneMinusKep, kbd, oneMinusKbd, localHist);
            } else {
              evalEdgeDivInteriorSse2(grayLine, topRow, bottomRow, leftEnd, rightBegin, toLeft, toRight, rArea, kep,
                                      oneMinusKep, kbd, oneMinusKbd, localHist);
            }
            handled = true;
          }
        }
#endif
        if (!handled) {
          for (int x = leftEnd; x < rightBegin; ++x) {
            const double mean
                = static_cast<double>(local_window_detail::rowWindowSum(topRow, bottomRow, x - toLeft, x + toRight))
                  * rArea;
            const uint8_t b = evalEdgeDivPixel(grayLine[x], mean, kep, oneMinusKep, kbd, oneMinusKbd);
            grayLine[x] = b;
            ++localHist[b];
          }
        }
      }

      for (int x = rightBegin; x < width; ++x) {
        const int left = x - toLeft;
        const double rArea = 1.0 / (rowHeight * (width - left));
        const double mean
            = static_cast<double>(local_window_detail::rowWindowSum(topRow, bottomRow, left, width)) * rArea;
        const uint8_t b = evalEdgeDivPixel(grayLine[x], mean, kep, oneMinusKep, kbd, oneMinusKbd);
        grayLine[x] = b;
        ++localHist[b];
      }
    }

    const std::lock_guard<std::mutex> lock(histMutex);
    for (int i = 0; i < 256; ++i) {
      hist[i] += localHist[i];
    }
  });
  return BinaryImage(gray, static_cast<int>(BinaryThreshold::otsuThreshold(hist) + delta));
}  // binarizeEdgeDiv

BinaryImage peakThreshold(const QImage& image) {
  return BinaryImage(image, BinaryThreshold::peakThreshold(image));
}
}  // namespace imageproc
