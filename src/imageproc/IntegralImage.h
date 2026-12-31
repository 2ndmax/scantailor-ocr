// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_INTEGRALIMAGE_H_
#define SCANTAILOR_IMAGEPROC_INTEGRALIMAGE_H_

#include <QRect>
#include <QSize>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>

#include "NonCopyable.h"

namespace imageproc {
/**
 * \brief Provides the sum of values in a sub-rectangle of a 2D array in constant time.
 *
 * Suppose you have a MxN array of some values. Now if we are not going to
 * alter it, but are going to calculate the sum of values in various
 * rectangular sub-regions, it's best to use an integral image for this purpose.
 * We construct it once, with complexity of O(M*N), and then obtain the sum
 * of values in a rectangular sub-region in O(1).
 *
 * \note Template parameter T must be large enough to hold the sum of all
 *       values in the array.
 */
template <std::integral T>
class IntegralImage {
  DECLARE_NON_COPYABLE(IntegralImage)

 public:
  IntegralImage(int width, int height);

  explicit IntegralImage(const QSize& size);

  /**
   * \brief To be called before pushing new row data.
   */
  void beginRow();

  /**
   * \brief Push a single value to the integral image.
   *
   * Values must be pushed row by row, starting from row 0, and from
   * column to column within each row, starting from column 0.
   * At the beginning of a row, a call to beginRow() must be made.
   *
   * \note Pushing more than width * height values results in undefined
   *       behavior.
   */
  void push(T val);

  /**
   * \brief Starts a new row and pushes all its values, value(i) for i in 0 .. width - 1.
   *
   * The same as beginRow() and push() for each value. The state is kept in local variables here, so
   * filling a large image from inside another object stays as fast as from a local integral image.
   */
  template <std::invocable<int> ValueOfColumn>
  void pushRow(ValueOfColumn value);

  /**
   * \brief Starts a new row and pushes all width bytes, accumulating their sum into \p rowSum.
   */
  void pushRowBytes(const uint8_t* row, uint64_t& rowSum);

  /**
   * \brief Calculate the sum of values in the given rectangle.
   *
   * \note If the rectangle exceeds the image area, the behaviour is
   *       undefined.
   */
  T sum(const QRect& rect) const;

  /**
   * \brief Pointer to padded integral row \p y (0 <= y <= height), with the fake column at index 0.
   */
  const T* row(const int y) const {
    assert(m_data && y >= 0 && y < m_height);
    return m_data.get() + static_cast<size_t>(y) * static_cast<size_t>(m_width);
  }

 private:
  void init(int width, int height);

  std::unique_ptr<T[]> m_data;
  T* m_cur = nullptr;
  T* m_above = nullptr;
  T m_lineSum{};
  int m_width = 0;
  int m_height = 0;
};


template <std::integral T>
IntegralImage<T>::IntegralImage(const int width, const int height)
    : m_lineSum() {  // init with 0 or with default constructor.
  if ((width <= 0) || (height <= 0)) {
    init(0, 0);
  } else {
    // The first row and column are fake.
    if (width == std::numeric_limits<int>::max() || height == std::numeric_limits<int>::max()) {
      throw std::invalid_argument("IntegralImage: padded dimensions overflow int");
    }
    init(width + 1, height + 1);
  }
}

template <std::integral T>
IntegralImage<T>::IntegralImage(const QSize& size) : IntegralImage(size.width(), size.height()) {}

template <std::integral T>
void IntegralImage<T>::init(const int width, const int height) {
  m_width = width;
  m_height = height;

  if ((width <= 0) || (height <= 0)) {
    m_data.reset();
    m_cur = nullptr;
    m_above = nullptr;
    return;
  }

  // The multiplication is done in size_t to avoid an int overflow, which
  // would silently allocate a buffer that's too small for large images.
  // Use default-initialization (new T[]) rather than std::make_unique<T[]>() to avoid
  // zero-filling the entire interior before pushRow() writes every cell.
  m_data.reset(new T[static_cast<size_t>(width) * static_cast<size_t>(height)]);

  // Initialize the first (fake) row.
  // As for the fake column, we initialize its elements in beginRow().
  T* p = m_data.get();
  for (int i = 0; i < width; ++i, ++p) {
    *p = T();
  }

  m_above = m_data.get();
  m_cur = m_above + width;  // Skip the first row.
}

template <std::integral T>
void IntegralImage<T>::push(const T val) {
  if (!m_cur) {
    return;
  }
  m_lineSum += val;
  *m_cur = *m_above + m_lineSum;
  ++m_cur;
  ++m_above;
}

template <std::integral T>
void IntegralImage<T>::beginRow() {
  m_lineSum = T();

  if (!m_cur) {
    return;
  }

  // Initialize and skip the fake column.
  *m_cur = T();
  ++m_cur;
  ++m_above;
}

template <std::integral T>
template <std::invocable<int> ValueOfColumn>
void IntegralImage<T>::pushRow(ValueOfColumn value) {
  if (!m_cur) {
    return;
  }
  beginRow();

  T lineSum = T();
  T* cur = m_cur;
  const T* above = m_above;
  const int columns = m_width - 1;  // The first column is fake.
  for (int column = 0; column < columns; ++column) {
    lineSum += value(column);
    *cur = *above + lineSum;
    ++cur;
    ++above;
  }
  m_cur = cur;
  m_above += columns;
  m_lineSum = lineSum;
}

template <std::integral T>
void IntegralImage<T>::pushRowBytes(const uint8_t* const row, uint64_t& rowSum) {
  if (!m_cur) {
    return;
  }
  beginRow();

  T lineSum = T();
  uint64_t total = 0;
  T* cur = m_cur;
  const T* above = m_above;
  const int columns = m_width - 1;  // The first column is fake.
  for (int column = 0; column < columns; ++column) {
    const uint32_t pixel = row[column];
    total += pixel;
    lineSum += static_cast<T>(pixel);
    *cur = *above + lineSum;
    ++cur;
    ++above;
  }
  m_cur = cur;
  m_above += columns;
  m_lineSum = lineSum;
  rowSum = total;
}

template <std::integral T>
inline T IntegralImage<T>::sum(const QRect& rect) const {
  if (!m_data || rect.isEmpty()) {
    return T();
  }
  // Keep in mind that row 0 and column 0 are fake.
  const int preLeft = rect.left();
  const int preRight = rect.right() + 1;  // QRect::right() is inclusive.
  const int preTop = rect.top();
  const int preBottom = rect.bottom() + 1;  // QRect::bottom() is inclusive.
  // Row offsets are computed in size_t for the same reason as in init().
  const size_t topOffset = static_cast<size_t>(preTop) * static_cast<size_t>(m_width);
  const size_t bottomOffset = static_cast<size_t>(preBottom) * static_cast<size_t>(m_width);
  T sum(m_data[bottomOffset + preRight]);
  sum -= m_data[topOffset + preRight];
  sum += m_data[topOffset + preLeft];
  sum -= m_data[bottomOffset + preLeft];
  return sum;
}
}  // namespace imageproc
#endif  // ifndef SCANTAILOR_IMAGEPROC_INTEGRALIMAGE_H_
