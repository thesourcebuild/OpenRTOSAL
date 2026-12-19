/**
 * @file rtosal.h
 * @brief OpenRTOSAL: small RTOS adapters for a library's lock and wake hooks. What every
 *        adapter gives, and the two hook types.
 *
 * Every adapter (rtosal_<rtos>.h, for FreeRTOS, CMSIS-RTOS2, ThreadX, Zephyr, POSIX threads
 * and Win32) has the same three functions:
 *
 *   rtosal_<rtos>_lock(mutex, true)   locks the mutex, waiting as long as needed; true once
 *                                     locked
 *   rtosal_<rtos>_lock(mutex, false)  unlocks it; true once unlocked
 *   rtosal_<rtos>_wake(object)        wakes the task that sleeps in rtosal_<rtos>_wait();
 *                                     never waits itself
 *   rtosal_<rtos>_wait(object, ms)    sleeps until woken, or until ms have passed; true if
 *                                     woken, false if the time ran out
 *
 * The lock is one function for both directions because a library takes it as one hook. It
 * returns false only for a NULL handle or an RTOS error, and is never called from an
 * interrupt. The wake is what you hand to a library that sees events, so it can wake your
 * task. The wait is for your own task: milliseconds are rounded up to ticks, at least one,
 * so wait(0) still sleeps a tick instead of spinning.
 *
 * And helpers that create the mutex and the wake object without the RTOS's own calls:
 * rtosal_<rtos>_mutex_init(&storage) / _deinit() in your memory, _mutex_create() /
 * _delete() from the heap, the same for the wake object, with storage types such as
 * rtosal_threadx_mutex_t (README.md, "Creating the objects").
 *
 * A library declares its hooks with the two types below; every adapter then passes in
 * directly, without a cast, in C and C++. For example, with OpenWiFiLink on FreeRTOS:
 *
 *   static rtosal_freertos_mutex_t s_mutex;
 *   TaskHandle_t self;
 *
 *   // in the task that will poll, once the scheduler runs:
 *   owlink_set_lock(&wifi, rtosal_freertos_lock, rtosal_freertos_mutex_init(&s_mutex));
 *   self = rtosal_freertos_wake_self();
 *   if (self != NULL)
 *   {
 *     owlink_pico_w_set_wake(rtosal_freertos_wake, self);
 *   }
 *   for (;;)
 *   {
 *     if (rtosal_freertos_wait(owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * A library that tests the lock when it is given one (OpenWiFiLink's owlink_set_lock()
 * does) must be handed it from a running task: an RTOS only lets a running task wait on a
 * mutex.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_H
#define RTOSAL_H

#include <stdbool.h>
#include <stdint.h>

#define RTOSAL_VERSION_MAJOR 0
#define RTOSAL_VERSION_MINOR 2
#define RTOSAL_VERSION_PATCH 0
#define RTOSAL_VERSION "0.2.0"

#ifdef __cplusplus
extern "C" {
#endif

/** A lock hook: @p take true locks (waiting as long as needed), false unlocks; true when
 *  done. */
typedef bool (*rtosal_lock_fn_t)(void *arg, bool take);

/** A wake hook: wakes the task that waits; returns at once and never waits. */
typedef void (*rtosal_wake_fn_t)(void *arg);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_H */
