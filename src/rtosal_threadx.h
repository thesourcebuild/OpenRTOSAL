/**
 * @file rtosal_threadx.h
 * @brief OpenRTOSAL on ThreadX (Eclipse ThreadX): a mutex as the lock, a semaphore with a
 *        ceiling of 1 as the wake, and its wait.
 *
 * Build: CMake links rtosal_threadx; elsewhere add rtosal_threadx.c and src/ to the build.
 *
 * Usage:
 *
 *   static TX_MUTEX s_mutex;
 *   static TX_SEMAPHORE s_wake;
 *
 *   tx_mutex_create(&s_mutex, "lock", TX_NO_INHERIT);
 *   tx_semaphore_create(&s_wake, "wake", 0);
 *   owlink_set_lock(&wifi, rtosal_threadx_lock, &s_mutex);      // a library's lock hook
 *   <library>_set_wake(rtosal_threadx_wake, &s_wake);
 *   for (;;)                                                    // in the thread that waits
 *   {
 *     if (rtosal_threadx_wait(&s_wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * The wake puts the semaphore with a ceiling of 1 (tx_semaphore_ceiling_put()), so wakes
 * never pile up; it is allowed from an interrupt. The wait converts milliseconds with
 * TX_TIMER_TICKS_PER_SECOND (100 unless the build defines it): it must match the rate the
 * port really ticks at.
 *
 * A library that tries the lock when it is set is called from a thread, not from
 * tx_application_define(): there tx_mutex_get() with TX_WAIT_FOREVER fails (TX_WAIT_ERROR).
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

/** The lock (rtosal_lock_fn_t): @p mutex is a TX_MUTEX *. Waits forever; false for NULL or
 *  when the call fails (not TX_SUCCESS). */
bool rtosal_threadx_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p sem is the TX_SEMAPHORE * the waiting thread waits on.
 *  From a thread or an interrupt. */
void rtosal_threadx_wake(void *sem);

/** Block the calling thread on @p sem until a wake or @p ms (rounded up to ticks, at least
 *  one): true when woken; false for NULL. */
bool rtosal_threadx_wait(TX_SEMAPHORE *sem, uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_THREADX_H */
