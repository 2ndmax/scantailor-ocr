// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_INTRUSIVELIST_H_
#define SCANTAILOR_FOUNDATION_INTRUSIVELIST_H_

#include <cassert>
#include <cstddef>
#include <iterator>
#include <type_traits>

/**
 * Base hook for IntrusiveList<T>. Nodes unlink themselves automatically on destruction.
 */
class IntrusiveListHook {
  template <typename T>
  friend class IntrusiveList;

 public:
  IntrusiveListHook() noexcept = default;
  ~IntrusiveListHook() noexcept { unlink(); }

  IntrusiveListHook(const IntrusiveListHook&) = delete;
  IntrusiveListHook& operator=(const IntrusiveListHook&) = delete;
  IntrusiveListHook(IntrusiveListHook&&) = delete;
  IntrusiveListHook& operator=(IntrusiveListHook&&) = delete;

  bool is_linked() const noexcept { return m_next != nullptr; }

  void unlink() noexcept {
    if (m_next) {
      m_prev->m_next = m_next;
      m_next->m_prev = m_prev;
      m_prev = nullptr;
      m_next = nullptr;
    }
  }

 private:
  IntrusiveListHook* m_prev = nullptr;
  IntrusiveListHook* m_next = nullptr;
};

/**
 * Lightweight circular doubly-linked intrusive list with auto-unlinking nodes,
 * replacing boost::intrusive::list<T, constant_time_size<false>>.
 */
template <typename T>
class IntrusiveList {
  static_assert(std::is_base_of_v<IntrusiveListHook, T>, "T must derive from IntrusiveListHook");

 public:
  template <bool IsConst>
  class IteratorImpl {
   public:
    using iterator_category = std::bidirectional_iterator_tag;
    using value_type = T;
    using difference_type = std::ptrdiff_t;
    using pointer = std::conditional_t<IsConst, const T*, T*>;
    using reference = std::conditional_t<IsConst, const T&, T&>;

    IteratorImpl() noexcept = default;

    explicit IteratorImpl(std::conditional_t<IsConst, const IntrusiveListHook*, IntrusiveListHook*> node) noexcept
        : m_node(node) {}

    reference operator*() const noexcept { return *static_cast<pointer>(m_node); }

    pointer operator->() const noexcept { return static_cast<pointer>(m_node); }

    IteratorImpl& operator++() noexcept {
      m_node = m_node->m_next;
      return *this;
    }

    IteratorImpl operator++(int) noexcept {
      IteratorImpl copy(*this);
      ++(*this);
      return copy;
    }

    IteratorImpl& operator--() noexcept {
      m_node = m_node->m_prev;
      return *this;
    }

    IteratorImpl operator--(int) noexcept {
      IteratorImpl copy(*this);
      --(*this);
      return copy;
    }

    bool operator==(const IteratorImpl& other) const noexcept { return m_node == other.m_node; }

    bool operator!=(const IteratorImpl& other) const noexcept { return m_node != other.m_node; }

   private:
    std::conditional_t<IsConst, const IntrusiveListHook*, IntrusiveListHook*> m_node = nullptr;
    friend class IntrusiveList;
  };

  using iterator = IteratorImpl<false>;
  using const_iterator = IteratorImpl<true>;

  IntrusiveList() noexcept { resetSentinel(); }

  ~IntrusiveList() noexcept { clear(); }

  IntrusiveList(const IntrusiveList&) = delete;
  IntrusiveList& operator=(const IntrusiveList&) = delete;

  bool empty() const noexcept { return m_head.m_next == &m_head; }

  std::size_t size() const noexcept {
    std::size_t count = 0;
    for (const IntrusiveListHook* node = m_head.m_next; node != &m_head; node = node->m_next) {
      ++count;
    }
    return count;
  }

  T& front() noexcept {
    assert(!empty());
    return *static_cast<T*>(m_head.m_next);
  }

  const T& front() const noexcept {
    assert(!empty());
    return *static_cast<const T*>(m_head.m_next);
  }

  T& back() noexcept {
    assert(!empty());
    return *static_cast<T*>(m_head.m_prev);
  }

  const T& back() const noexcept {
    assert(!empty());
    return *static_cast<const T*>(m_head.m_prev);
  }

  iterator begin() noexcept { return iterator(m_head.m_next); }

  const_iterator begin() const noexcept { return const_iterator(m_head.m_next); }

  iterator end() noexcept { return iterator(&m_head); }

  const_iterator end() const noexcept { return const_iterator(&m_head); }

  void push_front(T& value) noexcept { linkAfter(&m_head, &value); }

  void push_back(T& value) noexcept { linkBefore(&m_head, &value); }

  iterator erase(iterator pos) noexcept {
    assert(pos.m_node != &m_head);
    IntrusiveListHook* next = pos.m_node->m_next;
    pos.m_node->unlink();
    return iterator(next);
  }

  void clear() noexcept {
    while (!empty()) {
      m_head.m_next->unlink();
    }
  }

  template <typename Disposer>
  void clear_and_dispose(Disposer&& disposer) {
    while (!empty()) {
      auto* node = static_cast<T*>(m_head.m_next);
      node->unlink();
      disposer(node);
    }
  }

  // Links are non-owning. A local node unlinks in its hook destructor, and
  // a shorter-lived list clears every link before destroying its sentinel.
  static void linkBefore(IntrusiveListHook* pos, IntrusiveListHook* node) noexcept {
    assert(pos != nullptr);
    assert(pos->is_linked());
    assert(node != nullptr);
    assert(!node->is_linked());
    node->m_prev = pos->m_prev;
    node->m_next = pos;
    pos->m_prev->m_next = node;
    pos->m_prev = node;
  }

  static void linkAfter(IntrusiveListHook* pos, IntrusiveListHook* node) noexcept {
    assert(pos != nullptr);
    assert(pos->is_linked());
    assert(node != nullptr);
    assert(!node->is_linked());
    node->m_prev = pos;
    node->m_next = pos->m_next;
    pos->m_next->m_prev = node;
    pos->m_next = node;
  }

 private:
  void resetSentinel() noexcept {
    m_head.m_prev = &m_head;
    m_head.m_next = &m_head;
  }

  IntrusiveListHook m_head;
};

#endif  // ifndef SCANTAILOR_FOUNDATION_INTRUSIVELIST_H_
