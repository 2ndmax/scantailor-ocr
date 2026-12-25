// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_SEEDFILLGENERIC_H_
#define SCANTAILOR_IMAGEPROC_SEEDFILLGENERIC_H_

#include <QSize>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "BinaryImage.h"
#include "Connectivity.h"
#include "FastQueue.h"

namespace imageproc {
namespace detail {
namespace seed_fill_generic {
struct HTransition {
  int westDelta;  // -1 or 0
  int eastDelta;  // 1 or 0

  HTransition(int westDelta_, int eastDelta_) : westDelta(westDelta_), eastDelta(eastDelta_) {}
};

struct VTransition {
  int northMask;  // 0 or ~0
  int southMask;  // 0 or ~0

  VTransition(int northMask_, int southMask_) : northMask(northMask_), southMask(southMask_) {}
};

// Compact 4-byte queue coordinate for images where max index fits in uint16_t (w, h <= 65536).
struct Coord16 {
  uint16_t x;
  uint16_t y;

  Coord16(const int x_, const int y_) : x(static_cast<uint16_t>(x_)), y(static_cast<uint16_t>(y_)) {}
};

// Fallback 8-byte queue coordinate for dimensions > 65536.
struct Coord32 {
  int x;
  int y;

  Coord32(const int x_, const int y_) : x(x_), y(y_) {}
};

void initHorTransitions(std::vector<HTransition>& transitions, int width);

void initVertTransitions(std::vector<VTransition>& transitions, int height);

template <typename T, typename SpreadOp, typename MaskOp>
void seedFillSingleLine(SpreadOp spreadOp,
                        MaskOp maskOp,
                        const int lineLen,
                        T* seed,
                        const int seedStride,
                        const T* mask,
                        const int maskStride) {
  if (lineLen == 0) {
    return;
  }

  *seed = maskOp(*seed, *mask);

  for (int i = 1; i < lineLen; ++i) {
    seed += seedStride;
    mask += maskStride;
    *seed = maskOp(*mask, spreadOp(*seed, seed[-seedStride]));
  }

  for (int i = 1; i < lineLen; ++i) {
    seed -= seedStride;
    mask -= maskStride;
    *seed = maskOp(*mask, spreadOp(*seed, seed[seedStride]));
  }
}

template <typename T, typename Coord, typename MaskOp>
inline void applyMaskAndEnqueue(MaskOp maskOp,
                                FastQueue<Coord>& queue,
                                uint32_t* inQueueLine,
                                T* const neighbor,
                                const T oldVal,
                                const T cand,
                                const T* const neighborMask,
                                const int x,
                                const int y) {
  // Safe without re-checking mask on unchanged cand because the forward pass already clipped every pixel with maskOp.
  const T newVal(maskOp(*neighborMask, cand));
  if (newVal != oldVal) {
    *neighbor = newVal;
    uint32_t& inQueueWord = inQueueLine[x >> 5];
    const uint32_t inQueueMask = (uint32_t(1) << 31) >> (x & 31);
    if (!(inQueueWord & inQueueMask)) {  // If not already in the queue.
      queue.push(Coord(x, y));
      inQueueWord |= inQueueMask;  // Mark as already in the queue.
    }
  }
}

template <typename T, typename Coord, typename SpreadOp, typename MaskOp>
inline void processNeighbor(SpreadOp spreadOp,
                            MaskOp maskOp,
                            FastQueue<Coord>& queue,
                            uint32_t* inQueueLine,
                            const T thisVal,
                            T* const neighbor,
                            const T* const neighborMask,
                            const int x,
                            const int y) {
  const T oldVal(*neighbor);
  const T cand(spreadOp(thisVal, oldVal));
  if (cand != oldVal) {
    applyMaskAndEnqueue(maskOp, queue, inQueueLine, neighbor, oldVal, cand, neighborMask, x, y);
  }
}

template <Connectivity Conn, typename T, typename Coord, typename SpreadOp, typename MaskOp>
void spreadBoundaryPixel(SpreadOp spreadOp,
                         MaskOp maskOp,
                         FastQueue<Coord>& queue,
                         T* const posSeed,
                         const ptrdiff_t seedStridePt,
                         const T* const posMask,
                         const ptrdiff_t maskStridePt,
                         uint32_t* const inQueueLine,
                         const ptrdiff_t iqStridePt,
                         const int px,
                         const int py,
                         const T thisVal,
                         const HTransition* hTransitions,
                         const VTransition* vTransitions) {
  const HTransition ht(hTransitions[px]);
  const VTransition vt(vTransitions[py]);

  const auto visit = [&](const int dx, const int vMask, const int yStep) {
    const ptrdiff_t vMaskPt = static_cast<ptrdiff_t>(vMask);
    const ptrdiff_t seedOff = (seedStridePt * yStep & vMaskPt) + dx;
    const ptrdiff_t maskOff = (maskStridePt * yStep & vMaskPt) + dx;
    const ptrdiff_t iqOff = iqStridePt * yStep & vMaskPt;
    processNeighbor(spreadOp, maskOp, queue, inQueueLine + iqOff, thisVal, posSeed + seedOff, posMask + maskOff,
                    px + dx, py + (yStep & vMask));
  };

  visit(ht.westDelta, 0, 0);
  visit(ht.eastDelta, 0, 0);
  visit(0, vt.northMask, -1);
  visit(0, vt.southMask, 1);
  if constexpr (Conn == CONN8) {
    visit(ht.westDelta, vt.northMask, -1);
    visit(ht.eastDelta, vt.northMask, -1);
    visit(ht.eastDelta, vt.southMask, 1);
    visit(ht.westDelta, vt.southMask, 1);
  }
}

template <Connectivity Conn, typename T, typename Coord, typename SpreadOp, typename MaskOp>
void spread(SpreadOp spreadOp,
            MaskOp maskOp,
            FastQueue<Coord>& queue,
            T* const seed,
            const int seedStride,
            const T* const mask,
            const int maskStride,
            const int w,
            const int h,
            uint32_t* const inQueueData,
            const int inQueueStride,
            const HTransition* hTransitions,
            const VTransition* vTransitions) {
  const ptrdiff_t seedStridePt = seedStride;
  const ptrdiff_t maskStridePt = maskStride;
  const ptrdiff_t iqStridePt = inQueueStride;

  while (!queue.empty()) {
    const Coord pos(queue.front());
    queue.pop();

    const int px = pos.x;
    const int py = pos.y;
    T* const posSeed = seed + py * seedStridePt + px;
    const T* const posMask = mask + py * maskStridePt + px;
    const T thisVal(*posSeed);
    uint32_t* const inQueueLine = inQueueData + py * iqStridePt;
    inQueueLine[px >> 5] &= ~((uint32_t(1) << 31) >> (px & 31));

    if (px > 0 && px < w - 1 && py > 0 && py < h - 1) {
      uint32_t* const iqNorth = inQueueLine - iqStridePt;
      uint32_t* const iqSouth = inQueueLine + iqStridePt;
      T* const seedNorth = posSeed - seedStridePt;
      T* const seedSouth = posSeed + seedStridePt;
      const T* const maskNorth = posMask - maskStridePt;
      const T* const maskSouth = posMask + maskStridePt;

      const auto visitInterior
          = [&](T* const nSeed, const T* const nMask, uint32_t* const nIqLine, const int nx, const int ny) {
              const T oldVal(*nSeed);
              const T cand(spreadOp(thisVal, oldVal));
              if (cand != oldVal) {
                applyMaskAndEnqueue(maskOp, queue, nIqLine, nSeed, oldVal, cand, nMask, nx, ny);
              }
            };

      visitInterior(posSeed - 1, posMask - 1, inQueueLine, px - 1, py);
      visitInterior(posSeed + 1, posMask + 1, inQueueLine, px + 1, py);
      visitInterior(seedNorth, maskNorth, iqNorth, px, py - 1);
      visitInterior(seedSouth, maskSouth, iqSouth, px, py + 1);
      if constexpr (Conn == CONN8) {
        visitInterior(seedNorth - 1, maskNorth - 1, iqNorth, px - 1, py - 1);
        visitInterior(seedNorth + 1, maskNorth + 1, iqNorth, px + 1, py - 1);
        visitInterior(seedSouth + 1, maskSouth + 1, iqSouth, px + 1, py + 1);
        visitInterior(seedSouth - 1, maskSouth - 1, iqSouth, px - 1, py + 1);
      }
      continue;
    }

    spreadBoundaryPixel<Conn>(spreadOp, maskOp, queue, posSeed, seedStridePt, posMask, maskStridePt, inQueueLine,
                              iqStridePt, px, py, thisVal, hTransitions, vTransitions);
  }
}  // spread

template <Connectivity Conn, typename T, typename Coord, typename SpreadOp, typename MaskOp>
void seedFillBackwardAndSpread(SpreadOp spreadOp,
                               MaskOp maskOp,
                               T* const seed,
                               const int seedStride,
                               const QSize size,
                               const T* const mask,
                               const int maskStride) {
  const int w = size.width();
  const int h = size.height();
  const ptrdiff_t seedStridePt = seedStride;
  const ptrdiff_t maskStridePt = maskStride;

  FastQueue<Coord> queue;
  BinaryImage inQueue(size, WHITE);
  uint32_t* const inQueueData = inQueue.data();
  const int inQueueStride = inQueue.wordsPerLine();
  const ptrdiff_t iqStridePt = inQueueStride;
  std::vector<HTransition> hTransitions;
  std::vector<VTransition> vTransitions;
  initHorTransitions(hTransitions, w);
  initVertTransitions(vTransitions, h);

  T* seedLine = seed + (h - 1) * seedStridePt;
  const T* maskLine = mask + (h - 1) * maskStridePt;
  uint32_t* inQueueLine = inQueueData + (h - 1) * iqStridePt;

  // Bottom to top.
  // Handle the bottom row (y == h - 1) using the boundary transition tables.
  {
    const int y = h - 1;
    const VTransition vt(vTransitions[y]);
    for (int x = w - 1; x >= 0; --x) {
      const HTransition ht(hTransitions[x]);
      T* const pBaseSeed = seedLine + x;
      const T* const pBaseMask = maskLine + x;
      T* const pEastSeed = pBaseSeed + ht.eastDelta;
      T* const pSouthSeed = pBaseSeed + (seedStridePt & static_cast<ptrdiff_t>(vt.southMask));

      const T newVal = [&]() {
        if constexpr (Conn == CONN4) {
          return maskOp(*pBaseMask, spreadOp(*pBaseSeed, spreadOp(*pEastSeed, *pSouthSeed)));
        } else {
          T* const pSouthWestSeed = pSouthSeed + ht.westDelta;
          T* const pSouthEastSeed = pSouthSeed + ht.eastDelta;
          return maskOp(*pBaseMask, spreadOp(*pBaseSeed, spreadOp(spreadOp(*pEastSeed, *pSouthEastSeed),
                                                                  spreadOp(*pSouthSeed, *pSouthWestSeed))));
        }
      }();
      if (newVal == *pBaseSeed) {
        continue;
      }
      *pBaseSeed = newVal;

      const int southYDelta = 1 & vt.southMask;
      const T* pEastMask = pBaseMask + ht.eastDelta;
      const T* pSouthMask = pBaseMask + (maskStridePt & static_cast<ptrdiff_t>(vt.southMask));
      uint32_t* const pSouthIqLine = inQueueLine + (iqStridePt & static_cast<ptrdiff_t>(vt.southMask));
      processNeighbor(spreadOp, maskOp, queue, inQueueLine, newVal, pEastSeed, pEastMask, x + ht.eastDelta, y);
      processNeighbor(spreadOp, maskOp, queue, pSouthIqLine, newVal, pSouthSeed, pSouthMask, x, y + southYDelta);
      if constexpr (Conn == CONN8) {
        processNeighbor(spreadOp, maskOp, queue, pSouthIqLine, newVal, pSouthSeed + ht.eastDelta,
                        pSouthMask + ht.eastDelta, x + ht.eastDelta, y + southYDelta);
        processNeighbor(spreadOp, maskOp, queue, pSouthIqLine, newVal, pSouthSeed + ht.westDelta,
                        pSouthMask + ht.westDelta, x + ht.westDelta, y + southYDelta);
      }
    }
  }

  for (int y = h - 2; y >= 0; --y) {
    // Fixed without a test: avoid decrementing row pointers before row 0 after y == 0 — un-dereferenced pointer
    // underflow is UB that standard release tests cannot trap. Starting from h - 2 decrements only to row 0.
    T* const southSeedLine = seedLine;
    const T* const southMaskLine = maskLine;
    uint32_t* const southIqLine = inQueueLine;
    seedLine -= seedStridePt;
    maskLine -= maskStridePt;
    inQueueLine -= iqStridePt;

    if (w == 1) {
      const T baseSeed = seedLine[0];
      const T cand = spreadOp(baseSeed, southSeedLine[0]);
      if (cand != baseSeed) {
        const T newVal = maskOp(maskLine[0], cand);
        if (newVal != baseSeed) {
          seedLine[0] = newVal;
          processNeighbor(spreadOp, maskOp, queue, southIqLine, newVal, southSeedLine, southMaskLine, 0, y + 1);
        }
      }
      continue;
    }

    // Right edge (x == w - 1).
    {
      const int x = w - 1;
      const T baseSeed = seedLine[x];
      const T neigh = (Conn == CONN4) ? southSeedLine[x] : spreadOp(southSeedLine[x], southSeedLine[x - 1]);
      const T cand = spreadOp(baseSeed, neigh);
      if (cand != baseSeed) {
        const T newVal = maskOp(maskLine[x], cand);
        if (newVal != baseSeed) {
          seedLine[x] = newVal;
          processNeighbor(spreadOp, maskOp, queue, southIqLine, newVal, southSeedLine + x, southMaskLine + x, x, y + 1);
          if constexpr (Conn == CONN8) {
            processNeighbor(spreadOp, maskOp, queue, southIqLine, newVal, southSeedLine + x - 1, southMaskLine + x - 1,
                            x - 1, y + 1);
          }
        }
      }
    }

    // Interior (1 <= x <= w - 2): no transition tables or bitmasks.
    if constexpr (Conn == CONN4) {
      T eastSeed = seedLine[w - 1];
      for (int x = w - 2; x >= 1; --x) {
        const T baseSeed = seedLine[x];
        const T cand = spreadOp(baseSeed, spreadOp(eastSeed, southSeedLine[x]));
        if (cand != baseSeed) {
          const T newVal = maskOp(maskLine[x], cand);
          if (newVal != baseSeed) {
            seedLine[x] = newVal;
            eastSeed = newVal;
            processNeighbor(spreadOp, maskOp, queue, inQueueLine, newVal, seedLine + x + 1, maskLine + x + 1, x + 1, y);
            processNeighbor(spreadOp, maskOp, queue, southIqLine, newVal, southSeedLine + x, southMaskLine + x, x,
                            y + 1);
            continue;
          }
        }
        eastSeed = baseSeed;
      }
    } else {
      T eastSeed = seedLine[w - 1];
      T southRight = southSeedLine[w - 1];
      T southCenter = southSeedLine[w - 2];
      for (int x = w - 2; x >= 1; --x) {
        const T baseSeed = seedLine[x];
        const T southLeft = southSeedLine[x - 1];
        const T neigh = spreadOp(spreadOp(eastSeed, southRight), spreadOp(southCenter, southLeft));
        const T cand = spreadOp(baseSeed, neigh);
        if (cand != baseSeed) {
          const T newVal = maskOp(maskLine[x], cand);
          if (newVal != baseSeed) {
            seedLine[x] = newVal;
            eastSeed = newVal;
            processNeighbor(spreadOp, maskOp, queue, inQueueLine, newVal, seedLine + x + 1, maskLine + x + 1, x + 1, y);
            processNeighbor(spreadOp, maskOp, queue, southIqLine, newVal, southSeedLine + x, southMaskLine + x, x,
                            y + 1);
            processNeighbor(spreadOp, maskOp, queue, southIqLine, newVal, southSeedLine + x + 1, southMaskLine + x + 1,
                            x + 1, y + 1);
            processNeighbor(spreadOp, maskOp, queue, southIqLine, newVal, southSeedLine + x - 1, southMaskLine + x - 1,
                            x - 1, y + 1);
            // Neighbors in the south row may have been updated by processNeighbor above.
            southRight = southSeedLine[x];
            southCenter = southSeedLine[x - 1];
            continue;
          }
        }
        eastSeed = baseSeed;
        southRight = southCenter;
        southCenter = southLeft;
      }
    }

    // Left edge (x == 0).
    {
      const T baseSeed = seedLine[0];
      const T neigh = (Conn == CONN4) ? spreadOp(seedLine[1], southSeedLine[0])
                                      : spreadOp(spreadOp(seedLine[1], southSeedLine[1]), southSeedLine[0]);
      const T cand = spreadOp(baseSeed, neigh);
      if (cand != baseSeed) {
        const T newVal = maskOp(maskLine[0], cand);
        if (newVal != baseSeed) {
          seedLine[0] = newVal;
          processNeighbor(spreadOp, maskOp, queue, inQueueLine, newVal, seedLine + 1, maskLine + 1, 1, y);
          processNeighbor(spreadOp, maskOp, queue, southIqLine, newVal, southSeedLine, southMaskLine, 0, y + 1);
          if constexpr (Conn == CONN8) {
            processNeighbor(spreadOp, maskOp, queue, southIqLine, newVal, southSeedLine + 1, southMaskLine + 1, 1,
                            y + 1);
          }
        }
      }
    }
  }

  spread<Conn>(spreadOp, maskOp, queue, seed, seedStride, mask, maskStride, w, h, inQueueData, inQueueStride,
               hTransitions.data(), vTransitions.data());
}

template <Connectivity Conn, typename T, typename Coord, typename SpreadOp, typename MaskOp>
void seedFillImplWithCoord(SpreadOp spreadOp,
                           MaskOp maskOp,
                           T* const seed,
                           const int seedStride,
                           const QSize size,
                           const T* const mask,
                           const int maskStride) {
  const int w = size.width();
  const int h = size.height();

  if constexpr (Conn == CONN8) {
    if (w == 1) {
      seedFillSingleLine(spreadOp, maskOp, h, seed, seedStride, mask, maskStride);
      return;
    } else if (h == 1) {
      seedFillSingleLine(spreadOp, maskOp, w, seed, 1, mask, 1);
      return;
    }
  }

  T* seedLine = seed;
  const T* maskLine = mask;
  T* prevLine = seedLine;

  // Top to bottom.
  if constexpr (Conn == CONN4) {
    for (int y = 0; y < h; ++y) {
      int x = 0;
      T prev(maskOp(maskLine[x], spreadOp(seedLine[x], prevLine[x])));
      seedLine[x] = prev;
      while (++x < w) {
        prev = maskOp(maskLine[x], spreadOp(prev, spreadOp(seedLine[x], prevLine[x])));
        seedLine[x] = prev;
      }
      prevLine = seedLine;
      seedLine += seedStride;
      maskLine += maskStride;
    }
  } else {
    seedLine[0] = maskOp(seedLine[0], maskLine[0]);
    for (int x = 1; x < w; ++x) {
      seedLine[x] = maskOp(maskLine[x], spreadOp(seedLine[x], seedLine[x - 1]));
    }
    for (int y = 1; y < h; ++y) {
      seedLine += seedStride;
      maskLine += maskStride;
      T prevSeed = maskOp(maskLine[0], spreadOp(seedLine[0], spreadOp(prevLine[0], prevLine[1])));
      seedLine[0] = prevSeed;
      T aboveLeft = prevLine[0];
      T aboveCenter = prevLine[1];
      for (int x = 1; x < w - 1; ++x) {
        const T aboveRight = prevLine[x + 1];
        const T aboveVal = spreadOp(spreadOp(aboveLeft, aboveCenter), aboveRight);
        prevSeed = maskOp(maskLine[x], spreadOp(spreadOp(seedLine[x], prevSeed), aboveVal));
        seedLine[x] = prevSeed;
        aboveLeft = aboveCenter;
        aboveCenter = aboveRight;
      }
      seedLine[w - 1]
          = maskOp(maskLine[w - 1], spreadOp(spreadOp(seedLine[w - 1], prevSeed), spreadOp(aboveCenter, aboveLeft)));
      prevLine = seedLine;
    }
  }

  seedFillBackwardAndSpread<Conn, T, Coord>(spreadOp, maskOp, seed, seedStride, size, mask, maskStride);
}

template <Connectivity Conn, typename T, typename SpreadOp, typename MaskOp>
void seedFillImpl(SpreadOp spreadOp,
                  MaskOp maskOp,
                  T* const seed,
                  const int seedStride,
                  const QSize size,
                  const T* const mask,
                  const int maskStride) {
  constexpr int kMaxCoord16Dim = static_cast<int>(std::numeric_limits<uint16_t>::max()) + 1;
  if (size.width() <= kMaxCoord16Dim && size.height() <= kMaxCoord16Dim) {
    seedFillImplWithCoord<Conn, T, Coord16>(spreadOp, maskOp, seed, seedStride, size, mask, maskStride);
  } else {
    seedFillImplWithCoord<Conn, T, Coord32>(spreadOp, maskOp, seed, seedStride, size, mask, maskStride);
  }
}  // seedFillImpl
}  // namespace seed_fill_generic
}  // namespace detail


/**
 * The following pseudocode illustrates the principle of a seed-fill algorithm:
 * [code]
 * do {
 *   foreach (<point at x, y>) {
 *     val = maskOp(mask[x, y], seed[x, y]);
 *     foreach (<neighbor at nx, ny>) {
 *       seed[nx, ny] = maskOp(mask[nx, ny], spreadOp(seed[nx, ny], val));
 *     }
 *   }
 * } while (<changes to seed were made on this iteration>);
 * [/code]
 *
 * \param spreadOp A functor or a pointer to a free function that can be called with
 *        two arguments of type T and return the bigger or the smaller of the two.
 * \param maskOp Same as spreadOp, but the opposite operation.
 * \param conn Determines whether to spread values to 4 or 8 eight immediate neighbors.
 * \param[in,out] seed Pointer to the seed buffer.
 * \param seedStride The size of a row in the seed buffer, in terms of the number of T objects.
 * \param size Dimensions of the seed and the mask buffers.
 * \param mask Pointer to the mask data.
 * \param maskStride The size of a row in the mask buffer, in terms of the number of T objects.
 *
 * This code is an implementation of the hybrid grayscale restoration algorithm described in:
 * Morphological Grayscale Reconstruction in Image Analysis:
 * Applications and Efficient Algorithms, technical report 91-16, Harvard Robotics Laboratory,
 * November 1991, IEEE Transactions on Image Processing, Vol. 2, No. 2, pp. 176-201, April 1993.\n
 */
template <typename T, typename SpreadOp, typename MaskOp>
void seedFillGenericInPlace(SpreadOp spreadOp,
                            MaskOp maskOp,
                            Connectivity conn,
                            T* seed,
                            int seedStride,
                            QSize size,
                            const T* mask,
                            int maskStride) {
  if (size.isEmpty()) {
    return;
  }

  if (conn == CONN4) {
    detail::seed_fill_generic::seedFillImpl<CONN4>(spreadOp, maskOp, seed, seedStride, size, mask, maskStride);
  } else {
    assert(conn == CONN8);
    detail::seed_fill_generic::seedFillImpl<CONN8>(spreadOp, maskOp, seed, seedStride, size, mask, maskStride);
  }
}
}  // namespace imageproc

#endif  // ifndef SCANTAILOR_IMAGEPROC_SEEDFILLGENERIC_H_
