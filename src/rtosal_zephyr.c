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

void rtosal_zephyr_wake(void *wake)
{
  if (wake != NULL)
  {
    k_sem_give((struct k_sem *)wake);
  }
}

bool rtosal_zephyr_wait(rtosal_zephyr_wake_t *wake, uint32_t ms)
{
  uint64_t wait_ms = (ms == 0U) ? 1U : (uint64_t)ms;
  bool woken = false;

  if (wake != NULL)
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
    woken = (k_sem_take(wake, K_MSEC((int64_t)wait_ms)) == 0);
  }

  return woken;
}

rtosal_zephyr_mutex_t *rtosal_zephyr_mutex_init(rtosal_zephyr_mutex_t *storage)
{
  rtosal_zephyr_mutex_t *mutex = NULL;

  if (storage != NULL)
  {
    if (k_mutex_init(storage) == 0)
    {
      mutex = storage;
    }
  }

  return mutex;
}

bool rtosal_zephyr_mutex_deinit(rtosal_zephyr_mutex_t *mutex)
{
  return mutex != NULL; /* Zephyr keeps no list of them: nothing to end */
}

rtosal_zephyr_wake_t *rtosal_zephyr_wake_init(rtosal_zephyr_wake_t *storage)
{
  rtosal_zephyr_wake_t *wake = NULL;

  if (storage != NULL)
  {
    if (k_sem_init(storage, 0U, 1U) == 0)
    {
      wake = storage;
    }
  }

  return wake;
}

bool rtosal_zephyr_wake_deinit(rtosal_zephyr_wake_t *wake)
{
  return wake != NULL;
}

#if RTOSAL_ZEPHYR_HAS_HEAP
rtosal_zephyr_mutex_t *rtosal_zephyr_mutex_create(void)
{
  rtosal_zephyr_mutex_t *memory = (rtosal_zephyr_mutex_t *)k_malloc(sizeof(rtosal_zephyr_mutex_t));
  rtosal_zephyr_mutex_t *mutex = rtosal_zephyr_mutex_init(memory);

  if ((mutex == NULL) && (memory != NULL))
  {
    k_free(memory);
  }

  return mutex;
}

bool rtosal_zephyr_mutex_delete(rtosal_zephyr_mutex_t *mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    k_free(mutex);
    done = true;
  }

  return done;
}

rtosal_zephyr_wake_t *rtosal_zephyr_wake_create(void)
{
  rtosal_zephyr_wake_t *memory = (rtosal_zephyr_wake_t *)k_malloc(sizeof(rtosal_zephyr_wake_t));
  rtosal_zephyr_wake_t *wake = rtosal_zephyr_wake_init(memory);

  if ((wake == NULL) && (memory != NULL))
  {
    k_free(memory);
  }

  return wake;
}

bool rtosal_zephyr_wake_delete(rtosal_zephyr_wake_t *wake)
{
  bool done = false;

  if (wake != NULL)
  {
    k_free(wake);
    done = true;
  }

  return done;
}
#endif
