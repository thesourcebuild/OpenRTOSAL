/**
 * @file rtosal_pthread.h
 * @brief OpenRTOSAL with POSIX threads (Linux, macOS, other POSIX hosts): a pthread mutex as
 *        the lock, a condition variable with a flag as the wake, and its wait.
 *
 * Build: CMake links rtosal_pthread (which adds the threads library); elsewhere add
 * rtosal_pthread.c and src/ to the build, and the threads library. A file that includes this
 * header in a strict C99 build defines _POSIX_C_SOURCE 200809L before any include.
 *
 * Usage:
 *
 *   static pthread_mutex_t s_mutex = PTHREAD_MUTEX_INITIALIZER;
 *   static rtosal_pthread_wake_t s_wake;
 *
 *   rtosal_pthread_wake_init(&s_wake);
 *   owlink_set_lock(&wifi, rtosal_pthread_lock, &s_mutex);     // a library's lock hook
 *   <library>_set_wake(rtosal_pthread_wake, &s_wake);
 *   for (;;)                                                   // in the thread that waits
 *   {
 *     if (rtosal_pthread_wait(&s_wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * The wait times out on CLOCK_MONOTONIC. macOS has no pthread_condattr_setclock(): there it
 * uses CLOCK_REALTIME, so a step of the wall clock can lengthen or shorten one wait. Tested
 * on Linux.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_PTHREAD_H
#define RTOSAL_PTHREAD_H

#include <pthread.h>
#include "rtosal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** What the waiting thread waits on: a wake sets pending and signals. */
typedef struct
{
  pthread_mutex_t mutex;
  pthread_cond_t cond;
  bool pending;
} rtosal_pthread_wake_t;

/** The lock (rtosal_lock_fn_t): @p mutex is a pthread_mutex_t *. Waits as long as it takes;
 *  false for NULL or when the call fails (not 0). */
bool rtosal_pthread_lock(void *mutex, bool take);

/** Prepare @p wake once, before it is used. False for NULL or when a pthread call failed. */
bool rtosal_pthread_wake_init(rtosal_pthread_wake_t *wake);

/** The wake (rtosal_wake_fn_t): @p wake is the rtosal_pthread_wake_t * the waiting thread
 *  waits on. */
void rtosal_pthread_wake(void *wake);

/** Block the calling thread until a wake or @p ms (at least 1): true when woken; false for
 *  NULL. */
bool rtosal_pthread_wait(rtosal_pthread_wake_t *wake, uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_PTHREAD_H */
