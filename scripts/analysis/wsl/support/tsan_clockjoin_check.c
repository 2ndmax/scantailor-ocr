// Copyright (C) 2026 ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license in the LICENSE file.

#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static int shared;

static void* write_value(void* arg) {
  shared = 1;
  return arg;
}

int main(int argc, char** argv) {
  const int race = argc == 2 && strcmp(argv[1], "--race") == 0;
  // Repeated creation exercises reuse of a pthread ID after a successful join.
  for (int i = 0; i < (race ? 1 : 32); ++i) {
    pthread_t thread;
    if (pthread_create(&thread, NULL, write_value, &shared) != 0) {
      return 1;
    }
    if (race) {
      // Intentionally unsynchronized. TSan must report this write before CTest starts.
      shared = 2;
    }
    struct timespec deadline;
    if (clock_gettime(CLOCK_MONOTONIC, &deadline) != 0) {
      return 1;
    }
    deadline.tv_sec += 5;
    void* result = NULL;
    if (pthread_clockjoin_np(thread, &result, CLOCK_MONOTONIC, i % 2 ? NULL : &deadline) != 0 || result != &shared
        || (!race && shared != 1)) {
      return 1;
    }
    shared = 0;
  }
  puts("clockjoin check completed");
  return 0;
}
