/**
 * @file rtosal_threadx.c
 * @brief OpenRTOSAL on ThreadX (see rtosal_threadx.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_threadx.h"

/* ThreadX takes object names as CHAR *: arrays, not string literals. */
static CHAR s_mutex_name[] = "rtosal mutex";
static CHAR s_wake_name[] = "rtosal wake";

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

void rtosal_threadx_wake(void *wake)
{
  if (wake != NULL)
  {
    /* A ceiling of 1: a wake already pending is enough (TX_CEILING_EXCEEDED otherwise). */
    (void)tx_semaphore_ceiling_put((TX_SEMAPHORE *)wake, 1U);
  }
}

bool rtosal_threadx_wait(rtosal_threadx_wake_t *wake, uint32_t ms)
{
  /* Ticks, rounded up, at least one, below TX_WAIT_FOREVER. */
  uint64_t ticks = (((uint64_t)ms * (uint64_t)TX_TIMER_TICKS_PER_SECOND) + 999U) / 1000U;
  bool woken = false;

  if (wake != NULL)
  {
    if (ticks == 0U)
    {
      ticks = 1U;
    }
    if (ticks >= (uint64_t)TX_WAIT_FOREVER)
    {
      ticks = (uint64_t)TX_WAIT_FOREVER - 1U;
    }
    woken = (tx_semaphore_get(wake, (ULONG)ticks) == TX_SUCCESS);
  }

  return woken;
}

rtosal_threadx_mutex_t *rtosal_threadx_mutex_init(rtosal_threadx_mutex_t *storage)
{
  rtosal_threadx_mutex_t *mutex = NULL;

  if (storage != NULL)
  {
    if (tx_mutex_create(storage, s_mutex_name, TX_INHERIT) == TX_SUCCESS)
    {
      mutex = storage;
    }
  }

  return mutex;
}

bool rtosal_threadx_mutex_deinit(rtosal_threadx_mutex_t *mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    done = (tx_mutex_delete(mutex) == TX_SUCCESS);
  }

  return done;
}

rtosal_threadx_mutex_t *rtosal_threadx_mutex_create(TX_BYTE_POOL *pool)
{
  VOID *memory = TX_NULL;
  rtosal_threadx_mutex_t *mutex = NULL;

  if (pool != NULL)
  {
    if (tx_byte_allocate(pool, &memory, (ULONG)sizeof(rtosal_threadx_mutex_t), TX_NO_WAIT) ==
        TX_SUCCESS)
    {
      mutex = rtosal_threadx_mutex_init((rtosal_threadx_mutex_t *)memory);
      if (mutex == NULL)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return mutex;
}

bool rtosal_threadx_mutex_delete(rtosal_threadx_mutex_t *mutex)
{
  bool done = false;

  /* Free only after ThreadX deleted it: from the wrong context the delete fails and the
   * mutex is still on ThreadX's list. */
  if (rtosal_threadx_mutex_deinit(mutex))
  {
    done = (tx_byte_release(mutex) == TX_SUCCESS);
  }

  return done;
}

rtosal_threadx_wake_t *rtosal_threadx_wake_init(rtosal_threadx_wake_t *storage)
{
  rtosal_threadx_wake_t *wake = NULL;

  if (storage != NULL)
  {
    if (tx_semaphore_create(storage, s_wake_name, 0U) == TX_SUCCESS)
    {
      wake = storage;
    }
  }

  return wake;
}

bool rtosal_threadx_wake_deinit(rtosal_threadx_wake_t *wake)
{
  bool done = false;

  if (wake != NULL)
  {
    done = (tx_semaphore_delete(wake) == TX_SUCCESS);
  }

  return done;
}

rtosal_threadx_wake_t *rtosal_threadx_wake_create(TX_BYTE_POOL *pool)
{
  VOID *memory = TX_NULL;
  rtosal_threadx_wake_t *wake = NULL;

  if (pool != NULL)
  {
    if (tx_byte_allocate(pool, &memory, (ULONG)sizeof(rtosal_threadx_wake_t), TX_NO_WAIT) ==
        TX_SUCCESS)
    {
      wake = rtosal_threadx_wake_init((rtosal_threadx_wake_t *)memory);
      if (wake == NULL)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return wake;
}

bool rtosal_threadx_wake_delete(rtosal_threadx_wake_t *wake)
{
  bool done = false;

  if (rtosal_threadx_wake_deinit(wake))
  {
    done = (tx_byte_release(wake) == TX_SUCCESS);
  }

  return done;
}
