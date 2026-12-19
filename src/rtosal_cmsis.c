/**
 * @file rtosal_cmsis.c
 * @brief OpenRTOSAL on CMSIS-RTOS2 (see rtosal_cmsis.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>
#include "rtosal_cmsis.h"

bool rtosal_cmsis_lock(void *mutex, bool take)
{
  osMutexId_t id = (osMutexId_t)mutex;
  bool done = false;

  if (id != NULL)
  {
    if (take)
    {
      done = (osMutexAcquire(id, osWaitForever) == osOK);
    }
    else
    {
      done = (osMutexRelease(id) == osOK);
    }
  }

  return done;
}

void rtosal_cmsis_wake(void *thread)
{
  if (thread != NULL)
  {
    (void)osThreadFlagsSet((osThreadId_t)thread, RTOSAL_CMSIS_WAKE_FLAG);
  }
}

bool rtosal_cmsis_wait(uint32_t ms)
{
  /* Kernel ticks, rounded up, at least one, below osWaitForever. */
  uint64_t ticks = (((uint64_t)ms * (uint64_t)osKernelGetTickFreq()) + 999U) / 1000U;
  uint32_t flags;

  if (ticks == 0U)
  {
    ticks = 1U;
  }
  if (ticks >= (uint64_t)osWaitForever)
  {
    ticks = (uint64_t)osWaitForever - 1U;
  }
  flags = osThreadFlagsWait(RTOSAL_CMSIS_WAKE_FLAG, osFlagsWaitAny, (uint32_t)ticks);

  /* An error (osFlagsErrorTimeout included) has the top bit set. */
  return (flags & osFlagsError) == 0U;
}

osMutexId_t rtosal_cmsis_mutex_init(void *cb_mem, uint32_t cb_size)
{
  osMutexAttr_t attr;
  osMutexId_t mutex = NULL;

  if (cb_mem != NULL)
  {
    (void)memset(&attr, 0, sizeof(attr));
    attr.attr_bits = osMutexPrioInherit;
    attr.cb_mem = cb_mem;
    attr.cb_size = cb_size;
    mutex = osMutexNew(&attr);
  }

  return mutex;
}

bool rtosal_cmsis_mutex_deinit(osMutexId_t mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    done = (osMutexDelete(mutex) == osOK);
  }

  return done;
}

osMutexId_t rtosal_cmsis_mutex_create(void)
{
  osMutexAttr_t attr;

  (void)memset(&attr, 0, sizeof(attr));
  attr.attr_bits = osMutexPrioInherit;

  return osMutexNew(&attr);
}

bool rtosal_cmsis_mutex_delete(osMutexId_t mutex)
{
  return rtosal_cmsis_mutex_deinit(mutex);
}

osThreadId_t rtosal_cmsis_wake_self(void)
{
  return osThreadGetId();
}
