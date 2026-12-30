// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SystemMemory.h"

#include <algorithm>
#include <mutex>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__)
#include <fstream>
#include <string>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif

namespace SystemMemory {
namespace {
std::mutex g_overrideMutex;
std::optional<uint64_t> g_availableBytesOverride;
}  // namespace

void setAvailableBytesOverride(const std::optional<uint64_t> bytes) {
  const std::lock_guard<std::mutex> lock(g_overrideMutex);
  g_availableBytesOverride = bytes;
}

uint64_t availableBytes() {
  {
    const std::lock_guard<std::mutex> lock(g_overrideMutex);
    if (g_availableBytesOverride) {
      return *g_availableBytesOverride;
    }
  }
#if defined(_WIN32)
  MEMORYSTATUSEX status{};
  status.dwLength = sizeof(status);
  if (!GlobalMemoryStatusEx(&status)) {
    return 0;
  }
  uint64_t avail = static_cast<uint64_t>(status.ullAvailPhys);
  if (sizeof(void*) <= 4) {
    avail = std::min(avail, static_cast<uint64_t>(status.ullAvailVirtual));
  }
  return avail;
#elif defined(__linux__)
  std::ifstream meminfo("/proc/meminfo");
  if (!meminfo) {
    return 0;
  }
  std::string key;
  uint64_t valueKb = 0;
  std::string unit;
  uint64_t memFreeKb = 0;
  while (meminfo >> key >> valueKb >> unit) {
    if (key == "MemAvailable:") {
      return valueKb * 1024u;
    }
    if (key == "MemFree:") {
      memFreeKb = valueKb;
    }
  }
  return memFreeKb * 1024u;
#elif defined(__APPLE__)
  mach_port_t host = mach_host_self();
  vm_size_t pageSize = 0;
  if (host_page_size(host, &pageSize) != KERN_SUCCESS) {
    return 0;
  }
  vm_statistics64_data_t vmStats{};
  mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
  if (host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vmStats), &count) != KERN_SUCCESS) {
    return 0;
  }
  const uint64_t availPages = static_cast<uint64_t>(vmStats.free_count) + static_cast<uint64_t>(vmStats.inactive_count)
                              + static_cast<uint64_t>(vmStats.purgeable_count);
  return availPages * static_cast<uint64_t>(pageSize);
#else
  return 0;
#endif
}
}  // namespace SystemMemory
