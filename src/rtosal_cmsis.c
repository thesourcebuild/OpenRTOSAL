/**
 * @file rtosal_cmsis.c
 * @brief OpenRTOSAL on CMSIS-RTOS2 (details: docs/cmsis.md).
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdlib.h>
#include <string.h>
#include "rtosal_cmsis.h"
#include "rtosal_time_math.h"

/* The longest finite wait and the longest timer period, in ticks. On Zephyr's layer with
 * 32-bit timeouts (CONFIG_TIMEOUT_64BIT=n) the kernel adds the ticks to its clock in 32 bits
 * and stores a signed delta, so a longer one wraps negative and never expires: INT32_MAX / 2. */
#if defined(__ZEPHYR__) && !defined(CONFIG_TIMEOUT_64BIT)
#define RTOSAL_CMSIS_MAX_WAIT_TICKS ((uint64_t)INT32_MAX / 2U)
#define RTOSAL_CMSIS_MAX_PERIOD_TICKS ((uint64_t)INT32_MAX / 2U)
#else
#define RTOSAL_CMSIS_MAX_WAIT_TICKS ((uint64_t)osWaitForever - 1U)
#define RTOSAL_CMSIS_MAX_PERIOD_TICKS ((uint64_t)UINT32_MAX)
#endif

/* Zephyr 4.5.1 has k_timer_cleanup(), which also waits for a handler running on another CPU. */
#if defined(__ZEPHYR__) && RTOSAL_CMSIS_HAS_TIMER
#if ZEPHYR_VERSION_CODE >= ZEPHYR_VERSION(4, 5, 1)
#define RTOSAL_CMSIS_TIMER_CLEANUP 1
#else
#define RTOSAL_CMSIS_TIMER_CLEANUP 0
#endif
#else
#define RTOSAL_CMSIS_TIMER_CLEANUP 0
#endif

/* The kernel's state. Zephyr's layer has no osKernelGetState(), and its kernel runs before
 * main(): there it is always running. */
static osKernelState_t kernel_state(void)
{
#if defined(__ZEPHYR__)
  return osKernelRunning;
#else
  return osKernelGetState();
#endif
}

/* ---- Timeouts ---- */

/* ms in kernel ticks, rounded up, at least one, at most RTOSAL_CMSIS_MAX_WAIT_TICKS. */
static uint32_t ms_to_ticks(uint32_t ms)
{
  uint64_t ticks = (((uint64_t)ms * (uint64_t)osKernelGetTickFreq()) + 999U) / 1000U;

  if (ticks == 0U)
  {
    ticks = 1U;
  }
  if (ticks > RTOSAL_CMSIS_MAX_WAIT_TICKS)
  {
    ticks = RTOSAL_CMSIS_MAX_WAIT_TICKS;
  }

  return (uint32_t)ticks;
}

/* A timeout argument in ticks: RTOSAL_NO_WAIT 0, RTOSAL_WAIT_FOREVER osWaitForever. */
static uint32_t timeout_ticks(uint32_t ms)
{
  uint32_t ticks;

  if (ms == RTOSAL_NO_WAIT)
  {
    ticks = 0U;
  }
  else if (ms == RTOSAL_WAIT_FOREVER)
  {
    ticks = osWaitForever;
  }
  else
  {
    ticks = ms_to_ticks(ms);
  }

  return ticks;
}

/* A finite thread-flag wait's ticks. Zephyr's layer floors that timeout to whole
 * milliseconds (below one it returns at once), so there @p ticks is rounded up to them. */
static uint32_t flag_wait_ticks(uint32_t ticks)
{
#if defined(__ZEPHYR__)
  uint64_t freq = (uint64_t)osKernelGetTickFreq();
  uint64_t up = ticks;

  if (freq != 0U)
  {
    up = (((((uint64_t)ticks * 1000U) + freq - 1U) / freq) * freq + 999U) / 1000U;
  }
  if (up > RTOSAL_CMSIS_MAX_WAIT_TICKS)
  {
    up = RTOSAL_CMSIS_MAX_WAIT_TICKS;
  }

  return (uint32_t)up;
#else
  return ticks;
#endif
}

/* Whether a forever wait that ended with @p status waits again: it ended early
 * (osErrorTimeout: a suspend or resume on RTX and CMSIS-FreeRTOS) and the kernel runs (RTX
 * returns osErrorTimeout at once when it can't block). Each retry blocks: nothing spins. */
static bool wait_again(uint32_t ticks, osStatus_t status)
{
  return (ticks == osWaitForever) && (status == osErrorTimeout) &&
         (kernel_state() == osKernelRunning);
}

/* ---- The hooks and the wait ---- */

bool rtosal_cmsis_lock(void *mutex, bool take)
{
  bool done;

  if (take)
  {
    done = rtosal_cmsis_mutex_lock((osMutexId_t)mutex, RTOSAL_WAIT_FOREVER);
  }
  else
  {
    done = rtosal_cmsis_mutex_unlock((osMutexId_t)mutex);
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
  uint32_t flags = osThreadFlagsWait(RTOSAL_CMSIS_WAKE_FLAG, osFlagsWaitAny,
                                     flag_wait_ticks(ms_to_ticks(ms)));

  /* An error (osFlagsErrorTimeout included) has the top bit set. */
  return (flags & osFlagsError) == 0U;
}

osThreadId_t rtosal_cmsis_wake_self(void)
{
  return osThreadGetId();
}

/* ---- Mutexes ---- */

static osMutexId_t mutex_new(void *cb_mem, uint32_t cb_size, uint32_t attr_bits)
{
  osMutexAttr_t attr;

  (void)memset(&attr, 0, sizeof(attr));
  attr.attr_bits = attr_bits;
  attr.cb_mem = cb_mem;
  attr.cb_size = cb_size;

  return osMutexNew(&attr);
}

static bool mutex_delete(osMutexId_t mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    done = (osMutexDelete(mutex) == osOK);
  }

  return done;
}

osMutexId_t rtosal_cmsis_mutex_create_static(void *cb_mem, uint32_t cb_size)
{
  osMutexId_t mutex = NULL;

  if (cb_mem != NULL)
  {
    mutex = mutex_new(cb_mem, cb_size, osMutexPrioInherit);
  }

  return mutex;
}

bool rtosal_cmsis_mutex_delete_static(osMutexId_t mutex)
{
  return mutex_delete(mutex);
}

osMutexId_t rtosal_cmsis_mutex_create_heap(void)
{
  return mutex_new(NULL, 0U, osMutexPrioInherit);
}

bool rtosal_cmsis_mutex_delete_heap(osMutexId_t mutex)
{
  return mutex_delete(mutex);
}

bool rtosal_cmsis_mutex_lock(osMutexId_t mutex, uint32_t ms)
{
  uint32_t ticks = timeout_ticks(ms);
  osStatus_t status = osErrorParameter;

  if (mutex != NULL)
  {
    do
    {
      status = osMutexAcquire(mutex, ticks);
    } while (wait_again(ticks, status));
  }

  return status == osOK;
}

bool rtosal_cmsis_mutex_unlock(osMutexId_t mutex)
{
  bool done = false;
  bool mine = true;

  if (mutex != NULL)
  {
#if !defined(__ZEPHYR__) && !defined(RTOSAL_CMSIS_RTX)
    /* CMSIS-FreeRTOS would assert on another thread's mutex: ask who holds it first. */
    osThreadId_t owner = osMutexGetOwner(mutex);

    mine = (owner == NULL) || (owner == osThreadGetId());
#endif
    if (mine)
    {
      done = (osMutexRelease(mutex) == osOK);
    }
  }

  return done;
}

osMutexId_t rtosal_cmsis_recursive_mutex_create_static(void *cb_mem, uint32_t cb_size)
{
  osMutexId_t mutex = NULL;

  if (cb_mem != NULL)
  {
    mutex = mutex_new(cb_mem, cb_size, osMutexRecursive | osMutexPrioInherit);
  }

  return mutex;
}

bool rtosal_cmsis_recursive_mutex_delete_static(osMutexId_t mutex)
{
  return mutex_delete(mutex);
}

osMutexId_t rtosal_cmsis_recursive_mutex_create_heap(void)
{
  return mutex_new(NULL, 0U, osMutexRecursive | osMutexPrioInherit);
}

bool rtosal_cmsis_recursive_mutex_delete_heap(osMutexId_t mutex)
{
  return mutex_delete(mutex);
}

bool rtosal_cmsis_recursive_mutex_lock(osMutexId_t mutex, uint32_t ms)
{
  return rtosal_cmsis_mutex_lock(mutex, ms);
}

bool rtosal_cmsis_recursive_mutex_unlock(osMutexId_t mutex)
{
  return rtosal_cmsis_mutex_unlock(mutex);
}

bool rtosal_cmsis_recursive_lock(void *mutex, bool take)
{
  return rtosal_cmsis_lock(mutex, take);
}

/* ---- Semaphores ---- */

static osSemaphoreId_t semaphore_new(void *cb_mem, uint32_t cb_size, uint32_t max,
                                     uint32_t initial)
{
  osSemaphoreAttr_t attr;
  osSemaphoreId_t sem = NULL;

  if ((max != 0U) && (initial <= max))
  {
    if (cb_mem != NULL)
    {
      (void)memset(&attr, 0, sizeof(attr));
      attr.cb_mem = cb_mem;
      attr.cb_size = cb_size;
      sem = osSemaphoreNew(max, initial, &attr);
    }
    else
    {
      sem = osSemaphoreNew(max, initial, NULL);
    }
  }

  return sem;
}

static bool semaphore_delete(osSemaphoreId_t sem)
{
  bool done = false;

  if (sem != NULL)
  {
    done = (osSemaphoreDelete(sem) == osOK);
  }

  return done;
}

osSemaphoreId_t rtosal_cmsis_semaphore_create_static(void *cb_mem, uint32_t cb_size,
                                                     uint32_t max, uint32_t initial)
{
  osSemaphoreId_t sem = NULL;

  if (cb_mem != NULL)
  {
    sem = semaphore_new(cb_mem, cb_size, max, initial);
  }

  return sem;
}

bool rtosal_cmsis_semaphore_delete_static(osSemaphoreId_t sem)
{
  return semaphore_delete(sem);
}

osSemaphoreId_t rtosal_cmsis_semaphore_create_heap(uint32_t max, uint32_t initial)
{
  return semaphore_new(NULL, 0U, max, initial);
}

bool rtosal_cmsis_semaphore_delete_heap(osSemaphoreId_t sem)
{
  return semaphore_delete(sem);
}

bool rtosal_cmsis_semaphore_give(osSemaphoreId_t sem)
{
  bool done = false;

  if (sem != NULL)
  {
    done = (osSemaphoreRelease(sem) == osOK);
  }

  return done;
}

bool rtosal_cmsis_semaphore_give_from_isr(osSemaphoreId_t sem)
{
  /* osSemaphoreRelease() is allowed from an interrupt. */
  return rtosal_cmsis_semaphore_give(sem);
}

bool rtosal_cmsis_semaphore_take(osSemaphoreId_t sem, uint32_t ms)
{
  uint32_t ticks = timeout_ticks(ms);
  osStatus_t status = osErrorParameter;

  if (sem != NULL)
  {
    do
    {
      status = osSemaphoreAcquire(sem, ticks);
    } while (wait_again(ticks, status));
  }

  return status == osOK;
}

uint32_t rtosal_cmsis_semaphore_count(osSemaphoreId_t sem)
{
  uint32_t count = 0U;

  if (sem != NULL)
  {
    count = osSemaphoreGetCount(sem);
  }

  return count;
}

/* ---- Queues ---- */

static bool queue_delete(osMessageQueueId_t queue)
{
  bool done = false;

  if (queue != NULL)
  {
    done = (osMessageQueueDelete(queue) == osOK);
  }

  return done;
}

osMessageQueueId_t rtosal_cmsis_queue_create_static(void *cb_mem, uint32_t cb_size,
                                                    void *mq_mem, uint32_t mq_size,
                                                    uint32_t item_size, uint32_t length)
{
  osMessageQueueAttr_t attr;
  osMessageQueueId_t queue = NULL;
  /* The layers compare mq_size with a 32-bit product that can wrap: check it here first. */
  bool fits = ((uint64_t)item_size * (uint64_t)length) <= (uint64_t)mq_size;

#if defined(RTOSAL_CMSIS_RTX)
  /* RTX's own layout, both arguments 64-bit (the macro adds to msg_size, then multiplies). */
  fits = fits && (osRtxMessageQueueMemSize((uint64_t)length, (uint64_t)item_size) <=
                  (uint64_t)mq_size);
#endif

  if ((cb_mem != NULL) && (mq_mem != NULL) && (item_size != 0U) && (length != 0U) && fits)
  {
    (void)memset(&attr, 0, sizeof(attr));
    attr.cb_mem = cb_mem;
    attr.cb_size = cb_size;
    attr.mq_mem = mq_mem;
    attr.mq_size = mq_size;
    queue = osMessageQueueNew(length, item_size, &attr);
  }

  return queue;
}

bool rtosal_cmsis_queue_delete_static(osMessageQueueId_t queue)
{
  return queue_delete(queue);
}

osMessageQueueId_t rtosal_cmsis_queue_create_heap(uint32_t item_size, uint32_t length)
{
  osMessageQueueId_t queue = NULL;
  uint64_t bytes = (uint64_t)item_size * (uint64_t)length;
  bool fits = bytes <= (uint64_t)UINT32_MAX;

#if defined(RTOSAL_CMSIS_RTX)
  /* RTX rounds each item up and adds a header, then multiplies in 32 bits. */
  fits = fits && (osRtxMessageQueueMemSize((uint64_t)length, (uint64_t)item_size) <=
                  (uint64_t)UINT32_MAX);
#endif
#if defined(__ZEPHYR__)
  /* Zephyr's layer asserts on a heap queue above its dynamic maximum. */
  fits = fits && (bytes <= (uint64_t)CONFIG_CMSIS_V2_MSGQ_MAX_DYNAMIC_SIZE);
#endif

  if ((item_size != 0U) && (length != 0U) && fits)
  {
    /* A NULL attribute block: the only heap form every layer accepts. */
    queue = osMessageQueueNew(length, item_size, NULL);
  }

  return queue;
}

bool rtosal_cmsis_queue_delete_heap(osMessageQueueId_t queue)
{
  return queue_delete(queue);
}

bool rtosal_cmsis_queue_send(osMessageQueueId_t queue, const void *item, uint32_t ms)
{
  uint32_t ticks = timeout_ticks(ms);
  osStatus_t status = osErrorParameter;

  if ((queue != NULL) && (item != NULL))
  {
    do
    {
      status = osMessageQueuePut(queue, item, 0U, ticks);
    } while (wait_again(ticks, status));
  }

  return status == osOK;
}

bool rtosal_cmsis_queue_send_from_isr(osMessageQueueId_t queue, const void *item)
{
  /* osMessageQueuePut() with timeout 0 is allowed from an interrupt. */
  return rtosal_cmsis_queue_send(queue, item, RTOSAL_NO_WAIT);
}

bool rtosal_cmsis_queue_receive(osMessageQueueId_t queue, void *item, uint32_t ms)
{
  uint32_t ticks = timeout_ticks(ms);
  osStatus_t status = osErrorParameter;

  if ((queue != NULL) && (item != NULL))
  {
    do
    {
      status = osMessageQueueGet(queue, item, NULL, ticks);
    } while (wait_again(ticks, status));
  }

  return status == osOK;
}

uint32_t rtosal_cmsis_queue_count(osMessageQueueId_t queue)
{
  uint32_t count = 0U;

  if (queue != NULL)
  {
    count = osMessageQueueGetCount(queue);
  }

  return count;
}

bool rtosal_cmsis_queue_reset(osMessageQueueId_t queue)
{
  bool done = false;

  if (queue != NULL)
  {
    done = (osMessageQueueReset(queue) == osOK);
  }

  return done;
}

void rtosal_cmsis_queue_wake(void *arg)
{
  const rtosal_cmsis_queue_wake_t *wake = (const rtosal_cmsis_queue_wake_t *)arg;

  if ((wake != NULL) && (wake->queue != NULL) && (wake->item != NULL))
  {
    (void)osMessageQueuePut(wake->queue, wake->item, 0U, 0U);
  }
}

/* ---- Threads ---- */

/* Whether a thread may be created now: with the kernel running, or initialized and not
 * yet started (where nothing else runs). */
static bool create_allowed(void)
{
  osKernelState_t state = kernel_state();

  return (state == osKernelRunning) || (state == osKernelReady);
}

/* The checks every create makes before touching the RTOS. */
static bool thread_args_ok(rtosal_thread_fn_t entry, osPriority_t priority)
{
  return (entry != NULL) && (priority > osPriorityIdle) && (priority < osPriorityISR) &&
         create_allowed();
}

/* A heap stack: 0 is the layer's default; on Zephyr's layer at most the size it gives every
 * heap thread (it ignores the one asked for); elsewhere a multiple of 8 bytes. */
static bool heap_stack_ok(uint32_t stack_bytes)
{
#if defined(__ZEPHYR__)
  return stack_bytes <= (uint32_t)CONFIG_CMSIS_V2_THREAD_DYNAMIC_STACK_SIZE;
#else
  return (stack_bytes & 7U) == 0U;
#endif
}

/* Threads nobody joins: osThreadNew() alone, detached, with no record (so no malloc(), and
 * self() finds nothing for them). Also with RTOSAL_CMSIS_NO_THREADS. */
bool rtosal_cmsis_thread_create_detached(uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                         void *arg, osPriority_t priority, const char *name)
{
  osThreadAttr_t attr;
  bool started = false;

  if (heap_stack_ok(stack_bytes) && thread_args_ok(entry, priority))
  {
    (void)memset(&attr, 0, sizeof(attr));
    attr.name = name;
    attr.attr_bits = osThreadDetached;
    attr.stack_size = stack_bytes;
    attr.priority = priority;
    started = (osThreadNew(entry, arg, &attr) != NULL);
  }

  return started;
}

#if RTOSAL_CMSIS_HAS_THREAD

/* What a caller of the list lock accepts when the kernel isn't simply running. */
typedef enum
{
  RTOSAL_LIST_RUNNING, /* only a running kernel (join, delete, set_priority, self) */
  RTOSAL_LIST_CREATE,  /* also before the start, unlocked (create) */
  RTOSAL_LIST_ANY      /* anything, unlocked where it can't lock (the record's own upkeep) */
} rtosal_list_mode_t;

typedef enum
{
  RTOSAL_LIST_REFUSED,
  RTOSAL_LIST_LOCKED,
  RTOSAL_LIST_UNLOCKED
} rtosal_list_state_t;

/* The live records: every thread OpenRTOSAL created and hasn't deleted. */
static rtosal_cmsis_thread_t *s_live = NULL;

/* Lock the list with osKernelLock(), only while the kernel runs: locking a locked
 * CMSIS-FreeRTOS kernel nests vTaskSuspendAll() in a way osKernelRestoreLock() doesn't undo,
 * and before the start nothing else runs, so no lock is needed. */
static rtosal_list_state_t list_lock(rtosal_list_mode_t mode, int32_t *prev)
{
  rtosal_list_state_t result = RTOSAL_LIST_REFUSED;
  osKernelState_t state = kernel_state();

  if (state == osKernelRunning)
  {
    *prev = osKernelLock();
    if (*prev >= 0)
    {
      result = RTOSAL_LIST_LOCKED;
    }
    else if (mode == RTOSAL_LIST_ANY)
    {
      result = RTOSAL_LIST_UNLOCKED;
    }
    else
    {
      /* refused: osErrorSafetyClass on RTX, osErrorISR on Zephyr's layer */
    }
  }
  else if ((mode == RTOSAL_LIST_ANY) ||
           ((mode == RTOSAL_LIST_CREATE) && (state == osKernelReady)))
  {
    result = RTOSAL_LIST_UNLOCKED;
  }
  else
  {
    /* refused: not initialized, locked, suspended or an error */
  }

  return result;
}

static void list_unlock(rtosal_list_state_t state, int32_t prev)
{
  if (state == RTOSAL_LIST_LOCKED)
  {
    /* Restore, never unlock: that would drop a caller's own lock. */
    (void)osKernelRestoreLock(prev);
  }
}

static void list_link(rtosal_cmsis_thread_t *rec)
{
  rec->next = s_live;
  s_live = rec;
}

/* Remove @p rec from the list: true if it was there. */
static bool list_unlink(const rtosal_cmsis_thread_t *rec)
{
  rtosal_cmsis_thread_t **link = &s_live;
  bool found = false;

  while ((*link != NULL) && !found)
  {
    if (*link == rec)
    {
      *link = rec->next;
      found = true;
    }
    else
    {
      link = &(*link)->next;
    }
  }

  return found;
}

/* @p rec's id, read under the list lock: false when @p mode refuses the kernel's state. */
static bool record_id(const rtosal_cmsis_thread_t *rec, rtosal_list_mode_t mode,
                      osThreadId_t *id)
{
  int32_t prev = 0;
  rtosal_list_state_t state = list_lock(mode, &prev);
  bool ok = (state != RTOSAL_LIST_REFUSED);

  if (ok)
  {
    *id = rec->id;
    list_unlock(state, prev);
  }

  return ok;
}

/* Every thread starts here: it stores its id, runs the entry, signals its joiners and parks
 * (returning would end a CMSIS-FreeRTOS task with a fault). */
static void thread_trampoline(void *argument)
{
  rtosal_cmsis_thread_t *rec = (rtosal_cmsis_thread_t *)argument;
  int32_t prev = 0;
  /* A running thread on one core never sees the kernel locked; if osKernelLock() still
   * refuses (RTX_SAFETY_CLASS), the id is stored unlocked: the creator stores the same. */
  rtosal_list_state_t state = list_lock(RTOSAL_LIST_ANY, &prev);

  rec->id = osThreadGetId();
  list_unlock(state, prev);

  rec->entry(rec->arg);

  (void)osSemaphoreRelease(rec->done);
  for (;;)
  {
    /* A loop: a resume of the ended thread must not let it run on. */
    (void)osThreadSuspend(osThreadGetId());
  }
}

/* Start a thread on @p rec: its done semaphore, then the record into the live list (with
 * id NULL, so self() never matches it half-made), then osThreadNew() with the lock released
 * (holding it across would make RTX delay a more urgent new thread to the next tick), then
 * the id, or the record out of the list again. */
static rtosal_cmsis_thread_t *thread_start(rtosal_cmsis_thread_t *rec,
                                           const osThreadAttr_t *attr,
                                           const osSemaphoreAttr_t *sem_attr,
                                           rtosal_thread_fn_t entry, void *arg)
{
  rtosal_cmsis_thread_t *made = NULL;
  osThreadId_t id;
  int32_t prev = 0;
  rtosal_list_state_t state;

  rec->id = NULL;
  rec->entry = entry;
  rec->arg = arg;
  rec->next = NULL;
  rec->done = osSemaphoreNew(1U, 0U, sem_attr);
  if (rec->done != NULL)
  {
    state = list_lock(RTOSAL_LIST_CREATE, &prev);
    if (state != RTOSAL_LIST_REFUSED)
    {
      list_link(rec);
      list_unlock(state, prev);

      id = osThreadNew(thread_trampoline, rec, attr);

      state = list_lock(RTOSAL_LIST_ANY, &prev);
      if (id != NULL)
      {
        rec->id = id;
        made = rec;
      }
      else
      {
        (void)list_unlink(rec);
      }
      list_unlock(state, prev);
    }
    if (made == NULL)
    {
      (void)osSemaphoreDelete(rec->done);
    }
  }

  return made;
}

/* Delete: refused before the kernel runs or with it locked, and from the thread itself.
 * The record leaves the list before osThreadTerminate() (RTX and CMSIS-FreeRTOS free a
 * heap thread's control block inside it, which a new thread may get); it comes back only
 * if this call took it out and the terminate failed. */
static bool thread_delete(rtosal_cmsis_thread_t *rec, bool heap)
{
  bool done = false;
  bool unlinked = false;
  osThreadId_t id = NULL;
  int32_t prev = 0;
  rtosal_list_state_t state;

  if (rec != NULL)
  {
    state = list_lock(RTOSAL_LIST_RUNNING, &prev);
    if (state != RTOSAL_LIST_REFUSED)
    {
      id = rec->id;
      if ((id == NULL) || (id != osThreadGetId()))
      {
        unlinked = list_unlink(rec);
      }
      list_unlock(state, prev);
    }
  }

  if (unlinked)
  {
    if (osThreadTerminate(id) == osOK)
    {
      /* Done, whatever the semaphore's delete says (a failure only leaks it). */
      (void)osSemaphoreDelete(rec->done);
      if (heap)
      {
        free(rec);
      }
      done = true;
    }
    else
    {
      state = list_lock(RTOSAL_LIST_ANY, &prev);
      list_link(rec);
      list_unlock(state, prev);
    }
  }

  return done;
}

#if RTOSAL_CMSIS_HAS_THREAD_STATIC

#if defined(__ZEPHYR__)
#define RTOSAL_CMSIS_THREAD_CB_BYTES ((uint32_t)sizeof(struct cmsis_rtos_thread_cb))
#define RTOSAL_CMSIS_SEMAPHORE_CB_BYTES ((uint32_t)sizeof(struct cmsis_rtos_semaphore_cb))
#elif defined(RTOSAL_CMSIS_RTX)
#define RTOSAL_CMSIS_THREAD_CB_BYTES ((uint32_t)osRtxThreadCbSize)
#define RTOSAL_CMSIS_SEMAPHORE_CB_BYTES ((uint32_t)osRtxSemaphoreCbSize)
#else
/* Exactly the sizes given, never the arrays' rounded-up size: RTX wants an exact match. */
#define RTOSAL_CMSIS_THREAD_CB_BYTES ((uint32_t)(RTOSAL_CMSIS_THREAD_CB_SIZE))
#define RTOSAL_CMSIS_SEMAPHORE_CB_BYTES ((uint32_t)(RTOSAL_CMSIS_SEMAPHORE_CB_SIZE))
#endif

/* A static stack: not empty; on Zephyr's layer at most its maximum (it asserts); elsewhere
 * 8-byte aligned and a multiple of 8 bytes (RTX refuses anything else). */
static bool static_stack_ok(const uint64_t *stack, uint32_t stack_bytes)
{
  bool ok = (stack != NULL) && (stack_bytes != 0U);

#if defined(__ZEPHYR__)
  ok = ok && (stack_bytes <= (uint32_t)CONFIG_CMSIS_V2_THREAD_MAX_STACK_SIZE);
#else
  ok = ok && (((uintptr_t)stack & 7U) == 0U) && ((stack_bytes & 7U) == 0U);
#endif

  return ok;
}

rtosal_cmsis_thread_t *rtosal_cmsis_thread_create_static(rtosal_cmsis_thread_storage_t *storage,
                                                         uint64_t *stack, uint32_t stack_bytes,
                                                         rtosal_thread_fn_t entry, void *arg,
                                                         osPriority_t priority,
                                                         const char *name)
{
  osThreadAttr_t attr;
  osSemaphoreAttr_t sem_attr;
  rtosal_cmsis_thread_t *made = NULL;

  if ((storage != NULL) && static_stack_ok(stack, stack_bytes) &&
      thread_args_ok(entry, priority))
  {
    (void)memset(&attr, 0, sizeof(attr));
    attr.name = name;
    attr.attr_bits = osThreadDetached;
    attr.cb_mem = &storage->thread_cb;
    attr.cb_size = RTOSAL_CMSIS_THREAD_CB_BYTES;
    attr.stack_mem = stack;
    attr.stack_size = stack_bytes;
    attr.priority = priority;
    (void)memset(&sem_attr, 0, sizeof(sem_attr));
    sem_attr.cb_mem = &storage->semaphore_cb;
    sem_attr.cb_size = RTOSAL_CMSIS_SEMAPHORE_CB_BYTES;
    made = thread_start(&storage->head, &attr, &sem_attr, entry, arg);
  }

  return made;
}

bool rtosal_cmsis_thread_delete_static(rtosal_cmsis_thread_t *thread)
{
  return thread_delete(thread, false);
}

#endif /* RTOSAL_CMSIS_HAS_THREAD_STATIC */

rtosal_cmsis_thread_t *rtosal_cmsis_thread_create_heap(uint32_t stack_bytes,
                                                       rtosal_thread_fn_t entry, void *arg,
                                                       osPriority_t priority,
                                                       const char *name)
{
  osThreadAttr_t attr;
  rtosal_cmsis_thread_t *rec;
  rtosal_cmsis_thread_t *made = NULL;

  if (heap_stack_ok(stack_bytes) && thread_args_ok(entry, priority))
  {
    rec = (rtosal_cmsis_thread_t *)malloc(sizeof(*rec));
    if (rec != NULL)
    {
      (void)memset(&attr, 0, sizeof(attr));
      attr.name = name;
      attr.attr_bits = osThreadDetached;
      attr.stack_size = stack_bytes;
      attr.priority = priority;
      made = thread_start(rec, &attr, NULL, entry, arg);
      if (made == NULL)
      {
        free(rec);
      }
    }
  }

  return made;
}

bool rtosal_cmsis_thread_delete_heap(rtosal_cmsis_thread_t *thread)
{
  return thread_delete(thread, true);
}

bool rtosal_cmsis_thread_join(rtosal_cmsis_thread_t *thread)
{
  bool done = false;
  osThreadId_t id = NULL;
  osStatus_t status;

  /* Refused before the kernel runs or with it locked, and for the caller itself. */
  if ((thread != NULL) && record_id(thread, RTOSAL_LIST_RUNNING, &id) &&
      ((id == NULL) || (id != osThreadGetId())))
  {
    do
    {
      status = osSemaphoreAcquire(thread->done, osWaitForever);
    } while (wait_again(osWaitForever, status));

    /* Released again, so every joiner, now and later, returns. */
    done = (status == osOK) && (osSemaphoreRelease(thread->done) == osOK);
  }

  return done;
}

rtosal_cmsis_thread_t *rtosal_cmsis_thread_self(void)
{
  rtosal_cmsis_thread_t *found = NULL;
  rtosal_cmsis_thread_t *rec;
  osThreadId_t current = osThreadGetId();
  int32_t prev = 0;
  rtosal_list_state_t state;

  /* NULL in a thread the layer didn't create (Zephyr's); records still being made have
   * id NULL, so they never match. */
  if (current != NULL)
  {
    state = list_lock(RTOSAL_LIST_RUNNING, &prev);
    if (state != RTOSAL_LIST_REFUSED)
    {
      for (rec = s_live; (rec != NULL) && (found == NULL); rec = rec->next)
      {
        if (rec->id == current)
        {
          found = rec;
        }
      }
      list_unlock(state, prev);
    }
  }

  return found;
}

bool rtosal_cmsis_thread_set_priority(rtosal_cmsis_thread_t *thread, osPriority_t priority)
{
  bool done = false;
  osThreadId_t id = NULL;

  if ((thread != NULL) && (priority > osPriorityIdle) && (priority < osPriorityISR) &&
      record_id(thread, RTOSAL_LIST_RUNNING, &id))
  {
    done = (osThreadSetPriority(id, priority) == osOK);
  }

  return done;
}

bool rtosal_cmsis_thread_suspend(rtosal_cmsis_thread_t *thread)
{
  bool done = false;
  osThreadId_t id = NULL;

  if ((thread != NULL) && record_id(thread, RTOSAL_LIST_ANY, &id))
  {
    done = (osThreadSuspend(id) == osOK);
  }

  return done;
}

bool rtosal_cmsis_thread_resume(rtosal_cmsis_thread_t *thread)
{
  bool done = false;
  osThreadId_t id = NULL;

  if ((thread != NULL) && record_id(thread, RTOSAL_LIST_ANY, &id))
  {
    done = (osThreadResume(id) == osOK);
  }

  return done;
}

#endif /* RTOSAL_CMSIS_HAS_THREAD */

/* ---- Flag waits (event flags and thread flags) ---- */

#if RTOSAL_CMSIS_HAS_EVENT_FLAGS || RTOSAL_CMSIS_HAS_THREAD_FLAGS

/* Whether @p bits are usable: not 0 and inside @p usable. */
static bool flag_bits_ok(uint32_t bits, uint32_t usable)
{
  return (bits != 0U) && ((bits & ~usable) == 0U);
}

/* Whether @p mode has only RTOSAL_FLAGS_ALL and RTOSAL_FLAGS_CLEAR. */
static bool flag_mode_ok(uint32_t mode)
{
  return (mode & ~(RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR)) == 0U;
}

/* The layer's options for @p mode; @p clear false always adds osFlagsNoClear. */
static uint32_t flag_options(uint32_t mode, bool clear)
{
  uint32_t options = osFlagsWaitAny;

  if ((mode & RTOSAL_FLAGS_ALL) != 0U)
  {
    options = osFlagsWaitAll;
  }
  if (!clear)
  {
    options |= osFlagsNoClear;
  }

  return options;
}

#endif /* RTOSAL_CMSIS_HAS_EVENT_FLAGS || RTOSAL_CMSIS_HAS_THREAD_FLAGS */

/* ---- Time ---- */

uint32_t rtosal_cmsis_time_ms(void)
{
#if defined(__ZEPHYR__)
  return k_uptime_get_32();
#else
  uint32_t ticks = osKernelGetTickCount();
  uint32_t freq = osKernelGetTickFreq();
  uint32_t ms;

  if ((freq != 0U) && ((1000U % freq) == 0U))
  {
    /* Exact modulo 2^32: the product wraps with the tick count. */
    ms = ticks * (1000U / freq);
  }
  else
  {
    /* Other rates: exact until the 32-bit tick count wraps, then it jumps. */
    ms = (uint32_t)rtosal_ticks_to_ms64(ticks, freq);
  }

  return ms;
#endif
}

uint32_t rtosal_cmsis_time_ms_from_isr(void)
{
  /* osKernelGetTickCount() and k_uptime_get_32() may run in an interrupt. */
  return rtosal_cmsis_time_ms();
}

#if RTOSAL_CMSIS_HAS_TIME_MS64
uint64_t rtosal_cmsis_time_ms64(void)
{
  return (uint64_t)k_uptime_get();
}
#endif

/* ---- Event flags ---- */

#if RTOSAL_CMSIS_HAS_EVENT_FLAGS

/* As wait_again(), for an event-flag wait's result: osFlagsErrorTimeout. */
static bool flags_wait_again(uint32_t ticks, uint32_t result)
{
  return (ticks == osWaitForever) && (result == osFlagsErrorTimeout) &&
         (kernel_state() == osKernelRunning);
}

static bool event_flags_delete(osEventFlagsId_t flags)
{
  bool done = false;

  if (flags != NULL)
  {
    done = (osEventFlagsDelete(flags) == osOK);
  }

  return done;
}

osEventFlagsId_t rtosal_cmsis_event_flags_create_static(void *cb_mem, uint32_t cb_size)
{
  osEventFlagsAttr_t attr;
  osEventFlagsId_t flags = NULL;

  if (cb_mem != NULL)
  {
    (void)memset(&attr, 0, sizeof(attr));
    attr.cb_mem = cb_mem;
    attr.cb_size = cb_size;
    flags = osEventFlagsNew(&attr);
  }

  return flags;
}

bool rtosal_cmsis_event_flags_delete_static(osEventFlagsId_t flags)
{
  return event_flags_delete(flags);
}

osEventFlagsId_t rtosal_cmsis_event_flags_create_heap(void)
{
  return osEventFlagsNew(NULL);
}

bool rtosal_cmsis_event_flags_delete_heap(osEventFlagsId_t flags)
{
  return event_flags_delete(flags);
}

bool rtosal_cmsis_event_flags_set(osEventFlagsId_t flags, uint32_t bits)
{
  bool done = false;

  if ((flags != NULL) && flag_bits_ok(bits, RTOSAL_CMSIS_EVENT_FLAGS_BITS))
  {
    done = ((osEventFlagsSet(flags, bits) & osFlagsError) == 0U);
  }

  return done;
}

bool rtosal_cmsis_event_flags_set_from_isr(osEventFlagsId_t flags, uint32_t bits)
{
  /* osEventFlagsSet() may run in an interrupt (CMSIS-FreeRTOS: deferred, and only with
   * configUSE_OS2_EVENTFLAGS_FROM_ISR). */
  return rtosal_cmsis_event_flags_set(flags, bits);
}

bool rtosal_cmsis_event_flags_clear(osEventFlagsId_t flags, uint32_t bits)
{
  bool done = false;

  if ((flags != NULL) && flag_bits_ok(bits, RTOSAL_CMSIS_EVENT_FLAGS_BITS))
  {
    done = ((osEventFlagsClear(flags, bits) & osFlagsError) == 0U);
  }

  return done;
}

uint32_t rtosal_cmsis_event_flags_get(osEventFlagsId_t flags)
{
  uint32_t value = 0U;

  if (flags != NULL)
  {
    value = osEventFlagsGet(flags) & RTOSAL_CMSIS_EVENT_FLAGS_BITS;
  }

  return value;
}

bool rtosal_cmsis_event_flags_wait(osEventFlagsId_t flags, uint32_t bits, uint32_t mode,
                                   uint32_t ms, uint32_t *got)
{
  uint32_t ticks = timeout_ticks(ms);
  uint32_t result = osFlagsErrorParameter;
  bool done = false;

  if ((flags != NULL) && flag_bits_ok(bits, RTOSAL_CMSIS_EVENT_FLAGS_BITS) &&
      flag_mode_ok(mode))
  {
    do
    {
      result = osEventFlagsWait(flags, bits,
                                flag_options(mode, (mode & RTOSAL_FLAGS_CLEAR) != 0U), ticks);
    } while (flags_wait_again(ticks, result));
    done = ((result & osFlagsError) == 0U);
  }
  if (got != NULL)
  {
    *got = done ? (result & bits) : 0U;
  }

  return done;
}

#endif /* RTOSAL_CMSIS_HAS_EVENT_FLAGS */

/* ---- Thread flags ---- */

#if RTOSAL_CMSIS_HAS_THREAD_FLAGS

/* The ticks the next pass of a thread-flag wait may block: false when none are left
 * (RTOSAL_NO_WAIT, or a finite wait whose time has run out since @p start). */
static bool flag_pass_ticks(uint32_t ticks, uint32_t start, uint32_t *pass)
{
  bool left = false;
  uint32_t elapsed;

  if (ticks == osWaitForever)
  {
    *pass = osWaitForever;
    left = true;
  }
  else if (ticks != 0U)
  {
    elapsed = osKernelGetTickCount() - start;
    if (elapsed < ticks)
    {
      *pass = flag_wait_ticks(ticks - elapsed);
      left = true;
    }
  }
  else
  {
    /* RTOSAL_NO_WAIT: the check already made was the only one. */
  }

  return left;
}

/* Whether @p value meets the wait for @p bits in @p mode. */
static bool flags_met(uint32_t value, uint32_t bits, uint32_t mode)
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

bool rtosal_cmsis_thread_flags_set(rtosal_cmsis_thread_t *thread, uint32_t bits)
{
  bool done = false;
  osThreadId_t id = NULL;

  if ((thread != NULL) && flag_bits_ok(bits, RTOSAL_CMSIS_THREAD_FLAGS_BITS) &&
      record_id(thread, RTOSAL_LIST_ANY, &id) && (id != NULL))
  {
    done = ((osThreadFlagsSet(id, bits) & osFlagsError) == 0U);
  }

  return done;
}

bool rtosal_cmsis_thread_flags_set_from_isr(rtosal_cmsis_thread_t *thread, uint32_t bits)
{
  bool done = false;
  osThreadId_t id;

  /* The list lock can't be taken here: the id is read as it is (NULL while the thread is
   * still being created). */
  if ((thread != NULL) && flag_bits_ok(bits, RTOSAL_CMSIS_THREAD_FLAGS_BITS))
  {
    id = thread->id;
    if (id != NULL)
    {
      done = ((osThreadFlagsSet(id, bits) & osFlagsError) == 0U);
    }
  }

  return done;
}

/* The adapter's own check is the only way to success: osThreadFlagsWait() never clears
 * (CMSIS-FreeRTOS loses bits it cleared when the wait then fails) and only blocks until
 * the next look. Bit 31 of a raw get or clear result is an error, tested before masking. */
bool rtosal_cmsis_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms, uint32_t *got)
{
  uint32_t ticks = timeout_ticks(ms);
  uint32_t start = 0U;
  uint32_t pass = 0U;
  uint32_t raw;
  uint32_t value = 0U;
  bool done = false;
  bool again = flag_bits_ok(bits, RTOSAL_CMSIS_THREAD_FLAGS_BITS) && flag_mode_ok(mode) &&
               (rtosal_cmsis_thread_self() != NULL);

  if (again && (ticks != 0U) && (ticks != osWaitForever))
  {
    start = osKernelGetTickCount();
  }
  while (again)
  {
    again = false;
    raw = osThreadFlagsGet();
    if ((raw & osFlagsError) != 0U)
    {
      /* an error (e.g. osErrorISR): false */
    }
    else if (flags_met(raw & RTOSAL_CMSIS_THREAD_FLAGS_BITS, bits, mode))
    {
      if ((mode & RTOSAL_FLAGS_CLEAR) != 0U)
      {
        /* Only the owner clears, so the bits are still there: take them atomically. */
        raw = osThreadFlagsClear(bits);
      }
      done = ((raw & osFlagsError) == 0U);
      value = raw & bits;
    }
    else if (flag_pass_ticks(ticks, start, &pass))
    {
      raw = osThreadFlagsWait(bits, flag_options(mode, false), pass);
      /* Look again after flags or a timeout while the kernel runs; anything else (an
       * immediate error, a locked kernel) would only spin. */
      again = (((raw & osFlagsError) == 0U) || (raw == osFlagsErrorTimeout)) &&
              (kernel_state() == osKernelRunning);
    }
    else
    {
      /* no time left: false */
    }
  }
  if (got != NULL)
  {
    *got = done ? value : 0U;
  }

  return done;
}

bool rtosal_cmsis_thread_flags_clear(uint32_t bits)
{
  bool done = false;

  if (flag_bits_ok(bits, RTOSAL_CMSIS_THREAD_FLAGS_BITS) &&
      (rtosal_cmsis_thread_self() != NULL))
  {
    done = ((osThreadFlagsClear(bits) & osFlagsError) == 0U);
  }

  return done;
}

uint32_t rtosal_cmsis_thread_flags_get(void)
{
  uint32_t value = 0U;
  uint32_t raw;

  if (rtosal_cmsis_thread_self() != NULL)
  {
    raw = osThreadFlagsGet();
    if ((raw & osFlagsError) == 0U)
    {
      value = raw & RTOSAL_CMSIS_THREAD_FLAGS_BITS;
    }
  }

  return value;
}

#endif /* RTOSAL_CMSIS_HAS_THREAD_FLAGS */

/* ---- Timers ---- */

#if RTOSAL_CMSIS_HAS_TIMER

/* A timer's state; no callback touches it (the caller serialises the calls on one timer). */
#define RTOSAL_TIMER_STOPPED 0U
#define RTOSAL_TIMER_RUNNING 1U
#define RTOSAL_TIMER_DELETING 2U /* a delete has started: only delete may follow */
#define RTOSAL_TIMER_DELETED 3U  /* a static timer's delete is done */

/* @p ms as a period in ticks, rounded up, at least one: false for 0 or above the maximum. */
static bool period_ticks(uint32_t ms, uint32_t *ticks)
{
  uint64_t t = (((uint64_t)ms * (uint64_t)osKernelGetTickFreq()) + 999U) / 1000U;
  bool ok = (ms != 0U) && (t <= RTOSAL_CMSIS_MAX_PERIOD_TICKS);

  if (ok)
  {
    *ticks = (t == 0U) ? 1U : (uint32_t)t;
  }

  return ok;
}

/* Whether start, stop and set_period may still act: no delete has started. */
static bool timer_live(const rtosal_cmsis_timer_t *timer)
{
  return (timer->state == RTOSAL_TIMER_STOPPED) || (timer->state == RTOSAL_TIMER_RUNNING);
}

/* Whether a live timer runs. RTX and Zephyr's layer answer at once (Zephyr's periodic timers
 * by the record's own flag); on other layers a one-shot whose period has passed since its
 * start has ended (early by the timer task's lag, never late). Latches STOPPED. */
static bool timer_running(rtosal_cmsis_timer_t *timer)
{
  bool running = (timer->state == RTOSAL_TIMER_RUNNING);

#if defined(RTOSAL_CMSIS_RTX)
  running = running && (osTimerIsRunning(timer->id) != 0U);
#elif defined(__ZEPHYR__)
  if (!timer->periodic)
  {
    running = running && (osTimerIsRunning(timer->id) != 0U);
  }
#else
  if (!timer->periodic)
  {
    running = running && !rtosal_oneshot_expired(osKernelGetTickCount(), timer->start,
                                                 timer->period, 32U);
  }
#endif
  if (!running && (timer->state == RTOSAL_TIMER_RUNNING))
  {
    timer->state = RTOSAL_TIMER_STOPPED;
  }

  return running;
}

/* The layer's timer for @p timer (@p attr NULL: from the layer's memory), stopped. */
static rtosal_cmsis_timer_t *timer_new(rtosal_cmsis_timer_t *timer, const osTimerAttr_t *attr,
                                       rtosal_timer_fn_t fn, void *arg, uint32_t ticks,
                                       bool periodic)
{
  timer->period = ticks;
  timer->start = 0U;
  timer->state = RTOSAL_TIMER_STOPPED;
  timer->periodic = periodic;
  /* fn and arg go straight to the layer: no adapter code runs in the callback. */
  timer->id = osTimerNew(fn, periodic ? osTimerPeriodic : osTimerOnce, arg, attr);

  return (timer->id != NULL) ? timer : NULL;
}

/* Delete the layer's timer: once started, only delete may follow, and again after a failure.
 * On Zephyr 4.5.1 k_timer_cleanup() first waits for a handler running on another CPU (the
 * layer's osTimerDelete() only stops the timer). */
static bool timer_delete(rtosal_cmsis_timer_t *timer)
{
  bool done = false;
  bool clean = true;

  if ((timer != NULL) && (timer->state != RTOSAL_TIMER_DELETED))
  {
    timer->state = RTOSAL_TIMER_DELETING;
#if RTOSAL_CMSIS_TIMER_CLEANUP
    clean = (k_timer_cleanup(&((struct cmsis_rtos_timer_cb *)timer->id)->z_timer) == 0);
#endif
    done = clean && (osTimerDelete(timer->id) == osOK);
  }

  return done;
}

#if RTOSAL_CMSIS_HAS_TIMER_STATIC

#if defined(__ZEPHYR__)
#define RTOSAL_CMSIS_TIMER_CB_BYTES ((uint32_t)sizeof(struct cmsis_rtos_timer_cb))
#elif defined(RTOSAL_CMSIS_RTX)
#define RTOSAL_CMSIS_TIMER_CB_BYTES ((uint32_t)osRtxTimerCbSize)
#else
/* Exactly the size given, never the array's rounded-up size: RTX wants an exact match. */
#define RTOSAL_CMSIS_TIMER_CB_BYTES ((uint32_t)(RTOSAL_CMSIS_TIMER_CB_SIZE))
#endif

rtosal_cmsis_timer_t *rtosal_cmsis_timer_create_static(rtosal_cmsis_timer_storage_t *storage,
                                                       rtosal_timer_fn_t fn, void *arg,
                                                       uint32_t period_ms, bool periodic)
{
  osTimerAttr_t attr;
  uint32_t ticks = 0U;
  rtosal_cmsis_timer_t *made = NULL;

  if ((storage != NULL) && (fn != NULL) && period_ticks(period_ms, &ticks))
  {
    (void)memset(&attr, 0, sizeof(attr));
    attr.cb_mem = &storage->cb;
    attr.cb_size = RTOSAL_CMSIS_TIMER_CB_BYTES;
    made = timer_new(&storage->head, &attr, fn, arg, ticks, periodic);
  }

  return made;
}

bool rtosal_cmsis_timer_delete_static(rtosal_cmsis_timer_t *timer)
{
  bool done = timer_delete(timer);

  if (done)
  {
    timer->state = RTOSAL_TIMER_DELETED;
  }

  return done;
}

#endif /* RTOSAL_CMSIS_HAS_TIMER_STATIC */

rtosal_cmsis_timer_t *rtosal_cmsis_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                     uint32_t period_ms, bool periodic)
{
  uint32_t ticks = 0U;
  rtosal_cmsis_timer_t *timer;
  rtosal_cmsis_timer_t *made = NULL;

  if ((fn != NULL) && period_ticks(period_ms, &ticks))
  {
    timer = (rtosal_cmsis_timer_t *)malloc(sizeof(*timer));
    if (timer != NULL)
    {
      made = timer_new(timer, NULL, fn, arg, ticks, periodic);
      if (made == NULL)
      {
        free(timer);
      }
    }
  }

  return made;
}

bool rtosal_cmsis_timer_delete_heap(rtosal_cmsis_timer_t *timer)
{
  bool done = timer_delete(timer);

  if (done)
  {
    free(timer);
  }

  return done;
}

/* Start or restart with @p ticks; the record changes only when the layer took the command. */
static bool timer_restart(rtosal_cmsis_timer_t *timer, uint32_t ticks)
{
  bool done = false;
  uint32_t now = osKernelGetTickCount(); /* read before the start: early, never late */

  if (osTimerStart(timer->id, ticks) == osOK)
  {
    timer->period = ticks;
    timer->start = now;
    timer->state = RTOSAL_TIMER_RUNNING;
    done = true;
  }

  return done;
}

bool rtosal_cmsis_timer_start(rtosal_cmsis_timer_t *timer)
{
  bool done = false;

  if ((timer != NULL) && timer_live(timer))
  {
    done = timer_restart(timer, timer->period);
  }

  return done;
}

bool rtosal_cmsis_timer_stop(rtosal_cmsis_timer_t *timer)
{
  bool done = false;
  osStatus_t status;

  if ((timer != NULL) && timer_live(timer))
  {
#if defined(RTOSAL_CMSIS_RTX) || defined(__ZEPHYR__)
    /* Synchronous: osErrorResource means it wasn't running. */
    status = osTimerStop(timer->id);
    done = (status == osOK) || (status == osErrorResource);
#else
    /* osErrorResource is "not running" only when the record agrees; otherwise the start may
     * still be queued (CMSIS-FreeRTOS): false, stop again. */
    bool running = timer_running(timer);

    status = osTimerStop(timer->id);
    done = (status == osOK) || ((status == osErrorResource) && !running);
#endif
    if (done)
    {
      timer->state = RTOSAL_TIMER_STOPPED;
    }
  }

  return done;
}

bool rtosal_cmsis_timer_set_period(rtosal_cmsis_timer_t *timer, uint32_t period_ms)
{
  bool done = false;
  uint32_t ticks = 0U;

  if ((timer != NULL) && period_ticks(period_ms, &ticks) && timer_live(timer))
  {
    if (timer_running(timer))
    {
      done = timer_restart(timer, ticks);
    }
    else
    {
      timer->period = ticks;
      done = true;
    }
  }

  return done;
}

bool rtosal_cmsis_timer_is_active(rtosal_cmsis_timer_t *timer)
{
  bool active = false;

  if ((timer != NULL) && timer_live(timer))
  {
    active = timer_running(timer);
  }

  return active;
}

#endif /* RTOSAL_CMSIS_HAS_TIMER */

/* ---- Memory pools ---- */

#if RTOSAL_CMSIS_HAS_POOL

/* The pool's block size (RTOSAL_CMSIS_POOL_BLOCK_SIZE, in 64 bits) and the bytes of
 * @p count blocks: false for 0 or when they don't fit the layers' 32-bit sizes. */
static bool pool_sizes(uint32_t block_size, uint32_t count, uint32_t *block, uint32_t *bytes)
{
  const uint64_t align = RTOSAL_CMSIS_POOL_ALIGN;
  uint64_t size = (block_size < sizeof(void *)) ? (uint64_t)sizeof(void *) : block_size;
  uint64_t total;
  bool ok;

  size = ((size + align - 1U) / align) * align;
  total = size * (uint64_t)count;
  ok = (block_size != 0U) && (count != 0U) && (total <= (uint64_t)UINT32_MAX);
  if (ok)
  {
    *block = (uint32_t)size;
    *bytes = (uint32_t)total;
  }

  return ok;
}

/* The layer's pool on @p buffer for @p pool (@p cb_mem NULL: the control block from the
 * layer). The layer never frees a buffer it was given. */
static rtosal_cmsis_pool_t *pool_new(rtosal_cmsis_pool_t *pool, void *cb_mem, uint32_t cb_size,
                                     uint8_t *buffer, uint32_t block, uint32_t bytes,
                                     uint32_t count)
{
  osMemoryPoolAttr_t attr;

  (void)memset(&attr, 0, sizeof(attr));
  attr.cb_mem = cb_mem;
  attr.cb_size = cb_size;
  attr.mp_mem = buffer;
  attr.mp_size = bytes;
  pool->base = buffer;
  pool->block = block;
  pool->count = count;
  pool->id = osMemoryPoolNew(count, block, &attr);

  return (pool->id != NULL) ? pool : NULL;
}

/* Whether @p block is one of @p pool's blocks: inside it, on a block boundary. */
static bool pool_block_ok(const rtosal_cmsis_pool_t *pool, const void *block)
{
  uintptr_t base = (uintptr_t)pool->base;
  uintptr_t addr = (uintptr_t)block;
  uint64_t offset;
  bool ok = (block != NULL) && (pool->id != NULL) && (addr >= base);

  if (ok)
  {
    offset = (uint64_t)(addr - base);
    ok = (offset < ((uint64_t)pool->block * pool->count)) &&
         ((offset % pool->block) == 0U);
  }

  return ok;
}

#if RTOSAL_CMSIS_HAS_POOL_STATIC

#if defined(__ZEPHYR__)
#define RTOSAL_CMSIS_POOL_CB_BYTES ((uint32_t)sizeof(struct cmsis_rtos_mempool_cb))
#elif defined(RTOSAL_CMSIS_RTX)
#define RTOSAL_CMSIS_POOL_CB_BYTES ((uint32_t)osRtxMemoryPoolCbSize)
#else
/* Exactly the size given, never the array's rounded-up size: RTX wants an exact match. */
#define RTOSAL_CMSIS_POOL_CB_BYTES ((uint32_t)(RTOSAL_CMSIS_POOL_CB_SIZE))
#endif

rtosal_cmsis_pool_t *rtosal_cmsis_pool_create_static(rtosal_cmsis_pool_storage_t *storage,
                                                     rtosal_cmsis_pool_word_t *buffer,
                                                     uint32_t buffer_words,
                                                     uint32_t block_size, uint32_t count)
{
  uint32_t block = 0U;
  uint32_t bytes = 0U;
  rtosal_cmsis_pool_t *made = NULL;

  if ((storage != NULL) && (buffer != NULL) &&
      (((uintptr_t)buffer % RTOSAL_CMSIS_POOL_ALIGN) == 0U) &&
      pool_sizes(block_size, count, &block, &bytes) &&
      (((uint64_t)buffer_words * sizeof(rtosal_cmsis_pool_word_t)) >= bytes))
  {
    made = pool_new(&storage->head, &storage->cb, RTOSAL_CMSIS_POOL_CB_BYTES,
                    (uint8_t *)buffer, block, bytes, count);
  }

  return made;
}

bool rtosal_cmsis_pool_delete_static(rtosal_cmsis_pool_t *pool)
{
  bool done = false;

  if ((pool != NULL) && (pool->id != NULL))
  {
    done = (osMemoryPoolDelete(pool->id) == osOK);
    if (done)
    {
      pool->id = NULL; /* a second delete, and any use after it, is refused */
    }
  }

  return done;
}

#endif /* RTOSAL_CMSIS_HAS_POOL_STATIC */

rtosal_cmsis_pool_t *rtosal_cmsis_pool_create_heap(uint32_t block_size, uint32_t count)
{
  const uint64_t align = RTOSAL_CMSIS_POOL_ALIGN;
  uint32_t block = 0U;
  uint32_t bytes = 0U;
  uint64_t total = 0U;
  uint8_t *mem;
  uintptr_t pad;
  rtosal_cmsis_pool_t *made = NULL;

  /* One allocation: the record, then the buffer, aligned from the actual address. */
  if (pool_sizes(block_size, count, &block, &bytes))
  {
    total = (uint64_t)sizeof(rtosal_cmsis_pool_t) + align - 1U + bytes;
  }
  if ((total != 0U) && ((uint64_t)(size_t)total == total))
  {
    mem = (uint8_t *)malloc((size_t)total);
    if (mem != NULL)
    {
      pad = (uintptr_t)(mem + sizeof(rtosal_cmsis_pool_t)) % RTOSAL_CMSIS_POOL_ALIGN;
      pad = (pad == 0U) ? 0U : (RTOSAL_CMSIS_POOL_ALIGN - pad);
      made = pool_new((rtosal_cmsis_pool_t *)(void *)mem, NULL, 0U,
                      mem + sizeof(rtosal_cmsis_pool_t) + pad, block, bytes, count);
      if (made == NULL)
      {
        free(mem);
      }
    }
  }

  return made;
}

bool rtosal_cmsis_pool_delete_heap(rtosal_cmsis_pool_t *pool)
{
  bool done = false;

  if ((pool != NULL) && (pool->id != NULL))
  {
    done = (osMemoryPoolDelete(pool->id) == osOK);
    if (done)
    {
      free(pool);
    }
  }

  return done;
}

void *rtosal_cmsis_pool_alloc(rtosal_cmsis_pool_t *pool, uint32_t ms)
{
  void *block = NULL;

  /* One call, even forever: the layer gives only NULL, with no status, so a retry could
   * spin on an immediate error (a forever wait may end early). */
  if ((pool != NULL) && (pool->id != NULL))
  {
    block = osMemoryPoolAlloc(pool->id, timeout_ticks(ms));
  }

  return block;
}

void *rtosal_cmsis_pool_alloc_from_isr(rtosal_cmsis_pool_t *pool)
{
  return rtosal_cmsis_pool_alloc(pool, RTOSAL_NO_WAIT);
}

bool rtosal_cmsis_pool_free(rtosal_cmsis_pool_t *pool, void *block)
{
  bool done = false;

  /* The range and stride first: Zephyr panics on a foreign pointer. */
  if ((pool != NULL) && pool_block_ok(pool, block))
  {
#if defined(__ZEPHYR__)
    /* Zephyr's osMemoryPoolFree() frees only when the layer made the control block. */
    k_mem_slab_free(&((struct cmsis_rtos_mempool_cb *)pool->id)->z_mslab, block);
    done = true;
#else
    done = (osMemoryPoolFree(pool->id, block) == osOK);
#endif
  }

  return done;
}

bool rtosal_cmsis_pool_free_from_isr(rtosal_cmsis_pool_t *pool, void *block)
{
  /* osMemoryPoolFree() and k_mem_slab_free() may run in an interrupt. */
  return rtosal_cmsis_pool_free(pool, block);
}

uint32_t rtosal_cmsis_pool_available(rtosal_cmsis_pool_t *pool)
{
  uint32_t count = 0U;

  if ((pool != NULL) && (pool->id != NULL))
  {
    count = osMemoryPoolGetSpace(pool->id);
  }

  return count;
}

#endif /* RTOSAL_CMSIS_HAS_POOL */

/* ---- calloc and free ---- */

#if RTOSAL_CMSIS_HAS_CALLOC

#if defined(__ZEPHYR__)

/* Zephyr's layer: the system heap. Not a layer-made pool per block, which would take one of
 * its CONFIG_CMSIS_V2_MEM_SLAB_MAX_COUNT control blocks (5 by default); and not k_calloc(),
 * whose pointer-size header can leave the memory 4 mod 8 on a 32-bit target. */
void *rtosal_cmsis_calloc(uint32_t count, uint32_t size)
{
  uint64_t bytes = (uint64_t)count * (uint64_t)size; /* at most (2^32 - 1)^2: no overflow */
  void *p = NULL;

  if ((bytes != 0U) && (bytes <= (uint64_t)UINT32_MAX) && ((uint64_t)(size_t)bytes == bytes))
  {
    p = k_aligned_alloc(8U, (size_t)bytes);
    if (p != NULL)
    {
      (void)memset(p, 0, (size_t)bytes);
    }
  }

  return p;
}

void rtosal_cmsis_free(void *p)
{
  if (p != NULL)
  {
    k_free(p);
  }
}

#else

/* Elsewhere: a memory pool of one block, from the kernel's memory rather than the C library's
 * heap (newlib's malloc() isn't thread-safe under RTX5). The block starts with the pool's id
 * (a pointer, at most 8 bytes); the caller gets the bytes after the first 8, which keeps the
 * block's 8-byte alignment. */
#define RTOSAL_CMSIS_CALLOC_HEAD 8U

void *rtosal_cmsis_calloc(uint32_t count, uint32_t size)
{
  /* The id, then the items, rounded up to 8 (a layer may want whole pointers or words per
   * block: RTX rounds to 4); in 64 bits, so nothing wraps. */
  uint64_t bytes =
      (((uint64_t)count * (uint64_t)size) + RTOSAL_CMSIS_CALLOC_HEAD + 7U) & ~(uint64_t)7U;
  osKernelState_t state = kernel_state();
  osMemoryPoolId_t pool;
  uint8_t *block;
  void *p = NULL;

  /* RTX refuses a block of 2^31 bytes or more. Before osKernelInitialize() RTX's memory isn't
   * set up: refused, as the creates are. */
  if ((count != 0U) && (size != 0U) && (bytes < 0x80000000U) && (state != osKernelInactive) &&
      (state != osKernelError))
  {
    pool = osMemoryPoolNew(1U, (uint32_t)bytes, NULL);
    if (pool != NULL)
    {
      block = (uint8_t *)osMemoryPoolAlloc(pool, 0U);
      if (block != NULL)
      {
        (void)memset(block, 0, (size_t)bytes);
        (void)memcpy(block, &pool, sizeof(pool));
        p = &block[RTOSAL_CMSIS_CALLOC_HEAD];
      }
      else
      {
        (void)osMemoryPoolDelete(pool);
      }
    }
  }

  return p;
}

void rtosal_cmsis_free(void *p)
{
  osMemoryPoolId_t pool;
  uint8_t *block;

  if (p != NULL)
  {
    block = (uint8_t *)p - RTOSAL_CMSIS_CALLOC_HEAD;
    (void)memcpy(&pool, block, sizeof(pool));
    (void)osMemoryPoolFree(pool, block);
    (void)osMemoryPoolDelete(pool);
  }
}

#endif /* __ZEPHYR__ */

#endif /* RTOSAL_CMSIS_HAS_CALLOC */

/* ---- Sleep and the kernel's start ---- */

void rtosal_cmsis_sleep_ms(uint32_t ms)
{
  /* timeout_ticks(): RTOSAL_WAIT_FOREVER is osWaitForever, the rest rounded up to ticks (and
   * capped where Zephyr's 32-bit timeouts need it). 0 calls nothing. */
  if (ms != RTOSAL_NO_WAIT)
  {
    (void)osDelay(timeout_ticks(ms));
  }
}

bool rtosal_cmsis_scheduler_running(void)
{
  osKernelState_t state = kernel_state();

  return (state == osKernelRunning) || (state == osKernelLocked) ||
         (state == osKernelSuspended);
}

bool rtosal_cmsis_scheduler_init(void)
{
#if defined(__ZEPHYR__)
  return true; /* Zephyr's kernel runs before main() */
#else
  osKernelState_t state = kernel_state();
  bool ready;

  if (state == osKernelInactive)
  {
    ready = (osKernelInitialize() == osOK);
  }
  else
  {
    ready = (state == osKernelReady) || rtosal_cmsis_scheduler_running();
  }

  return ready;
#endif
}

bool rtosal_cmsis_scheduler_start(void)
{
#if !defined(__ZEPHYR__)
  if (!rtosal_cmsis_scheduler_running())
  {
    (void)osKernelStart(); /* returns only if it couldn't start */
  }
#endif

  return false;
}
