// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SeedFill.h"

#include <stdexcept>

#include "GrayImage.h"
#include "SeedFillGeneric.h"

namespace imageproc {
namespace {
inline uint32_t fillWordHorizontally(uint32_t word, const uint32_t mask) {
  uint32_t prevWord;

  do {
    prevWord = word;
    word |= (word << 1) | (word >> 1);
    word &= mask;
  } while (word != prevWord);
  return word;
}

template <Connectivity Conn>
void seedFillIteration(BinaryImage& seed, const BinaryImage& mask) {
  const int w = seed.width();
  const int h = seed.height();
  const int seedWpl = seed.wordsPerLine();
  const int maskWpl = mask.wordsPerLine();
  const int lastWordIdx = (w - 1) >> 5;
  const uint32_t lastWordMask = ~uint32_t(0) << (((lastWordIdx + 1) << 5) - w);

  uint32_t* seedLine = seed.data();
  const uint32_t* maskLine = mask.data();
  const uint32_t* prevLine = seedLine;

  if constexpr (Conn == CONN8) {
    // prevLine[i + 1] on row 0 is not clipped on the reverse pass, so clip row 0 first.
    for (int i = 0; i <= lastWordIdx; ++i) {
      seedLine[i] &= maskLine[i];
    }
  }

  // Top to bottom.
  for (int y = 0; y < h; ++y, prevLine = seedLine, seedLine += seedWpl, maskLine += maskWpl) {
    uint32_t prevWord = 0;
    seedLine[lastWordIdx] &= lastWordMask;
    for (int i = 0; i <= lastWordIdx; ++i) {
      const uint32_t maskWord = (Conn == CONN8 && i == lastWordIdx) ? (maskLine[i] & lastWordMask) : maskLine[i];
      uint32_t word = prevLine[i];
      if constexpr (Conn == CONN8) {
        word |= (word << 1) | (word >> 1);
        word |= seedLine[i] | (prevWord << 31);
        if (i < lastWordIdx)
          word |= prevLine[i + 1] >> 31;
      } else {
        word |= seedLine[i] | (prevWord << 31);
      }
      word = fillWordHorizontally(word & maskWord, maskWord);
      seedLine[i] = word;
      prevWord = word;
    }
    if constexpr (Conn == CONN4) {
      seedLine[lastWordIdx] &= lastWordMask;
    }
  }

  // The forward pass leaves prevLine on the last row and both cursors one row past it.
  // Fixed without a test: decrementing after row zero formed invalid pointers — neither was dereferenced.
  for (int y = h; y > 0; --y) {
    seedLine -= seedWpl;
    maskLine -= maskWpl;
    uint32_t prevWord = 0;
    seedLine[lastWordIdx] &= lastWordMask;
    for (int i = lastWordIdx; i >= 0; --i) {
      const uint32_t maskWord = maskLine[i];
      uint32_t word = prevLine[i];
      if constexpr (Conn == CONN8) {
        word |= (word << 1) | (word >> 1);
        word |= seedLine[i] | (prevWord >> 31);
        if (i > 0)
          word |= prevLine[i - 1] << 31;
      } else {
        word |= seedLine[i] | (prevWord >> 31);
      }
      word = fillWordHorizontally(word & maskWord, maskWord);
      seedLine[i] = word;
      prevWord = word;
    }
    seedLine[lastWordIdx] &= lastWordMask;
    prevLine = seedLine;
  }
}

struct DarkestOp {
  uint8_t operator()(const uint8_t lhs, const uint8_t rhs) const noexcept { return lhs < rhs ? lhs : rhs; }
};

struct LightestOp {
  uint8_t operator()(const uint8_t lhs, const uint8_t rhs) const noexcept { return lhs > rhs ? lhs : rhs; }
};
}  // namespace

BinaryImage seedFill(const BinaryImage& seed, const BinaryImage& mask, const Connectivity connectivity) {
  if (seed.size() != mask.size()) {
    throw std::invalid_argument("seedFill: seed and mask have different sizes");
  }
  if (seed.isNull()) {
    return {};
  }

  BinaryImage prev;
  BinaryImage img(seed);

  do {
    prev = img;
    if (connectivity == CONN4) {
      seedFillIteration<CONN4>(img, mask);
    } else {
      seedFillIteration<CONN8>(img, mask);
    }
  } while (img != prev);
  return img;
}

GrayImage seedFillGray(const GrayImage& seed, const GrayImage& mask, const Connectivity connectivity) {
  GrayImage result(seed);
  seedFillGrayInPlace(result, mask, connectivity);
  return result;
}

void seedFillGrayInPlace(GrayImage& seed, const GrayImage& mask, const Connectivity connectivity) {
  if (seed.size() != mask.size()) {
    throw std::invalid_argument("seedFillGrayInPlace: seed and mask have different sizes");
  }

  if (seed.isNull()) {
    return;
  }

  seedFillGenericInPlace(DarkestOp{}, LightestOp{}, connectivity, seed.data(), seed.stride(), seed.size(), mask.data(),
                         mask.stride());
}
}  // namespace imageproc
