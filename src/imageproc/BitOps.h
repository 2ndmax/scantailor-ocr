// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_BITOPS_H_
#define SCANTAILOR_IMAGEPROC_BITOPS_H_

#include <bit>
#include <concepts>
#include <cstdint>
#include <type_traits>

namespace imageproc {

template <std::integral T>
constexpr int countNonZeroBits(T val) noexcept {
  return std::popcount(static_cast<std::make_unsigned_t<T>>(val));
}

template <std::integral T>
constexpr T reverseBits(T val) noexcept {
  using U = std::make_unsigned_t<T>;
  U x = static_cast<U>(val);
  x = ((x >> 1) & static_cast<U>(0x5555555555555555ULL)) | ((x & static_cast<U>(0x5555555555555555ULL)) << 1);
  x = ((x >> 2) & static_cast<U>(0x3333333333333333ULL)) | ((x & static_cast<U>(0x3333333333333333ULL)) << 2);
  x = ((x >> 4) & static_cast<U>(0x0F0F0F0F0F0F0F0FULL)) | ((x & static_cast<U>(0x0F0F0F0F0F0F0F0FULL)) << 4);
  if constexpr (sizeof(U) == 2) {
    x = static_cast<U>((x >> 8) | (x << 8));
  }
  if constexpr (sizeof(U) == 4) {
    x = ((x >> 8) & static_cast<U>(0x00FF00FFU)) | ((x & static_cast<U>(0x00FF00FFU)) << 8);
    x = (x >> 16) | (x << 16);
  }
  if constexpr (sizeof(U) == 8) {
    x = ((x >> 8) & static_cast<U>(0x00FF00FF00FF00FFULL)) | ((x & static_cast<U>(0x00FF00FF00FF00FFULL)) << 8);
    x = ((x >> 16) & static_cast<U>(0x0000FFFF0000FFFFULL)) | ((x & static_cast<U>(0x0000FFFF0000FFFFULL)) << 16);
    x = (x >> 32) | (x << 32);
  }
  return static_cast<T>(x);
}

template <std::integral T>
constexpr int countMostSignificantZeroes(T val) noexcept {
  return std::countl_zero(static_cast<std::make_unsigned_t<T>>(val));
}

template <std::integral T>
constexpr int countLeastSignificantZeroes(T val) noexcept {
  return std::countr_zero(static_cast<std::make_unsigned_t<T>>(val));
}

}  // namespace imageproc
#endif  // ifndef SCANTAILOR_IMAGEPROC_BITOPS_H_
