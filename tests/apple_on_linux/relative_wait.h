/* Runs the POSIX adapter's macOS code path on Linux: forced in first (-include) when building
 * with -D__APPLE__, it declares macOS's pthread_cond_timedwait_relative_np(), which
 * relative_wait.c stands in for. docs/posix.md ("Not tested here") has the command. */
#ifndef RTOSAL_APPLE_ON_LINUX_H
#define RTOSAL_APPLE_ON_LINUX_H

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* as the adapter and the test define it */
#endif

#include <pthread.h>
#include <time.h>

/* Waits on @p cond (a condition variable on CLOCK_REALTIME, as macOS's are) for at most
 * @p rel: macOS's call, here a wait until now + rel on CLOCK_REALTIME. */
int pthread_cond_timedwait_relative_np(pthread_cond_t *cond, pthread_mutex_t *mutex,
                                       const struct timespec *rel);

#endif /* RTOSAL_APPLE_ON_LINUX_H */
