// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_GRID_H_
#define SCANTAILOR_FOUNDATION_GRID_H_

#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

template <typename Node>
class Grid {
 public:
  Grid() = default;

  Grid(int width, int height, int padding)
      : m_storage(checkedStorageLen(width, height, padding)),
        m_dataOffset(m_storage.empty() ? 0
                                       : (static_cast<size_t>(width) + static_cast<size_t>(padding) * 2)
                                                 * static_cast<size_t>(padding)
                                             + static_cast<size_t>(padding)),
        m_width(width),
        m_height(height),
        m_stride(static_cast<int>(static_cast<size_t>(width) + static_cast<size_t>(padding) * 2)),
        m_padding(padding) {}

  Grid(const Grid&) = default;
  Grid& operator=(const Grid&) = default;

  Grid(Grid&& other) noexcept
      : m_storage(std::move(other.m_storage)),
        m_dataOffset(std::exchange(other.m_dataOffset, 0)),
        m_width(std::exchange(other.m_width, 0)),
        m_height(std::exchange(other.m_height, 0)),
        m_stride(std::exchange(other.m_stride, 0)),
        m_padding(std::exchange(other.m_padding, 0)) {}

  Grid& operator=(Grid&& other) noexcept {
    if (this != &other) {
      m_storage = std::move(other.m_storage);
      m_dataOffset = std::exchange(other.m_dataOffset, 0);
      m_width = std::exchange(other.m_width, 0);
      m_height = std::exchange(other.m_height, 0);
      m_stride = std::exchange(other.m_stride, 0);
      m_padding = std::exchange(other.m_padding, 0);
    }
    return *this;
  }

  bool isNull() const { return m_width <= 0 || m_height <= 0; }

  void initPadding(const Node& paddingNode);
  void initInterior(const Node& interiorNode);

  Node* data() { return m_storage.empty() ? nullptr : m_storage.data() + m_dataOffset; }
  const Node* data() const { return m_storage.empty() ? nullptr : m_storage.data() + m_dataOffset; }

  Node* paddedData() { return m_storage.empty() ? nullptr : m_storage.data(); }
  const Node* paddedData() const { return m_storage.empty() ? nullptr : m_storage.data(); }

  int stride() const { return m_stride; }
  int width() const { return m_width; }
  int height() const { return m_height; }
  int padding() const { return m_padding; }

  void swap(Grid& other) noexcept {
    m_storage.swap(other.m_storage);
    std::swap(m_dataOffset, other.m_dataOffset);
    std::swap(m_width, other.m_width);
    std::swap(m_height, other.m_height);
    std::swap(m_stride, other.m_stride);
    std::swap(m_padding, other.m_padding);
  }

 private:
  static size_t checkedStorageLen(const int width, const int height, const int padding) {
    if ((width < 0) || (height < 0) || (padding < 0)) {
      throw std::invalid_argument("Grid: negative dimension or padding");
    }
    const size_t pad2 = static_cast<size_t>(padding) * 2;
    const size_t stride = static_cast<size_t>(width) + pad2;
    const size_t totalHeight = static_cast<size_t>(height) + pad2;
    if ((stride > static_cast<size_t>((std::numeric_limits<int>::max)()))
        || (totalHeight > static_cast<size_t>((std::numeric_limits<int>::max)()))) {
      throw std::overflow_error("Grid: dimension overflows int");
    }
    if ((stride > 0) && (totalHeight > (std::numeric_limits<size_t>::max)() / stride)) {
      throw std::overflow_error("Grid: storage size overflow");
    }
    return stride * totalHeight;
  }

  std::vector<Node> m_storage;
  size_t m_dataOffset = 0;
  int m_width = 0;
  int m_height = 0;
  int m_stride = 0;
  int m_padding = 0;
};

template <typename Node>
void Grid<Node>::initPadding(const Node& paddingNode) {
  if (m_storage.empty() || (m_padding == 0)) {
    return;
  }
  Node* line = m_storage.data();
  for (int row = 0; row < m_padding; ++row, line += m_stride) {
    std::fill(line, line + m_stride, paddingNode);
  }
  for (int y = 0; y < m_height; ++y, line += m_stride) {
    std::fill(line, line + m_padding, paddingNode);
    std::fill(line + m_stride - m_padding, line + m_stride, paddingNode);
  }
  for (int row = 0; row < m_padding; ++row, line += m_stride) {
    std::fill(line, line + m_stride, paddingNode);
  }
}

template <typename Node>
void Grid<Node>::initInterior(const Node& interiorNode) {
  if (m_storage.empty()) {
    return;
  }
  Node* line = data();
  for (int y = 0; y < m_height; ++y, line += m_stride) {
    std::fill(line, line + m_width, interiorNode);
  }
}

template <typename Node>
void swap(Grid<Node>& o1, Grid<Node>& o2) noexcept {
  o1.swap(o2);
}

#endif  // ifndef SCANTAILOR_FOUNDATION_GRID_H_
