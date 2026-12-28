// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_BITOPS_H_
#define SCANTAILOR_IMAGEPROC_BITOPS_H_

#include <QtAlgorithms>
#include <QtEndian>
#include <QtGlobal>
#include <type_traits>

namespace imageproc {

template <typename T>
int countNonZeroBits(T val) {
  using U = std::make_unsigned_t<T>;
  const U u = static_cast<U>(val);
  if constexpr (sizeof(U) == 1)
    return static_cast<int>(qPopulationCount(static_cast<quint8>(u)));
  else if constexpr (sizeof(U) == 2)
    return static_cast<int>(qPopulationCount(static_cast<quint16>(u)));
  else if constexpr (sizeof(U) == 4)
    return static_cast<int>(qPopulationCount(static_cast<quint32>(u)));
  else
    return static_cast<int>(qPopulationCount(static_cast<quint64>(u)));
}

template <typename T>
T reverseBits(T val) {
  using U = std::make_unsigned_t<T>;
  U x = static_cast<U>(val);
  x = ((x >> 1) & static_cast<U>(0x5555555555555555ULL)) | ((x & static_cast<U>(0x5555555555555555ULL)) << 1);
  x = ((x >> 2) & static_cast<U>(0x3333333333333333ULL)) | ((x & static_cast<U>(0x3333333333333333ULL)) << 2);
  x = ((x >> 4) & static_cast<U>(0x0F0F0F0F0F0F0F0FULL)) | ((x & static_cast<U>(0x0F0F0F0F0F0F0F0FULL)) << 4);
  if constexpr (sizeof(U) == 2)
    x = static_cast<U>(qbswap(static_cast<quint16>(x)));
  if constexpr (sizeof(U) == 4)
    x = static_cast<U>(qbswap(static_cast<quint32>(x)));
  if constexpr (sizeof(U) == 8)
    x = static_cast<U>(qbswap(static_cast<quint64>(x)));
  return static_cast<T>(x);
}

template <typename T>
int countMostSignificantZeroes(T val) {
  using U = std::make_unsigned_t<T>;
  const U u = static_cast<U>(val);
  if constexpr (sizeof(U) == 1)
    return static_cast<int>(qCountLeadingZeroBits(static_cast<quint8>(u)));
  else if constexpr (sizeof(U) == 2)
    return static_cast<int>(qCountLeadingZeroBits(static_cast<quint16>(u)));
  else if constexpr (sizeof(U) == 4)
    return static_cast<int>(qCountLeadingZeroBits(static_cast<quint32>(u)));
  else
    return static_cast<int>(qCountLeadingZeroBits(static_cast<quint64>(u)));
}

template <typename T>
int countLeastSignificantZeroes(T val) {
  using U = std::make_unsigned_t<T>;
  const U u = static_cast<U>(val);
  if constexpr (sizeof(U) == 1)
    return static_cast<int>(qCountTrailingZeroBits(static_cast<quint8>(u)));
  else if constexpr (sizeof(U) == 2)
    return static_cast<int>(qCountTrailingZeroBits(static_cast<quint16>(u)));
  else if constexpr (sizeof(U) == 4)
    return static_cast<int>(qCountTrailingZeroBits(static_cast<quint32>(u)));
  else
    return static_cast<int>(qCountTrailingZeroBits(static_cast<quint64>(u)));
}

}  // namespace imageproc
#endif  // ifndef SCANTAILOR_IMAGEPROC_BITOPS_H_
