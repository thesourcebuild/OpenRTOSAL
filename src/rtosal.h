/**
 * @file rtosal.h
 * @brief OpenRTOSAL: small RTOS adapters for a library's lock and wake hooks. The contract
 *        every adapter keeps, and the two hook types.
 *
 * A library that may be used from several tasks takes a lock hook; a library that sees
 * events can take a wake hook, which signals the task that waits for it. OpenRTOSAL gives
 * both for FreeRTOS, CMSIS-RTOS2, ThreadX, Zephyr, POSIX threads and Win32
 * (rtosal_<rtos>.h), plus the wait of the task that is woken. They all have one shape, so a
 * library that declares its hooks with these types takes any of them without a cast:
 *
 *   bool lock(void *arg, bool take);   take true: wait until held; false: give back.
 *                                      True when done; false for a NULL handle or an RTOS
 *                                      error. Never from an interrupt.
 *   void wake(void *arg);              signal the waiting task: returns at once, never
 *                                      blocks. Which contexts each adapter allows (a task,
 *                                      an interrupt) is in its header.
 *   bool wait(<object>, uint32_t ms);  block the calling task until a wake or ms, rounded up
 *                                      to ticks (computed in 64 bits, at least one, so 0
 *                                      never spins; clamped below the RTOS's "forever").
 *                                      True when woken.
 *
 * The argument comes first, then the rest. The application creates the mutex and the wake
 * object (statically where the RTOS can) and hands the adapters to the library:
 *
 *   static StaticSemaphore_t s_mutex_buf;
 *   SemaphoreHandle_t mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
 *   owlink_set_lock(&wifi, rtosal_freertos_lock, mutex);            // OpenWiFiLink, say
 *   owlink_pico_w_set_wake(rtosal_freertos_wake, xTaskGetCurrentTaskHandle());
 *   for (;;)
 *   {
 *     if (rtosal_freertos_wait(owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * A library that tries the lock when it is set (OpenWiFiLink's owlink_set_lock() does)
 * must be called from a task with the kernel running.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_H
#define RTOSAL_H

#include <stdbool.h>
#include <stdint.h>

#define RTOSAL_VERSION_MAJOR 0
#define RTOSAL_VERSION_MINOR 1
#define RTOSAL_VERSION_PATCH 0
#define RTOSAL_VERSION "0.1.0"

#ifdef __cplusplus
extern "C" {
#endif

/** A lock hook: @p take true takes the lock (waiting as long as it takes), false gives it
 *  back; true when done. */
typedef bool (*rtosal_lock_fn_t)(void *arg, bool take);

/** A wake hook: signals the task that waits; returns at once and never blocks. */
typedef void (*rtosal_wake_fn_t)(void *arg);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_H */
