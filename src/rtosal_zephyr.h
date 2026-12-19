/**
 * @file rtosal_zephyr.h
 * @brief OpenRTOSAL on Zephyr: a k_mutex as the lock, a k_sem of limit 1 as the wake, its
 *        wait, and helpers that create both.
 *
 * Build: target_sources(app PRIVATE <OpenRTOSAL>/src/rtosal_zephyr.c) and
 * target_include_directories(app PRIVATE <OpenRTOSAL>/src) in the application's
 * CMakeLists.txt.
 *
 * Usage:
 *
 *   static rtosal_zephyr_mutex_t s_mutex;
 *   static rtosal_zephyr_wake_t s_wake;
 *   rtosal_zephyr_wake_t *wake;
 *
 *   // in the thread that waits:
 *   owlink_set_lock(&wifi, rtosal_zephyr_lock, rtosal_zephyr_mutex_init(&s_mutex));
 *   wake = rtosal_zephyr_wake_init(&s_wake);
 *   if (wake != NULL)                                  // a NULL wake would make wait spin
 *   {
 *     <library>_set_wake(rtosal_zephyr_wake, wake);
 *   }
 *   for (;;)
 *   {
 *     if (rtosal_zephyr_wait(wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating: _mutex_init(&storage) / _wake_init(&storage) in your memory (k_mutex_init(),
 * k_sem_init() with a limit of 1), or _mutex_create() / _wake_create() from Zephyr's heap
 * (k_malloc()), which exist only when the build has that heap (K_HEAP_MEM_POOL_SIZE above 0:
 * CONFIG_HEAP_MEM_POOL_SIZE plus what subsystems add). NULL on failure. With
 * CONFIG_USERSPACE a k_malloc'd object is not a kernel object: the _create helpers are for
 * kernel-mode threads only. A k_mutex has priority inheritance and is always recursive (its
 * owner may take it again); a library that never nests its lock doesn't notice. deinit has
 * nothing to end (Zephyr keeps no list of them). Init an object once; deinit or delete it
 * only when no thread holds or waits on it and after the library has let go of it; delete
 * only what create returned.
 *
 * k_sem_give() is allowed from an interrupt, so the one wake serves both contexts.
 *
 * A library that tests the lock when it is given one is handed it from a thread with the
 * kernel running.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_ZEPHYR_H
#define RTOSAL_ZEPHYR_H

#include <zephyr/kernel.h>
#include "rtosal.h"

/* The heap helpers exist when k_malloc() does. */
#if defined(K_HEAP_MEM_POOL_SIZE) && (K_HEAP_MEM_POOL_SIZE > 0)
#define RTOSAL_ZEPHYR_HAS_HEAP 1
#else
#define RTOSAL_ZEPHYR_HAS_HEAP 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Storage for a mutex, and for the wake object (a semaphore). */
typedef struct k_mutex rtosal_zephyr_mutex_t;
typedef struct k_sem rtosal_zephyr_wake_t;

/** The lock (rtosal_lock_fn_t): @p mutex is an rtosal_zephyr_mutex_t *. Waits forever;
 *  false for NULL or when the call fails (k_mutex_lock() / k_mutex_unlock() not 0). */
bool rtosal_zephyr_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p wake is the rtosal_zephyr_wake_t * the waiting thread
 *  waits on. From a thread or an interrupt. */
void rtosal_zephyr_wake(void *wake);

/** Sleep on @p wake until a wake or @p ms (at least 1; Zephyr rounds up to ticks): true when
 *  woken; false for NULL. */
bool rtosal_zephyr_wait(rtosal_zephyr_wake_t *wake, uint32_t ms);

/** A mutex in @p storage (k_mutex_init()); NULL for NULL or on failure. */
rtosal_zephyr_mutex_t *rtosal_zephyr_mutex_init(rtosal_zephyr_mutex_t *storage);

/** End a mutex made by _mutex_init(): nothing to end; false for NULL. */
bool rtosal_zephyr_mutex_deinit(rtosal_zephyr_mutex_t *mutex);

/** The wake object in @p storage (k_sem_init(), count 0, limit 1); NULL for NULL or on
 *  failure. */
rtosal_zephyr_wake_t *rtosal_zephyr_wake_init(rtosal_zephyr_wake_t *storage);

/** End a wake object made by _wake_init(): nothing to end; false for NULL. */
bool rtosal_zephyr_wake_deinit(rtosal_zephyr_wake_t *wake);

#if RTOSAL_ZEPHYR_HAS_HEAP
/** A mutex from Zephyr's heap; NULL when it is full. Kernel-mode threads only. */
rtosal_zephyr_mutex_t *rtosal_zephyr_mutex_create(void);

/** Free a mutex made by _mutex_create(); false for NULL. */
bool rtosal_zephyr_mutex_delete(rtosal_zephyr_mutex_t *mutex);

/** The wake object from Zephyr's heap; NULL when it is full. Kernel-mode threads only. */
rtosal_zephyr_wake_t *rtosal_zephyr_wake_create(void);

/** Free a wake object made by _wake_create(); false for NULL. */
bool rtosal_zephyr_wake_delete(rtosal_zephyr_wake_t *wake);
#endif

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_ZEPHYR_H */
