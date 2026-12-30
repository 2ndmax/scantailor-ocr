// Copyright (C) 2015  Joseph Artsimovich <joseph.artsimovich@gmail.com>
// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// The binarization methods Gatos, Nick, Singh, Robust and MultiScale, taken over from ScanTailor
// Experimental (https://github.com/ImageProcessing-ElectronicPublications/scantailor-experimental,
// imageproc/Binarize.cpp and imageproc/GrayImage.cpp, commit 80e1c57). The functions in
// this file preserve the original formulas and their intermediate rounding.
// Fixes: Singh's mean window was one column too narrow, Robust turned pixels
// lighter than twice their mean black (grayRobustInPlace), and the iteration of
// biModalThreshold has a cap.

#include "ExperimentalBinarization.h"

#include <QRect>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "BinarizeRows.h"
#include "GaussBlur.h"
#include "GrayImage.h"
#include "IntegralImage.h"
#include "LocalWindow.h"

namespace imageproc {
namespace {
// Experimental methods use a symmetric radius, even for an even UI window size.
int radiusOf(int size) {
  return std::max(1, size / 2);
}

// Keep the byte conversion separate from bit packing: this lets the compiler
// optimize the two loops independently. Unordered thresholds still map to 255.
uint8_t thresholdByte(double value) {
  return static_cast<uint8_t>(value < 0.0 ? 0.0 : value < 255.0 ? value : 255.0);
}

template <typename Windows, typename Formula>
GrayImage windowMap(const GrayImage& src, int radius, Formula formula) {
  if (src.isNull() || radius <= 0) {
    return src;
  }
  GrayImage map(src.size());
  uint8_t* const outputBase = map.data();
  const int stride = map.stride();
  const Windows windows(src.data(), src.stride(), src.width(), src.height(), LocalWindow::ofRadius(radius));
  windows.forEachRowParallel([&](const int y, auto&& visitRow) {
    uint8_t* const output = outputBase + static_cast<size_t>(y) * static_cast<size_t>(stride);
    visitRow([&](const int x, auto... stats) { output[x] = thresholdByte(formula(stats...)); });
  });
  return map;
}

// Robust uses the complete image and all 256 gray levels.
int biModalThreshold(const GrayImage& src, int delta) {
  uint64_t histogram[256] = {};
  const uint8_t* line = src.data();
  const int width = src.width();
  const int height = src.height();
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      ++histogram[line[x]];
    }
    line += src.stride();
  }

  int low = 0, high = 255;
  while (low < 255 && !histogram[low]) {
    ++low;
  }
  while (high > 0 && !histogram[high]) {
    --high;
  }
  // The two class means use seven fractional bits and the threshold uses eight.
  const int dark = low << 7;
  const int light = (high + 1) << 7;
  const int weight = 256 + 2 * std::clamp(delta, -128, 128);
  unsigned threshold = (weight * light + (512 - weight) * dark) >> 8;
  // Integer rounding can cause oscillation between two thresholds.
  for (int iteration = 0; iteration < 256; ++iteration) {
    uint64_t darkCount = 0, lightCount = 0, darkSum = 0, lightSum = 0;
    for (unsigned i = 0; i < 256; ++i) {
      if ((i << 8) < threshold) {
        darkCount += histogram[i];
        darkSum += histogram[i] * i;
      } else {
        lightCount += histogram[i];
        lightSum += histogram[i] * i;
      }
    }
    const uint64_t a = darkCount ? (darkSum << 7) / darkCount : dark;
    const uint64_t b = lightCount ? (lightSum << 7) / lightCount : light;
    const unsigned next = static_cast<unsigned>((weight * b + (512 - weight) * a + 127) >> 8);
    if (next == threshold) {
      break;
    }
    threshold = next;
  }
  return (threshold + 127) >> 8;
}

void grayBGtoMap(GrayImage const& src, GrayImage& background, float const q, float const p) {
  if (src.isNull() || background.isNull()) {
    return;
  }

  int const w = src.width();
  int const h = src.height();

  if ((w != background.width()) || (h != background.height())) {
    return;
  }
  unsigned char const* src_line = src.data();
  int const src_stride = src.stride();
  unsigned char* background_line = background.data();
  int const background_stride = background.stride();
  int const hist_size = 256;
  unsigned char histogram[hist_size] = {0};

  // sum(background - original) for foreground pixels (background > original).
  uint64_t sum_diff = 0;
  // sum(background) for background pixels (background <= original).
  uint64_t sum_bg = 0;
  uint64_t sum_contour = 0;
  uint64_t src_size = static_cast<uint64_t>(w) * static_cast<uint64_t>(h);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      int const im = src_line[x];
      int const bg = background_line[x];
      if (im < bg) {
        sum_diff += (bg - im);
        sum_contour++;
      } else {
        sum_bg += bg;
      }
    }
    src_line += src_stride;
    background_line += background_stride;
  }

  if ((sum_contour == 0) || (sum_contour == src_size)) {
    return;
  }

  float const d = static_cast<float>(sum_diff) / static_cast<float>(sum_contour);
  float const b = static_cast<float>(sum_bg) / static_cast<float>(src_size - sum_contour);

  float const qd = q * d;
  float const threshold_scale = qd * p;
  float const threshold_bias = qd * (1.0f - p);

  for (int k = 0; k < hist_size; k++) {
    float const bgf = ((float) k + 1.0f) / (b + 1.0f);
    float const tk = 1.0f / (1.0f + expf(-8.0f * bgf + 6.0f));
    int const threshold = static_cast<int>(threshold_scale * tk + threshold_bias + 0.5f);
    int bgn = k - threshold;
    bgn = (bgn < 0) ? 0 : ((bgn < 255) ? bgn : 255);
    histogram[k] = (unsigned char) bgn;
  }

  background_line = background.data();
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      unsigned char const bg = background_line[x];
      unsigned char const bgn = histogram[bg];
      background_line[x] = bgn;
    }
    background_line += background_stride;
  }
}

struct MScaleSchedule {
  unsigned int levels;
  unsigned int initialBlockSize;
};

MScaleSchedule computeMScaleSchedule(int const width, int const height, int const radius) {
  unsigned int const whcp = (height + width) >> 1;
  unsigned int blockSize = 1;
  unsigned int levels = 0;
  while (blockSize < whcp) {
    ++levels;
    blockSize <<= 1;
  }
  blockSize >>= 1;
  unsigned int rsz = 1;
  while ((static_cast<int>(rsz) < radius) && (levels > 1)) {
    --levels;
    rsz <<= 1;
  }
  return {levels, blockSize};
}

struct MScaleWeights {
  float prevWeight;
  float blockWeight;
};

MScaleWeights computeMScaleWeights(float const coef) {
  if (coef < 0.0f) {
    float const sensitivity = -coef;
    float const sensdiv = sensitivity + 1.0f;
    return {sensitivity / sensdiv, 1.0f / sensdiv};
  }
  float const sensitivity = coef;
  float const sensdiv = sensitivity + 1.0f;
  return {1.0f / sensdiv, sensitivity / sensdiv};
}

struct GrayMinMax {
  unsigned int minVal;
  unsigned int maxVal;
};

GrayMinMax findGrayMinMax(uint8_t const* const data,
                          int const stride,
                          int const x0,
                          int const y0,
                          int const x1,
                          int const y1) {
  uint8_t const* line = data + static_cast<size_t>(y0) * stride;
  unsigned int minVal = line[x0];
  unsigned int maxVal = minVal;
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      unsigned int const px = line[x];
      if (px < minVal) {
        minVal = px;
      }
      if (px > maxVal) {
        maxVal = px;
      }
    }
    line += stride;
  }
  return {minVal, maxVal};
}

void blendMScaleBlockInPlace(uint8_t* const grayData,
                             int const grayStride,
                             int const x0,
                             int const y0,
                             int const x1,
                             int const y1,
                             float const prevWeight,
                             float const scaledMidrange) {
  uint8_t* line = grayData + static_cast<size_t>(y0) * grayStride;
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      float imt = line[x];
      imt *= prevWeight;
      imt += scaledMidrange;
      imt += 0.5f;
      imt = (imt < 0.0f) ? 0.0f : ((imt < 255.0f) ? imt : 255.0f);
      line[x] = static_cast<uint8_t>(imt);
    }
    line += grayStride;
  }
}

void applyMScaleLevel(GrayImage const& src,
                      GrayImage& gray,
                      unsigned int const blockSize,
                      MScaleWeights const& weights) {
  constexpr float kOverlap = 1.5f;
  int const w = src.width();
  int const h = src.height();
  int const srcStride = src.stride();
  int const grayStride = gray.stride();
  uint8_t const* const srcData = src.data();
  uint8_t* const grayData = gray.data();

  unsigned int const cnth = (h + blockSize - 1) / blockSize;
  unsigned int const cntw = (w + blockSize - 1) / blockSize;
  unsigned int const maskover = static_cast<unsigned int>(kOverlap * static_cast<float>(blockSize));

  // Blocks overlap by 50% and update gray in-place in row-major order, matching
  // ScanTailor Experimental so overlap strips blend sequentially across neighbors.
  for (unsigned int i = 0; i < cnth; ++i) {
    int const y0 = static_cast<int>(i * blockSize);
    int const y1 = std::min(h, static_cast<int>(y0 + maskover));
    for (unsigned int j = 0; j < cntw; ++j) {
      int const x0 = static_cast<int>(j * blockSize);
      int const x1 = std::min(w, static_cast<int>(x0 + maskover));

      GrayMinMax const range = findGrayMinMax(srcData, srcStride, x0, y0, x1, y1);
      float scaledMidrange = static_cast<float>(range.maxVal + range.minVal);
      scaledMidrange *= 0.5f;
      scaledMidrange *= weights.blockWeight;
      blendMScaleBlockInPlace(grayData, grayStride, x0, y0, x1, y1, weights.prevWeight, scaledMidrange);
    }
  }
}

GrayImage grayMScaleMap(GrayImage const& src, int const radius, float const coef) {
  if (src.isNull()) {
    return GrayImage();
  }
  GrayImage gray = GrayImage(src);
  if (gray.isNull()) {
    return GrayImage();
  }
  if (radius < 1) {
    return gray;
  }

  int const w = src.width();
  int const h = src.height();
  MScaleSchedule const schedule = computeMScaleSchedule(w, h, radius);

  GrayMinMax const globalRange = findGrayMinMax(gray.data(), gray.stride(), 0, 0, w, h);
  float initMean = static_cast<float>(globalRange.maxVal + globalRange.minVal);
  initMean *= 0.5f;
  initMean += 0.5f;
  gray.fill(static_cast<uint8_t>(static_cast<unsigned int>(initMean)));

  MScaleWeights const weights = computeMScaleWeights(coef);
  unsigned int blockSize = schedule.initialBlockSize;
  for (unsigned int l = 0; l < schedule.levels; ++l) {
    applyMScaleLevel(src, gray, blockSize, weights);
    blockSize >>= 1;
  }

  return gray;
}  // grayMScaleMap

void grayWienerInPlace(GrayImage& src, int const radius, float const noise_sigma) {
  if (src.isNull()) {
    return;
  }

  if ((radius > 0) && (noise_sigma > 0.0f)) {
    int const w = src.width();
    int const h = src.height();
    float const noise_variance = noise_sigma * noise_sigma;

    unsigned char* src_line = src.data();
    int const src_stride = src.stride();

    const auto sigma = static_cast<float>(radius);
    GrayImage gmean = gaussBlur(src, sigma, sigma);
    if (gmean.isNull()) {
      return;
    }

    unsigned char* gmean_line = gmean.data();
    int const gmean_stride = gmean.stride();

    GrayImage gdeviation
        = windowMap<GrayWindowDeviations>(src, radius, [](double, double deviation) { return deviation + 0.5; });
    if (gdeviation.isNull()) {
      return;
    }

    unsigned char* gdeviation_line = gdeviation.data();
    int const gdeviation_stride = gdeviation.stride();

    for (int y = 0; y < h; y++) {
      for (int x = 0; x < w; x++) {
        float const mean = gmean_line[x];
        float const deviation = gdeviation_line[x];
        float const variance = deviation * deviation;

        float const src_pixel = (float) src_line[x];
        float const delta_pixel = src_pixel - mean;
        float const delta_variance = variance - noise_variance;
        float dst_pixel = mean;
        if (delta_variance > 0.0f) {
          dst_pixel += delta_pixel * delta_variance / variance;
        }
        int val = (int) (dst_pixel + 0.5f);
        val = (val < 0) ? 0 : (val < 255) ? val : 255;
        src_line[x] = (unsigned char) val;
      }
      src_line += src_stride;
      gmean_line += gmean_stride;
      gdeviation_line += gdeviation_stride;
    }
  }
}  // grayWienerInPlace

void grayRobustInPlace(GrayImage& src, int const radius, float const coef) {
  if (src.isNull()) {
    return;
  }

  if ((radius > 0) && (coef != 0.0f)) {
    int const w = src.width();
    int const h = src.height();
    unsigned char* src_line = src.data();
    int const src_stride = src.stride();

    const auto sigma = static_cast<float>(radius);
    GrayImage gmean = gaussBlur(src, sigma, sigma);
    if (gmean.isNull()) {
      return;
    }
    unsigned char* gmean_line = gmean.data();
    int const gmean_stride = gmean.stride();

    for (int y = 0; y < h; y++) {
      for (int x = 0; x < w; x++) {
        float const origin = src_line[x];
        float const mean = gmean_line[x];
        float const sc = mean - origin;
        if (mean + sc <= 0.0f) {
          // At twice the mean the formula below has a pole, beyond it it turns light pixels black,
          // and a black area (origin = mean = 0) gives 0/0. Such pixels are white, the value
          // the formula approaches just below the pole.
          src_line[x] = 255;
          continue;
        }
        float const robust = 255.0f - (mean + 255.0f) * sc / (mean + sc);
        float retval = coef * robust + (1.0f - coef) * origin + 0.5f;
        retval = (retval < 0.0f) ? 0.0f : (retval < 255.0f) ? retval : 255.0f;
        src_line[x] = (unsigned char) retval;
      }
      src_line += src_stride;
      gmean_line += gmean_stride;
    }
  }
}  // grayRobustInPlace

BinaryImage binarizeFromMap(const GrayImage& src, const GrayImage& threshold, int delta) {
  if (src.isNull() || src.size() != threshold.size()) {
    return BinaryImage();
  }
  const uint8_t* map = threshold.data();
  const int stride = threshold.stride();
  return binarizeRows(src.toQImage(), [=](uint8_t pixel, int x, int y) {
    return pixel < map[static_cast<size_t>(y) * stride + x] + delta;
  });
}

/**
 * The most background pixels a window of binarizeGatosBG() can sum up. A window only grows while it holds no
 * background at all, so these are the pixels of the first window or of the last ring added to it. A ring reaches
 * at most (ws + 1) / 2 pixels into the image from each of the four sides of the window.
 */
int64_t mostBackgroundPixelsInGatosWindow(int const w, int const h, int const ws) {
  int64_t const firstWindow = int64_t(ws) * ws;
  int64_t const lastRing = (int64_t(w) + h) * (int64_t(ws) + 1);
  return std::min(int64_t(w) * h, std::max(firstWindow, lastRing));
}

template <typename GraySum>
GrayImage gatosBackgroundOf(GrayImage const& gray, BinaryImage const& niblack, unsigned int const ws);

GrayImage binarizeGatosBG(GrayImage const& src, BinaryImage const& niblack, int const radius) {
  GrayImage gray = GrayImage(src);
  if (gray.isNull() || niblack.isNull()) {
    return GrayImage();
  }
  if (radius < 1) {
    return gray;
  }

  int const w = src.width();
  int const h = src.height();
  unsigned int const ws = radius + radius + 1;

  if ((w != niblack.width()) || (h != niblack.height())) {
    return gray;
  }

  // 64 bits would double the memory taken, so they are used only where the sum of a window may need them.
  return (mostBackgroundPixelsInGatosWindow(w, h, ws) > MAX_AREA_FOR_32_BITS)
             ? gatosBackgroundOf<uint64_t>(gray, niblack, ws)
             : gatosBackgroundOf<uint32_t>(gray, niblack, ws);
}

template <typename GraySum>
GrayImage gatosBackgroundOf(GrayImage const& gray, BinaryImage const& niblack, unsigned int const ws) {
  int const w = gray.width();
  int const h = gray.height();

  IntegralImage<uint32_t> niblack_bg_ii(w, h);
  IntegralImage<GraySum> gray_bg_ii(w, h);

  uint32_t const* niblack_line = niblack.data();
  int const niblack_stride = niblack.wordsPerLine();
  uint8_t const* gray_line = gray.data();
  int const gray_stride = gray.stride();

  for (int y = 0; y < h; y++) {
    niblack_bg_ii.beginRow();
    gray_bg_ii.beginRow();
    for (int x = 0; x < w; x++) {
      // bg: 1, fg: 0
      uint32_t const niblack_inverted_pixel = (~niblack_line[x >> 5] >> (31 - (x & 31))) & uint32_t(1);
      uint32_t const gray_pixel = gray_line[x];
      niblack_bg_ii.push(niblack_inverted_pixel);

      // bg: gray_pixel, fg: 0
      gray_bg_ii.push(gray_pixel & ~(niblack_inverted_pixel - uint32_t(1)));
    }
    gray_line += gray_stride;
    niblack_line += niblack_stride;
  }

  GrayImage background(gray);
  if (background.isNull()) {
    return gray;
  }
  uint8_t* background_line = background.data();
  int const background_stride = background.stride();

  QRect const image_rect(gray.rect());

  niblack_line = niblack.data();
  unsigned int const w2 = w + w;
  unsigned int const h2 = h + h;
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      if (isBlackPixel(niblack_line, x)) {
        uint32_t niblack_sum_bg = 0;
        unsigned int wss = 0;
        QRect window;
        while ((niblack_sum_bg == 0) && ((wss < w2) || (wss < h2))) {
          wss += ws;
          window = QRect(0, 0, wss, wss);
          window.moveCenter(QPoint(x, y));
          window &= image_rect;
          niblack_sum_bg = niblack_bg_ii.sum(window);
        }

        // Foreground pixel. Interpolate from background pixels in window.
        uint32_t bg = background_line[x];
        if (niblack_sum_bg > 0) {
          GraySum const gray_sum_bg = gray_bg_ii.sum(window);
          bg = static_cast<uint32_t>((static_cast<uint64_t>(gray_sum_bg) + (static_cast<uint64_t>(niblack_sum_bg) >> 1))
                                     / static_cast<uint64_t>(niblack_sum_bg));
        }
        background_line[x] = static_cast<uint8_t>(bg);
      }
    }
    background_line += background_stride;
    niblack_line += niblack_stride;
  }

  return background;
}

}  // namespace

BinaryImage binarizeGatos(const GrayImage& src, int windowSize, double k, int delta) {
  if (src.isNull()) {
    return BinaryImage();
  }
  const int radius = radiusOf(windowSize);
  GrayImage wiener(src);
  grayWienerInPlace(wiener, 5, 3.0f);
  const auto niblack = binarizeFromMap(
      wiener,
      windowMap<GrayWindowDeviations>(
          wiener, radius,
          [strength = static_cast<float>(k)](double mean, double deviation) { return mean - strength * deviation; }),
      0);
  GrayImage background = binarizeGatosBG(wiener, niblack, radius);
  constexpr float q = 0.6f;
  grayBGtoMap(wiener, background, q - (1.0f - q) * static_cast<float>(delta) * 0.02f, 0.2f);
  return binarizeFromMap(wiener, background, 0);
}

BinaryImage binarizeNick(const GrayImage& src, int windowSize, double k, int delta) {
  const float strength = static_cast<float>(k);
  const double factor = (50.0 - delta) * 0.01;
  const auto map = windowMap<GrayWindowDeviations>(src, radiusOf(windowSize), [=](double mean, double deviation) {
    // Delta above 50 makes factor negative; flat or low-contrast windows then yield a negative
    // radicand, whose NaN square root thresholdByte would map to 255 (turning paper black).
    const double radicand = deviation * deviation + factor * mean * mean;
    return mean - strength * std::sqrt(std::max(0.0, radicand));
  });
  return binarizeFromMap(src, map, 0);
}

BinaryImage binarizeSingh(const GrayImage& src, int windowSize, double k, int delta) {
  const float strength = static_cast<float>(k);
  const float shift = static_cast<float>(delta) / 128.0f;
  auto map = windowMap<GrayWindowMeans>(src, radiusOf(windowSize), [](double mean) { return mean + 0.5; });
  const int width = src.width();
  const int height = src.height();
  const uint8_t* input = src.data();
  uint8_t* output = map.data();
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const float mean = output[x];
      const float gradient = input[x] - mean;
      const float fraction = gradient / (256.0f - gradient);
      const float part = 0.5f * (1.0f - (fraction + shift));
      const float value = mean * (1.0f - strength * part);
      output[x] = static_cast<uint8_t>(value < 0.0f ? 0.0f : value < 255.0f ? value : 255.0f);
    }
    input += src.stride();
    output += map.stride();
  }
  return binarizeFromMap(src, map, 0);
}

BinaryImage binarizeRobust(const GrayImage& src, int windowSize, double k, int delta) {
  if (src.isNull()) {
    return BinaryImage();
  }
  GrayImage gray(src);
  grayRobustInPlace(gray, radiusOf(windowSize), static_cast<float>(k));
  return BinaryImage(gray.toQImage(), biModalThreshold(gray, delta));
}

BinaryImage binarizeMultiScale(const GrayImage& src, int windowSize, double k, int delta) {
  const auto map = grayMScaleMap(src, radiusOf(windowSize), static_cast<float>(k));
  return binarizeFromMap(src, map, delta);
}
}  // namespace imageproc
