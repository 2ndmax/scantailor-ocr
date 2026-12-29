// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_CONSOLEMAIN_H_
#define SCANTAILOR_CORE_CONSOLEMAIN_H_

#include <exception>
#include <iostream>

inline int runToolMain(int (*run)(int, char**), int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "Error: " << e.what() << "\n";
    return 1;
  } catch (...) {
    std::cerr << "Error: unknown exception\n";
    return 1;
  }
}

#endif  // SCANTAILOR_CORE_CONSOLEMAIN_H_
