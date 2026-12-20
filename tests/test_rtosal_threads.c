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
 * R08 every creation helper of the lock and the wake: create_static, a lock and an unlock
 *     (an unlock of a mutex not held fails), delete_static; create_heap, the same,
 *     delete_heap; the wake object's helpers with a wake and a wait; NULL storage gives NULL.
 * R09 queues, static and heap: first in first out, also across the end of the ring; peek
 *     leaves the item; count; reset empties; NULL handles and items; zero sizes; sizes whose
 *     product (for the heap, plus the control block) is above UINT32_MAX give NULL; an ended
 *     queue is refused.
 * R10 queue timeouts: a send on a full queue with RTOSAL_NO_WAIT is false at once, with
 *     200 ms false after about its time; a receive on an empty one likewise; a send waiting
 *     forever is let in by another thread's receive, a receive waiting forever is woken by
 *     another thread's send; delete is false while a thread waits.
 * R11 four producers and one consumer: every item arrives once, the sum is exact.
 * R12 the queue wake: it posts its item, drops it when the queue is full, and does nothing
 *     for a NULL arg, queue or item; it wakes a receiver waiting forever.
 * R13 threads, heap (and static on POSIX): the entry runs with its argument; join returns
 *     after the entry has returned, and again; the thread's self() is its handle (compared
 *     after the join); self() is NULL in the main thread; stack_bytes 0 gives NULL for a
 *     static thread and the default stack for a heap one.
 * R14 priorities: set_priority with a valid value is true, with an invalid one false; a
 *     thread sets its own; create with an invalid priority gives NULL.
 * R15 the end of a thread: delete of a running thread is false (it waits for a wake given
 *     after the attempt), then true after join; two threads join it at once; delete and join
 *     from inside the thread itself are false.
 * R16 NULL thread handles; on Win32 suspend and resume stop and restart a counting thread.
 * R17 the timed lock: held by another thread, RTOSAL_NO_WAIT is false at once, 200 ms false
 *     after about its time, RTOSAL_WAIT_FOREVER true once released; an unlock by a non-owner
 *     is false; a plain mutex locked again by its owner is false at once; delete of a held
 *     mutex is false; a raw pthread_mutex_t / SRWLOCK, an ended mutex, a semaphore and a
 *     queue given to the lock hook are refused.
 * R18 the recursive mutex: locked three times; after the first and second unlock another
 *     thread's RTOSAL_NO_WAIT lock is false, after the third true; its hook; static and heap.
 * R19 semaphores, binary and counting, static and heap: the initial count, give up to max
 *     then false, take with each kind of timeout, a taker woken by another thread's give,
 *     delete false while a thread waits, invalid max and initial, NULL handles.
 * R20 R01 on a recursive mutex, through the recursive lock hook.
 *
 * R01-R07 run on objects the helpers made; R01 runs a second time on a mutex from the heap.
 * Threads other than the main one never call CHECK: they record their checks under the
 * test's own lock, and the main thread reports them after joining them.
 *
 * SPDX-License-Identifier: MIT
 */

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* clock_gettime(), nanosleep(), posix_memalign() in C99 */
#endif

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#if defined(_WIN32)
#include "rtosal_win32.h"
#else
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "rtosal_pthread.h"
#endif

#define THREADS 4
#define ADDS 20000
#define PRODUCERS 4
#define ITEMS_EACH 2000U

/* The host adapter's names: HOST(queue_send) is rtosal_win32_queue_send or
 * rtosal_pthread_queue_send. */
#if defined(_WIN32)
#define HOST(name) rtosal_win32_##name
#else
#define HOST(name) rtosal_pthread_##name
#endif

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
typedef HANDLE test_wake_t;

static rtosal_win32_mutex_t s_lock_storage;
static HANDLE s_wake;
static SRWLOCK s_test_lock = SRWLOCK_INIT;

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

static void test_lock(void)
{
  AcquireSRWLockExclusive(&s_test_lock);
}

static void test_unlock(void)
{
  ReleaseSRWLockExclusive(&s_test_lock);
}

/* The adapter as the lock hook type every adapter matches (no cast). */
static const rtosal_lock_fn_t s_lock_fn = rtosal_win32_lock;

static void *create_static_lock(void)
{
  return rtosal_win32_mutex_create_static(&s_lock_storage);
}

static void *create_heap_lock(void)
{
  return rtosal_win32_mutex_create_heap();
}

static bool delete_heap_lock(void *lock_object)
{
  return rtosal_win32_mutex_delete_heap((rtosal_win32_mutex_t *)lock_object);
}

static bool create_wake(void)
{
  s_wake = rtosal_win32_wake_create_heap();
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

/* More wake objects, for the threads of R13-R17. */
static test_wake_t test_wake_new(void)
{
  return rtosal_win32_wake_create_heap();
}

static bool test_wake_free(test_wake_t wake)
{
  return rtosal_win32_wake_delete_heap(wake);
}

static void test_wake_give(test_wake_t wake)
{
  rtosal_win32_wake(wake);
}

static bool test_wake_wait(test_wake_t wake, uint32_t ms)
{
  return rtosal_win32_wait(wake, ms);
}

/* A valid priority to create threads with, another valid one, and an invalid one. */
static int host_priority(void)
{
  return THREAD_PRIORITY_NORMAL;
}

static int host_other_priority(void)
{
  return THREAD_PRIORITY_ABOVE_NORMAL;
}

static int host_bad_priority(void)
{
  return 3; /* between THREAD_PRIORITY_HIGHEST and _TIME_CRITICAL: not a documented value */
}

/* How many threads wait on the object now (read under its own lock). */
static uint32_t queue_waiters(rtosal_win32_queue_t *queue)
{
  uint32_t waiters;

  AcquireSRWLockExclusive(&queue->lock);
  waiters = queue->waiters;
  ReleaseSRWLockExclusive(&queue->lock);
  return waiters;
}

static uint32_t semaphore_waiters(rtosal_win32_semaphore_t *semaphore)
{
  uint32_t waiters;

  AcquireSRWLockExclusive(&semaphore->lock);
  waiters = semaphore->waiters;
  ReleaseSRWLockExclusive(&semaphore->lock);
  return waiters;
}
#else
typedef rtosal_pthread_wake_t *test_wake_t;

static rtosal_pthread_mutex_t s_lock_storage;
static rtosal_pthread_wake_t s_wake_storage;
static rtosal_pthread_wake_t *s_wake;
static pthread_mutex_t s_test_lock = PTHREAD_MUTEX_INITIALIZER;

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

static void test_lock(void)
{
  (void)pthread_mutex_lock(&s_test_lock);
}

static void test_unlock(void)
{
  (void)pthread_mutex_unlock(&s_test_lock);
}

/* The adapter as the lock hook type every adapter matches (no cast). */
static const rtosal_lock_fn_t s_lock_fn = rtosal_pthread_lock;

static void *create_static_lock(void)
{
  return rtosal_pthread_mutex_create_static(&s_lock_storage);
}

static void *create_heap_lock(void)
{
  return rtosal_pthread_mutex_create_heap();
}

static bool delete_heap_lock(void *lock_object)
{
  return rtosal_pthread_mutex_delete_heap((rtosal_pthread_mutex_t *)lock_object);
}

static bool create_wake(void)
{
  s_wake = rtosal_pthread_wake_create_static(&s_wake_storage);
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

/* More wake objects, for the threads of R13-R17. */
static test_wake_t test_wake_new(void)
{
  return rtosal_pthread_wake_create_heap();
}

static bool test_wake_free(test_wake_t wake)
{
  return rtosal_pthread_wake_delete_heap(wake);
}

static void test_wake_give(test_wake_t wake)
{
  rtosal_pthread_wake(wake);
}

static bool test_wake_wait(test_wake_t wake, uint32_t ms)
{
  return rtosal_pthread_wait(wake, ms);
}

/* A valid priority to create threads with (the creator's own), another valid one (the same:
 * Linux's SCHED_OTHER has only 0), and an invalid one (one above the policy's maximum). */
static int host_priority(void)
{
  struct sched_param param;
  int policy = 0;
  int priority = 0;

  if (pthread_getschedparam(pthread_self(), &policy, &param) == 0)
  {
    priority = param.sched_priority;
  }
  return priority;
}

static int host_other_priority(void)
{
  return host_priority();
}

static int host_bad_priority(void)
{
  struct sched_param param;
  int policy = 0;
  int priority = 1;

  if (pthread_getschedparam(pthread_self(), &policy, &param) == 0)
  {
    priority = sched_get_priority_max(policy) + 1;
  }
  return priority;
}

/* How many threads wait on the object now (read under its own lock). */
static uint32_t queue_waiters(rtosal_pthread_queue_t *queue)
{
  uint32_t waiters = 0U;

  if (pthread_mutex_lock(&queue->lock) == 0)
  {
    waiters = queue->waiters;
    (void)pthread_mutex_unlock(&queue->lock);
  }
  return waiters;
}

static uint32_t semaphore_waiters(rtosal_pthread_semaphore_t *semaphore)
{
  uint32_t waiters = 0U;

  if (pthread_mutex_lock(&semaphore->lock) == 0)
  {
    waiters = semaphore->waiters;
    (void)pthread_mutex_unlock(&semaphore->lock);
  }
  return waiters;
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

/* Checks made in other threads: recorded under the test's own lock, reported by the main
 * thread once it has joined them. */
#define THREAD_FAILS_KEPT 8

static int s_thread_checks;
static int s_thread_failures;
static int s_thread_fail_line[THREAD_FAILS_KEPT];
static const char *s_thread_fail_what[THREAD_FAILS_KEPT];

static void thread_check(bool ok, const char *what, int line)
{
  test_lock();
  s_thread_checks++;
  if (!ok)
  {
    if (s_thread_failures < THREAD_FAILS_KEPT)
    {
      s_thread_fail_line[s_thread_failures] = line;
      s_thread_fail_what[s_thread_failures] = what;
    }
    s_thread_failures++;
  }
  test_unlock();
}

#define TCHECK(cond) thread_check((cond), #cond, (int)__LINE__)

/* In the main thread, after joining the threads: their checks join the count. */
static void collect_thread_checks(void)
{
  int i;

  test_lock();
  for (i = 0; (i < s_thread_failures) && (i < THREAD_FAILS_KEPT); i++)
  {
    printf("  FAIL line %d (in a thread): %s\n", s_thread_fail_line[i], s_thread_fail_what[i]);
  }
  s_checks += s_thread_checks;
  s_failures += s_thread_failures;
  s_thread_checks = 0;
  s_thread_failures = 0;
  test_unlock();
}

/* The gate that threads of R13-R17 wait at until the main thread opens it. */
static test_wake_t s_gate;

static void wait_at_gate(void)
{
  bool woken = false;

  while (!woken)
  {
    woken = test_wake_wait(s_gate, 1000U);
  }
}

/* ------------------------------------------------------------------------------------- */
/*  R01-R08: the lock, the wake and the wait                                              */
/* ------------------------------------------------------------------------------------- */

/* R01's lock (made by a helper), its hook, and shared state: the counter and the false
 * returns, both under the lock. */
static rtosal_lock_fn_t s_r01_fn;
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
    if (s_r01_fn(lock_object(), true))
    {
      s_counter++;
      if (!s_r01_fn(lock_object(), false))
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

static void test_R01_lock_excludes(rtosal_lock_fn_t fn, void *lock, const char *which)
{
  test_thread_t threads[THREADS];
  int started = 0;
  int i;

  printf("R01 the lock excludes (%s)\n", which);
  s_r01_fn = fn;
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
  lock = rtosal_win32_mutex_create_static(&storage);
  CHECK(lock == &storage);
  CHECK(s_lock_fn(lock, true) && s_lock_fn(lock, false));
  CHECK(!s_lock_fn(lock, false)); /* not held */
  CHECK(rtosal_win32_mutex_delete_static(lock));
  lock = rtosal_win32_mutex_create_heap();
  CHECK(lock != NULL);
  CHECK(s_lock_fn(lock, true) && s_lock_fn(lock, false));
  CHECK(rtosal_win32_mutex_delete_heap(lock));
  wake = rtosal_win32_wake_create_heap();
  CHECK(wake != NULL);
  rtosal_win32_wake(wake);
  CHECK(rtosal_win32_wait(wake, 1000U));
  CHECK(rtosal_win32_wake_delete_heap(wake));
  CHECK(rtosal_win32_mutex_create_static(NULL) == NULL);
  CHECK(!rtosal_win32_mutex_delete_static(NULL));
  CHECK(!rtosal_win32_mutex_delete_heap(NULL));
  CHECK(!rtosal_win32_wake_delete_heap(NULL));
}
#else
static void helpers_r08(void)
{
  rtosal_pthread_mutex_t storage;
  rtosal_pthread_wake_t wake_storage;
  rtosal_pthread_mutex_t *lock;
  rtosal_pthread_wake_t *wake;

  printf("R08 the creation helpers\n");
  lock = rtosal_pthread_mutex_create_static(&storage);
  CHECK(lock == &storage);
  CHECK(s_lock_fn(lock, true) && s_lock_fn(lock, false));
  CHECK(!s_lock_fn(lock, false)); /* not held */
  CHECK(rtosal_pthread_mutex_delete_static(lock));
  lock = rtosal_pthread_mutex_create_heap();
  CHECK(lock != NULL);
  CHECK(s_lock_fn(lock, true) && s_lock_fn(lock, false));
  CHECK(rtosal_pthread_mutex_delete_heap(lock));
  wake = rtosal_pthread_wake_create_static(&wake_storage);
  CHECK(wake == &wake_storage);
  rtosal_pthread_wake(wake);
  CHECK(rtosal_pthread_wait(wake, 1000U));
  CHECK(rtosal_pthread_wake_delete_static(wake));
  wake = rtosal_pthread_wake_create_heap();
  CHECK(wake != NULL);
  rtosal_pthread_wake(wake);
  CHECK(rtosal_pthread_wait(wake, 1000U));
  CHECK(rtosal_pthread_wake_delete_heap(wake));
  CHECK(rtosal_pthread_mutex_create_static(NULL) == NULL);
  CHECK(rtosal_pthread_wake_create_static(NULL) == NULL);
  CHECK(!rtosal_pthread_mutex_delete_static(NULL));
  CHECK(!rtosal_pthread_mutex_delete_heap(NULL));
  CHECK(!rtosal_pthread_wake_delete_static(NULL));
  CHECK(!rtosal_pthread_wake_delete_heap(NULL));
}
#endif

/* ------------------------------------------------------------------------------------- */
/*  R09-R12: queues                                                                       */
/* ------------------------------------------------------------------------------------- */

#define ITEM_SIZE ((uint32_t)sizeof(uint32_t))

/* The queue the helper threads use, and the queue wake's argument. */
static HOST(queue_t) *s_queue;
static HOST(queue_wake_t) *s_queue_wake_arg;

/* R09 on one queue of four uint32_t items, empty. */
static void queue_order_checks(HOST(queue_t) *queue)
{
  uint32_t value;
  uint32_t i;
  bool all = true;

  for (i = 1U; i <= 4U; i++)
  {
    all = HOST(queue_send)(queue, &i, RTOSAL_NO_WAIT) && all;
  }
  CHECK(all);
  CHECK(HOST(queue_count)(queue) == 4U);
  value = 99U;
  CHECK(!HOST(queue_send)(queue, &value, RTOSAL_NO_WAIT)); /* full */
  value = 0U;
  CHECK(HOST(queue_peek)(queue, &value) && (value == 1U));
  CHECK(HOST(queue_count)(queue) == 4U); /* peek left it */
  CHECK(HOST(queue_receive)(queue, &value, RTOSAL_NO_WAIT) && (value == 1U));
  CHECK(HOST(queue_receive)(queue, &value, RTOSAL_NO_WAIT) && (value == 2U));
  value = 5U;
  CHECK(HOST(queue_send)(queue, &value, RTOSAL_NO_WAIT)); /* across the end of the ring */
  value = 6U;
  CHECK(HOST(queue_send)(queue, &value, RTOSAL_NO_WAIT));
  for (i = 3U; i <= 6U; i++)
  {
    value = 0U;
    all = HOST(queue_receive)(queue, &value, RTOSAL_NO_WAIT) && (value == i) && all;
  }
  CHECK(all);
  CHECK(HOST(queue_count)(queue) == 0U);
  CHECK(!HOST(queue_receive)(queue, &value, RTOSAL_NO_WAIT));
  CHECK(!HOST(queue_peek)(queue, &value));
  value = 7U;
  CHECK(HOST(queue_send)(queue, &value, RTOSAL_NO_WAIT));
  CHECK(HOST(queue_send)(queue, &value, RTOSAL_NO_WAIT));
  CHECK(HOST(queue_reset)(queue));
  CHECK(HOST(queue_count)(queue) == 0U);
  CHECK(!HOST(queue_receive)(queue, &value, RTOSAL_NO_WAIT));
  value = 8U;
  CHECK(HOST(queue_send)(queue, &value, RTOSAL_NO_WAIT));
  value = 0U;
  CHECK(HOST(queue_receive)(queue, &value, RTOSAL_NO_WAIT) && (value == 8U));
  CHECK(!HOST(queue_send)(queue, NULL, RTOSAL_NO_WAIT));
  CHECK(!HOST(queue_receive)(queue, NULL, RTOSAL_NO_WAIT));
  CHECK(!HOST(queue_peek)(queue, NULL));
}

static void test_R09_queues(void)
{
  HOST(queue_t) storage;
  unsigned char buffer[4U * sizeof(uint32_t)];
  unsigned char odd_buffer[3U * 3U];
  HOST(queue_t) *queue;
  uint32_t value = 1U;
  const unsigned char abc[3] = {'a', 'b', 'c'};
  unsigned char out[3] = {0U, 0U, 0U};

  printf("R09 queues\n");
  queue = HOST(queue_create_static)(&storage, buffer, ITEM_SIZE, 4U);
  CHECK(queue == &storage);
  queue_order_checks(queue);
  CHECK(HOST(queue_delete_static)(queue));
  CHECK(!HOST(queue_send)(&storage, &value, RTOSAL_NO_WAIT)); /* ended: refused */
  CHECK(HOST(queue_count)(&storage) == 0U);
  CHECK(!HOST(queue_delete_static)(&storage));

  queue = HOST(queue_create_heap)(ITEM_SIZE, 4U);
  CHECK(queue != NULL);
  queue_order_checks(queue);
  CHECK(HOST(queue_delete_heap)(queue));

  /* Items of 3 bytes: copied whole. */
  queue = HOST(queue_create_static)(&storage, odd_buffer, 3U, 3U);
  CHECK(queue == &storage);
  CHECK(HOST(queue_send)(queue, abc, RTOSAL_NO_WAIT));
  CHECK(HOST(queue_receive)(queue, out, RTOSAL_NO_WAIT));
  CHECK((out[0] == 'a') && (out[1] == 'b') && (out[2] == 'c'));
  CHECK(HOST(queue_delete_static)(queue));

  CHECK(HOST(queue_create_static)(NULL, buffer, ITEM_SIZE, 4U) == NULL);
  CHECK(HOST(queue_create_static)(&storage, NULL, ITEM_SIZE, 4U) == NULL);
  CHECK(HOST(queue_create_static)(&storage, buffer, 0U, 4U) == NULL);
  CHECK(HOST(queue_create_static)(&storage, buffer, ITEM_SIZE, 0U) == NULL);
  CHECK(HOST(queue_create_heap)(0U, 4U) == NULL);
  CHECK(HOST(queue_create_heap)(ITEM_SIZE, 0U) == NULL);
  /* Above UINT32_MAX: NULL before anything is allocated or touched. */
  CHECK(HOST(queue_create_static)(&storage, buffer, 0x10000U, 0x10000U) == NULL);
  CHECK(HOST(queue_create_heap)(0x10000U, 0x10000U) == NULL);
  CHECK(HOST(queue_create_heap)(1U, 0xFFFFFFFFU) == NULL); /* only with the control block */

  CHECK(!HOST(queue_send)(NULL, &value, RTOSAL_NO_WAIT));
  CHECK(!HOST(queue_receive)(NULL, &value, RTOSAL_NO_WAIT));
  CHECK(!HOST(queue_peek)(NULL, &value));
  CHECK(HOST(queue_count)(NULL) == 0U);
  CHECK(!HOST(queue_reset)(NULL));
  CHECK(!HOST(queue_delete_static)(NULL));
  CHECK(!HOST(queue_delete_heap)(NULL));
}

static void late_sender(void)
{
  uint32_t value = 42U;

  host_sleep_ms(50U);
  TCHECK(HOST(queue_send)(s_queue, &value, RTOSAL_NO_WAIT));
}

static void late_receiver(void)
{
  uint32_t value = 0U;

  host_sleep_ms(50U);
  TCHECK(HOST(queue_receive)(s_queue, &value, RTOSAL_NO_WAIT) && (value == 1U));
}

static void forever_receiver(void)
{
  uint32_t value = 0U;

  TCHECK(HOST(queue_receive)(s_queue, &value, RTOSAL_WAIT_FOREVER) && (value == 9U));
}

static void test_R10_queue_timeouts(void)
{
  HOST(queue_t) storage;
  unsigned char buffer[sizeof(uint32_t)];
  test_thread_t helper = {late_receiver, 0};
  uint64_t t0;
  uint64_t elapsed;
  uint32_t value = 1U;
  int i;

  printf("R10 queue timeouts\n");
  s_queue = HOST(queue_create_static)(&storage, buffer, ITEM_SIZE, 1U);
  CHECK(s_queue != NULL);
  CHECK(HOST(queue_send)(s_queue, &value, RTOSAL_NO_WAIT)); /* now full */
  t0 = host_us();
  CHECK(!HOST(queue_send)(s_queue, &value, RTOSAL_NO_WAIT));
  elapsed = host_us() - t0;
  CHECK(elapsed < 100000U);
  t0 = host_us();
  CHECK(!HOST(queue_send)(s_queue, &value, 200U));
  elapsed = host_us() - t0;
  printf("  send on a full queue, 200 ms: false after %llu us\n", (unsigned long long)elapsed);
  CHECK(elapsed >= 180000U);
  CHECK(elapsed < 1200000U);

  /* A send waiting forever, let in by another thread's receive. */
  CHECK(thread_start(&helper));
  value = 2U;
  CHECK(HOST(queue_send)(s_queue, &value, RTOSAL_WAIT_FOREVER));
  thread_join(&helper);
  collect_thread_checks();
  value = 0U;
  CHECK(HOST(queue_receive)(s_queue, &value, RTOSAL_NO_WAIT) && (value == 2U)); /* empty now */

  t0 = host_us();
  CHECK(!HOST(queue_receive)(s_queue, &value, RTOSAL_NO_WAIT));
  elapsed = host_us() - t0;
  CHECK(elapsed < 100000U);
  t0 = host_us();
  CHECK(!HOST(queue_receive)(s_queue, &value, 200U));
  elapsed = host_us() - t0;
  printf("  receive on an empty queue, 200 ms: false after %llu us\n",
         (unsigned long long)elapsed);
  CHECK(elapsed >= 180000U);
  CHECK(elapsed < 1200000U);

  /* A receive waiting forever, woken by another thread's send. */
  helper.fn = late_sender;
  CHECK(thread_start(&helper));
  value = 0U;
  CHECK(HOST(queue_receive)(s_queue, &value, RTOSAL_WAIT_FOREVER) && (value == 42U));
  thread_join(&helper);
  collect_thread_checks();

  /* Delete while a thread waits: false; the queue still works. */
  helper.fn = forever_receiver;
  CHECK(thread_start(&helper));
  for (i = 0; (i < 5000) && (queue_waiters(s_queue) == 0U); i++)
  {
    host_sleep_ms(1U);
  }
  CHECK(queue_waiters(s_queue) == 1U);
  CHECK(!HOST(queue_delete_static)(s_queue));
  value = 9U;
  CHECK(HOST(queue_send)(s_queue, &value, RTOSAL_NO_WAIT));
  thread_join(&helper);
  collect_thread_checks();
  CHECK(HOST(queue_delete_static)(s_queue));
}

static void producer(void)
{
  uint32_t i;
  uint32_t refused = 0U;

  for (i = 1U; i <= ITEMS_EACH; i++)
  {
    if (!HOST(queue_send)(s_queue, &i, RTOSAL_WAIT_FOREVER))
    {
      refused++;
    }
  }
  TCHECK(refused == 0U);
}

static void test_R11_producers_and_consumer(void)
{
  test_thread_t threads[PRODUCERS];
  uint64_t sum = 0U;
  uint32_t received = 0U;
  uint32_t value = 0U;
  bool more = true;
  int started = 0;
  int i;

  printf("R11 four producers, one consumer\n");
  s_queue = HOST(queue_create_heap)(ITEM_SIZE, 8U);
  CHECK(s_queue != NULL);
  for (i = 0; i < PRODUCERS; i++)
  {
    threads[i].fn = producer;
    if (thread_start(&threads[i]))
    {
      started++;
    }
  }
  CHECK(started == PRODUCERS);
  while (more && (received < ((uint32_t)started * ITEMS_EACH)))
  {
    more = HOST(queue_receive)(s_queue, &value, 5000U);
    if (more)
    {
      sum += value;
      received++;
    }
  }
  for (i = 0; i < started; i++)
  {
    thread_join(&threads[i]);
  }
  collect_thread_checks();
  printf("  %lu items, sum %llu\n", (unsigned long)received, (unsigned long long)sum);
  CHECK(received == (PRODUCERS * ITEMS_EACH));
  CHECK(sum == ((uint64_t)PRODUCERS * ((uint64_t)ITEMS_EACH * (ITEMS_EACH + 1U) / 2U)));
  CHECK(HOST(queue_count)(s_queue) == 0U);
  CHECK(HOST(queue_delete_heap)(s_queue));
}

static void late_queue_waker(void)
{
  const rtosal_wake_fn_t wake_fn = HOST(queue_wake);

  host_sleep_ms(50U);
  wake_fn(s_queue_wake_arg);
}

static void test_R12_queue_wake(void)
{
  const rtosal_wake_fn_t wake_fn = HOST(queue_wake); /* the wake hook type, no cast */
  const uint32_t item = 7U;
  HOST(queue_wake_t) arg;
  test_thread_t helper = {late_queue_waker, 0};
  HOST(queue_t) *queue;
  uint32_t value = 0U;

  printf("R12 the queue wake\n");
  queue = HOST(queue_create_heap)(ITEM_SIZE, 2U);
  CHECK(queue != NULL);
  arg.queue = queue;
  arg.item = &item;
  wake_fn(&arg);
  CHECK(HOST(queue_count)(queue) == 1U);
  wake_fn(&arg);
  CHECK(HOST(queue_count)(queue) == 2U);
  wake_fn(&arg); /* full: dropped */
  CHECK(HOST(queue_count)(queue) == 2U);
  CHECK(HOST(queue_receive)(queue, &value, RTOSAL_NO_WAIT) && (value == 7U));
  CHECK(HOST(queue_receive)(queue, &value, RTOSAL_NO_WAIT) && (value == 7U));
  wake_fn(NULL);
  arg.queue = NULL;
  wake_fn(&arg);
  arg.queue = queue;
  arg.item = NULL;
  wake_fn(&arg);
  CHECK(HOST(queue_count)(queue) == 0U);

  /* It wakes a receiver waiting forever. */
  arg.item = &item;
  s_queue_wake_arg = &arg;
  CHECK(thread_start(&helper));
  value = 0U;
  CHECK(HOST(queue_receive)(queue, &value, RTOSAL_WAIT_FOREVER) && (value == 7U));
  thread_join(&helper);
  CHECK(HOST(queue_delete_heap)(queue));
}

/* ------------------------------------------------------------------------------------- */
/*  R13-R16: threads                                                                      */
/* ------------------------------------------------------------------------------------- */

/* What an OpenRTOSAL thread saw, written under the test's lock, read after the join. */
typedef struct
{
  int runs;
  void *arg;
  HOST(thread_t) *self;
  bool own_priority;
  bool self_delete;
  bool self_join;
} thread_seen_t;

static thread_seen_t s_blank_seen;

/* The thread made to be joined by the joiners of R15. */
static HOST(thread_t) *s_joined;

static void seeing_entry(void *arg)
{
  thread_seen_t *seen = (thread_seen_t *)arg;
  HOST(thread_t) *self = HOST(thread_self)();

  host_sleep_ms(20U); /* a join that didn't wait would find runs still 0 */
  test_lock();
  seen->runs++;
  seen->arg = arg;
  seen->self = self;
  test_unlock();
}

static void priority_entry(void *arg)
{
  thread_seen_t *seen = (thread_seen_t *)arg;
  bool own = HOST(thread_set_priority)(HOST(thread_self)(), host_priority());

  wait_at_gate();
  test_lock();
  seen->own_priority = own;
  seen->runs++;
  test_unlock();
}

static void ending_entry(void *arg)
{
  thread_seen_t *seen = (thread_seen_t *)arg;
  HOST(thread_t) *self = HOST(thread_self)();
  bool self_delete = HOST(thread_delete_heap)(self);
  bool self_join = HOST(thread_join)(self);

  wait_at_gate();
  test_lock();
  seen->self = self;
  seen->self_delete = self_delete;
  seen->self_join = self_join;
  seen->runs++;
  test_unlock();
}

static void joiner(void)
{
  TCHECK(HOST(thread_join)(s_joined));
}

#if !defined(_WIN32)
/* R13's static thread, on a page-aligned stack of 64 KiB or PTHREAD_STACK_MIN. */
static void static_thread_r13(void)
{
  rtosal_pthread_thread_t storage;
  thread_seen_t seen = s_blank_seen;
  size_t bytes = 64U * 1024U;
  size_t least = (size_t)PTHREAD_STACK_MIN;
  long page = sysconf(_SC_PAGESIZE);
  void *stack = NULL;

  if (least > bytes)
  {
    bytes = least;
  }
  CHECK(page > 0);
  CHECK(posix_memalign(&stack, (size_t)page, bytes) == 0);
  if (stack != NULL)
  {
    rtosal_pthread_thread_t *thread;

    CHECK(rtosal_pthread_thread_create_static(&storage, stack, 0U, seeing_entry, &seen,
                                              host_priority(), NULL) == NULL);
    CHECK(rtosal_pthread_thread_create_static(NULL, stack, (uint32_t)bytes, seeing_entry,
                                              &seen, host_priority(), NULL) == NULL);
    CHECK(rtosal_pthread_thread_create_static(&storage, NULL, (uint32_t)bytes, seeing_entry,
                                              &seen, host_priority(), NULL) == NULL);
    CHECK(rtosal_pthread_thread_create_static(&storage, stack, (uint32_t)bytes, seeing_entry,
                                              &seen, host_bad_priority(), NULL) == NULL);
    thread = rtosal_pthread_thread_create_static(&storage, stack, (uint32_t)bytes,
                                                 seeing_entry, &seen, host_priority(),
                                                 "static");
    CHECK(thread == &storage);
    if (thread != NULL)
    {
      CHECK(rtosal_pthread_thread_join(thread));
      CHECK((seen.runs == 1) && (seen.arg == &seen) && (seen.self == thread));
      CHECK(rtosal_pthread_thread_join(thread)); /* again */
      CHECK(rtosal_pthread_thread_delete_static(thread));
    }
    free(stack);
  }
}
#endif

static void test_R13_threads(void)
{
  thread_seen_t seen = s_blank_seen;
  HOST(thread_t) *thread;

  printf("R13 threads\n");
  CHECK(HOST(thread_self)() == NULL); /* the main thread isn't one of OpenRTOSAL's */
  thread = HOST(thread_create_heap)(0U, seeing_entry, &seen, host_priority(), "heap");
  CHECK(thread != NULL);
  if (thread != NULL)
  {
    CHECK(HOST(thread_join)(thread));
    CHECK((seen.runs == 1) && (seen.arg == &seen) && (seen.self == thread));
    CHECK(HOST(thread_join)(thread)); /* again */
    CHECK(HOST(thread_delete_heap)(thread));
  }
  seen = s_blank_seen;
  thread = HOST(thread_create_heap)(256U * 1024U, seeing_entry, &seen, host_priority(),
                                    NULL);
  CHECK(thread != NULL);
  if (thread != NULL)
  {
    CHECK(HOST(thread_join)(thread) && (seen.runs == 1));
    CHECK(HOST(thread_delete_heap)(thread));
  }
#if !defined(_WIN32)
  static_thread_r13();
#endif
}

static void test_R14_priorities(void)
{
  thread_seen_t seen = s_blank_seen;
  HOST(thread_t) *thread;

  printf("R14 thread priorities\n");
  thread = HOST(thread_create_heap)(0U, priority_entry, &seen, host_priority(), NULL);
  CHECK(thread != NULL);
  if (thread != NULL)
  {
    CHECK(HOST(thread_set_priority)(thread, host_other_priority()));
    CHECK(!HOST(thread_set_priority)(thread, host_bad_priority()));
    test_wake_give(s_gate);
    CHECK(HOST(thread_join)(thread));
    CHECK((seen.runs == 1) && seen.own_priority);
    CHECK(HOST(thread_delete_heap)(thread));
  }
  CHECK(HOST(thread_create_heap)(0U, seeing_entry, &seen, host_bad_priority(), NULL) ==
        NULL);
}

static void test_R15_ending(void)
{
  thread_seen_t seen = s_blank_seen;
  HOST(thread_t) *thread;

  printf("R15 the end of a thread\n");
  thread = HOST(thread_create_heap)(0U, ending_entry, &seen, host_priority(), NULL);
  CHECK(thread != NULL);
  if (thread != NULL)
  {
    test_thread_t joiners[2];
    int started = 0;
    int i;

    CHECK(!HOST(thread_delete_heap)(thread)); /* it waits at the gate until below */
    s_joined = thread;
    for (i = 0; i < 2; i++)
    {
      joiners[i].fn = joiner;
      if (thread_start(&joiners[i]))
      {
        started++;
      }
    }
    CHECK(started == 2);
    host_sleep_ms(50U); /* the joiners wait */
    test_wake_give(s_gate);
    for (i = 0; i < started; i++)
    {
      thread_join(&joiners[i]);
    }
    collect_thread_checks();
    CHECK(HOST(thread_join)(thread));
    CHECK((seen.runs == 1) && (seen.self == thread));
    CHECK(!seen.self_delete); /* from inside */
    CHECK(!seen.self_join);   /* itself */
    CHECK(HOST(thread_delete_heap)(thread));
  }
}

#if defined(_WIN32)
static volatile LONG s_spins;
static volatile LONG s_spin_stop;

static void spinner_entry(void *arg)
{
  (void)arg;
  while (InterlockedCompareExchange(&s_spin_stop, 0, 0) == 0)
  {
    (void)InterlockedIncrement(&s_spins);
    Sleep(1U);
  }
}

static LONG spins(void)
{
  return InterlockedCompareExchange(&s_spins, 0, 0);
}

static void suspend_r16(void)
{
  rtosal_win32_thread_t *thread;

  thread = rtosal_win32_thread_create_heap(0U, spinner_entry, NULL, host_priority(), NULL);
  CHECK(thread != NULL);
  if (thread != NULL)
  {
    LONG before;

    host_sleep_ms(30U);
    CHECK(rtosal_win32_thread_suspend(thread));
    before = spins();
    host_sleep_ms(50U);
    CHECK(spins() == before); /* stopped */
    CHECK(rtosal_win32_thread_resume(thread));
    host_sleep_ms(50U);
    CHECK(spins() > before);  /* running again */
    CHECK(rtosal_win32_thread_resume(thread)); /* not suspended: true, nothing done */
    (void)InterlockedExchange(&s_spin_stop, 1);
    CHECK(rtosal_win32_thread_join(thread));
    CHECK(rtosal_win32_thread_delete_heap(thread));
  }
  CHECK(!rtosal_win32_thread_suspend(NULL));
  CHECK(!rtosal_win32_thread_resume(NULL));
}
#endif

static void test_R16_null_threads(void)
{
#if defined(_WIN32)
  printf("R16 NULL thread handles; suspend and resume\n");
  suspend_r16();
#else
  printf("R16 NULL thread handles\n");
  CHECK(!rtosal_pthread_thread_delete_static(NULL));
#endif
  CHECK(!HOST(thread_join)(NULL));
  CHECK(!HOST(thread_delete_heap)(NULL));
  CHECK(!HOST(thread_set_priority)(NULL, host_priority()));
  CHECK(HOST(thread_create_heap)(0U, NULL, NULL, host_priority(), NULL) == NULL);
}

/* ------------------------------------------------------------------------------------- */
/*  R17-R20: the timed lock, the recursive mutex, semaphores                              */
/* ------------------------------------------------------------------------------------- */

static HOST(mutex_t) *s_held;
static HOST(recursive_mutex_t) *s_recursive;
static HOST(semaphore_t) *s_semaphore;
static bool s_try_result;

/* Holds s_held until the gate opens, then 50 ms more. */
static void holder(void)
{
  TCHECK(HOST(mutex_lock)(s_held, RTOSAL_NO_WAIT));
  adapter_wake(); /* tell the main thread it is held */
  wait_at_gate();
  host_sleep_ms(50U);
  TCHECK(HOST(mutex_unlock)(s_held));
}

static void test_R17_timed_lock(void)
{
  HOST(mutex_t) storage;
  test_thread_t helper = {holder, 0};
  HOST(semaphore_t) *semaphore;
  HOST(queue_t) *queue;
  uint64_t t0;
  uint64_t elapsed;
#if defined(_WIN32)
  SRWLOCK raw = SRWLOCK_INIT;
#else
  pthread_mutex_t raw = PTHREAD_MUTEX_INITIALIZER;
#endif

  printf("R17 the timed lock\n");
  s_held = HOST(mutex_create_static)(&storage);
  CHECK(s_held == &storage);
  CHECK(thread_start(&helper));
  CHECK(adapter_wait(5000U)); /* held by the helper now */
  t0 = host_us();
  CHECK(!HOST(mutex_lock)(s_held, RTOSAL_NO_WAIT));
  elapsed = host_us() - t0;
  CHECK(elapsed < 100000U);
  t0 = host_us();
  CHECK(!HOST(mutex_lock)(s_held, 200U));
  elapsed = host_us() - t0;
  printf("  held elsewhere, 200 ms: false after %llu us\n", (unsigned long long)elapsed);
  CHECK(elapsed >= 180000U);
  CHECK(elapsed < 1200000U);
  CHECK(!HOST(mutex_unlock)(s_held)); /* not the owner */
  CHECK(!s_lock_fn(s_held, false));
  CHECK(!HOST(mutex_delete_static)(s_held)); /* held */
  test_wake_give(s_gate);
  CHECK(HOST(mutex_lock)(s_held, RTOSAL_WAIT_FOREVER)); /* once the helper lets go */
  CHECK(!HOST(mutex_lock)(s_held, RTOSAL_NO_WAIT));      /* its owner again: false at once */
  CHECK(!HOST(mutex_lock)(s_held, RTOSAL_WAIT_FOREVER)); /* even forever: no deadlock */
  CHECK(HOST(mutex_unlock)(s_held));
  CHECK(!HOST(mutex_unlock)(s_held)); /* not held */
  thread_join(&helper);
  collect_thread_checks();
  CHECK(HOST(mutex_delete_static)(s_held));

  CHECK(!s_lock_fn(&storage, true)); /* ended */
  CHECK(!s_lock_fn(&raw, true));     /* a raw native mutex */
  CHECK(!s_lock_fn(&raw, false));
#if !defined(_WIN32)
  CHECK(pthread_mutex_destroy(&raw) == 0);
#endif
  semaphore = HOST(semaphore_create_heap)(1U, 1U);
  CHECK(semaphore != NULL);
  CHECK(!s_lock_fn(semaphore, true)); /* not a mutex */
  CHECK(HOST(semaphore_count)(semaphore) == 1U);
  CHECK(HOST(semaphore_delete_heap)(semaphore));
  queue = HOST(queue_create_heap)(ITEM_SIZE, 1U);
  CHECK(queue != NULL);
  CHECK(!s_lock_fn(queue, true));
  CHECK(HOST(queue_delete_heap)(queue));
  CHECK(!HOST(mutex_lock)(NULL, RTOSAL_NO_WAIT));
  CHECK(!HOST(mutex_unlock)(NULL));
}

static void try_locker(void)
{
  bool got = HOST(recursive_mutex_lock)(s_recursive, RTOSAL_NO_WAIT);

  if (got)
  {
    TCHECK(HOST(recursive_mutex_unlock)(s_recursive));
  }
  test_lock();
  s_try_result = got;
  test_unlock();
}

/* Another thread's RTOSAL_NO_WAIT lock of s_recursive, joined before this returns. */
static bool locked_elsewhere(void)
{
  test_thread_t helper = {try_locker, 0};
  bool got = false;

  test_lock();
  s_try_result = false;
  test_unlock();
  if (thread_start(&helper))
  {
    thread_join(&helper);
    test_lock();
    got = s_try_result;
    test_unlock();
  }
  return got;
}

static void test_R18_recursive_mutex(void)
{
  const rtosal_lock_fn_t hook = HOST(recursive_lock); /* the lock hook type, no cast */
  HOST(recursive_mutex_t) storage;
  HOST(recursive_mutex_t) *mutex;

  printf("R18 the recursive mutex\n");
  s_recursive = HOST(recursive_mutex_create_static)(&storage);
  CHECK(s_recursive == &storage);
  CHECK(HOST(recursive_mutex_lock)(s_recursive, RTOSAL_NO_WAIT));
  CHECK(HOST(recursive_mutex_lock)(s_recursive, 100U));
  CHECK(HOST(recursive_mutex_lock)(s_recursive, RTOSAL_WAIT_FOREVER));
  CHECK(HOST(recursive_mutex_unlock)(s_recursive));
  CHECK(!locked_elsewhere());
  CHECK(HOST(recursive_mutex_unlock)(s_recursive));
  CHECK(!locked_elsewhere());
  CHECK(!HOST(recursive_mutex_delete_static)(s_recursive)); /* still held */
  CHECK(HOST(recursive_mutex_unlock)(s_recursive));
  CHECK(locked_elsewhere());
  collect_thread_checks();
  CHECK(!HOST(recursive_mutex_unlock)(s_recursive)); /* not held */
  CHECK(hook(s_recursive, true) && hook(s_recursive, true));
  CHECK(hook(s_recursive, false) && hook(s_recursive, false));
  CHECK(!hook(s_recursive, false));
  CHECK(HOST(recursive_mutex_delete_static)(s_recursive));

  mutex = HOST(recursive_mutex_create_heap)();
  CHECK(mutex != NULL);
  CHECK(HOST(recursive_mutex_lock)(mutex, RTOSAL_NO_WAIT) &&
        HOST(recursive_mutex_lock)(mutex, RTOSAL_NO_WAIT));
  CHECK(HOST(recursive_mutex_unlock)(mutex) && HOST(recursive_mutex_unlock)(mutex));
  CHECK(HOST(recursive_mutex_delete_heap)(mutex));

  CHECK(HOST(recursive_mutex_create_static)(NULL) == NULL);
  CHECK(!HOST(recursive_mutex_lock)(NULL, RTOSAL_NO_WAIT));
  CHECK(!HOST(recursive_mutex_unlock)(NULL));
  CHECK(!HOST(recursive_mutex_delete_static)(NULL));
  CHECK(!HOST(recursive_mutex_delete_heap)(NULL));
  CHECK(!hook(NULL, true));
}

static void late_giver(void)
{
  host_sleep_ms(50U);
  TCHECK(HOST(semaphore_give)(s_semaphore));
}

static void forever_taker(void)
{
  TCHECK(HOST(semaphore_take)(s_semaphore, RTOSAL_WAIT_FOREVER));
}

/* R19 on one semaphore: from initial to max and back to 0, then the waits. */
static void semaphore_checks(HOST(semaphore_t) *semaphore, uint32_t max, uint32_t initial)
{
  test_thread_t helper = {late_giver, 0};
  const uint32_t timeouts[3] = {RTOSAL_NO_WAIT, 100U, RTOSAL_WAIT_FOREVER};
  uint64_t t0;
  uint64_t elapsed;
  uint32_t i;
  bool all = true;

  CHECK(HOST(semaphore_count)(semaphore) == initial);
  for (i = initial; i < max; i++)
  {
    all = HOST(semaphore_give)(semaphore) && all;
  }
  CHECK(all);
  CHECK(HOST(semaphore_count)(semaphore) == max);
  CHECK(!HOST(semaphore_give)(semaphore)); /* at max */
  for (i = 0U; i < max; i++)
  {
    all = HOST(semaphore_take)(semaphore, timeouts[i % 3U]) && all;
  }
  CHECK(all);
  CHECK(HOST(semaphore_count)(semaphore) == 0U);
  t0 = host_us();
  CHECK(!HOST(semaphore_take)(semaphore, RTOSAL_NO_WAIT));
  elapsed = host_us() - t0;
  CHECK(elapsed < 100000U);
  t0 = host_us();
  CHECK(!HOST(semaphore_take)(semaphore, 200U));
  elapsed = host_us() - t0;
  CHECK(elapsed >= 180000U);
  CHECK(elapsed < 1200000U);
  s_semaphore = semaphore;
  CHECK(thread_start(&helper));
  CHECK(HOST(semaphore_take)(semaphore, RTOSAL_WAIT_FOREVER)); /* woken by the give */
  thread_join(&helper);
  collect_thread_checks();
  CHECK(HOST(semaphore_count)(semaphore) == 0U);
}

static void test_R19_semaphores(void)
{
  HOST(semaphore_t) storage;
  HOST(semaphore_t) *semaphore;
  test_thread_t helper = {forever_taker, 0};
  int i;

  printf("R19 semaphores\n");
  semaphore = HOST(semaphore_create_static)(&storage, 1U, 0U); /* binary */
  CHECK(semaphore == &storage);
  semaphore_checks(semaphore, 1U, 0U);
  /* Delete while a thread waits: false; the semaphore still works. */
  s_semaphore = semaphore;
  CHECK(thread_start(&helper));
  for (i = 0; (i < 5000) && (semaphore_waiters(semaphore) == 0U); i++)
  {
    host_sleep_ms(1U);
  }
  CHECK(semaphore_waiters(semaphore) == 1U);
  CHECK(!HOST(semaphore_delete_static)(semaphore));
  CHECK(HOST(semaphore_give)(semaphore));
  thread_join(&helper);
  collect_thread_checks();
  CHECK(HOST(semaphore_delete_static)(semaphore));
  CHECK(!HOST(semaphore_give)(&storage)); /* ended: refused */

  semaphore = HOST(semaphore_create_heap)(1U, 1U);
  CHECK(semaphore != NULL);
  semaphore_checks(semaphore, 1U, 1U);
  CHECK(HOST(semaphore_delete_heap)(semaphore));
  semaphore = HOST(semaphore_create_static)(&storage, 5U, 2U); /* counting */
  CHECK(semaphore == &storage);
  semaphore_checks(semaphore, 5U, 2U);
  CHECK(HOST(semaphore_delete_static)(semaphore));
  semaphore = HOST(semaphore_create_heap)(3U, 0U);
  CHECK(semaphore != NULL);
  semaphore_checks(semaphore, 3U, 0U);
  CHECK(HOST(semaphore_delete_heap)(semaphore));

  CHECK(HOST(semaphore_create_static)(&storage, 0U, 0U) == NULL);
  CHECK(HOST(semaphore_create_static)(&storage, 2U, 3U) == NULL);
  CHECK(HOST(semaphore_create_static)(NULL, 1U, 0U) == NULL);
  CHECK(HOST(semaphore_create_heap)(0U, 0U) == NULL);
  CHECK(HOST(semaphore_create_heap)(2U, 3U) == NULL);
  CHECK(!HOST(semaphore_give)(NULL));
  CHECK(!HOST(semaphore_take)(NULL, RTOSAL_NO_WAIT));
  CHECK(HOST(semaphore_count)(NULL) == 0U);
  CHECK(!HOST(semaphore_delete_static)(NULL));
  CHECK(!HOST(semaphore_delete_heap)(NULL));
}

int main(void)
{
  HOST(recursive_mutex_t) recursive_storage;
  void *heap_lock;

  printf("OpenRTOSAL threaded tests (%s)\n", RTOSAL_VERSION);
  s_gate = test_wake_new();
  if (!create_wake() || (s_gate == NULL))
  {
    printf("  FAIL: the wake objects\n");
    return 1;
  }
  test_R01_lock_excludes(s_lock_fn, create_static_lock(), "a mutex in our memory");
  heap_lock = create_heap_lock();
  test_R01_lock_excludes(s_lock_fn, heap_lock, "a mutex from the heap");
  CHECK(delete_heap_lock(heap_lock));
  test_R02_to_R05_wake_and_wait();
  test_R06_wake_from_another_thread();
  test_R07_null_handles();
  helpers_r08();
  test_R09_queues();
  test_R10_queue_timeouts();
  test_R11_producers_and_consumer();
  test_R12_queue_wake();
  test_R13_threads();
  test_R14_priorities();
  test_R15_ending();
  test_R16_null_threads();
  test_R17_timed_lock();
  test_R18_recursive_mutex();
  test_R19_semaphores();
  printf("R20 = ");
  test_R01_lock_excludes(HOST(recursive_lock),
                         HOST(recursive_mutex_create_static)(&recursive_storage),
                         "a recursive mutex");
  CHECK(HOST(recursive_mutex_delete_static)(&recursive_storage));
  CHECK(test_wake_free(s_gate));
  collect_thread_checks();
  printf("%d checks, %d failures\n", s_checks, s_failures);
  return (s_failures == 0) ? 0 : 1;
}
