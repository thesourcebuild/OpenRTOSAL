/* A Linux stand-in for macOS's pthread_cond_timedwait_relative_np() (relative_wait.h): the
 * adapter's macOS code path then builds and runs on Linux. */
#include "relative_wait.h"

#include <errno.h>

int pthread_cond_timedwait_relative_np(pthread_cond_t *cond, pthread_mutex_t *mutex,
                                       const struct timespec *rel)
{
  struct timespec at;
  int rc = EINVAL;

  if ((rel != NULL) && (clock_gettime(CLOCK_REALTIME, &at) == 0))
  {
    at.tv_sec += rel->tv_sec;
    at.tv_nsec += rel->tv_nsec;
    if (at.tv_nsec >= 1000000000L)
    {
      at.tv_sec += 1;
      at.tv_nsec -= 1000000000L;
    }
    rc = pthread_cond_timedwait(cond, mutex, &at);
  }

  return rc;
}
