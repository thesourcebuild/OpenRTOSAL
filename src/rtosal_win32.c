/**
 * @file rtosal_win32.c
 * @brief OpenRTOSAL with Win32 threads (see rtosal_win32.h).
 *
 * SPDX-License-Identifier: MIT
 */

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
