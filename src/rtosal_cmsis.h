/**
 * @file rtosal_cmsis.h
 * @brief OpenRTOSAL on CMSIS-RTOS2 (RTX5, or any RTOS with a CMSIS-RTOS2 layer): a mutex as
 *        the lock, a thread flag as the wake, and its wait.
 *
 * Build: CMake links rtosal_cmsis; elsewhere add rtosal_cmsis.c and src/ to the build.
 *
 * Usage, in the thread that waits:
 *
 *   osMutexId_t mutex = osMutexNew(NULL);    // static: an osMutexAttr_t with cb_mem
 *
 *   owlink_set_lock(&wifi, rtosal_cmsis_lock, mutex);           // a library's lock hook
 *   <library>_set_wake(rtosal_cmsis_wake, osThreadGetId());
 *   for (;;)
 *   {
 *     if (rtosal_cmsis_wait(owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * The wake sets the thread flag RTOSAL_CMSIS_WAKE_FLAG (0x1 by default; a build-wide
 * definition picks another) on the waiting thread. osThreadFlagsSet() is allowed from an
 * interrupt, so the one wake serves both contexts.
 *
 * A library that tries the lock when it is set is called from a thread with the kernel
 * running.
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

/** Block the calling thread until a wake or @p ms (rounded up to kernel ticks, at least
 *  one): true when woken. */
bool rtosal_cmsis_wait(uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_CMSIS_H */
