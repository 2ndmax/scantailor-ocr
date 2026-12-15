// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_MATT_H_
#define SCANTAILOR_FOUNDATION_MATT_H_

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <utility>
#include <vector>

/**
 * \brief A matrix of elements of type T.
 *
 * \note The memory layout is always column-major, as that's what MatrixCalc uses.
 */
template <typename T>
class MatT {
 public:
  using type = T;

  MatT() = default;

  MatT(size_t rows, size_t cols) : m_rows(rows), m_cols(cols), m_data(rows * cols) {}

  MatT(size_t rows, size_t cols, T initialValue) : m_rows(rows), m_cols(cols), m_data(rows * cols, initialValue) {}

  template <typename OT>
  explicit MatT(size_t rows, size_t cols, const OT* data) : m_rows(rows), m_cols(cols), m_data(rows * cols) {
    for (size_t i = 0; i < m_data.size(); ++i)
      m_data[i] = static_cast<T>(data[i]);
  }

  MatT(const MatT& other) = default;

  MatT(MatT&& other) noexcept
      : m_rows(std::exchange(other.m_rows, 0)),
        m_cols(std::exchange(other.m_cols, 0)),
        m_data(std::move(other.m_data)) {}

  template <typename OT>
  explicit MatT(const MatT<OT>& other) : MatT(other.rows(), other.cols(), other.data()) {}

  MatT& operator=(const MatT& other) = default;

  MatT& operator=(MatT&& other) noexcept {
    if (this != &other) {
      m_rows = std::exchange(other.m_rows, 0);
      m_cols = std::exchange(other.m_cols, 0);
      m_data = std::move(other.m_data);
    }
    return *this;
  }

  template <typename OT>
  MatT& operator=(const MatT<OT>& other) {
    MatT(other).swap(*this);
    return *this;
  }

  MatT& operator+=(const MatT& rhs) {
    assert(m_rows == rhs.m_rows && m_cols == rhs.m_cols);
    for (size_t i = 0; i < m_data.size(); ++i)
      m_data[i] += rhs.m_data[i];
    return *this;
  }

  MatT& operator-=(const MatT& rhs) {
    assert(m_rows == rhs.m_rows && m_cols == rhs.m_cols);
    for (size_t i = 0; i < m_data.size(); ++i)
      m_data[i] -= rhs.m_data[i];
    return *this;
  }

  MatT& operator*=(T scalar) {
    for (T& v : m_data)
      v *= scalar;
    return *this;
  }

  size_t rows() const { return m_rows; }
  size_t cols() const { return m_cols; }
  const T* data() const { return m_data.data(); }
  T* data() { return m_data.data(); }

  const T& operator()(size_t row, size_t col) const {
    assert(row < m_rows && col < m_cols);
    return m_data[row + col * m_rows];
  }

  T& operator()(size_t row, size_t col) {
    assert(row < m_rows && col < m_cols);
    return m_data[row + col * m_rows];
  }

  void fill(const T& value) { std::fill(m_data.begin(), m_data.end(), value); }

  void swap(MatT& other) noexcept {
    std::swap(m_rows, other.m_rows);
    std::swap(m_cols, other.m_cols);
    m_data.swap(other.m_data);
  }

 private:
  size_t m_rows = 0;
  size_t m_cols = 0;
  std::vector<T> m_data;
};

template <typename T>
void swap(MatT<T>& o1, MatT<T>& o2) noexcept {
  o1.swap(o2);
}

template <typename T>
MatT<T> operator*(MatT<T> mat, double scalar) {
  return mat *= scalar;
}

template <typename T>
MatT<T> operator*(double scalar, MatT<T> mat) {
  return mat *= scalar;
}

#endif  // ifndef SCANTAILOR_FOUNDATION_MATT_H_
