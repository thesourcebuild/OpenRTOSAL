/**
 * @file test_rtosal_threads.c
 * @brief OpenRTOSAL's host adapter (Win32 on Windows, else pthread) under real threads.
 *
 * R01 the lock excludes: four threads each add 20000 to one counter under it; the total is
 *     exact and every take and give returns true.
 * R02 a wake before the wait: the wait returns true at once.
 * R03 no wake: the wait returns false, after about its time, not before.
 * R04 a wait of 0 blocks for a moment (at least one tick of its clock), so a loop on it
 *     doesn't spin.
 * R05 wakes don't pile up: five wakes, one wait true, the next false.
 * R06 a wake from another thread ends a long wait early.
 * R07 a NULL handle: the lock is false (take and give), the wake does nothing, the wait is
 *     false.
 * R08 every creation helper of the adapter: init, a lock and an unlock, deinit; create, the
 *     same, delete; the wake object's helpers with a wake and a wait; NULL storage gives NULL.
 *
 * R01-R07 run on objects the helpers made; R01 runs a second time on a mutex from the heap.
 *
 * SPDX-License-Identifier: MIT
 */

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* clock_gettime(), nanosleep() in C99 */
#endif

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#if defined(_WIN32)
#include "rtosal_win32.h"
#else
#include <pthread.h>
#include <time.h>
#include "rtosal_pthread.h"
#endif

/* Built with ThreadSanitizer? (GCC defines __SANITIZE_THREAD__; Clang has the feature.) */
#if defined(__SANITIZE_THREAD__)
#define RTOSAL_TEST_TSAN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define RTOSAL_TEST_TSAN 1
#endif
#endif
#ifndef RTOSAL_TEST_TSAN
#define RTOSAL_TEST_TSAN 0
#endif

#define THREADS 4
#define ADDS 20000

/* ------------------------------------------------------------------------------------- */
/*  The host                                                                              */
/* ------------------------------------------------------------------------------------- */

typedef struct
{
  void (*fn)(void);
#if defined(_WIN32)
  HANDLE handle;
#else
  pthread_t handle;
#endif
} test_thread_t;

#if defined(_WIN32)
static rtosal_win32_mutex_t s_lock_storage;
static HANDLE s_wake;

static uint64_t host_us(void)
{
  LARGE_INTEGER now;
  LARGE_INTEGER freq;

  (void)QueryPerformanceCounter(&now);
  (void)QueryPerformanceFrequency(&freq);
  return (uint64_t)(((double)now.QuadPart * 1000000.0) / (double)freq.QuadPart);
}

static void host_sleep_ms(uint32_t ms)
{
  Sleep((DWORD)ms);
}

static DWORD WINAPI thread_main(LPVOID arg)
{
  ((test_thread_t *)arg)->fn();
  return 0U;
}

static bool thread_start(test_thread_t *t)
{
  t->handle = CreateThread(NULL, 0U, thread_main, t, 0U, NULL);
  return t->handle != NULL;
}

static void thread_join(test_thread_t *t)
{
  (void)WaitForSingleObject(t->handle, INFINITE);
  (void)CloseHandle(t->handle);
}

/* The adapter as the lock hook type every adapter matches (no cast). */
static const rtosal_lock_fn_t s_lock_fn = rtosal_win32_lock;

static void *static_lock(void)
{
  return rtosal_win32_mutex_init(&s_lock_storage);
}

static void *create_lock(void)
{
  return rtosal_win32_mutex_create();
}

static bool delete_lock(void *lock_object)
{
  return rtosal_win32_mutex_delete((rtosal_win32_mutex_t *)lock_object);
}

static bool wake_init(void)
{
  s_wake = rtosal_win32_wake_create();
  return s_wake != NULL;
}

/* R08 for Win32. */
static void helpers_r08(void);

static void adapter_wake(void)
{
  rtosal_win32_wake(s_wake);
}

static bool adapter_wait(uint32_t ms)
{
  return rtosal_win32_wait(s_wake, ms);
}

static bool null_wait(uint32_t ms)
{
  return rtosal_win32_wait(NULL, ms);
}

/* The wake as the wake hook type (no cast). */
static const rtosal_wake_fn_t s_wake_fn = rtosal_win32_wake;

static void null_wake(void)
{
  s_wake_fn(NULL);
}
#else
static rtosal_pthread_mutex_t s_lock_storage;
static rtosal_pthread_wake_t s_wake_storage;
static rtosal_pthread_wake_t *s_wake;

static uint64_t host_us(void)
{
  struct timespec now;

  (void)clock_gettime(CLOCK_MONOTONIC, &now);
  return ((uint64_t)now.tv_sec * 1000000U) + ((uint64_t)now.tv_nsec / 1000U);
}

static void host_sleep_ms(uint32_t ms)
{
  struct timespec t;

  t.tv_sec = (time_t)(ms / 1000U);
  t.tv_nsec = (long)(ms % 1000U) * 1000000L;
  (void)nanosleep(&t, NULL);
}

static void *thread_main(void *arg)
{
  ((test_thread_t *)arg)->fn();
  return NULL;
}

static bool thread_start(test_thread_t *t)
{
  return pthread_create(&t->handle, NULL, thread_main, t) == 0;
}

static void thread_join(test_thread_t *t)
{
  (void)pthread_join(t->handle, NULL);
}

/* The adapter as the lock hook type every adapter matches (no cast). */
static const rtosal_lock_fn_t s_lock_fn = rtosal_pthread_lock;

static void *static_lock(void)
{
  return rtosal_pthread_mutex_init(&s_lock_storage);
}

static void *create_lock(void)
{
  return rtosal_pthread_mutex_create();
}

static bool delete_lock(void *lock_object)
{
  return rtosal_pthread_mutex_delete((rtosal_pthread_mutex_t *)lock_object);
}

static bool wake_init(void)
{
  s_wake = rtosal_pthread_wake_init(&s_wake_storage);
  return s_wake != NULL;
}

static void adapter_wake(void)
{
  rtosal_pthread_wake(s_wake);
}

static bool adapter_wait(uint32_t ms)
{
  return rtosal_pthread_wait(s_wake, ms);
}

/* R08 for pthreads. */
static void helpers_r08(void);

static bool null_wait(uint32_t ms)
{
  return rtosal_pthread_wait(NULL, ms);
}

/* The wake as the wake hook type (no cast). */
static const rtosal_wake_fn_t s_wake_fn = rtosal_pthread_wake;

static void null_wake(void)
{
  s_wake_fn(NULL);
}
#endif

/* ------------------------------------------------------------------------------------- */
/*  Checks                                                                                */
/* ------------------------------------------------------------------------------------- */

static int s_checks;
static int s_failures;

static void check(bool ok, const char *what, int line)
{
  s_checks++;
  if (!ok)
  {
    s_failures++;
    printf("  FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(cond) check((cond), #cond, (int)__LINE__)

/* R01's lock (made by a helper) and shared state: the counter and the false returns, both
 * under the lock. */
static void *s_lock_object;
static long s_counter;
static int s_lock_false;

static void *lock_object(void)
{
  return s_lock_object;
}

static void adder(void)
{
  int i;

  for (i = 0; i < ADDS; i++)
  {
    if (s_lock_fn(lock_object(), true))
    {
      s_counter++;
      if (!s_lock_fn(lock_object(), false))
      {
        s_lock_false++; /* the lock is no longer held: counted all the same */
      }
    }
    else
    {
      /* Not held: nothing may be touched; counted after the threads end. */
    }
  }
}

static void test_R01_lock_excludes(void *lock, const char *which)
{
  test_thread_t threads[THREADS];
  int started = 0;
  int i;

  printf("R01 the lock excludes (%s)\n", which);
  s_lock_object = lock;
  s_counter = 0;
  s_lock_false = 0;
  CHECK(lock != NULL);
  for (i = 0; i < THREADS; i++)
  {
    threads[i].fn = adder;
    if (thread_start(&threads[i]))
    {
      started++;
    }
  }
  CHECK(started == THREADS);
  for (i = 0; i < started; i++)
  {
    thread_join(&threads[i]);
  }
  CHECK(s_counter == (long)THREADS * ADDS);
  CHECK(s_lock_false == 0);
  printf("  %ld adds\n", s_counter);
}

static void test_R02_to_R05_wake_and_wait(void)
{
  uint64_t t0;
  uint64_t elapsed;
  int i;

  printf("R02 a wake before the wait\n");
  adapter_wake();
  t0 = host_us();
  CHECK(adapter_wait(2000U));
  elapsed = host_us() - t0;
  CHECK(elapsed < 100000U);

  printf("R03 no wake: false after about its time\n");
  t0 = host_us();
  CHECK(!adapter_wait(200U));
  elapsed = host_us() - t0;
  printf("  %llu us\n", (unsigned long long)elapsed);
  CHECK(elapsed >= 180000U); /* a little slack for the clock's granularity */
  CHECK(elapsed < 1200000U);

  printf("R04 a wait of 0 blocks for a moment\n");
  t0 = host_us();
  CHECK(!adapter_wait(0U));
  elapsed = host_us() - t0;
  printf("  %llu us\n", (unsigned long long)elapsed);
  CHECK(elapsed >= 500U);

  printf("R05 wakes don't pile up\n");
  for (i = 0; i < 5; i++)
  {
    adapter_wake();
  }
  CHECK(adapter_wait(100U));
  CHECK(!adapter_wait(50U));
}

static void late_waker(void)
{
  host_sleep_ms(50U);
  adapter_wake();
}

static void test_R06_wake_from_another_thread(void)
{
  test_thread_t waker = {late_waker, 0};
  uint64_t t0;
  uint64_t elapsed;

  printf("R06 a wake from another thread ends a long wait early\n");
  t0 = host_us();
  CHECK(thread_start(&waker));
  CHECK(adapter_wait(5000U));
  elapsed = host_us() - t0;
  thread_join(&waker);
  printf("  woken after %llu us\n", (unsigned long long)elapsed);
  CHECK(elapsed < 1000000U);
}

static void test_R07_null_handles(void)
{
  printf("R07 NULL handles\n");
  CHECK(!s_lock_fn(NULL, true));
  CHECK(!s_lock_fn(NULL, false));
  null_wake();
  CHECK(!null_wait(10U));
}

#if defined(_WIN32)
static void helpers_r08(void)
{
  rtosal_win32_mutex_t storage;
  rtosal_win32_mutex_t *lock;
  HANDLE wake;

  printf("R08 the creation helpers\n");
  lock = rtosal_win32_mutex_init(&storage);
  CHECK(lock == &storage);
  CHECK(s_lock_fn(lock, true) && s_lock_fn(lock, false));
  CHECK(rtosal_win32_mutex_deinit(lock));
  lock = rtosal_win32_mutex_create();
  CHECK(lock != NULL);
  CHECK(s_lock_fn(lock, true) && s_lock_fn(lock, false));
  CHECK(rtosal_win32_mutex_delete(lock));
  wake = rtosal_win32_wake_create();
  CHECK(wake != NULL);
  rtosal_win32_wake(wake);
  CHECK(rtosal_win32_wait(wake, 1000U));
  CHECK(rtosal_win32_wake_delete(wake));
  CHECK(rtosal_win32_mutex_init(NULL) == NULL);
  CHECK(!rtosal_win32_mutex_deinit(NULL));
  CHECK(!rtosal_win32_mutex_delete(NULL));
  CHECK(!rtosal_win32_wake_delete(NULL));
}
#else
static void helpers_r08(void)
{
  rtosal_pthread_mutex_t storage;
  rtosal_pthread_wake_t wake_storage;
  rtosal_pthread_mutex_t *lock;
  rtosal_pthread_wake_t *wake;

  printf("R08 the creation helpers\n");
  lock = rtosal_pthread_mutex_init(&storage);
  CHECK(lock == &storage);
  CHECK(s_lock_fn(lock, true) && s_lock_fn(lock, false));
#if !RTOSAL_TEST_TSAN
  /* Error-checking: an unlock of a mutex not held fails (POSIX defines it for this type;
   * ThreadSanitizer reports it all the same, so not under TSan). */
  CHECK(!s_lock_fn(lock, false));
#endif
  CHECK(rtosal_pthread_mutex_deinit(lock));
  lock = rtosal_pthread_mutex_create();
  CHECK(lock != NULL);
  CHECK(s_lock_fn(lock, true) && s_lock_fn(lock, false));
  CHECK(rtosal_pthread_mutex_delete(lock));
  wake = rtosal_pthread_wake_init(&wake_storage);
  CHECK(wake == &wake_storage);
  rtosal_pthread_wake(wake);
  CHECK(rtosal_pthread_wait(wake, 1000U));
  CHECK(rtosal_pthread_wake_deinit(wake));
  wake = rtosal_pthread_wake_create();
  CHECK(wake != NULL);
  rtosal_pthread_wake(wake);
  CHECK(rtosal_pthread_wait(wake, 1000U));
  CHECK(rtosal_pthread_wake_delete(wake));
  CHECK(rtosal_pthread_mutex_init(NULL) == NULL);
  CHECK(rtosal_pthread_wake_init(NULL) == NULL);
  CHECK(!rtosal_pthread_mutex_deinit(NULL));
  CHECK(!rtosal_pthread_mutex_delete(NULL));
  CHECK(!rtosal_pthread_wake_deinit(NULL));
  CHECK(!rtosal_pthread_wake_delete(NULL));
}
#endif

int main(void)
{
  void *heap_lock;

  printf("OpenRTOSAL threaded tests (%s)\n", RTOSAL_VERSION);
  if (!wake_init())
  {
    printf("  FAIL: the wake object\n");
    return 1;
  }
  test_R01_lock_excludes(static_lock(), "a mutex in our memory");
  heap_lock = create_lock();
  test_R01_lock_excludes(heap_lock, "a mutex from the heap");
  CHECK(delete_lock(heap_lock));
  test_R02_to_R05_wake_and_wait();
  test_R06_wake_from_another_thread();
  test_R07_null_handles();
  helpers_r08();
  printf("%d checks, %d failures\n", s_checks, s_failures);
  return (s_failures == 0) ? 0 : 1;
}
