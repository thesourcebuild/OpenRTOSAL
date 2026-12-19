/**
 * @file rtosal_win32.h
 * @brief OpenRTOSAL with Win32 threads (Windows Vista or later): an SRW lock as the lock, an
 *        auto-reset event as the wake, and its wait.
 *
 * Build: CMake links rtosal_win32; elsewhere add rtosal_win32.c and src/ to the build.
 *
 * Usage:
 *
 *   static SRWLOCK s_lock = SRWLOCK_INIT;
 *   HANDLE wake = CreateEventW(NULL, FALSE, FALSE, NULL);       // auto-reset
 *
 *   owlink_set_lock(&wifi, rtosal_win32_lock, &s_lock);         // a library's lock hook
 *   <library>_set_wake(rtosal_win32_wake, wake);
 *   for (;;)                                                    // in the thread that waits
 *   {
 *     if (rtosal_win32_wait(wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * An SRW lock is not recursive: a library that relies on a plain mutex never nests it.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_WIN32_H
#define RTOSAL_WIN32_H

#include <windows.h>
#include "rtosal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** The lock (rtosal_lock_fn_t): @p lock_object is an SRWLOCK *. False for NULL; the SRW
 *  calls themselves can't fail. */
bool rtosal_win32_lock(void *lock_object, bool take);

/** The wake (rtosal_wake_fn_t): @p event is the auto-reset event HANDLE the waiting thread
 *  waits on. */
void rtosal_win32_wake(void *event);

/** Block the calling thread until a wake or @p ms (at least 1, below INFINITE): true when
 *  woken; false for NULL. */
bool rtosal_win32_wait(HANDLE event, uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_WIN32_H */
