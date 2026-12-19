/* OpenRTOSAL's FreeRTOS adapter on FreeRTOS's POSIX port: the helpers and the adapter under
 * real FreeRTOS tasks.
 * F01 rtosal_freertos_wake_self() is NULL before the scheduler starts.
 * F02 the lock excludes: two tasks add under a mutex from rtosal_freertos_mutex_init(), then
 *     under one from rtosal_freertos_mutex_create(); the totals are exact, every call true.
 * F03 a wake from another task ends a long wait early; with no wake the wait times out.
 * F04 deinit and delete; NULL storage and handles. */
#include <stdio.h>
#include "FreeRTOS.h"
#include "task.h"
#include "rtosal_freertos.h"

#define ADDS 20000L

static int s_checks;
static int s_failures;
static rtosal_freertos_mutex_t s_storage;
static SemaphoreHandle_t s_mutex;
static volatile long s_counter;
static volatile int s_lock_false;
static volatile int s_adders_done;
static TaskHandle_t s_waiter;

static void check(bool ok, const char *what, int line)
{
  s_checks++;
  if (!ok)
  {
    s_failures++;
    printf("  FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(cond) check((cond), #cond, (int)__LINE__)

static void adder(void *arg)
{
  long i;

  (void)arg;
  for (i = 0; i < ADDS; i++)
  {
    if (rtosal_freertos_lock(s_mutex, true))
    {
      s_counter = s_counter + 1;
      if ((i % 1000L) == 0L)
      {
        taskYIELD(); /* let the other one contend while it is held */
      }
      if (!rtosal_freertos_lock(s_mutex, false))
      {
        s_lock_false = s_lock_false + 1;
      }
    }
    else
    {
      s_lock_false = s_lock_false + 1;
    }
  }
  taskENTER_CRITICAL();
  s_adders_done = s_adders_done + 1;
  taskEXIT_CRITICAL();
  vTaskDelete(NULL);
}

static void run_adders(SemaphoreHandle_t mutex, const char *which)
{
  s_mutex = mutex;
  s_counter = 0;
  s_lock_false = 0;
  s_adders_done = 0;
  CHECK(mutex != NULL);
  (void)xTaskCreate(adder, "add1", configMINIMAL_STACK_SIZE, NULL, 1, NULL);
  (void)xTaskCreate(adder, "add2", configMINIMAL_STACK_SIZE, NULL, 1, NULL);
  while (s_adders_done < 2)
  {
    vTaskDelay(1); /* test code: waits for the adders */
  }
  CHECK(s_counter == 2L * ADDS);
  CHECK(s_lock_false == 0);
  printf("F02 %ld adds (%s)\n", (long)s_counter, which);
}

static void waker(void *arg)
{
  (void)arg;
  vTaskDelay(pdMS_TO_TICKS(50));
  rtosal_freertos_wake(s_waiter);
  vTaskDelete(NULL);
}

static void controller(void *arg)
{
  SemaphoreHandle_t static_mutex;
  SemaphoreHandle_t heap_mutex;
  TickType_t t0;
  TickType_t took;

  (void)arg;
  /* F02 */
  static_mutex = rtosal_freertos_mutex_init(&s_storage);
  CHECK(static_mutex != NULL);
  run_adders(static_mutex, "a mutex in our memory");
  heap_mutex = rtosal_freertos_mutex_create();
  run_adders(heap_mutex, "a mutex from the heap");

  /* F03 */
  s_waiter = rtosal_freertos_wake_self();
  CHECK(s_waiter == xTaskGetCurrentTaskHandle());
  (void)xTaskCreate(waker, "waker", configMINIMAL_STACK_SIZE, NULL, 2, NULL);
  t0 = xTaskGetTickCount();
  CHECK(rtosal_freertos_wait(5000U));
  took = xTaskGetTickCount() - t0;
  CHECK(took < pdMS_TO_TICKS(1000));
  printf("F03 woken after %lu ticks\n", (unsigned long)took);
  t0 = xTaskGetTickCount();
  CHECK(!rtosal_freertos_wait(100U));
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(99));
  printf("F03 timed out after %lu ticks\n", (unsigned long)took);

  /* F04 */
  CHECK(rtosal_freertos_mutex_deinit(static_mutex));
  CHECK(rtosal_freertos_mutex_delete(heap_mutex));
  CHECK(rtosal_freertos_mutex_init(NULL) == NULL);
  CHECK(!rtosal_freertos_mutex_deinit(NULL));
  CHECK(!rtosal_freertos_mutex_delete(NULL));
  CHECK(!rtosal_freertos_lock(NULL, true));
  rtosal_freertos_wake(NULL);

  vTaskEndScheduler();
  vTaskDelete(NULL);
}

int main(void)
{
  printf("OpenRTOSAL FreeRTOS tests (%s, POSIX port)\n", RTOSAL_VERSION);
  CHECK(rtosal_freertos_wake_self() == NULL); /* F01 */
  (void)xTaskCreate(controller, "ctrl", configMINIMAL_STACK_SIZE, NULL, 1, NULL);
  vTaskStartScheduler();
  printf("%d checks, %d failures\n", s_checks, s_failures);
  return (s_failures == 0) ? 0 : 1;
}
