/**
 * @file rtosal_threadx.c
 * @brief OpenRTOSAL on ThreadX (see rtosal_threadx.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_threadx.h"

bool rtosal_threadx_lock(void *mutex, bool take)
{
  TX_MUTEX *handle = (TX_MUTEX *)mutex;
  bool done = false;

  if (handle != NULL)
  {
    if (take)
    {
      done = (tx_mutex_get(handle, TX_WAIT_FOREVER) == TX_SUCCESS);
    }
    else
    {
      done = (tx_mutex_put(handle) == TX_SUCCESS);
    }
  }

  return done;
}

void rtosal_threadx_wake(void *sem)
{
  if (sem != NULL)
  {
    /* A ceiling of 1: a wake already pending is enough (TX_CEILING_EXCEEDED otherwise). */
    (void)tx_semaphore_ceiling_put((TX_SEMAPHORE *)sem, 1U);
  }
}

bool rtosal_threadx_wait(TX_SEMAPHORE *sem, uint32_t ms)
{
  /* Ticks, rounded up, at least one, below TX_WAIT_FOREVER. */
  uint64_t ticks = (((uint64_t)ms * (uint64_t)TX_TIMER_TICKS_PER_SECOND) + 999U) / 1000U;
  bool woken = false;

  if (sem != NULL)
  {
    if (ticks == 0U)
    {
      ticks = 1U;
    }
    if (ticks >= (uint64_t)TX_WAIT_FOREVER)
    {
      ticks = (uint64_t)TX_WAIT_FOREVER - 1U;
    }
    woken = (tx_semaphore_get(sem, (ULONG)ticks) == TX_SUCCESS);
  }

  return woken;
}
