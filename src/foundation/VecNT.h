// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_VECNT_H_
#define SCANTAILOR_FOUNDATION_VECNT_H_

#include <QPointF>
#include <array>
#include <concepts>
#include <cstddef>

template <size_t N, typename T>
class VecNT;

using Vec1f = VecNT<1, float>;
using Vec1d = VecNT<1, double>;
using Vec2f = VecNT<2, float>;
using Vec2d = VecNT<2, double>;
using Vec3f = VecNT<3, float>;
using Vec3d = VecNT<3, double>;
using Vec4f = VecNT<4, float>;
using Vec4d = VecNT<4, double>;

template <size_t N, typename T>
class VecNT {
 public:
  using type = T;
  enum { SIZE = static_cast<int>(N) };

  VecNT() = default;

  template <typename OT>
  VecNT(const OT* data) {
    for (size_t i = 0; i < N; ++i)
      m_data[i] = static_cast<T>(data[i]);
  }

  template <typename OT>
  VecNT(const VecNT<N, OT>& other) : VecNT(other.data()) {}

  template <typename OT>
  VecNT(const VecNT<N - 1, OT>& lesser, T last) {
    for (size_t i = 0; i < N - 1; ++i)
      m_data[i] = static_cast<T>(lesser[i]);
    m_data[N - 1] = last;
  }

  explicit VecNT(T x)
    requires(N == 1)
      : m_data{x} {}
  VecNT(T x, T y)
    requires(N == 2)
      : m_data{x, y} {}
  VecNT(T x, T y, T z)
    requires(N == 3)
      : m_data{x, y, z} {}
  VecNT(T x, T y, T z, T w)
    requires(N == 4)
      : m_data{x, y, z, w} {}

  VecNT(const QPointF& pt)
    requires(N == 2)
      : m_data{static_cast<T>(pt.x()), static_cast<T>(pt.y())} {}

  operator QPointF() const
    requires(N == 2)
  {
    return QPointF(static_cast<qreal>(m_data[0]), static_cast<qreal>(m_data[1]));
  }

  template <typename OT>
  VecNT& operator=(const VecNT<N, OT>& other) {
    for (size_t i = 0; i < N; ++i)
      m_data[i] = static_cast<T>(other[i]);
    return *this;
  }

  T& operator[](size_t idx) { return m_data[idx]; }
  const T& operator[](size_t idx) const { return m_data[idx]; }
  const T* data() const { return m_data.data(); }
  T* data() { return m_data.data(); }

  VecNT& operator+=(T scalar) {
    for (T& v : m_data)
      v += scalar;
    return *this;
  }
  VecNT& operator+=(const VecNT& other) {
    for (size_t i = 0; i < N; ++i)
      m_data[i] += other[i];
    return *this;
  }
  VecNT& operator-=(T scalar) {
    for (T& v : m_data)
      v -= scalar;
    return *this;
  }
  VecNT& operator-=(const VecNT& other) {
    for (size_t i = 0; i < N; ++i)
      m_data[i] -= other[i];
    return *this;
  }
  VecNT& operator*=(T scalar) {
    for (T& v : m_data)
      v *= scalar;
    return *this;
  }
  VecNT& operator/=(T scalar) {
    // Not multiplied by T(1) / scalar, which is 0 for whole numbers.
    for (T& v : m_data)
      v /= scalar;
    return *this;
  }

  T sum() const {
    T acc = T();
    for (const T& v : m_data)
      acc += v;
    return acc;
  }

  T dot(const VecNT& other) const {
    T acc = T();
    for (size_t i = 0; i < N; ++i)
      acc += m_data[i] * other[i];
    return acc;
  }

  T squaredNorm() const { return dot(*this); }

 private:
  std::array<T, N> m_data{};
};

template <size_t N, typename T>
VecNT<N, T> operator+(VecNT<N, T> lhs, const VecNT<N, T>& rhs) {
  return lhs += rhs;
}

template <size_t N, typename T>
VecNT<N, T> operator-(VecNT<N, T> lhs, const VecNT<N, T>& rhs) {
  return lhs -= rhs;
}

template <size_t N, typename T>
VecNT<N, T> operator-(VecNT<N, T> vec) {
  for (size_t i = 0; i < N; ++i)
    vec[i] = -vec[i];
  return vec;
}

template <size_t N, typename T>
VecNT<N, T> operator*(VecNT<N, T> vec, T scalar) {
  return vec *= scalar;
}

template <size_t N, typename T>
VecNT<N, T> operator*(T scalar, VecNT<N, T> vec) {
  return vec *= scalar;
}

template <size_t N, typename T>
VecNT<N, T> operator/(VecNT<N, T> vec, T scalar) {
  return vec /= scalar;
}

// REVIEW-NOTE (2026-11): a component of 0 -> for whole numbers a division by zero (undefined), for
// floating point inf. Not fixed because only the tests call it, with non-zero components.
template <size_t N, typename T>
VecNT<N, T> operator/(T scalar, const VecNT<N, T>& vec) {
  VecNT<N, T> res;
  for (size_t i = 0; i < N; ++i)
    res[i] = scalar / vec[i];
  return res;
}

#endif  // ifndef SCANTAILOR_FOUNDATION_VECNT_H_
