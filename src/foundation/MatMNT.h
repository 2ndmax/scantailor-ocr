// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_MATMNT_H_
#define SCANTAILOR_FOUNDATION_MATMNT_H_

#include <array>
#include <cstddef>

template <size_t M, size_t N, typename T>
class MatMNT;

using Mat22f = MatMNT<2, 2, float>;
using Mat22d = MatMNT<2, 2, double>;
using Mat33f = MatMNT<3, 3, float>;
using Mat33d = MatMNT<3, 3, double>;
using Mat44f = MatMNT<4, 4, float>;
using Mat44d = MatMNT<4, 4, double>;

/**
 * \brief A matrix with pre-defined dimensions (column-major storage).
 */
template <size_t M, size_t N, typename T>
class MatMNT {
 public:
  using type = T;
  enum { ROWS = static_cast<int>(M), COLS = static_cast<int>(N) };

  MatMNT() = default;

  template <typename OT>
  explicit MatMNT(const OT* data) {
    for (size_t i = 0; i < M * N; ++i)
      m_data[i] = static_cast<T>(data[i]);
  }

  template <typename OT>
  explicit MatMNT(const MatMNT<M, N, OT>& other) : MatMNT(other.data()) {}

  const T* data() const { return m_data.data(); }
  T* data() { return m_data.data(); }

  const T& operator()(int i, int j) const { return m_data[i + j * M]; }
  T& operator()(int i, int j) { return m_data[i + j * M]; }

 private:
  std::array<T, M * N> m_data{};
};

#endif  // ifndef SCANTAILOR_FOUNDATION_MATMNT_H_
