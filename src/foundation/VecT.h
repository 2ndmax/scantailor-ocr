// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_VECT_H_
#define SCANTAILOR_FOUNDATION_VECT_H_

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <utility>
#include <vector>

/**
 * \brief A (column) vector of elements of type T.
 */
template <typename T>
class VecT {
 public:
  using type = T;

  VecT() = default;

  explicit VecT(size_t size) : m_data(size) {}

  VecT(size_t size, T initialValue) : m_data(size, initialValue) {}

  template <typename OT>
  explicit VecT(size_t size, const OT* data) : m_data(size) {
    for (size_t i = 0; i < size; ++i)
      m_data[i] = static_cast<T>(data[i]);
  }

  template <typename OT>
  explicit VecT(const VecT<OT>& other) : VecT(other.size(), other.data()) {}

  template <typename OT>
  VecT& operator=(const VecT<OT>& other) {
    VecT(other).swap(*this);
    return *this;
  }

  VecT& operator+=(const VecT& rhs) {
    assert(m_data.size() == rhs.m_data.size());
    for (size_t i = 0; i < m_data.size(); ++i)
      m_data[i] += rhs.m_data[i];
    return *this;
  }

  VecT& operator-=(const VecT& rhs) {
    assert(m_data.size() == rhs.m_data.size());
    for (size_t i = 0; i < m_data.size(); ++i)
      m_data[i] -= rhs.m_data[i];
    return *this;
  }

  VecT& operator*=(T scalar) {
    for (T& v : m_data)
      v *= scalar;
    return *this;
  }

  size_t size() const { return m_data.size(); }
  const T* data() const { return m_data.data(); }
  T* data() { return m_data.data(); }

  const T& operator[](size_t idx) const {
    assert(idx < m_data.size());
    return m_data[idx];
  }

  T& operator[](size_t idx) {
    assert(idx < m_data.size());
    return m_data[idx];
  }

  void fill(const T& value) { std::fill(m_data.begin(), m_data.end(), value); }
  void swap(VecT& other) noexcept { m_data.swap(other.m_data); }

 private:
  std::vector<T> m_data;
};

template <typename T>
void swap(VecT<T>& o1, VecT<T>& o2) noexcept {
  o1.swap(o2);
}

template <typename T>
VecT<T> operator*(VecT<T> vec, double scalar) {
  return vec *= scalar;
}

template <typename T>
VecT<T> operator*(double scalar, VecT<T> vec) {
  return vec *= scalar;
}

#endif  // ifndef SCANTAILOR_FOUNDATION_VECT_H_
