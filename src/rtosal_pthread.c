/**
 * @file rtosal_pthread.c
 * @brief OpenRTOSAL with POSIX threads (docs/posix.md).
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* clock_gettime(), pthread_condattr_setclock(),
                                   pthread_attr_setstack() in C99 */
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1 /* pthread_cond_timedwait_relative_np(), which _POSIX_C_SOURCE hides */
#endif
#if defined(__linux__) && !defined(__APPLE__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1 /* glibc's pthread_mutex_clocklock(), which _POSIX_C_SOURCE hides */
#endif

#include <errno.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "rtosal_pthread.h"

/* macOS has no pthread_condattr_setclock(): its timed waits are relative ones
 * (pthread_cond_timedwait_relative_np()), which the wall clock doesn't move. */
#if !defined(__APPLE__)
#define RTOSAL_PTHREAD_CLOCK CLOCK_MONOTONIC
#endif

/* The first 4 bytes of each live object (part of no pthread object's usual contents). */
#define RTOSAL_PTHREAD_MAGIC_MUTEX 0x52544C58U
#define RTOSAL_PTHREAD_MAGIC_SEMAPHORE 0x52544C54U
#define RTOSAL_PTHREAD_MAGIC_QUEUE 0x52544C50U
#define RTOSAL_PTHREAD_MAGIC_EVENT_FLAGS 0x52544C44U
#define RTOSAL_PTHREAD_MAGIC_TIMER 0x52544C4CU
#define RTOSAL_PTHREAD_MAGIC_POOL 0x52544C48U

/* A timer's state. */
#define RTOSAL_PTHREAD_TIMER_STOPPED 0U
#define RTOSAL_PTHREAD_TIMER_RUNNING 1U
#define RTOSAL_PTHREAD_TIMER_DELETED 2U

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

/* A condition variable whose timed waits run on RTOSAL_PTHREAD_CLOCK (macOS: relative waits,
 * timed_wait()). */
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

/* Now on CLOCK_MONOTONIC, in nanoseconds; false if the clock can't be read. */
static bool mono_now_ns(uint64_t *ns)
{
  struct timespec now;
  bool ready = (clock_gettime(CLOCK_MONOTONIC, &now) == 0);

  if (ready)
  {
    *ns = ((uint64_t)now.tv_sec * 1000000000U) + (uint64_t)now.tv_nsec;
  }

  return ready;
}

/* The time @p ms from now on CLOCK_MONOTONIC, in nanoseconds; false if the clock can't be
 * read. */
static bool deadline_after(uint32_t ms, uint64_t *deadline_ns)
{
  bool ready = mono_now_ns(deadline_ns);

  if (ready)
  {
    *deadline_ns += (uint64_t)ms * 1000000U;
  }

  return ready;
}

/* One timed wait on @p cond, until @p deadline_ns on CLOCK_MONOTONIC. On macOS, whose
 * condition variables can't take that clock, a relative wait for the time left (which no
 * wall-clock step moves); a timeout before the deadline counts as a wake-up, so the caller
 * checks its state and waits again for the rest. */
static int timed_wait(pthread_cond_t *cond, pthread_mutex_t *mutex, uint64_t deadline_ns)
{
  int rc = EINVAL;
#if defined(__APPLE__)
  struct timespec left_ts;
  uint64_t now = 0U;

  if (mono_now_ns(&now))
  {
    uint64_t left = (deadline_ns > now) ? (deadline_ns - now) : 0U;

    left_ts.tv_sec = (time_t)(left / 1000000000U);
    left_ts.tv_nsec = (long)(left % 1000000000U);
    rc = pthread_cond_timedwait_relative_np(cond, mutex, &left_ts);
    if ((rc == ETIMEDOUT) && mono_now_ns(&now) && (now < deadline_ns))
    {
      rc = 0; /* early by CLOCK_MONOTONIC: wait again for the rest */
    }
  }
#else
  struct timespec at;

  at.tv_sec = (time_t)(deadline_ns / 1000000000U);
  at.tv_nsec = (long)(deadline_ns % 1000000000U);
  rc = pthread_cond_timedwait(cond, mutex, &at);
#endif

  return rc;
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
    uint64_t deadline = 0U;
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
        rc = timed_wait(cond, mutex, deadline);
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

/* With @p mutex held: wait_until() the flags in *value hold for @p bits and @p mode; then
 * *got = *value & bits, and with RTOSAL_FLAGS_CLEAR those bits are cleared (by this waiter
 * alone). *got stays as it is on false. */
static bool flags_take(pthread_cond_t *cond, pthread_mutex_t *mutex, uint32_t *value,
                       uint32_t *waiters, uint32_t bits, uint32_t mode, uint32_t ms,
                       uint32_t *got)
{
  flags_wait_t wait;
  bool ok;

  wait.value = value;
  wait.bits = bits;
  wait.mode = mode;
  ok = wait_until(cond, mutex, waiters, ms, flags_hold, &wait);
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

/* The mutex is a native recursive pthread mutex, so a lock nobody else holds is one atomic
 * operation in user space, and a contended one is the system's own wait. Beside it, OpenRTOSAL
 * keeps the owner's count of locks (depth), only touched while holding the mutex: a plain
 * mutex locked again by its owner is refused there instead of counted. A second mutex (gate),
 * held only briefly, guards the count of waiting threads, so that a delete can refuse while
 * one waits. Without pthread_mutex_clocklock(), a timed lock sleeps on a condition variable
 * under the gate between its tries, which an unlock that frees the mutex signals. (0.6.0 built
 * the mutex from a condition variable: under contention every unlock woke a waiter that mostly
 * found the mutex taken again, many times slower.)
 *
 * Another thread may end the mutex, and free its memory, as soon as it has taken and released
 * it, even while the unlock that let it go is still running, as POSIX says of its own: a mutex
 * "can be destroyed immediately after it is unlocked". With pthread_mutex_clocklock() the
 * native unlock is the last thing an unlock does. Without it, the unlock that frees the mutex
 * unlocks it under the gate, and a delete takes the gate too: nothing touches the mutex after
 * the gate's own unlock. (0.6.1 and 0.6.2 took the gate after the unlock, and could touch
 * memory already freed.) */

/* Count a thread that starts (@p start) or stops waiting for @p mutex. */
static void mutex_waiting(rtosal_pthread_mutex_t *mutex, bool start)
{
  if (pthread_mutex_lock(&mutex->gate) == 0)
  {
    if (start)
    {
      mutex->waiters++;
    }
    else
    {
      mutex->waiters--;
    }
    (void)pthread_mutex_unlock(&mutex->gate);
  }
}

/* How many threads wait for @p mutex now. */
static uint32_t mutex_waiters(rtosal_pthread_mutex_t *mutex)
{
  uint32_t waiters = 0U;

  if (pthread_mutex_lock(&mutex->gate) == 0)
  {
    waiters = mutex->waiters;
    (void)pthread_mutex_unlock(&mutex->gate);
  }

  return waiters;
}

#if RTOSAL_PTHREAD_MUTEX_CLOCKLOCK

/* Lock @p mutex, held by another thread, waiting until @p deadline_ns on CLOCK_MONOTONIC at
 * the latest: 0 once locked, ETIMEDOUT if not in time, or another error. */
static int mutex_lock_until(rtosal_pthread_mutex_t *mutex, uint64_t deadline_ns)
{
  struct timespec at;
  int rc;

  at.tv_sec = (time_t)(deadline_ns / 1000000000U);
  at.tv_nsec = (long)(deadline_ns % 1000000000U);
  mutex_waiting(mutex, true);
  rc = pthread_mutex_clocklock(&mutex->lock, CLOCK_MONOTONIC, &at);
  mutex_waiting(mutex, false);

  return rc;
}

/* Unlock the last lock on @p mutex, held by the caller, so that it is free. */
static void mutex_release(rtosal_pthread_mutex_t *mutex)
{
  (void)pthread_mutex_unlock(&mutex->lock);
}

#else

/* As above, with no timed lock: under the gate the lock is tried, and between tries the
 * thread sleeps on freed (timed_wait(), so on macOS a relative wait), which mutex_release()
 * signals. The lock is tried after every wake-up, and once more after the deadline. */
static int mutex_lock_until(rtosal_pthread_mutex_t *mutex, uint64_t deadline_ns)
{
  int wait_rc = 0;
  int rc = pthread_mutex_lock(&mutex->gate);

  if (rc == 0)
  {
    mutex->waiters++;
    mutex->timed++;
    rc = pthread_mutex_trylock(&mutex->lock);
    while ((rc == EBUSY) && (wait_rc == 0))
    {
      wait_rc = timed_wait(&mutex->freed, &mutex->gate, deadline_ns);
      rc = ((wait_rc == 0) || (wait_rc == ETIMEDOUT)) ? pthread_mutex_trylock(&mutex->lock)
                                                       : wait_rc;
    }
    mutex->timed--;
    mutex->waiters--;
    (void)pthread_mutex_unlock(&mutex->gate);
    if (rc == EBUSY)
    {
      rc = ETIMEDOUT; /* still held after the deadline */
    }
  }

  return rc;
}

/* Unlock the last lock on @p mutex, held by the caller, under the gate, and wake a timed
 * waiter if one sleeps. A timed waiter counts itself and tries the lock under the gate too, so
 * either its try finds the mutex free or this finds it counted. */
static void mutex_release(rtosal_pthread_mutex_t *mutex)
{
  bool gated = (pthread_mutex_lock(&mutex->gate) == 0);

  (void)pthread_mutex_unlock(&mutex->lock);
  if (gated)
  {
    if (mutex->timed > 0U)
    {
      (void)pthread_cond_signal(&mutex->freed);
    }
    (void)pthread_mutex_unlock(&mutex->gate);
  }
}

#endif

static bool mutex_take(rtosal_pthread_mutex_t *mutex, uint32_t ms)
{
  bool locked = false;
  uint64_t deadline = 0U;
  int rc;

  if (has_magic(mutex, RTOSAL_PTHREAD_MAGIC_MUTEX))
  {
    /* 0: taken (it was free, or the caller holds it already); EBUSY: another thread holds it;
     * EAGAIN: the caller holds it as often as the C library allows (macOS: 65535 times). */
    rc = pthread_mutex_trylock(&mutex->lock);
    if ((rc == EBUSY) && (ms == RTOSAL_WAIT_FOREVER))
    {
      mutex_waiting(mutex, true);
      rc = pthread_mutex_lock(&mutex->lock);
      mutex_waiting(mutex, false);
    }
    else if ((rc == EBUSY) && (ms != RTOSAL_NO_WAIT))
    {
      rc = deadline_after(ms, &deadline) ? mutex_lock_until(mutex, deadline) : EINVAL;
    }
    else
    {
      /* Taken, refused, or no wait. */
    }
    if (rc == 0)
    {
      /* Held now. depth above 0 means the caller held it already (the lock is recursive):
       * counted for a recursive mutex, refused for a plain one (no deadlock). */
      if ((mutex->depth == 0U) || (mutex->recursive && (mutex->depth < UINT32_MAX)))
      {
        mutex->depth++;
        locked = true;
      }
      else
      {
        (void)pthread_mutex_unlock(&mutex->lock); /* the lock just taken */
      }
    }
  }

  return locked;
}

static bool mutex_give(rtosal_pthread_mutex_t *mutex)
{
  bool unlocked = false;
  uint32_t held;
  int rc;

  if (has_magic(mutex, RTOSAL_PTHREAD_MAGIC_MUTEX))
  {
    /* The try succeeds only for the owner (one lock more) or while the mutex is free (depth
     * 0). EAGAIN comes to the owner alone, when it holds the mutex as often as the C library
     * allows. Another thread's mutex gives EBUSY, and is left alone. */
    rc = pthread_mutex_trylock(&mutex->lock);
    if ((rc == 0) || (rc == EAGAIN))
    {
      held = mutex->depth;
      if (held > 0U)
      {
        mutex->depth = held - 1U;
        (void)pthread_mutex_unlock(&mutex->lock); /* the lock the take added */
        unlocked = true;
      }
      if ((rc == 0) && (held > 1U))
      {
        (void)pthread_mutex_unlock(&mutex->lock); /* the try's: the owner holds it still */
      }
      else if (rc == 0)
      {
        /* The try's is the last lock: that was the owner's last, or the mutex was free and only
         * the try held it, perhaps just as a timed waiter tried it. */
        mutex_release(mutex);
      }
      else
      {
        /* EAGAIN: the owner holds it still. */
      }
    }
  }

  return unlocked;
}

static rtosal_pthread_mutex_t *mutex_init(rtosal_pthread_mutex_t *storage, bool recursive)
{
  rtosal_pthread_mutex_t *mutex = NULL;
  pthread_mutexattr_t attr;
  bool lock_made = false;
  bool gate_made = false;

  if ((storage != NULL) && (pthread_mutexattr_init(&attr) == 0))
  {
    (void)memset(storage, 0, sizeof(*storage));
    lock_made = (pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE) == 0) &&
                (pthread_mutex_init(&storage->lock, &attr) == 0);
    (void)pthread_mutexattr_destroy(&attr);
#if RTOSAL_PTHREAD_MUTEX_CLOCKLOCK
    gate_made = lock_made && (pthread_mutex_init(&storage->gate, NULL) == 0);
#else
    gate_made = lock_made && pair_init(&storage->gate, &storage->freed);
#endif
    if (gate_made)
    {
      storage->recursive = recursive;
      storage->magic = RTOSAL_PTHREAD_MAGIC_MUTEX;
      mutex = storage;
    }
    else if (lock_made)
    {
      (void)pthread_mutex_destroy(&storage->lock); /* undo what was set up */
    }
    else
    {
      /* nothing was set up */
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

  /* The try fails while another thread holds the mutex; the caller's own lock shows as a depth
   * above 0, or as EAGAIN at the C library's limit. Counting the waiters takes the gate: an
   * unlock that let the mutex go under it has left. */
  if (has_magic(mutex, RTOSAL_PTHREAD_MAGIC_MUTEX) &&
      (pthread_mutex_trylock(&mutex->lock) == 0))
  {
    bool was_free = (mutex->depth == 0U);
    bool idle = was_free && (mutex_waiters(mutex) == 0U);

    if (idle)
    {
      mutex->magic = 0U; /* later calls fail the check */
    }
    if (was_free)
    {
      mutex_release(mutex); /* if refused: wakes a timed waiter that tried as the try held it */
    }
    else
    {
      (void)pthread_mutex_unlock(&mutex->lock); /* the caller holds it still */
    }
    if (idle)
    {
      bool lock_done = (pthread_mutex_destroy(&mutex->lock) == 0);
#if RTOSAL_PTHREAD_MUTEX_CLOCKLOCK
      bool gate_done = (pthread_mutex_destroy(&mutex->gate) == 0);
#else
      bool gate_done = pair_destroy(&mutex->gate, &mutex->freed);
#endif

      done = lock_done && gate_done;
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
  uint64_t deadline = 0U;
  bool woken = false;

  if ((wake != NULL) && deadline_after((ms == 0U) ? 1U : ms, &deadline) &&
      (pthread_mutex_lock(&wake->mutex) == 0))
  {
    int rc = 0;

    /* Spurious wake-ups wait again, until a wake or the deadline; any other error ends the
     * wait (false, the flag left as it is). */
    while (!wake->pending && (rc == 0))
    {
      rc = timed_wait(&wake->cond, &wake->mutex, deadline);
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

/* The thread's id in its record, under the record's lock: the thread stores it at its start
 * and its creator once pthread_create() returns, which may be later (both the same id). */
static void thread_store_id(rtosal_pthread_thread_t *thread, pthread_t id)
{
  if (pthread_mutex_lock(&thread->lock) == 0)
  {
    thread->id = id;
    (void)pthread_mutex_unlock(&thread->lock);
  }
}

/* With the record's lock held: whether the caller is the record's thread (not from self(),
 * which is NULL in the thread if its key couldn't be set). */
static bool thread_is_caller(const rtosal_pthread_thread_t *thread)
{
  return pthread_equal(pthread_self(), thread->id) != 0;
}

/* Every OpenRTOSAL thread starts here: its id, its record in the key, the entry, then
 * ended. */
static void *thread_start(void *arg)
{
  rtosal_pthread_thread_t *thread = (rtosal_pthread_thread_t *)arg;

  thread_store_id(thread, pthread_self());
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

/* The attributes: the creator's scheduling, inherited when @p priority is its own (glibc
 * can't set some policies explicitly, such as SCHED_BATCH and SCHED_IDLE), else its policy at
 * @p priority, explicitly; the stack in @p stack, or (NULL) from the system, @p stack_bytes 0
 * its default size. */
static bool thread_attr_set(pthread_attr_t *attr, void *stack, uint32_t stack_bytes,
                            int priority)
{
  struct sched_param param;
  int policy = 0;
  bool set = false;

  (void)memset(&param, 0, sizeof(param));
  if (pthread_getschedparam(pthread_self(), &policy, &param) == 0)
  {
    if (priority == param.sched_priority)
    {
      set = (pthread_attr_setinheritsched(attr, PTHREAD_INHERIT_SCHED) == 0);
    }
    else if (priority_in_range(policy, priority))
    {
      param.sched_priority = priority;
      set = (pthread_attr_setinheritsched(attr, PTHREAD_EXPLICIT_SCHED) == 0) &&
            (pthread_attr_setschedpolicy(attr, policy) == 0) &&
            (pthread_attr_setschedparam(attr, &param) == 0);
    }
    else
    {
      /* a priority the caller's policy hasn't */
    }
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
  pthread_t id;

  if (key_ready() && pair_init(&storage->lock, &storage->cond))
  {
    if (pthread_attr_init(&attr) == 0)
    {
      if (thread_attr_set(&attr, stack, stack_bytes, priority))
      {
        storage->entry = entry;
        storage->arg = arg;
        storage->ended = false;
        storage->flags = 0U;
        storage->flag_waiters = 0U;
        if (pthread_create(&id, &attr, thread_start, storage) == 0)
        {
          thread_store_id(storage, id);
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

  if ((thread != NULL) && (pthread_mutex_lock(&thread->lock) == 0))
  {
    bool ended = thread->ended && !thread_is_caller(thread);
    pthread_t id = thread->id;

    (void)pthread_mutex_unlock(&thread->lock);
    /* Only once it has ended: a thread can't be stopped safely. The one pthread_join(). */
    if (ended && (pthread_join(id, NULL) == 0))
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

  if ((thread != NULL) && (pthread_mutex_lock(&thread->lock) == 0))
  {
    if (!thread_is_caller(thread)) /* joining itself would never return */
    {
      int rc = 0;

      while (!thread->ended && (rc == 0))
      {
        rc = pthread_cond_wait(&thread->cond, &thread->lock);
      }
      joined = thread->ended;
    }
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

  if ((thread != NULL) && (pthread_mutex_lock(&thread->lock) == 0))
  {
    struct sched_param param;
    int policy = 0;
    pthread_t id = thread->id; /* stored by the creator, or by the thread at its start */

    (void)pthread_mutex_unlock(&thread->lock);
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

/* What a thread nobody joins starts with: its entry and argument, in a small block from
 * malloc() that the new thread frees before running the entry. */
typedef struct
{
  rtosal_thread_fn_t entry;
  void *arg;
} rtosal_pthread_detached_t;

static void *detached_start(void *arg)
{
  rtosal_pthread_detached_t start = *(const rtosal_pthread_detached_t *)arg;

  free(arg);
  start.entry(start.arg);

  return NULL;
}

bool rtosal_pthread_thread_create_detached(uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                           void *arg, int priority, const char *name)
{
  rtosal_pthread_detached_t *start;
  pthread_attr_t attr;
  pthread_t id;
  bool started = false;

  (void)name; /* POSIX keeps no name */
  if (entry != NULL)
  {
    start = (rtosal_pthread_detached_t *)malloc(sizeof(*start));
    if (start != NULL)
    {
      start->entry = entry;
      start->arg = arg;
      if (pthread_attr_init(&attr) == 0)
      {
        if (thread_attr_set(&attr, NULL, stack_bytes, priority) &&
            (pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) == 0))
        {
          started = (pthread_create(&id, &attr, detached_start, start) == 0);
        }
        (void)pthread_attr_destroy(&attr);
      }
      if (!started)
      {
        free(start); /* no thread has it */
      }
    }
  }

  return started;
}

/* ------------------------------------------------------------------------------------- */
/*  calloc, free and sleep                                                                */
/* ------------------------------------------------------------------------------------- */

void *rtosal_pthread_calloc(uint32_t count, uint32_t size)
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

void rtosal_pthread_free(void *p)
{
  free(p); /* free(NULL) does nothing */
}

void rtosal_pthread_sleep_ms(uint32_t ms)
{
  struct timespec want;
  struct timespec left;

  if (ms != 0U)
  {
    want.tv_sec = (time_t)(ms / 1000U);
    want.tv_nsec = (long)(ms % 1000U) * 1000000L;
    /* A signal ends nanosleep() early: sleep on for what is left. */
    while ((nanosleep(&want, &left) != 0) && (errno == EINTR))
    {
      want = left;
    }
  }
}

/* ------------------------------------------------------------------------------------- */
/*  Time                                                                                  */
/* ------------------------------------------------------------------------------------- */

uint64_t rtosal_pthread_time_ms64(void)
{
  struct timespec now;
  uint64_t ms = 0U;

  if (clock_gettime(CLOCK_MONOTONIC, &now) == 0)
  {
    ms = ((uint64_t)now.tv_sec * 1000U) + ((uint64_t)now.tv_nsec / 1000000U);
  }

  return ms;
}

uint32_t rtosal_pthread_time_ms(void)
{
  return (uint32_t)rtosal_pthread_time_ms64(); /* modulo 2^32 */
}

/* ------------------------------------------------------------------------------------- */
/*  Event flags                                                                           */
/* ------------------------------------------------------------------------------------- */

rtosal_pthread_event_flags_t *rtosal_pthread_event_flags_create_static(
    rtosal_pthread_event_flags_t *storage)
{
  rtosal_pthread_event_flags_t *flags = NULL;

  if (storage != NULL)
  {
    (void)memset(storage, 0, sizeof(*storage));
    if (pair_init(&storage->lock, &storage->cond))
    {
      storage->magic = RTOSAL_PTHREAD_MAGIC_EVENT_FLAGS;
      flags = storage;
    }
  }

  return flags;
}

bool rtosal_pthread_event_flags_delete_static(rtosal_pthread_event_flags_t *flags)
{
  bool done = false;

  if (has_magic(flags, RTOSAL_PTHREAD_MAGIC_EVENT_FLAGS) &&
      (pthread_mutex_lock(&flags->lock) == 0))
  {
    bool idle = (flags->waiters == 0U);

    if (idle)
    {
      flags->magic = 0U;
    }
    (void)pthread_mutex_unlock(&flags->lock);
    if (idle)
    {
      done = pair_destroy(&flags->lock, &flags->cond);
    }
  }

  return done;
}

rtosal_pthread_event_flags_t *rtosal_pthread_event_flags_create_heap(void)
{
  rtosal_pthread_event_flags_t *memory =
      (rtosal_pthread_event_flags_t *)malloc(sizeof(rtosal_pthread_event_flags_t));
  rtosal_pthread_event_flags_t *flags = rtosal_pthread_event_flags_create_static(memory);

  if ((flags == NULL) && (memory != NULL))
  {
    free(memory);
  }

  return flags;
}

bool rtosal_pthread_event_flags_delete_heap(rtosal_pthread_event_flags_t *flags)
{
  bool done = rtosal_pthread_event_flags_delete_static(flags);

  if (done)
  {
    free(flags);
  }

  return done;
}

bool rtosal_pthread_event_flags_set(rtosal_pthread_event_flags_t *flags, uint32_t bits)
{
  bool done = false;

  if ((bits != 0U) && has_magic(flags, RTOSAL_PTHREAD_MAGIC_EVENT_FLAGS) &&
      (pthread_mutex_lock(&flags->lock) == 0))
  {
    flags->bits |= bits;
    if (flags->waiters > 0U)
    {
      (void)pthread_cond_broadcast(&flags->cond); /* each waiter checks its own bits */
    }
    done = true;
    (void)pthread_mutex_unlock(&flags->lock);
  }

  return done;
}

bool rtosal_pthread_event_flags_clear(rtosal_pthread_event_flags_t *flags, uint32_t bits)
{
  bool done = false;

  if ((bits != 0U) && has_magic(flags, RTOSAL_PTHREAD_MAGIC_EVENT_FLAGS) &&
      (pthread_mutex_lock(&flags->lock) == 0))
  {
    flags->bits &= ~bits;
    done = true;
    (void)pthread_mutex_unlock(&flags->lock);
  }

  return done;
}

uint32_t rtosal_pthread_event_flags_get(rtosal_pthread_event_flags_t *flags)
{
  uint32_t bits = 0U;

  if (has_magic(flags, RTOSAL_PTHREAD_MAGIC_EVENT_FLAGS) &&
      (pthread_mutex_lock(&flags->lock) == 0))
  {
    bits = flags->bits;
    (void)pthread_mutex_unlock(&flags->lock);
  }

  return bits;
}

bool rtosal_pthread_event_flags_wait(rtosal_pthread_event_flags_t *flags, uint32_t bits,
                                     uint32_t mode, uint32_t ms, uint32_t *got)
{
  uint32_t taken = 0U;
  bool ok = false;

  if (flags_args_valid(bits, mode) && has_magic(flags, RTOSAL_PTHREAD_MAGIC_EVENT_FLAGS) &&
      (pthread_mutex_lock(&flags->lock) == 0))
  {
    ok = flags_take(&flags->cond, &flags->lock, &flags->bits, &flags->waiters, bits, mode, ms,
                    &taken);
    (void)pthread_mutex_unlock(&flags->lock);
  }
  if (got != NULL)
  {
    *got = taken;
  }

  return ok;
}

/* ------------------------------------------------------------------------------------- */
/*  Thread flags: in the thread's record, under its lock                                 */
/* ------------------------------------------------------------------------------------- */

bool rtosal_pthread_thread_flags_set(rtosal_pthread_thread_t *thread, uint32_t bits)
{
  bool done = false;

  if ((thread != NULL) && (bits != 0U) && (pthread_mutex_lock(&thread->lock) == 0))
  {
    thread->flags |= bits;
    if (thread->flag_waiters > 0U)
    {
      (void)pthread_cond_broadcast(&thread->cond); /* the cond is shared with the joiners */
    }
    done = true;
    (void)pthread_mutex_unlock(&thread->lock);
  }

  return done;
}

bool rtosal_pthread_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms,
                                      uint32_t *got)
{
  rtosal_pthread_thread_t *self = NULL;
  uint32_t taken = 0U;
  bool ok = false;

  if (flags_args_valid(bits, mode))
  {
    self = rtosal_pthread_thread_self();
  }
  if ((self != NULL) && (pthread_mutex_lock(&self->lock) == 0))
  {
    ok = flags_take(&self->cond, &self->lock, &self->flags, &self->flag_waiters, bits, mode, ms,
                    &taken);
    (void)pthread_mutex_unlock(&self->lock);
  }
  if (got != NULL)
  {
    *got = taken;
  }

  return ok;
}

bool rtosal_pthread_thread_flags_clear(uint32_t bits)
{
  rtosal_pthread_thread_t *self = (bits != 0U) ? rtosal_pthread_thread_self() : NULL;
  bool done = false;

  if ((self != NULL) && (pthread_mutex_lock(&self->lock) == 0))
  {
    self->flags &= ~bits;
    done = true;
    (void)pthread_mutex_unlock(&self->lock);
  }

  return done;
}

uint32_t rtosal_pthread_thread_flags_get(void)
{
  rtosal_pthread_thread_t *self = rtosal_pthread_thread_self();
  uint32_t flags = 0U;

  if ((self != NULL) && (pthread_mutex_lock(&self->lock) == 0))
  {
    flags = self->flags;
    (void)pthread_mutex_unlock(&self->lock);
  }

  return flags;
}

/* ------------------------------------------------------------------------------------- */
/*  Timers: a thread per timer, waiting for its deadline on a condition variable        */
/* ------------------------------------------------------------------------------------- */

/* True when the caller is the timer's own thread (its callback). */
static bool timer_is_own_thread(const rtosal_pthread_timer_t *timer)
{
  return pthread_equal(pthread_self(), timer->thread) != 0;
}

/* With the lock held, the deadline due: one call of fn, the lock released around it. A
 * one-shot is stopped first; a periodic timer's deadline moves one period on afterwards,
 * unless a start, stop or set_period came meanwhile (the generation changed). False if the
 * lock can't be taken again. */
static bool timer_call(rtosal_pthread_timer_t *timer)
{
  const uint32_t generation = timer->generation;
  bool held;

  if (!timer->periodic)
  {
    timer->state = RTOSAL_PTHREAD_TIMER_STOPPED;
  }
  timer->in_callback = true;
  (void)pthread_mutex_unlock(&timer->lock);
  timer->fn(timer->arg); /* fn and arg never change after create */
  held = (pthread_mutex_lock(&timer->lock) == 0);
  if (held)
  {
    timer->in_callback = false;
    if (timer->periodic && (timer->generation == generation))
    {
      timer->next_deadline += timer->period; /* a late call catches up */
    }
    (void)pthread_cond_broadcast(&timer->cond); /* stop() may wait for this call */
  }

  return held;
}

/* With the lock held: wait until the deadline while running, else until a change. False on
 * an error (the timer's thread then ends). The deadline is on rtosal_pthread_time_ms64()'s
 * clock, CLOCK_MONOTONIC; timed_wait() waits for it there (a relative wait on macOS, where a
 * wake-up before it just loops in timer_main()). */
static bool timer_sleep(rtosal_pthread_timer_t *timer)
{
  int rc;

  if (timer->state == RTOSAL_PTHREAD_TIMER_RUNNING)
  {
    rc = timed_wait(&timer->cond, &timer->lock, timer->next_deadline * 1000000U);
  }
  else
  {
    rc = pthread_cond_wait(&timer->cond, &timer->lock);
  }

  return (rc == 0) || (rc == ETIMEDOUT);
}

/* The timer's thread: calls fn at each deadline while running, until deleted. */
static void *timer_main(void *arg)
{
  rtosal_pthread_timer_t *timer = (rtosal_pthread_timer_t *)arg;
  bool held = (pthread_mutex_lock(&timer->lock) == 0);
  bool alive = held;

  while (alive && (timer->state != RTOSAL_PTHREAD_TIMER_DELETED))
  {
    if ((timer->state == RTOSAL_PTHREAD_TIMER_RUNNING) &&
        (rtosal_pthread_time_ms64() >= timer->next_deadline))
    {
      held = timer_call(timer);
      alive = held;
    }
    else
    {
      alive = timer_sleep(timer);
    }
  }
  if (held)
  {
    (void)pthread_mutex_unlock(&timer->lock);
  }

  return NULL;
}

rtosal_pthread_timer_t *rtosal_pthread_timer_create_static(rtosal_pthread_timer_t *storage,
                                                           rtosal_timer_fn_t fn, void *arg,
                                                           uint32_t period_ms, bool periodic)
{
  rtosal_pthread_timer_t *timer = NULL;

  if ((storage != NULL) && (fn != NULL) && (period_ms > 0U))
  {
    (void)memset(storage, 0, sizeof(*storage));
    if (pair_init(&storage->lock, &storage->cond))
    {
      storage->fn = fn;
      storage->arg = arg;
      storage->period = period_ms;
      storage->periodic = periodic;
      storage->state = RTOSAL_PTHREAD_TIMER_STOPPED;
      storage->magic = RTOSAL_PTHREAD_MAGIC_TIMER;
      if (pthread_create(&storage->thread, NULL, timer_main, storage) == 0)
      {
        timer = storage;
      }
      else
      {
        storage->magic = 0U;
        (void)pair_destroy(&storage->lock, &storage->cond); /* undo what was set up */
      }
    }
  }

  return timer;
}

bool rtosal_pthread_timer_delete_static(rtosal_pthread_timer_t *timer)
{
  bool done = false;

  if (has_magic(timer, RTOSAL_PTHREAD_MAGIC_TIMER) && (pthread_mutex_lock(&timer->lock) == 0))
  {
    bool go = (timer->waiters == 0U) && !timer_is_own_thread(timer);

    if (go)
    {
      timer->magic = 0U; /* later calls fail the check */
      timer->state = RTOSAL_PTHREAD_TIMER_DELETED;
      timer->generation++;
      (void)pthread_cond_broadcast(&timer->cond); /* before the lock is released */
    }
    (void)pthread_mutex_unlock(&timer->lock);
    /* The thread ends after a call in flight; then nothing uses the timer. */
    if (go && (pthread_join(timer->thread, NULL) == 0))
    {
      done = pair_destroy(&timer->lock, &timer->cond);
    }
  }

  return done;
}

rtosal_pthread_timer_t *rtosal_pthread_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                         uint32_t period_ms, bool periodic)
{
  rtosal_pthread_timer_t *timer = NULL;

  if ((fn != NULL) && (period_ms > 0U))
  {
    rtosal_pthread_timer_t *memory =
        (rtosal_pthread_timer_t *)malloc(sizeof(rtosal_pthread_timer_t));

    timer = rtosal_pthread_timer_create_static(memory, fn, arg, period_ms, periodic);
    if ((timer == NULL) && (memory != NULL))
    {
      free(memory);
    }
  }

  return timer;
}

bool rtosal_pthread_timer_delete_heap(rtosal_pthread_timer_t *timer)
{
  bool done = rtosal_pthread_timer_delete_static(timer);

  if (done)
  {
    free(timer);
  }

  return done;
}

bool rtosal_pthread_timer_start(rtosal_pthread_timer_t *timer)
{
  bool done = false;

  if (has_magic(timer, RTOSAL_PTHREAD_MAGIC_TIMER) && (pthread_mutex_lock(&timer->lock) == 0))
  {
    if (timer->state != RTOSAL_PTHREAD_TIMER_DELETED)
    {
      timer->next_deadline = rtosal_pthread_time_ms64() + timer->period;
      timer->state = RTOSAL_PTHREAD_TIMER_RUNNING;
      timer->generation++;
      (void)pthread_cond_broadcast(&timer->cond); /* before the lock is released */
      done = true;
    }
    (void)pthread_mutex_unlock(&timer->lock);
  }

  return done;
}

bool rtosal_pthread_timer_stop(rtosal_pthread_timer_t *timer)
{
  bool done = false;

  if (has_magic(timer, RTOSAL_PTHREAD_MAGIC_TIMER) && (pthread_mutex_lock(&timer->lock) == 0))
  {
    if (timer->state != RTOSAL_PTHREAD_TIMER_DELETED)
    {
      int rc = 0;

      timer->state = RTOSAL_PTHREAD_TIMER_STOPPED;
      timer->generation++;
      (void)pthread_cond_broadcast(&timer->cond); /* before the lock is released */
      /* A call in flight ends before stop returns (a one-shot's state already reads
       * stopped then); its own callback can't wait for itself. */
      if (!timer_is_own_thread(timer))
      {
        timer->waiters++;
        while (timer->in_callback && (rc == 0))
        {
          rc = pthread_cond_wait(&timer->cond, &timer->lock);
        }
        timer->waiters--;
      }
      done = (rc == 0);
    }
    (void)pthread_mutex_unlock(&timer->lock);
  }

  return done;
}

bool rtosal_pthread_timer_set_period(rtosal_pthread_timer_t *timer, uint32_t period_ms)
{
  bool done = false;

  if ((period_ms > 0U) && has_magic(timer, RTOSAL_PTHREAD_MAGIC_TIMER) &&
      (pthread_mutex_lock(&timer->lock) == 0))
  {
    if (timer->state != RTOSAL_PTHREAD_TIMER_DELETED)
    {
      timer->period = period_ms;
      if (timer->state == RTOSAL_PTHREAD_TIMER_RUNNING)
      {
        timer->next_deadline = rtosal_pthread_time_ms64() + period_ms; /* restarts */
        timer->generation++;
        (void)pthread_cond_broadcast(&timer->cond); /* before the lock is released */
      }
      done = true;
    }
    (void)pthread_mutex_unlock(&timer->lock);
  }

  return done;
}

bool rtosal_pthread_timer_is_active(rtosal_pthread_timer_t *timer)
{
  bool active = false;

  if (has_magic(timer, RTOSAL_PTHREAD_MAGIC_TIMER) && (pthread_mutex_lock(&timer->lock) == 0))
  {
    active = (timer->state == RTOSAL_PTHREAD_TIMER_RUNNING);
    (void)pthread_mutex_unlock(&timer->lock);
  }

  return active;
}

/* ------------------------------------------------------------------------------------- */
/*  Memory pools: a free list through the free blocks                                     */
/* ------------------------------------------------------------------------------------- */

static bool pool_has_block(const void *object)
{
  return ((const rtosal_pthread_pool_t *)object)->free_count > 0U;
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
    *stride = RTOSAL_PTHREAD_POOL_STRIDE(block_size);
    *bytes = *stride * count; /* at most 2^32 * (2^32 - 1): no overflow */
    fit = (*bytes <= (uint64_t)UINT32_MAX);
  }

  return fit;
}

rtosal_pthread_pool_t *rtosal_pthread_pool_create_static(rtosal_pthread_pool_t *storage,
                                                         rtosal_pthread_pool_word_t *buffer,
                                                         uint32_t buffer_words,
                                                         uint32_t block_size, uint32_t count)
{
  rtosal_pthread_pool_t *pool = NULL;
  uint64_t stride = 0U;
  uint64_t bytes = 0U;

  if ((storage != NULL) && (buffer != NULL) &&
      (((uintptr_t)buffer % RTOSAL_PTHREAD_POOL_ALIGN) == 0U) &&
      pool_sizes(block_size, count, &stride, &bytes) &&
      (((uint64_t)buffer_words * sizeof(rtosal_pthread_pool_word_t)) >= bytes))
  {
    (void)memset(storage, 0, sizeof(*storage));
    if (pair_init(&storage->lock, &storage->cond))
    {
      unsigned char *base = (unsigned char *)buffer;
      uint32_t i;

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
      storage->magic = RTOSAL_PTHREAD_MAGIC_POOL;
      pool = storage;
    }
  }

  return pool;
}

bool rtosal_pthread_pool_delete_static(rtosal_pthread_pool_t *pool)
{
  bool done = false;

  if (has_magic(pool, RTOSAL_PTHREAD_MAGIC_POOL) && (pthread_mutex_lock(&pool->lock) == 0))
  {
    bool idle = (pool->waiters == 0U); /* blocks still out are allowed: they become invalid */

    if (idle)
    {
      pool->magic = 0U;
    }
    (void)pthread_mutex_unlock(&pool->lock);
    if (idle)
    {
      done = pair_destroy(&pool->lock, &pool->cond);
    }
  }

  return done;
}

rtosal_pthread_pool_t *rtosal_pthread_pool_create_heap(uint32_t block_size, uint32_t count)
{
  rtosal_pthread_pool_t *pool = NULL;
  uint64_t stride = 0U;
  uint64_t bytes = 0U;

  if (pool_sizes(block_size, count, &stride, &bytes))
  {
    /* One block: the control block, rounded up to the alignment, then the buffer; malloc()
     * aligns for any type, so the buffer is aligned too. */
    const uint64_t head = ((sizeof(rtosal_pthread_pool_t) + RTOSAL_PTHREAD_POOL_ALIGN - 1U) /
                           RTOSAL_PTHREAD_POOL_ALIGN) * RTOSAL_PTHREAD_POOL_ALIGN;
    const uint32_t words = RTOSAL_PTHREAD_POOL_WORDS(block_size, count);
    const uint64_t total = head + ((uint64_t)words * sizeof(rtosal_pthread_pool_word_t));

    if ((total <= (uint64_t)UINT32_MAX) && (total <= (uint64_t)SIZE_MAX))
    {
      unsigned char *memory = (unsigned char *)malloc((size_t)total);

      if (memory != NULL)
      {
        pool = rtosal_pthread_pool_create_static(
            (rtosal_pthread_pool_t *)(void *)memory,
            (rtosal_pthread_pool_word_t *)(void *)&memory[(size_t)head], words, block_size,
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

bool rtosal_pthread_pool_delete_heap(rtosal_pthread_pool_t *pool)
{
  bool done = rtosal_pthread_pool_delete_static(pool);

  if (done)
  {
    free(pool);
  }

  return done;
}

void *rtosal_pthread_pool_alloc(rtosal_pthread_pool_t *pool, uint32_t ms)
{
  void *block = NULL;

  if (has_magic(pool, RTOSAL_PTHREAD_MAGIC_POOL) && (pthread_mutex_lock(&pool->lock) == 0))
  {
    if (wait_until(&pool->cond, &pool->lock, &pool->waiters, ms, pool_has_block, pool))
    {
      block = pool->free_list;
      pool->free_list = pool_next(block);
      pool->free_count--;
    }
    (void)pthread_mutex_unlock(&pool->lock);
  }

  return block;
}

bool rtosal_pthread_pool_free(rtosal_pthread_pool_t *pool, void *block)
{
  bool done = false;

  if ((block != NULL) && has_magic(pool, RTOSAL_PTHREAD_MAGIC_POOL) &&
      (pthread_mutex_lock(&pool->lock) == 0))
  {
    /* Inside the buffer, on a block's start: compared as integers, since a foreign pointer
     * may point into another object. */
    const uintptr_t at = (uintptr_t)block;
    const uintptr_t base = (uintptr_t)pool->buffer;
    const uint64_t offset = (uint64_t)(at - base);

    if ((at >= base) && (offset < ((uint64_t)pool->block_size * pool->count)) &&
        ((offset % pool->block_size) == 0U) && (pool->free_count < pool->count))
    {
      pool_set_next(block, pool->free_list);
      pool->free_list = block;
      pool->free_count++;
      if (pool->waiters > 0U)
      {
        (void)pthread_cond_signal(&pool->cond); /* before the lock is released */
      }
      done = true;
    }
    (void)pthread_mutex_unlock(&pool->lock);
  }

  return done;
}

uint32_t rtosal_pthread_pool_available(rtosal_pthread_pool_t *pool)
{
  uint32_t available = 0U;

  if (has_magic(pool, RTOSAL_PTHREAD_MAGIC_POOL) && (pthread_mutex_lock(&pool->lock) == 0))
  {
    available = pool->free_count;
    (void)pthread_mutex_unlock(&pool->lock);
  }

  return available;
}
