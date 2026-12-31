// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "BackgroundColorCalculator.h"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstdint>
#include <stdexcept>

#include "Binarize.h"
#include "BinaryImage.h"
#include "Grayscale.h"
#include "PolygonRasterizer.h"

namespace imageproc {
namespace {
void grayHistToArray(int* rawHist, const GrayscaleHistogram& hist) {
  for (int i = 0; i < 256; ++i) {
    rawHist[i] = hist[i];
  }
}

void checkImageIsValid(const QImage& img) {
  if ((img.format() != QImage::Format_RGB32) && (img.format() != QImage::Format_ARGB32)
      && ((img.format() != QImage::Format_Indexed8) || !img.isGrayscale())) {
    throw std::invalid_argument("BackgroundColorCalculator: wrong image format");
  }
}

// Visits every set (black) pixel coordinate (x, y) in 'mask' word by word.
template <typename Fn>
void forEachMaskPixel(const BinaryImage& mask, Fn&& fn) {
  const int width = mask.width();
  const int height = mask.height();
  const uint32_t* maskLine = mask.data();
  const int maskStride = mask.wordsPerLine();
  const int fullWords = width >> 5;
  const int rem = width & 31;
  const uint32_t lastMask = (rem == 0) ? 0u : (~uint32_t(0) << (32 - rem));

  for (int y = 0; y < height; ++y, maskLine += maskStride) {
    for (int w = 0; w < fullWords; ++w) {
      uint32_t bits = maskLine[w];
      if (bits == 0) {
        continue;
      }
      const int xBase = w << 5;
      if (bits == ~uint32_t(0)) {
        for (int i = 0; i < 32; ++i) {
          fn(xBase + i, y);
        }
      } else {
        while (bits != 0) {
          const int b = std::countl_zero(bits);
          fn(xBase + b, y);
          bits ^= (uint32_t(0x80000000u) >> b);
        }
      }
    }
    if (rem != 0) {
      uint32_t bits = maskLine[fullWords] & lastMask;
      const int xBase = fullWords << 5;
      while (bits != 0) {
        const int b = std::countl_zero(bits);
        fn(xBase + b, y);
        bits ^= (uint32_t(0x80000000u) >> b);
      }
    }
  }
}

// Word-wise masked row helper avoiding per-pixel y-offset recomputation inside the inner loop.
template <typename PixelT, typename OnRange, typename OnPixel>
void forEachMaskedRow(const QImage& img,
                      const QRect& roi,
                      const BinaryImage& mask,
                      OnRange&& onFullWord,
                      OnPixel&& onPixel) {
  const int roiW = roi.width();
  const int roiH = roi.height();
  const int fullWords = roiW >> 5;
  const int rem = roiW & 31;
  const uint32_t lastMask = (rem == 0) ? 0u : (~uint32_t(0) << (32 - rem));
  const uint8_t* imgBytes = img.constBits() + static_cast<qsizetype>(roi.top()) * img.bytesPerLine()
                            + static_cast<qsizetype>(roi.left()) * static_cast<qsizetype>(sizeof(PixelT));
  const qsizetype imgBpl = img.bytesPerLine();
  const uint32_t* maskLine = mask.data();
  const int maskStride = mask.wordsPerLine();

  for (int y = 0; y < roiH; ++y, imgBytes += imgBpl, maskLine += maskStride) {
    const auto* const line = reinterpret_cast<const PixelT*>(imgBytes);
    for (int w = 0; w < fullWords; ++w) {
      uint32_t bits = maskLine[w];
      if (bits == 0) {
        continue;
      }
      const int xBase = w << 5;
      if (bits == ~uint32_t(0)) {
        onFullWord(line + xBase);
      } else {
        while (bits != 0) {
          const int b = std::countl_zero(bits);
          onPixel(line[xBase + b]);
          bits ^= (uint32_t(0x80000000u) >> b);
        }
      }
    }
    if (rem != 0) {
      uint32_t bits = maskLine[fullWords] & lastMask;
      const int xBase = fullWords << 5;
      while (bits != 0) {
        const int b = std::countl_zero(bits);
        onPixel(line[xBase + b]);
        bits ^= (uint32_t(0x80000000u) >> b);
      }
    }
  }
}

void buildGrayLut(const QImage& img, uint8_t lut[256]) {
  std::fill_n(lut, 256, uint8_t(0));
  const int count = std::min(256, img.colorCount());
  for (int i = 0; i < count; ++i) {
    lut[i] = static_cast<uint8_t>(qGray(img.color(i)));
  }
}

uint8_t calcDominantLevelImpl(const int* hist) {
  int integral_hist[256];
  integral_hist[0] = hist[0];
  for (int i = 1; i < 256; ++i) {
    integral_hist[i] = hist[i] + integral_hist[i - 1];
  }

  const int numColors = 256;
  const int windowSize = 10;

  int bestPos = 0;
  int bestSum = integral_hist[windowSize - 1];
  for (int i = 1; i <= numColors - windowSize; ++i) {
    const int sum = integral_hist[i + windowSize - 1] - integral_hist[i - 1];
    if (sum > bestSum) {
      bestSum = sum;
      bestPos = i;
    }
  }

  int halfSum = 0;
  for (int i = bestPos; i < bestPos + windowSize; ++i) {
    halfSum += hist[i];
    if (halfSum >= bestSum / 2) {
      return static_cast<uint8_t>(i);
    }
  }

  assert(!"Unreachable");
  return 0;
}

QColor calcDominantFromGrayHist(const GrayscaleHistogram& hist, const int thresh) {
  int bgHist[256] = {};
  const int start = std::clamp(thresh, 0, 256);
  for (int i = start; i < 256; ++i) {
    bgHist[i] = hist[i];
  }
  const uint8_t dominantGray = calcDominantLevelImpl(bgHist);
  return QColor(dominantGray, dominantGray, dominantGray);
}

QColor calcDominantBackgroundColorCropped(const QImage& img, const QRect& roi, const BinaryImage& mask) {
  if ((img.format() == QImage::Format_Indexed8) && img.isGrayscale()) {
    GrayscaleHistogram hist;
    if (isIdentityGrayscalePalette(img)) {
      forEachMaskedRow<uint8_t>(
          img, roi, mask,
          [&](const uint8_t* const p) {
            for (int i = 0; i < 32; ++i) {
              ++hist[p[i]];
            }
          },
          [&](const uint8_t px) { ++hist[px]; });
    } else {
      uint8_t grayLut[256];
      buildGrayLut(img, grayLut);
      forEachMaskedRow<uint8_t>(
          img, roi, mask,
          [&](const uint8_t* const p) {
            for (int i = 0; i < 32; ++i) {
              ++hist[grayLut[p[i]]];
            }
          },
          [&](const uint8_t px) { ++hist[grayLut[px]]; });
    }
    const int thresh = BinaryThreshold::otsuThreshold(hist);
    return calcDominantFromGrayHist(hist, thresh);
  }

  // RGB32 / ARGB32: two masked passes without allocating a full-resolution BinaryImage mask.
  GrayscaleHistogram grayHist;
  forEachMaskedRow<uint32_t>(
      img, roi, mask,
      [&](const uint32_t* const p) {
        for (int i = 0; i < 32; ++i) {
          ++grayHist[qGray(p[i])];
        }
      },
      [&](const uint32_t px) { ++grayHist[qGray(px)]; });
  const int thresh32 = static_cast<int>(BinaryThreshold::otsuThreshold(grayHist)) * 32;

  int red[256] = {};
  int green[256] = {};
  int blue[256] = {};
  const auto recordRgb = [&](const uint32_t px) {
    const int r = (px >> 16) & 0xff;
    const int g = (px >> 8) & 0xff;
    const int b = px & 0xff;
    if (r * 11 + g * 16 + b * 5 >= thresh32) {
      ++red[r];
      ++green[g];
      ++blue[b];
    }
  };
  forEachMaskedRow<uint32_t>(
      img, roi, mask,
      [&](const uint32_t* const p) {
        for (int i = 0; i < 32; ++i) {
          recordRgb(p[i]);
        }
      },
      recordRgb);
  return QColor(calcDominantLevelImpl(red), calcDominantLevelImpl(green), calcDominantLevelImpl(blue));
}

class RgbHistogram {
 public:
  RgbHistogram(const QImage& img, const BinaryImage& mask) {
    if (img.isNull()) {
      return;
    }
    if ((img.format() != QImage::Format_RGB32) && (img.format() != QImage::Format_ARGB32)) {
      throw std::invalid_argument("RgbHistogram: wrong image format");
    }
    if (img.size() != mask.size()) {
      throw std::invalid_argument("RgbHistogram: img and mask have different sizes");
    }
    const auto* imgData = reinterpret_cast<const uint32_t*>(img.constBits());
    const qsizetype imgStride = img.bytesPerLine() / static_cast<qsizetype>(sizeof(uint32_t));
    forEachMaskPixel(mask, [&](const int x, const int y) {
      const uint32_t px = imgData[static_cast<qsizetype>(y) * imgStride + x];
      ++m_red[(px >> 16) & 0xff];
      ++m_green[(px >> 8) & 0xff];
      ++m_blue[px & 0xff];
    });
  }

  const int* redChannel() const { return m_red; }

  const int* greenChannel() const { return m_green; }

  const int* blueChannel() const { return m_blue; }

 private:
  int m_red[256] = {0};
  int m_green[256] = {0};
  int m_blue[256] = {0};
};
}  // namespace

uint8_t BackgroundColorCalculator::calcDominantLevel(const int* hist) {
  return calcDominantLevelImpl(hist);
}  // BackgroundColorCalculator::calcDominantLevel

QColor BackgroundColorCalculator::calcDominantBackgroundColor(const QImage& img) {
  checkImageIsValid(img);

  if ((img.format() == QImage::Format_Indexed8) && img.isGrayscale()) {
    const GrayscaleHistogram hist(img);
    return calcDominantFromGrayHist(hist, BinaryThreshold::otsuThreshold(hist));
  }

  const GrayscaleHistogram grayHist(img);
  const int thresh32 = static_cast<int>(BinaryThreshold::otsuThreshold(grayHist)) * 32;
  int red[256] = {};
  int green[256] = {};
  int blue[256] = {};
  const int width = img.width();
  const int height = img.height();
  const auto* imgLine = reinterpret_cast<const uint32_t*>(img.constBits());
  const qsizetype imgStride = img.bytesPerLine() / static_cast<qsizetype>(sizeof(uint32_t));
  for (int y = 0; y < height; ++y, imgLine += imgStride) {
    for (int x = 0; x < width; ++x) {
      const uint32_t px = imgLine[x];
      const int r = (px >> 16) & 0xff;
      const int g = (px >> 8) & 0xff;
      const int b = px & 0xff;
      if (r * 11 + g * 16 + b * 5 >= thresh32) {
        ++red[r];
        ++green[g];
        ++blue[b];
      }
    }
  }
  return QColor(calcDominantLevel(red), calcDominantLevel(green), calcDominantLevel(blue));
}

QColor BackgroundColorCalculator::calcDominantBackgroundColor(const QImage& img, const BinaryImage& mask) {
  checkImageIsValid(img);
  if (img.size() != mask.size()) {
    throw std::invalid_argument("BackgroundColorCalculator: img and mask have different sizes");
  }

  return calcDominantBackgroundColorCropped(img, img.rect(), mask);
}

QColor BackgroundColorCalculator::calcDominantBackgroundColor(const QImage& img, const QPolygonF& cropArea) {
  checkImageIsValid(img);
  const QPolygonF clipped = cropArea.intersected(QRectF(img.rect()));
  if (clipped.isEmpty()) {
    throw std::invalid_argument("BackgroundColorCalculator: the cropping area is wrong.");
  }

  const QRect roi = clipped.boundingRect().toAlignedRect().intersected(img.rect());
  BinaryImage mask(roi.size(), BLACK);
  PolygonRasterizer::fillExcept(mask, WHITE, cropArea.translated(-roi.topLeft()), Qt::WindingFill);
  return calcDominantBackgroundColorCropped(img, roi, mask);
}

QColor BackgroundColorCalculator::calcDominantColor(const QImage& img, const BinaryImage& backgroundMask) {
  if ((img.format() == QImage::Format_Indexed8) && img.isGrayscale()) {
    const GrayscaleHistogram hist(img, backgroundMask);
    int rawHist[256];
    grayHistToArray(rawHist, hist);
    uint8_t dominantGray = calcDominantLevel(rawHist);
    return QColor(dominantGray, dominantGray, dominantGray);
  } else {
    const RgbHistogram hist(img, backgroundMask);
    uint8_t dominantRed = calcDominantLevel(hist.redChannel());
    uint8_t dominantGreen = calcDominantLevel(hist.greenChannel());
    uint8_t dominantBlue = calcDominantLevel(hist.blueChannel());
    return QColor(dominantRed, dominantGreen, dominantBlue);
  }
}
}  // namespace imageproc
