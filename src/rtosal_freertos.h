/**
 * @file rtosal_freertos.h
 * @brief OpenRTOSAL on FreeRTOS: a mutex as the lock, the waiting task's notification as the
 *        wake, and its wait. FreeRTOS V10.4.0 or later (indexed task notifications).
 *
 * Build: CMake links rtosal_freertos; ESP-IDF adds this repository's folder as the
 * component OpenRTOSAL (REQUIRES OpenRTOSAL); elsewhere add rtosal_freertos.c and src/ to
 * the build.
 *
 * Usage, in the task that waits:
 *
 *   static StaticSemaphore_t s_mutex_buf;
 *   SemaphoreHandle_t mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
 *
 *   owlink_set_lock(&wifi, rtosal_freertos_lock, mutex);        // a library's lock hook
 *   owlink_pico_w_set_wake(rtosal_freertos_wake, xTaskGetCurrentTaskHandle());
 *   for (;;)
 *   {
 *     if (rtosal_freertos_wait(owlink_poll(&wifi)))           // woken by the hook
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * The wake uses the waiting task's notification RTOSAL_FREERTOS_NOTIFY_INDEX (0 by
 * default). A task that uses that index for something else sets another for the whole build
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
 * A library that tries the lock when it is set (OpenWiFiLink's owlink_set_lock()) is called
 * from a task with the scheduler running.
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

#ifdef __cplusplus
extern "C" {
#endif

/** The lock (rtosal_lock_fn_t): @p mutex is a SemaphoreHandle_t from xSemaphoreCreateMutex()
 *  or xSemaphoreCreateMutexStatic(). Waits as long as it takes; false for NULL, or for a give
 *  of a mutex the task doesn't hold. */
bool rtosal_freertos_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t) from a task: @p task is the waiting task's TaskHandle_t. */
void rtosal_freertos_wake(void *task);

/** The wake from an interrupt: as rtosal_freertos_wake(), from an ISR. */
void rtosal_freertos_wake_from_isr(void *task);

/** Block the calling task until a wake or @p ms (rounded up to ticks, at least one): true
 *  when woken. */
bool rtosal_freertos_wait(uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_FREERTOS_H */
