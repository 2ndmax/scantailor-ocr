// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_SIMDDISPATCH_H_
#define SCANTAILOR_IMAGEPROC_SIMDDISPATCH_H_

#if defined(__x86_64__) || defined(_M_X64)
#define SCANTAILOR_X86_64 1
#else
#define SCANTAILOR_X86_64 0
#endif

#if defined(__GNUC__) || defined(__clang__)
#define SCANTAILOR_NOINLINE __attribute__((noinline))
#define SCANTAILOR_TARGET_AVX2 __attribute__((target("avx2")))
#elif defined(_MSC_VER)
#define SCANTAILOR_NOINLINE __declspec(noinline)
#define SCANTAILOR_TARGET_AVX2
#else
#define SCANTAILOR_NOINLINE
#define SCANTAILOR_TARGET_AVX2
#endif

#if SCANTAILOR_X86_64
#include <cstdint>
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

namespace imageproc {
namespace simd_detail {
#if SCANTAILOR_X86_64
inline uint64_t readXcr0() noexcept {
#if defined(_MSC_VER)
  return static_cast<uint64_t>(_xgetbv(0));
#else
  uint32_t eax = 0;
  uint32_t edx = 0;
  __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
  return (static_cast<uint64_t>(edx) << 32) | eax;
#endif
}

inline void cpuidLeaf(const int leaf, const int subleaf, int regs[4]) noexcept {
#if defined(_MSC_VER)
  __cpuidex(regs, leaf, subleaf);
#else
  __cpuid_count(leaf, subleaf, regs[0], regs[1], regs[2], regs[3]);
#endif
}

inline bool detectAvx2() noexcept {
  int regs[4] = {};
  cpuidLeaf(0, 0, regs);
  if (regs[0] < 7) {
    return false;
  }
  cpuidLeaf(1, 0, regs);
  const bool hasOsxsave = (regs[2] & (1 << 27)) != 0;
  const bool hasAvx = (regs[2] & (1 << 28)) != 0;
  if (!hasOsxsave || !hasAvx) {
    return false;
  }
  // Both XMM (bit 1) and YMM (bit 2) register states must be saved by the OS.
  if ((readXcr0() & 0x6u) != 0x6u) {
    return false;
  }
  cpuidLeaf(7, 0, regs);
  return (regs[1] & (1 << 5)) != 0;
}
#endif
}  // namespace simd_detail

inline bool hasAvx2() noexcept {
#if SCANTAILOR_X86_64
  static const bool supported = simd_detail::detectAvx2();
  return supported;
#else
  return false;
#endif
}
}  // namespace imageproc

#endif  // SCANTAILOR_IMAGEPROC_SIMDDISPATCH_H_
