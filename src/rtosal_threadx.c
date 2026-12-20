/**
 * @file rtosal_threadx.c
 * @brief OpenRTOSAL on ThreadX (see rtosal_threadx.h; details in docs/threadx.md).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_threadx.h"
#include "rtosal_time_math.h"

#if RTOSAL_THREADX_HAS_TIMER
/* ThreadX's internal timer header: _tx_timer_expired_timer_ptr, the timer being expired. */
#include "tx_timer.h"
#endif

#include <string.h>

/* ThreadX takes object names as CHAR *: arrays, not string literals. */
static CHAR s_mutex_name[] = "rtosal mutex";
static CHAR s_wake_name[] = "rtosal wake";
static CHAR s_semaphore_name[] = "rtosal semaphore";
static CHAR s_queue_name[] = "rtosal queue";
static CHAR s_done_name[] = "rtosal thread done";
static CHAR s_thread_flags_name[] = "rtosal thread flags";
static CHAR s_event_flags_name[] = "rtosal event flags";
static CHAR s_pool_name[] = "rtosal pool";
#if RTOSAL_THREADX_HAS_TIMER
static CHAR s_timer_name[] = "rtosal timer";
#endif

/* The largest ULONG, for size checks in 64-bit arithmetic. */
#define RTOSAL_TX_ULONG_MAX ((uint64_t)(ULONG)(~(ULONG)0U))

/* The largest UINT, for the block pool's count. */
#define RTOSAL_TX_UINT_MAX ((uint64_t)(UINT)(~(UINT)0U))

/* The largest queue item in bytes: TX_QUEUE_MESSAGE_MAX_SIZE whole ULONG words. */
#define RTOSAL_TX_ITEM_MAX ((uint32_t)TX_QUEUE_MESSAGE_MAX_SIZE * (uint32_t)sizeof(ULONG))

/* The ticks per second, as the time math wants it. */
#define RTOSAL_TX_RATE ((uint32_t)TX_TIMER_TICKS_PER_SECOND)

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

#if RTOSAL_THREADX_HAS_TIME_MS
uint32_t rtosal_threadx_time_ms(void)
{
  const ULONG ticks = tx_time_get();
  uint32_t ms;

  if ((sizeof(ULONG) <= sizeof(uint32_t)) && (RTOSAL_TX_RATE != 0U) &&
      ((1000U % RTOSAL_TX_RATE) == 0U))
  {
    /* Exact modulo 2^32: the clock's wrap at 2^32 ticks is a whole multiple of 2^32 ms. */
    ms = (uint32_t)ticks * (1000U / RTOSAL_TX_RATE);
  }
  else
  {
    /* A 64-bit ULONG doesn't wrap in practice: clean at any rate. A 32-bit one at a rate that
     * doesn't divide 1000 jumps once every 2^32 ticks (docs/threadx.md). */
    ms = (uint32_t)rtosal_ticks_to_ms64((uint64_t)ticks, RTOSAL_TX_RATE);
  }

  return ms;
}

uint32_t rtosal_threadx_time_ms_from_isr(void)
{
  return rtosal_threadx_time_ms(); /* tx_time_get() is allowed from an interrupt */
}
#endif

/* ---- Flags: the common part of event flags and thread flags ------------------------------- */

/* ThreadX's get option for a flag-wait mode: false for a bit other than ALL and CLEAR. */
static bool flags_option(uint32_t mode, UINT *option)
{
  const bool clear = ((mode & RTOSAL_FLAGS_CLEAR) != 0U);
  bool ok = false;

  if ((mode & ~(RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR)) == 0U)
  {
    if ((mode & RTOSAL_FLAGS_ALL) != 0U)
    {
      *option = clear ? TX_AND_CLEAR : TX_AND;
    }
    else
    {
      *option = clear ? TX_OR_CLEAR : TX_OR;
    }
    ok = true;
  }

  return ok;
}

/* ORs bits 1-32 into a group: true when done. */
static bool flags_set(TX_EVENT_FLAGS_GROUP *group, uint32_t bits)
{
  bool done = false;

  if (bits != 0U)
  {
    done = (tx_event_flags_set(group, (ULONG)bits, TX_OR) == TX_SUCCESS);
  }

  return done;
}

/* Clears bits in a group (ANDs the rest in, which is allowed from an interrupt too). */
static bool flags_clear(TX_EVENT_FLAGS_GROUP *group, uint32_t bits)
{
  bool done = false;

  if (bits != 0U)
  {
    done = (tx_event_flags_set(group, ~(ULONG)bits, TX_AND) == TX_SUCCESS);
  }

  return done;
}

/* A group's bits now; 0 on a ThreadX error. */
static uint32_t flags_get(TX_EVENT_FLAGS_GROUP *group)
{
  ULONG current = 0U;
  uint32_t bits = 0U;

  if (tx_event_flags_info_get(group, TX_NULL, &current, TX_NULL, TX_NULL, TX_NULL) ==
      TX_SUCCESS)
  {
    bits = (uint32_t)current; /* only bits 0-31 are ever set */
  }

  return bits;
}

/* Waits on a group; ThreadX checks and clears atomically, and clears only the bits asked for.
 * *got is the group's bits at that moment, masked to the bits asked for; 0 on false. */
static bool flags_wait(TX_EVENT_FLAGS_GROUP *group, uint32_t bits, uint32_t mode, uint32_t ms,
                       uint32_t *got)
{
  ULONG actual = 0U;
  UINT option = TX_OR;
  bool done = false;

  if ((bits != 0U) && flags_option(mode, &option))
  {
    if (tx_event_flags_get(group, (ULONG)bits, option, &actual, ticks_timeout(ms)) == TX_SUCCESS)
    {
      done = true;
    }
  }
  if (got != NULL)
  {
    *got = done ? ((uint32_t)actual & bits) : 0U;
  }

  return done;
}

/* Deletes a group no thread waits on: false while one does (ThreadX would end its wait). */
static bool flags_delete(TX_EVENT_FLAGS_GROUP *group)
{
  ULONG waiting = 1U;
  bool done = false;

  if (tx_event_flags_info_get(group, TX_NULL, TX_NULL, TX_NULL, &waiting, TX_NULL) == TX_SUCCESS)
  {
    if (waiting == 0U)
    {
      done = (tx_event_flags_delete(group) == TX_SUCCESS);
    }
  }

  return done;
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
    /* Blocked senders are resumed with success and their items dropped: docs/threadx.md. */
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

/* Creates the thread in @p storage: the thread (suspended), its done semaphore, its flags,
 * then the resume, so the record is complete before the thread first runs, even when it is
 * more urgent than the caller and runs inside the resume. A failure undoes in reverse;
 * @p stuck is set when that couldn't finish (ThreadX refuses deletes in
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
  bool has_flags = false;
  bool undone = true;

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
    has_flags = (tx_event_flags_create(&storage->flags, s_thread_flags_name) == TX_SUCCESS);
  }
  if (has_flags)
  {
    if (tx_thread_resume(&storage->thread) == TX_SUCCESS)
    {
      thread = storage;
    }
    else
    {
      undone = (tx_event_flags_delete(&storage->flags) == TX_SUCCESS);
    }
  }
  if (has_done && (thread == NULL) && undone)
  {
    undone = (tx_semaphore_delete(&storage->done) == TX_SUCCESS);
  }
  if (created && (thread == NULL) && undone)
  {
    undone = thread_end(&storage->thread);
  }
  if (!undone)
  {
    *stuck = true;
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
       * done and returning). Its flags and the semaphore go before the thread, so if the
       * first delete is refused the thread is only terminated and a later call can finish. */
      if (tx_thread_terminate(&thread->thread) == TX_SUCCESS)
      {
        if (tx_event_flags_delete(&thread->flags) == TX_SUCCESS)
        {
          if (tx_semaphore_delete(&thread->done) == TX_SUCCESS)
          {
            done = (tx_thread_delete(&thread->thread) == TX_SUCCESS);
          }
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
  UINT status;
  bool done = false;

  if (thread != NULL)
  {
    /* TX_SUSPEND_LIFTED: the thread was suspended while it waits and its wait hasn't ended;
     * the resume cancelled that suspension. TX_RESUME_ERROR if it isn't suspended. */
    status = tx_thread_resume(&thread->thread);
    done = (status == TX_SUCCESS) || (status == TX_SUSPEND_LIFTED);
  }

  return done;
}

/* ---- Event flags -------------------------------------------------------------------------- */

rtosal_threadx_event_flags_t *rtosal_threadx_event_flags_create_static(
  rtosal_threadx_event_flags_t *storage)
{
  rtosal_threadx_event_flags_t *flags = NULL;

  if (storage != NULL)
  {
    if (tx_event_flags_create(storage, s_event_flags_name) == TX_SUCCESS)
    {
      flags = storage;
    }
  }

  return flags;
}

bool rtosal_threadx_event_flags_delete_static(rtosal_threadx_event_flags_t *flags)
{
  bool done = false;

  if (flags != NULL)
  {
    done = flags_delete(flags);
  }

  return done;
}

rtosal_threadx_event_flags_t *rtosal_threadx_event_flags_create_heap(TX_BYTE_POOL *pool)
{
  VOID *memory = TX_NULL;
  rtosal_threadx_event_flags_t *flags = NULL;

  if (pool != NULL)
  {
    if (tx_byte_allocate(pool, &memory, (ULONG)sizeof(rtosal_threadx_event_flags_t),
                         TX_NO_WAIT) == TX_SUCCESS)
    {
      flags = rtosal_threadx_event_flags_create_static((rtosal_threadx_event_flags_t *)memory);
      if (flags == NULL)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return flags;
}

bool rtosal_threadx_event_flags_delete_heap(rtosal_threadx_event_flags_t *flags)
{
  bool done = false;

  if (rtosal_threadx_event_flags_delete_static(flags))
  {
    done = (tx_byte_release(flags) == TX_SUCCESS);
  }

  return done;
}

bool rtosal_threadx_event_flags_set(rtosal_threadx_event_flags_t *flags, uint32_t bits)
{
  bool done = false;

  if (flags != NULL)
  {
    done = flags_set(flags, bits);
  }

  return done;
}

bool rtosal_threadx_event_flags_set_from_isr(rtosal_threadx_event_flags_t *flags, uint32_t bits)
{
  return rtosal_threadx_event_flags_set(flags, bits); /* tx_event_flags_set() is ISR-safe */
}

bool rtosal_threadx_event_flags_clear(rtosal_threadx_event_flags_t *flags, uint32_t bits)
{
  bool done = false;

  if (flags != NULL)
  {
    done = flags_clear(flags, bits);
  }

  return done;
}

uint32_t rtosal_threadx_event_flags_get(rtosal_threadx_event_flags_t *flags)
{
  uint32_t bits = 0U;

  if (flags != NULL)
  {
    bits = flags_get(flags);
  }

  return bits;
}

bool rtosal_threadx_event_flags_wait(rtosal_threadx_event_flags_t *flags, uint32_t bits,
                                     uint32_t mode, uint32_t ms, uint32_t *got)
{
  bool done = false;

  if (flags != NULL)
  {
    done = flags_wait(flags, bits, mode, ms, got);
  }
  else if (got != NULL)
  {
    *got = 0U;
  }
  else
  {
    /* nothing to report */
  }

  return done;
}

/* ---- Thread flags: each thread's record holds a group ------------------------------------- */

bool rtosal_threadx_thread_flags_set(rtosal_threadx_thread_t *thread, uint32_t bits)
{
  bool done = false;

  if (thread != NULL)
  {
    done = flags_set(&thread->flags, bits);
  }

  return done;
}

bool rtosal_threadx_thread_flags_set_from_isr(rtosal_threadx_thread_t *thread, uint32_t bits)
{
  return rtosal_threadx_thread_flags_set(thread, bits); /* tx_event_flags_set() is ISR-safe */
}

bool rtosal_threadx_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms, uint32_t *got)
{
  rtosal_threadx_thread_t *self = rtosal_threadx_thread_self();
  bool done = false;

  if (self != NULL)
  {
    done = flags_wait(&self->flags, bits, mode, ms, got);
  }
  else if (got != NULL)
  {
    *got = 0U;
  }
  else
  {
    /* nothing to report */
  }

  return done;
}

bool rtosal_threadx_thread_flags_clear(uint32_t bits)
{
  rtosal_threadx_thread_t *self = rtosal_threadx_thread_self();
  bool done = false;

  if (self != NULL)
  {
    done = flags_clear(&self->flags, bits);
  }

  return done;
}

uint32_t rtosal_threadx_thread_flags_get(void)
{
  rtosal_threadx_thread_t *self = rtosal_threadx_thread_self();
  uint32_t bits = 0U;

  if (self != NULL)
  {
    bits = flags_get(&self->flags);
  }

  return bits;
}

/* ---- Software timers ---------------------------------------------------------------------- */

#if RTOSAL_THREADX_HAS_TIMER

/* A live timer's magic word ("RTLT"), cleared by delete. */
#define RTOSAL_TX_TIMER_MAGIC 0x52544C54U

/* The record's state: whether delete has started (ThreadX itself says whether it runs). */
#define RTOSAL_TX_TIMER_LIVE 1U
#define RTOSAL_TX_TIMER_DELETING 2U

/* A period in ticks: rounded up, at least one; false for 0 or more than a ULONG holds. */
static bool timer_ticks(uint32_t period_ms, ULONG *ticks)
{
  const uint64_t rounded = (((uint64_t)period_ms * (uint64_t)RTOSAL_TX_RATE) + 999U) / 1000U;
  bool ok = false;

  if ((period_ms != 0U) && (rounded <= RTOSAL_TX_ULONG_MAX))
  {
    *ticks = (rounded == 0U) ? (ULONG)1U : (ULONG)rounded;
    ok = true;
  }

  return ok;
}

/* A timer made by the helpers whose delete hasn't started. */
static bool timer_ok(const rtosal_threadx_timer_t *timer)
{
  bool ok = false;

  if (timer != NULL)
  {
    ok = (timer->magic == RTOSAL_TX_TIMER_MAGIC) && (timer->state == RTOSAL_TX_TIMER_LIVE);
  }

  return ok;
}

/* Every timer's expiry function. ThreadX passes only a ULONG (narrower than a pointer on some
 * 64-bit ports, x86_64 Linux's among them), so the record is found from the internal timer
 * being expired, set just before this call (in the timer thread, or the timer interrupt with
 * TX_TIMER_PROCESS_IN_ISR). */
static VOID timer_expired(ULONG input)
{
  TX_TIMER_INTERNAL *internal = _tx_timer_expired_timer_ptr;
  const rtosal_threadx_timer_t *timer;

  (void)input;
  if (internal != TX_NULL)
  {
    /* The record starts with its TX_TIMER (as ThreadX's TX_USER_TIMER_POINTER_GET). */
    timer = (const rtosal_threadx_timer_t *)(const VOID *)((UCHAR *)internal -
                                                           offsetof(TX_TIMER,
                                                                    tx_timer_internal));
    if (timer->magic == RTOSAL_TX_TIMER_MAGIC)
    {
      timer->fn(timer->arg);
    }
  }
}

/* Deactivates the timer, gives it the period (ThreadX changes only an inactive timer) and,
 * when activate is set, activates it: true when every call succeeded. */
static bool timer_change(rtosal_threadx_timer_t *timer, ULONG ticks, bool activate)
{
  bool done = false;

  if (tx_timer_deactivate(&timer->timer) == TX_SUCCESS)
  {
    if (tx_timer_change(&timer->timer, ticks, timer->periodic ? ticks : 0U) == TX_SUCCESS)
    {
      done = activate ? (tx_timer_activate(&timer->timer) == TX_SUCCESS) : true;
    }
  }

  return done;
}

rtosal_threadx_timer_t *rtosal_threadx_timer_create_static(rtosal_threadx_timer_t *storage,
                                                           rtosal_timer_fn_t fn, void *arg,
                                                           uint32_t period_ms, bool periodic)
{
  rtosal_threadx_timer_t *timer = NULL;
  ULONG ticks = 0U;

  if ((storage != NULL) && (fn != NULL) && timer_ticks(period_ms, &ticks))
  {
    /* Created stopped. The record is filled only once ThreadX created it (see semaphores);
     * nothing expires before a start. */
    if (tx_timer_create(&storage->timer, s_timer_name, timer_expired, 0U, ticks,
                        periodic ? ticks : 0U, TX_NO_ACTIVATE) == TX_SUCCESS)
    {
      storage->fn = fn;
      storage->arg = arg;
      storage->period = ticks;
      storage->periodic = periodic;
      storage->state = RTOSAL_TX_TIMER_LIVE;
      storage->magic = RTOSAL_TX_TIMER_MAGIC;
      timer = storage;
    }
  }

  return timer;
}

bool rtosal_threadx_timer_delete_static(rtosal_threadx_timer_t *timer)
{
  bool done = false;

  if (timer != NULL)
  {
    if (timer->magic == RTOSAL_TX_TIMER_MAGIC)
    {
      /* From here on only delete may follow, even if ThreadX refuses this one. */
      timer->state = RTOSAL_TX_TIMER_DELETING;
      if (tx_timer_deactivate(&timer->timer) == TX_SUCCESS)
      {
        if (tx_timer_delete(&timer->timer) == TX_SUCCESS)
        {
          timer->magic = 0U;
          done = true;
        }
      }
    }
  }

  return done;
}

rtosal_threadx_timer_t *rtosal_threadx_timer_create_heap(TX_BYTE_POOL *pool,
                                                         rtosal_timer_fn_t fn, void *arg,
                                                         uint32_t period_ms, bool periodic)
{
  VOID *memory = TX_NULL;
  rtosal_threadx_timer_t *timer = NULL;
  ULONG ticks = 0U;

  if ((pool != NULL) && (fn != NULL) && timer_ticks(period_ms, &ticks))
  {
    if (tx_byte_allocate(pool, &memory, (ULONG)sizeof(rtosal_threadx_timer_t), TX_NO_WAIT) ==
        TX_SUCCESS)
    {
      timer = rtosal_threadx_timer_create_static((rtosal_threadx_timer_t *)memory, fn, arg,
                                                 period_ms, periodic);
      if (timer == NULL)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return timer;
}

bool rtosal_threadx_timer_delete_heap(rtosal_threadx_timer_t *timer)
{
  bool done = false;

  if (rtosal_threadx_timer_delete_static(timer))
  {
    done = (tx_byte_release(timer) == TX_SUCCESS);
  }

  return done;
}

bool rtosal_threadx_timer_start(rtosal_threadx_timer_t *timer)
{
  bool done = false;

  if (timer_ok(timer))
  {
    done = timer_change(timer, timer->period, true);
  }

  return done;
}

bool rtosal_threadx_timer_stop(rtosal_threadx_timer_t *timer)
{
  bool done = false;

  if (timer_ok(timer))
  {
    done = (tx_timer_deactivate(&timer->timer) == TX_SUCCESS); /* also when inactive */
  }

  return done;
}

bool rtosal_threadx_timer_set_period(rtosal_threadx_timer_t *timer, uint32_t period_ms)
{
  UINT active = TX_FALSE;
  ULONG ticks = 0U;
  bool done = false;

  if (timer_ok(timer) && timer_ticks(period_ms, &ticks))
  {
    if (tx_timer_info_get(&timer->timer, TX_NULL, &active, TX_NULL, TX_NULL, TX_NULL) ==
        TX_SUCCESS)
    {
      /* A running timer restarts from now; a stopped one stays stopped. */
      done = timer_change(timer, ticks, active == TX_TRUE);
      if (done)
      {
        timer->period = ticks;
      }
    }
  }

  return done;
}

bool rtosal_threadx_timer_is_active(rtosal_threadx_timer_t *timer)
{
  UINT active = TX_FALSE;
  bool running = false;

  if ((timer != NULL) && (timer->magic == RTOSAL_TX_TIMER_MAGIC))
  {
    if (tx_timer_info_get(&timer->timer, TX_NULL, &active, TX_NULL, TX_NULL, TX_NULL) ==
        TX_SUCCESS)
    {
      running = (active == TX_TRUE);
    }
  }

  return running;
}

#endif /* RTOSAL_THREADX_HAS_TIMER */

/* ---- Block pools -------------------------------------------------------------------------- */

/* The bytes of ThreadX's pointer before each block. */
#define RTOSAL_TX_POOL_HEADER ((uint64_t)sizeof(UCHAR *))

/* A pool made by the helpers and not deleted (delete clears count). */
static bool pool_ok(const rtosal_threadx_pool_t *pool)
{
  bool ok = false;

  if (pool != NULL)
  {
    ok = (pool->count != 0U);
  }

  return ok;
}

/* The pool's buffer bytes after the pad: count strides, checked against ThreadX's types and
 * uint32_t (the record keeps the stride as one). 0 for a size out of the limits. */
static uint64_t pool_bytes(uint32_t block_size, uint32_t count)
{
  const uint64_t stride = (uint64_t)RTOSAL_THREADX_POOL_STRIDE((uint64_t)block_size);
  const uint64_t bytes = stride * (uint64_t)count;
  uint64_t fits = 0U;

  if ((block_size != 0U) && (count != 0U) && ((uint32_t)(UINT)count == count) &&
      (stride <= RTOSAL_TX_UINT_MAX) && (stride <= (uint64_t)UINT32_MAX) &&
      (bytes <= RTOSAL_TX_ULONG_MAX) && (bytes <= (uint64_t)UINT32_MAX))
  {
    fits = bytes; /* both factors fit 32 bits, so the product can't wrap 64 */
  }

  return fits;
}

/* Creates ThreadX's pool at @p start (start + the pointer is aligned): blocks of stride minus
 * the pointer, so ThreadX's own rounding keeps every block aligned; then checks it made all
 * @p count blocks. @p stuck as thread_start(). */
static rtosal_threadx_pool_t *pool_start(rtosal_threadx_pool_t *storage, UCHAR *start,
                                         uint32_t block_size, uint32_t count, bool *stuck)
{
  const uint64_t stride = (uint64_t)RTOSAL_THREADX_POOL_STRIDE((uint64_t)block_size);
  rtosal_threadx_pool_t *pool = NULL;
  ULONG total = 0U;

  *stuck = false;
  if (tx_block_pool_create(&storage->pool, s_pool_name, (ULONG)(stride - RTOSAL_TX_POOL_HEADER),
                           start, (ULONG)(stride * (uint64_t)count)) == TX_SUCCESS)
  {
    if ((tx_block_pool_info_get(&storage->pool, TX_NULL, TX_NULL, &total, TX_NULL, TX_NULL,
                                TX_NULL) == TX_SUCCESS) && (total == (ULONG)count))
    {
      /* stored only once ThreadX created it (see semaphores) */
      storage->first = start + sizeof(UCHAR *);
      storage->stride = (uint32_t)stride;
      storage->count = count;
      pool = storage;
    }
    else if (tx_block_pool_delete(&storage->pool) != TX_SUCCESS)
    {
      *stuck = true;
    }
    else
    {
      /* a port whose rounding differs: deleted, NULL */
    }
  }

  return pool;
}

rtosal_threadx_pool_t *rtosal_threadx_pool_create_static(rtosal_threadx_pool_t *storage,
                                                         rtosal_threadx_pool_word_t *buffer,
                                                         uint32_t buffer_words,
                                                         uint32_t block_size, uint32_t count)
{
  const uint64_t bytes = pool_bytes(block_size, count);
  rtosal_threadx_pool_t *pool = NULL;
  bool stuck = false;

  if ((storage != NULL) && (buffer != NULL) && (bytes != 0U) &&
      (((uintptr_t)buffer % RTOSAL_THREADX_POOL_ALIGN) == 0U))
  {
    /* The buffer is aligned, so the pad is the constant one RTOSAL_THREADX_POOL_WORDS counts. */
    if (((uint64_t)RTOSAL_THREADX_POOL_PAD + bytes) <=
        ((uint64_t)buffer_words * (uint64_t)sizeof(rtosal_threadx_pool_word_t)))
    {
      pool = pool_start(storage, (UCHAR *)buffer + RTOSAL_THREADX_POOL_PAD, block_size, count,
                        &stuck);
    }
  }

  return pool;
}

bool rtosal_threadx_pool_delete_static(rtosal_threadx_pool_t *pool)
{
  ULONG waiting = 1U;
  bool done = false;

  if (pool_ok(pool))
  {
    /* False while a thread waits in alloc (ThreadX would end its wait). */
    if ((tx_block_pool_info_get(&pool->pool, TX_NULL, TX_NULL, TX_NULL, TX_NULL, &waiting,
                                TX_NULL) == TX_SUCCESS) && (waiting == 0U))
    {
      if (tx_block_pool_delete(&pool->pool) == TX_SUCCESS)
      {
        pool->count = 0U;
        done = true;
      }
    }
  }

  return done;
}

rtosal_threadx_pool_t *rtosal_threadx_pool_create_heap(TX_BYTE_POOL *byte_pool,
                                                       uint32_t block_size, uint32_t count)
{
  const uint64_t bytes = pool_bytes(block_size, count);
  const uint64_t total = (uint64_t)sizeof(rtosal_threadx_pool_t) +
                         (uint64_t)RTOSAL_THREADX_POOL_ALIGN + bytes;
  VOID *memory = TX_NULL;
  rtosal_threadx_pool_t *pool = NULL;
  UCHAR *base;
  uintptr_t pad;
  bool stuck = false;

  if ((byte_pool != NULL) && (bytes != 0U) && (total <= RTOSAL_TX_ULONG_MAX))
  {
    if (tx_byte_allocate(byte_pool, &memory, (ULONG)total, TX_NO_WAIT) == TX_SUCCESS)
    {
      /* tx_byte_allocate() aligns only to ALIGN_TYPE, so the pad comes from the actual
       * address: the first block after its pointer is aligned. */
      base = (UCHAR *)memory + sizeof(rtosal_threadx_pool_t);
      pad = (RTOSAL_THREADX_POOL_ALIGN -
             (((uintptr_t)base + sizeof(UCHAR *)) % RTOSAL_THREADX_POOL_ALIGN)) %
            RTOSAL_THREADX_POOL_ALIGN;
      pool = pool_start((rtosal_threadx_pool_t *)memory, base + pad, block_size, count, &stuck);
      if ((pool == NULL) && !stuck)
      {
        (void)tx_byte_release(memory);
      }
    }
  }

  return pool;
}

bool rtosal_threadx_pool_delete_heap(rtosal_threadx_pool_t *pool)
{
  bool done = false;

  /* The record starts the block that holds the buffer too. */
  if (rtosal_threadx_pool_delete_static(pool))
  {
    done = (tx_byte_release(pool) == TX_SUCCESS);
  }

  return done;
}

/* Allocates without the timeout conversion. */
static void *pool_take(rtosal_threadx_pool_t *pool, ULONG wait)
{
  VOID *block = TX_NULL;
  void *taken = NULL;

  if (pool_ok(pool))
  {
    if (tx_block_allocate(&pool->pool, &block, wait) == TX_SUCCESS)
    {
      taken = block;
    }
  }

  return taken;
}

void *rtosal_threadx_pool_alloc(rtosal_threadx_pool_t *pool, uint32_t ms)
{
  return pool_take(pool, ticks_timeout(ms));
}

void *rtosal_threadx_pool_alloc_from_isr(rtosal_threadx_pool_t *pool)
{
  return pool_take(pool, TX_NO_WAIT);
}

bool rtosal_threadx_pool_free(rtosal_threadx_pool_t *pool, void *block)
{
  uintptr_t offset;
  bool done = false;

  if (pool_ok(pool) && (block != NULL))
  {
    /* Range and stride first: ThreadX reads the pool from the pointer before the block. */
    if ((uintptr_t)block >= (uintptr_t)pool->first)
    {
      offset = (uintptr_t)block - (uintptr_t)pool->first;
      if ((offset < ((uintptr_t)pool->stride * (uintptr_t)pool->count)) &&
          ((offset % pool->stride) == 0U))
      {
        done = (tx_block_release(block) == TX_SUCCESS);
      }
    }
  }

  return done;
}

bool rtosal_threadx_pool_free_from_isr(rtosal_threadx_pool_t *pool, void *block)
{
  return rtosal_threadx_pool_free(pool, block); /* tx_block_release() is ISR-safe */
}

uint32_t rtosal_threadx_pool_available(rtosal_threadx_pool_t *pool)
{
  ULONG available = 0U;
  uint32_t count = 0U;

  if (pool_ok(pool))
  {
    if (tx_block_pool_info_get(&pool->pool, TX_NULL, &available, TX_NULL, TX_NULL, TX_NULL,
                               TX_NULL) == TX_SUCCESS)
    {
      count = (uint32_t)available; /* at most count, a uint32_t */
    }
  }

  return count;
}
