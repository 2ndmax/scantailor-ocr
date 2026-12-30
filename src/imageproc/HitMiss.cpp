// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Morphology.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

#include "BinaryImage.h"
#include "ParallelFor.h"
#include "RasterOp.h"

namespace imageproc {
namespace morphology_detail {
void adjustToFit(const QRect& fitInto, QRect& fitAndAdjust, QRect& adjustOnly);
}
using morphology_detail::adjustToFit;
struct HitMissTerm {
  int dy;
  int wordShift;        // floor(dx / 32)
  int bitShift;         // dx - 32 * wordShift, always in [0, 31]
  uint32_t invertMask;  // 0 for hit (black = 1), ~0 for miss (white = 0)
  bool isHit;
};

struct HitMissOffsetShift {
  int dy;
  int wordShift;  // floor(dx / 32)
  int bitShift;   // dx - 32 * wordShift, always in [0, 31]
};

inline void decomposeShift32(const int dx, int& wordShift, int& bitShift) {
  // Compute floor division by 32 via unsigned masking so exact negative multiples (e.g. -32)
  // never trigger a wrong quotient adjustment under MSVC 19.51.
  const int64_t x = static_cast<int64_t>(dx);
  bitShift = static_cast<int>(static_cast<uint64_t>(x) & uint64_t(31));
  wordShift = static_cast<int>((x - bitShift) / 32);
}

inline uint32_t lastWordValidMask(const int width) {
  const int rem = width & 31;
  return (rem == 0) ? ~uint32_t(0) : (~uint32_t(0) << (32 - rem));
}

inline uint32_t readWordSafe(const uint32_t* const line,
                             const int64_t wordIdx,
                             const int numWords,
                             const uint32_t lastWordMask,
                             const uint32_t fillWord) {
  if ((wordIdx < 0) || (wordIdx >= numWords)) {
    return fillWord;
  }
  if (wordIdx == numWords - 1) {
    return (line[wordIdx] & lastWordMask) | (fillWord & ~lastWordMask);
  }
  return line[wordIdx];
}

struct HitMissShiftedInterior {
  ptrdiff_t offset;
  int lshift;
  int rshift;
};

struct HitMissCompiledInterior {
  std::vector<ptrdiff_t> alignedHits;
  std::vector<ptrdiff_t> alignedMisses;
  std::vector<HitMissShiftedInterior> shiftedHits;
  std::vector<HitMissShiftedInterior> shiftedMisses;
};

struct HitMissPlan {
  std::vector<HitMissTerm> terms;
  uint32_t fillWord = 0;
  bool surroundingsHit = false;  // true iff srcSurroundings == BLACK
  int64_t minDy = 0;
  int64_t maxDy = 0;
  int64_t minWordOffset = 0;
  int64_t maxWordOffset = 0;
  bool hasTerms = false;

  void init(const BWColor srcSurroundings, const std::vector<QPoint>& hits, const std::vector<QPoint>& misses) {
    surroundingsHit = (srcSurroundings == BLACK);
    fillWord = surroundingsHit ? ~uint32_t(0) : uint32_t(0);
    if (hits.empty() && misses.empty()) {
      hasTerms = false;
      return;
    }
    hasTerms = true;
    std::vector<HitMissTerm> hitTerms;
    std::vector<HitMissTerm> missTerms;
    hitTerms.reserve(hits.size());
    missTerms.reserve(misses.size());

    minDy = std::numeric_limits<int64_t>::max();
    maxDy = std::numeric_limits<int64_t>::min();
    minWordOffset = std::numeric_limits<int64_t>::max();
    maxWordOffset = std::numeric_limits<int64_t>::min();

    const auto addTerm = [&](const QPoint& pt, const bool isHit) {
      int wordShift = 0;
      int bitShift = 0;
      decomposeShift32(pt.x(), wordShift, bitShift);
      HitMissTerm term{pt.y(), wordShift, bitShift, isHit ? uint32_t(0) : ~uint32_t(0), isHit};
      minDy = std::min<int64_t>(minDy, term.dy);
      maxDy = std::max<int64_t>(maxDy, term.dy);
      minWordOffset = std::min<int64_t>(minWordOffset, term.wordShift);
      maxWordOffset = std::max<int64_t>(maxWordOffset, static_cast<int64_t>(term.wordShift) + (bitShift > 0 ? 1 : 0));
      if (isHit) {
        hitTerms.push_back(term);
      } else {
        missTerms.push_back(term);
      }
    };

    for (const QPoint& pt : hits) {
      addTerm(pt, true);
    }
    for (const QPoint& pt : misses) {
      addTerm(pt, false);
    }

    // Prefer word-aligned terms close to the origin first, and alternate hit/miss so
    // solid white words exit on term 0 and solid black words exit on term 1.
    const auto termLess = [](const HitMissTerm& a, const HitMissTerm& b) {
      const bool aAligned = (a.bitShift == 0);
      const bool bAligned = (b.bitShift == 0);
      if (aAligned != bAligned) {
        return aAligned;
      }
      const int64_t aDy = std::llabs(static_cast<int64_t>(a.dy));
      const int64_t bDy = std::llabs(static_cast<int64_t>(b.dy));
      if (aDy != bDy) {
        return aDy < bDy;
      }
      const int64_t aWx = std::llabs(static_cast<int64_t>(a.wordShift));
      const int64_t bWx = std::llabs(static_cast<int64_t>(b.wordShift));
      if (aWx != bWx) {
        return aWx < bWx;
      }
      return a.bitShift < b.bitShift;
    };
    std::sort(hitTerms.begin(), hitTerms.end(), termLess);
    std::sort(missTerms.begin(), missTerms.end(), termLess);

    terms.reserve(hitTerms.size() + missTerms.size());
    size_t hi = 0;
    size_t mi = 0;
    while ((hi < hitTerms.size()) || (mi < missTerms.size())) {
      if (hi < hitTerms.size()) {
        terms.push_back(hitTerms[hi++]);
      }
      if (mi < missTerms.size()) {
        terms.push_back(missTerms[mi++]);
      }
    }
  }

  HitMissCompiledInterior compileInterior(const int srcWpl) const {
    HitMissCompiledInterior out;
    for (const HitMissTerm& t : terms) {
      const ptrdiff_t offset = static_cast<ptrdiff_t>(t.dy) * srcWpl + t.wordShift;
      if (t.bitShift == 0) {
        if (t.isHit) {
          out.alignedHits.push_back(offset);
        } else {
          out.alignedMisses.push_back(offset);
        }
      } else {
        const HitMissShiftedInterior st{offset, t.bitShift, 32 - t.bitShift};
        if (t.isHit) {
          out.shiftedHits.push_back(st);
        } else {
          out.shiftedMisses.push_back(st);
        }
      }
    }
    return out;
  }

  bool isRowAlwaysEmpty(const int y, const int height) const {
    for (const HitMissTerm& term : terms) {
      const int64_t sy = static_cast<int64_t>(y) + term.dy;
      if (((sy < 0) || (sy >= height)) && (term.isHit != surroundingsHit)) {
        return true;
      }
    }
    return false;
  }
};

inline uint32_t evalHitMissWordInterior(const uint32_t* const p, const HitMissCompiledInterior& c) {
  uint32_t match = ~uint32_t(0);
  const ptrdiff_t* const ah = c.alignedHits.data();
  const size_t ahCount = c.alignedHits.size();
  const ptrdiff_t* const am = c.alignedMisses.data();
  const size_t amCount = c.alignedMisses.size();

  if ((ahCount > 0) && (amCount > 0)) {
    match = p[ah[0]] & ~p[am[0]];
    if (match == 0) {
      return 0;
    }
    for (size_t i = 1; i < ahCount; ++i) {
      match &= p[ah[i]];
    }
    for (size_t i = 1; i < amCount; ++i) {
      match &= ~p[am[i]];
    }
    if (match == 0) {
      return 0;
    }
  } else {
    for (size_t i = 0; i < ahCount; ++i) {
      match &= p[ah[i]];
    }
    for (size_t i = 0; i < amCount; ++i) {
      match &= ~p[am[i]];
    }
    if (match == 0) {
      return 0;
    }
  }

  const HitMissShiftedInterior* const sh = c.shiftedHits.data();
  const size_t shCount = c.shiftedHits.size();
  for (size_t i = 0; i < shCount; ++i) {
    const HitMissShiftedInterior& t = sh[i];
    match &= (p[t.offset] << t.lshift) | (p[t.offset + 1] >> t.rshift);
    if (match == 0) {
      return 0;
    }
  }

  const HitMissShiftedInterior* const sm = c.shiftedMisses.data();
  const size_t smCount = c.shiftedMisses.size();
  for (size_t i = 0; i < smCount; ++i) {
    const HitMissShiftedInterior& t = sm[i];
    match &= ~((p[t.offset] << t.lshift) | (p[t.offset + 1] >> t.rshift));
    if (match == 0) {
      return 0;
    }
  }

  return match;
}

template <typename RowGetter>
inline uint32_t evalHitMissWordSafe(const RowGetter& getRow,
                                    const int height,
                                    const int numWords,
                                    const uint32_t lastWordMask,
                                    const HitMissPlan& plan,
                                    const int y,
                                    const int w,
                                    const uint32_t initialMask) {
  uint32_t match = initialMask;
  if (match == 0) {
    return 0;
  }
  for (const HitMissTerm& t : plan.terms) {
    const int64_t sy = static_cast<int64_t>(y) + t.dy;
    uint32_t word;
    if ((sy < 0) || (sy >= height)) {
      word = plan.fillWord;
    } else {
      const uint32_t* const line = getRow(sy);
      const int64_t sw = static_cast<int64_t>(w) + t.wordShift;
      const uint32_t w0 = readWordSafe(line, sw, numWords, lastWordMask, plan.fillWord);
      if (t.bitShift == 0) {
        word = w0;
      } else {
        const uint32_t w1 = readWordSafe(line, sw + 1, numWords, lastWordMask, plan.fillWord);
        word = (w0 << t.bitShift) | (w1 >> (32 - t.bitShift));
      }
    }
    match &= (word ^ t.invertMask);
    if (match == 0) {
      return 0;
    }
  }
  return match;
}

inline void scatterMatchWord(uint32_t* const dstRow,
                             const int numWords,
                             const int w,
                             const uint32_t match,
                             const HitMissOffsetShift& rep) {
  const int64_t dw = static_cast<int64_t>(w) + rep.wordShift;
  if (rep.bitShift == 0) {
    if ((dw >= 0) && (dw < numWords)) {
      dstRow[dw] |= match;
    }
  } else {
    if ((dw >= 0) && (dw < numWords)) {
      dstRow[dw] |= (match >> rep.bitShift);
    }
    const int64_t dw1 = dw + 1;
    if ((dw1 >= 0) && (dw1 < numWords)) {
      dstRow[dw1] |= (match << (32 - rep.bitShift));
    }
  }
}

struct HitMissRowContext {
  const uint32_t* srcData;
  int srcWpl;
  int height;
  int numWords;
  uint32_t lastWordMask;
  int safeBeginWord;
  int safeEndWord;
  const HitMissPlan* plan;
  const HitMissCompiledInterior* interior;
};

template <bool CheckLastWord, typename RowGetter, typename EmitWord>
inline void evalHitMissSafeWordRange(const HitMissRowContext& ctx,
                                     const RowGetter& getSrcRow,
                                     const int y,
                                     const int wBegin,
                                     const int wEnd,
                                     const EmitWord& emitWord) {
  for (int w = wBegin; w < wEnd; ++w) {
    uint32_t validMask = ~uint32_t(0);
    if constexpr (CheckLastWord) {
      if (w == ctx.numWords - 1) {
        validMask = ctx.lastWordMask;
      }
    }
    emitWord(w, evalHitMissWordSafe(getSrcRow, ctx.height, ctx.numWords, ctx.lastWordMask, *ctx.plan, y, w, validMask));
  }
}

template <typename RowGetter, typename EmitWord>
inline void evalHitMissRowWords(const HitMissRowContext& ctx,
                                const RowGetter& getSrcRow,
                                const int y,
                                const bool interiorY,
                                const EmitWord& emitWord) {
  if (!interiorY || (ctx.safeBeginWord >= ctx.safeEndWord)) {
    evalHitMissSafeWordRange<true>(ctx, getSrcRow, y, 0, ctx.numWords, emitWord);
    return;
  }

  evalHitMissSafeWordRange<false>(ctx, getSrcRow, y, 0, ctx.safeBeginWord, emitWord);

  const uint32_t* const srcLine = ctx.srcData + static_cast<ptrdiff_t>(y) * ctx.srcWpl;
  for (int w = ctx.safeBeginWord; w < ctx.safeEndWord; ++w) {
    emitWord(w, evalHitMissWordInterior(srcLine + w, *ctx.interior));
  }

  evalHitMissSafeWordRange<true>(ctx, getSrcRow, y, ctx.safeEndWord, ctx.numWords, emitWord);
}

BinaryImage hitMissMatch(const BinaryImage& src,
                         const BWColor srcSurroundings,
                         const std::vector<QPoint>& hits,
                         const std::vector<QPoint>& misses) {
  if (src.isNull()) {
    return BinaryImage();
  }

  const int width = src.width();
  const int height = src.height();
  const int srcWpl = src.wordsPerLine();
  const int numWords = (width + 31) / 32;
  const uint32_t lastWordMask = lastWordValidMask(width);

  BinaryImage dst(src.size());
  HitMissPlan plan;
  plan.init(srcSurroundings, hits, misses);
  if (!plan.hasTerms) {
    dst.fill(WHITE);  // No matches.
    return dst;
  }

  const uint32_t* const srcData = src.data();
  uint32_t* const dstData = dst.data();
  const int dstWpl = dst.wordsPerLine();
  const HitMissCompiledInterior interior = plan.compileInterior(srcWpl);
  const auto getSrcRow = [&](const int64_t sy) { return srcData + static_cast<ptrdiff_t>(sy) * srcWpl; };

  const int64_t safeBeginY = std::clamp<int64_t>(-plan.minDy, 0, height);
  const int64_t safeEndY = std::clamp<int64_t>(static_cast<int64_t>(height) - plan.maxDy, 0, height);
  const int safeBeginWord = static_cast<int>(std::clamp<int64_t>(-plan.minWordOffset, 0, numWords));
  const int safeEndWord
      = static_cast<int>(std::clamp<int64_t>(static_cast<int64_t>(numWords) - 1 - plan.maxWordOffset, 0, numWords - 1));
  const HitMissRowContext rowCtx{
      srcData, srcWpl, height, numWords, lastWordMask, safeBeginWord, safeEndWord, &plan, &interior,
  };

  // Keep tiny images serial to avoid thread-creation overhead.
  parallelFor(
      height,
      [&](const int yBegin, const int yEnd) {
        for (int y = yBegin; y < yEnd; ++y) {
          uint32_t* const dstLine = dstData + static_cast<ptrdiff_t>(y) * dstWpl;
          if (plan.isRowAlwaysEmpty(y, height)) {
            std::memset(dstLine, 0, static_cast<size_t>(numWords) * sizeof(uint32_t));
            continue;
          }

          const bool interiorY = (y >= safeBeginY) && (y < safeEndY);
          evalHitMissRowWords(rowCtx, getSrcRow, y, interiorY,
                              [dstLine](const int w, const uint32_t match) { dstLine[w] = match; });
        }
      },
      64);

  return dst;
}  // hitMissMatch

BinaryImage hitMissMatch(const BinaryImage& src,
                         const BWColor srcSurroundings,
                         const char* const pattern,
                         const int patternWidth,
                         const int patternHeight,
                         const QPoint& patternOrigin) {
  if ((pattern == nullptr) || (patternWidth <= 0) || (patternHeight <= 0)) {
    throw std::invalid_argument("hitMissMatch: invalid pattern");
  }

  std::vector<QPoint> hits;
  std::vector<QPoint> misses;

  const char* p = pattern;
  for (int y = 0; y < patternHeight; ++y) {
    for (int x = 0; x < patternWidth; ++x, ++p) {
      switch (*p) {
        case 'X':
          hits.push_back(QPoint(x, y) - patternOrigin);
          break;
        case ' ':
          misses.push_back(QPoint(x, y) - patternOrigin);
          break;
        case '?':
          break;
        default:
          throw std::invalid_argument("hitMissMatch: invalid character in pattern");
      }
    }
  }
  return hitMissMatch(src, srcSurroundings, hits, misses);
}

BinaryImage hitMissReplace(const BinaryImage& src,
                           const BWColor srcSurroundings,
                           const char* const pattern,
                           const int patternWidth,
                           const int patternHeight) {
  BinaryImage dst(src);

  hitMissReplaceInPlace(dst, srcSurroundings, pattern, patternWidth, patternHeight);
  return dst;
}

struct HitMissReplacePattern {
  bool hasReplacements = false;
  std::vector<QPoint> hits;
  std::vector<QPoint> misses;
  std::vector<QPoint> whiteToBlack;
  std::vector<QPoint> blackToWhite;
};

HitMissReplacePattern parseHitMissReplacePattern(const char* const pattern,
                                                 const int patternWidth,
                                                 const int patternHeight) {
  if ((pattern == nullptr) || (patternWidth <= 0) || (patternHeight <= 0)) {
    throw std::invalid_argument("hitMissReplace: invalid pattern");
  }

  HitMissReplacePattern parsed;
  // It's better to have the origin at one of the replacement positions.
  // Otherwise we may miss a partially outside-of-image match because
  // the origin point was outside of the image as well.
  const size_t patternLen = static_cast<size_t>(patternWidth) * static_cast<size_t>(patternHeight);
  const auto* const minusPos = static_cast<const char*>(memchr(pattern, '-', patternLen));
  const auto* const plusPos = static_cast<const char*>(memchr(pattern, '+', patternLen));
  const char* originPos = nullptr;
  if (minusPos && plusPos) {
    originPos = std::min(minusPos, plusPos);
  } else if (minusPos) {
    originPos = minusPos;
  } else if (plusPos) {
    originPos = plusPos;
  } else {
    // No replacements requested - nothing to do.
    return parsed;
  }

  parsed.hasReplacements = true;
  const QPoint origin(static_cast<int>((originPos - pattern) % patternWidth),
                      static_cast<int>((originPos - pattern) / patternWidth));

  const char* p = pattern;
  for (int y = 0; y < patternHeight; ++y) {
    for (int x = 0; x < patternWidth; ++x, ++p) {
      switch (*p) {
        case '-':
          parsed.blackToWhite.push_back(QPoint(x, y) - origin);
          // fall through
        case 'X':
          parsed.hits.push_back(QPoint(x, y) - origin);
          break;
        case '+':
          parsed.whiteToBlack.push_back(QPoint(x, y) - origin);
          // fall through
        case ' ':
          parsed.misses.push_back(QPoint(x, y) - origin);
          break;
        case '?':
          break;
        default:
          throw std::invalid_argument("hitMissReplace: invalid character in pattern");
      }
    }
  }
  return parsed;
}

struct HitMissReplaceOffsets {
  std::vector<HitMissOffsetShift> setOffsets;
  std::vector<HitMissOffsetShift> clearOffsets;
  int64_t minRepY = std::numeric_limits<int64_t>::max();
  int64_t maxRepY = std::numeric_limits<int64_t>::min();
};

void appendReplaceOffsets(const std::vector<QPoint>& points,
                          std::vector<HitMissOffsetShift>& dst,
                          int64_t& minRepY,
                          int64_t& maxRepY) {
  dst.reserve(points.size());
  for (const QPoint& offset : points) {
    int wordShift = 0;
    int bitShift = 0;
    decomposeShift32(offset.x(), wordShift, bitShift);
    dst.push_back({offset.y(), wordShift, bitShift});
    minRepY = std::min<int64_t>(minRepY, offset.y());
    maxRepY = std::max<int64_t>(maxRepY, offset.y());
  }
}

HitMissReplaceOffsets compileHitMissReplaceOffsets(const std::vector<QPoint>& whiteToBlack,
                                                   const std::vector<QPoint>& blackToWhite) {
  HitMissReplaceOffsets compiled;
  appendReplaceOffsets(whiteToBlack, compiled.setOffsets, compiled.minRepY, compiled.maxRepY);
  appendReplaceOffsets(blackToWhite, compiled.clearOffsets, compiled.minRepY, compiled.maxRepY);
  return compiled;
}

void applyHitMissReplaceFallback(BinaryImage& img, const BWColor srcSurroundings, const HitMissReplacePattern& parsed) {
  const BinaryImage matches(hitMissMatch(img, srcSurroundings, parsed.hits, parsed.misses));
  const QRect rect(img.rect());

  for (const QPoint& offset : parsed.whiteToBlack) {
    QRect srcRect(rect);
    QRect dstRect(rect.translated(offset));
    adjustToFit(rect, dstRect, srcRect);
    rasterOp<RopOr<RopSrc, RopDst>>(img, dstRect, matches, srcRect.topLeft());
  }

  for (const QPoint& offset : parsed.blackToWhite) {
    QRect srcRect(rect);
    QRect dstRect(rect.translated(offset));
    adjustToFit(rect, dstRect, srcRect);
    rasterOp<RopSubtract<RopDst, RopSrc>>(img, dstRect, matches, srcRect.topLeft());
  }
}

struct HitMissSliceHalo {
  int64_t dstBeginY = 0;
  int64_t dstEndY = 0;
  int64_t matchBeginY = 0;
  int64_t matchEndY = 0;
  int64_t topBeginY = 0;
  int64_t bottomBeginY = 0;
  std::vector<uint32_t> topHalo;
  std::vector<uint32_t> bottomHalo;
};

void copyHaloRows(std::vector<uint32_t>& dst,
                  const uint32_t* const imgData,
                  const int imgWpl,
                  const int64_t beginY,
                  const int64_t endY,
                  const size_t planeWords) {
  const int64_t count = endY - beginY;
  dst.resize(static_cast<size_t>(count) * planeWords);
  for (int64_t r = 0; r < count; ++r) {
    std::memcpy(dst.data() + static_cast<size_t>(r) * planeWords, imgData + static_cast<ptrdiff_t>(beginY + r) * imgWpl,
                planeWords * sizeof(uint32_t));
  }
}

std::vector<HitMissSliceHalo> buildHitMissSliceHalos(const uint32_t* const imgData,
                                                     const int imgWpl,
                                                     const int height,
                                                     const int slices,
                                                     const size_t planeWords,
                                                     const HitMissPlan& plan,
                                                     const HitMissReplaceOffsets& offsets) {
  // Copy boundary halo rows once before workers start so every slice reads unmodified input
  // while writing exclusively to its own disjoint destination rows [dstBeginY, dstEndY).
  std::vector<HitMissSliceHalo> sliceHalos(static_cast<size_t>(slices));
  for (int s = 0; s < slices; ++s) {
    HitMissSliceHalo& sh = sliceHalos[static_cast<size_t>(s)];
    sh.dstBeginY = static_cast<int64_t>(height) * s / slices;
    sh.dstEndY = static_cast<int64_t>(height) * (s + 1) / slices;
    sh.matchBeginY = std::clamp<int64_t>(sh.dstBeginY - offsets.maxRepY, 0, height);
    sh.matchEndY = std::clamp<int64_t>(sh.dstEndY - offsets.minRepY, 0, height);
    if (sh.matchBeginY >= sh.matchEndY) {
      continue;
    }

    const int64_t readBeginY = std::clamp<int64_t>(sh.matchBeginY + plan.minDy, 0, height);
    const int64_t readEndY = std::clamp<int64_t>(sh.matchEndY - 1 + plan.maxDy + 1, 0, height);

    const int64_t topEndY = std::min(readEndY, sh.dstBeginY);
    if (readBeginY < topEndY) {
      sh.topBeginY = readBeginY;
      copyHaloRows(sh.topHalo, imgData, imgWpl, readBeginY, topEndY, planeWords);
    }

    const int64_t bottomBeginY = std::max(readBeginY, sh.dstEndY);
    if (bottomBeginY < readEndY) {
      sh.bottomBeginY = bottomBeginY;
      copyHaloRows(sh.bottomHalo, imgData, imgWpl, bottomBeginY, readEndY, planeWords);
    }
  }
  return sliceHalos;
}

class HitMissSliceRing {
 public:
  HitMissSliceRing(const int64_t dstBeginY,
                   const int64_t dstEndY,
                   const int64_t ringSize,
                   const int numWords,
                   const uint32_t lastWordMask)
      : m_dstBeginY(dstBeginY),
        m_dstEndY(dstEndY),
        m_ringSize(ringSize),
        m_numWords(numWords),
        m_planeWords(static_cast<size_t>(numWords)),
        m_slotStride(2 * static_cast<size_t>(numWords)),
        m_lastWordMask(lastWordMask),
        m_storage(static_cast<size_t>(ringSize) * m_slotStride, 0),
        m_dirty(static_cast<size_t>(ringSize), 0) {}

  void recordMatch(const HitMissReplaceOffsets& offsets, const int64_t y, const int w, const uint32_t match) {
    scatterOffsets(offsets.setOffsets, 0, y, w, match);
    scatterOffsets(offsets.clearOffsets, m_planeWords, y, w, match);
  }

  void flushRow(uint32_t* const imgData, const int imgWpl, const int64_t dstY) {
    const size_t slot = static_cast<size_t>((dstY - m_dstBeginY) % m_ringSize);
    if (!m_dirty[slot]) {
      return;
    }
    uint32_t* const setRow = m_storage.data() + slot * m_slotStride;
    uint32_t* const clearRow = setRow + m_planeWords;
    uint32_t* const dstLine = imgData + static_cast<ptrdiff_t>(dstY) * imgWpl;
    for (int w = 0; w < m_numWords; ++w) {
      const uint32_t s = setRow[w];
      const uint32_t c = clearRow[w];
      if (s | c) {
        const uint32_t validMask = (w == m_numWords - 1) ? m_lastWordMask : ~uint32_t(0);
        const uint32_t oldWord = dstLine[w];
        // Apply whiteToBlack (OR) first and blackToWhite (AND NOT) second to preserve original precedence.
        const uint32_t newWord = ((oldWord | s) & ~c) & validMask;
        dstLine[w] = (oldWord & ~validMask) | newWord;
        setRow[w] = 0;
        clearRow[w] = 0;
      }
    }
    m_dirty[slot] = 0;
  }

 private:
  void scatterOffsets(const std::vector<HitMissOffsetShift>& offsets,
                      const size_t planeOffset,
                      const int64_t y,
                      const int w,
                      const uint32_t match) {
    for (const HitMissOffsetShift& rep : offsets) {
      const int64_t dstY = y + rep.dy;
      if ((dstY >= m_dstBeginY) && (dstY < m_dstEndY)) {
        const size_t slot = static_cast<size_t>((dstY - m_dstBeginY) % m_ringSize);
        m_dirty[slot] = 1;
        scatterMatchWord(m_storage.data() + slot * m_slotStride + planeOffset, m_numWords, w, match, rep);
      }
    }
  }

  int64_t m_dstBeginY;
  int64_t m_dstEndY;
  int64_t m_ringSize;
  int m_numWords;
  size_t m_planeWords;
  size_t m_slotStride;
  uint32_t m_lastWordMask;
  // Single contiguous buffer for pending OR (set) and AND-NOT (clear) words across ringSize rows.
  std::vector<uint32_t> m_storage;
  std::vector<uint8_t> m_dirty;
};

struct HitMissReplaceContext {
  uint32_t* imgData;
  HitMissRowContext rowCtx;
  const HitMissReplaceOffsets* offsets;
  int64_t lagY;
  int64_t ringSize;
};

void runHitMissReplaceSlice(const HitMissReplaceContext& ctx, const HitMissSliceHalo& slice) {
  if ((slice.dstBeginY >= slice.dstEndY) || (slice.matchBeginY >= slice.matchEndY)) {
    return;
  }

  const int numWords = ctx.rowCtx.numWords;
  const int height = ctx.rowCtx.height;
  const int imgWpl = ctx.rowCtx.srcWpl;
  const HitMissPlan& plan = *ctx.rowCtx.plan;

  const auto getSrcRow = [&](const int64_t sy) -> const uint32_t* {
    if (sy < slice.dstBeginY) {
      return slice.topHalo.data() + static_cast<ptrdiff_t>(sy - slice.topBeginY) * numWords;
    }
    if (sy >= slice.dstEndY) {
      return slice.bottomHalo.data() + static_cast<ptrdiff_t>(sy - slice.bottomBeginY) * numWords;
    }
    return ctx.imgData + static_cast<ptrdiff_t>(sy) * imgWpl;
  };

  const int64_t safeBeginY = std::clamp<int64_t>(slice.dstBeginY - plan.minDy, slice.matchBeginY, slice.matchEndY);
  const int64_t safeEndY = std::clamp<int64_t>(slice.dstEndY - plan.maxDy, slice.matchBeginY, slice.matchEndY);
  HitMissSliceRing ring(slice.dstBeginY, slice.dstEndY, ctx.ringSize, numWords, ctx.rowCtx.lastWordMask);

  int64_t nextFlushY = slice.dstBeginY;
  for (int64_t y = slice.matchBeginY; y < slice.matchEndY; ++y) {
    const int yi = static_cast<int>(y);
    if (!plan.isRowAlwaysEmpty(yi, height)) {
      const bool interiorY = (y >= safeBeginY) && (y < safeEndY);
      evalHitMissRowWords(ctx.rowCtx, getSrcRow, yi, interiorY, [&](const int w, const uint32_t match) {
        if (match != 0) {
          ring.recordMatch(*ctx.offsets, y, w, match);
        }
      });
    }

    // Flush destination rows that can no longer be read or written by future match rows.
    const int64_t flushEnd = std::min<int64_t>(slice.dstEndY - 1, y + ctx.lagY);
    while (nextFlushY <= flushEnd) {
      ring.flushRow(ctx.imgData, imgWpl, nextFlushY++);
    }
  }
  while (nextFlushY < slice.dstEndY) {
    ring.flushRow(ctx.imgData, imgWpl, nextFlushY++);
  }
}

void hitMissReplaceInPlace(BinaryImage& img,
                           const BWColor srcSurroundings,
                           const char* const pattern,
                           const int patternWidth,
                           const int patternHeight) {
  const HitMissReplacePattern parsed = parseHitMissReplacePattern(pattern, patternWidth, patternHeight);
  if (!parsed.hasReplacements || img.isNull()) {
    return;
  }

  const int width = img.width();
  const int height = img.height();
  const int imgWpl = img.wordsPerLine();
  const int numWords = (width + 31) / 32;
  const uint32_t lastWordMask = lastWordValidMask(width);

  HitMissPlan plan;
  plan.init(srcSurroundings, parsed.hits, parsed.misses);
  if (!plan.hasTerms) {
    return;
  }

  const HitMissReplaceOffsets offsets = compileHitMissReplaceOffsets(parsed.whiteToBlack, parsed.blackToWhite);
  const int64_t lagY = std::min(plan.minDy, offsets.minRepY);
  const int64_t ringSize = offsets.maxRepY - lagY + 1;

  // For huge-offset patterns, keep the general match-then-apply path to bound temporary row buffers.
  constexpr int64_t kMaxRingRows = 32;
  if ((ringSize <= 0) || (ringSize > kMaxRingRows)) {
    applyHitMissReplaceFallback(img, srcSurroundings, parsed);
    return;
  }

  // Detach once before reading and writing through raw pointers.
  uint32_t* const imgData = img.data();
  const HitMissCompiledInterior interior = plan.compileInterior(imgWpl);
  const int safeBeginWord = static_cast<int>(std::clamp<int64_t>(-plan.minWordOffset, 0, numWords));
  const int safeEndWord
      = static_cast<int>(std::clamp<int64_t>(static_cast<int64_t>(numWords) - 1 - plan.maxWordOffset, 0, numWords - 1));
  const HitMissReplaceContext ctx{
      imgData,  {imgData, imgWpl, height, numWords, lastWordMask, safeBeginWord, safeEndWord, &plan, &interior},
      &offsets, lagY,
      ringSize,
  };

  const int threads = ThreadBudget::threadsForCurrentTask();
  constexpr int kMinRowsPerSlice = 64;
  const int slices = std::clamp(std::min(threads, height / kMinRowsPerSlice), 1, 64);
  if (slices <= 1) {
    HitMissSliceHalo full;
    full.dstBeginY = 0;
    full.dstEndY = height;
    full.matchBeginY = 0;
    full.matchEndY = height;
    runHitMissReplaceSlice(ctx, full);
    return;
  }

  const std::vector<HitMissSliceHalo> sliceHalos
      = buildHitMissSliceHalos(imgData, imgWpl, height, slices, static_cast<size_t>(numWords), plan, offsets);
  parallelFor(
      slices,
      [&](const int sBegin, const int sEnd) {
        for (int s = sBegin; s < sEnd; ++s) {
          runHitMissReplaceSlice(ctx, sliceHalos[static_cast<size_t>(s)]);
        }
      },
      1);
}
}  // namespace imageproc
