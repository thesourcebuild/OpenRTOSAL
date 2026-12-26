/**
 * @file rtosal_win32.c
 * @brief OpenRTOSAL with Win32 threads (docs/win32.md).
 *
 * SPDX-License-Identifier: MIT
 */

#include <limits.h>
#include <process.h> /* _beginthreadex() */
#include <stdlib.h>
#include <string.h>
#include "rtosal_win32.h"

/* The first 4 bytes of each live object: non-zero multiples of 4, so never an SRWLOCK's
 * state, whose low bits are flags. */
#define RTOSAL_WIN32_MAGIC_MUTEX 0x52544C58U
#define RTOSAL_WIN32_MAGIC_SEMAPHORE 0x52544C54U
#define RTOSAL_WIN32_MAGIC_QUEUE 0x52544C50U
#define RTOSAL_WIN32_MAGIC_EVENT_FLAGS 0x52544C44U
#define RTOSAL_WIN32_MAGIC_TIMER 0x52544C4CU
#define RTOSAL_WIN32_MAGIC_POOL 0x52544C48U

/* A timer's state. */
#define RTOSAL_WIN32_TIMER_STOPPED 0U
#define RTOSAL_WIN32_TIMER_RUNNING 1U
#define RTOSAL_WIN32_TIMER_DELETED 2U

/** Whether the waited-for state holds, read under the object's lock. */
typedef bool (*rtosal_win32_ready_fn)(const void *object);

/* ------------------------------------------------------------------------------------- */
/*  Shared parts                                                                          */
/* ------------------------------------------------------------------------------------- */

/* True if @p object starts with @p magic. Read with memcpy(): it may be a raw SRWLOCK. */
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

/* Microseconds on the performance counter: the clock of rtosal_win32_time_ms64(), which is
 * this / 1000. 0 if it can't be read (from Windows XP on it always can). */
static uint64_t qpc_us(void)
{
  LARGE_INTEGER counter;
  LARGE_INTEGER frequency;
  uint64_t us = 0U;

  if ((QueryPerformanceFrequency(&frequency) != FALSE) &&
      (QueryPerformanceCounter(&counter) != FALSE) && (frequency.QuadPart > 0))
  {
    const uint64_t c = (uint64_t)counter.QuadPart;
    const uint64_t f = (uint64_t)frequency.QuadPart;

    us = ((c / f) * 1000000U) + (((c % f) * 1000000U) / f); /* c * 10^6 could overflow */
  }

  return us;
}

/* With @p lock held: true once ready(object) holds, waiting on @p cond up to @p ms for it
 * (RTOSAL_NO_WAIT: not at all; RTOSAL_WAIT_FOREVER: no deadline). A wake-up that finds it
 * still not ready (spurious, taken by another thread, or a wait Windows ended a little
 * early) waits for the rest of the time, against the performance counter in microseconds,
 * so the wait never ends before its time. Once the deadline has passed it is checked once
 * more, since a waiter that timed out may have taken the wake meant for it; any other error
 * gives false. *waiters counts the threads in here, for the delete checks. */
static bool wait_until(PCONDITION_VARIABLE cond, PSRWLOCK lock, uint32_t *waiters,
                       uint32_t ms, rtosal_win32_ready_fn ready, const void *object)
{
  bool ok = ready(object);

  if (!ok && (ms != RTOSAL_NO_WAIT))
  {
    uint64_t deadline = 0U;
    bool waiting = true;

    if (ms != RTOSAL_WAIT_FOREVER)
    {
      deadline = qpc_us() + ((uint64_t)ms * 1000U);
    }
    *waiters += 1U;
    while (!ok && waiting)
    {
      DWORD wait_ms = INFINITE;

      if (ms != RTOSAL_WAIT_FOREVER)
      {
        const uint64_t now = qpc_us();

        /* The time left in whole milliseconds, rounded up: at most ms, so below INFINITE. */
        wait_ms = (now < deadline) ? (DWORD)(((deadline - now) + 999U) / 1000U) : 0U;
      }
      if (wait_ms == 0U)
      {
        waiting = false; /* the deadline has passed: the one more check below */
        ok = ready(object);
      }
      else if (SleepConditionVariableSRW(cond, lock, wait_ms, 0UL) != FALSE)
      {
        ok = ready(object); /* woken, perhaps spuriously */
      }
      else if (GetLastError() == ERROR_TIMEOUT)
      {
        ok = ready(object); /* the next turn checks the deadline */
      }
      else
      {
        waiting = false; /* an error */
      }
    }
    *waiters -= 1U;
  }

  return ok;
}

/* A flag wait: the flags (read under their object's lock), the bits and the mode. */
typedef struct
{
  const uint32_t *value;
  uint32_t bits;
  uint32_t mode;
} flags_wait_t;

/* Whether any (RTOSAL_FLAGS_ANY) or all (RTOSAL_FLAGS_ALL) of the bits are set. */
static bool flags_hold(const void *object)
{
  const flags_wait_t *wait = (const flags_wait_t *)object;
  uint32_t set = *wait->value & wait->bits;

  return ((wait->mode & RTOSAL_FLAGS_ALL) != 0U) ? (set == wait->bits) : (set != 0U);
}

/* A flag wait's arguments: some bits, and no mode bit but ALL and CLEAR. */
static bool flags_args_valid(uint32_t bits, uint32_t mode)
{
  return (bits != 0U) && ((mode & ~(RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR)) == 0U);
}

/* With @p lock held: wait_until() the flags in *value hold for @p bits and @p mode; then
 * *got = *value & bits, and with RTOSAL_FLAGS_CLEAR those bits are cleared (by this waiter
 * alone). *got stays as it is on false. */
static bool flags_take(PCONDITION_VARIABLE cond, PSRWLOCK lock, uint32_t *value,
                       uint32_t *waiters, uint32_t bits, uint32_t mode, uint32_t ms,
                       uint32_t *got)
{
  flags_wait_t wait;
  bool ok;

  wait.value = value;
  wait.bits = bits;
  wait.mode = mode;
  ok = wait_until(cond, lock, waiters, ms, flags_hold, &wait);
  if (ok)
  {
    *got = *value & bits;
    if ((mode & RTOSAL_FLAGS_CLEAR) != 0U)
    {
      *value &= ~bits;
    }
  }

  return ok;
}

/* ------------------------------------------------------------------------------------- */
/*  Mutexes                                                                               */
/* ------------------------------------------------------------------------------------- */

/* The mutex is an SRW lock that its owner holds, so a lock nobody else holds is one
 * interlocked operation, and a contended one waits in Windows' own queue. The owner writes its
 * thread id beside it after taking the lock, and 0 before releasing it; aligned 32-bit reads
 * and writes are atomic, and only a thread's own id can match it, so a thread reading it learns
 * whether it holds the mutex. Only the owner uses the count of its locks (depth). An SRW lock
 * has no timed acquire, so a timed lock sleeps on a condition variable between its tries,
 * which an unlock wakes. (0.6.0 guarded an owner field with the SRW lock and woke a waiter on
 * every unlock, which then had to take the SRW lock again: slower under contention.)
 *
 * Another thread may end the mutex, and free its memory, as soon as it has taken and released
 * it, even while the unlock that let it go is still running (as POSIX says of its own: a mutex
 * "can be destroyed immediately after it is unlocked"). So the unlock that frees the mutex
 * releases the SRW lock while it holds a second one (gate), and a delete takes the gate too:
 * nothing touches the mutex after the gate's own release. Unlocks take the gate shared, so they
 * don't keep each other out; a timed waiter and a delete take it exclusive. (0.6.1 and 0.6.2
 * looked for a timed waiter after the release, and could read memory already freed.) */

/* Release @p mutex's SRW lock, which the caller holds, and wake a timed waiter if one sleeps.
 * A timed waiter counts itself and tries the lock holding the gate exclusive, so either its try
 * finds the lock free or this finds it counted. */
static void mutex_release(rtosal_win32_mutex_t *mutex)
{
  AcquireSRWLockShared(&mutex->gate);
  ReleaseSRWLockExclusive(&mutex->lock);
  if (mutex->timed > 0U)
  {
    WakeConditionVariable(&mutex->freed);
  }
  ReleaseSRWLockShared(&mutex->gate);
}

/* Take @p mutex's SRW lock, waiting up to @p ms (neither RTOSAL_NO_WAIT nor
 * RTOSAL_WAIT_FOREVER): the lock is tried after every wake-up, and once more after the
 * deadline, on the performance counter in microseconds as wait_until()'s. */
static bool mutex_lock_until(rtosal_win32_mutex_t *mutex, uint32_t ms)
{
  const uint64_t deadline = qpc_us() + ((uint64_t)ms * 1000U);
  bool locked = false;
  bool waiting = true;

  AcquireSRWLockExclusive(&mutex->gate);
  mutex->timed++; /* before the first try: see mutex_release() */
  while (!locked && waiting)
  {
    locked = (TryAcquireSRWLockExclusive(&mutex->lock) != FALSE);
    if (!locked)
    {
      const uint64_t now = qpc_us();

      /* The time left in whole milliseconds, rounded up: at most ms, so below INFINITE. */
      DWORD wait_ms = (now < deadline) ? (DWORD)(((deadline - now) + 999U) / 1000U) : 0U;

      if ((wait_ms == 0U) ||
          ((SleepConditionVariableSRW(&mutex->freed, &mutex->gate, wait_ms, 0UL) == FALSE) &&
           (GetLastError() != ERROR_TIMEOUT)))
      {
        waiting = false; /* past the deadline, after the last try; or an error */
      }
    }
  }
  mutex->timed--;
  ReleaseSRWLockExclusive(&mutex->gate);

  return locked;
}

static bool mutex_take(rtosal_win32_mutex_t *mutex, uint32_t ms)
{
  bool locked = false;

  if (has_magic(mutex, RTOSAL_WIN32_MAGIC_MUTEX))
  {
    const LONG self = (LONG)GetCurrentThreadId();

    locked = (TryAcquireSRWLockExclusive(&mutex->lock) != FALSE);
    if (locked)
    {
      mutex->owner = self; /* free before: the caller wasn't its owner */
      mutex->depth = 1U;
    }
    else if (mutex->owner == self)
    {
      /* Its owner again: counted if recursive, else refused (no deadlock). */
      if (mutex->recursive && (mutex->depth < UINT32_MAX))
      {
        mutex->depth++;
        locked = true;
      }
    }
    else if (ms != RTOSAL_NO_WAIT)
    {
      (void)InterlockedIncrement(&mutex->waiters);
      if (ms == RTOSAL_WAIT_FOREVER)
      {
        AcquireSRWLockExclusive(&mutex->lock);
        locked = true;
      }
      else
      {
        locked = mutex_lock_until(mutex, ms);
      }
      (void)InterlockedDecrement(&mutex->waiters);
      if (locked)
      {
        mutex->owner = self;
        mutex->depth = 1U;
      }
    }
    else
    {
      /* Held by another thread, and no wait. */
    }
  }

  return locked;
}

static bool mutex_give(rtosal_win32_mutex_t *mutex)
{
  bool unlocked = false;

  if (has_magic(mutex, RTOSAL_WIN32_MAGIC_MUTEX) &&
      (mutex->owner == (LONG)GetCurrentThreadId()))
  {
    mutex->depth--;
    if (mutex->depth == 0U)
    {
      mutex->owner = 0;
      mutex_release(mutex);
    }
    unlocked = true;
  }

  return unlocked;
}

static rtosal_win32_mutex_t *mutex_init(rtosal_win32_mutex_t *storage, bool recursive)
{
  if (storage != NULL)
  {
    (void)memset(storage, 0, sizeof(*storage));
    InitializeSRWLock(&storage->lock);
    InitializeSRWLock(&storage->gate);
    InitializeConditionVariable(&storage->freed);
    storage->recursive = recursive;
    storage->magic = RTOSAL_WIN32_MAGIC_MUTEX;
  }

  return storage;
}

bool rtosal_win32_lock(void *mutex, bool take)
{
  bool done;

  if (take)
  {
    done = mutex_take((rtosal_win32_mutex_t *)mutex, RTOSAL_WAIT_FOREVER);
  }
  else
  {
    done = mutex_give((rtosal_win32_mutex_t *)mutex);
  }

  return done;
}

bool rtosal_win32_mutex_lock(rtosal_win32_mutex_t *mutex, uint32_t ms)
{
  return mutex_take(mutex, ms);
}

bool rtosal_win32_mutex_unlock(rtosal_win32_mutex_t *mutex)
{
  return mutex_give(mutex);
}

rtosal_win32_mutex_t *rtosal_win32_mutex_create_static(rtosal_win32_mutex_t *storage)
{
  return mutex_init(storage, false);
}

bool rtosal_win32_mutex_delete_static(rtosal_win32_mutex_t *mutex)
{
  bool done = false;

  /* The try fails while any thread holds the mutex, the caller included. */
  if (has_magic(mutex, RTOSAL_WIN32_MAGIC_MUTEX) &&
      (TryAcquireSRWLockExclusive(&mutex->lock) != FALSE))
  {
    AcquireSRWLockExclusive(&mutex->gate); /* every unlock that released under it has left */
    if (InterlockedCompareExchange(&mutex->waiters, 0, 0) == 0)
    {
      mutex->magic = 0U; /* later calls fail the check; SRW locks need nothing to end */
      done = true;
    }
    ReleaseSRWLockExclusive(&mutex->lock);
    if (mutex->timed > 0U)
    {
      /* Refused: the try held the free mutex, perhaps just as a timed waiter tried it. */
      WakeConditionVariable(&mutex->freed);
    }
    ReleaseSRWLockExclusive(&mutex->gate);
  }

  return done;
}

rtosal_win32_mutex_t *rtosal_win32_mutex_create_heap(void)
{
  return mutex_init((rtosal_win32_mutex_t *)malloc(sizeof(rtosal_win32_mutex_t)), false);
}

bool rtosal_win32_mutex_delete_heap(rtosal_win32_mutex_t *mutex)
{
  bool done = rtosal_win32_mutex_delete_static(mutex);

  if (done)
  {
    free(mutex);
  }

  return done;
}

bool rtosal_win32_recursive_lock(void *mutex, bool take)
{
  return rtosal_win32_lock(mutex, take);
}

bool rtosal_win32_recursive_mutex_lock(rtosal_win32_recursive_mutex_t *mutex, uint32_t ms)
{
  return mutex_take(mutex, ms);
}

bool rtosal_win32_recursive_mutex_unlock(rtosal_win32_recursive_mutex_t *mutex)
{
  return mutex_give(mutex);
}

rtosal_win32_recursive_mutex_t *rtosal_win32_recursive_mutex_create_static(
    rtosal_win32_recursive_mutex_t *storage)
{
  return mutex_init(storage, true);
}

bool rtosal_win32_recursive_mutex_delete_static(rtosal_win32_recursive_mutex_t *mutex)
{
  return rtosal_win32_mutex_delete_static(mutex);
}

rtosal_win32_recursive_mutex_t *rtosal_win32_recursive_mutex_create_heap(void)
{
  return mutex_init((rtosal_win32_mutex_t *)malloc(sizeof(rtosal_win32_mutex_t)), true);
}

bool rtosal_win32_recursive_mutex_delete_heap(rtosal_win32_recursive_mutex_t *mutex)
{
  return rtosal_win32_mutex_delete_heap(mutex);
}

/* ------------------------------------------------------------------------------------- */
/*  The wake and the wait                                                                 */
/* ------------------------------------------------------------------------------------- */

void rtosal_win32_wake(void *event)
{
  if (event != NULL)
  {
    (void)SetEvent((HANDLE)event);
  }
}

bool rtosal_win32_wait(HANDLE event, uint32_t ms)
{
  DWORD wait_ms = (DWORD)ms;
  bool woken = false;

  if (event != NULL)
  {
    if (wait_ms == 0U)
    {
      wait_ms = 1U;
    }
    if (wait_ms >= INFINITE)
    {
      wait_ms = INFINITE - 1U;
    }
    woken = (WaitForSingleObject(event, wait_ms) == WAIT_OBJECT_0);
  }

  return woken;
}

HANDLE rtosal_win32_wake_create_heap(void)
{
  return CreateEventW(NULL, FALSE, FALSE, NULL); /* auto-reset, not signalled */
}

bool rtosal_win32_wake_delete_heap(HANDLE event)
{
  bool done = false;

  if (event != NULL)
  {
    done = (CloseHandle(event) != 0);
  }

  return done;
}

/* ------------------------------------------------------------------------------------- */
/*  Semaphores                                                                            */
/* ------------------------------------------------------------------------------------- */

static bool semaphore_has_count(const void *object)
{
  return ((const rtosal_win32_semaphore_t *)object)->count > 0U;
}

rtosal_win32_semaphore_t *rtosal_win32_semaphore_create_static(rtosal_win32_semaphore_t *storage,
                                                               uint32_t max, uint32_t initial)
{
  rtosal_win32_semaphore_t *semaphore = NULL;

  if ((storage != NULL) && (max > 0U) && (initial <= max))
  {
    (void)memset(storage, 0, sizeof(*storage));
    InitializeSRWLock(&storage->lock);
    InitializeConditionVariable(&storage->cond);
    storage->count = initial;
    storage->max = max;
    storage->magic = RTOSAL_WIN32_MAGIC_SEMAPHORE;
    semaphore = storage;
  }

  return semaphore;
}

bool rtosal_win32_semaphore_delete_static(rtosal_win32_semaphore_t *semaphore)
{
  bool done = false;

  if (has_magic(semaphore, RTOSAL_WIN32_MAGIC_SEMAPHORE))
  {
    AcquireSRWLockExclusive(&semaphore->lock);
    if (semaphore->waiters == 0U)
    {
      semaphore->magic = 0U;
      done = true;
    }
    ReleaseSRWLockExclusive(&semaphore->lock);
  }

  return done;
}

rtosal_win32_semaphore_t *rtosal_win32_semaphore_create_heap(uint32_t max, uint32_t initial)
{
  rtosal_win32_semaphore_t *semaphore = NULL;

  if ((max > 0U) && (initial <= max))
  {
    semaphore = rtosal_win32_semaphore_create_static(
        (rtosal_win32_semaphore_t *)malloc(sizeof(rtosal_win32_semaphore_t)), max, initial);
  }

  return semaphore;
}

bool rtosal_win32_semaphore_delete_heap(rtosal_win32_semaphore_t *semaphore)
{
  bool done = rtosal_win32_semaphore_delete_static(semaphore);

  if (done)
  {
    free(semaphore);
  }

  return done;
}

bool rtosal_win32_semaphore_give(rtosal_win32_semaphore_t *semaphore)
{
  bool given = false;

  if (has_magic(semaphore, RTOSAL_WIN32_MAGIC_SEMAPHORE))
  {
    AcquireSRWLockExclusive(&semaphore->lock);
    if (semaphore->count < semaphore->max)
    {
      semaphore->count++;
      if (semaphore->waiters > 0U)
      {
        WakeConditionVariable(&semaphore->cond); /* before the lock is released */
      }
      given = true;
    }
    ReleaseSRWLockExclusive(&semaphore->lock);
  }

  return given;
}

bool rtosal_win32_semaphore_take(rtosal_win32_semaphore_t *semaphore, uint32_t ms)
{
  bool taken = false;

  if (has_magic(semaphore, RTOSAL_WIN32_MAGIC_SEMAPHORE))
  {
    AcquireSRWLockExclusive(&semaphore->lock);
    if (wait_until(&semaphore->cond, &semaphore->lock, &semaphore->waiters, ms,
                   semaphore_has_count, semaphore))
    {
      semaphore->count--;
      taken = true;
    }
    ReleaseSRWLockExclusive(&semaphore->lock);
  }

  return taken;
}

uint32_t rtosal_win32_semaphore_count(rtosal_win32_semaphore_t *semaphore)
{
  uint32_t count = 0U;

  if (has_magic(semaphore, RTOSAL_WIN32_MAGIC_SEMAPHORE))
  {
    AcquireSRWLockExclusive(&semaphore->lock);
    count = semaphore->count;
    ReleaseSRWLockExclusive(&semaphore->lock);
  }

  return count;
}

/* ------------------------------------------------------------------------------------- */
/*  Queues                                                                                */
/* ------------------------------------------------------------------------------------- */

static bool queue_has_room(const void *object)
{
  const rtosal_win32_queue_t *queue = (const rtosal_win32_queue_t *)object;

  return queue->count < queue->length;
}

static bool queue_has_item(const void *object)
{
  return ((const rtosal_win32_queue_t *)object)->count > 0U;
}

/* Copy @p item behind the newest one; the caller made sure there is room. */
static void queue_put(rtosal_win32_queue_t *queue, const void *item)
{
  uint32_t room = queue->length - queue->count;
  /* (head + count) mod length, without head + count overflowing */
  uint32_t tail = (queue->head < room) ? (queue->head + queue->count) : (queue->head - room);

  (void)memcpy(&queue->buffer[(size_t)tail * queue->item_size], item, queue->item_size);
  queue->count++;
}

/* Copy the oldest item into @p item; the caller made sure there is one. */
static void queue_copy_oldest(const rtosal_win32_queue_t *queue, void *item)
{
  (void)memcpy(item, &queue->buffer[(size_t)queue->head * queue->item_size], queue->item_size);
}

/* The sizes' rule: both non-zero, and the items plus @p extra bytes fit in uint32_t. */
static bool queue_sizes_fit(uint32_t item_size, uint32_t length, uint64_t extra)
{
  return (item_size > 0U) && (length > 0U) &&
         ((((uint64_t)item_size * length) + extra) <= (uint64_t)UINT32_MAX);
}

rtosal_win32_queue_t *rtosal_win32_queue_create_static(rtosal_win32_queue_t *storage,
                                                       void *buffer, uint32_t item_size,
                                                       uint32_t length)
{
  rtosal_win32_queue_t *queue = NULL;

  if ((storage != NULL) && (buffer != NULL) && queue_sizes_fit(item_size, length, 0U))
  {
    (void)memset(storage, 0, sizeof(*storage));
    InitializeSRWLock(&storage->lock);
    InitializeConditionVariable(&storage->not_empty);
    InitializeConditionVariable(&storage->not_full);
    storage->buffer = (unsigned char *)buffer;
    storage->item_size = item_size;
    storage->length = length;
    storage->magic = RTOSAL_WIN32_MAGIC_QUEUE;
    queue = storage;
  }

  return queue;
}

bool rtosal_win32_queue_delete_static(rtosal_win32_queue_t *queue)
{
  bool done = false;

  if (has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    if (queue->waiters == 0U)
    {
      queue->magic = 0U;
      done = true;
    }
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return done;
}

rtosal_win32_queue_t *rtosal_win32_queue_create_heap(uint32_t item_size, uint32_t length)
{
  rtosal_win32_queue_t *queue = NULL;

  if (queue_sizes_fit(item_size, length, (uint64_t)sizeof(rtosal_win32_queue_t)))
  {
    /* One block: the control block, then the items. */
    size_t bytes = sizeof(rtosal_win32_queue_t) + ((size_t)item_size * length);
    unsigned char *memory = (unsigned char *)malloc(bytes);

    if (memory != NULL)
    {
      queue = rtosal_win32_queue_create_static((rtosal_win32_queue_t *)(void *)memory,
                                               &memory[sizeof(rtosal_win32_queue_t)],
                                               item_size, length);
      if (queue == NULL)
      {
        free(memory);
      }
    }
  }

  return queue;
}

bool rtosal_win32_queue_delete_heap(rtosal_win32_queue_t *queue)
{
  bool done = rtosal_win32_queue_delete_static(queue);

  if (done)
  {
    free(queue);
  }

  return done;
}

bool rtosal_win32_queue_send(rtosal_win32_queue_t *queue, const void *item, uint32_t ms)
{
  bool sent = false;

  if ((item != NULL) && has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    if (wait_until(&queue->not_full, &queue->lock, &queue->waiters, ms, queue_has_room, queue))
    {
      queue_put(queue, item);
      if (queue->waiters > 0U)
      {
        WakeConditionVariable(&queue->not_empty); /* before the lock is released */
      }
      sent = true;
    }
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return sent;
}

bool rtosal_win32_queue_receive(rtosal_win32_queue_t *queue, void *item, uint32_t ms)
{
  bool received = false;

  if ((item != NULL) && has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    if (wait_until(&queue->not_empty, &queue->lock, &queue->waiters, ms, queue_has_item, queue))
    {
      queue_copy_oldest(queue, item);
      queue->head = ((queue->head + 1U) == queue->length) ? 0U : (queue->head + 1U);
      queue->count--;
      if (queue->waiters > 0U)
      {
        WakeConditionVariable(&queue->not_full); /* before the lock is released */
      }
      received = true;
    }
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return received;
}

bool rtosal_win32_queue_peek(rtosal_win32_queue_t *queue, void *item)
{
  bool peeked = false;

  if ((item != NULL) && has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    if (queue->count > 0U)
    {
      queue_copy_oldest(queue, item);
      peeked = true;
    }
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return peeked;
}

uint32_t rtosal_win32_queue_count(rtosal_win32_queue_t *queue)
{
  uint32_t count = 0U;

  if (has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    count = queue->count;
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return count;
}

bool rtosal_win32_queue_reset(rtosal_win32_queue_t *queue)
{
  bool done = false;

  if (has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    queue->head = 0U;
    queue->count = 0U;
    if (queue->waiters > 0U)
    {
      WakeAllConditionVariable(&queue->not_full); /* before the lock is released */
    }
    done = true;
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return done;
}

/* Not const, though it only reads *arg: the wake hook's signature (rtosal_wake_fn_t). */
/* cppcheck-suppress constParameterPointer */
void rtosal_win32_queue_wake(void *arg)
{
  const rtosal_win32_queue_wake_t *wake = (const rtosal_win32_queue_wake_t *)arg;

  if ((wake != NULL) && (wake->queue != NULL) && (wake->item != NULL))
  {
    (void)rtosal_win32_queue_send(wake->queue, wake->item, RTOSAL_NO_WAIT); /* full: dropped */
  }
}

/* ------------------------------------------------------------------------------------- */
/*  Threads                                                                               */
/* ------------------------------------------------------------------------------------- */

/* The TLS index that holds each OpenRTOSAL thread's record, allocated once by the first
 * create or self(). */
static INIT_ONCE s_tls_once = INIT_ONCE_STATIC_INIT;
static DWORD s_tls = TLS_OUT_OF_INDEXES;

static BOOL CALLBACK tls_alloc(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
  (void)once;
  (void)parameter;
  (void)context;
  s_tls = TlsAlloc(); /* TLS_OUT_OF_INDEXES on failure */

  return TRUE;
}

static bool tls_ready(void)
{
  return (InitOnceExecuteOnce(&s_tls_once, tls_alloc, NULL, NULL) != FALSE) &&
         (s_tls != TLS_OUT_OF_INDEXES);
}

/* The documented THREAD_PRIORITY_ values only. */
static bool priority_valid(int priority)
{
  return (priority == THREAD_PRIORITY_IDLE) || (priority == THREAD_PRIORITY_LOWEST) ||
         (priority == THREAD_PRIORITY_BELOW_NORMAL) || (priority == THREAD_PRIORITY_NORMAL) ||
         (priority == THREAD_PRIORITY_ABOVE_NORMAL) || (priority == THREAD_PRIORITY_HIGHEST) ||
         (priority == THREAD_PRIORITY_TIME_CRITICAL);
}

/* Every OpenRTOSAL thread starts here: its record in the TLS slot, then the entry; nothing
 * at all when its creation failed. */
static unsigned __stdcall thread_start(void *arg)
{
  rtosal_win32_thread_t *thread = (rtosal_win32_thread_t *)arg;

  if (InterlockedCompareExchange(&thread->cancel, 0, 0) == 0)
  {
    (void)TlsSetValue(s_tls, thread); /* on failure self() is NULL in this thread */
    thread->entry(thread->arg);
  }

  return 0U;
}

/* Whether the caller is the record's thread (not from self(), which is NULL in the thread if
 * its TLS slot couldn't be set). The handle is stored before the thread is resumed. */
static bool thread_is_caller(const rtosal_win32_thread_t *thread)
{
  return GetThreadId(thread->thread) == GetCurrentThreadId();
}

/* The stack size for _beginthreadex(), passed as a reservation
 * (STACK_SIZE_PARAM_IS_A_RESERVATION): Windows commits pages only as the stack grows into
 * them. Never less than the program's default reserve (its PE header's SizeOfStackReserve):
 * as a commit size, which it was before, a small @p stack_bytes left the stack that room to
 * grow, and as a reservation alone it would be the whole stack. 0 stays 0, the default. */
static unsigned stack_reserve(uint32_t stack_bytes)
{
  uint64_t reserve = stack_bytes;
  const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)(const void *)GetModuleHandleW(NULL);

  if ((stack_bytes != 0U) && (dos != NULL) && (dos->e_magic == IMAGE_DOS_SIGNATURE))
  {
    const IMAGE_NT_HEADERS *nt =
        (const IMAGE_NT_HEADERS *)(const void *)((const BYTE *)dos + dos->e_lfanew);

    if ((nt->Signature == IMAGE_NT_SIGNATURE) &&
        ((uint64_t)nt->OptionalHeader.SizeOfStackReserve > reserve))
    {
      reserve = (uint64_t)nt->OptionalHeader.SizeOfStackReserve;
    }
  }

  return (reserve < (uint64_t)UINT_MAX) ? (unsigned)reserve : UINT_MAX;
}

/* A thread running fn(param), created suspended with its stack reserved (stack_reserve()),
 * its priority set, then resumed. *handle is stored before the resume (thread_is_caller() in
 * a record's thread reads it). False, with the thread gone, if either fails: *cancel is set
 * first, so the thread returns at once and param is the caller's again. */
static bool thread_begin(unsigned(__stdcall *fn)(void *), void *param, volatile LONG *cancel,
                         HANDLE *handle, uint32_t stack_bytes, int priority)
{
  bool started = false;
  uintptr_t made = _beginthreadex(NULL, stack_reserve(stack_bytes), fn, param,
                                  (unsigned)(CREATE_SUSPENDED | STACK_SIZE_PARAM_IS_A_RESERVATION),
                                  NULL);

  if (made != 0U)
  {
    *handle = (HANDLE)made;
    if ((SetThreadPriority(*handle, priority) != FALSE) && (ResumeThread(*handle) != (DWORD)-1))
    {
      started = true;
    }
    else
    {
      /* Let it run only to return at once, then end it. */
      (void)InterlockedExchange(cancel, 1);
      if (ResumeThread(*handle) != (DWORD)-1)
      {
        (void)WaitForSingleObject(*handle, INFINITE);
      }
      (void)CloseHandle(*handle);
    }
  }

  return started;
}

rtosal_win32_thread_t *rtosal_win32_thread_create_heap(uint32_t stack_bytes,
                                                       rtosal_thread_fn_t entry, void *arg,
                                                       int priority, const char *name)
{
  rtosal_win32_thread_t *thread = NULL;

  (void)name; /* Win32 keeps no name here */
  if ((entry != NULL) && priority_valid(priority) && tls_ready())
  {
    rtosal_win32_thread_t *memory =
        (rtosal_win32_thread_t *)malloc(sizeof(rtosal_win32_thread_t));

    if (memory != NULL)
    {
      memory->thread = NULL;
      memory->entry = entry;
      memory->arg = arg;
      memory->cancel = 0;
      InitializeSRWLock(&memory->flags_lock);
      InitializeConditionVariable(&memory->flags_cond);
      memory->flags = 0U;
      memory->flag_waiters = 0U;
      if (thread_begin(thread_start, memory, &memory->cancel, &memory->thread, stack_bytes,
                       priority))
      {
        thread = memory;
      }
      else
      {
        free(memory);
      }
    }
  }

  return thread;
}

bool rtosal_win32_thread_delete_heap(rtosal_win32_thread_t *thread)
{
  bool done = false;

  /* Only once it has ended: a thread can't be stopped safely. */
  if ((thread != NULL) && !thread_is_caller(thread) &&
      (WaitForSingleObject(thread->thread, 0U) == WAIT_OBJECT_0))
  {
    done = (CloseHandle(thread->thread) != FALSE);
    if (done)
    {
      free(thread);
    }
  }

  return done;
}

bool rtosal_win32_thread_join(rtosal_win32_thread_t *thread)
{
  /* Joining itself would never return. */
  return (thread != NULL) && !thread_is_caller(thread) &&
         (WaitForSingleObject(thread->thread, INFINITE) == WAIT_OBJECT_0);
}

rtosal_win32_thread_t *rtosal_win32_thread_self(void)
{
  rtosal_win32_thread_t *thread = NULL;

  if (tls_ready())
  {
    thread = (rtosal_win32_thread_t *)TlsGetValue(s_tls);
  }

  return thread;
}

bool rtosal_win32_thread_set_priority(rtosal_win32_thread_t *thread, int priority)
{
  return (thread != NULL) && priority_valid(priority) &&
         (SetThreadPriority(thread->thread, priority) != FALSE);
}

bool rtosal_win32_thread_suspend(rtosal_win32_thread_t *thread)
{
  bool done = false;

  if ((thread != NULL) && (SuspendThread(thread->thread) != (DWORD)-1))
  {
    CONTEXT context;

    /* SuspendThread() only asks; reading the context waits until the thread has stopped. */
    (void)memset(&context, 0, sizeof(context));
    context.ContextFlags = CONTEXT_CONTROL;
    done = (GetThreadContext(thread->thread, &context) != FALSE);
    if (!done)
    {
      (void)ResumeThread(thread->thread); /* undo the suspend */
    }
  }

  return done;
}

bool rtosal_win32_thread_resume(rtosal_win32_thread_t *thread)
{
  return (thread != NULL) && (ResumeThread(thread->thread) != (DWORD)-1);
}

/* What a thread nobody joins starts with: its entry and argument, and the cancel mark of a
 * failed create, in a small block from malloc() that the thread frees before the entry. */
typedef struct
{
  rtosal_thread_fn_t entry;
  void *arg;
  volatile LONG cancel;
} rtosal_win32_detached_t;

static unsigned __stdcall detached_start(void *arg)
{
  rtosal_win32_detached_t *start = (rtosal_win32_detached_t *)arg;
  rtosal_thread_fn_t entry;
  void *entry_arg;

  /* Cancelled: the creator still owns the block, and frees it. */
  if (InterlockedCompareExchange(&start->cancel, 0, 0) == 0)
  {
    entry = start->entry;
    entry_arg = start->arg;
    free(start);
    entry(entry_arg);
  }

  return 0U;
}

bool rtosal_win32_thread_create_detached(uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                         void *arg, int priority, const char *name)
{
  rtosal_win32_detached_t *start;
  HANDLE handle = NULL;
  bool started = false;

  (void)name; /* Win32 keeps no name here */
  if ((entry != NULL) && priority_valid(priority))
  {
    start = (rtosal_win32_detached_t *)malloc(sizeof(*start));
    if (start != NULL)
    {
      start->entry = entry;
      start->arg = arg;
      start->cancel = 0;
      started = thread_begin(detached_start, start, &start->cancel, &handle, stack_bytes,
                             priority);
      if (started)
      {
        (void)CloseHandle(handle); /* it runs on; Windows ends it when it returns */
      }
      else
      {
        free(start); /* no thread ran the entry, nor will */
      }
    }
  }

  return started;
}

/* ------------------------------------------------------------------------------------- */
/*  calloc, free and sleep                                                                */
/* ------------------------------------------------------------------------------------- */

void *rtosal_win32_calloc(uint32_t count, uint32_t size)
{
  uint64_t bytes = (uint64_t)count * (uint64_t)size; /* at most (2^32 - 1)^2: no overflow */
  void *p = NULL;

  /* Above 32 bits (or size_t) is refused here: the system's allocator never sees it. */
  if ((bytes != 0U) && (bytes <= (uint64_t)UINT32_MAX) && ((uint64_t)(size_t)bytes == bytes))
  {
    p = calloc((size_t)count, (size_t)size);
  }

  return p;
}

void rtosal_win32_free(void *p)
{
  free(p); /* free(NULL) does nothing */
}

void rtosal_win32_sleep_ms(uint32_t ms)
{
  uint64_t deadline;
  uint64_t now;

  if (ms == RTOSAL_WAIT_FOREVER)
  {
    Sleep(INFINITE);
  }
  else if (ms != 0U)
  {
    /* Sleep() may end a little before its time: sleep again for what is left, on the
     * performance counter, as the waits do. */
    deadline = qpc_us() + ((uint64_t)ms * 1000U);
    for (now = qpc_us(); now < deadline; now = qpc_us())
    {
      Sleep((DWORD)(((deadline - now) + 999U) / 1000U));
    }
  }
  else
  {
    /* 0: no wait at all */
  }
}

/* ------------------------------------------------------------------------------------- */
/*  Time                                                                                  */
/* ------------------------------------------------------------------------------------- */

uint64_t rtosal_win32_time_ms64(void)
{
  /* The same as (c / f) * 1000 + ((c % f) * 1000) / f: the waits' clock, in milliseconds. */
  return qpc_us() / 1000U;
}

uint32_t rtosal_win32_time_ms(void)
{
  return (uint32_t)rtosal_win32_time_ms64(); /* modulo 2^32 */
}

/* ------------------------------------------------------------------------------------- */
/*  Event flags                                                                           */
/* ------------------------------------------------------------------------------------- */

rtosal_win32_event_flags_t *rtosal_win32_event_flags_create_static(
    rtosal_win32_event_flags_t *storage)
{
  if (storage != NULL)
  {
    (void)memset(storage, 0, sizeof(*storage));
    InitializeSRWLock(&storage->lock);
    InitializeConditionVariable(&storage->cond);
    storage->magic = RTOSAL_WIN32_MAGIC_EVENT_FLAGS;
  }

  return storage;
}

bool rtosal_win32_event_flags_delete_static(rtosal_win32_event_flags_t *flags)
{
  bool done = false;

  if (has_magic(flags, RTOSAL_WIN32_MAGIC_EVENT_FLAGS))
  {
    AcquireSRWLockExclusive(&flags->lock);
    if (flags->waiters == 0U)
    {
      flags->magic = 0U;
      done = true;
    }
    ReleaseSRWLockExclusive(&flags->lock);
  }

  return done;
}

rtosal_win32_event_flags_t *rtosal_win32_event_flags_create_heap(void)
{
  return rtosal_win32_event_flags_create_static(
      (rtosal_win32_event_flags_t *)malloc(sizeof(rtosal_win32_event_flags_t)));
}

bool rtosal_win32_event_flags_delete_heap(rtosal_win32_event_flags_t *flags)
{
  bool done = rtosal_win32_event_flags_delete_static(flags);

  if (done)
  {
    free(flags);
  }

  return done;
}

bool rtosal_win32_event_flags_set(rtosal_win32_event_flags_t *flags, uint32_t bits)
{
  bool done = false;

  if ((bits != 0U) && has_magic(flags, RTOSAL_WIN32_MAGIC_EVENT_FLAGS))
  {
    AcquireSRWLockExclusive(&flags->lock);
    flags->bits |= bits;
    if (flags->waiters > 0U)
    {
      WakeAllConditionVariable(&flags->cond); /* each waiter checks its own bits */
    }
    done = true;
    ReleaseSRWLockExclusive(&flags->lock);
  }

  return done;
}

bool rtosal_win32_event_flags_clear(rtosal_win32_event_flags_t *flags, uint32_t bits)
{
  bool done = false;

  if ((bits != 0U) && has_magic(flags, RTOSAL_WIN32_MAGIC_EVENT_FLAGS))
  {
    AcquireSRWLockExclusive(&flags->lock);
    flags->bits &= ~bits;
    done = true;
    ReleaseSRWLockExclusive(&flags->lock);
  }

  return done;
}

uint32_t rtosal_win32_event_flags_get(rtosal_win32_event_flags_t *flags)
{
  uint32_t bits = 0U;

  if (has_magic(flags, RTOSAL_WIN32_MAGIC_EVENT_FLAGS))
  {
    AcquireSRWLockExclusive(&flags->lock);
    bits = flags->bits;
    ReleaseSRWLockExclusive(&flags->lock);
  }

  return bits;
}

bool rtosal_win32_event_flags_wait(rtosal_win32_event_flags_t *flags, uint32_t bits,
                                   uint32_t mode, uint32_t ms, uint32_t *got)
{
  uint32_t taken = 0U;
  bool ok = false;

  if (flags_args_valid(bits, mode) && has_magic(flags, RTOSAL_WIN32_MAGIC_EVENT_FLAGS))
  {
    AcquireSRWLockExclusive(&flags->lock);
    ok = flags_take(&flags->cond, &flags->lock, &flags->bits, &flags->waiters, bits, mode, ms,
                    &taken);
    ReleaseSRWLockExclusive(&flags->lock);
  }
  if (got != NULL)
  {
    *got = taken;
  }

  return ok;
}

/* ------------------------------------------------------------------------------------- */
/*  Thread flags: in the thread's record, under its own SRW lock                          */
/* ------------------------------------------------------------------------------------- */

bool rtosal_win32_thread_flags_set(rtosal_win32_thread_t *thread, uint32_t bits)
{
  bool done = false;

  if ((thread != NULL) && (bits != 0U))
  {
    AcquireSRWLockExclusive(&thread->flags_lock);
    thread->flags |= bits;
    if (thread->flag_waiters > 0U)
    {
      WakeConditionVariable(&thread->flags_cond); /* only the thread itself waits */
    }
    done = true;
    ReleaseSRWLockExclusive(&thread->flags_lock);
  }

  return done;
}

bool rtosal_win32_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms, uint32_t *got)
{
  rtosal_win32_thread_t *self = NULL;
  uint32_t taken = 0U;
  bool ok = false;

  if (flags_args_valid(bits, mode))
  {
    self = rtosal_win32_thread_self();
  }
  if (self != NULL)
  {
    AcquireSRWLockExclusive(&self->flags_lock);
    ok = flags_take(&self->flags_cond, &self->flags_lock, &self->flags, &self->flag_waiters,
                    bits, mode, ms, &taken);
    ReleaseSRWLockExclusive(&self->flags_lock);
  }
  if (got != NULL)
  {
    *got = taken;
  }

  return ok;
}

bool rtosal_win32_thread_flags_clear(uint32_t bits)
{
  rtosal_win32_thread_t *self = (bits != 0U) ? rtosal_win32_thread_self() : NULL;
  bool done = false;

  if (self != NULL)
  {
    AcquireSRWLockExclusive(&self->flags_lock);
    self->flags &= ~bits;
    done = true;
    ReleaseSRWLockExclusive(&self->flags_lock);
  }

  return done;
}

uint32_t rtosal_win32_thread_flags_get(void)
{
  rtosal_win32_thread_t *self = rtosal_win32_thread_self();
  uint32_t flags = 0U;

  if (self != NULL)
  {
    AcquireSRWLockExclusive(&self->flags_lock);
    flags = self->flags;
    ReleaseSRWLockExclusive(&self->flags_lock);
  }

  return flags;
}

/* ------------------------------------------------------------------------------------- */
/*  Timers: a thread per timer, waiting for its deadline on a condition variable          */
/* ------------------------------------------------------------------------------------- */

/* True when the caller is the timer's own thread (its callback). */
static bool timer_is_own_thread(const rtosal_win32_timer_t *timer)
{
  return GetThreadId(timer->thread) == GetCurrentThreadId();
}

/* With the lock held, the deadline due: one call of fn, the lock released around it. A
 * one-shot is stopped first; a periodic timer's deadline moves one period on afterwards,
 * unless a start, stop or set_period came meanwhile (the generation changed). */
static void timer_call(rtosal_win32_timer_t *timer)
{
  const uint32_t generation = timer->generation;

  if (!timer->periodic)
  {
    timer->state = RTOSAL_WIN32_TIMER_STOPPED;
  }
  timer->in_callback = true;
  ReleaseSRWLockExclusive(&timer->lock);
  timer->fn(timer->arg); /* fn and arg never change after create */
  AcquireSRWLockExclusive(&timer->lock);
  timer->in_callback = false;
  if (timer->periodic && (timer->generation == generation))
  {
    timer->next_deadline += timer->period; /* a late call catches up */
  }
  WakeAllConditionVariable(&timer->cond); /* stop() may wait for this call */
}

/* With the lock held: wait until the deadline while running, else until a change. False on
 * an error (the timer's thread then ends). */
static bool timer_sleep(rtosal_win32_timer_t *timer)
{
  DWORD wait_ms = INFINITE;
  bool ok = true;

  if (timer->state == RTOSAL_WIN32_TIMER_RUNNING)
  {
    const uint64_t now = rtosal_win32_time_ms64();
    const uint64_t left = (timer->next_deadline > now) ? (timer->next_deadline - now) : 0U;

    wait_ms = (left < (uint64_t)INFINITE) ? (DWORD)left : (INFINITE - 1U);
  }
  if ((SleepConditionVariableSRW(&timer->cond, &timer->lock, wait_ms, 0UL) == FALSE) &&
      (GetLastError() != ERROR_TIMEOUT))
  {
    ok = false;
  }

  return ok;
}

/* The timer's thread: calls fn at each deadline while running, until deleted. */
static unsigned __stdcall timer_main(void *arg)
{
  rtosal_win32_timer_t *timer = (rtosal_win32_timer_t *)arg;
  bool alive = true;

  AcquireSRWLockExclusive(&timer->lock);
  while (alive && (timer->state != RTOSAL_WIN32_TIMER_DELETED))
  {
    if ((timer->state == RTOSAL_WIN32_TIMER_RUNNING) &&
        (rtosal_win32_time_ms64() >= timer->next_deadline))
    {
      timer_call(timer);
    }
    else
    {
      alive = timer_sleep(timer);
    }
  }
  ReleaseSRWLockExclusive(&timer->lock);

  return 0U;
}

rtosal_win32_timer_t *rtosal_win32_timer_create_static(rtosal_win32_timer_t *storage,
                                                       rtosal_timer_fn_t fn, void *arg,
                                                       uint32_t period_ms, bool periodic)
{
  rtosal_win32_timer_t *timer = NULL;

  if ((storage != NULL) && (fn != NULL) && (period_ms > 0U))
  {
    uintptr_t handle;

    (void)memset(storage, 0, sizeof(*storage));
    InitializeSRWLock(&storage->lock);
    InitializeConditionVariable(&storage->cond);
    storage->fn = fn;
    storage->arg = arg;
    storage->period = period_ms;
    storage->periodic = periodic;
    storage->state = RTOSAL_WIN32_TIMER_STOPPED;
    storage->magic = RTOSAL_WIN32_MAGIC_TIMER;
    handle = _beginthreadex(NULL, 0U, timer_main, storage, 0U, NULL);
    if (handle != 0U)
    {
      storage->thread = (HANDLE)handle;
      timer = storage;
    }
    else
    {
      storage->magic = 0U;
    }
  }

  return timer;
}

bool rtosal_win32_timer_delete_static(rtosal_win32_timer_t *timer)
{
  bool done = false;

  if (has_magic(timer, RTOSAL_WIN32_MAGIC_TIMER))
  {
    bool go;

    AcquireSRWLockExclusive(&timer->lock);
    go = (timer->waiters == 0U) && !timer_is_own_thread(timer);
    if (go)
    {
      timer->magic = 0U; /* later calls fail the check */
      timer->state = RTOSAL_WIN32_TIMER_DELETED;
      timer->generation++;
      WakeAllConditionVariable(&timer->cond); /* before the lock is released */
    }
    ReleaseSRWLockExclusive(&timer->lock);
    /* The thread ends after a call in flight; then nothing uses the timer. */
    if (go && (WaitForSingleObject(timer->thread, INFINITE) == WAIT_OBJECT_0))
    {
      done = (CloseHandle(timer->thread) != FALSE);
    }
  }

  return done;
}

rtosal_win32_timer_t *rtosal_win32_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                     uint32_t period_ms, bool periodic)
{
  rtosal_win32_timer_t *timer = NULL;

  if ((fn != NULL) && (period_ms > 0U))
  {
    rtosal_win32_timer_t *memory = (rtosal_win32_timer_t *)malloc(sizeof(rtosal_win32_timer_t));

    timer = rtosal_win32_timer_create_static(memory, fn, arg, period_ms, periodic);
    if ((timer == NULL) && (memory != NULL))
    {
      free(memory);
    }
  }

  return timer;
}

bool rtosal_win32_timer_delete_heap(rtosal_win32_timer_t *timer)
{
  bool done = rtosal_win32_timer_delete_static(timer);

  if (done)
  {
    free(timer);
  }

  return done;
}

bool rtosal_win32_timer_start(rtosal_win32_timer_t *timer)
{
  bool done = false;

  if (has_magic(timer, RTOSAL_WIN32_MAGIC_TIMER))
  {
    AcquireSRWLockExclusive(&timer->lock);
    if (timer->state != RTOSAL_WIN32_TIMER_DELETED)
    {
      timer->next_deadline = rtosal_win32_time_ms64() + timer->period;
      timer->state = RTOSAL_WIN32_TIMER_RUNNING;
      timer->generation++;
      WakeAllConditionVariable(&timer->cond); /* before the lock is released */
      done = true;
    }
    ReleaseSRWLockExclusive(&timer->lock);
  }

  return done;
}

bool rtosal_win32_timer_stop(rtosal_win32_timer_t *timer)
{
  bool done = false;

  if (has_magic(timer, RTOSAL_WIN32_MAGIC_TIMER))
  {
    AcquireSRWLockExclusive(&timer->lock);
    if (timer->state != RTOSAL_WIN32_TIMER_DELETED)
    {
      bool ok = true;

      timer->state = RTOSAL_WIN32_TIMER_STOPPED;
      timer->generation++;
      WakeAllConditionVariable(&timer->cond); /* before the lock is released */
      /* A call in flight ends before stop returns (a one-shot's state already reads
       * stopped then); its own callback can't wait for itself. */
      if (!timer_is_own_thread(timer))
      {
        timer->waiters++;
        while (timer->in_callback && ok)
        {
          ok = (SleepConditionVariableSRW(&timer->cond, &timer->lock, INFINITE, 0UL) != FALSE);
        }
        timer->waiters--;
      }
      done = ok;
    }
    ReleaseSRWLockExclusive(&timer->lock);
  }

  return done;
}

bool rtosal_win32_timer_set_period(rtosal_win32_timer_t *timer, uint32_t period_ms)
{
  bool done = false;

  if ((period_ms > 0U) && has_magic(timer, RTOSAL_WIN32_MAGIC_TIMER))
  {
    AcquireSRWLockExclusive(&timer->lock);
    if (timer->state != RTOSAL_WIN32_TIMER_DELETED)
    {
      timer->period = period_ms;
      if (timer->state == RTOSAL_WIN32_TIMER_RUNNING)
      {
        timer->next_deadline = rtosal_win32_time_ms64() + period_ms; /* restarts */
        timer->generation++;
        WakeAllConditionVariable(&timer->cond); /* before the lock is released */
      }
      done = true;
    }
    ReleaseSRWLockExclusive(&timer->lock);
  }

  return done;
}

bool rtosal_win32_timer_is_active(rtosal_win32_timer_t *timer)
{
  bool active = false;

  if (has_magic(timer, RTOSAL_WIN32_MAGIC_TIMER))
  {
    AcquireSRWLockExclusive(&timer->lock);
    active = (timer->state == RTOSAL_WIN32_TIMER_RUNNING);
    ReleaseSRWLockExclusive(&timer->lock);
  }

  return active;
}

/* ------------------------------------------------------------------------------------- */
/*  Memory pools: a free list through the free blocks                                     */
/* ------------------------------------------------------------------------------------- */

static bool pool_has_block(const void *object)
{
  return ((const rtosal_win32_pool_t *)object)->free_count > 0U;
}

/* A block's next free block, kept in its first bytes (memcpy(): any type may have been
 * there). */
static void *pool_next(const void *block)
{
  void *next = NULL;

  (void)memcpy(&next, block, sizeof(next));
  return next;
}

static void pool_set_next(void *block, void *next)
{
  (void)memcpy(block, &next, sizeof(next));
}

/* The stride for @p block_size and the pool's bytes for @p count blocks; false for 0 or
 * more than UINT32_MAX bytes. */
static bool pool_sizes(uint32_t block_size, uint32_t count, uint64_t *stride, uint64_t *bytes)
{
  bool fit = false;

  if ((block_size > 0U) && (count > 0U))
  {
    *stride = RTOSAL_WIN32_POOL_STRIDE(block_size);
    *bytes = *stride * count; /* at most 2^32 * (2^32 - 1): no overflow */
    fit = (*bytes <= (uint64_t)UINT32_MAX);
  }

  return fit;
}

rtosal_win32_pool_t *rtosal_win32_pool_create_static(rtosal_win32_pool_t *storage,
                                                     rtosal_win32_pool_word_t *buffer,
                                                     uint32_t buffer_words, uint32_t block_size,
                                                     uint32_t count)
{
  rtosal_win32_pool_t *pool = NULL;
  uint64_t stride = 0U;
  uint64_t bytes = 0U;

  if ((storage != NULL) && (buffer != NULL) &&
      (((uintptr_t)buffer % RTOSAL_WIN32_POOL_ALIGN) == 0U) &&
      pool_sizes(block_size, count, &stride, &bytes) &&
      (((uint64_t)buffer_words * sizeof(rtosal_win32_pool_word_t)) >= bytes))
  {
    unsigned char *base = (unsigned char *)buffer;
    uint32_t i;

    (void)memset(storage, 0, sizeof(*storage));
    InitializeSRWLock(&storage->lock);
    InitializeConditionVariable(&storage->cond);
    for (i = 0U; i < count; i++)
    {
      void *next = ((i + 1U) < count) ? (void *)&base[(size_t)stride * (i + 1U)] : NULL;

      pool_set_next(&base[(size_t)stride * i], next);
    }
    storage->free_list = base;
    storage->buffer = base;
    storage->block_size = (uint32_t)stride;
    storage->count = count;
    storage->free_count = count;
    storage->magic = RTOSAL_WIN32_MAGIC_POOL;
    pool = storage;
  }

  return pool;
}

bool rtosal_win32_pool_delete_static(rtosal_win32_pool_t *pool)
{
  bool done = false;

  if (has_magic(pool, RTOSAL_WIN32_MAGIC_POOL))
  {
    AcquireSRWLockExclusive(&pool->lock);
    if (pool->waiters == 0U) /* blocks still out are allowed: they become invalid */
    {
      pool->magic = 0U;
      done = true;
    }
    ReleaseSRWLockExclusive(&pool->lock);
  }

  return done;
}

rtosal_win32_pool_t *rtosal_win32_pool_create_heap(uint32_t block_size, uint32_t count)
{
  rtosal_win32_pool_t *pool = NULL;
  uint64_t stride = 0U;
  uint64_t bytes = 0U;

  if (pool_sizes(block_size, count, &stride, &bytes))
  {
    /* One block: the control block, rounded up to the alignment, then the buffer; malloc()
     * aligns for any type, so the buffer is aligned too. */
    const uint64_t head = ((sizeof(rtosal_win32_pool_t) + RTOSAL_WIN32_POOL_ALIGN - 1U) /
                           RTOSAL_WIN32_POOL_ALIGN) * RTOSAL_WIN32_POOL_ALIGN;
    const uint32_t words = RTOSAL_WIN32_POOL_WORDS(block_size, count);
    const uint64_t total = head + ((uint64_t)words * sizeof(rtosal_win32_pool_word_t));

    if ((total <= (uint64_t)UINT32_MAX) && (total <= (uint64_t)SIZE_MAX))
    {
      unsigned char *memory = (unsigned char *)malloc((size_t)total);

      if (memory != NULL)
      {
        pool = rtosal_win32_pool_create_static(
            (rtosal_win32_pool_t *)(void *)memory,
            (rtosal_win32_pool_word_t *)(void *)&memory[(size_t)head], words, block_size,
            count);
        if (pool == NULL)
        {
          free(memory);
        }
      }
    }
  }

  return pool;
}

bool rtosal_win32_pool_delete_heap(rtosal_win32_pool_t *pool)
{
  bool done = rtosal_win32_pool_delete_static(pool);

  if (done)
  {
    free(pool);
  }

  return done;
}

void *rtosal_win32_pool_alloc(rtosal_win32_pool_t *pool, uint32_t ms)
{
  void *block = NULL;

  if (has_magic(pool, RTOSAL_WIN32_MAGIC_POOL))
  {
    AcquireSRWLockExclusive(&pool->lock);
    if (wait_until(&pool->cond, &pool->lock, &pool->waiters, ms, pool_has_block, pool))
    {
      block = pool->free_list;
      pool->free_list = pool_next(block);
      pool->free_count--;
    }
    ReleaseSRWLockExclusive(&pool->lock);
  }

  return block;
}

bool rtosal_win32_pool_free(rtosal_win32_pool_t *pool, void *block)
{
  bool done = false;

  if ((block != NULL) && has_magic(pool, RTOSAL_WIN32_MAGIC_POOL))
  {
    /* Inside the buffer, on a block's start: compared as integers, since a foreign pointer
     * may point into another object. */
    const uintptr_t at = (uintptr_t)block;
    uintptr_t base;
    uint64_t offset;

    AcquireSRWLockExclusive(&pool->lock);
    base = (uintptr_t)pool->buffer;
    offset = (uint64_t)(at - base);
    if ((at >= base) && (offset < ((uint64_t)pool->block_size * pool->count)) &&
        ((offset % pool->block_size) == 0U) && (pool->free_count < pool->count))
    {
      pool_set_next(block, pool->free_list);
      pool->free_list = block;
      pool->free_count++;
      if (pool->waiters > 0U)
      {
        WakeConditionVariable(&pool->cond); /* before the lock is released */
      }
      done = true;
    }
    ReleaseSRWLockExclusive(&pool->lock);
  }

  return done;
}

uint32_t rtosal_win32_pool_available(rtosal_win32_pool_t *pool)
{
  uint32_t available = 0U;

  if (has_magic(pool, RTOSAL_WIN32_MAGIC_POOL))
  {
    AcquireSRWLockExclusive(&pool->lock);
    available = pool->free_count;
    ReleaseSRWLockExclusive(&pool->lock);
  }

  return available;
}
