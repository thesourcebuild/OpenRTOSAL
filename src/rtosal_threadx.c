/**
 * @file rtosal_threadx.c
 * @brief OpenRTOSAL on ThreadX (see rtosal_threadx.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_threadx.h"

#include <string.h>

/* ThreadX takes object names as CHAR *: arrays, not string literals. */
static CHAR s_mutex_name[] = "rtosal mutex";
static CHAR s_wake_name[] = "rtosal wake";
static CHAR s_semaphore_name[] = "rtosal semaphore";
static CHAR s_queue_name[] = "rtosal queue";
static CHAR s_done_name[] = "rtosal thread done";

/* The largest ULONG, for size checks in 64-bit arithmetic. */
#define RTOSAL_TX_ULONG_MAX ((uint64_t)(ULONG)(~(ULONG)0U))

/* The largest queue item in bytes: TX_QUEUE_MESSAGE_MAX_SIZE whole ULONG words. */
#define RTOSAL_TX_ITEM_MAX ((uint32_t)TX_QUEUE_MESSAGE_MAX_SIZE * (uint32_t)sizeof(ULONG))

/* ---- Time --------------------------------------------------------------------------------- */

/* Milliseconds to ticks: rounded up, at least one, below TX_WAIT_FOREVER. */
static ULONG ticks_rounded(uint32_t ms)
{
  uint64_t ticks = (((uint64_t)ms * (uint64_t)TX_TIMER_TICKS_PER_SECOND) + 999U) / 1000U;

  if (ticks == 0U)
  {
    ticks = 1U;
  }
  if (ticks >= (uint64_t)TX_WAIT_FOREVER)
  {
    ticks = (uint64_t)TX_WAIT_FOREVER - 1U;
  }

  return (ULONG)ticks;
}

/* A timeout for the calls that wait: RTOSAL_NO_WAIT and RTOSAL_WAIT_FOREVER are ThreadX's
 * own, anything else is rounded up. */
static ULONG ticks_timeout(uint32_t ms)
{
  ULONG ticks;

  if (ms == RTOSAL_NO_WAIT)
  {
    ticks = TX_NO_WAIT;
  }
  else if (ms == RTOSAL_WAIT_FOREVER)
  {
    ticks = TX_WAIT_FOREVER;
  }
  else
  {
    ticks = ticks_rounded(ms);
  }

  return ticks;
}

/* ---- The lock, the wake and the wait ------------------------------------------------------ */

bool rtosal_threadx_lock(void *mutex, bool take)
{
  bool done;

  if (take)
  {
    done = rtosal_threadx_mutex_lock((rtosal_threadx_mutex_t *)mutex, RTOSAL_WAIT_FOREVER);
  }
  else
  {
    done = rtosal_threadx_mutex_unlock((rtosal_threadx_mutex_t *)mutex);
  }

  return done;
}

void rtosal_threadx_wake(void *wake)
{
  if (wake != NULL)
  {
    /* A ceiling of 1: a wake already pending is enough (TX_CEILING_EXCEEDED otherwise). */
    (void)tx_semaphore_ceiling_put((TX_SEMAPHORE *)wake, 1U);
  }
}

bool rtosal_threadx_wait(rtosal_threadx_wake_t *wake, uint32_t ms)
{
  bool woken = false;

  if (wake != NULL)
  {
    woken = (tx_semaphore_get(wake, ticks_rounded(ms)) == TX_SUCCESS);
  }

  return woken;
}

/* ---- Mutex -------------------------------------------------------------------------------- */

rtosal_threadx_mutex_t *rtosal_threadx_mutex_create_static(rtosal_threadx_mutex_t *storage)
{
  rtosal_threadx_mutex_t *mutex = NULL;

  if (storage != NULL)
  {
    if (tx_mutex_create(storage, s_mutex_name, TX_INHERIT) == TX_SUCCESS)
    {
      mutex = storage;
    }
  }

  return mutex;
}

bool rtosal_threadx_mutex_delete_static(rtosal_threadx_mutex_t *mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    done = (tx_mutex_delete(mutex) == TX_SUCCESS);
  }

  return done;
}

rtosal_threadx_mutex_t *rtosal_threadx_mutex_create_heap(TX_BYTE_POOL *pool)
{
  VOID *memory = TX_NULL;
  rtosal_threadx_mutex_t *mutex = NULL;

  if (pool != NULL)
  {
    if (tx_byte_allocate(pool, &memory, (ULONG)sizeof(rtosal_threadx_mutex_t), TX_NO_WAIT) ==
        TX_SUCCESS)
    {
      mutex = rtosal_threadx_mutex_create_static((rtosal_threadx_mutex_t *)memory);
      if (mutex == NULL)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return mutex;
}

bool rtosal_threadx_mutex_delete_heap(rtosal_threadx_mutex_t *mutex)
{
  bool done = false;

  /* Free only after ThreadX deleted it: from the wrong context the delete fails and the
   * mutex is still on ThreadX's list. */
  if (rtosal_threadx_mutex_delete_static(mutex))
  {
    done = (tx_byte_release(mutex) == TX_SUCCESS);
  }

  return done;
}

bool rtosal_threadx_mutex_lock(rtosal_threadx_mutex_t *mutex, uint32_t ms)
{
  bool locked = false;

  if (mutex != NULL)
  {
    locked = (tx_mutex_get(mutex, ticks_timeout(ms)) == TX_SUCCESS);
  }

  return locked;
}

bool rtosal_threadx_mutex_unlock(rtosal_threadx_mutex_t *mutex)
{
  bool unlocked = false;

  if (mutex != NULL)
  {
    unlocked = (tx_mutex_put(mutex) == TX_SUCCESS); /* TX_NOT_OWNED for a non-owner */
  }

  return unlocked;
}

/* ---- Recursive mutex: a ThreadX mutex is always recursive --------------------------------- */

rtosal_threadx_recursive_mutex_t *rtosal_threadx_recursive_mutex_create_static(
  rtosal_threadx_recursive_mutex_t *storage)
{
  return rtosal_threadx_mutex_create_static(storage);
}

bool rtosal_threadx_recursive_mutex_delete_static(rtosal_threadx_recursive_mutex_t *mutex)
{
  return rtosal_threadx_mutex_delete_static(mutex);
}

rtosal_threadx_recursive_mutex_t *rtosal_threadx_recursive_mutex_create_heap(TX_BYTE_POOL *pool)
{
  return rtosal_threadx_mutex_create_heap(pool);
}

bool rtosal_threadx_recursive_mutex_delete_heap(rtosal_threadx_recursive_mutex_t *mutex)
{
  return rtosal_threadx_mutex_delete_heap(mutex);
}

bool rtosal_threadx_recursive_mutex_lock(rtosal_threadx_recursive_mutex_t *mutex, uint32_t ms)
{
  return rtosal_threadx_mutex_lock(mutex, ms);
}

bool rtosal_threadx_recursive_mutex_unlock(rtosal_threadx_recursive_mutex_t *mutex)
{
  return rtosal_threadx_mutex_unlock(mutex);
}

bool rtosal_threadx_recursive_lock(void *mutex, bool take)
{
  return rtosal_threadx_lock(mutex, take);
}

/* ---- Wake object -------------------------------------------------------------------------- */

rtosal_threadx_wake_t *rtosal_threadx_wake_create_static(rtosal_threadx_wake_t *storage)
{
  rtosal_threadx_wake_t *wake = NULL;

  if (storage != NULL)
  {
    if (tx_semaphore_create(storage, s_wake_name, 0U) == TX_SUCCESS)
    {
      wake = storage;
    }
  }

  return wake;
}

bool rtosal_threadx_wake_delete_static(rtosal_threadx_wake_t *wake)
{
  bool done = false;

  if (wake != NULL)
  {
    done = (tx_semaphore_delete(wake) == TX_SUCCESS);
  }

  return done;
}

rtosal_threadx_wake_t *rtosal_threadx_wake_create_heap(TX_BYTE_POOL *pool)
{
  VOID *memory = TX_NULL;
  rtosal_threadx_wake_t *wake = NULL;

  if (pool != NULL)
  {
    if (tx_byte_allocate(pool, &memory, (ULONG)sizeof(rtosal_threadx_wake_t), TX_NO_WAIT) ==
        TX_SUCCESS)
    {
      wake = rtosal_threadx_wake_create_static((rtosal_threadx_wake_t *)memory);
      if (wake == NULL)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return wake;
}

bool rtosal_threadx_wake_delete_heap(rtosal_threadx_wake_t *wake)
{
  bool done = false;

  if (rtosal_threadx_wake_delete_static(wake))
  {
    done = (tx_byte_release(wake) == TX_SUCCESS);
  }

  return done;
}

/* ---- Semaphores --------------------------------------------------------------------------- */

/* A semaphore made by the helpers and not deleted: its max is never 0 (delete clears it, so
 * a later call gives false without reaching ThreadX). */
static bool semaphore_ok(const rtosal_threadx_semaphore_t *sem)
{
  bool ok = false;

  if (sem != NULL)
  {
    ok = (sem->max != 0U);
  }

  return ok;
}

rtosal_threadx_semaphore_t *rtosal_threadx_semaphore_create_static(
  rtosal_threadx_semaphore_t *storage, uint32_t max, uint32_t initial)
{
  rtosal_threadx_semaphore_t *sem = NULL;

  if ((storage != NULL) && (max != 0U) && (initial <= max))
  {
    /* max is stored only once ThreadX created it: a refused second create leaves a live
     * semaphore in the storage untouched. */
    if (tx_semaphore_create(&storage->sem, s_semaphore_name, (ULONG)initial) == TX_SUCCESS)
    {
      storage->max = (ULONG)max;
      sem = storage;
    }
  }

  return sem;
}

bool rtosal_threadx_semaphore_delete_static(rtosal_threadx_semaphore_t *sem)
{
  bool done = false;

  if (semaphore_ok(sem))
  {
    if (tx_semaphore_delete(&sem->sem) == TX_SUCCESS)
    {
      sem->max = 0U;
      done = true;
    }
  }

  return done;
}

rtosal_threadx_semaphore_t *rtosal_threadx_semaphore_create_heap(TX_BYTE_POOL *pool,
                                                                 uint32_t max,
                                                                 uint32_t initial)
{
  VOID *memory = TX_NULL;
  rtosal_threadx_semaphore_t *sem = NULL;

  if ((pool != NULL) && (max != 0U) && (initial <= max))
  {
    if (tx_byte_allocate(pool, &memory, (ULONG)sizeof(rtosal_threadx_semaphore_t),
                         TX_NO_WAIT) == TX_SUCCESS)
    {
      sem = rtosal_threadx_semaphore_create_static((rtosal_threadx_semaphore_t *)memory, max,
                                                   initial);
      if (sem == NULL)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return sem;
}

bool rtosal_threadx_semaphore_delete_heap(rtosal_threadx_semaphore_t *sem)
{
  bool done = false;

  if (rtosal_threadx_semaphore_delete_static(sem))
  {
    done = (tx_byte_release(sem) == TX_SUCCESS);
  }

  return done;
}

bool rtosal_threadx_semaphore_give(rtosal_threadx_semaphore_t *sem)
{
  bool given = false;

  if (semaphore_ok(sem))
  {
    /* TX_CEILING_EXCEEDED at the max. */
    given = (tx_semaphore_ceiling_put(&sem->sem, sem->max) == TX_SUCCESS);
  }

  return given;
}

bool rtosal_threadx_semaphore_give_from_isr(rtosal_threadx_semaphore_t *sem)
{
  return rtosal_threadx_semaphore_give(sem);
}

bool rtosal_threadx_semaphore_take(rtosal_threadx_semaphore_t *sem, uint32_t ms)
{
  bool taken = false;

  if (semaphore_ok(sem))
  {
    taken = (tx_semaphore_get(&sem->sem, ticks_timeout(ms)) == TX_SUCCESS);
  }

  return taken;
}

uint32_t rtosal_threadx_semaphore_count(rtosal_threadx_semaphore_t *sem)
{
  ULONG value = 0U;
  uint32_t count = 0U;

  if (semaphore_ok(sem))
  {
    if (tx_semaphore_info_get(&sem->sem, TX_NULL, &value, TX_NULL, TX_NULL, TX_NULL) ==
        TX_SUCCESS)
    {
      count = (uint32_t)value; /* at most max, a uint32_t */
    }
  }

  return count;
}

/* ---- Queues ------------------------------------------------------------------------------- */

/* An item size ThreadX can carry: 1 to TX_QUEUE_MESSAGE_MAX_SIZE whole words. */
static bool queue_item_ok(uint32_t item_size)
{
  return (item_size != 0U) && (item_size <= RTOSAL_TX_ITEM_MAX);
}

/* A queue made by the helpers and not deleted (delete clears item_size). */
static bool queue_ok(const rtosal_threadx_queue_t *queue)
{
  bool ok = false;

  if (queue != NULL)
  {
    ok = queue_item_ok(queue->item_size);
  }

  return ok;
}

/* The ULONG words one item takes (item_size already checked by queue_item_ok()). */
static uint32_t queue_words(uint32_t item_size)
{
  return (item_size + ((uint32_t)sizeof(ULONG) - 1U)) / (uint32_t)sizeof(ULONG);
}

/* The bytes of a queue's buffer (the sizes already checked by queue_fits()). */
static uint64_t queue_buffer_bytes(uint32_t item_size, uint32_t length)
{
  return (uint64_t)queue_words(item_size) * (uint64_t)length * (uint64_t)sizeof(ULONG);
}

/* Every size limit, before anything is allocated: item_size and length not 0, the item at
 * most TX_QUEUE_MESSAGE_MAX_SIZE words, item_size * length + extra within uint32_t, and the
 * buffer's bytes + extra within ULONG (extra: the record, for _heap). */
static bool queue_fits(uint32_t item_size, uint32_t length, uint64_t extra)
{
  bool fits = false;

  if (queue_item_ok(item_size) && (length != 0U))
  {
    /* Checked first, so the product of words below (at most this one) can't wrap. */
    if ((((uint64_t)item_size * (uint64_t)length) + extra) <= (uint64_t)UINT32_MAX)
    {
      fits = ((queue_buffer_bytes(item_size, length) + extra) <= RTOSAL_TX_ULONG_MAX);
    }
  }

  return fits;
}

/* Send without the timeout conversion: copied into whole words, the last one's unused bytes
 * zeroed, since ThreadX copies whole words. */
static bool queue_put(rtosal_threadx_queue_t *queue, const void *item, ULONG wait)
{
  ULONG words[TX_QUEUE_MESSAGE_MAX_SIZE];
  bool sent = false;

  if (queue_ok(queue) && (item != NULL))
  {
    words[queue_words(queue->item_size) - 1U] = 0U;
    (void)memcpy(words, item, queue->item_size);
    sent = (tx_queue_send(&queue->queue, words, wait) == TX_SUCCESS);
  }

  return sent;
}

rtosal_threadx_queue_t *rtosal_threadx_queue_create_static(rtosal_threadx_queue_t *storage,
                                                           ULONG *buffer, uint32_t item_size,
                                                           uint32_t length)
{
  rtosal_threadx_queue_t *queue = NULL;

  if ((storage != NULL) && (buffer != NULL) && queue_fits(item_size, length, 0U))
  {
    /* item_size is stored only once ThreadX created it (see semaphores). */
    if (tx_queue_create(&storage->queue, s_queue_name, (UINT)queue_words(item_size), buffer,
                        (ULONG)queue_buffer_bytes(item_size, length)) == TX_SUCCESS)
    {
      storage->item_size = item_size;
      queue = storage;
    }
  }

  return queue;
}

bool rtosal_threadx_queue_delete_static(rtosal_threadx_queue_t *queue)
{
  bool done = false;

  if (queue_ok(queue))
  {
    if (tx_queue_delete(&queue->queue) == TX_SUCCESS)
    {
      queue->item_size = 0U;
      done = true;
    }
  }

  return done;
}

rtosal_threadx_queue_t *rtosal_threadx_queue_create_heap(TX_BYTE_POOL *pool,
                                                         uint32_t item_size, uint32_t length)
{
  VOID *memory = TX_NULL;
  rtosal_threadx_queue_t *queue = NULL;
  ULONG bytes;

  if ((pool != NULL) && queue_fits(item_size, length, (uint64_t)sizeof(rtosal_threadx_queue_t)))
  {
    bytes = (ULONG)((uint64_t)sizeof(rtosal_threadx_queue_t) +
                    queue_buffer_bytes(item_size, length));
    if (tx_byte_allocate(pool, &memory, bytes, TX_NO_WAIT) == TX_SUCCESS)
    {
      /* The buffer follows the record, whose size is a multiple of its alignment, which is
       * at least a ULONG's. */
      queue = rtosal_threadx_queue_create_static(
        (rtosal_threadx_queue_t *)memory,
        (ULONG *)(VOID *)((UCHAR *)memory + sizeof(rtosal_threadx_queue_t)), item_size,
        length);
      if (queue == NULL)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return queue;
}

bool rtosal_threadx_queue_delete_heap(rtosal_threadx_queue_t *queue)
{
  bool done = false;

  if (rtosal_threadx_queue_delete_static(queue))
  {
    done = (tx_byte_release(queue) == TX_SUCCESS);
  }

  return done;
}

bool rtosal_threadx_queue_send(rtosal_threadx_queue_t *queue, const void *item, uint32_t ms)
{
  return queue_put(queue, item, ticks_timeout(ms));
}

bool rtosal_threadx_queue_send_from_isr(rtosal_threadx_queue_t *queue, const void *item)
{
  return queue_put(queue, item, TX_NO_WAIT);
}

bool rtosal_threadx_queue_receive(rtosal_threadx_queue_t *queue, void *item, uint32_t ms)
{
  ULONG words[TX_QUEUE_MESSAGE_MAX_SIZE];
  bool received = false;

  if (queue_ok(queue) && (item != NULL))
  {
    if (tx_queue_receive(&queue->queue, words, ticks_timeout(ms)) == TX_SUCCESS)
    {
      (void)memcpy(item, words, queue->item_size);
      received = true;
    }
  }

  return received;
}

uint32_t rtosal_threadx_queue_count(rtosal_threadx_queue_t *queue)
{
  ULONG enqueued = 0U;
  uint32_t count = 0U;

  if (queue_ok(queue))
  {
    if (tx_queue_info_get(&queue->queue, TX_NULL, &enqueued, TX_NULL, TX_NULL, TX_NULL,
                          TX_NULL) == TX_SUCCESS)
    {
      count = (uint32_t)enqueued; /* at most length, a uint32_t */
    }
  }

  return count;
}

bool rtosal_threadx_queue_reset(rtosal_threadx_queue_t *queue)
{
  bool done = false;

  if (queue_ok(queue))
  {
    /* Blocked senders are resumed with success and their items dropped: see the header. */
    done = (tx_queue_flush(&queue->queue) == TX_SUCCESS);
  }

  return done;
}

void rtosal_threadx_queue_wake(void *arg)
{
  const rtosal_threadx_queue_wake_t *wake = (const rtosal_threadx_queue_wake_t *)arg;

  if (wake != NULL)
  {
    /* Nothing for a NULL queue or item; a full queue drops the item. */
    (void)queue_put(wake->queue, wake->item, TX_NO_WAIT);
  }
}

/* ---- Threads ------------------------------------------------------------------------------ */

/* Every thread starts here. The entry can't carry the record (a ULONG may be narrower than a
 * pointer), so the thread finds it as its own TX_THREAD, the record's first member. */
static VOID thread_trampoline(ULONG input)
{
  rtosal_threadx_thread_t *self = (rtosal_threadx_thread_t *)tx_thread_identify();

  (void)input;
  if (self != NULL)
  {
    self->entry(self->arg);
    /* Ended: put done once; each joiner gets it and puts it back. Returning completes the
     * thread. */
    (void)tx_semaphore_put(&self->done);
  }
}

/* Stops a thread ThreadX created, then deletes it: true when deleted. */
static bool thread_end(TX_THREAD *thread)
{
  bool ended = false;

  if (tx_thread_terminate(thread) == TX_SUCCESS)
  {
    ended = (tx_thread_delete(thread) == TX_SUCCESS);
  }

  return ended;
}

/* The arguments every create checks first, before any ThreadX call or allocation. */
static bool thread_args_ok(uint32_t stack_bytes, rtosal_thread_fn_t entry, UINT priority)
{
  return (stack_bytes != 0U) && (entry != NULL) && (priority < (UINT)TX_MAX_PRIORITIES);
}

/* Creates the thread in @p storage. Created suspended, so the record is complete before the
 * thread first runs, even when it is more urgent than the caller and runs inside the resume.
 * @p stuck is set when a failed create couldn't undo itself (ThreadX refuses deletes in
 * tx_application_define()): the storage then still holds ThreadX objects. */
static rtosal_threadx_thread_t *thread_start(rtosal_threadx_thread_t *storage, ULONG *stack,
                                             uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                             void *arg, UINT priority, const char *name,
                                             bool *stuck)
{
#ifdef TX_ENABLE_CONST_NAMES
  const CHAR *tx_name = (const CHAR *)name;
#else
  CHAR *tx_name = (CHAR *)name; /* ThreadX keeps the pointer and never writes through it */
#endif
  rtosal_threadx_thread_t *thread = NULL;
  bool created = false;
  bool has_done = false;

  *stuck = false;
  if ((storage != NULL) && (stack != NULL) && thread_args_ok(stack_bytes, entry, priority))
  {
    created = (tx_thread_create(&storage->thread, tx_name, thread_trampoline, 0U, stack,
                                (ULONG)stack_bytes, priority, priority, TX_NO_TIME_SLICE,
                                TX_DONT_START) == TX_SUCCESS);
  }
  if (created)
  {
    storage->entry = entry;
    storage->arg = arg;
    has_done = (tx_semaphore_create(&storage->done, s_done_name, 0U) == TX_SUCCESS);
  }
  if (has_done)
  {
    if (tx_thread_resume(&storage->thread) == TX_SUCCESS)
    {
      thread = storage;
    }
    else if (tx_semaphore_delete(&storage->done) != TX_SUCCESS)
    {
      *stuck = true;
    }
    else
    {
      /* the semaphore is gone; the thread is ended below */
    }
  }
  if (created && (thread == NULL))
  {
    if (!thread_end(&storage->thread))
    {
      *stuck = true;
    }
  }

  return thread;
}

rtosal_threadx_thread_t *rtosal_threadx_thread_create_static(rtosal_threadx_thread_t *storage,
                                                             ULONG *stack, uint32_t stack_bytes,
                                                             rtosal_thread_fn_t entry, void *arg,
                                                             UINT priority, const char *name)
{
  bool stuck = false;

  return thread_start(storage, stack, stack_bytes, entry, arg, priority, name, &stuck);
}

bool rtosal_threadx_thread_delete_static(rtosal_threadx_thread_t *thread)
{
  TX_THREAD *caller;
  bool done = false;

  if (thread != NULL)
  {
    /* First, before any other ThreadX call: NULL in tx_application_define(), where ThreadX
     * without error checking would terminate it; and not itself (terminating the caller
     * never returns). */
    caller = tx_thread_identify();
    if ((caller != TX_NULL) && (caller != &thread->thread))
    {
      /* Stopped first (harmless once it has completed; it may still be ready between putting
       * done and returning). The semaphore goes before the thread, so if its delete is
       * refused the thread is only terminated and a later call can finish. */
      if (tx_thread_terminate(&thread->thread) == TX_SUCCESS)
      {
        if (tx_semaphore_delete(&thread->done) == TX_SUCCESS)
        {
          done = (tx_thread_delete(&thread->thread) == TX_SUCCESS);
        }
      }
    }
  }

  return done;
}

rtosal_threadx_thread_t *rtosal_threadx_thread_create_heap(TX_BYTE_POOL *pool,
                                                           uint32_t stack_bytes,
                                                           rtosal_thread_fn_t entry, void *arg,
                                                           UINT priority, const char *name)
{
  uint64_t bytes = (uint64_t)sizeof(rtosal_threadx_thread_t) + (uint64_t)stack_bytes;
  VOID *memory = TX_NULL;
  rtosal_threadx_thread_t *thread = NULL;
  bool stuck = false;

  if ((pool != NULL) && thread_args_ok(stack_bytes, entry, priority) &&
      (bytes <= RTOSAL_TX_ULONG_MAX))
  {
    if (tx_byte_allocate(pool, &memory, (ULONG)bytes, TX_NO_WAIT) == TX_SUCCESS)
    {
      /* The stack follows the record, whose size is a multiple of its alignment, which is
       * at least a ULONG's. */
      thread = thread_start((rtosal_threadx_thread_t *)memory,
                            (ULONG *)(VOID *)((UCHAR *)memory + sizeof(rtosal_threadx_thread_t)),
                            stack_bytes, entry, arg, priority, name, &stuck);
      if ((thread == NULL) && !stuck)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return thread;
}

bool rtosal_threadx_thread_delete_heap(rtosal_threadx_thread_t *thread)
{
  bool done = false;

  /* The record starts the block that holds the stack too. */
  if (rtosal_threadx_thread_delete_static(thread))
  {
    done = (tx_byte_release(thread) == TX_SUCCESS);
  }

  return done;
}

bool rtosal_threadx_thread_join(rtosal_threadx_thread_t *thread)
{
  TX_THREAD *caller;
  bool joined = false;

  if (thread != NULL)
  {
    /* First, before any other ThreadX call: NULL in tx_application_define(), where ThreadX
     * without error checking would suspend no thread; and not itself. */
    caller = tx_thread_identify();
    if ((caller != TX_NULL) && (caller != &thread->thread))
    {
      if (tx_semaphore_get(&thread->done, TX_WAIT_FOREVER) == TX_SUCCESS)
      {
        joined = (tx_semaphore_put(&thread->done) == TX_SUCCESS); /* for the next joiner */
      }
    }
  }

  return joined;
}

rtosal_threadx_thread_t *rtosal_threadx_thread_self(void)
{
  TX_THREAD *current = tx_thread_identify();
  rtosal_threadx_thread_t *self = NULL;

  /* Only a thread these helpers created runs the trampoline. */
  if (current != TX_NULL)
  {
    if (current->tx_thread_entry == thread_trampoline)
    {
      self = (rtosal_threadx_thread_t *)current;
    }
  }

  return self;
}

bool rtosal_threadx_thread_set_priority(rtosal_threadx_thread_t *thread, UINT priority)
{
  UINT old_priority = 0U;
  bool done = false;

  if ((thread != NULL) && (priority < (UINT)TX_MAX_PRIORITIES))
  {
    /* First, before any other ThreadX call: refused in tx_application_define(). */
    if (tx_thread_identify() != TX_NULL)
    {
      /* Sets the preemption threshold to the new priority too. */
      done = (tx_thread_priority_change(&thread->thread, priority, &old_priority) ==
              TX_SUCCESS);
    }
  }

  return done;
}

bool rtosal_threadx_thread_suspend(rtosal_threadx_thread_t *thread)
{
  bool done = false;

  if (thread != NULL)
  {
    done = (tx_thread_suspend(&thread->thread) == TX_SUCCESS);
  }

  return done;
}

bool rtosal_threadx_thread_resume(rtosal_threadx_thread_t *thread)
{
  bool done = false;

  if (thread != NULL)
  {
    done = (tx_thread_resume(&thread->thread) == TX_SUCCESS); /* TX_RESUME_ERROR if running */
  }

  return done;
}
