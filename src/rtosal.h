/**
 * @file rtosal.h
 * @brief OpenRTOSAL: small RTOS adapters with one shape on every RTOS. What every adapter
 *        gives, the hook types, the timeout constants and the thread entry type.
 *
 * Every adapter (rtosal_<rtos>.h, for FreeRTOS, CMSIS-RTOS2, ThreadX, Zephyr, POSIX threads
 * and Win32) has the same three functions for a library's hooks:
 *
 *   rtosal_<rtos>_lock(mutex, true)   locks the mutex, waiting as long as needed; true once
 *                                     locked
 *   rtosal_<rtos>_lock(mutex, false)  unlocks it; true once unlocked
 *   rtosal_<rtos>_wake(object)        wakes the task that sleeps in rtosal_<rtos>_wait();
 *                                     never waits itself
 *   rtosal_<rtos>_wait(object, ms)    sleeps until woken, or until ms have passed; true if
 *                                     woken, false if the time ran out
 *
 * The lock is one function for both directions because a library takes it as one hook; it
 * returns false for a NULL handle, an RTOS error, or a mutex the RTOS says the caller may not
 * lock or unlock (each header says which). Never call it from an interrupt. The wake is what
 * you hand to a library that sees events, so it can wake your task. The wait is for your own
 * task: milliseconds are rounded up to ticks, at least one, so wait(0) still sleeps a tick
 * instead of spinning, and it has no "forever".
 *
 * Each adapter also has, where its RTOS allows:
 *   - helpers that create the objects: _create_static(&storage) in your memory, ended by
 *     _delete_static(); _create_heap() where the helper allocates, ended by _delete_heap()
 *     (CREATING_OBJECTS.md);
 *   - a mutex lock with a timeout, and a recursive mutex (MUTEXES.md);
 *   - semaphores, binary and counting (SEMAPHORES.md);
 *   - queues (QUEUES.md);
 *   - threads (THREADS.md).
 * A helper the RTOS's configuration can't support isn't declared.
 *
 * Calls that wait take a timeout in milliseconds: RTOSAL_NO_WAIT (0) returns at once,
 * RTOSAL_WAIT_FOREVER waits until done, anything else is rounded up to ticks. (That is not
 * rtosal_<rtos>_wait(), whose rules are above.)
 *
 * A library declares its hooks with the two types below; every adapter then passes in
 * directly, without a cast, in C and C++. For example, with OpenWiFiLink on FreeRTOS:
 *
 *   static rtosal_freertos_mutex_t s_mutex;
 *   TaskHandle_t self;
 *
 *   // in the task that will poll, once the scheduler runs:
 *   owlink_set_lock(&wifi, rtosal_freertos_lock, rtosal_freertos_mutex_create_static(&s_mutex));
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
#define RTOSAL_VERSION_MINOR 3
#define RTOSAL_VERSION_PATCH 0
#define RTOSAL_VERSION "0.3.0"

/** Timeout for calls that wait (queues, semaphores, the timed mutex lock): don't wait. */
#define RTOSAL_NO_WAIT 0U

/** Timeout for calls that wait: until done (each RTOS's "forever"; a wait an RTOS ends early
 *  is waited again where the adapter can tell, see each header). */
#define RTOSAL_WAIT_FOREVER 0xFFFFFFFFU

#ifdef __cplusplus
extern "C" {
#endif

/** A lock hook: @p take true locks (waiting as long as needed), false unlocks; true when
 *  done. */
typedef bool (*rtosal_lock_fn_t)(void *arg, bool take);

/** A wake hook: wakes the task that waits; returns at once and never waits. */
typedef void (*rtosal_wake_fn_t)(void *arg);

/** A thread's entry: runs with the @p arg given at creation; returning ends the thread. */
typedef void (*rtosal_thread_fn_t)(void *arg);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_H */
