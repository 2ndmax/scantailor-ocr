// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_TESTS_SEEDFILLSLOW_H_
#define SCANTAILOR_IMAGEPROC_TESTS_SEEDFILLSLOW_H_

#include <Connectivity.h>
#include <GrayImage.h>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <stdexcept>

namespace imageproc {
namespace detail_slow {

inline void seedFillGrayHorLine(uint8_t* seed, const uint8_t* mask, const int lineLen) {
  assert(lineLen > 0);
  *seed = (std::max) (*seed, *mask);
  for (int i = 1; i < lineLen; ++i) {
    ++seed;
    ++mask;
    *seed = (std::max) (*mask, (std::min) (*seed, seed[-1]));
  }
  for (int i = 1; i < lineLen; ++i) {
    --seed;
    --mask;
    *seed = (std::max) (*mask, (std::min) (*seed, seed[1]));
  }
}

inline void seedFillGrayVertLine(uint8_t* seed,
                                 const int seedStride,
                                 const uint8_t* mask,
                                 const int maskStride,
                                 const int lineLen) {
  assert(lineLen > 0);
  *seed = (std::max) (*seed, *mask);
  for (int i = 1; i < lineLen; ++i) {
    seed += seedStride;
    mask += maskStride;
    *seed = (std::max) (*mask, (std::min) (*seed, seed[-seedStride]));
  }
  for (int i = 1; i < lineLen; ++i) {
    seed -= seedStride;
    mask -= maskStride;
    *seed = (std::max) (*mask, (std::min) (*seed, seed[seedStride]));
  }
}

inline uint8_t seedFillGray4SlowIteration(GrayImage& seed, const GrayImage& mask) {
  const int w = seed.width();
  const int h = seed.height();
  uint8_t* seedLine = seed.data();
  const uint8_t* maskLine = mask.data();
  const uint8_t* prevLine = seedLine;
  const int seedStride = seed.stride();
  const int maskStride = mask.stride();
  uint8_t modified = 0;

  for (int y = 0; y < h; ++y) {
    uint8_t prevPixel = 0xff;
    for (int x = 0; x < w; ++x) {
      const uint8_t pixel = (std::max) (maskLine[x], (std::min) (prevPixel, (std::min) (seedLine[x], prevLine[x])));
      modified |= seedLine[x] ^ pixel;
      seedLine[x] = pixel;
      prevPixel = pixel;
    }
    prevLine = seedLine;
    seedLine += seedStride;
    maskLine += maskStride;
  }

  seedLine -= seedStride;
  maskLine -= maskStride;
  prevLine = seedLine;

  for (int y = h - 1; y >= 0; --y) {
    uint8_t prevPixel = 0xff;
    for (int x = w - 1; x >= 0; --x) {
      const uint8_t pixel = (std::max) (maskLine[x], (std::min) (prevPixel, (std::min) (seedLine[x], prevLine[x])));
      modified |= seedLine[x] ^ pixel;
      seedLine[x] = pixel;
      prevPixel = pixel;
    }
    prevLine = seedLine;
    seedLine -= seedStride;
    maskLine -= maskStride;
  }
  return modified;
}

inline uint8_t seedFillGray8SlowIteration(GrayImage& seed, const GrayImage& mask) {
  const int w = seed.width();
  const int h = seed.height();
  uint8_t* seedLine = seed.data();
  const uint8_t* maskLine = mask.data();
  const uint8_t* prevLine = seedLine;
  const int seedStride = seed.stride();
  const int maskStride = mask.stride();
  uint8_t modified = 0;

  if (w == 1) {
    seedFillGrayVertLine(seedLine, seedStride, maskLine, maskStride, h);
    return 0;
  } else if (h == 1) {
    seedFillGrayHorLine(seedLine, maskLine, w);
    return 0;
  }

  for (int x = 0; x < w; ++x) {
    seedLine[x] = (std::max) (seedLine[x], maskLine[x]);
  }

  for (int y = 0; y < h; ++y) {
    int x = 0;
    uint8_t pixel = (std::max) (maskLine[x], (std::min) (seedLine[x], (std::min) (prevLine[x], prevLine[x + 1])));
    modified |= seedLine[x] ^ pixel;
    seedLine[x] = pixel;
    while (++x < w - 1) {
      pixel = (std::max) (maskLine[x], (std::min) ((std::min) ((std::min) (seedLine[x], seedLine[x - 1]),
                                                               (std::min) (prevLine[x], prevLine[x - 1])),
                                                   prevLine[x + 1]));
      modified |= seedLine[x] ^ pixel;
      seedLine[x] = pixel;
    }
    pixel = (std::max) (maskLine[x], (std::min) ((std::min) (seedLine[x], seedLine[x - 1]),
                                                 (std::min) (prevLine[x], prevLine[x - 1])));
    modified |= seedLine[x] ^ pixel;
    seedLine[x] = pixel;

    prevLine = seedLine;
    seedLine += seedStride;
    maskLine += maskStride;
  }

  seedLine -= seedStride;
  maskLine -= maskStride;
  prevLine = seedLine;

  for (int y = h - 1; y >= 0; --y) {
    int x = w - 1;
    uint8_t pixel = (std::max) (maskLine[x], (std::min) (seedLine[x], (std::min) (prevLine[x], prevLine[x - 1])));
    modified |= seedLine[x] ^ pixel;
    seedLine[x] = pixel;
    while (--x > 0) {
      pixel = (std::max) (maskLine[x], (std::min) ((std::min) ((std::min) (seedLine[x], seedLine[x + 1]),
                                                               (std::min) (prevLine[x], prevLine[x + 1])),
                                                   prevLine[x - 1]));
      modified |= seedLine[x] ^ pixel;
      seedLine[x] = pixel;
    }
    pixel = (std::max) (maskLine[x], (std::min) ((std::min) (seedLine[x], seedLine[x + 1]),
                                                 (std::min) (prevLine[x], prevLine[x + 1])));
    modified |= seedLine[x] ^ pixel;
    seedLine[x] = pixel;

    prevLine = seedLine;
    seedLine -= seedStride;
    maskLine -= maskStride;
  }
  return modified;
}

}  // namespace detail_slow

/** Test-only oracle for fast hybrid seedFillGray(). */
inline GrayImage seedFillGraySlow(const GrayImage& seed, const GrayImage& mask, const Connectivity connectivity) {
  if (seed.size() != mask.size()) {
    throw std::invalid_argument("seedFillGraySlow: seed and mask have different sizes");
  }
  if (seed.isNull() || mask.isNull()) {
    return GrayImage();
  }

  GrayImage img(seed);
  if (connectivity == CONN4) {
    while (detail_slow::seedFillGray4SlowIteration(img, mask)) {
    }
  } else {
    while (detail_slow::seedFillGray8SlowIteration(img, mask)) {
    }
  }
  return img;
}
}  // namespace imageproc

#endif  // SCANTAILOR_IMAGEPROC_TESTS_SEEDFILLSLOW_H_
