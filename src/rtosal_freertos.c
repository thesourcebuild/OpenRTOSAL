/**
 * @file rtosal_freertos.c
 * @brief OpenRTOSAL on FreeRTOS (details: docs/freertos.md).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_freertos.h"

#include <string.h>

#include "rtosal_time_math.h"

/* Time on ESP-IDF comes from esp_timer (not on its linux target, which runs the upstream
 * path): there an interrupt's critical section doesn't keep the other core's tick away. */
#if defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_LINUX)
#include "esp_timer.h"
#define RTOSAL_FREERTOS_ESP_TIME 1
#else
#define RTOSAL_FREERTOS_ESP_TIME 0
#endif

/* The adapter's own lock (the list of live threads, timer records, pool free lists): ESP-IDF's
 * own FreeRTOS guards them with a spinlock of its own (there vTaskSuspendAll() stops
 * scheduling on one core only); elsewhere the kernel's critical section, which on multi-core
 * takes the kernel's locks. The _ISR pair is the same lock in an interrupt. */
#if defined(ESP_PLATFORM) && !defined(CONFIG_FREERTOS_SMP)
#if RTOSAL_FREERTOS_HAS_THREAD || RTOSAL_FREERTOS_HAS_TIMER || RTOSAL_FREERTOS_HAS_POOL
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#endif
#define RTOSAL_FREERTOS_LOCK() taskENTER_CRITICAL(&s_mux)
#define RTOSAL_FREERTOS_UNLOCK() taskEXIT_CRITICAL(&s_mux)
#define RTOSAL_FREERTOS_ISR_LOCK(saved)                                                         \
  do                                                                                            \
  {                                                                                             \
    (saved) = 0U;                                                                               \
    taskENTER_CRITICAL_ISR(&s_mux);                                                             \
  } while (0)
#define RTOSAL_FREERTOS_ISR_UNLOCK(saved)                                                       \
  do                                                                                            \
  {                                                                                             \
    (void)(saved);                                                                              \
    taskEXIT_CRITICAL_ISR(&s_mux);                                                              \
  } while (0)
#else
#define RTOSAL_FREERTOS_LOCK() taskENTER_CRITICAL()
#define RTOSAL_FREERTOS_UNLOCK() taskEXIT_CRITICAL()
#define RTOSAL_FREERTOS_ISR_LOCK(saved) ((saved) = (UBaseType_t)taskENTER_CRITICAL_FROM_ISR())
#define RTOSAL_FREERTOS_ISR_UNLOCK(saved) taskEXIT_CRITICAL_FROM_ISR(saved)
#endif

/* The most bytes a queue, a heap thread or a pool may take: uint32_t, or size_t where that
 * is smaller. */
#if (SIZE_MAX < UINT32_MAX)
#define RTOSAL_FREERTOS_SIZE_LIMIT ((uint64_t)SIZE_MAX)
#else
#define RTOSAL_FREERTOS_SIZE_LIMIT ((uint64_t)UINT32_MAX)
#endif

/* The yield at the end of a _from_isr call. FreeRTOS's Windows port (MSVC-MingW) defines
 * portYIELD_FROM_ISR(x) as "return x", for its simulated interrupt handlers, which return
 * whether to switch: here that would return from the caller (with the wrong value, or none
 * from a void function). That port's tasks are Windows threads with no interrupt to yield
 * from, so the yield is dropped there. */
#if defined(_WIN32)
#define RTOSAL_FREERTOS_YIELD_FROM_ISR(woken) ((void)(woken))
#else
#define RTOSAL_FREERTOS_YIELD_FROM_ISR(woken) portYIELD_FROM_ISR(woken)
#endif

/* The unlock checks the holder where FreeRTOS can tell: semphr.h defines
 * xSemaphoreGetMutexHolder() only with both switches. */
#if (configUSE_MUTEXES == 1) && defined(INCLUDE_xSemaphoreGetMutexHolder) &&                    \
    (INCLUDE_xSemaphoreGetMutexHolder == 1)
#define RTOSAL_FREERTOS_CHECK_HOLDER 1
#else
#define RTOSAL_FREERTOS_CHECK_HOLDER 0
#endif

/* ms as ticks for a wait: rounded up (pdMS_TO_TICKS() rounds down), at least one tick, below
 * portMAX_DELAY (FreeRTOS's "forever"). */
static TickType_t rtosal_freertos_ticks(uint32_t ms)
{
  uint64_t ticks = (((uint64_t)ms * (uint64_t)configTICK_RATE_HZ) + 999U) / 1000U;

  if (ticks == 0U)
  {
    ticks = 1U;
  }
  if (ticks >= (uint64_t)portMAX_DELAY)
  {
    ticks = (uint64_t)portMAX_DELAY - 1U;
  }

  return (TickType_t)ticks;
}

/* A timeout other than RTOSAL_WAIT_FOREVER as ticks: 0 for RTOSAL_NO_WAIT. The callers loop
 * on portMAX_DELAY for RTOSAL_WAIT_FOREVER. */
static TickType_t rtosal_freertos_timeout(uint32_t ms)
{
  TickType_t ticks = 0U;

  if (ms != RTOSAL_NO_WAIT)
  {
    ticks = rtosal_freertos_ticks(ms);
  }

  return ticks;
}

/* Whether a value survives the conversion to UBaseType_t (8 or 16 bits on some ports). */
static bool rtosal_freertos_fits_ubase(uint32_t value)
{
  return ((uint32_t)(UBaseType_t)value) == value;
}

/* End a semaphore, mutex or queue (the kernel frees a heap one): false for NULL. */
static bool rtosal_freertos_end(QueueHandle_t queue)
{
  bool done = false;

  if (queue != NULL)
  {
    vQueueDelete(queue);
    done = true;
  }

  return done;
}

/* ---- The lock, the wake, the wait -------------------------------------------------------- */

bool rtosal_freertos_lock(void *mutex, bool take)
{
  bool done;

  if (take)
  {
    done = rtosal_freertos_mutex_lock((SemaphoreHandle_t)mutex, RTOSAL_WAIT_FOREVER);
  }
  else
  {
    done = rtosal_freertos_mutex_unlock((SemaphoreHandle_t)mutex);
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
    RTOSAL_FREERTOS_YIELD_FROM_ISR(woken);
  }
}

bool rtosal_freertos_wait(uint32_t ms)
{
  return ulTaskNotifyTakeIndexed(RTOSAL_FREERTOS_NOTIFY_INDEX, pdTRUE,
                                 rtosal_freertos_ticks(ms)) != 0U;
}

/* ---- Mutexes ------------------------------------------------------------------------------ */

bool rtosal_freertos_mutex_lock(SemaphoreHandle_t mutex, uint32_t ms)
{
  bool locked = false;

  if (mutex != NULL)
  {
    if (ms == RTOSAL_WAIT_FOREVER)
    {
      /* With INCLUDE_vTaskSuspend 0, portMAX_DELAY is a finite wait: take again. Each call
       * blocks, so this never spins. */
      while (xSemaphoreTake(mutex, portMAX_DELAY) != pdTRUE)
      {
      }
      locked = true;
    }
    else
    {
      locked = (xSemaphoreTake(mutex, rtosal_freertos_timeout(ms)) == pdTRUE);
    }
  }

  return locked;
}

bool rtosal_freertos_mutex_unlock(SemaphoreHandle_t mutex)
{
  bool done = false;
  bool allowed = true;

  if (mutex != NULL)
  {
#if RTOSAL_FREERTOS_CHECK_HOLDER
    /* Another task's mutex: false here instead of FreeRTOS's assert. No holder is a binary
     * semaphore used as the lock, or a mutex nobody holds (whose give fails by itself). */
    TaskHandle_t holder = xSemaphoreGetMutexHolder(mutex);

    allowed = (holder == NULL) || (holder == xTaskGetCurrentTaskHandle());
#endif
    if (allowed)
    {
      done = (xSemaphoreGive(mutex) == pdTRUE);
    }
  }

  return done;
}

#if RTOSAL_FREERTOS_HAS_MUTEX_STATIC
SemaphoreHandle_t rtosal_freertos_mutex_create_static(rtosal_freertos_mutex_t *storage)
{
  SemaphoreHandle_t mutex = NULL;

  if (storage != NULL)
  {
    mutex = xSemaphoreCreateMutexStatic(storage);
  }

  return mutex;
}

bool rtosal_freertos_mutex_delete_static(SemaphoreHandle_t mutex)
{
  return rtosal_freertos_end(mutex); /* a static one: nothing to free */
}
#endif

#if RTOSAL_FREERTOS_HAS_MUTEX_HEAP
SemaphoreHandle_t rtosal_freertos_mutex_create_heap(void)
{
  return xSemaphoreCreateMutex();
}

bool rtosal_freertos_mutex_delete_heap(SemaphoreHandle_t mutex)
{
  return rtosal_freertos_end(mutex);
}
#endif

/* ---- Recursive mutexes -------------------------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX
bool rtosal_freertos_recursive_mutex_lock(SemaphoreHandle_t mutex, uint32_t ms)
{
  bool locked = false;

  if (mutex != NULL)
  {
    if (ms == RTOSAL_WAIT_FOREVER)
    {
      while (xSemaphoreTakeRecursive(mutex, portMAX_DELAY) != pdTRUE)
      {
      }
      locked = true;
    }
    else
    {
      locked = (xSemaphoreTakeRecursive(mutex, rtosal_freertos_timeout(ms)) == pdTRUE);
    }
  }

  return locked;
}

bool rtosal_freertos_recursive_mutex_unlock(SemaphoreHandle_t mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    /* pdFAIL when the calling task isn't the holder: FreeRTOS checks it here. */
    done = (xSemaphoreGiveRecursive(mutex) == pdTRUE);
  }

  return done;
}

bool rtosal_freertos_recursive_lock(void *mutex, bool take)
{
  bool done;

  if (take)
  {
    done = rtosal_freertos_recursive_mutex_lock((SemaphoreHandle_t)mutex, RTOSAL_WAIT_FOREVER);
  }
  else
  {
    done = rtosal_freertos_recursive_mutex_unlock((SemaphoreHandle_t)mutex);
  }

  return done;
}
#endif

#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_STATIC
SemaphoreHandle_t
rtosal_freertos_recursive_mutex_create_static(rtosal_freertos_recursive_mutex_t *storage)
{
  SemaphoreHandle_t mutex = NULL;

  if (storage != NULL)
  {
    mutex = xSemaphoreCreateRecursiveMutexStatic(storage);
  }

  return mutex;
}

bool rtosal_freertos_recursive_mutex_delete_static(SemaphoreHandle_t mutex)
{
  return rtosal_freertos_end(mutex);
}
#endif

#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_HEAP
SemaphoreHandle_t rtosal_freertos_recursive_mutex_create_heap(void)
{
  return xSemaphoreCreateRecursiveMutex();
}

bool rtosal_freertos_recursive_mutex_delete_heap(SemaphoreHandle_t mutex)
{
  return rtosal_freertos_end(mutex);
}
#endif

/* ---- Semaphores --------------------------------------------------------------------------- */

/* A semaphore's limits: max at least 1, initial at most max, both in UBaseType_t. */
static bool rtosal_freertos_semaphore_fits(uint32_t max, uint32_t initial)
{
  return (max != 0U) && (initial <= max) && rtosal_freertos_fits_ubase(max);
}

/* A new binary semaphore (it starts empty), given once for an initial count of 1. */
static SemaphoreHandle_t rtosal_freertos_binary_start(SemaphoreHandle_t semaphore,
                                                      uint32_t initial)
{
  SemaphoreHandle_t result = semaphore;

  if ((semaphore != NULL) && (initial == 1U))
  {
    if (xSemaphoreGive(semaphore) != pdTRUE)
    {
      vSemaphoreDelete(semaphore);
      result = NULL;
    }
  }

  return result;
}

#if RTOSAL_FREERTOS_HAS_SEMAPHORE_STATIC
SemaphoreHandle_t rtosal_freertos_semaphore_create_static(rtosal_freertos_semaphore_t *storage,
                                                          uint32_t max, uint32_t initial)
{
  SemaphoreHandle_t semaphore = NULL;

  if ((storage != NULL) && rtosal_freertos_semaphore_fits(max, initial))
  {
    if (max == 1U)
    {
      semaphore = rtosal_freertos_binary_start(xSemaphoreCreateBinaryStatic(storage), initial);
    }
    else
    {
#if RTOSAL_FREERTOS_HAS_COUNTING_SEMAPHORE
      semaphore = xSemaphoreCreateCountingStatic((UBaseType_t)max, (UBaseType_t)initial,
                                                 storage);
#endif
    }
  }

  return semaphore;
}

bool rtosal_freertos_semaphore_delete_static(SemaphoreHandle_t semaphore)
{
  return rtosal_freertos_end(semaphore);
}
#endif

#if RTOSAL_FREERTOS_HAS_SEMAPHORE_HEAP
SemaphoreHandle_t rtosal_freertos_semaphore_create_heap(uint32_t max, uint32_t initial)
{
  SemaphoreHandle_t semaphore = NULL;

  if (rtosal_freertos_semaphore_fits(max, initial))
  {
    if (max == 1U)
    {
      semaphore = rtosal_freertos_binary_start(xSemaphoreCreateBinary(), initial);
    }
    else
    {
#if RTOSAL_FREERTOS_HAS_COUNTING_SEMAPHORE
      semaphore = xSemaphoreCreateCounting((UBaseType_t)max, (UBaseType_t)initial);
#endif
    }
  }

  return semaphore;
}

bool rtosal_freertos_semaphore_delete_heap(SemaphoreHandle_t semaphore)
{
  return rtosal_freertos_end(semaphore);
}
#endif

bool rtosal_freertos_semaphore_give(SemaphoreHandle_t semaphore)
{
  bool given = false;

  if (semaphore != NULL)
  {
    given = (xSemaphoreGive(semaphore) == pdTRUE); /* pdFALSE at max */
  }

  return given;
}

bool rtosal_freertos_semaphore_give_from_isr(SemaphoreHandle_t semaphore)
{
  BaseType_t woken = pdFALSE;
  bool given = false;

  if (semaphore != NULL)
  {
    given = (xSemaphoreGiveFromISR(semaphore, &woken) == pdTRUE);
    RTOSAL_FREERTOS_YIELD_FROM_ISR(woken);
  }

  return given;
}

bool rtosal_freertos_semaphore_take(SemaphoreHandle_t semaphore, uint32_t ms)
{
  bool taken = false;

  if (semaphore != NULL)
  {
    if (ms == RTOSAL_WAIT_FOREVER)
    {
      while (xSemaphoreTake(semaphore, portMAX_DELAY) != pdTRUE)
      {
      }
      taken = true;
    }
    else
    {
      taken = (xSemaphoreTake(semaphore, rtosal_freertos_timeout(ms)) == pdTRUE);
    }
  }

  return taken;
}

uint32_t rtosal_freertos_semaphore_count(SemaphoreHandle_t semaphore)
{
  uint32_t count = 0U;

  if (semaphore != NULL)
  {
    count = (uint32_t)uxSemaphoreGetCount(semaphore); /* at most max, a uint32_t */
  }

  return count;
}

/* ---- Queues ------------------------------------------------------------------------------- */

/* Whether length items of item_size bytes, plus extra bytes, are a queue FreeRTOS can take:
 * neither size 0, each in UBaseType_t, the total in uint32_t and size_t. Checked in 64 bits,
 * before anything is allocated. */
static bool rtosal_freertos_queue_fits(uint32_t item_size, uint32_t length, uint64_t extra)
{
  bool fits = false;

  if ((item_size != 0U) && (length != 0U) && rtosal_freertos_fits_ubase(item_size) &&
      rtosal_freertos_fits_ubase(length))
  {
    fits = ((((uint64_t)item_size * (uint64_t)length) + extra) <= RTOSAL_FREERTOS_SIZE_LIMIT);
  }

  return fits;
}

#if RTOSAL_FREERTOS_HAS_QUEUE_STATIC
QueueHandle_t rtosal_freertos_queue_create_static(rtosal_freertos_queue_t *storage,
                                                  uint8_t *buffer, uint32_t item_size,
                                                  uint32_t length)
{
  QueueHandle_t queue = NULL;

  if ((storage != NULL) && (buffer != NULL) && rtosal_freertos_queue_fits(item_size, length, 0U))
  {
    queue = xQueueCreateStatic((UBaseType_t)length, (UBaseType_t)item_size, buffer, storage);
  }

  return queue;
}

bool rtosal_freertos_queue_delete_static(QueueHandle_t queue)
{
  return rtosal_freertos_end(queue);
}
#endif

#if RTOSAL_FREERTOS_HAS_QUEUE_HEAP
QueueHandle_t rtosal_freertos_queue_create_heap(uint32_t item_size, uint32_t length)
{
  QueueHandle_t queue = NULL;

  /* xQueueCreate() allocates the control block (the size of StaticQueue_t) and the items. */
  if (rtosal_freertos_queue_fits(item_size, length, (uint64_t)sizeof(StaticQueue_t)))
  {
    queue = xQueueCreate((UBaseType_t)length, (UBaseType_t)item_size);
  }

  return queue;
}

bool rtosal_freertos_queue_delete_heap(QueueHandle_t queue)
{
  return rtosal_freertos_end(queue);
}
#endif

bool rtosal_freertos_queue_send(QueueHandle_t queue, const void *item, uint32_t ms)
{
  bool sent = false;

  if ((queue != NULL) && (item != NULL))
  {
    if (ms == RTOSAL_WAIT_FOREVER)
    {
      while (xQueueSend(queue, item, portMAX_DELAY) != pdPASS)
      {
      }
      sent = true;
    }
    else
    {
      sent = (xQueueSend(queue, item, rtosal_freertos_timeout(ms)) == pdPASS);
    }
  }

  return sent;
}

bool rtosal_freertos_queue_send_from_isr(QueueHandle_t queue, const void *item)
{
  BaseType_t woken = pdFALSE;
  bool sent = false;

  if ((queue != NULL) && (item != NULL))
  {
    sent = (xQueueSendFromISR(queue, item, &woken) == pdPASS);
    RTOSAL_FREERTOS_YIELD_FROM_ISR(woken);
  }

  return sent;
}

bool rtosal_freertos_queue_receive(QueueHandle_t queue, void *item, uint32_t ms)
{
  bool received = false;

  if ((queue != NULL) && (item != NULL))
  {
    if (ms == RTOSAL_WAIT_FOREVER)
    {
      while (xQueueReceive(queue, item, portMAX_DELAY) != pdPASS)
      {
      }
      received = true;
    }
    else
    {
      received = (xQueueReceive(queue, item, rtosal_freertos_timeout(ms)) == pdPASS);
    }
  }

  return received;
}

bool rtosal_freertos_queue_peek(QueueHandle_t queue, void *item)
{
  bool peeked = false;

  if ((queue != NULL) && (item != NULL))
  {
    peeked = (xQueuePeek(queue, item, 0U) == pdPASS);
  }

  return peeked;
}

uint32_t rtosal_freertos_queue_count(QueueHandle_t queue)
{
  uint32_t count = 0U;

  if (queue != NULL)
  {
    count = (uint32_t)uxQueueMessagesWaiting(queue); /* at most length, a uint32_t */
  }

  return count;
}

bool rtosal_freertos_queue_reset(QueueHandle_t queue)
{
  bool done = false;

  if (queue != NULL)
  {
    done = (xQueueReset(queue) == pdPASS);
  }

  return done;
}

void rtosal_freertos_queue_wake(void *arg)
{
  const rtosal_freertos_queue_wake_t *wake = (const rtosal_freertos_queue_wake_t *)arg;

  if ((wake != NULL) && (wake->queue != NULL) && (wake->item != NULL))
  {
    (void)xQueueSend(wake->queue, wake->item, 0U); /* full: one is waiting already */
  }
}

void rtosal_freertos_queue_wake_from_isr(void *arg)
{
  const rtosal_freertos_queue_wake_t *wake = (const rtosal_freertos_queue_wake_t *)arg;
  BaseType_t woken = pdFALSE;

  if ((wake != NULL) && (wake->queue != NULL) && (wake->item != NULL))
  {
    (void)xQueueSendFromISR(wake->queue, wake->item, &woken); /* full: as above */
    RTOSAL_FREERTOS_YIELD_FROM_ISR(woken);
  }
}

/* ---- The scheduler ------------------------------------------------------------------------ */

#if RTOSAL_FREERTOS_HAS_SCHEDULER
bool rtosal_freertos_scheduler_running(void)
{
  /* taskSCHEDULER_RUNNING or taskSCHEDULER_SUSPENDED: started. */
  return xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED;
}

bool rtosal_freertos_scheduler_start(void)
{
  if (!rtosal_freertos_scheduler_running())
  {
    vTaskStartScheduler(); /* returns only if it couldn't start, or after vTaskEndScheduler() */
  }

  return false;
}
#endif

/* ---- The current task --------------------------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_WAKE_SELF
TaskHandle_t rtosal_freertos_wake_self(void)
{
  TaskHandle_t self = NULL;
  bool started = true;

#if RTOSAL_FREERTOS_HAS_SCHEDULER
  started = rtosal_freertos_scheduler_running();
#endif
  if (started)
  {
    self = xTaskGetCurrentTaskHandle();
  }

  return self;
}
#endif

/* ---- Threads ------------------------------------------------------------------------------ */

#if RTOSAL_FREERTOS_HAS_THREAD_STATIC || RTOSAL_FREERTOS_HAS_THREAD_DETACHED
/* What every create checks besides the memory: an entry, and a priority FreeRTOS takes
 * without its assert. */
static bool rtosal_freertos_thread_fits(rtosal_thread_fn_t entry, UBaseType_t priority)
{
  return (entry != NULL) && (priority < (UBaseType_t)configMAX_PRIORITIES);
}
#endif

#if RTOSAL_FREERTOS_HAS_THREAD

/* Every thread OpenRTOSAL created and hasn't deleted, for self(). */
static rtosal_freertos_thread_t *s_live = NULL;

/* The FreeRTOS task of a thread: its control block is the record's first member. */
static TaskHandle_t rtosal_freertos_task(rtosal_freertos_thread_t *thread)
{
  return (TaskHandle_t)(void *)&thread->tcb;
}

/* Whether the scheduler has started (join, delete and set_priority refuse before); threads
 * need the same switches as the scheduler functions. */
static bool rtosal_freertos_started(void)
{
  return rtosal_freertos_scheduler_running();
}

bool rtosal_freertos_thread_join(rtosal_freertos_thread_t *thread)
{
  bool joined = false;

  if ((thread != NULL) && rtosal_freertos_started() &&
      (rtosal_freertos_task(thread) != xTaskGetCurrentTaskHandle()))
  {
    /* done is given once and only ever peeked, so every joiner returns, now and later: a
     * peek that finds it wakes the next task waiting. Each call blocks, so this never
     * spins. */
    while (xQueuePeek(thread->done, NULL, portMAX_DELAY) != pdPASS)
    {
    }
    joined = true;
  }

  return joined;
}

rtosal_freertos_thread_t *rtosal_freertos_thread_self(void)
{
  rtosal_freertos_thread_t *self = NULL;
  rtosal_freertos_thread_t *rec;
  TaskHandle_t task = rtosal_freertos_wake_self(); /* NULL before the scheduler starts */

  if (task != NULL)
  {
    RTOSAL_FREERTOS_LOCK();
    for (rec = s_live; (rec != NULL) && (self == NULL); rec = rec->next)
    {
      if (rtosal_freertos_task(rec) == task)
      {
        self = rec;
      }
    }
    RTOSAL_FREERTOS_UNLOCK();
  }

  return self;
}

bool rtosal_freertos_thread_suspend(rtosal_freertos_thread_t *thread)
{
  bool done = false;

  if (thread != NULL)
  {
    vTaskSuspend(rtosal_freertos_task(thread));
    done = true;
  }

  return done;
}

bool rtosal_freertos_thread_resume(rtosal_freertos_thread_t *thread)
{
  bool done = false;

  if (thread != NULL)
  {
    vTaskResume(rtosal_freertos_task(thread)); /* not suspended: nothing done */
    done = true;
  }

  return done;
}

#if RTOSAL_FREERTOS_HAS_THREAD_PRIORITY
bool rtosal_freertos_thread_set_priority(rtosal_freertos_thread_t *thread, UBaseType_t priority)
{
  bool done = false;

  if ((thread != NULL) && (priority < (UBaseType_t)configMAX_PRIORITIES) &&
      rtosal_freertos_started())
  {
    vTaskPrioritySet(rtosal_freertos_task(thread), priority);
    done = true;
  }

  return done;
}
#endif

#if RTOSAL_FREERTOS_HAS_THREAD_STATIC

/* The type of xTaskCreateStatic()'s stack depth: configSTACK_DEPTH_TYPE from V11.1, uint32_t
 * before (ESP-IDF's own FreeRTOS is a V10). */
#if defined(tskKERNEL_VERSION_MAJOR) && defined(tskKERNEL_VERSION_MINOR) &&                     \
    ((tskKERNEL_VERSION_MAJOR > 11) ||                                                          \
     ((tskKERNEL_VERSION_MAJOR == 11) && (tskKERNEL_VERSION_MINOR >= 1)))
typedef configSTACK_DEPTH_TYPE rtosal_freertos_depth_t;
#else
typedef uint32_t rtosal_freertos_depth_t;
#endif

/* The stack as xTaskCreateStatic() takes it, in StackType_t: 0 when stack_bytes is 0, isn't a
 * whole number of them, or is more than the depth's type holds. */
static rtosal_freertos_depth_t rtosal_freertos_depth(uint32_t stack_bytes)
{
  uint32_t words = stack_bytes / (uint32_t)sizeof(StackType_t);
  rtosal_freertos_depth_t depth = 0U;

  if ((stack_bytes != 0U) && ((stack_bytes % (uint32_t)sizeof(StackType_t)) == 0U) &&
      (((uint32_t)(rtosal_freertos_depth_t)words) == words))
  {
    depth = (rtosal_freertos_depth_t)words;
  }

  return depth;
}

/* Unlink a record from the live list: true if it was there. */
static bool rtosal_freertos_unlink(const rtosal_freertos_thread_t *thread)
{
  rtosal_freertos_thread_t **link = &s_live;
  bool found = false;

  RTOSAL_FREERTOS_LOCK();
  while ((*link != NULL) && !found)
  {
    if (*link == thread)
    {
      *link = thread->next;
      found = true;
    }
    else
    {
      link = &(*link)->next;
    }
  }
  RTOSAL_FREERTOS_UNLOCK();

  return found;
}

/* Whether a record is in the live list (a thread created and not deleted). */
static bool rtosal_freertos_is_live(const rtosal_freertos_thread_t *thread)
{
  const rtosal_freertos_thread_t *rec;
  bool found = false;

  RTOSAL_FREERTOS_LOCK();
  for (rec = s_live; (rec != NULL) && !found; rec = rec->next)
  {
    found = (rec == thread);
  }
  RTOSAL_FREERTOS_UNLOCK();

  return found;
}

/* Whether a core runs the task now. On one core the caller is the one running. */
static bool rtosal_freertos_on_a_core(TaskHandle_t task)
{
  bool running = false;
#if defined(configNUMBER_OF_CORES) && (configNUMBER_OF_CORES > 1)
  BaseType_t core;

  /* Suspended, the task never runs again once it has left its core: asked one core after
   * the other, it can't be missed. */
  for (core = 0; core < (BaseType_t)configNUMBER_OF_CORES; core++)
  {
    if (xTaskGetCurrentTaskHandleForCore(core) == task)
    {
      running = true;
    }
  }
#else
  (void)task;
#endif

  return running;
}

/* Every thread starts here: its entry, then "ended" for its joiners, then parked for good
 * (a task function must never return; a resume only comes back to the suspend). */
static void rtosal_freertos_trampoline(void *param)
{
  rtosal_freertos_thread_t *thread = (rtosal_freertos_thread_t *)param;

  thread->entry(thread->arg);
  (void)xSemaphoreGive(thread->done); /* given once: it can't be full */
  for (;;)
  {
    vTaskSuspend(NULL);
  }
}

/* Start a thread in a checked record and stack: the thread, or NULL if FreeRTOS refuses. */
static rtosal_freertos_thread_t *rtosal_freertos_start(rtosal_freertos_thread_t *thread,
                                                       StackType_t *stack,
                                                       rtosal_freertos_depth_t depth,
                                                       rtosal_thread_fn_t entry, void *arg,
                                                       UBaseType_t priority, const char *name)
{
  rtosal_freertos_thread_t *started = NULL;

  thread->entry = entry;
  thread->arg = arg;
  thread->done = xSemaphoreCreateBinaryStatic(&thread->done_buf);
  if (thread->done != NULL)
  {
    /* Linked before the task exists: a new thread of higher priority runs inside
     * xTaskCreateStatic() and may call self() at once. Its handle is &thread->tcb. */
    RTOSAL_FREERTOS_LOCK();
    thread->next = s_live;
    s_live = thread;
    RTOSAL_FREERTOS_UNLOCK();
    if (xTaskCreateStatic(rtosal_freertos_trampoline, name, depth, thread, priority, stack,
                          &thread->tcb) != NULL)
    {
      started = thread;
    }
    else
    {
      (void)rtosal_freertos_unlink(thread); /* linked just above */
      vSemaphoreDelete(thread->done);
    }
  }

  return started;
}

/* Release a thread for delete_static() and delete_heap(): true once FreeRTOS has deleted it;
 * the caller then frees a heap one. */
static bool rtosal_freertos_release(rtosal_freertos_thread_t *thread)
{
  bool done = false;
  TaskHandle_t task;

  if ((thread != NULL) && rtosal_freertos_started())
  {
    task = rtosal_freertos_task(thread);
    if ((task != xTaskGetCurrentTaskHandle()) && rtosal_freertos_is_live(thread))
    {
      /* Stopped where it is (harmless when it has parked itself). On multi-core it may still
       * run on another core until that core switches away: then nothing is released, and
       * the caller calls again later. */
      vTaskSuspend(task);
      if (!rtosal_freertos_on_a_core(task))
      {
        (void)rtosal_freertos_unlink(thread); /* live: checked above */
        vTaskDelete(task);
        vSemaphoreDelete(thread->done);
        done = true;
      }
    }
  }

  return done;
}

rtosal_freertos_thread_t *rtosal_freertos_thread_create_static(rtosal_freertos_thread_t *storage,
                                                               StackType_t *stack,
                                                               uint32_t stack_bytes,
                                                               rtosal_thread_fn_t entry,
                                                               void *arg, UBaseType_t priority,
                                                               const char *name)
{
  rtosal_freertos_thread_t *thread = NULL;
  rtosal_freertos_depth_t depth = rtosal_freertos_depth(stack_bytes);

  /* A record still in the live list (created and not deleted) is refused: linked twice, it
   * would close the list into a loop. */
  if ((storage != NULL) && (stack != NULL) && (depth != 0U) &&
      rtosal_freertos_thread_fits(entry, priority) && !rtosal_freertos_is_live(storage))
  {
    thread = rtosal_freertos_start(storage, stack, depth, entry, arg, priority, name);
  }

  return thread;
}

bool rtosal_freertos_thread_delete_static(rtosal_freertos_thread_t *thread)
{
  return rtosal_freertos_release(thread);
}

#endif /* RTOSAL_FREERTOS_HAS_THREAD_STATIC */

#if RTOSAL_FREERTOS_HAS_THREAD_HEAP

/* A heap thread is one block: the record, then the stack from the first whole StackType_t
 * after it. */
#define RTOSAL_FREERTOS_STACK_OFFSET                                                            \
  ((((sizeof(rtosal_freertos_thread_t) + sizeof(StackType_t)) - 1U) / sizeof(StackType_t)) *    \
   sizeof(StackType_t))

rtosal_freertos_thread_t *rtosal_freertos_thread_create_heap(uint32_t stack_bytes,
                                                             rtosal_thread_fn_t entry, void *arg,
                                                             UBaseType_t priority,
                                                             const char *name)
{
  rtosal_freertos_thread_t *thread = NULL;
  rtosal_freertos_depth_t depth = rtosal_freertos_depth(stack_bytes);
  uint8_t *block;

  if ((depth != 0U) && rtosal_freertos_thread_fits(entry, priority) &&
      (((uint64_t)RTOSAL_FREERTOS_STACK_OFFSET + (uint64_t)stack_bytes) <=
       RTOSAL_FREERTOS_SIZE_LIMIT))
  {
    block = (uint8_t *)pvPortMalloc(RTOSAL_FREERTOS_STACK_OFFSET + (size_t)stack_bytes);
    if (block != NULL)
    {
      thread = rtosal_freertos_start((rtosal_freertos_thread_t *)(void *)block,
                                     (StackType_t *)(void *)&block[RTOSAL_FREERTOS_STACK_OFFSET],
                                     depth, entry, arg, priority, name);
      if (thread == NULL)
      {
        vPortFree(block);
      }
    }
  }

  return thread;
}

bool rtosal_freertos_thread_delete_heap(rtosal_freertos_thread_t *thread)
{
  bool done = rtosal_freertos_release(thread);

  if (done)
  {
    vPortFree(thread); /* the record and the stack, one block */
  }

  return done;
}

#endif /* RTOSAL_FREERTOS_HAS_THREAD_HEAP */

#endif /* RTOSAL_FREERTOS_HAS_THREAD */

/* ---- Threads nobody joins ----------------------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_THREAD_DETACHED

/* The stack as xTaskCreate() takes it: in StackType_t, as configSTACK_DEPTH_TYPE (16 bits by
 * default before V11, StackType_t from V11). 0 when stack_bytes is 0, isn't a whole number of
 * StackType_t, or holds more words than that type: FreeRTOS would cut it short silently. */
static configSTACK_DEPTH_TYPE rtosal_freertos_detached_depth(uint32_t stack_bytes)
{
  uint32_t words = stack_bytes / (uint32_t)sizeof(StackType_t);
  configSTACK_DEPTH_TYPE depth = 0U;
  bool fits = (stack_bytes != 0U) && ((stack_bytes % (uint32_t)sizeof(StackType_t)) == 0U) &&
              (((uint32_t)(configSTACK_DEPTH_TYPE)words) == words);

#if (SIZE_MAX < UINT32_MAX)
  /* FreeRTOS allocates the stack's bytes as a size_t. */
  fits = fits && ((uint64_t)stack_bytes <= RTOSAL_FREERTOS_SIZE_LIMIT);
#endif
  if (fits)
  {
    depth = (configSTACK_DEPTH_TYPE)words;
  }

  return depth;
}

bool rtosal_freertos_thread_create_detached(uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                            void *arg, UBaseType_t priority, const char *name)
{
  configSTACK_DEPTH_TYPE depth = rtosal_freertos_detached_depth(stack_bytes);
  bool started = false;

  /* No record and no start function: the task runs entry itself, so entry must not return.
   * self() finds no record for it, and gives NULL. */
  if ((depth != 0U) && rtosal_freertos_thread_fits(entry, priority))
  {
    started = (xTaskCreate(entry, name, depth, arg, priority, NULL) == pdPASS);
  }

  return started;
}

#endif /* RTOSAL_FREERTOS_HAS_THREAD_DETACHED */

/* ---- calloc and free ---------------------------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_CALLOC
void *rtosal_freertos_calloc(uint32_t count, uint32_t size)
{
  uint64_t bytes = (uint64_t)count * (uint64_t)size; /* at most (2^32 - 1)^2: no overflow */
  void *p = NULL;

  if ((bytes != 0U) && (bytes <= RTOSAL_FREERTOS_SIZE_LIMIT))
  {
    p = pvPortMalloc((size_t)bytes);
    if (p != NULL)
    {
      (void)memset(p, 0, (size_t)bytes);
    }
  }

  return p;
}

void rtosal_freertos_free(void *p)
{
  if (p != NULL)
  {
    vPortFree(p);
  }
}
#endif

/* ---- Sleep -------------------------------------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_SLEEP
void rtosal_freertos_sleep_ms(uint32_t ms)
{
  if (ms == RTOSAL_WAIT_FOREVER)
  {
    vTaskDelay(portMAX_DELAY); /* the longest delay: portMAX_DELAY ticks, not "forever" */
  }
  else if (ms != 0U)
  {
    vTaskDelay(rtosal_freertos_ticks(ms)); /* rounded up, as the timed waits */
  }
  else
  {
    /* 0: no wait at all */
  }
}
#endif

/* ---- Time --------------------------------------------------------------------------------- */

/* The widths of the tick count and of the overflow count (a BaseType_t, read as unsigned),
 * from the types: some ports, such as the POSIX one, fix TickType_t whatever the config says. */
#define RTOSAL_FREERTOS_TICK_BITS ((uint32_t)(8U * sizeof(TickType_t)))
#define RTOSAL_FREERTOS_OVERFLOW_BITS ((uint32_t)(8U * sizeof(UBaseType_t)))

/* The combined count's width (64 or more: rtosal_oneshot_expired() masks nothing). */
#define RTOSAL_FREERTOS_COUNT_BITS (RTOSAL_FREERTOS_TICK_BITS + RTOSAL_FREERTOS_OVERFLOW_BITS)

#if !RTOSAL_FREERTOS_ESP_TIME || RTOSAL_FREERTOS_HAS_TIMER
/* A tick count read with its overflow count, as one count: the ticks since the kernel started
 * (from configINITIAL_TICK_COUNT), modulo 2^RTOSAL_FREERTOS_COUNT_BITS. */
static uint64_t rtosal_freertos_combine(const TimeOut_t *state)
{
  return rtosal_ticks_combine((uint64_t)(UBaseType_t)state->xOverflowCount,
                              (uint64_t)state->xTimeOnEntering, RTOSAL_FREERTOS_TICK_BITS,
                              RTOSAL_FREERTOS_OVERFLOW_BITS);
}

/* The combined count now, from a task: vTaskSetTimeOutState() reads both counts together. */
static uint64_t rtosal_freertos_count(void)
{
  TimeOut_t state;

  vTaskSetTimeOutState(&state);
  return rtosal_freertos_combine(&state);
}
#endif

#if RTOSAL_FREERTOS_ESP_TIME

/* esp_timer's microseconds since boot (64 bits, from any context) as milliseconds. */
static uint64_t rtosal_freertos_esp_ms(void)
{
  return (uint64_t)esp_timer_get_time() / 1000U;
}

uint32_t rtosal_freertos_time_ms(void)
{
  return (uint32_t)rtosal_freertos_esp_ms(); /* modulo 2^32 */
}

uint64_t rtosal_freertos_time_ms64(void)
{
  return rtosal_freertos_esp_ms();
}

uint32_t rtosal_freertos_time_ms_from_isr(void)
{
  return (uint32_t)rtosal_freertos_esp_ms();
}

#else

/* A combined count as milliseconds (no overflow in the multiply). */
static uint64_t rtosal_freertos_ms(uint64_t ticks)
{
  return rtosal_ticks_to_ms64(ticks, (uint32_t)configTICK_RATE_HZ);
}

uint32_t rtosal_freertos_time_ms(void)
{
  return (uint32_t)rtosal_freertos_ms(rtosal_freertos_count()); /* modulo 2^32 */
}

#if RTOSAL_FREERTOS_HAS_TIME_MS64
uint64_t rtosal_freertos_time_ms64(void)
{
  return rtosal_freertos_ms(rtosal_freertos_count());
}
#endif

uint32_t rtosal_freertos_time_ms_from_isr(void)
{
  TimeOut_t state;
  UBaseType_t saved;

  /* vTaskSetTimeOutState() without its task-level critical section ("internal use" in
   * task.h); the interrupt's critical section keeps the tick away, on SMP too. */
  saved = (UBaseType_t)taskENTER_CRITICAL_FROM_ISR();
  vTaskInternalSetTimeOutState(&state);
  taskEXIT_CRITICAL_FROM_ISR(saved);

  return (uint32_t)rtosal_freertos_ms(rtosal_freertos_combine(&state));
}

#endif /* RTOSAL_FREERTOS_ESP_TIME */

/* ---- Flags (event flags and thread flags) ------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS || RTOSAL_FREERTOS_HAS_THREAD_FLAGS

/* Bits a set or clear takes: not 0, and only usable ones. */
static bool rtosal_freertos_bits_ok(uint32_t bits, uint32_t usable)
{
  return (bits != 0U) && ((bits & ~usable) == 0U);
}

/* What a wait takes: usable bits and no mode bit besides ALL and CLEAR. */
static bool rtosal_freertos_wait_ok(uint32_t bits, uint32_t mode, uint32_t usable)
{
  return rtosal_freertos_bits_ok(bits, usable) &&
         ((mode & ~(RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR)) == 0U);
}

/* Whether value holds any (or with RTOSAL_FLAGS_ALL, all) of bits. */
static bool rtosal_freertos_flags_met(uint32_t value, uint32_t bits, uint32_t mode)
{
  bool met;

  if ((mode & RTOSAL_FLAGS_ALL) != 0U)
  {
    met = ((value & bits) == bits);
  }
  else
  {
    met = ((value & bits) != 0U);
  }

  return met;
}

/* A wait's *got: the bits waited for that were set, 0 when it failed; got may be NULL. */
static void rtosal_freertos_flags_got(uint32_t *got, bool met, uint32_t value, uint32_t bits)
{
  if (got != NULL)
  {
    *got = met ? (value & bits) : 0U;
  }
}

#endif

/* ---- Event flags -------------------------------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS

/* End an event-flag group (the kernel frees a heap one): false for NULL. */
static bool rtosal_freertos_flags_end(EventGroupHandle_t flags)
{
  bool done = false;

  if (flags != NULL)
  {
    vEventGroupDelete(flags);
    done = true;
  }

  return done;
}

#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS_STATIC
EventGroupHandle_t
rtosal_freertos_event_flags_create_static(rtosal_freertos_event_flags_t *storage)
{
  EventGroupHandle_t flags = NULL;

  if (storage != NULL)
  {
    flags = xEventGroupCreateStatic(storage);
  }

  return flags;
}

bool rtosal_freertos_event_flags_delete_static(EventGroupHandle_t flags)
{
  return rtosal_freertos_flags_end(flags);
}
#endif

#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS_HEAP
EventGroupHandle_t rtosal_freertos_event_flags_create_heap(void)
{
  return xEventGroupCreate();
}

bool rtosal_freertos_event_flags_delete_heap(EventGroupHandle_t flags)
{
  return rtosal_freertos_flags_end(flags);
}
#endif

bool rtosal_freertos_event_flags_set(EventGroupHandle_t flags, uint32_t bits)
{
  bool done = false;

  /* Checked first: FreeRTOS asserts on its control bits and on 0. */
  if ((flags != NULL) && rtosal_freertos_bits_ok(bits, RTOSAL_FREERTOS_EVENT_FLAGS_BITS))
  {
    (void)xEventGroupSetBits(flags, (EventBits_t)bits); /* the bits after: not a status */
    done = true;
  }

  return done;
}

bool rtosal_freertos_event_flags_clear(EventGroupHandle_t flags, uint32_t bits)
{
  bool done = false;

  if ((flags != NULL) && rtosal_freertos_bits_ok(bits, RTOSAL_FREERTOS_EVENT_FLAGS_BITS))
  {
    (void)xEventGroupClearBits(flags, (EventBits_t)bits); /* the bits before: not a status */
    done = true;
  }

  return done;
}

uint32_t rtosal_freertos_event_flags_get(EventGroupHandle_t flags)
{
  uint32_t bits = 0U;

  if (flags != NULL)
  {
    bits = (uint32_t)xEventGroupGetBits(flags); /* never a control bit */
  }

  return bits;
}

bool rtosal_freertos_event_flags_wait(EventGroupHandle_t flags, uint32_t bits, uint32_t mode,
                                      uint32_t ms, uint32_t *got)
{
  const BaseType_t clear = ((mode & RTOSAL_FLAGS_CLEAR) != 0U) ? pdTRUE : pdFALSE;
  const BaseType_t all = ((mode & RTOSAL_FLAGS_ALL) != 0U) ? pdTRUE : pdFALSE;
  uint32_t value = 0U;
  bool met = false;

  if ((flags != NULL) && rtosal_freertos_wait_ok(bits, mode, RTOSAL_FREERTOS_EVENT_FLAGS_BITS))
  {
    /* The result is the bits when the wait ended, before any clear: the condition on it says
     * whether the wait succeeded (FreeRTOS clears only then). */
    if (ms == RTOSAL_WAIT_FOREVER)
    {
      /* With INCLUDE_vTaskSuspend 0, portMAX_DELAY is a finite wait: wait again. Each call
       * blocks, so this never spins. */
      while (!met)
      {
        value = (uint32_t)xEventGroupWaitBits(flags, (EventBits_t)bits, clear, all,
                                              portMAX_DELAY);
        met = rtosal_freertos_flags_met(value, bits, mode);
      }
    }
    else
    {
      value = (uint32_t)xEventGroupWaitBits(flags, (EventBits_t)bits, clear, all,
                                            rtosal_freertos_timeout(ms));
      met = rtosal_freertos_flags_met(value, bits, mode);
    }
  }
  rtosal_freertos_flags_got(got, met, value, bits);

  return met;
}

#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS_FROM_ISR
bool rtosal_freertos_event_flags_set_from_isr(EventGroupHandle_t flags, uint32_t bits)
{
  BaseType_t woken = pdFALSE;
  bool done = false;

  if ((flags != NULL) && rtosal_freertos_bits_ok(bits, RTOSAL_FREERTOS_EVENT_FLAGS_BITS))
  {
    /* Queued to the timer task, which sets the bits: pdFAIL when its queue is full. */
    done = (xEventGroupSetBitsFromISR(flags, (EventBits_t)bits, &woken) == pdPASS);
    RTOSAL_FREERTOS_YIELD_FROM_ISR(woken);
  }

  return done;
}
#endif

#endif /* RTOSAL_FREERTOS_HAS_EVENT_FLAGS */

/* ---- Timers ------------------------------------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_TIMER

/* A timer record's state: stopped or running as far as the adapter knows, then the steps of
 * its delete. Changed under the adapter's lock; only the marker writes RELEASED. */
#define RTOSAL_FREERTOS_TIMER_STOPPED 0U
#define RTOSAL_FREERTOS_TIMER_RUNNING 1U
#define RTOSAL_FREERTOS_TIMER_DELETE_REQUESTED 2U /* delete called, nothing queued yet */
#define RTOSAL_FREERTOS_TIMER_DELETE_QUEUED 3U    /* xTimerDelete() queued */
#define RTOSAL_FREERTOS_TIMER_MARKER_QUEUED 4U    /* the marker queued behind it */
#define RTOSAL_FREERTOS_TIMER_RELEASED 5U         /* the marker ran: nothing is pending */

/* The FreeRTOS timer of a record: its control block is the record's first member. */
static TimerHandle_t rtosal_freertos_timer_handle(rtosal_freertos_timer_t *timer)
{
  return (TimerHandle_t)(void *)&timer->timer;
}

/* period_ms as timer ticks: rounded up, at least one (ms >= 1 gives >= 1); false for 0 or a
 * period beyond TickType_t (checked in 64 bits). */
static bool rtosal_freertos_period(uint32_t period_ms, TickType_t *period)
{
  const uint64_t ticks =
      (((uint64_t)period_ms * (uint64_t)configTICK_RATE_HZ) + 999U) / 1000U;
  bool fits = false;

  if ((period_ms != 0U) && (ticks <= (uint64_t)portMAX_DELAY))
  {
    *period = (TickType_t)ticks;
    fits = true;
  }

  return fits;
}

#if RTOSAL_FREERTOS_HAS_TIMER_STATIC

/* Every timer's callback: finds the record by the timer's ID and calls fn(arg). It writes no
 * state: a one-shot's end is inferred from its start tick. */
static void rtosal_freertos_timer_call(TimerHandle_t handle)
{
  const rtosal_freertos_timer_t *timer = (const rtosal_freertos_timer_t *)pvTimerGetTimerID(handle);

  if (timer != NULL)
  {
    timer->fn(timer->arg);
  }
}

/* The marker, run by the timer task after the timer's DELETE: nothing is pending any more. */
static void rtosal_freertos_timer_released(void *param, uint32_t unused)
{
  rtosal_freertos_timer_t *timer = (rtosal_freertos_timer_t *)param;

  (void)unused;
  RTOSAL_FREERTOS_LOCK();
  timer->state = RTOSAL_FREERTOS_TIMER_RELEASED;
  RTOSAL_FREERTOS_UNLOCK();
}

/* A stopped timer in a checked record (the create period is only a placeholder: start sends
 * the record's period): the record, or NULL if FreeRTOS refuses. */
static rtosal_freertos_timer_t *rtosal_freertos_timer_init(rtosal_freertos_timer_t *timer,
                                                           rtosal_timer_fn_t fn, void *arg,
                                                           TickType_t period, bool periodic)
{
  rtosal_freertos_timer_t *made = NULL;

  timer->fn = fn;
  timer->arg = arg;
  timer->period = period;
  timer->periodic = periodic;
  timer->state = RTOSAL_FREERTOS_TIMER_STOPPED;
  timer->start = 0U;
  if (xTimerCreateStatic("rtosal", period, periodic ? pdTRUE : pdFALSE, (void *)timer,
                         rtosal_freertos_timer_call, &timer->timer) != NULL)
  {
    made = timer;
  }

  return made;
}

#endif /* RTOSAL_FREERTOS_HAS_TIMER_STATIC */

/* The record's state now, with a one-shot whose period has passed since its start latched to
 * STOPPED (only RUNNING is replaced, never a step of the delete). The rule can say "not
 * running" early by the timer task's lag, never late. */
static uint8_t rtosal_freertos_timer_state(rtosal_freertos_timer_t *timer)
{
  const uint64_t now = rtosal_freertos_count();
  uint8_t state;

  RTOSAL_FREERTOS_LOCK();
  state = timer->state;
  if ((state == RTOSAL_FREERTOS_TIMER_RUNNING) && !timer->periodic &&
      rtosal_oneshot_expired(now, timer->start, (uint64_t)timer->period,
                             RTOSAL_FREERTOS_COUNT_BITS))
  {
    timer->state = RTOSAL_FREERTOS_TIMER_STOPPED;
    state = RTOSAL_FREERTOS_TIMER_STOPPED;
  }
  RTOSAL_FREERTOS_UNLOCK();

  return state;
}

/* Whether a state is before the delete (start, stop and set_period refuse after it). */
static bool rtosal_freertos_timer_live(uint8_t state)
{
  return (state == RTOSAL_FREERTOS_TIMER_STOPPED) || (state == RTOSAL_FREERTOS_TIMER_RUNNING);
}

/* Send the period (xTimerChangePeriod() starts a dormant or expired timer and restarts a
 * running one, the next call a period after the timer task takes it); record the start only
 * when it was queued. */
static bool rtosal_freertos_timer_send(rtosal_freertos_timer_t *timer, TickType_t period)
{
  const uint64_t now = rtosal_freertos_count(); /* read before: the rule is never late */
  bool sent = false;

  if (xTimerChangePeriod(rtosal_freertos_timer_handle(timer), period, 0U) == pdPASS)
  {
    RTOSAL_FREERTOS_LOCK();
    timer->period = period;
    timer->start = now;
    timer->state = RTOSAL_FREERTOS_TIMER_RUNNING;
    RTOSAL_FREERTOS_UNLOCK();
    sent = true;
  }

  return sent;
}

#if RTOSAL_FREERTOS_HAS_TIMER_STATIC

/* The delete for delete_static() and delete_heap(): queues whichever of the timer's DELETE
 * and the marker behind it are still due, each once (a full queue: the next call queues it);
 * true once the marker has run. */
static bool rtosal_freertos_timer_release(rtosal_freertos_timer_t *timer)
{
  bool send = false;
  bool released = false;

  if (timer != NULL)
  {
    RTOSAL_FREERTOS_LOCK();
    if (rtosal_freertos_timer_live(timer->state) ||
        (timer->state == RTOSAL_FREERTOS_TIMER_DELETE_REQUESTED))
    {
      timer->state = RTOSAL_FREERTOS_TIMER_DELETE_QUEUED; /* before the send */
      send = true;
    }
    RTOSAL_FREERTOS_UNLOCK();
    if (send && (xTimerDelete(rtosal_freertos_timer_handle(timer), 0U) != pdPASS))
    {
      RTOSAL_FREERTOS_LOCK();
      timer->state = RTOSAL_FREERTOS_TIMER_DELETE_REQUESTED; /* no marker can be queued */
      RTOSAL_FREERTOS_UNLOCK();
    }

    /* The marker runs after the DELETE (the timer task's queue is FIFO, and from V10.4.4 the
     * task never queues to itself) and after any callback in flight. It may run during the
     * send (below the timer task, or with it on another core): only it writes RELEASED. */
    send = false;
    RTOSAL_FREERTOS_LOCK();
    if (timer->state == RTOSAL_FREERTOS_TIMER_DELETE_QUEUED)
    {
      timer->state = RTOSAL_FREERTOS_TIMER_MARKER_QUEUED; /* before the send */
      send = true;
    }
    RTOSAL_FREERTOS_UNLOCK();
    if (send && (xTimerPendFunctionCall(rtosal_freertos_timer_released, (void *)timer, 0U, 0U) !=
                 pdPASS))
    {
      RTOSAL_FREERTOS_LOCK();
      if (timer->state == RTOSAL_FREERTOS_TIMER_MARKER_QUEUED)
      {
        timer->state = RTOSAL_FREERTOS_TIMER_DELETE_QUEUED;
      }
      RTOSAL_FREERTOS_UNLOCK();
    }

    RTOSAL_FREERTOS_LOCK();
    released = (timer->state == RTOSAL_FREERTOS_TIMER_RELEASED);
    RTOSAL_FREERTOS_UNLOCK();
  }

  return released;
}

rtosal_freertos_timer_t *rtosal_freertos_timer_create_static(rtosal_freertos_timer_t *storage,
                                                             rtosal_timer_fn_t fn, void *arg,
                                                             uint32_t period_ms, bool periodic)
{
  rtosal_freertos_timer_t *timer = NULL;
  TickType_t period = 0U;

  if ((storage != NULL) && (fn != NULL) && rtosal_freertos_period(period_ms, &period))
  {
    timer = rtosal_freertos_timer_init(storage, fn, arg, period, periodic);
  }

  return timer;
}

bool rtosal_freertos_timer_delete_static(rtosal_freertos_timer_t *timer)
{
  return rtosal_freertos_timer_release(timer);
}

#endif /* RTOSAL_FREERTOS_HAS_TIMER_STATIC */

#if RTOSAL_FREERTOS_HAS_TIMER_HEAP
rtosal_freertos_timer_t *rtosal_freertos_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                           uint32_t period_ms, bool periodic)
{
  rtosal_freertos_timer_t *timer = NULL;
  rtosal_freertos_timer_t *block;
  TickType_t period = 0U;

  /* A static timer in a record from the heap: the record and the timer, one block. */
  if ((fn != NULL) && rtosal_freertos_period(period_ms, &period))
  {
    block = (rtosal_freertos_timer_t *)pvPortMalloc(sizeof(rtosal_freertos_timer_t));
    if (block != NULL)
    {
      timer = rtosal_freertos_timer_init(block, fn, arg, period, periodic);
      if (timer == NULL)
      {
        vPortFree(block);
      }
    }
  }

  return timer;
}

bool rtosal_freertos_timer_delete_heap(rtosal_freertos_timer_t *timer)
{
  bool done = rtosal_freertos_timer_release(timer);

  if (done)
  {
    vPortFree(timer);
  }

  return done;
}
#endif

bool rtosal_freertos_timer_start(rtosal_freertos_timer_t *timer)
{
  bool done = false;

  if ((timer != NULL) && rtosal_freertos_timer_live(rtosal_freertos_timer_state(timer)))
  {
    done = rtosal_freertos_timer_send(timer, timer->period);
  }

  return done;
}

bool rtosal_freertos_timer_stop(rtosal_freertos_timer_t *timer)
{
  bool done = false;

  /* Sent even when the record says stopped: a one-shot the timer task hasn't started yet
   * would otherwise still fire. */
  if ((timer != NULL) && rtosal_freertos_timer_live(rtosal_freertos_timer_state(timer)))
  {
    if (xTimerStop(rtosal_freertos_timer_handle(timer), 0U) == pdPASS)
    {
      RTOSAL_FREERTOS_LOCK();
      timer->state = RTOSAL_FREERTOS_TIMER_STOPPED;
      RTOSAL_FREERTOS_UNLOCK();
      done = true;
    }
  }

  return done;
}

bool rtosal_freertos_timer_set_period(rtosal_freertos_timer_t *timer, uint32_t period_ms)
{
  TickType_t period = 0U;
  uint8_t state;
  bool done = false;

  if ((timer != NULL) && rtosal_freertos_period(period_ms, &period))
  {
    state = rtosal_freertos_timer_state(timer);
    if (state == RTOSAL_FREERTOS_TIMER_RUNNING)
    {
      done = rtosal_freertos_timer_send(timer, period); /* restarts from now */
    }
    else if (state == RTOSAL_FREERTOS_TIMER_STOPPED)
    {
      RTOSAL_FREERTOS_LOCK();
      timer->period = period; /* for the next start */
      RTOSAL_FREERTOS_UNLOCK();
      done = true;
    }
    else
    {
      /* delete has started: false */
    }
  }

  return done;
}

bool rtosal_freertos_timer_is_active(rtosal_freertos_timer_t *timer)
{
  bool active = false;

  if (timer != NULL)
  {
    active = (rtosal_freertos_timer_state(timer) == RTOSAL_FREERTOS_TIMER_RUNNING);
  }

  return active;
}

#endif /* RTOSAL_FREERTOS_HAS_TIMER */

/* ---- Thread flags ------------------------------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_THREAD_FLAGS

bool rtosal_freertos_thread_flags_set(rtosal_freertos_thread_t *thread, uint32_t bits)
{
  bool done = false;

  if ((thread != NULL) && rtosal_freertos_bits_ok(bits, RTOSAL_FREERTOS_THREAD_FLAGS_BITS))
  {
    done = (xTaskNotifyIndexed(rtosal_freertos_task(thread), RTOSAL_FREERTOS_FLAGS_INDEX, bits,
                               eSetBits) == pdPASS); /* eSetBits always passes */
  }

  return done;
}

bool rtosal_freertos_thread_flags_set_from_isr(rtosal_freertos_thread_t *thread, uint32_t bits)
{
  BaseType_t woken = pdFALSE;
  bool done = false;

  if ((thread != NULL) && rtosal_freertos_bits_ok(bits, RTOSAL_FREERTOS_THREAD_FLAGS_BITS))
  {
    done = (xTaskNotifyIndexedFromISR(rtosal_freertos_task(thread), RTOSAL_FREERTOS_FLAGS_INDEX,
                                      bits, eSetBits, &woken) == pdPASS);
    RTOSAL_FREERTOS_YIELD_FROM_ISR(woken);
  }

  return done;
}

bool rtosal_freertos_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms,
                                       uint32_t *got)
{
  TimeOut_t timeout;
  TickType_t remaining = rtosal_freertos_timeout(ms); /* finite waits only */
  uint32_t value = 0U;
  bool met = false;
  bool waiting;

  waiting = rtosal_freertos_wait_ok(bits, mode, RTOSAL_FREERTOS_THREAD_FLAGS_BITS) &&
            (rtosal_freertos_thread_self() != NULL);
  if (waiting)
  {
    vTaskSetTimeOutState(&timeout);
  }
  /* Only this thread clears its flags, and the clear reports what it took, so no bit is ever
   * lost; the wait clears nothing (never xTaskNotifyWait()'s clear on exit). Each pass that
   * doesn't end blocks until a notification, so this never spins. */
  while (waiting)
  {
    value = (uint32_t)ulTaskNotifyValueClearIndexed(NULL, RTOSAL_FREERTOS_FLAGS_INDEX, 0U);
    if (rtosal_freertos_flags_met(value, bits, mode))
    {
      if ((mode & RTOSAL_FLAGS_CLEAR) != 0U)
      {
        value = (uint32_t)ulTaskNotifyValueClearIndexed(NULL, RTOSAL_FREERTOS_FLAGS_INDEX, bits);
      }
      met = true;
      waiting = false;
    }
    else if (ms == RTOSAL_NO_WAIT)
    {
      waiting = false;
    }
    else if (ms == RTOSAL_WAIT_FOREVER)
    {
      (void)xTaskNotifyWaitIndexed(RTOSAL_FREERTOS_FLAGS_INDEX, 0U, 0U, NULL, portMAX_DELAY);
    }
    else if (xTaskCheckForTimeOut(&timeout, &remaining) != pdFALSE)
    {
      waiting = false; /* timed out */
    }
    else
    {
      (void)xTaskNotifyWaitIndexed(RTOSAL_FREERTOS_FLAGS_INDEX, 0U, 0U, NULL, remaining);
    }
  }
  rtosal_freertos_flags_got(got, met, value, bits);

  return met;
}

bool rtosal_freertos_thread_flags_clear(uint32_t bits)
{
  bool done = false;

  if (rtosal_freertos_bits_ok(bits, RTOSAL_FREERTOS_THREAD_FLAGS_BITS) &&
      (rtosal_freertos_thread_self() != NULL))
  {
    (void)ulTaskNotifyValueClearIndexed(NULL, RTOSAL_FREERTOS_FLAGS_INDEX, bits);
    done = true;
  }

  return done;
}

uint32_t rtosal_freertos_thread_flags_get(void)
{
  uint32_t bits = 0U;

  if (rtosal_freertos_thread_self() != NULL)
  {
    bits = (uint32_t)ulTaskNotifyValueClearIndexed(NULL, RTOSAL_FREERTOS_FLAGS_INDEX, 0U);
  }

  return bits;
}

#endif /* RTOSAL_FREERTOS_HAS_THREAD_FLAGS */

/* ---- Memory pools ------------------------------------------------------------------------- */

#if RTOSAL_FREERTOS_HAS_POOL

#if RTOSAL_FREERTOS_HAS_POOL_STATIC

/* A pool's shape: the stride (block_size, at least a pointer for the free list, rounded up to
 * RTOSAL_FREERTOS_POOL_ALIGN) and the bytes of count blocks; false for 0, a count beyond
 * UBaseType_t (the semaphore's), or sizes beyond the limit (checked in 64 bits). */
static bool rtosal_freertos_pool_shape(uint32_t block_size, uint32_t count, uint64_t extra,
                                       uint32_t *stride, uint64_t *bytes)
{
  const uint64_t align = (uint64_t)RTOSAL_FREERTOS_POOL_ALIGN;
  uint64_t size = (uint64_t)block_size;
  bool fits = false;

  if (size < (uint64_t)sizeof(void *))
  {
    size = (uint64_t)sizeof(void *);
  }
  size = ((size + align - 1U) / align) * align;
  if ((block_size != 0U) && (count != 0U) && rtosal_freertos_fits_ubase(count) &&
      (size <= (uint64_t)UINT32_MAX) &&
      (((size * (uint64_t)count) + extra) <= RTOSAL_FREERTOS_SIZE_LIMIT))
  {
    *stride = (uint32_t)size;
    *bytes = size * (uint64_t)count;
    fits = true;
  }

  return fits;
}

/* Lay a pool out in a checked buffer: every block on the free list, in order, and the
 * semaphore counting them. The pool, or NULL if FreeRTOS refuses. */
static rtosal_freertos_pool_t *rtosal_freertos_pool_init(rtosal_freertos_pool_t *pool,
                                                         uint8_t *buffer, uint32_t stride,
                                                         uint32_t count)
{
  rtosal_freertos_pool_t *made = NULL;
  void *next = NULL;
  uint8_t *block;
  uint32_t i;

  pool->base = buffer;
  pool->stride = stride;
  pool->count = count;
  for (i = count; i > 0U; i--) /* from the last: the list starts at the first block */
  {
    block = &buffer[(size_t)(i - 1U) * (size_t)stride];
    (void)memcpy(block, &next, sizeof(next));
    next = block;
  }
  pool->free = next;
  pool->sem = xSemaphoreCreateCountingStatic((UBaseType_t)count, (UBaseType_t)count,
                                             &pool->sem_buf);
  if (pool->sem != NULL)
  {
    made = pool;
  }

  return made;
}

/* End a pool's semaphore: false for NULL. */
static bool rtosal_freertos_pool_end(rtosal_freertos_pool_t *pool)
{
  bool done = false;

  if (pool != NULL)
  {
    vSemaphoreDelete(pool->sem);
    done = true;
  }

  return done;
}

#endif /* RTOSAL_FREERTOS_HAS_POOL_STATIC */

/* Whether block is one of the pool's blocks: inside the buffer, on a block boundary. */
static bool rtosal_freertos_pool_owns(const rtosal_freertos_pool_t *pool, const void *block)
{
  const uintptr_t base = (uintptr_t)pool->base;
  const uintptr_t at = (uintptr_t)block;
  bool owns = false;

  if ((block != NULL) && (at >= base))
  {
    owns = ((uint64_t)(at - base) < ((uint64_t)pool->stride * (uint64_t)pool->count)) &&
           (((at - base) % (uintptr_t)pool->stride) == 0U);
  }

  return owns;
}

/* Take the first free block (the caller has taken one from the semaphore, so there is one). */
static void *rtosal_freertos_pool_pop(rtosal_freertos_pool_t *pool)
{
  void *block = pool->free;

  (void)memcpy(&pool->free, block, sizeof(pool->free));
  return block;
}

/* Put a block back at the front of the free list. */
static void rtosal_freertos_pool_push(rtosal_freertos_pool_t *pool, void *block)
{
  (void)memcpy(block, &pool->free, sizeof(pool->free));
  pool->free = block;
}

#if RTOSAL_FREERTOS_HAS_POOL_STATIC
rtosal_freertos_pool_t *rtosal_freertos_pool_create_static(rtosal_freertos_pool_t *storage,
                                                           rtosal_freertos_pool_word_t *buffer,
                                                           uint32_t buffer_words,
                                                           uint32_t block_size, uint32_t count)
{
  rtosal_freertos_pool_t *pool = NULL;
  uint32_t stride = 0U;
  uint64_t bytes = 0U;

  if ((storage != NULL) && (buffer != NULL) &&
      (((uintptr_t)buffer % (uintptr_t)RTOSAL_FREERTOS_POOL_ALIGN) == 0U) &&
      rtosal_freertos_pool_shape(block_size, count, 0U, &stride, &bytes) &&
      (((uint64_t)buffer_words * (uint64_t)sizeof(rtosal_freertos_pool_word_t)) >= bytes))
  {
    pool = rtosal_freertos_pool_init(storage, (uint8_t *)(void *)buffer, stride, count);
  }

  return pool;
}

bool rtosal_freertos_pool_delete_static(rtosal_freertos_pool_t *pool)
{
  return rtosal_freertos_pool_end(pool);
}
#endif

#if RTOSAL_FREERTOS_HAS_POOL_HEAP

/* A heap pool is one block: the record, then the blocks from the first aligned address after
 * it (pvPortMalloc() aligns only to portBYTE_ALIGNMENT, so up to ALIGN - 1 bytes of pad). */
#define RTOSAL_FREERTOS_POOL_EXTRA                                                              \
  ((uint64_t)sizeof(rtosal_freertos_pool_t) + (uint64_t)RTOSAL_FREERTOS_POOL_ALIGN - 1U)

rtosal_freertos_pool_t *rtosal_freertos_pool_create_heap(uint32_t block_size, uint32_t count)
{
  rtosal_freertos_pool_t *pool = NULL;
  uint8_t *mem;
  uintptr_t first;
  uint32_t stride = 0U;
  uint64_t bytes = 0U;

  if (rtosal_freertos_pool_shape(block_size, count, RTOSAL_FREERTOS_POOL_EXTRA, &stride,
                                 &bytes))
  {
    mem = (uint8_t *)pvPortMalloc((size_t)(bytes + RTOSAL_FREERTOS_POOL_EXTRA));
    if (mem != NULL)
    {
      first = (uintptr_t)&mem[sizeof(rtosal_freertos_pool_t)];
      first = ((first + (uintptr_t)RTOSAL_FREERTOS_POOL_ALIGN - 1U) /
               (uintptr_t)RTOSAL_FREERTOS_POOL_ALIGN) *
              (uintptr_t)RTOSAL_FREERTOS_POOL_ALIGN;
      pool = rtosal_freertos_pool_init((rtosal_freertos_pool_t *)(void *)mem,
                                       &mem[first - (uintptr_t)mem], stride, count);
      if (pool == NULL)
      {
        vPortFree(mem);
      }
    }
  }

  return pool;
}

bool rtosal_freertos_pool_delete_heap(rtosal_freertos_pool_t *pool)
{
  bool done = rtosal_freertos_pool_end(pool);

  if (done)
  {
    vPortFree(pool); /* the record and the blocks, one block */
  }

  return done;
}

#endif /* RTOSAL_FREERTOS_HAS_POOL_HEAP */

void *rtosal_freertos_pool_alloc(rtosal_freertos_pool_t *pool, uint32_t ms)
{
  void *block = NULL;

  /* The semaphore counts the free blocks: a take reserves one, then the list gives it. */
  if ((pool != NULL) && rtosal_freertos_semaphore_take(pool->sem, ms))
  {
    RTOSAL_FREERTOS_LOCK();
    block = rtosal_freertos_pool_pop(pool);
    RTOSAL_FREERTOS_UNLOCK();
  }

  return block;
}

bool rtosal_freertos_pool_free(rtosal_freertos_pool_t *pool, void *block)
{
  bool done = false;

  if ((pool != NULL) && rtosal_freertos_pool_owns(pool, block))
  {
    RTOSAL_FREERTOS_LOCK();
    rtosal_freertos_pool_push(pool, block);
    RTOSAL_FREERTOS_UNLOCK();
    done = (xSemaphoreGive(pool->sem) == pdTRUE); /* false only for a double free */
  }

  return done;
}

uint32_t rtosal_freertos_pool_available(rtosal_freertos_pool_t *pool)
{
  uint32_t available = 0U;

  if (pool != NULL)
  {
    available = (uint32_t)uxSemaphoreGetCount(pool->sem);
  }

  return available;
}

void *rtosal_freertos_pool_alloc_from_isr(rtosal_freertos_pool_t *pool)
{
  BaseType_t woken = pdFALSE;
  UBaseType_t saved;
  void *block = NULL;

  if ((pool != NULL) && (xSemaphoreTakeFromISR(pool->sem, &woken) == pdTRUE))
  {
    RTOSAL_FREERTOS_ISR_LOCK(saved);
    block = rtosal_freertos_pool_pop(pool);
    RTOSAL_FREERTOS_ISR_UNLOCK(saved);
    RTOSAL_FREERTOS_YIELD_FROM_ISR(woken);
  }

  return block;
}

bool rtosal_freertos_pool_free_from_isr(rtosal_freertos_pool_t *pool, void *block)
{
  BaseType_t woken = pdFALSE;
  UBaseType_t saved;
  bool done = false;

  if ((pool != NULL) && rtosal_freertos_pool_owns(pool, block))
  {
    RTOSAL_FREERTOS_ISR_LOCK(saved);
    rtosal_freertos_pool_push(pool, block);
    RTOSAL_FREERTOS_ISR_UNLOCK(saved);
    done = (xSemaphoreGiveFromISR(pool->sem, &woken) == pdTRUE);
    RTOSAL_FREERTOS_YIELD_FROM_ISR(woken);
  }

  return done;
}

#endif /* RTOSAL_FREERTOS_HAS_POOL */
