// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Binarize.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "BinarizeRows.h"
#include "Grayscale.h"
#include "LocalWindow.h"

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

  windows.forEachRowParallel([&](const int y, auto&& visitRow) {
    uint8_t* const grayLine = grayBase + static_cast<qsizetype>(y) * grayBpl;
    visitRow([&](const int x, const double mean) {
      const double origin = grayLine[x];
      double retval = origin;
      if (kep > 0.0) {
        // EdgePlus
        // edge = I / blur (shift = -0.5) {0.0 .. >1.0}, mean value = 0.5
        const double edge = (retval + 1) / (mean + 1) - 0.5;
        // edgeplus = I * edge, mean value = 0.5 * mean(I)
        const double edgeplus = origin * edge;
        // return k * edgeplus + (1 - k) * I
        retval = kep * edgeplus + (1.0 - kep) * origin;
      }
      if (kbd > 0.0) {
        if (retval == -1.0) {
          retval = origin;
        } else {
          // BlurDiv
          // edge = blur / I (shift = -0.5) {0.0 .. >1.0}, mean value = 0.5
          const double edgeinv = (mean + 1) / (retval + 1) - 0.5;
          // edgenorm = edge * k + max * (1 - k), mean value = {0.5 .. 1.0} * mean(I)
          const double edgenorm = kbd * edgeinv + (1.0 - kbd);
          // return I / edgenorm
          retval = (edgenorm > 0.0) ? (origin / edgenorm) : origin;
        }
      }
      // trim value {0..255}
      retval = (retval < 0.0) ? 0.0 : (retval < 255.0) ? retval : 255.0;
      grayLine[x] = static_cast<uint8_t>(retval);
    });
  });
  return BinaryImage(gray, static_cast<int>(BinaryThreshold::otsuThreshold(gray) + delta));
}  // binarizeEdgeDiv

BinaryImage peakThreshold(const QImage& image) {
  return BinaryImage(image, BinaryThreshold::peakThreshold(image));
}
}  // namespace imageproc
