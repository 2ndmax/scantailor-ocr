// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SkewFinder.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "BinaryImage.h"
#include "BitOps.h"
#include "Constants.h"
#include "ReduceThreshold.h"
#include "Shear.h"

namespace imageproc {
namespace {
// Evaluates spatial coherence between alternating vertical strips of the sheared image.
// Strip width scales with the horizontal/vertical resolution ratio so strips cover comparable
// physical width across anisotropic scans. Real text lines span multiple strips and move
// together row-to-row (coherence near 1); random noise and localized fragments stay near 0.
double calcSpatialCoherence(const BinaryImage& image, const double resolutionRatio) {
  const int width = image.width();
  const int height = image.height();
  if ((width <= 0) || (height <= 1)) {
    return 0.0;
  }
  int stripWidth = (resolutionRatio >= 1.5) ? 32 : ((resolutionRatio <= (2.0 / 3.0)) ? 8 : 16);
  if ((stripWidth == 32) && (width <= 32)) {
    stripWidth = 16;
  }
  const uint32_t* line = image.data();
  const int wpl = image.wordsPerLine();
  const int lastWordIdx = (width - 1) >> 5;
  const uint32_t lastWordMask = ~uint32_t(0) << (31 - ((width - 1) & 31));

  double sumEvenSq = 0.0;
  double sumOddSq = 0.0;
  double cross = 0.0;
  int lastEvenBlack = 0;
  int lastOddBlack = 0;
  for (int y = 0; y < height; ++y, line += wpl) {
    int evenBlack = 0;
    int oddBlack = 0;
    if (stripWidth == 32) {
      int i = 0;
      for (; i != lastWordIdx; ++i) {
        if ((i & 1) == 0) {
          evenBlack += countNonZeroBits(line[i]);
        } else {
          oddBlack += countNonZeroBits(line[i]);
        }
      }
      const uint32_t lastWord = line[i] & lastWordMask;
      if ((i & 1) == 0) {
        evenBlack += countNonZeroBits(lastWord);
      } else {
        oddBlack += countNonZeroBits(lastWord);
      }
    } else {
      const uint32_t evenMask = (stripWidth == 8) ? 0xFF00FF00u : 0xFFFF0000u;
      const uint32_t oddMask = (stripWidth == 8) ? 0x00FF00FFu : 0x0000FFFFu;
      int i = 0;
      for (; i != lastWordIdx; ++i) {
        const uint32_t word = line[i];
        evenBlack += countNonZeroBits(word & evenMask);
        oddBlack += countNonZeroBits(word & oddMask);
      }
      const uint32_t lastWord = line[i] & lastWordMask;
      evenBlack += countNonZeroBits(lastWord & evenMask);
      oddBlack += countNonZeroBits(lastWord & oddMask);
    }

    if (y != 0) {
      const double dE = evenBlack - lastEvenBlack;
      const double dO = oddBlack - lastOddBlack;
      sumEvenSq += dE * dE;
      sumOddSq += dO * dO;
      cross += dE * dO;
    }
    lastEvenBlack = evenBlack;
    lastOddBlack = oddBlack;
  }

  const double denom = sumEvenSq + sumOddSq;
  return (denom > 0.0) ? std::max(0.0, 2.0 * cross / denom) : 0.0;
}

double calcProjectionScore(const BinaryImage& image) {
  const int width = image.width();
  const int height = image.height();
  if ((width <= 0) || (height <= 1)) {
    return 0.0;
  }
  const uint32_t* line = image.data();
  const int wpl = image.wordsPerLine();
  const int lastWordIdx = (width - 1) >> 5;
  const uint32_t lastWordMask = ~uint32_t(0) << (31 - ((width - 1) & 31));

  double score = 0.0;
  int lastLineBlackPixels = 0;
  for (int y = 0; y < height; ++y, line += wpl) {
    int numBlackPixels = 0;
    int i = 0;
    for (; i != lastWordIdx; ++i) {
      numBlackPixels += countNonZeroBits(line[i]);
    }
    numBlackPixels += countNonZeroBits(line[i] & lastWordMask);

    if (y != 0) {
      const double diff = numBlackPixels - lastLineBlackPixels;
      score += diff * diff;
    }
    lastLineBlackPixels = numBlackPixels;
  }
  return score;
}

// Evaluates off-peak confidence strictly on a single image resolution so scores from different
// reduction levels are never mixed and narrow text-block peaks do not inflate their own baseline.
double evalOffPeakConfidence(const BinaryImage& src,
                             BinaryImage& dst,
                             const double bestAngle,
                             const double bestScore,
                             const double bestCoherence,
                             const int bestCoarseStep,
                             const double maxAngle,
                             const int numSteps,
                             const double coarseStep,
                             const double resolutionRatio) {
  // Keep the peak-exclusion window invariant in pixel-shear space (atan(r * tan(2 deg))),
  // floored at half a coarse step so tiny ratios never pull the peak bin into the baseline.
  const double offPeakRadius = std::max(
      0.5 * coarseStep, std::atan(resolutionRatio * std::tan(2.0 * constants::DEG2RAD)) / constants::DEG2RAD);
  const double xCenter = 0.5 * dst.width();
  double sumOffPeak = 0.0;
  double maxOffPeak = 0.0;
  int numOffPeak = 0;
  for (int step = 0; step < numSteps; ++step) {
    const double angle = -maxAngle + step * coarseStep;
    if (std::abs(angle - bestAngle) > offPeakRadius) {
      vShearFromTo(src, dst, std::tan(angle * constants::DEG2RAD) / resolutionRatio, xCenter, WHITE);
      const double score = calcProjectionScore(dst);
      sumOffPeak += score;
      maxOffPeak = std::max(maxOffPeak, score);
      ++numOffPeak;
    }
  }
  if (numOffPeak == 0) {
    // Fallback when m_maxAngle <= offPeakRadius leaves no grid angle outside the exclusion window.
    for (int step = 0; step < numSteps; ++step) {
      if (step != bestCoarseStep) {
        const double angle = -maxAngle + step * coarseStep;
        vShearFromTo(src, dst, std::tan(angle * constants::DEG2RAD) / resolutionRatio, xCenter, WHITE);
        const double score = calcProjectionScore(dst);
        sumOffPeak += score;
        maxOffPeak = std::max(maxOffPeak, score);
        ++numOffPeak;
      }
    }
  }
  // Drop the single highest off-peak sample so an isolated harmonic beat peak from regular
  // line spacing does not inflate the background baseline.
  if ((numOffPeak > 1) && (sumOffPeak > maxOffPeak)) {
    sumOffPeak -= maxOffPeak;
    --numOffPeak;
  }
  if ((numOffPeak > 0) && (sumOffPeak > 0.0)) {
    return std::max(0.0, bestScore / (sumOffPeak / numOffPeak) - 1.0) * bestCoherence;
  }
  return 0.0;
}
}  // namespace

const double Skew::GOOD_CONFIDENCE = 2.0;

const double SkewFinder::DEFAULT_MAX_ANGLE = 7.0;

const double SkewFinder::DEFAULT_MIN_ANGLE = 0.1;

const double SkewFinder::DEFAULT_ACCURACY = 0.1;

const int SkewFinder::DEFAULT_COARSE_REDUCTION = 2;

const int SkewFinder::DEFAULT_FINE_REDUCTION = 1;

const double SkewFinder::LOW_SCORE = 1000.0;

SkewFinder::SkewFinder()
    : m_maxAngle(DEFAULT_MAX_ANGLE),
      m_minAngle(DEFAULT_MIN_ANGLE),
      m_accuracy(DEFAULT_ACCURACY),
      m_resolutionRatio(1.0),
      m_coarseReduction(DEFAULT_COARSE_REDUCTION),
      m_fineReduction(DEFAULT_FINE_REDUCTION) {}

void SkewFinder::setMaxAngle(const double maxAngle) {
  if (!std::isfinite(maxAngle) || (maxAngle < 0.0) || (maxAngle > 45.0)) {
    throw std::invalid_argument("SkewFinder: max skew angle is invalid");
  }
  m_maxAngle = maxAngle;
}

void SkewFinder::setMinAngle(double minAngle) {
  if (!std::isfinite(minAngle) || (minAngle < 0.0) || (minAngle > m_maxAngle)) {
    throw std::invalid_argument("SkewFinder: min skew angle is invalid");
  }
  m_minAngle = minAngle;
}

void SkewFinder::setDesiredAccuracy(const double accuracy) {
  if (!std::isfinite(accuracy) || (accuracy <= 0.0)) {
    throw std::invalid_argument("SkewFinder: accuracy is invalid");
  }
  m_accuracy = accuracy;
}

void SkewFinder::setCoarseReduction(const int reduction) {
  if (reduction < 0) {
    throw std::invalid_argument("SkewFinder: coarse reduction is invalid");
  }
  m_coarseReduction = reduction;
}

void SkewFinder::setFineReduction(const int reduction) {
  if (reduction < 0) {
    throw std::invalid_argument("SkewFinder: fine reduction is invalid");
  }
  m_fineReduction = reduction;
}

void SkewFinder::setResolutionRatio(const double ratio) {
  // NaN comes from a DPI of 0 / 0 and passes "ratio <= 0".
  if (!std::isfinite(ratio) || (ratio <= 0.0)) {
    throw std::invalid_argument("SkewFinder: resolution ratio is invalid");
  }
  m_resolutionRatio = ratio;
}

namespace {
constexpr double coarseStep = 1.0;  // degrees
void reduceToLevel(ReduceThreshold& image, int from, int to, int initialThreshold = 1) {
  for (int i = from; i < to; ++i) {
    image.reduce(i == 0 ? initialThreshold : 2);
  }
}

struct CoarseSearch {
  double angle;
  double score;
  int step;
  int count;
  double sum;
};

template <typename Score>
CoarseSearch searchCoarse(double maxAngle, Score scoreAt) {
  // Coarse linear search.
  double sumCoarseScores = 0.0;
  double bestCoarseScore = 0.0;
  double bestCoarseAngle = -maxAngle;
  int bestCoarseStep = 0;
  const int numSteps = static_cast<int>(std::floor((2.0 * maxAngle) / coarseStep)) + 1;
  for (int step = 0; step < numSteps; ++step) {
    const double angle = -maxAngle + step * coarseStep;
    const double score = scoreAt(angle);
    sumCoarseScores += score;
    if (score > bestCoarseScore) {
      bestCoarseAngle = angle;
      bestCoarseScore = score;
      bestCoarseStep = step;
    }
  }

  return {bestCoarseAngle, bestCoarseScore, bestCoarseStep, numSteps, sumCoarseScores};
}

struct FineSearch {
  double angle;
  double score;
  double initialPlus;
  double initialMinus;
  bool needsShear;
};

template <typename Score>
FineSearch searchFine(double bestCoarseAngle, double maxAngle, double accuracy, Score scoreAt) {
  double anglePlus = std::min(maxAngle, bestCoarseAngle + 0.5 * coarseStep);
  double angleMinus = std::max(-maxAngle, bestCoarseAngle - 0.5 * coarseStep);
  double scorePlus = scoreAt(anglePlus);
  double scoreMinus = scoreAt(angleMinus);
  bool lastEvaluatedPlus = false;
  const double fineScore1 = scorePlus;
  const double fineScore2 = scoreMinus;
  while (anglePlus - angleMinus > accuracy) {
    if (scorePlus > scoreMinus) {
      angleMinus = 0.5 * (anglePlus + angleMinus);
      scoreMinus = scoreAt(angleMinus);
      lastEvaluatedPlus = false;
    } else if (scorePlus < scoreMinus) {
      anglePlus = 0.5 * (anglePlus + angleMinus);
      scorePlus = scoreAt(anglePlus);
      lastEvaluatedPlus = true;
    } else {
      // This protects us from unreasonably low accuracy.
      break;
    }
  }

  const bool bestIsPlus = (scorePlus > scoreMinus);
  const double bestAngle = bestIsPlus ? anglePlus : angleMinus;
  const double bestScore = bestIsPlus ? scorePlus : scoreMinus;

  return {bestAngle, bestScore, fineScore1, fineScore2, bestIsPlus != lastEvaluatedPlus};
}

double relativePeak(double best, double sum, int count) {
  return count > 1 && sum > 0.0 ? std::max(0.0, best / sum * count - 1.0) : 0.0;
}
}  // namespace

Skew SkewFinder::findSkew(const BinaryImage& image) const {
  if (image.isNull()) {
    throw std::invalid_argument("SkewFinder: null image was provided");
  }

  ReduceThreshold coarseReduced(image);
  const int minReduction = std::min(m_coarseReduction, m_fineReduction);
  reduceToLevel(coarseReduced, 0, minReduction);

  ReduceThreshold fineReduced(coarseReduced.image());

  reduceToLevel(coarseReduced, minReduction, m_coarseReduction);

  BinaryImage skewed(coarseReduced.image().size());

  const auto coarse = searchCoarse(m_maxAngle, [&](double angle) { return process(coarseReduced, skewed, angle); });
  if (m_accuracy >= coarseStep) {
    if (std::abs(coarse.angle) < m_minAngle) {
      return Skew(0.0, Skew::GOOD_CONFIDENCE);
    }
    if (coarse.score <= LOW_SCORE) {
      return Skew(-coarse.angle, 0.0);
    }

    return Skew(-coarse.angle, relativePeak(coarse.score, coarse.sum, coarse.count));
  }
  reduceToLevel(fineReduced, minReduction, m_fineReduction);

  if (m_coarseReduction != m_fineReduction) {
    skewed = BinaryImage(fineReduced.image().size());
  }

  const auto fine = searchFine(coarse.angle, m_maxAngle, m_accuracy,
                               [&](double angle) { return process(fineReduced, skewed, angle); });
  const double bestAngle = fine.angle;
  const double bestScore = fine.score;
  if (std::abs(bestAngle) < m_minAngle) {
    return Skew(0.0, Skew::GOOD_CONFIDENCE);
  }
  if (bestScore <= LOW_SCORE) {
    return Skew(-bestAngle, 0.0);  // Zero confidence.
  }

  if (m_coarseReduction == m_fineReduction) {
    if (coarse.count > 1) {
      return Skew(-bestAngle, relativePeak(bestScore, coarse.sum, coarse.count));
    }
    return Skew(-bestAngle,
                relativePeak(bestScore, coarse.sum + fine.initialPlus + fine.initialMinus, coarse.count + 2));
  }
  if (fine.needsShear) {
    const double tg = std::tan(bestAngle * constants::DEG2RAD);
    vShearFromTo(fineReduced, skewed, tg / m_resolutionRatio, 0.5 * skewed.width(), WHITE);
  }
  const double fineCoherence = calcSpatialCoherence(skewed, m_resolutionRatio);

  if (coarse.count == 1) {
    // Keep all three scores at fine resolution. The first coarse angle is also the initial lower bound.
    return Skew(-bestAngle,
                relativePeak(bestScore, fine.initialMinus + fine.initialPlus + fine.initialMinus, 3) * fineCoherence);
  }
  double confidence = evalOffPeakConfidence(fineReduced.image(), skewed, bestAngle, bestScore, fineCoherence,
                                            coarse.step, m_maxAngle, coarse.count, coarseStep, m_resolutionRatio);
  // Confirm on a majority-denoised reduction (first threshold 3 suppresses isolated pixel noise
  // that ReduceThreshold(1) amplifies as 2x2 blocks) strictly on that single resolution level.
  if ((confidence < Skew::GOOD_CONFIDENCE) && (m_coarseReduction > 0)) {
    ReduceThreshold denoised(image);
    reduceToLevel(denoised, 0, m_coarseReduction, 3);
    BinaryImage denoisedSkewed(denoised.image().size());
    const double tg = std::tan(bestAngle * constants::DEG2RAD);
    vShearFromTo(denoised.image(), denoisedSkewed, tg / m_resolutionRatio, 0.5 * denoisedSkewed.width(), WHITE);
    const double denoisedScore = calcProjectionScore(denoisedSkewed);
    if (denoisedScore > LOW_SCORE) {
      const double denoisedCoherence = calcSpatialCoherence(denoisedSkewed, m_resolutionRatio);
      const double denoisedConfidence
          = evalOffPeakConfidence(denoised.image(), denoisedSkewed, bestAngle, denoisedScore, denoisedCoherence,
                                  coarse.step, m_maxAngle, coarse.count, coarseStep, m_resolutionRatio);
      confidence = std::max(confidence, denoisedConfidence);
    }
  }

  return Skew(-bestAngle, confidence);
}

double SkewFinder::process(const BinaryImage& src, BinaryImage& dst, const double angle) const {
  const double tg = std::tan(angle * constants::DEG2RAD);
  const double xCenter = 0.5 * dst.width();
  vShearFromTo(src, dst, tg / m_resolutionRatio, xCenter, WHITE);
  return calcScore(dst);
}

double SkewFinder::calcScore(const BinaryImage& image) {
  return calcProjectionScore(image);
}

Skew SkewFinder::findSkewFromTopEdge(const BinaryImage& image) const {
  if (image.isNull()) {
    throw std::invalid_argument("SkewFinder: null image was provided");
  }
  const int width = image.width();
  const int height = image.height();
  if (width < 10 || height < 10) {
    return Skew(0.0, 0.0);
  }
  // Look at top portion (dark background -> page).
  const int maxSearchHeight = std::min(height / 3, 200);
  const int wpl = image.wordsPerLine();
  const uint32_t* data = image.data();

  std::vector<double> xs;
  std::vector<double> ys;
  const int colStep = std::max(1, width / 80);
  for (int col = colStep; col < width - colStep; col += colStep) {
    const int wordIdx = col >> 5;
    const int bitIdx = 31 - (col & 31);
    int edgeY = -1;
    int blackCount = 0;
    const int window = 3;
    for (int y = 0; y < maxSearchHeight; ++y) {
      const uint32_t word = data[y * wpl + wordIdx];
      const int black = (word >> bitIdx) & 1;
      blackCount += black;
      if (y >= window) {
        const uint32_t prevWord = data[(y - window) * wpl + wordIdx];
        blackCount -= (prevWord >> bitIdx) & 1;
      }
      if (y >= window - 1 && blackCount <= 1) {
        edgeY = y;
        break;
      }
    }
    if (edgeY >= 0) {
      xs.push_back(static_cast<double>(col));
      ys.push_back(static_cast<double>(edgeY));
    }
  }
  if (xs.size() < 10) {
    return Skew(0.0, 0.0);
  }
  double sumX = 0, sumY = 0, sumXX = 0, sumXY = 0;
  const double n = static_cast<double>(xs.size());
  for (size_t i = 0; i < xs.size(); ++i) {
    sumX += xs[i];
    sumY += ys[i];
    sumXX += xs[i] * xs[i];
    sumXY += xs[i] * ys[i];
  }
  const double denom = n * sumXX - sumX * sumX;
  if (std::fabs(denom) < 1e-10) {
    return Skew(0.0, 0.0);
  }
  const double slope = (n * sumXY - sumX * sumY) / denom;
  double angleDeg = std::atan(slope * m_resolutionRatio) * (180.0 / constants::PI);
  angleDeg = std::max(-m_maxAngle, std::min(m_maxAngle, angleDeg));
  if (std::fabs(angleDeg) < m_minAngle) {
    return Skew(0.0, Skew::GOOD_CONFIDENCE);
  }
  return Skew(-angleDeg, Skew::GOOD_CONFIDENCE);
}
}  // namespace imageproc
