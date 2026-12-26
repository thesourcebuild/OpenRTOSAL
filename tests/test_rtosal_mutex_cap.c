/**
 * @file test_rtosal_mutex_cap.c
 * @brief The POSIX mutex at the C library's limit of recursive locks (Linux, GNU ld).
 *
 * A C library caps how often a recursive pthread mutex may be locked by its owner (macOS at
 * 65535), and a lock past the cap gives EAGAIN. Here the pthread mutex calls are wrapped (ld
 * --wrap) to cap one mutex at CAP. A recursive OpenRTOSAL mutex must lock CAP times and refuse
 * the next, and every lock must unlock, leaving the mutex free for another thread and
 * deletable. The unlock at the cap is the case to check: its own try gives EAGAIN there.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <pthread.h>
#include "rtosal_pthread.h"

#define CAP 16U /* locks the wrapped mutex holds at most */

int __real_pthread_mutex_trylock(pthread_mutex_t *m);
int __real_pthread_mutex_lock(pthread_mutex_t *m);
int __real_pthread_mutex_unlock(pthread_mutex_t *m);
int __wrap_pthread_mutex_trylock(pthread_mutex_t *m);
int __wrap_pthread_mutex_lock(pthread_mutex_t *m);
int __wrap_pthread_mutex_unlock(pthread_mutex_t *m);

static pthread_mutex_t *s_capped; /* the one mutex with a cap; the others pass through */
static unsigned s_count;          /* its locks now (one thread at a time locks it here) */
static rtosal_pthread_recursive_mutex_t s_mutex;

/* A lock of the capped mutex past CAP is undone and gives EAGAIN, as the C library's would. */
static int counted(pthread_mutex_t *m, int rc)
{
  if ((m == s_capped) && (rc == 0))
  {
    s_count++;
    if (s_count > CAP)
    {
      s_count--;
      (void)__real_pthread_mutex_unlock(m);
      rc = EAGAIN;
    }
  }
  return rc;
}

int __wrap_pthread_mutex_trylock(pthread_mutex_t *m)
{
  return counted(m, __real_pthread_mutex_trylock(m));
}

int __wrap_pthread_mutex_lock(pthread_mutex_t *m)
{
  return counted(m, __real_pthread_mutex_lock(m));
}

int __wrap_pthread_mutex_unlock(pthread_mutex_t *m)
{
  int rc = __real_pthread_mutex_unlock(m);

  if ((m == s_capped) && (rc == 0))
  {
    s_count--;
  }
  return rc;
}

/* Whether another thread can take the mutex at once. */
static void *other_takes(void *arg)
{
  bool got = rtosal_pthread_recursive_mutex_lock(&s_mutex, RTOSAL_NO_WAIT);

  if (got)
  {
    (void)rtosal_pthread_recursive_mutex_unlock(&s_mutex);
  }
  *(bool *)arg = got;
  return NULL;
}

int main(void)
{
  unsigned locks = 0U;
  unsigned unlocks = 0U;
  bool free_after = false;
  bool deleted;
  pthread_t thread;

  if (rtosal_pthread_recursive_mutex_create_static(&s_mutex) == NULL)
  {
    printf("FAIL: create\n");
    return 1;
  }
  s_capped = &s_mutex.lock;
  while ((locks < (CAP * 2U)) && rtosal_pthread_recursive_mutex_lock(&s_mutex, RTOSAL_WAIT_FOREVER))
  {
    locks++;
  }
  while ((unlocks < (CAP * 2U)) && rtosal_pthread_recursive_mutex_unlock(&s_mutex))
  {
    unlocks++;
  }
  if (pthread_create(&thread, NULL, other_takes, &free_after) == 0)
  {
    (void)pthread_join(thread, NULL);
  }
  deleted = rtosal_pthread_recursive_mutex_delete_static(&s_mutex);
  printf("locks %u, unlocks %u, left held %u, free for another thread %d, deleted %d\n", locks,
         unlocks, s_count, (int)free_after, (int)deleted);
  if ((locks != CAP) || (unlocks != locks) || (s_count != 0U) || !free_after || !deleted)
  {
    printf("FAIL\n");
    return 1;
  }
  printf("PASS\n");
  return 0;
}
