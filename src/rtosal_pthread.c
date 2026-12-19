/**
 * @file rtosal_pthread.c
 * @brief OpenRTOSAL with POSIX threads (see rtosal_pthread.h).
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* clock_gettime(), pthread_condattr_setclock(),
                                   pthread_mutexattr_settype() in C99 */
#endif

#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include "rtosal_pthread.h"

#if defined(__APPLE__)
#define RTOSAL_PTHREAD_CLOCK CLOCK_REALTIME /* no pthread_condattr_setclock() */
#else
#define RTOSAL_PTHREAD_CLOCK CLOCK_MONOTONIC
#endif

bool rtosal_pthread_lock(void *mutex, bool take)
{
  pthread_mutex_t *handle = (pthread_mutex_t *)mutex;
  bool done = false;

  if (handle != NULL)
  {
    if (take)
    {
      done = (pthread_mutex_lock(handle) == 0);
    }
    else
    {
      done = (pthread_mutex_unlock(handle) == 0);
    }
  }

  return done;
}

void rtosal_pthread_wake(void *wake)
{
  rtosal_pthread_wake_t *w = (rtosal_pthread_wake_t *)wake;

  if (w != NULL)
  {
    (void)pthread_mutex_lock(&w->mutex);
    w->pending = true;
    (void)pthread_cond_signal(&w->cond);
    (void)pthread_mutex_unlock(&w->mutex);
  }
}

bool rtosal_pthread_wait(rtosal_pthread_wake_t *wake, uint32_t ms)
{
  struct timespec deadline;
  uint32_t wait_ms = (ms == 0U) ? 1U : ms;
  bool woken = false;

  if ((wake != NULL) && (clock_gettime(RTOSAL_PTHREAD_CLOCK, &deadline) == 0))
  {
    int rc = 0;

    deadline.tv_sec += (time_t)(wait_ms / 1000U);
    deadline.tv_nsec += (long)(wait_ms % 1000U) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L)
    {
      deadline.tv_sec += 1;
      deadline.tv_nsec -= 1000000000L;
    }

    (void)pthread_mutex_lock(&wake->mutex);
    /* Spurious wake-ups: wait again until a wake or the deadline. */
    while (!wake->pending && (rc != ETIMEDOUT))
    {
      rc = pthread_cond_timedwait(&wake->cond, &wake->mutex, &deadline);
    }
    woken = wake->pending;
    wake->pending = false;
    (void)pthread_mutex_unlock(&wake->mutex);
  }

  return woken;
}

rtosal_pthread_mutex_t *rtosal_pthread_mutex_init(rtosal_pthread_mutex_t *storage)
{
  pthread_mutexattr_t attr;
  rtosal_pthread_mutex_t *mutex = NULL;

  if (storage != NULL)
  {
    if (pthread_mutexattr_init(&attr) == 0)
    {
      if (pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK) == 0)
      {
        if (pthread_mutex_init(storage, &attr) == 0)
        {
          mutex = storage;
        }
      }
      (void)pthread_mutexattr_destroy(&attr);
    }
  }

  return mutex;
}

bool rtosal_pthread_mutex_deinit(rtosal_pthread_mutex_t *mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    done = (pthread_mutex_destroy(mutex) == 0);
  }

  return done;
}

rtosal_pthread_mutex_t *rtosal_pthread_mutex_create(void)
{
  rtosal_pthread_mutex_t *memory = (rtosal_pthread_mutex_t *)malloc(sizeof(rtosal_pthread_mutex_t));
  rtosal_pthread_mutex_t *mutex = rtosal_pthread_mutex_init(memory);

  if ((mutex == NULL) && (memory != NULL))
  {
    free(memory);
  }

  return mutex;
}

bool rtosal_pthread_mutex_delete(rtosal_pthread_mutex_t *mutex)
{
  bool done = rtosal_pthread_mutex_deinit(mutex);

  if (done)
  {
    free(mutex);
  }

  return done;
}

rtosal_pthread_wake_t *rtosal_pthread_wake_init(rtosal_pthread_wake_t *wake)
{
  pthread_condattr_t attr;
  rtosal_pthread_wake_t *ready = NULL;

  if (wake != NULL)
  {
    if (pthread_condattr_init(&attr) == 0)
    {
      bool clock_set;

#if !defined(__APPLE__)
      clock_set = (pthread_condattr_setclock(&attr, RTOSAL_PTHREAD_CLOCK) == 0);
#else
      clock_set = true;
#endif
      if (clock_set)
      {
        if (pthread_mutex_init(&wake->mutex, NULL) == 0)
        {
          if (pthread_cond_init(&wake->cond, &attr) == 0)
          {
            wake->pending = false;
            ready = wake;
          }
          else
          {
            (void)pthread_mutex_destroy(&wake->mutex); /* undo what was set up */
          }
        }
      }
      (void)pthread_condattr_destroy(&attr);
    }
  }

  return ready;
}

bool rtosal_pthread_wake_deinit(rtosal_pthread_wake_t *wake)
{
  bool done = false;

  if (wake != NULL)
  {
    bool cond_done = (pthread_cond_destroy(&wake->cond) == 0);
    bool mutex_done = (pthread_mutex_destroy(&wake->mutex) == 0);

    done = cond_done && mutex_done;
  }

  return done;
}

rtosal_pthread_wake_t *rtosal_pthread_wake_create(void)
{
  rtosal_pthread_wake_t *memory = (rtosal_pthread_wake_t *)malloc(sizeof(rtosal_pthread_wake_t));
  rtosal_pthread_wake_t *wake = rtosal_pthread_wake_init(memory);

  if ((wake == NULL) && (memory != NULL))
  {
    free(memory);
  }

  return wake;
}

bool rtosal_pthread_wake_delete(rtosal_pthread_wake_t *wake)
{
  bool done = rtosal_pthread_wake_deinit(wake);

  if (done)
  {
    free(wake);
  }

  return done;
}
