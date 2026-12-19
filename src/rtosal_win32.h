/**
 * @file rtosal_win32.h
 * @brief OpenRTOSAL with Win32 threads (Windows Vista or later): an SRW lock as the lock, an
 *        auto-reset event as the wake, its wait, and helpers that create both.
 *
 * Build: CMake links rtosal_win32; elsewhere add rtosal_win32.c and src/ to the build.
 *
 * Usage:
 *
 *   static rtosal_win32_mutex_t s_lock;
 *   HANDLE wake;
 *
 *   owlink_set_lock(&wifi, rtosal_win32_lock, rtosal_win32_mutex_init(&s_lock));
 *   wake = rtosal_win32_wake_create();                 // an auto-reset event
 *   if (wake != NULL)                                  // a NULL wake would make wait spin
 *   {
 *     <library>_set_wake(rtosal_win32_wake, wake);
 *   }
 *   for (;;)                                           // in the thread that waits
 *   {
 *     if (rtosal_win32_wait(wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating: _mutex_init(&storage) in your memory (InitializeSRWLock()) or _mutex_create()
 * with malloc(); the wake is an event, always a kernel object: _wake_create()
 * (CreateEventW()) and _wake_delete() (CloseHandle()). An SRW lock has no priority
 * inheritance and is not recursive; it needs nothing to end. Delete only what create
 * returned, and only once no thread holds or waits on it and the library has let go of it.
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

/** Storage for a lock. */
typedef SRWLOCK rtosal_win32_mutex_t;

/** The lock (rtosal_lock_fn_t): @p lock_object is an rtosal_win32_mutex_t *. False for NULL;
 *  the SRW calls themselves can't fail. */
bool rtosal_win32_lock(void *lock_object, bool take);

/** The wake (rtosal_wake_fn_t): @p event is the auto-reset event HANDLE the waiting thread
 *  waits on. */
void rtosal_win32_wake(void *event);

/** Sleep until a wake or @p ms (at least 1, below INFINITE): true when woken; false for
 *  NULL. */
bool rtosal_win32_wait(HANDLE event, uint32_t ms);

/** A lock in @p storage (InitializeSRWLock()); NULL for NULL. */
rtosal_win32_mutex_t *rtosal_win32_mutex_init(rtosal_win32_mutex_t *storage);

/** End a lock made by _mutex_init(): nothing to end; false for NULL. */
bool rtosal_win32_mutex_deinit(rtosal_win32_mutex_t *lock_object);

/** A lock from malloc(); NULL on failure. */
rtosal_win32_mutex_t *rtosal_win32_mutex_create(void);

/** Free a lock made by _mutex_create(); false for NULL. */
bool rtosal_win32_mutex_delete(rtosal_win32_mutex_t *lock_object);

/** The wake object: an auto-reset event (CreateEventW()); NULL on failure. */
HANDLE rtosal_win32_wake_create(void);

/** Close the event (CloseHandle()): true when closed; false for NULL. */
bool rtosal_win32_wake_delete(HANDLE event);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_WIN32_H */
