/**
 * @file rtosal_threadx.h
 * @brief OpenRTOSAL on ThreadX (Eclipse ThreadX): a mutex as the lock, a semaphore with a
 *        ceiling of 1 as the wake, its wait, and helpers that create both.
 *
 * ThreadX's own API is prefixed tx_ ("tx" stands for ThreadX). With the helpers and the
 * rtosal_threadx_* types below, your code needs no tx_ call or TX_ type to create the lock
 * and the wake; only the dynamic helpers take a byte pool you create (tx_byte_pool_create()).
 *
 * Build: CMake links rtosal_threadx; elsewhere add rtosal_threadx.c and src/ to the build.
 *
 * Usage:
 *
 *   static rtosal_threadx_mutex_t s_mutex;
 *   static rtosal_threadx_wake_t s_wake;
 *   rtosal_threadx_wake_t *wake;
 *
 *   // in the thread that waits (handing the lock to a library that tests it needs a
 *   // running thread, not tx_application_define()):
 *   owlink_set_lock(&wifi, rtosal_threadx_lock, rtosal_threadx_mutex_init(&s_mutex));
 *   wake = rtosal_threadx_wake_init(&s_wake);
 *   if (wake != NULL)                                  // a NULL wake would make wait spin
 *   {
 *     <library>_set_wake(rtosal_threadx_wake, wake);
 *   }
 *   for (;;)
 *   {
 *     if (rtosal_threadx_wait(wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating: _mutex_init(&storage) / _wake_init(&storage) in your memory, or
 * _mutex_create(pool) / _wake_create(pool) from a byte pool; NULL on failure. The mutex has
 * priority inheritance (TX_INHERIT). A ThreadX mutex is always recursive (its owner may take
 * it again); a library that never nests its lock doesn't notice. Creating is allowed in
 * tx_application_define() and in threads; deinit and delete are not (ThreadX returns
 * TX_CALLER_ERROR there, so they return false and free nothing). That check, and so
 * delete's "free only after ThreadX deleted it", rely on ThreadX's error checking, on unless
 * the build defines TX_DISABLE_ERROR_CHECKING. Init an object once (ThreadX refuses a second
 * create on the same storage); deinit or delete it only when no thread holds or waits on it
 * and after the library has let go of it; delete only what create returned.
 *
 * The wake puts the semaphore with a ceiling of 1 (tx_semaphore_ceiling_put()), so wakes
 * never pile up; it is allowed from an interrupt. The wait converts milliseconds with
 * TX_TIMER_TICKS_PER_SECOND (100 unless the build defines it): it must match the rate the
 * port really ticks at.
 *
 * A library that tests the lock when it is given one (OpenWiFiLink's owlink_set_lock()) is
 * handed it from a thread, not from tx_application_define(): there tx_mutex_get() with
 * TX_WAIT_FOREVER fails (TX_WAIT_ERROR).
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_THREADX_H
#define RTOSAL_THREADX_H

#include "rtosal.h"
#include "tx_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Storage for a mutex, and for the wake object (a semaphore). */
typedef TX_MUTEX rtosal_threadx_mutex_t;
typedef TX_SEMAPHORE rtosal_threadx_wake_t;

/** The lock (rtosal_lock_fn_t): @p mutex is an rtosal_threadx_mutex_t *. Waits forever;
 *  false for NULL or when the call fails (not TX_SUCCESS). */
bool rtosal_threadx_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p wake is the rtosal_threadx_wake_t * the waiting thread
 *  waits on. From a thread or an interrupt. */
void rtosal_threadx_wake(void *wake);

/** Sleep on @p wake until a wake or @p ms (rounded up to ticks, at least one): true when
 *  woken; false for NULL. */
bool rtosal_threadx_wait(rtosal_threadx_wake_t *wake, uint32_t ms);

/** A mutex in @p storage (tx_mutex_create(), TX_INHERIT); NULL for NULL or on failure. */
rtosal_threadx_mutex_t *rtosal_threadx_mutex_init(rtosal_threadx_mutex_t *storage);

/** End a mutex made by _mutex_init(): true when tx_mutex_delete() succeeded. */
bool rtosal_threadx_mutex_deinit(rtosal_threadx_mutex_t *mutex);

/** A mutex from @p pool (allocated with TX_NO_WAIT); NULL for NULL or on failure (the memory
 *  is given back). */
rtosal_threadx_mutex_t *rtosal_threadx_mutex_create(TX_BYTE_POOL *pool);

/** End a mutex made by _mutex_create() and give its memory back to the pool, only after
 *  tx_mutex_delete() succeeded; true when both did. */
bool rtosal_threadx_mutex_delete(rtosal_threadx_mutex_t *mutex);

/** The wake object in @p storage (tx_semaphore_create(), count 0); NULL for NULL or on
 *  failure. */
rtosal_threadx_wake_t *rtosal_threadx_wake_init(rtosal_threadx_wake_t *storage);

/** End a wake object made by _wake_init(): true when tx_semaphore_delete() succeeded. */
bool rtosal_threadx_wake_deinit(rtosal_threadx_wake_t *wake);

/** The wake object from @p pool; NULL for NULL or on failure. */
rtosal_threadx_wake_t *rtosal_threadx_wake_create(TX_BYTE_POOL *pool);

/** End a wake object made by _wake_create() and give its memory back, only after
 *  tx_semaphore_delete() succeeded; true when both did. */
bool rtosal_threadx_wake_delete(rtosal_threadx_wake_t *wake);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_THREADX_H */
