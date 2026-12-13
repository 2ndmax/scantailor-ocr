// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_FASTQUEUE_H_
#define SCANTAILOR_FOUNDATION_FASTQUEUE_H_

#include <cassert>
#include <cstddef>
#include <deque>
#include <utility>
#include <vector>

template <typename T>
class FastQueue {
 public:
  bool empty() const { return m_chunks.empty(); }

  T& front() { return m_chunks.front()[m_headIdx]; }
  const T& front() const { return m_chunks.front()[m_headIdx]; }

  void push(const T& t) {
    if (m_chunks.empty() || (m_chunks.back().size() == m_chunks.back().capacity())) {
      std::vector<T> chunk;
      chunk.reserve(defaultChunkCapacity());
      chunk.push_back(t);
      m_chunks.push_back(std::move(chunk));
    } else {
      m_chunks.back().push_back(t);
    }
  }

  void pop() {
    assert(!empty());
    if (++m_headIdx == m_chunks.front().size()) {
      m_chunks.pop_front();
      m_headIdx = 0;
    }
  }

  void swap(FastQueue& other) noexcept {
    m_chunks.swap(other.m_chunks);
    std::swap(m_headIdx, other.m_headIdx);
  }

 private:
  static size_t defaultChunkCapacity() { return (sizeof(T) >= 4096) ? 1 : 4096 / sizeof(T); }

  std::deque<std::vector<T>> m_chunks;
  size_t m_headIdx = 0;
};

template <typename T>
inline void swap(FastQueue<T>& o1, FastQueue<T>& o2) noexcept {
  o1.swap(o2);
}

#endif  // ifndef SCANTAILOR_FOUNDATION_FASTQUEUE_H_
