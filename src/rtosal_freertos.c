/**
 * @file rtosal_freertos.c
 * @brief OpenRTOSAL on FreeRTOS (see rtosal_freertos.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_freertos.h"

/* The most bytes a queue or a heap thread may take: uint32_t, or size_t where that is
 * smaller. */
#if (SIZE_MAX < UINT32_MAX)
#define RTOSAL_FREERTOS_SIZE_LIMIT ((uint64_t)SIZE_MAX)
#else
#define RTOSAL_FREERTOS_SIZE_LIMIT ((uint64_t)UINT32_MAX)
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
    portYIELD_FROM_ISR(woken);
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
    portYIELD_FROM_ISR(woken);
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
    portYIELD_FROM_ISR(woken);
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
    portYIELD_FROM_ISR(woken);
  }
}

/* ---- The current task --------------------------------------------------------------------- */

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

/* ---- Threads ------------------------------------------------------------------------------ */

#if RTOSAL_FREERTOS_HAS_THREAD

/* The list of live threads: ESP-IDF's own FreeRTOS guards it with a spinlock of its own
 * (there vTaskSuspendAll() stops scheduling on one core only); elsewhere the kernel's
 * critical section, which on multi-core takes the kernel's locks. */
#if defined(ESP_PLATFORM) && !defined(CONFIG_FREERTOS_SMP)
static portMUX_TYPE s_list_mux = portMUX_INITIALIZER_UNLOCKED;
#define RTOSAL_FREERTOS_LIST_LOCK() taskENTER_CRITICAL(&s_list_mux)
#define RTOSAL_FREERTOS_LIST_UNLOCK() taskEXIT_CRITICAL(&s_list_mux)
#else
#define RTOSAL_FREERTOS_LIST_LOCK() taskENTER_CRITICAL()
#define RTOSAL_FREERTOS_LIST_UNLOCK() taskEXIT_CRITICAL()
#endif

/* Every thread OpenRTOSAL created and hasn't deleted, for self(). */
static rtosal_freertos_thread_t *s_live = NULL;

/* The FreeRTOS task of a thread: its control block is the record's first member. */
static TaskHandle_t rtosal_freertos_task(rtosal_freertos_thread_t *thread)
{
  return (TaskHandle_t)(void *)&thread->tcb;
}

/* Whether the scheduler has started (join, delete and set_priority refuse before). */
static bool rtosal_freertos_started(void)
{
  return xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED;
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
    RTOSAL_FREERTOS_LIST_LOCK();
    for (rec = s_live; (rec != NULL) && (self == NULL); rec = rec->next)
    {
      if (rtosal_freertos_task(rec) == task)
      {
        self = rec;
      }
    }
    RTOSAL_FREERTOS_LIST_UNLOCK();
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

/* What every create checks besides the memory: an entry, and a priority FreeRTOS takes
 * without its assert. */
static bool rtosal_freertos_thread_fits(rtosal_thread_fn_t entry, UBaseType_t priority)
{
  return (entry != NULL) && (priority < (UBaseType_t)configMAX_PRIORITIES);
}

/* Unlink a record from the live list: true if it was there. */
static bool rtosal_freertos_unlink(const rtosal_freertos_thread_t *thread)
{
  rtosal_freertos_thread_t **link = &s_live;
  bool found = false;

  RTOSAL_FREERTOS_LIST_LOCK();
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
  RTOSAL_FREERTOS_LIST_UNLOCK();

  return found;
}

/* Whether a record is in the live list (a thread created and not deleted). */
static bool rtosal_freertos_is_live(const rtosal_freertos_thread_t *thread)
{
  const rtosal_freertos_thread_t *rec;
  bool found = false;

  RTOSAL_FREERTOS_LIST_LOCK();
  for (rec = s_live; (rec != NULL) && !found; rec = rec->next)
  {
    found = (rec == thread);
  }
  RTOSAL_FREERTOS_LIST_UNLOCK();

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
    RTOSAL_FREERTOS_LIST_LOCK();
    thread->next = s_live;
    s_live = thread;
    RTOSAL_FREERTOS_LIST_UNLOCK();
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
