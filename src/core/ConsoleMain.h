// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_CONSOLEMAIN_H_
#define SCANTAILOR_CORE_CONSOLEMAIN_H_

#include <cstdio>
#include <exception>
#include <type_traits>

template <typename Run, typename Report>
int runConsoleMain(Run run, Report report) noexcept {
  static_assert(std::is_nothrow_invocable_r_v<int, Report&, const char*>);
  try {
    return run();
  } catch (const std::exception& e) {
    return report(e.what());
  } catch (...) {
    return report(nullptr);
  }
}

inline int runToolMain(int (*run)(int, char**), int argc, char** argv) noexcept {
  return runConsoleMain([&] { return run(argc, argv); },
                        [](const char* detail) noexcept {
                          std::fprintf(stderr, "Error: %s\n", detail ? detail : "unknown exception");
                          return 1;
                        });
}

#endif  // SCANTAILOR_CORE_CONSOLEMAIN_H_
