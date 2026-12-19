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
