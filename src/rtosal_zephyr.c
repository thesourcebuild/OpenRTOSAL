/**
 * @file rtosal_zephyr.c
 * @brief OpenRTOSAL on Zephyr (see rtosal_zephyr.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_zephyr.h"

bool rtosal_zephyr_lock(void *mutex, bool take)
{
  struct k_mutex *handle = (struct k_mutex *)mutex;
  bool done = false;

  if (handle != NULL)
  {
    if (take)
    {
      done = (k_mutex_lock(handle, K_FOREVER) == 0);
    }
    else
    {
      done = (k_mutex_unlock(handle) == 0);
    }
  }

  return done;
}

void rtosal_zephyr_wake(void *sem)
{
  if (sem != NULL)
  {
    k_sem_give((struct k_sem *)sem);
  }
}

bool rtosal_zephyr_wait(struct k_sem *sem, uint32_t ms)
{
  uint64_t wait_ms = (ms == 0U) ? 1U : (uint64_t)ms;
  bool woken = false;

  if (sem != NULL)
  {
#if !defined(CONFIG_TIMEOUT_64BIT)
    /* 32-bit timeouts are a signed tick count: keep the ticks below INT32_MAX. */
    const uint64_t max_ms =
        (((uint64_t)INT32_MAX - 1U) * 1000U) / (uint64_t)CONFIG_SYS_CLOCK_TICKS_PER_SEC;

    if (wait_ms > max_ms)
    {
      wait_ms = max_ms;
    }
#endif
    woken = (k_sem_take(sem, K_MSEC((int64_t)wait_ms)) == 0);
  }

  return woken;
}
