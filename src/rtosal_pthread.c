/**
 * @file rtosal_pthread.c
 * @brief OpenRTOSAL with POSIX threads (see rtosal_pthread.h).
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* clock_gettime(), pthread_condattr_setclock(),
                                   pthread_attr_setstack() in C99 */
#endif

#include <errno.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "rtosal_pthread.h"

#if defined(__APPLE__)
#define RTOSAL_PTHREAD_CLOCK CLOCK_REALTIME /* no pthread_condattr_setclock() */
#else
#define RTOSAL_PTHREAD_CLOCK CLOCK_MONOTONIC
#endif

/* The first 4 bytes of each live object (part of no pthread object's usual contents). */
#define RTOSAL_PTHREAD_MAGIC_MUTEX 0x52544C58U
#define RTOSAL_PTHREAD_MAGIC_SEMAPHORE 0x52544C54U
#define RTOSAL_PTHREAD_MAGIC_QUEUE 0x52544C50U

/** Whether the waited-for state holds, read under the object's lock. */
typedef bool (*rtosal_pthread_ready_fn)(const void *object);

/* ------------------------------------------------------------------------------------- */
/*  Shared parts                                                                          */
/* ------------------------------------------------------------------------------------- */

/* True if @p object starts with @p magic. Read with memcpy(): it may be a raw pthread object
 * whose first bytes have another type. */
static bool has_magic(const void *object, uint32_t magic)
{
  uint32_t value = 0U;
  bool match = false;

  if (object != NULL)
  {
    (void)memcpy(&value, object, sizeof(value));
    match = (value == magic);
  }

  return match;
}

/* A condition variable whose timed waits run on RTOSAL_PTHREAD_CLOCK. */
static bool cond_init(pthread_cond_t *cond)
{
  pthread_condattr_t attr;
  bool ready = false;

  if (pthread_condattr_init(&attr) == 0)
  {
#if !defined(__APPLE__)
    bool clock_set = (pthread_condattr_setclock(&attr, RTOSAL_PTHREAD_CLOCK) == 0);
#else
    bool clock_set = true;
#endif

    if (clock_set && (pthread_cond_init(cond, &attr) == 0))
    {
      ready = true;
    }
    (void)pthread_condattr_destroy(&attr);
  }

  return ready;
}

/* A mutex and a condition variable; false, with nothing left set up, on failure. */
static bool pair_init(pthread_mutex_t *mutex, pthread_cond_t *cond)
{
  bool ready = false;

  if (pthread_mutex_init(mutex, NULL) == 0)
  {
    if (cond_init(cond))
    {
      ready = true;
    }
    else
    {
      (void)pthread_mutex_destroy(mutex); /* undo what was set up */
    }
  }

  return ready;
}

/* End both: true when both ended. */
static bool pair_destroy(pthread_mutex_t *mutex, pthread_cond_t *cond)
{
  bool cond_done = (pthread_cond_destroy(cond) == 0);
  bool mutex_done = (pthread_mutex_destroy(mutex) == 0);

  return cond_done && mutex_done;
}

/* The time @p ms from now on RTOSAL_PTHREAD_CLOCK; false if the clock can't be read. */
static bool deadline_after(uint32_t ms, struct timespec *deadline)
{
  bool ready = (clock_gettime(RTOSAL_PTHREAD_CLOCK, deadline) == 0);

  if (ready)
  {
    deadline->tv_sec += (time_t)(ms / 1000U);
    deadline->tv_nsec += (long)(ms % 1000U) * 1000000L;
    if (deadline->tv_nsec >= 1000000000L)
    {
      deadline->tv_sec += 1;
      deadline->tv_nsec -= 1000000000L;
    }
  }

  return ready;
}

/* With @p mutex held: true once ready(object) holds, waiting on @p cond up to @p ms for it
 * (RTOSAL_NO_WAIT: not at all; RTOSAL_WAIT_FOREVER: no deadline). A wake-up that finds it
 * still not ready waits again, until the deadline. After a timeout it is checked once more,
 * since a waiter that timed out may have taken the signal meant for it; any other error gives
 * false. *waiters counts the threads in here, for the delete checks. */
static bool wait_until(pthread_cond_t *cond, pthread_mutex_t *mutex, uint32_t *waiters,
                       uint32_t ms, rtosal_pthread_ready_fn ready, const void *object)
{
  bool ok = ready(object);

  if (!ok && (ms != RTOSAL_NO_WAIT))
  {
    struct timespec deadline;
    bool forever = (ms == RTOSAL_WAIT_FOREVER);
    int rc = 0;

    if (!forever && !deadline_after(ms, &deadline))
    {
      rc = EINVAL; /* no clock: an error, not a timeout */
    }
    *waiters += 1U;
    while (!ok && (rc == 0))
    {
      if (forever)
      {
        rc = pthread_cond_wait(cond, mutex);
      }
      else
      {
        rc = pthread_cond_timedwait(cond, mutex, &deadline);
      }
      if ((rc == 0) || (rc == ETIMEDOUT))
      {
        ok = ready(object);
      }
    }
    *waiters -= 1U;
  }

  return ok;
}

/* ------------------------------------------------------------------------------------- */
/*  Mutexes                                                                               */
/* ------------------------------------------------------------------------------------- */

static bool mutex_is_free(const void *object)
{
  return ((const rtosal_pthread_mutex_t *)object)->depth == 0U;
}

static bool mutex_take(rtosal_pthread_mutex_t *mutex, uint32_t ms)
{
  bool locked = false;

  if (has_magic(mutex, RTOSAL_PTHREAD_MAGIC_MUTEX) && (pthread_mutex_lock(&mutex->lock) == 0))
  {
    pthread_t self = pthread_self();

    if ((mutex->depth > 0U) && (pthread_equal(mutex->owner, self) != 0))
    {
      /* Its owner again: counted if recursive, else refused (no deadlock). */
      if (mutex->recursive && (mutex->depth < UINT32_MAX))
      {
        mutex->depth++;
        locked = true;
      }
    }
    else if (wait_until(&mutex->cond, &mutex->lock, &mutex->waiters, ms, mutex_is_free, mutex))
    {
      mutex->owner = self;
      mutex->depth = 1U;
      locked = true;
    }
    else
    {
      /* Not in time, or an error. */
    }
    (void)pthread_mutex_unlock(&mutex->lock);
  }

  return locked;
}

static bool mutex_give(rtosal_pthread_mutex_t *mutex)
{
  bool unlocked = false;

  if (has_magic(mutex, RTOSAL_PTHREAD_MAGIC_MUTEX) && (pthread_mutex_lock(&mutex->lock) == 0))
  {
    if ((mutex->depth > 0U) && (pthread_equal(mutex->owner, pthread_self()) != 0))
    {
      mutex->depth--;
      if ((mutex->depth == 0U) && (mutex->waiters > 0U))
      {
        (void)pthread_cond_signal(&mutex->cond); /* before the lock is released */
      }
      unlocked = true;
    }
    (void)pthread_mutex_unlock(&mutex->lock);
  }

  return unlocked;
}

static rtosal_pthread_mutex_t *mutex_init(rtosal_pthread_mutex_t *storage, bool recursive)
{
  rtosal_pthread_mutex_t *mutex = NULL;

  if (storage != NULL)
  {
    (void)memset(storage, 0, sizeof(*storage));
    if (pair_init(&storage->lock, &storage->cond))
    {
      storage->recursive = recursive;
      storage->magic = RTOSAL_PTHREAD_MAGIC_MUTEX;
      mutex = storage;
    }
  }

  return mutex;
}

static rtosal_pthread_mutex_t *mutex_alloc(bool recursive)
{
  rtosal_pthread_mutex_t *memory = (rtosal_pthread_mutex_t *)malloc(sizeof(*memory));
  rtosal_pthread_mutex_t *mutex = mutex_init(memory, recursive);

  if ((mutex == NULL) && (memory != NULL))
  {
    free(memory);
  }

  return mutex;
}

bool rtosal_pthread_lock(void *mutex, bool take)
{
  bool done;

  if (take)
  {
    done = mutex_take((rtosal_pthread_mutex_t *)mutex, RTOSAL_WAIT_FOREVER);
  }
  else
  {
    done = mutex_give((rtosal_pthread_mutex_t *)mutex);
  }

  return done;
}

bool rtosal_pthread_mutex_lock(rtosal_pthread_mutex_t *mutex, uint32_t ms)
{
  return mutex_take(mutex, ms);
}

bool rtosal_pthread_mutex_unlock(rtosal_pthread_mutex_t *mutex)
{
  return mutex_give(mutex);
}

rtosal_pthread_mutex_t *rtosal_pthread_mutex_create_static(rtosal_pthread_mutex_t *storage)
{
  return mutex_init(storage, false);
}

bool rtosal_pthread_mutex_delete_static(rtosal_pthread_mutex_t *mutex)
{
  bool done = false;

  if (has_magic(mutex, RTOSAL_PTHREAD_MAGIC_MUTEX) && (pthread_mutex_lock(&mutex->lock) == 0))
  {
    bool idle = (mutex->depth == 0U) && (mutex->waiters == 0U);

    if (idle)
    {
      mutex->magic = 0U; /* later calls fail the check */
    }
    (void)pthread_mutex_unlock(&mutex->lock);
    if (idle)
    {
      done = pair_destroy(&mutex->lock, &mutex->cond);
    }
  }

  return done;
}

rtosal_pthread_mutex_t *rtosal_pthread_mutex_create_heap(void)
{
  return mutex_alloc(false);
}

bool rtosal_pthread_mutex_delete_heap(rtosal_pthread_mutex_t *mutex)
{
  bool done = rtosal_pthread_mutex_delete_static(mutex);

  if (done)
  {
    free(mutex);
  }

  return done;
}

bool rtosal_pthread_recursive_lock(void *mutex, bool take)
{
  return rtosal_pthread_lock(mutex, take);
}

bool rtosal_pthread_recursive_mutex_lock(rtosal_pthread_recursive_mutex_t *mutex, uint32_t ms)
{
  return mutex_take(mutex, ms);
}

bool rtosal_pthread_recursive_mutex_unlock(rtosal_pthread_recursive_mutex_t *mutex)
{
  return mutex_give(mutex);
}

rtosal_pthread_recursive_mutex_t *rtosal_pthread_recursive_mutex_create_static(
    rtosal_pthread_recursive_mutex_t *storage)
{
  return mutex_init(storage, true);
}

bool rtosal_pthread_recursive_mutex_delete_static(rtosal_pthread_recursive_mutex_t *mutex)
{
  return rtosal_pthread_mutex_delete_static(mutex);
}

rtosal_pthread_recursive_mutex_t *rtosal_pthread_recursive_mutex_create_heap(void)
{
  return mutex_alloc(true);
}

bool rtosal_pthread_recursive_mutex_delete_heap(rtosal_pthread_recursive_mutex_t *mutex)
{
  return rtosal_pthread_mutex_delete_heap(mutex);
}

/* ------------------------------------------------------------------------------------- */
/*  The wake and the wait                                                                 */
/* ------------------------------------------------------------------------------------- */

void rtosal_pthread_wake(void *wake)
{
  rtosal_pthread_wake_t *w = (rtosal_pthread_wake_t *)wake;

  if ((w != NULL) && (pthread_mutex_lock(&w->mutex) == 0))
  {
    w->pending = true;
    (void)pthread_cond_signal(&w->cond);
    (void)pthread_mutex_unlock(&w->mutex);
  }
}

bool rtosal_pthread_wait(rtosal_pthread_wake_t *wake, uint32_t ms)
{
  struct timespec deadline;
  bool woken = false;

  if ((wake != NULL) && deadline_after((ms == 0U) ? 1U : ms, &deadline) &&
      (pthread_mutex_lock(&wake->mutex) == 0))
  {
    int rc = 0;

    /* Spurious wake-ups wait again, until a wake or the deadline; any other error ends the
     * wait (false, the flag left as it is). */
    while (!wake->pending && (rc == 0))
    {
      rc = pthread_cond_timedwait(&wake->cond, &wake->mutex, &deadline);
    }
    if ((rc == 0) || (rc == ETIMEDOUT))
    {
      woken = wake->pending;
      wake->pending = false;
    }
    (void)pthread_mutex_unlock(&wake->mutex);
  }

  return woken;
}

rtosal_pthread_wake_t *rtosal_pthread_wake_create_static(rtosal_pthread_wake_t *wake)
{
  rtosal_pthread_wake_t *ready = NULL;

  if ((wake != NULL) && pair_init(&wake->mutex, &wake->cond))
  {
    wake->pending = false;
    ready = wake;
  }

  return ready;
}

bool rtosal_pthread_wake_delete_static(rtosal_pthread_wake_t *wake)
{
  bool done = false;

  if (wake != NULL)
  {
    done = pair_destroy(&wake->mutex, &wake->cond);
  }

  return done;
}

rtosal_pthread_wake_t *rtosal_pthread_wake_create_heap(void)
{
  rtosal_pthread_wake_t *memory = (rtosal_pthread_wake_t *)malloc(sizeof(*memory));
  rtosal_pthread_wake_t *wake = rtosal_pthread_wake_create_static(memory);

  if ((wake == NULL) && (memory != NULL))
  {
    free(memory);
  }

  return wake;
}

bool rtosal_pthread_wake_delete_heap(rtosal_pthread_wake_t *wake)
{
  bool done = rtosal_pthread_wake_delete_static(wake);

  if (done)
  {
    free(wake);
  }

  return done;
}

/* ------------------------------------------------------------------------------------- */
/*  Semaphores                                                                            */
/* ------------------------------------------------------------------------------------- */

static bool semaphore_has_count(const void *object)
{
  return ((const rtosal_pthread_semaphore_t *)object)->count > 0U;
}

rtosal_pthread_semaphore_t *rtosal_pthread_semaphore_create_static(
    rtosal_pthread_semaphore_t *storage, uint32_t max, uint32_t initial)
{
  rtosal_pthread_semaphore_t *semaphore = NULL;

  if ((storage != NULL) && (max > 0U) && (initial <= max))
  {
    (void)memset(storage, 0, sizeof(*storage));
    if (pair_init(&storage->lock, &storage->cond))
    {
      storage->count = initial;
      storage->max = max;
      storage->magic = RTOSAL_PTHREAD_MAGIC_SEMAPHORE;
      semaphore = storage;
    }
  }

  return semaphore;
}

bool rtosal_pthread_semaphore_delete_static(rtosal_pthread_semaphore_t *semaphore)
{
  bool done = false;

  if (has_magic(semaphore, RTOSAL_PTHREAD_MAGIC_SEMAPHORE) &&
      (pthread_mutex_lock(&semaphore->lock) == 0))
  {
    bool idle = (semaphore->waiters == 0U);

    if (idle)
    {
      semaphore->magic = 0U;
    }
    (void)pthread_mutex_unlock(&semaphore->lock);
    if (idle)
    {
      done = pair_destroy(&semaphore->lock, &semaphore->cond);
    }
  }

  return done;
}

rtosal_pthread_semaphore_t *rtosal_pthread_semaphore_create_heap(uint32_t max, uint32_t initial)
{
  rtosal_pthread_semaphore_t *semaphore = NULL;

  if ((max > 0U) && (initial <= max))
  {
    rtosal_pthread_semaphore_t *memory =
        (rtosal_pthread_semaphore_t *)malloc(sizeof(rtosal_pthread_semaphore_t));

    semaphore = rtosal_pthread_semaphore_create_static(memory, max, initial);
    if ((semaphore == NULL) && (memory != NULL))
    {
      free(memory);
    }
  }

  return semaphore;
}

bool rtosal_pthread_semaphore_delete_heap(rtosal_pthread_semaphore_t *semaphore)
{
  bool done = rtosal_pthread_semaphore_delete_static(semaphore);

  if (done)
  {
    free(semaphore);
  }

  return done;
}

bool rtosal_pthread_semaphore_give(rtosal_pthread_semaphore_t *semaphore)
{
  bool given = false;

  if (has_magic(semaphore, RTOSAL_PTHREAD_MAGIC_SEMAPHORE) &&
      (pthread_mutex_lock(&semaphore->lock) == 0))
  {
    if (semaphore->count < semaphore->max)
    {
      semaphore->count++;
      if (semaphore->waiters > 0U)
      {
        (void)pthread_cond_signal(&semaphore->cond); /* before the lock is released */
      }
      given = true;
    }
    (void)pthread_mutex_unlock(&semaphore->lock);
  }

  return given;
}

bool rtosal_pthread_semaphore_take(rtosal_pthread_semaphore_t *semaphore, uint32_t ms)
{
  bool taken = false;

  if (has_magic(semaphore, RTOSAL_PTHREAD_MAGIC_SEMAPHORE) &&
      (pthread_mutex_lock(&semaphore->lock) == 0))
  {
    if (wait_until(&semaphore->cond, &semaphore->lock, &semaphore->waiters, ms,
                   semaphore_has_count, semaphore))
    {
      semaphore->count--;
      taken = true;
    }
    (void)pthread_mutex_unlock(&semaphore->lock);
  }

  return taken;
}

uint32_t rtosal_pthread_semaphore_count(rtosal_pthread_semaphore_t *semaphore)
{
  uint32_t count = 0U;

  if (has_magic(semaphore, RTOSAL_PTHREAD_MAGIC_SEMAPHORE) &&
      (pthread_mutex_lock(&semaphore->lock) == 0))
  {
    count = semaphore->count;
    (void)pthread_mutex_unlock(&semaphore->lock);
  }

  return count;
}

/* ------------------------------------------------------------------------------------- */
/*  Queues                                                                                */
/* ------------------------------------------------------------------------------------- */

static bool queue_has_room(const void *object)
{
  const rtosal_pthread_queue_t *queue = (const rtosal_pthread_queue_t *)object;

  return queue->count < queue->length;
}

static bool queue_has_item(const void *object)
{
  return ((const rtosal_pthread_queue_t *)object)->count > 0U;
}

/* Copy @p item behind the newest one; the caller made sure there is room. */
static void queue_put(rtosal_pthread_queue_t *queue, const void *item)
{
  uint32_t room = queue->length - queue->count;
  /* (head + count) mod length, without head + count overflowing */
  uint32_t tail = (queue->head < room) ? (queue->head + queue->count) : (queue->head - room);

  (void)memcpy(&queue->buffer[(size_t)tail * queue->item_size], item, queue->item_size);
  queue->count++;
}

/* Copy the oldest item into @p item; the caller made sure there is one. */
static void queue_copy_oldest(const rtosal_pthread_queue_t *queue, void *item)
{
  (void)memcpy(item, &queue->buffer[(size_t)queue->head * queue->item_size], queue->item_size);
}

/* The sizes' rule: both non-zero, and the items plus @p extra bytes fit in uint32_t. */
static bool queue_sizes_fit(uint32_t item_size, uint32_t length, uint64_t extra)
{
  return (item_size > 0U) && (length > 0U) &&
         ((((uint64_t)item_size * length) + extra) <= (uint64_t)UINT32_MAX);
}

rtosal_pthread_queue_t *rtosal_pthread_queue_create_static(rtosal_pthread_queue_t *storage,
                                                           void *buffer, uint32_t item_size,
                                                           uint32_t length)
{
  rtosal_pthread_queue_t *queue = NULL;

  if ((storage != NULL) && (buffer != NULL) && queue_sizes_fit(item_size, length, 0U))
  {
    (void)memset(storage, 0, sizeof(*storage));
    if (pair_init(&storage->lock, &storage->not_empty))
    {
      if (cond_init(&storage->not_full))
      {
        storage->buffer = (unsigned char *)buffer;
        storage->item_size = item_size;
        storage->length = length;
        storage->magic = RTOSAL_PTHREAD_MAGIC_QUEUE;
        queue = storage;
      }
      else
      {
        (void)pair_destroy(&storage->lock, &storage->not_empty); /* undo what was set up */
      }
    }
  }

  return queue;
}

bool rtosal_pthread_queue_delete_static(rtosal_pthread_queue_t *queue)
{
  bool done = false;

  if (has_magic(queue, RTOSAL_PTHREAD_MAGIC_QUEUE) && (pthread_mutex_lock(&queue->lock) == 0))
  {
    bool idle = (queue->waiters == 0U);

    if (idle)
    {
      queue->magic = 0U;
    }
    (void)pthread_mutex_unlock(&queue->lock);
    if (idle)
    {
      bool full_done = (pthread_cond_destroy(&queue->not_full) == 0);

      done = pair_destroy(&queue->lock, &queue->not_empty) && full_done;
    }
  }

  return done;
}

rtosal_pthread_queue_t *rtosal_pthread_queue_create_heap(uint32_t item_size, uint32_t length)
{
  rtosal_pthread_queue_t *queue = NULL;

  if (queue_sizes_fit(item_size, length, (uint64_t)sizeof(rtosal_pthread_queue_t)))
  {
    /* One block: the control block, then the items. */
    size_t bytes = sizeof(rtosal_pthread_queue_t) + ((size_t)item_size * length);
    unsigned char *memory = (unsigned char *)malloc(bytes);

    if (memory != NULL)
    {
      queue = rtosal_pthread_queue_create_static((rtosal_pthread_queue_t *)(void *)memory,
                                                 &memory[sizeof(rtosal_pthread_queue_t)],
                                                 item_size, length);
      if (queue == NULL)
      {
        free(memory);
      }
    }
  }

  return queue;
}

bool rtosal_pthread_queue_delete_heap(rtosal_pthread_queue_t *queue)
{
  bool done = rtosal_pthread_queue_delete_static(queue);

  if (done)
  {
    free(queue);
  }

  return done;
}

bool rtosal_pthread_queue_send(rtosal_pthread_queue_t *queue, const void *item, uint32_t ms)
{
  bool sent = false;

  if ((item != NULL) && has_magic(queue, RTOSAL_PTHREAD_MAGIC_QUEUE) &&
      (pthread_mutex_lock(&queue->lock) == 0))
  {
    if (wait_until(&queue->not_full, &queue->lock, &queue->waiters, ms, queue_has_room, queue))
    {
      queue_put(queue, item);
      if (queue->waiters > 0U)
      {
        (void)pthread_cond_signal(&queue->not_empty); /* before the lock is released */
      }
      sent = true;
    }
    (void)pthread_mutex_unlock(&queue->lock);
  }

  return sent;
}

bool rtosal_pthread_queue_receive(rtosal_pthread_queue_t *queue, void *item, uint32_t ms)
{
  bool received = false;

  if ((item != NULL) && has_magic(queue, RTOSAL_PTHREAD_MAGIC_QUEUE) &&
      (pthread_mutex_lock(&queue->lock) == 0))
  {
    if (wait_until(&queue->not_empty, &queue->lock, &queue->waiters, ms, queue_has_item, queue))
    {
      queue_copy_oldest(queue, item);
      queue->head = ((queue->head + 1U) == queue->length) ? 0U : (queue->head + 1U);
      queue->count--;
      if (queue->waiters > 0U)
      {
        (void)pthread_cond_signal(&queue->not_full); /* before the lock is released */
      }
      received = true;
    }
    (void)pthread_mutex_unlock(&queue->lock);
  }

  return received;
}

bool rtosal_pthread_queue_peek(rtosal_pthread_queue_t *queue, void *item)
{
  bool peeked = false;

  if ((item != NULL) && has_magic(queue, RTOSAL_PTHREAD_MAGIC_QUEUE) &&
      (pthread_mutex_lock(&queue->lock) == 0))
  {
    if (queue->count > 0U)
    {
      queue_copy_oldest(queue, item);
      peeked = true;
    }
    (void)pthread_mutex_unlock(&queue->lock);
  }

  return peeked;
}

uint32_t rtosal_pthread_queue_count(rtosal_pthread_queue_t *queue)
{
  uint32_t count = 0U;

  if (has_magic(queue, RTOSAL_PTHREAD_MAGIC_QUEUE) && (pthread_mutex_lock(&queue->lock) == 0))
  {
    count = queue->count;
    (void)pthread_mutex_unlock(&queue->lock);
  }

  return count;
}

bool rtosal_pthread_queue_reset(rtosal_pthread_queue_t *queue)
{
  bool done = false;

  if (has_magic(queue, RTOSAL_PTHREAD_MAGIC_QUEUE) && (pthread_mutex_lock(&queue->lock) == 0))
  {
    queue->head = 0U;
    queue->count = 0U;
    if (queue->waiters > 0U)
    {
      (void)pthread_cond_broadcast(&queue->not_full); /* before the lock is released */
    }
    done = true;
    (void)pthread_mutex_unlock(&queue->lock);
  }

  return done;
}

/* Not const, though it only reads *arg: the wake hook's signature (rtosal_wake_fn_t). */
/* cppcheck-suppress constParameterPointer */
void rtosal_pthread_queue_wake(void *arg)
{
  const rtosal_pthread_queue_wake_t *wake = (const rtosal_pthread_queue_wake_t *)arg;

  if ((wake != NULL) && (wake->queue != NULL) && (wake->item != NULL))
  {
    (void)rtosal_pthread_queue_send(wake->queue, wake->item, RTOSAL_NO_WAIT); /* full: dropped */
  }
}

/* ------------------------------------------------------------------------------------- */
/*  Threads                                                                               */
/* ------------------------------------------------------------------------------------- */

/* The key that holds each OpenRTOSAL thread's record, made once by the first create or
 * self(). */
static pthread_once_t s_key_once = PTHREAD_ONCE_INIT;
static pthread_key_t s_key;
static bool s_key_made;

static void key_make(void)
{
  s_key_made = (pthread_key_create(&s_key, NULL) == 0);
}

static bool key_ready(void)
{
  return (pthread_once(&s_key_once, key_make) == 0) && s_key_made;
}

/* True if @p priority is in the range of @p policy. */
static bool priority_in_range(int policy, int priority)
{
  int lowest = sched_get_priority_min(policy);
  int highest = sched_get_priority_max(policy);

  return (lowest != -1) && (highest != -1) && (priority >= lowest) && (priority <= highest);
}

/* Every OpenRTOSAL thread starts here: its record in the key, the entry, then ended. */
static void *thread_start(void *arg)
{
  rtosal_pthread_thread_t *thread = (rtosal_pthread_thread_t *)arg;

  (void)pthread_setspecific(s_key, thread); /* on failure self() is NULL in this thread */
  thread->entry(thread->arg);
  if (pthread_mutex_lock(&thread->lock) == 0)
  {
    thread->ended = true;
    (void)pthread_cond_broadcast(&thread->cond); /* before the lock is released */
    (void)pthread_mutex_unlock(&thread->lock);
  }

  return NULL;
}

/* The attributes: the creator's policy at @p priority, explicitly; the stack in @p stack,
 * or (NULL) from the system, @p stack_bytes 0 its default size. */
static bool thread_attr_set(pthread_attr_t *attr, void *stack, uint32_t stack_bytes,
                            int priority)
{
  struct sched_param param;
  int policy = 0;
  bool set = false;

  (void)memset(&param, 0, sizeof(param));
  if ((pthread_getschedparam(pthread_self(), &policy, &param) == 0) &&
      priority_in_range(policy, priority))
  {
    param.sched_priority = priority;
    set = (pthread_attr_setinheritsched(attr, PTHREAD_EXPLICIT_SCHED) == 0) &&
          (pthread_attr_setschedpolicy(attr, policy) == 0) &&
          (pthread_attr_setschedparam(attr, &param) == 0);
    if (set && (stack != NULL))
    {
      set = (pthread_attr_setstack(attr, stack, (size_t)stack_bytes) == 0);
    }
    else if (set && (stack_bytes > 0U))
    {
      set = (pthread_attr_setstacksize(attr, (size_t)stack_bytes) == 0);
    }
    else
    {
      /* The system's default stack. */
    }
  }

  return set;
}

static rtosal_pthread_thread_t *thread_start_in(rtosal_pthread_thread_t *storage, void *stack,
                                                uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                                void *arg, int priority)
{
  rtosal_pthread_thread_t *thread = NULL;
  pthread_attr_t attr;

  if (key_ready() && pair_init(&storage->lock, &storage->cond))
  {
    if (pthread_attr_init(&attr) == 0)
    {
      if (thread_attr_set(&attr, stack, stack_bytes, priority))
      {
        storage->entry = entry;
        storage->arg = arg;
        storage->ended = false;
        if (pthread_create(&storage->id, &attr, thread_start, storage) == 0)
        {
          thread = storage;
        }
      }
      (void)pthread_attr_destroy(&attr);
    }
    if (thread == NULL)
    {
      (void)pair_destroy(&storage->lock, &storage->cond); /* undo what was set up */
    }
  }

  return thread;
}

rtosal_pthread_thread_t *rtosal_pthread_thread_create_static(rtosal_pthread_thread_t *storage,
                                                             void *stack,
                                                             uint32_t stack_bytes,
                                                             rtosal_thread_fn_t entry,
                                                             void *arg, int priority,
                                                             const char *name)
{
  rtosal_pthread_thread_t *thread = NULL;

  (void)name; /* POSIX keeps no name */
  if ((storage != NULL) && (stack != NULL) && (stack_bytes > 0U) && (entry != NULL))
  {
    thread = thread_start_in(storage, stack, stack_bytes, entry, arg, priority);
  }

  return thread;
}

rtosal_pthread_thread_t *rtosal_pthread_thread_create_heap(uint32_t stack_bytes,
                                                           rtosal_thread_fn_t entry,
                                                           void *arg, int priority,
                                                           const char *name)
{
  rtosal_pthread_thread_t *thread = NULL;

  (void)name;
  if (entry != NULL)
  {
    rtosal_pthread_thread_t *memory =
        (rtosal_pthread_thread_t *)malloc(sizeof(rtosal_pthread_thread_t));

    if (memory != NULL)
    {
      thread = thread_start_in(memory, NULL, stack_bytes, entry, arg, priority);
      if (thread == NULL)
      {
        free(memory);
      }
    }
  }

  return thread;
}

bool rtosal_pthread_thread_delete_static(rtosal_pthread_thread_t *thread)
{
  bool done = false;

  if ((thread != NULL) && (thread != rtosal_pthread_thread_self()) &&
      (pthread_mutex_lock(&thread->lock) == 0))
  {
    bool ended = thread->ended;

    (void)pthread_mutex_unlock(&thread->lock);
    /* Only once it has ended: a thread can't be stopped safely. The one pthread_join(). */
    if (ended && (pthread_join(thread->id, NULL) == 0))
    {
      done = pair_destroy(&thread->lock, &thread->cond);
    }
  }

  return done;
}

bool rtosal_pthread_thread_delete_heap(rtosal_pthread_thread_t *thread)
{
  bool done = rtosal_pthread_thread_delete_static(thread);

  if (done)
  {
    free(thread);
  }

  return done;
}

bool rtosal_pthread_thread_join(rtosal_pthread_thread_t *thread)
{
  bool joined = false;

  if ((thread != NULL) && (thread != rtosal_pthread_thread_self()) &&
      (pthread_mutex_lock(&thread->lock) == 0))
  {
    int rc = 0;

    while (!thread->ended && (rc == 0))
    {
      rc = pthread_cond_wait(&thread->cond, &thread->lock);
    }
    joined = thread->ended;
    (void)pthread_mutex_unlock(&thread->lock);
  }

  return joined;
}

rtosal_pthread_thread_t *rtosal_pthread_thread_self(void)
{
  rtosal_pthread_thread_t *thread = NULL;

  if (key_ready())
  {
    thread = (rtosal_pthread_thread_t *)pthread_getspecific(s_key);
  }

  return thread;
}

bool rtosal_pthread_thread_set_priority(rtosal_pthread_thread_t *thread, int priority)
{
  bool done = false;

  if (thread != NULL)
  {
    struct sched_param param;
    int policy = 0;
    /* Inside the thread its own id comes from pthread_self(): the creator writes thread->id,
     * perhaps only after the thread has started. */
    pthread_t id = (thread == rtosal_pthread_thread_self()) ? pthread_self() : thread->id;

    (void)memset(&param, 0, sizeof(param));
    if ((pthread_getschedparam(id, &policy, &param) == 0) &&
        priority_in_range(policy, priority))
    {
      param.sched_priority = priority;
      done = (pthread_setschedparam(id, policy, &param) == 0);
    }
  }

  return done;
}
