// Copyright (C) 2026 ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license in the LICENSE file.

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>

/*
 * Temporary TSan compatibility shim for glibc's pthread_clockjoin_np on Linux.
 *
 * Qt 6.10's QThread::wait() joins exclusively via pthread_clockjoin_np, which
 * lacks an interceptor in GCC 15/16 libtsan2 and LLVM 21/22/23 compiler-rt
 * (https://github.com/llvm/llvm-project/commit/60cd43d2cecff2b9ca9bf6c45bccadb878f545d7).
 *
 * Compile WITHOUT -fsanitize=thread.
 */

extern int __interceptor_pthread_clockjoin_np(pthread_t, void**, clockid_t, const struct timespec*)
    __attribute__((weak));
extern int __interceptor_pthread_join(pthread_t, void**) __attribute__((weak));

typedef int (*real_clockjoin_fn)(pthread_t, void**, clockid_t, const struct timespec*);

static int timespec_cmp(const struct timespec* a, const struct timespec* b) {
  if (a->tv_sec != b->tv_sec) {
    return (a->tv_sec < b->tv_sec) ? -1 : 1;
  }
  if (a->tv_nsec != b->tv_nsec) {
    return (a->tv_nsec < b->tv_nsec) ? -1 : 1;
  }
  return 0;
}

int pthread_clockjoin_np(pthread_t thread, void** retval, clockid_t clockid, const struct timespec* abstime) {
  /* 1. Delegate directly when running under a TSan runtime that already intercepts it. */
  if (__interceptor_pthread_clockjoin_np != NULL) {
    return __interceptor_pthread_clockjoin_np(thread, retval, clockid, abstime);
  }
  /* 2. Forward transparently to glibc when TSan is not active in this process. */
  if (__interceptor_pthread_join == NULL) {
    real_clockjoin_fn real_fn = (real_clockjoin_fn) dlsym(RTLD_NEXT, "pthread_clockjoin_np");
    if (real_fn == NULL) {
      return ENOSYS;
    }
    return real_fn(thread, retval, clockid, abstime);
  }
  /* 3. TSan is active without a pthread_clockjoin_np interceptor. */
  if (clockid != CLOCK_REALTIME && clockid != CLOCK_MONOTONIC) {
    return EINVAL;
  }
  if (abstime == NULL) {
    return pthread_join(thread, retval);
  }
  if (abstime->tv_nsec < 0 || abstime->tv_nsec >= 1000000000L) {
    return EINVAL;
  }
  if (clockid == CLOCK_REALTIME) {
    return pthread_timedjoin_np(thread, retval, abstime);
  }
  /* Translate monotonic deadlines for the intercepted timed join. A backwards wall-clock
   * adjustment during a wait can extend it. Keep this workaround confined to TSan tests. */
  for (;;) {
    struct timespec now_mono, now_real;
    if (clock_gettime(CLOCK_MONOTONIC, &now_mono) != 0) {
      return EINVAL;
    }
    if (timespec_cmp(abstime, &now_mono) <= 0) {
      int rc = pthread_tryjoin_np(thread, retval);
      return (rc == EBUSY) ? ETIMEDOUT : rc;
    }
    if (clock_gettime(CLOCK_REALTIME, &now_real) != 0) {
      return EINVAL;
    }

    time_t rem_sec = abstime->tv_sec - now_mono.tv_sec;
    long rem_nsec = abstime->tv_nsec - now_mono.tv_nsec;
    if (rem_nsec < 0) {
      rem_sec -= 1;
      rem_nsec += 1000000000L;
    }
    /* Cap slice to 3600s to avoid time_t overflow on far-future monotonic deadlines. */
    if (rem_sec > 3600) {
      rem_sec = 3600;
      rem_nsec = 0;
    }
    struct timespec real_deadline;
    real_deadline.tv_sec = now_real.tv_sec + rem_sec;
    real_deadline.tv_nsec = now_real.tv_nsec + rem_nsec;
    if (real_deadline.tv_nsec >= 1000000000L) {
      real_deadline.tv_sec += 1;
      real_deadline.tv_nsec -= 1000000000L;
    }
    int rc = pthread_timedjoin_np(thread, retval, &real_deadline);
    if (rc != ETIMEDOUT) {
      return rc;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &now_mono) != 0) {
      return ETIMEDOUT;
    }
    if (timespec_cmp(abstime, &now_mono) <= 0) {
      return ETIMEDOUT;
    }
  }
}
