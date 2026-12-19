/**
 * @file rtosal_zephyr.h
 * @brief OpenRTOSAL on Zephyr: a k_mutex as the lock, a k_sem of limit 1 as the wake, and
 *        its wait.
 *
 * Build: target_sources(app PRIVATE <OpenRTOSAL>/src/rtosal_zephyr.c) and
 * target_include_directories(app PRIVATE <OpenRTOSAL>/src) in the application's
 * CMakeLists.txt.
 *
 * Usage:
 *
 *   K_MUTEX_DEFINE(s_mutex);
 *   K_SEM_DEFINE(s_wake, 0, 1);                                // limit 1: wakes never pile up
 *
 *   owlink_set_lock(&wifi, rtosal_zephyr_lock, &s_mutex);      // a library's lock hook
 *   <library>_set_wake(rtosal_zephyr_wake, &s_wake);
 *   for (;;)                                                   // in the thread that waits
 *   {
 *     if (rtosal_zephyr_wait(&s_wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * k_sem_give() is allowed from an interrupt, so the one wake serves both contexts. A
 * k_mutex is recursive: a library that relies on a plain mutex never nests it anyway.
 *
 * A library that tries the lock when it is set is called from a thread with the kernel
 * running.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_ZEPHYR_H
#define RTOSAL_ZEPHYR_H

#include <zephyr/kernel.h>
#include "rtosal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** The lock (rtosal_lock_fn_t): @p mutex is a struct k_mutex *. Waits forever; false for
 *  NULL or when the call fails (k_mutex_lock() / k_mutex_unlock() not 0). */
bool rtosal_zephyr_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p sem is the struct k_sem * the waiting thread waits on.
 *  From a thread or an interrupt. */
void rtosal_zephyr_wake(void *sem);

/** Block the calling thread on @p sem until a wake or @p ms (at least 1; Zephyr rounds up
 *  to ticks): true when woken; false for NULL. */
bool rtosal_zephyr_wait(struct k_sem *sem, uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_ZEPHYR_H */
