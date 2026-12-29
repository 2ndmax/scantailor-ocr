// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ImageCombination.h"

#include <QImage>
#include <QtNumeric>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "BinaryImage.h"
#include "Grayscale.h"

namespace imageproc {
namespace {
inline void checkImageFormatSupported(const QImage& image) {
  if ((image.format() != QImage::Format_Indexed8) && (image.format() != QImage::Format_RGB32)
      && (image.format() != QImage::Format_ARGB32)) {
    throw std::invalid_argument("ImageCombination: wrong image format.");
  }
}

template <typename T1, typename T2>
inline void checkImagesHaveEqualSize(const T1& image1, const T2& image2) {
  if (image1.size() != image2.size()) {
    throw std::invalid_argument("ImageCombination: images size don't match.");
  }
}

void mergePalettes(QVector<uint32_t>& mixedPalette, const QVector<uint32_t>& palette) {
  std::unordered_set<uint32_t> mixedColors(mixedPalette.begin(), mixedPalette.end());
  for (uint32_t color : palette) {
    if (mixedColors.find(color) == mixedColors.end()) {
      mixedPalette.push_back(color);
      mixedColors.insert(color);
    }
  }
}

int nearestPaletteIndex(const QVector<uint32_t>& palette, const uint32_t color) {
  int nearest = 0;
  int nearestDistance = std::numeric_limits<int>::max();
  for (int i = 0; i < palette.size(); ++i) {
    const int dr = qRed(palette[i]) - qRed(color);
    const int dg = qGreen(palette[i]) - qGreen(color);
    const int db = qBlue(palette[i]) - qBlue(color);
    const int distance = dr * dr + dg * dg + db * db;
    if (distance < nearestDistance) {
      nearest = i;
      nearestDistance = distance;
    }
  }
  return nearest;
}

uint8_t resolveOrAddPaletteIndex(QVector<uint32_t>& palette,
                                 std::unordered_map<uint32_t, uint8_t>& colorToIndex,
                                 const uint32_t color) {
  const uint32_t opaque = color | 0xff000000u;
  const auto it = colorToIndex.find(opaque);
  if (it != colorToIndex.end()) {
    return it->second;
  }
  uint8_t idx = 0;
  if (palette.size() < 256) {
    palette.push_back(opaque);
    idx = static_cast<uint8_t>(palette.size() - 1);
  } else {
    idx = static_cast<uint8_t>(nearestPaletteIndex(palette, opaque));
  }
  colorToIndex[opaque] = idx;
  return idx;
}

std::unordered_map<uint32_t, uint8_t> buildColorToIndexMap(const QVector<uint32_t>& palette) {
  std::unordered_map<uint32_t, uint8_t> colorToIndex;
  for (int i = 0; i < palette.size() && i < 256; ++i) {
    colorToIndex[palette[i]] = static_cast<uint8_t>(i);
  }
  return colorToIndex;
}

// Adds the foreground colors to the palette of the 8-bit mixedImage and returns, for each foreground
// index, the index of its color in the mixed palette. The palette holds 256 colors at most, so a color
// that no longer fits gets the nearest color already in it.
std::vector<uint8_t> mergeForegroundPalette(QImage& mixedImage, const QVector<uint32_t>& foregroundPalette) {
  QVector<uint32_t> mixedPalette = mixedImage.colorTable();
  if (mixedPalette.isEmpty()) {
    throw std::invalid_argument("ImageCombination: empty color table.");
  }
  if (mixedPalette.size() < 256) {
    mergePalettes(mixedPalette, foregroundPalette);
    if (mixedPalette.size() > 256) {
      mixedPalette.resize(256);
    }
    mixedImage.setColorTable(mixedPalette);
  }

  const std::unordered_map<uint32_t, uint8_t> colorToIndex = buildColorToIndexMap(mixedPalette);

  std::vector<uint8_t> toMixedIndex(256, 0);
  for (int i = 0; i < foregroundPalette.size() && i < 256; ++i) {
    const auto it = colorToIndex.find(foregroundPalette[i]);
    toMixedIndex[i] = (it != colorToIndex.end())
                          ? it->second
                          : static_cast<uint8_t>(nearestPaletteIndex(mixedPalette, foregroundPalette[i]));
  }
  return toMixedIndex;
}

// Changes to the palette must be committed before obtaining a writable pixel pointer
// or after the last write, because setColorTable() can detach a shared QImage.
class PaletteWriter {
 public:
  explicit PaletteWriter(const QImage& image)
      : m_palette(image.colorTable()), m_indices(buildColorToIndexMap(m_palette)) {
    if (m_palette.isEmpty()) {
      throw std::invalid_argument("ImageCombination: empty color table.");
    }
  }

  uint8_t index(QRgb color) { return resolveOrAddPaletteIndex(m_palette, m_indices, color); }

  void commit(QImage& image) const {
    if (image.colorCount() != m_palette.size()) {
      image.setColorTable(m_palette);
    }
  }

 private:
  QVector<uint32_t> m_palette;
  std::unordered_map<uint32_t, uint8_t> m_indices;
};

inline bool bitSet(const uint32_t* row, int x) {
  return (row[x >> 5] & (0x80000000u >> (x & 31))) != 0;
}

// A mask selects pixels even when they are white. Without it, white is transparent.
// Choose the loop once per image so the unmasked path never reads a mask.
template <typename Dest, typename Src, bool Masked, typename Copy>
void overlay(QImage& image,
             const QImage& foreground,
             std::conditional_t<Masked, const BinaryImage&, std::nullptr_t> mask,
             Copy copy) {
  auto* dst = reinterpret_cast<Dest*>(image.bits());
  const auto* src = reinterpret_cast<const Src*>(foreground.constBits());
  const qsizetype dstStride = image.bytesPerLine() / static_cast<qsizetype>(sizeof(Dest));
  const qsizetype srcStride = foreground.bytesPerLine() / static_cast<qsizetype>(sizeof(Src));
  const int width = image.width();
  const int height = image.height();
  for (int y = 0; y < height; ++y) {
    if constexpr (Masked) {
      // Visit selected pixels left to right: palette insertion depends on this order.
      // Handle a partial final word separately because padding bits may be set.
      const uint32_t* selection = mask.data() + static_cast<size_t>(y) * static_cast<size_t>(mask.wordsPerLine());
      int x = 0;
      for (; x <= width - 32; x += 32) {
        uint32_t bits = selection[x >> 5];
        if (bits == 0xffffffffu) {
          for (int i = x; i < x + 32; ++i) {
            copy(dst[i], src[i]);
          }
        } else {
          while (bits) {
            const int offset = qCountLeadingZeroBits(bits);
            copy(dst[x + offset], src[x + offset]);
            bits ^= 0x80000000u >> offset;
          }
        }
      }
      for (; x < width; ++x) {
        if (bitSet(selection, x)) {
          copy(dst[x], src[x]);
        }
      }
    } else {
      int x = 0;
      // Four independent copies reduce loop overhead for same-width pixels.
      if constexpr (sizeof(Src) == sizeof(Dest)) {
        for (; x <= width - 4; x += 4) {
          copy(dst[x], src[x]);
          copy(dst[x + 1], src[x + 1]);
          copy(dst[x + 2], src[x + 2]);
          copy(dst[x + 3], src[x + 3]);
        }
      }
      for (; x < width; ++x) {
        copy(dst[x], src[x]);
      }
    }
    dst += dstStride;
    src += srcStride;
  }
}

inline bool isWhite(QRgb color) {
  return (color & 0x00ffffffu) == 0x00ffffffu;
}

template <bool Masked>
void combineColor(QImage& image,
                  const QImage& foreground,
                  std::conditional_t<Masked, const BinaryImage&, std::nullptr_t> mask) {
  checkImageFormatSupported(foreground);
  const bool indexed = image.format() == QImage::Format_Indexed8;
  if (foreground.format() != QImage::Format_Indexed8) {
    if (indexed) {
      PaletteWriter palette(image);
      overlay<uint8_t, QRgb, Masked>(image, foreground, mask, [&](uint8_t& dst, QRgb color) {
        if (Masked || !isWhite(color)) {
          dst = palette.index(color);
        }
      });
      palette.commit(image);
    } else {
      overlay<QRgb, QRgb, Masked>(image, foreground, mask, [](QRgb& dst, QRgb color) {
        if (Masked || !isWhite(color)) {
          dst = color;
        }
      });
    }
    return;
  }

  if (indexed && isIdentityGrayscalePalette(image) && isIdentityGrayscalePalette(foreground)) {
    overlay<uint8_t, uint8_t, Masked>(image, foreground, mask, [](uint8_t& dst, uint8_t gray) {
      if (Masked || gray != 255) {
        dst = gray;
      }
    });
    return;
  }

  const auto palette = foreground.colorTable();
  const auto lookup = [colors = palette.constData(), count = palette.size()](uint8_t index) {
    if (index >= count) {
      throw std::invalid_argument("ImageCombination: color index out of palette range.");
    }
    return colors[index];
  };
  if (indexed) {
    const auto indices = mergeForegroundPalette(image, palette);
    overlay<uint8_t, uint8_t, Masked>(image, foreground, mask, [&](uint8_t& dst, uint8_t index) {
      const QRgb color = lookup(index);
      if (Masked || !isWhite(color)) {
        dst = indices[index];
      }
    });
  } else {
    overlay<QRgb, uint8_t, Masked>(image, foreground, mask, [&](QRgb& dst, uint8_t index) {
      const QRgb color = lookup(index);
      if (Masked || !isWhite(color)) {
        dst = color;
      }
    });
  }
}

template <bool Invert, typename Pixel>
void fillBits(QImage& image, const BinaryImage& bits, Pixel value) {
  auto* dst = reinterpret_cast<Pixel*>(image.bits());
  const qsizetype stride = image.bytesPerLine() / static_cast<qsizetype>(sizeof(Pixel));
  const uint32_t* row = bits.data();
  const int width = image.width();
  const int height = image.height();
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if (bitSet(row, x) != Invert) {
        dst[x] = value;
      }
    }
    dst += stride;
    row += bits.wordsPerLine();
  }
}

template <bool Invert>
void fillBinary(QImage& image, const BinaryImage& bits, QRgb color) {
  if (image.format() != QImage::Format_Indexed8) {
    fillBits<Invert>(image, bits, color);
  } else if (isIdentityGrayscalePalette(image)) {
    fillBits<Invert>(image, bits, static_cast<uint8_t>(color));
  } else {
    PaletteWriter palette(image);
    const uint8_t index = palette.index(color);
    palette.commit(image);
    fillBits<Invert>(image, bits, index);
  }
}

template <typename Pixel>
void overlayMono(QImage& image, const BinaryImage& foreground, const BinaryImage& mask, Pixel black, Pixel white) {
  auto* dst = reinterpret_cast<Pixel*>(image.bits());
  const qsizetype stride = image.bytesPerLine() / static_cast<qsizetype>(sizeof(Pixel));
  const uint32_t* src = foreground.data();
  const uint32_t* selection = mask.data();
  const int width = image.width();
  const int height = image.height();
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if (bitSet(selection, x)) {
        dst[x] = bitSet(src, x) ? black : white;
      }
    }
    dst += stride;
    src += foreground.wordsPerLine();
    selection += mask.wordsPerLine();
  }
}

void combineMono(QImage& image, const BinaryImage& foreground, const BinaryImage* mask) {
  constexpr QRgb black = 0xff000000u;
  constexpr QRgb white = 0xffffffffu;
  if (!mask) {
    fillBinary<false>(image, foreground, black);
  } else if (image.format() != QImage::Format_Indexed8) {
    overlayMono(image, foreground, *mask, black, white);
  } else if (isIdentityGrayscalePalette(image)) {
    overlayMono<uint8_t>(image, foreground, *mask, 0, 255);
  } else {
    PaletteWriter palette(image);
    const uint8_t blackIndex = palette.index(black);
    const uint8_t whiteIndex = palette.index(white);
    palette.commit(image);
    overlayMono(image, foreground, *mask, blackIndex, whiteIndex);
  }
}

void combine(QImage& image, const QImage& foreground, const BinaryImage* mask) {
  if (foreground.format() == QImage::Format_Mono || foreground.format() == QImage::Format_MonoLSB) {
    combineMono(image, BinaryImage(foreground), mask);
  } else if (mask) {
    combineColor<true>(image, foreground, *mask);
  } else {
    combineColor<false>(image, foreground, nullptr);
  }
}
}  // namespace

void combineImages(QImage& mixedImage, const BinaryImage& foreground) {
  checkImageFormatSupported(mixedImage);
  checkImagesHaveEqualSize(mixedImage, foreground);

  combineMono(mixedImage, foreground, nullptr);
}

void combineImages(QImage& mixedImage, const BinaryImage& foreground, const BinaryImage& mask) {
  checkImageFormatSupported(mixedImage);
  checkImagesHaveEqualSize(mixedImage, foreground);
  checkImagesHaveEqualSize(mixedImage, mask);

  combineMono(mixedImage, foreground, &mask);
}

void combineImages(QImage& mixedImage, const QImage& foreground) {
  checkImageFormatSupported(mixedImage);
  checkImagesHaveEqualSize(mixedImage, foreground);

  combine(mixedImage, foreground, nullptr);
}

void combineImages(QImage& mixedImage, const QImage& foreground, const BinaryImage& mask) {
  checkImageFormatSupported(mixedImage);
  checkImagesHaveEqualSize(mixedImage, foreground);
  checkImagesHaveEqualSize(mixedImage, mask);

  combine(mixedImage, foreground, &mask);
}

void applyMask(QImage& image, const BinaryImage& bwMask, const BWColor fillingColor) {
  checkImageFormatSupported(image);
  checkImagesHaveEqualSize(image, bwMask);

  fillBinary<true>(image, bwMask, fillingColor == WHITE ? 0xffffffffu : 0xff000000u);
}
}  // namespace imageproc
