// Standalone reproducer for the qt-empty-base review, outside the application tests.
#include <cstdint>

#ifdef USE_QT
#include <QtCore/qoverload.h>
using Selector = QOverload<>;
using Second = QNonConstOverload<>;
#else
struct First {};
template <typename... Args>
struct NonConstOverload {
  template <typename T>
  constexpr auto operator()(void (T::*method)(Args...)) const noexcept -> decltype(method) {
    return method;
  }
};
using Second = NonConstOverload<>;
struct Selector : First, Second {};
#endif

struct Receiver {
  void slot() {}
};

inline constexpr Selector selector{};
static_assert(sizeof(selector) == 1);

__declspec(noinline) bool matches(void (Receiver::*method)()) {
  return method == &Receiver::slot;
}

int main() {
  const Second* base = &selector;
  if (reinterpret_cast<std::uintptr_t>(base) != reinterpret_cast<std::uintptr_t>(&selector) + 1) {
    return 1;
  }
  return matches(selector(&Receiver::slot)) ? 0 : 2;
}
