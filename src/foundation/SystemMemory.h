// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_SYSTEMMEMORY_H_
#define SCANTAILOR_FOUNDATION_SYSTEMMEMORY_H_

#include <cstdint>
#include <optional>

namespace SystemMemory {
/**
 * Returns an estimate of currently available physical RAM in bytes (capped by available
 * virtual address space on 32-bit Windows builds), or 0 if unavailable on this platform.
 */
uint64_t availableBytes();

/**
 * Overrides availableBytes() when non-empty (std::nullopt restores OS queries).
 */
void setAvailableBytesOverride(std::optional<uint64_t> bytes);
}  // namespace SystemMemory

#endif  // ifndef SCANTAILOR_FOUNDATION_SYSTEMMEMORY_H_
