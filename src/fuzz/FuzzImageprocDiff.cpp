// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// F10: differential fuzzing of imageproc algorithms (fast vs. slow / tight vs. padded strides).
// Input layout:
//   byte 0     mode (0: seedFillGray vs seedFillGraySlow,
//                    1: seedFillGenericInPlace min/max tight vs padded strides,
//                    2: binary seedFill vs grayscale seedFillGray,
//                    3: seedFillGenericInPlace max/min tight vs padded strides)
//   byte 1     flags (bit 0: CONN8 instead of CONN4, bits 1-2: extra seed stride pad,
//                     bits 3-4: extra mask stride pad, bit 5: quantize values to 0..9)
//   byte 2     width - 1  (1..32)
//   byte 3     height - 1 (1..32)
//   the rest   alternating seed and mask bytes (missing bytes default to 0)
//
// Seeds: corpus/imageproc_diff.

#include <BinaryImage.h>
#include <Connectivity.h>
#include <GrayImage.h>
#include <Grayscale.h>
#include <SeedFill.h>
#include <SeedFillGeneric.h>

#include <QSize>
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "FuzzSetup.h"
#include "../imageproc/tests/SeedFillSlow.h"

using namespace imageproc;

namespace {

constexpr size_t HEADER_SIZE = 4;

void checkSeedFillGrayVsSlow(const Connectivity conn,
                             const int w,
                             const int h,
                             const bool smallRange,
                             const uint8_t* payload,
                             const size_t payloadSize) {
  GrayImage seed(QSize(w, h));
  GrayImage mask(QSize(w, h));
  size_t idx = 0;
  for (int y = 0; y < h; ++y) {
    uint8_t* sLine = seed.data() + y * seed.stride();
    uint8_t* mLine = mask.data() + y * mask.stride();
    for (int x = 0; x < w; ++x) {
      uint8_t sv = (idx < payloadSize) ? payload[idx++] : 0;
      uint8_t mv = (idx < payloadSize) ? payload[idx++] : 0;
      if (smallRange) {
        sv %= 10;
        mv %= 10;
      }
      sLine[x] = sv;
      mLine[x] = mv;
    }
  }

  const GrayImage fast = seedFillGray(seed, mask, conn);
  const GrayImage slow = seedFillGraySlow(seed, mask, conn);
  if (fast != slow) {
    std::abort();
  }
}

template <typename SpreadOp, typename MaskOp>
void checkGenericStrides(SpreadOp spreadOp,
                         MaskOp maskOp,
                         const Connectivity conn,
                         const int w,
                         const int h,
                         const int padSeed,
                         const int padMask,
                         const bool smallRange,
                         const uint8_t* payload,
                         const size_t payloadSize) {
  const int seedStride = w + padSeed;
  const int maskStride = w + padMask;
  constexpr uint8_t seedSentinel = 0x55;
  constexpr uint8_t maskSentinel = 0xAA;

  std::vector<uint8_t> seedTight(static_cast<size_t>(w) * h, 0);
  std::vector<uint8_t> maskTight(static_cast<size_t>(w) * h, 0);
  std::vector<uint8_t> seedPadded(static_cast<size_t>(seedStride) * h, seedSentinel);
  std::vector<uint8_t> maskPadded(static_cast<size_t>(maskStride) * h, maskSentinel);

  size_t idx = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      uint8_t sv = (idx < payloadSize) ? payload[idx++] : 0;
      uint8_t mv = (idx < payloadSize) ? payload[idx++] : 0;
      if (smallRange) {
        sv %= 10;
        mv %= 10;
      }
      seedTight[static_cast<size_t>(y) * w + x] = sv;
      maskTight[static_cast<size_t>(y) * w + x] = mv;
      seedPadded[static_cast<size_t>(y) * seedStride + x] = sv;
      maskPadded[static_cast<size_t>(y) * maskStride + x] = mv;
    }
  }

  seedFillGenericInPlace(spreadOp, maskOp, conn, seedTight.data(), w, QSize(w, h), maskTight.data(), w);
  seedFillGenericInPlace(spreadOp, maskOp, conn, seedPadded.data(), seedStride, QSize(w, h), maskPadded.data(),
                         maskStride);

  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (seedTight[static_cast<size_t>(y) * w + x] != seedPadded[static_cast<size_t>(y) * seedStride + x]) {
        std::abort();
      }
    }
    for (int x = w; x < seedStride; ++x) {
      if (seedPadded[static_cast<size_t>(y) * seedStride + x] != seedSentinel) {
        std::abort();
      }
    }
  }
}

void checkBinaryVsGray(const Connectivity conn,
                       const int w,
                       const int h,
                       const uint8_t* payload,
                       const size_t payloadSize) {
  GrayImage graySeed(QSize(w, h));
  GrayImage grayMask(QSize(w, h));
  size_t idx = 0;
  for (int y = 0; y < h; ++y) {
    uint8_t* sLine = graySeed.data() + y * graySeed.stride();
    uint8_t* mLine = grayMask.data() + y * grayMask.stride();
    for (int x = 0; x < w; ++x) {
      const uint8_t sv = (idx < payloadSize) ? payload[idx++] : 0;
      const uint8_t mv = (idx < payloadSize) ? payload[idx++] : 0;
      sLine[x] = (sv & 1) ? 0xFF : 0x00;
      mLine[x] = (mv & 1) ? 0xFF : 0x00;
    }
  }

  const BinaryImage binSeed(graySeed, 128);
  const BinaryImage binMask(grayMask, 128);
  const BinaryImage binFill = seedFill(binSeed, binMask, conn);
  const GrayImage grayFill = seedFillGray(graySeed, grayMask, conn);
  if (grayFill != GrayImage(binFill.toQImage())) {
    std::abort();
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, const size_t size) {
  if (size < HEADER_SIZE) {
    return 0;
  }

  const uint8_t mode = data[0] % 4;
  const uint8_t flags = data[1];
  const Connectivity conn = (flags & 1) ? CONN8 : CONN4;
  const int padSeed = 1 + ((flags >> 1) & 3);
  const int padMask = 1 + ((flags >> 3) & 3);
  const bool smallRange = (flags & 0x20) != 0;
  const int w = 1 + (data[2] % 32);
  const int h = 1 + (data[3] % 32);
  const uint8_t* payload = data + HEADER_SIZE;
  const size_t payloadSize = size - HEADER_SIZE;

  switch (mode) {
    case 0:
      checkSeedFillGrayVsSlow(conn, w, h, smallRange, payload, payloadSize);
      break;
    case 1:
      checkGenericStrides([](uint8_t a, uint8_t b) { return std::min(a, b); },
                          [](uint8_t a, uint8_t b) { return std::max(a, b); }, conn, w, h, padSeed, padMask, smallRange,
                          payload, payloadSize);
      break;
    case 2:
      checkBinaryVsGray(conn, w, h, payload, payloadSize);
      break;
    default:
      checkGenericStrides([](uint8_t a, uint8_t b) { return std::max(a, b); },
                          [](uint8_t a, uint8_t b) { return std::min(a, b); }, conn, w, h, padSeed, padMask, smallRange,
                          payload, payloadSize);
      break;
  }

  return 0;
}
