/**
 * @file rtosal_pthread.h
 * @brief OpenRTOSAL with POSIX threads (Linux, macOS, other POSIX hosts): a pthread mutex as
 *        the lock, a condition variable with a flag as the wake, its wait, and helpers that
 *        create both.
 *
 * Build: CMake links rtosal_pthread (which adds the threads library); elsewhere add
 * rtosal_pthread.c and src/ to the build, and the threads library. A file that includes this
 * header in a strict C99 build defines _POSIX_C_SOURCE 200809L before any include.
 *
 * Usage:
 *
 *   static rtosal_pthread_mutex_t s_mutex;
 *   static rtosal_pthread_wake_t s_wake;
 *   rtosal_pthread_wake_t *wake;
 *
 *   owlink_set_lock(&wifi, rtosal_pthread_lock, rtosal_pthread_mutex_init(&s_mutex));
 *   wake = rtosal_pthread_wake_init(&s_wake);
 *   if (wake != NULL)                                  // a NULL wake would make wait spin
 *   {
 *     <library>_set_wake(rtosal_pthread_wake, wake);
 *   }
 *   for (;;)                                           // in the thread that waits
 *   {
 *     if (rtosal_pthread_wait(wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating: _mutex_init(&storage) / _wake_init(&storage) in your memory, or _mutex_create()
 * / _wake_create() with malloc(); NULL on failure. The mutex is an error-checking one
 * (PTHREAD_MUTEX_ERRORCHECK): a second lock by its owner, or an unlock by another thread,
 * fails (the adapter returns false) instead of being undefined. No priority inheritance.
 * Init an object once; deinit or delete it only when no thread holds or waits on it (POSIX
 * leaves destroying a held mutex undefined; glibc returns EBUSY) and after the library has
 * let go of it; delete only what create returned.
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

/** Storage for a mutex. */
typedef pthread_mutex_t rtosal_pthread_mutex_t;

/** What the waiting thread waits on: a wake sets pending and signals. */
typedef struct
{
  pthread_mutex_t mutex;
  pthread_cond_t cond;
  bool pending;
} rtosal_pthread_wake_t;

/** The lock (rtosal_lock_fn_t): @p mutex is an rtosal_pthread_mutex_t *. Waits as long as
 *  needed; false for NULL or when the call fails (not 0). */
bool rtosal_pthread_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p wake is the rtosal_pthread_wake_t * the waiting thread
 *  waits on. */
void rtosal_pthread_wake(void *wake);

/** Sleep until a wake or @p ms (at least 1): true when woken; false for NULL. */
bool rtosal_pthread_wait(rtosal_pthread_wake_t *wake, uint32_t ms);

/** An error-checking mutex in @p storage; NULL for NULL or on failure. */
rtosal_pthread_mutex_t *rtosal_pthread_mutex_init(rtosal_pthread_mutex_t *storage);

/** End a mutex made by _mutex_init() (pthread_mutex_destroy()): true when it ended. */
bool rtosal_pthread_mutex_deinit(rtosal_pthread_mutex_t *mutex);

/** An error-checking mutex from malloc(); NULL on failure. */
rtosal_pthread_mutex_t *rtosal_pthread_mutex_create(void);

/** End a mutex made by _mutex_create() and free it, only once it ended; true when it did. */
bool rtosal_pthread_mutex_delete(rtosal_pthread_mutex_t *mutex);

/** Prepare the wake object in @p wake; NULL for NULL or on failure (what was set up is
 *  undone). Since 0.2.0 it returns the object, not a bool: a test of it in a condition reads
 *  the same. */
rtosal_pthread_wake_t *rtosal_pthread_wake_init(rtosal_pthread_wake_t *wake);

/** End a wake object made by _wake_init(): true when both its parts ended. */
bool rtosal_pthread_wake_deinit(rtosal_pthread_wake_t *wake);

/** The wake object from malloc(); NULL on failure. */
rtosal_pthread_wake_t *rtosal_pthread_wake_create(void);

/** End a wake object made by _wake_create() and free it, only once it ended. */
bool rtosal_pthread_wake_delete(rtosal_pthread_wake_t *wake);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_PTHREAD_H */
