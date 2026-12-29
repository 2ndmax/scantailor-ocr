// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SubtractBackground.h"

#include <QImage>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "BrightnessFilter.h"
#include "ClampToByte.h"
#include "GrayImage.h"
#include "ParallelFor.h"

namespace imageproc {
namespace {
// The median is computed on a reduced image whose window radius is about this
// big; the background varies slowly, so nothing is lost, and large radii stay fast.
constexpr int kReducedRadius = 8;

constexpr int reductionFactor(const int radius) {
  return (radius / kReducedRadius) > 1 ? (radius / kReducedRadius) : 1;
}

constexpr int reducedDimension(const int size, const int factor) {
  // Precondition: size >= 1 and factor >= 1.
  // Avoids (size + factor - 1), which overflows int near INT_MAX.
  return 1 + (size - 1) / factor;
}

constexpr int blockEnd(const int start, const int factor, const int limit) {
  // Precondition: 0 <= start < limit and factor >= 1.
  // Avoids (start + factor), which overflows int when limit is near INT_MAX.
  const int remaining = limit - start;
  return start + ((factor < remaining) ? factor : remaining);
}

constexpr uint64_t blockArea(const int x0, const int x1, const int y0, const int y1) {
  // Precondition: x1 > x0 and y1 > y0.
  // Widen before multiplying: 65536 * 65536 = 2^32 overflows both int and 32-bit unsigned.
  return static_cast<uint64_t>(y1 - y0) * static_cast<uint64_t>(x1 - x0);
}

constexpr uint8_t roundedBlockAverage(const uint64_t sum, const uint64_t count) {
  // Precondition: count >= 1 and sum <= 255 * count.
  // Equivalent to (sum + count / 2) / count without adding count / 2 to sum.
  const uint64_t quotient = sum / count;
  const uint64_t remainder = sum % count;
  const uint64_t roundUpThreshold = count - count / 2;
  return static_cast<uint8_t>(quotient + (remainder >= roundUpThreshold ? uint64_t{1} : uint64_t{0}));
}

constexpr qsizetype lineOffset(const int y, const qsizetype stride) {
  // Precondition: y >= 0 and stride >= 0.
  // Widen before multiplying: y * stride overflows int above 2 GiB.
  return static_cast<qsizetype>(y) * stride;
}

// Compile-time checks for the exact arithmetic helpers above on inputs that cannot be allocated in unit tests.
constexpr int kMaxInt = std::numeric_limits<int>::max();
constexpr int kMaxFactor = reductionFactor(kMaxInt);
constexpr uint64_t kMaxBlockArea = blockArea(0, kMaxFactor, 0, kMaxFactor);
constexpr uint64_t kTwoTo32 = uint64_t{1} << 32;

static_assert(reductionFactor(1) == 1);
static_assert(reductionFactor(15) == 1);
static_assert(reductionFactor(16) == 2);
static_assert(reductionFactor(524288) == 65536);
static_assert(kMaxFactor == kMaxInt / kReducedRadius);

static_assert(reducedDimension(1, 2) == 1);
static_assert(reducedDimension(65536, 65536) == 1);
static_assert(reducedDimension(65537, 65536) == 2);
static_assert(reducedDimension(kMaxInt, 1) == kMaxInt);
static_assert(reducedDimension(kMaxInt, 2) == 1073741824);
static_assert(reducedDimension(kMaxInt, kMaxInt) == 1);
static_assert(reducedDimension(kMaxInt, kMaxFactor) == 9);
static_assert(reducedDimension(1, kMaxInt) == 1);

static_assert(blockEnd(0, 65536, 65536) == 65536);
static_assert(blockEnd(65536, 65536, 65537) == 65537);
static_assert(blockEnd(0, kMaxInt, 5) == 5);
static_assert(blockEnd(kMaxInt - 1, 2, kMaxInt) == kMaxInt);
static_assert(blockEnd(8 * kMaxFactor, kMaxFactor, kMaxInt) == kMaxInt);

static_assert(blockArea(0, 1, 0, 1) == 1);
static_assert(blockArea(0, 65536, 0, 65536) == kTwoTo32);
static_assert(blockArea(0, kMaxInt, 0, kMaxInt) == static_cast<uint64_t>(kMaxInt) * static_cast<uint64_t>(kMaxInt));
// Guarantees that accumulating uint8_t pixels across the largest possible block fits in uint64_t.
static_assert(kMaxBlockArea <= std::numeric_limits<uint64_t>::max() / 255);

static_assert(roundedBlockAverage(0, 1) == 0);
static_assert(roundedBlockAverage(255, 1) == 255);
static_assert(roundedBlockAverage(0, 2) == 0);
static_assert(roundedBlockAverage(1, 2) == 1);
static_assert(roundedBlockAverage(2, 2) == 1);
static_assert(roundedBlockAverage(510, 2) == 255);
static_assert(roundedBlockAverage(0, 3) == 0);
static_assert(roundedBlockAverage(1, 3) == 0);
static_assert(roundedBlockAverage(2, 3) == 1);
static_assert(roundedBlockAverage(4, 3) == 1);
static_assert(roundedBlockAverage(5, 3) == 2);
static_assert(roundedBlockAverage(0, kTwoTo32) == 0);
static_assert(roundedBlockAverage(kTwoTo32 / 2 - 1, kTwoTo32) == 0);
static_assert(roundedBlockAverage(kTwoTo32 / 2, kTwoTo32) == 1);
static_assert(roundedBlockAverage(uint64_t{255} * kTwoTo32, kTwoTo32) == 255);
static_assert(roundedBlockAverage(uint64_t{255} * kMaxBlockArea, kMaxBlockArea) == 255);
static_assert(roundedBlockAverage(uint64_t{100} * kMaxBlockArea + kMaxBlockArea / 2, kMaxBlockArea) == 100);
static_assert(roundedBlockAverage(uint64_t{100} * kMaxBlockArea + kMaxBlockArea / 2 + 1, kMaxBlockArea) == 101);

#if INTPTR_MAX >= INT64_MAX
static_assert(lineOffset(65535, 65536) == int64_t{65535} * 65536);
static_assert(lineOffset(kMaxInt - 1, kMaxInt) == int64_t{kMaxInt - 1} * kMaxInt);
#endif

GrayImage reduce(const GrayImage& src, const int factor) {
  // Fixed without a test: 32-bit overflows at 2^32 block area, > 2 GiB offsets and INT_MAX bounds —
  // unit tests cannot allocate such images. The constexpr helpers above are checked via static_assert.
  const int w = src.width();
  const int h = src.height();
  GrayImage dst(QSize(reducedDimension(w, factor), reducedDimension(h, factor)));
  const uint8_t* const srcData = src.data();
  const qsizetype srcStride = src.toQImage().bytesPerLine();
  uint8_t* dstLine = dst.data();
  const qsizetype dstStride = dst.toQImage().bytesPerLine();
  for (int dy = 0; dy < dst.height(); ++dy) {
    const int y0 = dy * factor;
    const int y1 = blockEnd(y0, factor, h);
    for (int dx = 0; dx < dst.width(); ++dx) {
      const int x0 = dx * factor;
      const int x1 = blockEnd(x0, factor, w);
      uint64_t sum = 0;
      for (int y = y0; y < y1; ++y) {
        const uint8_t* line = srcData + lineOffset(y, srcStride);
        for (int x = x0; x < x1; ++x) {
          sum += line[x];
        }
      }
      // dst has reducedDimension() pixels per axis and blockEnd() clamps without overflowing, so x0 < x1 and y0 < y1
      // (every block holds at least one pixel). blockArea() widens before multiplying to avoid wraparound to 0 at 2^32.
      const uint64_t count = blockArea(x0, x1, y0, y1);
      dstLine[dx] = roundedBlockAverage(sum, count);
    }
    dstLine += dstStride;
  }
  return dst;
}

GrayImage median(const GrayImage& src, const int radius) {
  const int w = src.width();
  const int h = src.height();
  GrayImage dst(src.size());
  const uint8_t* const srcData = src.data();
  const qsizetype srcStride = src.toQImage().bytesPerLine();
  uint8_t* dstLine = dst.data();
  const qsizetype dstStride = dst.toQImage().bytesPerLine();
  // 1-based rank of the median within the window.
  const unsigned rank = ((2 * radius + 1) * (2 * radius + 1) + 1) / 2;
  const auto clampX = [w](const int64_t x) { return static_cast<int>(std::clamp<int64_t>(x, 0, w - 1)); };
  const auto clampY = [h](const int64_t y) { return static_cast<int>(std::clamp<int64_t>(y, 0, h - 1)); };

  std::array<unsigned, 256> hist;
  for (int y = 0; y < h; ++y) {
    hist.fill(0);
    const int64_t yStart = static_cast<int64_t>(y) - radius;
    const int64_t yEnd = static_cast<int64_t>(y) + radius;
    for (int64_t yf = yStart; yf <= yEnd; ++yf) {
      const uint8_t* line = srcData + lineOffset(clampY(yf), srcStride);
      for (int xf = -radius; xf <= radius; ++xf) {
        ++hist[line[clampX(xf)]];
      }
    }
    int med = 0;
    unsigned below = 0;  // The number of window pixels darker than med.
    for (int x = 0; x < w; ++x) {
      if (x > 0) {
        const int xOut = clampX(static_cast<int64_t>(x) - radius - 1);
        const int xIn = clampX(static_cast<int64_t>(x) + radius);
        for (int64_t yf = yStart; yf <= yEnd; ++yf) {
          const uint8_t* line = srcData + lineOffset(clampY(yf), srcStride);
          const uint8_t out = line[xOut];
          const uint8_t in = line[xIn];
          --hist[out];
          ++hist[in];
          below += (in < med) - (out < med);
        }
      }
      while ((med < 255) && (below + hist[med] < rank)) {
        below += hist[med];
        ++med;
      }
      while ((med > 0) && (below >= rank)) {
        --med;
        below -= hist[med];
      }
      dstLine[x] = static_cast<uint8_t>(med);
    }
    dstLine += dstStride;
  }
  return dst;
}

struct InterpolationSample {
  int first;
  int second;
  float weight;
};

constexpr InterpolationSample interpolationSample(const int pos, const int factor, const int size) {
  const float coord = std::max((static_cast<float>(pos) + 0.5f) / static_cast<float>(factor) - 0.5f, 0.0f);
  // Above 2^24, converting the last valid index to float can round it past the end.
  const int last = size - 1;
  if (static_cast<double>(coord) >= last) {
    return {last, last, 0.0f};
  }
  const int first = static_cast<int>(coord);
  return {first, first + 1, coord - static_cast<float>(first)};
}

static_assert(interpolationSample(33554439, 2, 16777220).first == 16777219);

// Bilinear interpolation of the reduced image back to the full size.
GrayImage enlarge(const GrayImage& src, const QSize& size, const int factor) {
  const int sw = src.width();
  const int sh = src.height();
  GrayImage dst(size);
  const uint8_t* const srcData = src.data();
  const qsizetype srcStride = src.toQImage().bytesPerLine();
  uint8_t* dstLine = dst.data();
  const qsizetype dstStride = dst.toQImage().bytesPerLine();

  std::vector<int> x0(size.width());
  std::vector<int> x1(size.width());
  std::vector<float> fx(size.width());
  for (int x = 0; x < size.width(); ++x) {
    const auto sample = interpolationSample(x, factor, sw);
    x0[x] = sample.first;
    x1[x] = sample.second;
    fx[x] = sample.weight;
  }
  for (int y = 0; y < size.height(); ++y) {
    const auto [y0, y1, fy] = interpolationSample(y, factor, sh);
    const uint8_t* line0 = srcData + lineOffset(y0, srcStride);
    const uint8_t* line1 = srcData + lineOffset(y1, srcStride);
    for (int x = 0; x < size.width(); ++x) {
      const float top = line0[x0[x]] + (line0[x1[x]] - line0[x0[x]]) * fx[x];
      const float bottom = line1[x0[x]] + (line1[x1[x]] - line1[x0[x]]) * fx[x];
      dstLine[x] = static_cast<uint8_t>(top + (bottom - top) * fy + 0.5f);
    }
    dstLine += dstStride;
  }
  return dst;
}

GrayImage estimateBackground(const GrayImage& image, const int radius) {
  const int factor = reductionFactor(radius);
  if (factor == 1) {
    return median(image, radius);
  }
  const int reducedRadius = std::max(1, static_cast<int>(std::lround(static_cast<double>(radius) / factor)));
  return enlarge(median(reduce(image, factor), reducedRadius), image.size(), factor);
}

// Divides by the background, which takes it to white and keeps dark text dark.
void whitenInPlace(GrayImage& channel, const int radius, const double coef) {
  if (channel.isNull() || (radius < 1) || !std::isfinite(coef) || !(coef > 0.0)) {
    return;
  }
  const GrayImage background = estimateBackground(channel, radius);
  const float strength = static_cast<float>(std::min(coef, 1.0));
  uint8_t* line = channel.data();
  const qsizetype stride = channel.toQImage().bytesPerLine();
  const uint8_t* bgLine = background.data();
  const qsizetype bgStride = background.toQImage().bytesPerLine();
  for (int y = 0; y < channel.height(); ++y) {
    for (int x = 0; x < channel.width(); ++x) {
      const float origin = line[x];
      const float white = origin * 255.0f / std::max<float>(bgLine[x], 1.0f);
      line[x] = clampToByte(origin + strength * (white - origin));
    }
    line += stride;
    bgLine += bgStride;
  }
}

void whitenColorInPlace(QImage& image, const int radius, const double coef) {
  if (image.isNull() || (radius < 1) || !std::isfinite(coef) || !(coef > 0.0)) {
    return;
  }
  const int w = image.width();
  const int h = image.height();
  std::array<GrayImage, 3> channels;
  std::array<qsizetype, 3> strides{};
  for (int c = 0; c < 3; ++c) {
    channels[c] = GrayImage(QSize(w, h));
    strides[c] = channels[c].toQImage().bytesPerLine();
  }
  for (int y = 0; y < h; ++y) {
    const auto* pixels = reinterpret_cast<const QRgb*>(image.constScanLine(y));
    uint8_t* r = channels[0].data() + lineOffset(y, strides[0]);
    uint8_t* g = channels[1].data() + lineOffset(y, strides[1]);
    uint8_t* b = channels[2].data() + lineOffset(y, strides[2]);
    for (int x = 0; x < w; ++x) {
      r[x] = static_cast<uint8_t>(qRed(pixels[x]));
      g[x] = static_cast<uint8_t>(qGreen(pixels[x]));
      b[x] = static_cast<uint8_t>(qBlue(pixels[x]));
    }
  }
  // The channels are independent, so they are computed at the same time, as far as the thread
  // budget allows.
  parallelFor(
      3,
      [&](const int begin, const int end) {
        for (int c = begin; c < end; ++c) {
          whitenInPlace(channels[c], radius, coef);
        }
      },
      1);
  for (int y = 0; y < h; ++y) {
    auto* pixels = reinterpret_cast<QRgb*>(image.scanLine(y));
    const uint8_t* r = channels[0].data() + lineOffset(y, strides[0]);
    const uint8_t* g = channels[1].data() + lineOffset(y, strides[1]);
    const uint8_t* b = channels[2].data() + lineOffset(y, strides[2]);
    for (int x = 0; x < w; ++x) {
      pixels[x] = qRgba(r[x], g[x], b[x], qAlpha(pixels[x]));
    }
  }
}
}  // namespace

void subtractBackgroundInPlace(GrayImage& image, const int radius, const double coef) {
  if (image.isNull() || (radius < 1) || !std::isfinite(coef) || !(coef > 0.0)) {
    return;
  }
  const GrayImage background = estimateBackground(image, radius);

  const int w = image.width();
  const int h = image.height();
  const uint8_t* bgLine = background.data();
  const qsizetype bgStride = background.toQImage().bytesPerLine();
  uint8_t brightest = 0;
  for (int y = 0; y < h; ++y) {
    brightest = std::max(brightest, *std::max_element(bgLine, bgLine + w));
    bgLine += bgStride;
  }

  const float strength = static_cast<float>(std::min(coef, 1.0));
  uint8_t* line = image.data();
  const qsizetype stride = image.toQImage().bytesPerLine();
  bgLine = background.data();
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      line[x] = clampToByte(line[x] + strength * (brightest - bgLine[x]));
    }
    line += stride;
    bgLine += bgStride;
  }
}

void subtractBackgroundColorInPlace(QImage& image, const int radius, const double coef, const bool whitePaper) {
  if (image.isNull() || (radius < 1) || !std::isfinite(coef) || !(coef > 0.0)) {
    return;
  }
  const int depth = image.depth();
  if ((depth != 8) && (depth != 32)) {
    return;
  }
  if (whitePaper && (depth == 32)) {
    whitenColorInPlace(image, radius, coef);
    return;
  }

  filterBrightnessInPlace(image, [&](GrayImage& gray) {
    if (whitePaper) {
      whitenInPlace(gray, radius, coef);
    } else {
      subtractBackgroundInPlace(gray, radius, coef);
    }
  });
}
}  // namespace imageproc
