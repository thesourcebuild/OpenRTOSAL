/**
 * @file rtosal_pthread.c
 * @brief OpenRTOSAL with POSIX threads (see rtosal_pthread.h).
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* clock_gettime(), pthread_condattr_setclock() in C99 */
#endif

#include <errno.h>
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

bool rtosal_pthread_wake_init(rtosal_pthread_wake_t *wake)
{
  pthread_condattr_t attr;
  bool ok = false;

  if ((wake != NULL) && (pthread_condattr_init(&attr) == 0))
  {
#if !defined(__APPLE__)
    ok = (pthread_condattr_setclock(&attr, RTOSAL_PTHREAD_CLOCK) == 0);
#else
    ok = true;
#endif
    ok = ok && (pthread_mutex_init(&wake->mutex, NULL) == 0);
    ok = ok && (pthread_cond_init(&wake->cond, &attr) == 0);
    (void)pthread_condattr_destroy(&attr);
    wake->pending = false;
  }

  return ok;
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
