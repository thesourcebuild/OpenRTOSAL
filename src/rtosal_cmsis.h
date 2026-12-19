/**
 * @file rtosal_cmsis.h
 * @brief OpenRTOSAL on CMSIS-RTOS2 (RTX5, CMSIS-FreeRTOS, Zephyr's layer, ...): a mutex as
 *        the lock, a thread flag as the wake, its wait, and helpers that create the mutex.
 *
 * Build: CMake links rtosal_cmsis; elsewhere add rtosal_cmsis.c and src/ to the build.
 *
 * Usage, in the thread that waits, once the kernel runs:
 *
 *   osMutexId_t mutex = rtosal_cmsis_mutex_create();     // or _init() in your memory
 *   osThreadId_t self = rtosal_cmsis_wake_self();
 *
 *   owlink_set_lock(&wifi, rtosal_cmsis_lock, mutex);    // a library's lock hook
 *   if (self != NULL)                                     // NULL: no early wake, only the time
 *   {
 *     <library>_set_wake(rtosal_cmsis_wake, self);
 *   }
 *   for (;;)
 *   {
 *     if (rtosal_cmsis_wait(owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating the mutex: rtosal_cmsis_mutex_create() from the RTOS's memory, or
 * rtosal_cmsis_mutex_init(cb_mem, cb_size) in yours. The control block's size belongs to
 * the implementation and must fit: exactly osRtxMutexCbSize on CMSIS-RTX (it refuses any
 * other), at least sizeof(StaticSemaphore_t) on CMSIS-FreeRTOS, at least
 * sizeof(struct cmsis_rtos_mutex_cb) on Zephyr's layer (<zephyr/portability/cmsis_types.h>).
 * A NULL cb_mem gives NULL (osMutexNew() would otherwise allocate silently). Both ask for
 * priority inheritance (osMutexPrioInherit), never for a recursive mutex, and give NULL on
 * failure. Init an object once; deinit or delete it only when no thread holds it and after
 * the library has let go of it; delete only what create returned.
 *
 * The wake sets the thread flag RTOSAL_CMSIS_WAKE_FLAG (0x1 by default; a build-wide
 * definition picks another) on the waiting thread. rtosal_cmsis_wake_self() gives the calling
 * thread's id (osThreadGetId()): call it in the thread that waits. It makes no kernel-state
 * check (not every CMSIS-RTOS2 layer implements osKernelGetState()). osThreadFlagsSet() is
 * allowed from an interrupt, so the one wake serves both contexts.
 *
 * A library that tests the lock when it is given one is handed it from a thread with the
 * kernel running.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_CMSIS_H
#define RTOSAL_CMSIS_H

#include "rtosal.h"
#include "cmsis_os2.h"

/** The waiting thread's flag used for the wake. */
#ifndef RTOSAL_CMSIS_WAKE_FLAG
#define RTOSAL_CMSIS_WAKE_FLAG 0x00000001U
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** The lock (rtosal_lock_fn_t): @p mutex is an osMutexId_t. Waits forever; false for NULL or
 *  when the call fails (osMutexAcquire() / osMutexRelease() not osOK). */
bool rtosal_cmsis_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p thread is the waiting thread's osThreadId_t. From a
 *  thread or an interrupt. */
void rtosal_cmsis_wake(void *thread);

/** Sleep until a wake or @p ms (rounded up to kernel ticks, at least one): true when woken. */
bool rtosal_cmsis_wait(uint32_t ms);

/** A mutex whose control block is @p cb_mem, @p cb_size bytes (the size the implementation
 *  asks for, above); NULL for a NULL @p cb_mem or on failure. */
osMutexId_t rtosal_cmsis_mutex_init(void *cb_mem, uint32_t cb_size);

/** End a mutex made by rtosal_cmsis_mutex_init(): true when osMutexDelete() is osOK. */
bool rtosal_cmsis_mutex_deinit(osMutexId_t mutex);

/** A mutex from the RTOS's memory; NULL on failure. */
osMutexId_t rtosal_cmsis_mutex_create(void);

/** End a mutex made by rtosal_cmsis_mutex_create(): true when osMutexDelete() is osOK. */
bool rtosal_cmsis_mutex_delete(osMutexId_t mutex);

/** The calling thread's id, the wake's object: call it in the thread that waits. */
osThreadId_t rtosal_cmsis_wake_self(void);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_CMSIS_H */
