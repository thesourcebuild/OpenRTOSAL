/**
 * @file rtosal_cmsis.c
 * @brief OpenRTOSAL on CMSIS-RTOS2 (see rtosal_cmsis.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>
#include "rtosal_cmsis.h"
#if RTOSAL_CMSIS_HAS_THREAD
#include <stdlib.h>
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

/* ms in kernel ticks, rounded up, at least one, below osWaitForever. */
static uint32_t ms_to_ticks(uint32_t ms)
{
  uint64_t ticks = (((uint64_t)ms * (uint64_t)osKernelGetTickFreq()) + 999U) / 1000U;

  if (ticks == 0U)
  {
    ticks = 1U;
  }
  if (ticks >= (uint64_t)osWaitForever)
  {
    ticks = (uint64_t)osWaitForever - 1U;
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
  uint32_t flags = osThreadFlagsWait(RTOSAL_CMSIS_WAKE_FLAG, osFlagsWaitAny, ms_to_ticks(ms));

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
