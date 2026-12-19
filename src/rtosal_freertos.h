/**
 * @file rtosal_freertos.h
 * @brief OpenRTOSAL on FreeRTOS: a mutex as the lock, the waiting task's notification as the
 *        wake, its wait, and helpers that create the mutex. FreeRTOS V10.4.0 or later
 *        (indexed task notifications).
 *
 * Build: CMake links rtosal_freertos; ESP-IDF adds this repository's folder as the component
 * OpenRTOSAL (REQUIRES OpenRTOSAL); elsewhere add rtosal_freertos.c and src/ to the build.
 *
 * Usage, in the task that waits, once the scheduler runs:
 *
 *   static rtosal_freertos_mutex_t s_mutex;
 *   TaskHandle_t self;
 *
 *   owlink_set_lock(&wifi, rtosal_freertos_lock, rtosal_freertos_mutex_init(&s_mutex));
 *   self = rtosal_freertos_wake_self();
 *   if (self != NULL)                                   // NULL before the scheduler runs
 *   {
 *     owlink_pico_w_set_wake(rtosal_freertos_wake, self);
 *   }
 *   for (;;)
 *   {
 *     if (rtosal_freertos_wait(owlink_poll(&wifi)))   // woken by the hook
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating the mutex: rtosal_freertos_mutex_init(&storage) in your memory
 * (xSemaphoreCreateMutexStatic(): configSUPPORT_STATIC_ALLOCATION 1), or
 * rtosal_freertos_mutex_create() from FreeRTOS's heap (xSemaphoreCreateMutex():
 * configSUPPORT_DYNAMIC_ALLOCATION 1); both need configUSE_MUTEXES 1, else they don't exist.
 * Either gives NULL on failure. A FreeRTOS mutex has priority inheritance. Init an object
 * once (initialising one in use resets it); deinit or delete it only when no task holds it
 * and after the library has let go of it; delete only what create returned.
 *
 * The wake has no object: it is the waiting task's notification RTOSAL_FREERTOS_NOTIFY_INDEX
 * (0 by default). rtosal_freertos_wake_self() gives the calling task's handle, so call it in
 * the task that waits: called anywhere else it gives that context's task, and the hook would
 * wake the wrong one. Before the scheduler has started it gives NULL, when
 * xTaskGetSchedulerState() exists (INCLUDE_xTaskGetSchedulerState 1 or configUSE_TIMERS 1;
 * without either there is no such check). It needs INCLUDE_xTaskGetCurrentTaskHandle 1 or
 * configUSE_MUTEXES 1.
 *
 * A task that uses notification index 0 for something else sets another for the whole build
 * (it must reach rtosal_freertos.c): under ESP-IDF,
 * idf_build_set_property(COMPILE_DEFINITIONS "RTOSAL_FREERTOS_NOTIFY_INDEX=1" APPEND) in the
 * project's CMakeLists.txt; elsewhere a definition on the target that compiles this file. It
 * must be below configTASK_NOTIFICATION_ARRAY_ENTRIES.
 *
 * Which wake: rtosal_freertos_wake() where the hook runs in a task,
 * rtosal_freertos_wake_from_isr() where it runs in an interrupt. The latter requests a
 * context switch with portYIELD_FROM_ISR() before the interrupt returns: right on the
 * Cortex-M, Xtensa and RISC-V ports; check the port's documentation on others.
 *
 * A library that tests the lock when it is given one (OpenWiFiLink's owlink_set_lock()) is
 * handed it from a task with the scheduler running.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_FREERTOS_H
#define RTOSAL_FREERTOS_H

#include "rtosal.h"

#if defined(ESP_PLATFORM)
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#else
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
#endif

/** The waiting task's notification used for the wake. */
#ifndef RTOSAL_FREERTOS_NOTIFY_INDEX
#define RTOSAL_FREERTOS_NOTIFY_INDEX 0
#endif

#if !defined(configTASK_NOTIFICATION_ARRAY_ENTRIES)
#error "OpenRTOSAL's FreeRTOS adapter needs FreeRTOS V10.4.0 or later (indexed task notifications)"
#elif (RTOSAL_FREERTOS_NOTIFY_INDEX) >= (configTASK_NOTIFICATION_ARRAY_ENTRIES)
#error "RTOSAL_FREERTOS_NOTIFY_INDEX must be below configTASK_NOTIFICATION_ARRAY_ENTRIES"
#endif

/* Which helpers this configuration has (FreeRTOS.h defines every switch used here). */
#if (configSUPPORT_STATIC_ALLOCATION == 1) && (configUSE_MUTEXES == 1)
#define RTOSAL_FREERTOS_HAS_MUTEX_INIT 1
#else
#define RTOSAL_FREERTOS_HAS_MUTEX_INIT 0
#endif
#if (configSUPPORT_DYNAMIC_ALLOCATION == 1) && (configUSE_MUTEXES == 1)
#define RTOSAL_FREERTOS_HAS_MUTEX_CREATE 1
#else
#define RTOSAL_FREERTOS_HAS_MUTEX_CREATE 0
#endif
#if (INCLUDE_xTaskGetCurrentTaskHandle == 1) || (configUSE_MUTEXES == 1)
#define RTOSAL_FREERTOS_HAS_WAKE_SELF 1
#else
#define RTOSAL_FREERTOS_HAS_WAKE_SELF 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Storage for a mutex in your memory (rtosal_freertos_mutex_init()). */
typedef StaticSemaphore_t rtosal_freertos_mutex_t;

/** The lock (rtosal_lock_fn_t): @p mutex is a SemaphoreHandle_t. Waits as long as needed;
 *  false for NULL, or for an unlock of a mutex the task doesn't hold. */
bool rtosal_freertos_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t) from a task: @p task is the waiting task's TaskHandle_t. */
void rtosal_freertos_wake(void *task);

/** The wake from an interrupt: as rtosal_freertos_wake(), from an ISR. */
void rtosal_freertos_wake_from_isr(void *task);

/** Sleep until a wake or @p ms (rounded up to ticks, at least one): true when woken. */
bool rtosal_freertos_wait(uint32_t ms);

#if RTOSAL_FREERTOS_HAS_MUTEX_INIT
/** A mutex in @p storage (xSemaphoreCreateMutexStatic()); NULL for a NULL @p storage. */
SemaphoreHandle_t rtosal_freertos_mutex_init(rtosal_freertos_mutex_t *storage);

/** End a mutex made by rtosal_freertos_mutex_init(): its storage may be reused. False for
 *  NULL. */
bool rtosal_freertos_mutex_deinit(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_MUTEX_CREATE
/** A mutex from FreeRTOS's heap (xSemaphoreCreateMutex()); NULL when it is full. */
SemaphoreHandle_t rtosal_freertos_mutex_create(void);

/** End a mutex made by rtosal_freertos_mutex_create() and free it. False for NULL. */
bool rtosal_freertos_mutex_delete(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_WAKE_SELF
/** The calling task's handle, the wake's object: call it in the task that waits. NULL before
 *  the scheduler has started, where xTaskGetSchedulerState() exists. */
TaskHandle_t rtosal_freertos_wake_self(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_FREERTOS_H */
