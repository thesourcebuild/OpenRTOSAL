/**
 * @file rtosal_win32.c
 * @brief OpenRTOSAL with Win32 threads (see rtosal_win32.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdlib.h>
#include "rtosal_win32.h"

bool rtosal_win32_lock(void *lock_object, bool take)
{
  PSRWLOCK handle = (PSRWLOCK)lock_object;
  bool done = false;

  if (handle != NULL)
  {
    if (take)
    {
      AcquireSRWLockExclusive(handle);
    }
    else
    {
      ReleaseSRWLockExclusive(handle);
    }
    done = true;
  }

  return done;
}

void rtosal_win32_wake(void *event)
{
  if (event != NULL)
  {
    (void)SetEvent((HANDLE)event);
  }
}

bool rtosal_win32_wait(HANDLE event, uint32_t ms)
{
  DWORD wait_ms = (DWORD)ms;
  bool woken = false;

  if (event != NULL)
  {
    if (wait_ms == 0U)
    {
      wait_ms = 1U;
    }
    if (wait_ms >= INFINITE)
    {
      wait_ms = INFINITE - 1U;
    }
    woken = (WaitForSingleObject(event, wait_ms) == WAIT_OBJECT_0);
  }

  return woken;
}

rtosal_win32_mutex_t *rtosal_win32_mutex_init(rtosal_win32_mutex_t *storage)
{
  if (storage != NULL)
  {
    InitializeSRWLock(storage);
  }

  return storage;
}

/* Not const, though it only checks for NULL: the same signature as every adapter's deinit. */
/* cppcheck-suppress constParameterPointer */
bool rtosal_win32_mutex_deinit(rtosal_win32_mutex_t *lock_object)
{
  return lock_object != NULL; /* an SRW lock needs nothing to end */
}

rtosal_win32_mutex_t *rtosal_win32_mutex_create(void)
{
  return rtosal_win32_mutex_init((rtosal_win32_mutex_t *)malloc(sizeof(rtosal_win32_mutex_t)));
}

bool rtosal_win32_mutex_delete(rtosal_win32_mutex_t *lock_object)
{
  bool done = false;

  if (lock_object != NULL)
  {
    free(lock_object);
    done = true;
  }

  return done;
}

HANDLE rtosal_win32_wake_create(void)
{
  return CreateEventW(NULL, FALSE, FALSE, NULL); /* auto-reset, not signalled */
}

bool rtosal_win32_wake_delete(HANDLE event)
{
  bool done = false;

  if (event != NULL)
  {
    done = (CloseHandle(event) != 0);
  }

  return done;
}
