/**
 * @file rtosal_freertos.c
 * @brief OpenRTOSAL on FreeRTOS (see rtosal_freertos.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_freertos.h"

bool rtosal_freertos_lock(void *mutex, bool take)
{
  SemaphoreHandle_t handle = (SemaphoreHandle_t)mutex;
  bool done = false;

  if (handle != NULL)
  {
    if (take)
    {
      /* With INCLUDE_vTaskSuspend 0, portMAX_DELAY is a finite wait: take again. Each call
       * blocks, so this never spins. */
      while (xSemaphoreTake(handle, portMAX_DELAY) != pdTRUE)
      {
      }
      done = true;
    }
    else
    {
      done = (xSemaphoreGive(handle) == pdTRUE);
    }
  }

  return done;
}

void rtosal_freertos_wake(void *task)
{
  if (task != NULL)
  {
    (void)xTaskNotifyGiveIndexed((TaskHandle_t)task, RTOSAL_FREERTOS_NOTIFY_INDEX);
  }
}

void rtosal_freertos_wake_from_isr(void *task)
{
  BaseType_t woken = pdFALSE;

  if (task != NULL)
  {
    vTaskNotifyGiveIndexedFromISR((TaskHandle_t)task, RTOSAL_FREERTOS_NOTIFY_INDEX, &woken);
    portYIELD_FROM_ISR(woken);
  }
}

bool rtosal_freertos_wait(uint32_t ms)
{
  /* Rounded up (pdMS_TO_TICKS() rounds down), at least one tick, below portMAX_DELAY. */
  uint64_t ticks = (((uint64_t)ms * (uint64_t)configTICK_RATE_HZ) + 999U) / 1000U;

  if (ticks == 0U)
  {
    ticks = 1U;
  }
  if (ticks >= (uint64_t)portMAX_DELAY)
  {
    ticks = (uint64_t)portMAX_DELAY - 1U;
  }

  return ulTaskNotifyTakeIndexed(RTOSAL_FREERTOS_NOTIFY_INDEX, pdTRUE, (TickType_t)ticks) != 0U;
}

#if RTOSAL_FREERTOS_HAS_MUTEX_INIT
SemaphoreHandle_t rtosal_freertos_mutex_init(rtosal_freertos_mutex_t *storage)
{
  SemaphoreHandle_t mutex = NULL;

  if (storage != NULL)
  {
    mutex = xSemaphoreCreateMutexStatic(storage);
  }

  return mutex;
}

bool rtosal_freertos_mutex_deinit(SemaphoreHandle_t mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    vSemaphoreDelete(mutex); /* a static one: nothing to free */
    done = true;
  }

  return done;
}
#endif

#if RTOSAL_FREERTOS_HAS_MUTEX_CREATE
SemaphoreHandle_t rtosal_freertos_mutex_create(void)
{
  return xSemaphoreCreateMutex();
}

bool rtosal_freertos_mutex_delete(SemaphoreHandle_t mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    vSemaphoreDelete(mutex);
    done = true;
  }

  return done;
}
#endif

#if RTOSAL_FREERTOS_HAS_WAKE_SELF
TaskHandle_t rtosal_freertos_wake_self(void)
{
  TaskHandle_t self = NULL;
  bool started = true;

#if (INCLUDE_xTaskGetSchedulerState == 1) || (configUSE_TIMERS == 1)
  started = (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED);
#endif
  if (started)
  {
    self = xTaskGetCurrentTaskHandle();
  }

  return self;
}
#endif
