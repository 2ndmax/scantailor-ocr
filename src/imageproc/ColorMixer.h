// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_COLORMIXER_H_
#define SCANTAILOR_IMAGEPROC_COLORMIXER_H_

#include <cassert>
#include <cstdint>
#include <type_traits>

namespace imageproc {
/**
 * @brief Exact rounded division `(accum + (weight >> 1)) / weight` for 8-bit channel accumulators.
 *
 * When `weight <= kMaxFastWeight` (8,388,607) and `accum <= 255 * weight`, replaces 64-bit
 * division with a single 64-bit multiply-shift that is bit-identical to integer division.
 */
class ExactWeightDivisor {
 public:
  static constexpr uint64_t kMaxFastWeight = (uint64_t(1) << 23) - 1;
  static constexpr unsigned kShift = 54;

  explicit ExactWeightDivisor(uint64_t weight)
      : m_weight(weight),
        m_halfWeight(weight >> 1),
        m_multiplier((weight > 0 && weight <= kMaxFastWeight) ? (((uint64_t(1) << kShift) + weight - 1) / weight) : 0) {
    assert(weight > 0);
  }

  uint64_t weight() const { return m_weight; }

  uint32_t divideRounded(uint64_t accum) const {
    assert(accum <= uint64_t(255) * m_weight);
    const uint64_t biased = accum + m_halfWeight;
    if (m_multiplier != 0) {
      return static_cast<uint32_t>((biased * m_multiplier) >> kShift);
    }
    return static_cast<uint32_t>(biased / m_weight);
  }

 private:
  uint64_t m_weight;
  uint64_t m_halfWeight;
  uint64_t m_multiplier;
};

/**
 * @brief Interpolates between weighted pixel values.
 *
 * @tparam AccumType An integer or a floating type to be used for pixel weights
 *         and internally for accumulating weighted pixel values.
 */
template <typename AccumType>
class GrayColorMixer {
 public:
  using accumType = AccumType;
  using resultType = uint8_t;

  GrayColorMixer() : m_accum() {}

  /**
   * @brief Adds a weighted pixel into the mix.
   *
   * The weight must be non-negative.
   */
  void add(uint8_t grayLevel, AccumType weight) { m_accum += AccumType(grayLevel) * weight; }

  /**
   * @brief Returns a color intepolated from previously added ones.
   *
   * @param totalWeight The sum of individual weights passed to add().
   *        While an individual weight can be zero, the sum has to be above zero.
   * @return Interpolated color.
   */
  resultType mix(AccumType totalWeight) const {
    assert(totalWeight > 0);

    if constexpr (std::is_integral_v<AccumType>) {
      return integerMix(totalWeight);
    } else {
      return nonIntegerMix(totalWeight);
    }
  }

  resultType mix(const ExactWeightDivisor& divisor) const {
    if constexpr (std::is_integral_v<AccumType>) {
      return static_cast<uint8_t>(divisor.divideRounded(static_cast<uint64_t>(m_accum)));
    } else {
      return nonIntegerMix(static_cast<AccumType>(divisor.weight()));
    }
  }

 private:
  uint8_t nonIntegerMix(AccumType totalWeight) const {
    assert(totalWeight > 0);
    return static_cast<uint8_t>(m_accum / totalWeight + AccumType(0.5));
  }

  uint8_t integerMix(AccumType totalWeight) const {
    assert(totalWeight > 0);
    if constexpr (sizeof(AccumType) > sizeof(uint32_t) && std::is_unsigned_v<AccumType>) {
      if (totalWeight <= uint64_t(16777215)) {
        assert(m_accum <= uint64_t(255) * totalWeight);
        const auto d = static_cast<uint32_t>(totalWeight);
        return static_cast<uint8_t>((static_cast<uint32_t>(m_accum) + (d >> 1)) / d);
      }
    }
    const AccumType halfWeight = totalWeight >> 1;
    const AccumType mixed = (m_accum + halfWeight) / totalWeight;
    return static_cast<uint8_t>(mixed);
  }

  AccumType m_accum;
};


/**
 * @brief Interpolates between weighted pixel values.
 *
 * @tparam AccumType An integer or a floating type to be used for pixel weights
 *         and internally for accumulating weighted pixel values.
 */
template <typename AccumType>
class RgbColorMixer {
 public:
  using accumType = AccumType;
  using resultType = uint32_t;

  RgbColorMixer() : m_redAccum(), m_greenAccum(), m_blueAccum() {}

  /** @see GrayColorMixer::add() */
  void add(uint32_t rgb, AccumType weight) {
    m_redAccum += AccumType((rgb >> 16) & 0xFF) * weight;
    m_greenAccum += AccumType((rgb >> 8) & 0xFF) * weight;
    m_blueAccum += AccumType(rgb & 0xFF) * weight;
  }

  /** @see GrayColorMixer::mix() */
  resultType mix(AccumType totalWeight) const {
    assert(totalWeight > 0);

    if constexpr (std::is_integral_v<AccumType>) {
      return integerMix(totalWeight);
    } else {
      return nonIntegerMix(totalWeight);
    }
  }

  resultType mix(const ExactWeightDivisor& divisor) const {
    if constexpr (std::is_integral_v<AccumType>) {
      const uint32_t r = divisor.divideRounded(static_cast<uint64_t>(m_redAccum));
      const uint32_t g = divisor.divideRounded(static_cast<uint64_t>(m_greenAccum));
      const uint32_t b = divisor.divideRounded(static_cast<uint64_t>(m_blueAccum));
      return uint32_t(0xff000000) | (r << 16) | (g << 8) | b;
    } else {
      return nonIntegerMix(static_cast<AccumType>(divisor.weight()));
    }
  }

 private:
  uint32_t nonIntegerMix(AccumType totalWeight) const {
    assert(totalWeight > 0);
    const AccumType scale = AccumType(1) / totalWeight;
    const uint32_t r = uint32_t(AccumType(0.5) + m_redAccum * scale);
    const uint32_t g = uint32_t(AccumType(0.5) + m_greenAccum * scale);
    const uint32_t b = uint32_t(AccumType(0.5) + m_blueAccum * scale);
    return uint32_t(0xff000000) | (r << 16) | (g << 8) | b;
  }

  uint32_t integerMix(AccumType totalWeight) const {
    assert(totalWeight > 0);
    if constexpr (sizeof(AccumType) > sizeof(uint32_t) && std::is_unsigned_v<AccumType>) {
      if (totalWeight <= uint64_t(16777215)) {
        assert(m_redAccum <= uint64_t(255) * totalWeight);
        assert(m_greenAccum <= uint64_t(255) * totalWeight);
        assert(m_blueAccum <= uint64_t(255) * totalWeight);
        const auto d = static_cast<uint32_t>(totalWeight);
        const uint32_t half = d >> 1;
        const uint32_t r = (static_cast<uint32_t>(m_redAccum) + half) / d;
        const uint32_t g = (static_cast<uint32_t>(m_greenAccum) + half) / d;
        const uint32_t b = (static_cast<uint32_t>(m_blueAccum) + half) / d;
        return uint32_t(0xff000000) | (r << 16) | (g << 8) | b;
      }
    }
    const AccumType halfWeight = totalWeight >> 1;
    const uint32_t r = uint32_t((m_redAccum + halfWeight) / totalWeight);
    const uint32_t g = uint32_t((m_greenAccum + halfWeight) / totalWeight);
    const uint32_t b = uint32_t((m_blueAccum + halfWeight) / totalWeight);
    return uint32_t(0xff000000) | (r << 16) | (g << 8) | b;
  }

  AccumType m_redAccum;
  AccumType m_greenAccum;
  AccumType m_blueAccum;
};


/**
 * @brief Interpolates between weighted pixel values.
 *
 * @tparam AccumType An integer or a floating type to be used for pixel weights
 *         and internally for accumulating weighted pixel values.
 *
 * @note Because additional scaling by alpha, uint32_t is not going to be enough for
 *       AccumType if we plan to do significant downscaling. uint64_t or a floating
 *       point type would be fine.
 */
template <typename AccumType>
class ArgbColorMixer {
 public:
  using accumType = AccumType;
  using resultType = uint32_t;

  ArgbColorMixer() : m_alphaAccum(), m_redAccum(), m_greenAccum(), m_blueAccum() {}

  /** @see GrayColorMixer:add() */
  void add(const uint32_t argb, const AccumType weight) {
    const AccumType alpha = AccumType((argb >> 24) & 0xFF);
    const AccumType alphaWeight = alpha * weight;
    m_alphaAccum += alphaWeight;
    m_redAccum += AccumType((argb >> 16) & 0xFF) * alphaWeight;
    m_greenAccum += AccumType((argb >> 8) & 0xFF) * alphaWeight;
    m_blueAccum += AccumType(argb & 0xFF) * alphaWeight;
  }

  /** @see GrayColorMixer::mix() */
  resultType mix(AccumType totalWeight) const {
    assert(totalWeight > 0);
    if (m_alphaAccum == AccumType(0)) {
      // A totally transparent color. This can happen when mixing
      // a bunch of (possibly different) colors with alpha == 0.
      // This branch prevents a division by zero in *IntegerMix().
      return 0;
    }

    if constexpr (std::is_integral_v<AccumType>) {
      return integerMix(totalWeight);
    } else {
      return nonIntegerMix(totalWeight);
    }
  }

  resultType mix(const ExactWeightDivisor& divisor) const { return mix(static_cast<AccumType>(divisor.weight())); }

 private:
  uint32_t nonIntegerMix(AccumType totalWeight) const {
    assert(totalWeight > 0);
    assert(m_alphaAccum > 0);
    const AccumType scale1 = AccumType(1) / totalWeight;
    const AccumType scale2 = AccumType(1) / m_alphaAccum;
    const uint32_t a = uint32_t(AccumType(0.5) + m_alphaAccum * scale1);
    const uint32_t r = uint32_t(AccumType(0.5) + m_redAccum * scale2);
    const uint32_t g = uint32_t(AccumType(0.5) + m_greenAccum * scale2);
    const uint32_t b = uint32_t(AccumType(0.5) + m_blueAccum * scale2);
    return (a << 24) | (r << 16) | (g << 8) | b;
  }

  uint32_t integerMix(AccumType totalWeight) const {
    assert(totalWeight > 0);
    assert(m_alphaAccum > 0);
    const AccumType halfWeight1 = totalWeight >> 1;
    const AccumType halfWeight2 = m_alphaAccum >> 1;
    const uint32_t a = uint32_t((m_alphaAccum + halfWeight1) / totalWeight);
    const uint32_t r = uint32_t((m_redAccum + halfWeight2) / m_alphaAccum);
    const uint32_t g = uint32_t((m_greenAccum + halfWeight2) / m_alphaAccum);
    const uint32_t b = uint32_t((m_blueAccum + halfWeight2) / m_alphaAccum);
    return (a << 24) | (r << 16) | (g << 8) | b;
  }

  AccumType m_alphaAccum;
  AccumType m_redAccum;
  AccumType m_greenAccum;
  AccumType m_blueAccum;
};
}  // namespace imageproc

#endif  // ifndef SCANTAILOR_IMAGEPROC_COLORMIXER_H_
