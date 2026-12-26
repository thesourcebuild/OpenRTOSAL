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
 * R21 time: time_ms and time_ms64 agree, never go back, and follow a 200 ms sleep; the wrap
 *     rule across 2^32; the internal tick arithmetic on synthetic inputs (time_math_cases.h).
 * R22 event flags, static and heap: set, get, clear; ANY, ALL and CLEAR waits and what they
 *     report; a failed ALL | CLEAR poll clears nothing; timeouts; bad bits and modes; NULL
 *     and ended groups.
 * R23 event flags across threads: an ANY and an ALL waiter, each woken by its own bits (no
 *     CLEAR); delete false while they wait; ALL | CLEAR completed by another thread.
 * R24 timers: a one-shot runs once and stops; given a longer period after it ran it stays
 *     stopped; periodic calls in a window, never early; none after stop; stop waits for a
 *     call in flight; an ended timer is refused.
 * R25 timers: set_period restarts a running timer and keeps a stopped one stopped; from the
 *     callback, delete is false and stop stops it; no call after delete; bad arguments.
 * R26 thread flags: ANY and ALL | CLEAR waits woken by the main thread; a no-CLEAR wait, then
 *     a second wait true at once; an ALL | CLEAR poll with half the bits leaves them set; a
 *     timeout; bad arguments; false and 0 in a thread OpenRTOSAL didn't create.
 * R27 memory pools, static and heap: every block handed out once, aligned and apart, then
 *     NULL (at once, and after 200 ms); a foreign or misaligned pointer is refused; a waiting
 *     alloc woken by a free; delete false while it waits, allowed with blocks out; a short or
 *     misaligned buffer, sizes 0 or too big give NULL.
 * R28 a wake adapter as a timer callback; the gate macros (checked when compiled).
 * R29 threads nobody joins: 100 run with their argument, self() NULL and no thread flags in
 *     them, and end leaving nothing behind (the sanitize build's leak check); one with a set
 *     stack size; a NULL entry and a bad priority refused; on Linux, run under SCHED_BATCH,
 *     a detached and a heap thread at the caller's own priority start (inherited).
 * R30 calloc and free: zeroed (also memory used before), 0 counts and sizes, products above
 *     32 bits, free(NULL).
 * R31 sleep: 0 returns at once; 50 ms is never under 50 ms on time_ms64.
 * R32 Win32: timeouts of the semaphore, the queue and event flags, and sleeps, are never
 *     early on the performance counter, in microseconds; a 64 MiB stack is reserved, not
 *     committed (detached and heap threads); a thread asked for a 16 KiB stack can still use
 *     512 KiB of it (the reserve is never below the program's default).
 * R33 a contended mutex stays fast: 8 threads lock and unlock one recursive mutex 50000 times
 *     each, with an exact total, in under 5 s (0.6.0's POSIX mutex needed about 10 s).
 * R34 timed locks wake when the mutex is freed: a 10 s lock returns well before its time
 *     once the holder unlocks after 100 ms; 8 threads, half locking with a 30 s timeout and
 *     half forever, share one mutex 5000 times each, with an exact total, no failed lock, in
 *     under 20 s.
 * R35 a short hold doesn't swallow a timed waiter's wake-up: in 30 rounds, while one thread
 *     keeps calling unlock (not the owner) and delete (refused), a 2 s timed lock still gets
 *     the mutex soon after the holder frees it; no delete goes through.
 * R36 the last user may end the mutex as soon as it has it: in 1000 rounds one thread unlocks
 *     the mutex while another waits for it; that one locks, unlocks and deletes it, then makes
 *     its page inaccessible, so an unlock that still touched the mutex crashes. On Windows and
 *     Linux both threads run on one processor and the waiter preempts the unlocking thread as
 *     its release wakes it. Even rounds wait forever, odd ones with a timeout.
 *
 * R01-R07 run on objects the helpers made; R01 runs a second time on a mutex from the heap.
 * Threads other than the main one never call CHECK: they record their checks under the
 * test's own lock, and the main thread reports them after joining them.
 *
 * SPDX-License-Identifier: MIT
 */

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1 /* sched_setaffinity(), sched_getcpu() and SCHED_IDLE, R36 */
#endif
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* clock_gettime(), nanosleep(), posix_memalign() in C99 */
#endif

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include "rtosal_win32.h"
#include <psapi.h> /* GetProcessMemoryInfo(), R32 */
#else
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <sys/mman.h> /* mprotect(), R36 */
#include <time.h>
#include <unistd.h>
#include "rtosal_pthread.h"
#endif
#include "time_math_cases.h"

#define THREADS 4
#define ADDS 20000
#define PRODUCERS 4
#define ITEMS_EACH 2000U

/* The host adapter's names: HOST(queue_send) is rtosal_win32_queue_send or
 * rtosal_pthread_queue_send; HOST_HAS(TIMER) is RTOSAL_WIN32_HAS_TIMER or
 * RTOSAL_PTHREAD_HAS_TIMER. */
#if defined(_WIN32)
#define HOST(name) rtosal_win32_##name
#define HOST_HAS(feature) RTOSAL_WIN32_HAS_##feature
#define HOST_POOL_ALIGN RTOSAL_WIN32_POOL_ALIGN
#define HOST_POOL_WORDS(block_size, count) RTOSAL_WIN32_POOL_WORDS(block_size, count)
#define HOST_EVENT_FLAGS_BITS RTOSAL_WIN32_EVENT_FLAGS_BITS
#define HOST_THREAD_FLAGS_BITS RTOSAL_WIN32_THREAD_FLAGS_BITS
#else
#define HOST(name) rtosal_pthread_##name
#define HOST_HAS(feature) RTOSAL_PTHREAD_HAS_##feature
#define HOST_POOL_ALIGN RTOSAL_PTHREAD_POOL_ALIGN
#define HOST_POOL_WORDS(block_size, count) RTOSAL_PTHREAD_POOL_WORDS(block_size, count)
#define HOST_EVENT_FLAGS_BITS RTOSAL_PTHREAD_EVENT_FLAGS_BITS
#define HOST_THREAD_FLAGS_BITS RTOSAL_PTHREAD_THREAD_FLAGS_BITS
#endif

/* R28: the gates. Every feature is declared on the hosts, and no _from_isr function; an
 * undefined gate trips -Wundef. */
#if (HOST_HAS(TIME_MS) != 1) || (HOST_HAS(TIME_MS64) != 1) || (HOST_HAS(TIME_MS_FROM_ISR) != 0)
#error "the host's time gates"
#endif
#if (HOST_HAS(EVENT_FLAGS) != 1) || (HOST_HAS(EVENT_FLAGS_STATIC) != 1) ||                  \
    (HOST_HAS(EVENT_FLAGS_HEAP) != 1) || (HOST_HAS(EVENT_FLAGS_FROM_ISR) != 0)
#error "the host's event-flag gates"
#endif
#if (HOST_HAS(TIMER) != 1) || (HOST_HAS(TIMER_STATIC) != 1) || (HOST_HAS(TIMER_HEAP) != 1)
#error "the host's timer gates"
#endif
#if (HOST_HAS(THREAD_FLAGS) != 1) || (HOST_HAS(THREAD_FLAGS_SELF) != 1) ||                  \
    (HOST_HAS(THREAD_FLAGS_FROM_ISR) != 0)
#error "the host's thread-flag gates"
#endif
#if (HOST_HAS(POOL) != 1) || (HOST_HAS(POOL_STATIC) != 1) || (HOST_HAS(POOL_HEAP) != 1) ||  \
    (HOST_HAS(POOL_FROM_ISR) != 0)
#error "the host's pool gates"
#endif
#if (HOST_EVENT_FLAGS_BITS != 0xFFFFFFFFU) || (HOST_THREAD_FLAGS_BITS != 0xFFFFFFFFU)
#error "the host's usable flag bits"
#endif
#if (HOST_HAS(THREAD_DETACHED) != 1) || (HOST_HAS(CALLOC) != 1) || (HOST_HAS(SLEEP) != 1) ||  \
    (HOST_HAS(SCHEDULER) != 0)
#error "the host's detached-thread, calloc, sleep and scheduler gates"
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

static uint32_t event_flags_waiters(rtosal_win32_event_flags_t *flags)
{
  uint32_t waiters;

  AcquireSRWLockExclusive(&flags->lock);
  waiters = flags->waiters;
  ReleaseSRWLockExclusive(&flags->lock);
  return waiters;
}

static uint32_t pool_waiters(rtosal_win32_pool_t *pool)
{
  uint32_t waiters;

  AcquireSRWLockExclusive(&pool->lock);
  waiters = pool->waiters;
  ReleaseSRWLockExclusive(&pool->lock);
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

static uint32_t event_flags_waiters(rtosal_pthread_event_flags_t *flags)
{
  uint32_t waiters = 0U;

  if (pthread_mutex_lock(&flags->lock) == 0)
  {
    waiters = flags->waiters;
    (void)pthread_mutex_unlock(&flags->lock);
  }
  return waiters;
}

static uint32_t pool_waiters(rtosal_pthread_pool_t *pool)
{
  uint32_t waiters = 0U;

  if (pthread_mutex_lock(&pool->lock) == 0)
  {
    waiters = pool->waiters;
    (void)pthread_mutex_unlock(&pool->lock);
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

/* ------------------------------------------------------------------------------------- */
/*  R21: time                                                                             */
/* ------------------------------------------------------------------------------------- */

static void test_R21_time(void)
{
  volatile uint32_t start = 0xFFFFFFF0U; /* 16 ms before the 32-bit wrap */
  volatile uint32_t now = 0x00000010U;   /* 16 ms after it */
  uint64_t a64;
  uint64_t b64;
  uint32_t a;
  uint32_t b;
  uint64_t t0;
  uint64_t us;
  bool monotonic = true;
  int i;

  printf("R21 time\n");
  a64 = HOST(time_ms64)();
  a = HOST(time_ms)();
  CHECK((uint32_t)(a - (uint32_t)a64) < 1000U); /* the same count, modulo 2^32 */
  for (i = 0; i < 10000; i++)
  {
    b64 = HOST(time_ms64)();
    monotonic = (b64 >= a64) && monotonic;
    a64 = b64;
  }
  CHECK(monotonic);
  t0 = host_us();
  a64 = HOST(time_ms64)();
  a = HOST(time_ms)();
  host_sleep_ms(200U);
  b = HOST(time_ms)();
  b64 = HOST(time_ms64)();
  us = host_us() - t0;
  printf("  200 ms asleep: time_ms64 +%llu, time_ms +%lu, the test's clock %llu us\n",
         (unsigned long long)(b64 - a64), (unsigned long)(uint32_t)(b - a),
         (unsigned long long)us);
  CHECK((b64 - a64) >= 180U);
  CHECK((b64 - a64) < 5000U);
  CHECK((uint32_t)(b - a) >= 180U);
  CHECK((uint32_t)(b - a) < 5000U);
  CHECK(((b64 - a64) * 1000U) <= (us + 2000U)); /* close to real time */
  CHECK(us <= (((b64 - a64) * 1000U) + 1000000U));
  /* The wrap rule: unsigned subtraction across 2^32. */
  CHECK((uint32_t)(now - start) == 0x20U);
  CHECK((uint32_t)(now - start) >= 0x20U);
  CHECK(!((uint32_t)(now - start) >= 0x21U));
  /* The internal tick arithmetic, under this build's sanitizers. */
  CHECK(rtosal_time_math_cases() == 0);
}

/* ------------------------------------------------------------------------------------- */
/*  R22-R23: event flags                                                                  */
/* ------------------------------------------------------------------------------------- */

/* R22 on one group, all bits clear; it leaves them clear. */
static void event_flags_checks(HOST(event_flags_t) *flags)
{
  uint32_t got = 99U;
  uint64_t t0;
  uint64_t elapsed;

  CHECK(HOST(event_flags_get)(flags) == 0U);
  CHECK(HOST(event_flags_set)(flags, 0x5U));
  CHECK(HOST(event_flags_get)(flags) == 0x5U);
  CHECK(HOST(event_flags_wait)(flags, 0x4U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got) &&
        (got == 0x4U));
  CHECK(HOST(event_flags_wait)(flags, 0x6U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got) &&
        (got == 0x4U)); /* got: the set bits of those waited for */
  got = 99U;
  CHECK(!HOST(event_flags_wait)(flags, 0x7U, RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT, &got) &&
        (got == 0U));
  CHECK(HOST(event_flags_wait)(flags, 0x5U, RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT, &got) &&
        (got == 0x5U));
  CHECK(HOST(event_flags_get)(flags) == 0x5U); /* no CLEAR: still set */
  CHECK(HOST(event_flags_wait)(flags, 0x3U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                               RTOSAL_NO_WAIT, &got) && (got == 0x1U));
  CHECK(HOST(event_flags_get)(flags) == 0x4U); /* only the bits waited for are cleared */
  CHECK(HOST(event_flags_set)(flags, 0x10U));
  got = 99U;
  CHECK(!HOST(event_flags_wait)(flags, 0x30U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                RTOSAL_NO_WAIT, &got) && (got == 0U));
  CHECK(HOST(event_flags_get)(flags) == 0x14U); /* a failed ALL | CLEAR poll clears nothing */
  CHECK(HOST(event_flags_wait)(flags, 0x14U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR, 100U,
                               NULL)); /* got may be NULL */
  CHECK(HOST(event_flags_get)(flags) == 0U);
  CHECK(HOST(event_flags_set)(flags, 0x80000001U));
  CHECK(HOST(event_flags_clear)(flags, 0x80000000U));
  CHECK(HOST(event_flags_get)(flags) == 0x1U);

  /* Bad arguments, with bit 0 set: false all the same. */
  CHECK(!HOST(event_flags_set)(flags, 0U));
  CHECK(!HOST(event_flags_clear)(flags, 0U));
  got = 99U;
  CHECK(!HOST(event_flags_wait)(flags, 0U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got) &&
        (got == 0U));
  CHECK(!HOST(event_flags_wait)(flags, 0x1U, 4U, RTOSAL_NO_WAIT, &got));
  CHECK(!HOST(event_flags_wait)(flags, 0x1U, 0x80000000U | RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT,
                                &got));
  CHECK(HOST(event_flags_get)(flags) == 0x1U);
  CHECK(HOST(event_flags_clear)(flags, 0x1U));

  /* Timeouts. */
  t0 = host_us();
  CHECK(!HOST(event_flags_wait)(flags, 0x1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  elapsed = host_us() - t0;
  CHECK(elapsed < 100000U);
  t0 = host_us();
  got = 99U;
  CHECK(!HOST(event_flags_wait)(flags, 0x1U, RTOSAL_FLAGS_ANY, 200U, &got) && (got == 0U));
  elapsed = host_us() - t0;
  printf("  wait, 200 ms: false after %llu us\n", (unsigned long long)elapsed);
  CHECK(elapsed >= 180000U);
  CHECK(elapsed < 1200000U);
}

static void test_R22_event_flags(void)
{
  HOST(event_flags_t) storage;
  HOST(event_flags_t) *flags;
  HOST(semaphore_t) *semaphore;
  uint32_t got = 99U;

  printf("R22 event flags\n");
  flags = HOST(event_flags_create_static)(&storage);
  CHECK(flags == &storage);
  event_flags_checks(flags);
  CHECK(HOST(event_flags_delete_static)(flags));
  CHECK(!HOST(event_flags_set)(&storage, 1U)); /* ended: refused */
  CHECK(HOST(event_flags_get)(&storage) == 0U);
  CHECK(!HOST(event_flags_delete_static)(&storage));

  flags = HOST(event_flags_create_heap)();
  CHECK(flags != NULL);
  event_flags_checks(flags);
  CHECK(HOST(event_flags_delete_heap)(flags));

  CHECK(HOST(event_flags_create_static)(NULL) == NULL);
  CHECK(!HOST(event_flags_set)(NULL, 1U));
  CHECK(!HOST(event_flags_clear)(NULL, 1U));
  CHECK(HOST(event_flags_get)(NULL) == 0U);
  CHECK(!HOST(event_flags_wait)(NULL, 1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got) &&
        (got == 0U));
  CHECK(!HOST(event_flags_delete_static)(NULL));
  CHECK(!HOST(event_flags_delete_heap)(NULL));
  /* Another object isn't event flags: its first bytes hold another value. */
  semaphore = HOST(semaphore_create_heap)(1U, 1U);
  CHECK(semaphore != NULL);
  CHECK(!HOST(event_flags_set)((HOST(event_flags_t) *)(void *)semaphore, 1U));
  CHECK(HOST(semaphore_delete_heap)(semaphore));
}

static HOST(event_flags_t) *s_flags;

static void flags_any_waiter(void)
{
  uint32_t got = 0U;

  TCHECK(HOST(event_flags_wait)(s_flags, 0x1U, RTOSAL_FLAGS_ANY, RTOSAL_WAIT_FOREVER, &got) &&
         (got == 0x1U));
}

static void flags_all_waiter(void)
{
  uint32_t got = 0U;

  TCHECK(HOST(event_flags_wait)(s_flags, 0x3U, RTOSAL_FLAGS_ALL, RTOSAL_WAIT_FOREVER, &got) &&
         (got == 0x3U));
}

static void late_flags_setter(void)
{
  host_sleep_ms(50U);
  TCHECK(HOST(event_flags_set)(s_flags, 0x10U));
  host_sleep_ms(50U);
  TCHECK(HOST(event_flags_set)(s_flags, 0x20U));
}

static void test_R23_event_flags_threads(void)
{
  HOST(event_flags_t) storage;
  test_thread_t any = {flags_any_waiter, 0};
  test_thread_t all = {flags_all_waiter, 0};
  test_thread_t setter = {late_flags_setter, 0};
  uint32_t got = 0U;
  int i;

  printf("R23 event flags across threads\n");
  s_flags = HOST(event_flags_create_static)(&storage);
  CHECK(s_flags == &storage);
  CHECK(thread_start(&any));
  CHECK(thread_start(&all));
  for (i = 0; (i < 5000) && (event_flags_waiters(s_flags) < 2U); i++)
  {
    host_sleep_ms(1U);
  }
  CHECK(event_flags_waiters(s_flags) == 2U);
  CHECK(!HOST(event_flags_delete_static)(s_flags)); /* threads wait */
  CHECK(HOST(event_flags_set)(s_flags, 0x1U));       /* the ANY waiter's condition only */
  thread_join(&any);
  host_sleep_ms(50U);
  CHECK(event_flags_waiters(s_flags) == 1U); /* the ALL waiter still waits */
  CHECK(HOST(event_flags_set)(s_flags, 0x2U));
  thread_join(&all);
  collect_thread_checks();
  CHECK(HOST(event_flags_get)(s_flags) == 0x3U); /* no CLEAR: nobody cleared */
  CHECK(HOST(event_flags_clear)(s_flags, 0x3U));

  /* ALL | CLEAR, waiting forever, the bits set one at a time by another thread. */
  CHECK(thread_start(&setter));
  CHECK(HOST(event_flags_wait)(s_flags, 0x30U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                               RTOSAL_WAIT_FOREVER, &got) && (got == 0x30U));
  thread_join(&setter);
  collect_thread_checks();
  CHECK(HOST(event_flags_get)(s_flags) == 0U);
  CHECK(HOST(event_flags_delete_static)(s_flags));
}

/* ------------------------------------------------------------------------------------- */
/*  R24-R25: timers                                                                       */
/* ------------------------------------------------------------------------------------- */

/* What a timer's callback saw and does; written under the test's lock. */
typedef struct
{
  HOST(timer_t) *timer; /* its own timer, for the calls from inside */
  int calls;
  int stop_at;          /* the call that stops its own timer (0: none) */
  bool try_delete;      /* each call tries to delete its own timer */
  int delete_true;      /* how many of those returned true */
  int stop_false;
  uint32_t sleep_ms;    /* how long each call takes */
  bool finished;        /* the last call has returned */
} timer_seen_t;

static void timer_seen_reset(timer_seen_t *seen, HOST(timer_t) *timer)
{
  test_lock();
  seen->timer = timer;
  seen->calls = 0;
  seen->stop_at = 0;
  seen->try_delete = false;
  seen->delete_true = 0;
  seen->stop_false = 0;
  seen->sleep_ms = 0U;
  seen->finished = false;
  test_unlock();
}

static void timer_fn(void *arg)
{
  timer_seen_t *seen = (timer_seen_t *)arg;
  HOST(timer_t) *timer;
  bool try_delete;
  uint32_t sleep_ms;
  int calls;
  int stop_at;

  test_lock();
  seen->calls++;
  seen->finished = false;
  calls = seen->calls;
  timer = seen->timer;
  stop_at = seen->stop_at;
  try_delete = seen->try_delete;
  sleep_ms = seen->sleep_ms;
  test_unlock();
  if (try_delete && HOST(timer_delete_static)(timer))
  {
    test_lock();
    seen->delete_true++;
    test_unlock();
  }
  if ((stop_at == calls) && !HOST(timer_stop)(timer))
  {
    test_lock();
    seen->stop_false++;
    test_unlock();
  }
  if (sleep_ms > 0U)
  {
    host_sleep_ms(sleep_ms);
  }
  test_lock();
  seen->finished = true;
  test_unlock();
}

static int timer_calls(const timer_seen_t *seen)
{
  int calls;

  test_lock();
  calls = seen->calls;
  test_unlock();
  return calls;
}

static bool timer_finished(const timer_seen_t *seen)
{
  bool finished;

  test_lock();
  finished = seen->finished;
  test_unlock();
  return finished;
}

/* Waits (a test may) until the callback has run @p calls times, or @p limit_ms has passed. */
static bool wait_for_calls(const timer_seen_t *seen, int calls, uint32_t limit_ms)
{
  uint64_t t0 = host_us();

  while ((timer_calls(seen) < calls) && ((host_us() - t0) < ((uint64_t)limit_ms * 1000U)))
  {
    host_sleep_ms(2U);
  }
  return timer_calls(seen) >= calls;
}

static void test_R24_timers(void)
{
  HOST(timer_t) storage;
  HOST(timer_t) *timer;
  timer_seen_t seen;
  uint64_t t0;
  uint64_t elapsed;
  int calls;

  printf("R24 timers: one-shot, periodic, stop\n");
  timer_seen_reset(&seen, &storage);
  timer = HOST(timer_create_static)(&storage, timer_fn, &seen, 50U, false);
  CHECK(timer == &storage);
  CHECK(!HOST(timer_is_active)(timer)); /* created stopped */
  host_sleep_ms(120U);
  CHECK(timer_calls(&seen) == 0);
  CHECK(HOST(timer_start)(timer));
  CHECK(HOST(timer_is_active)(timer));
  CHECK(wait_for_calls(&seen, 1, 5000U));
  host_sleep_ms(200U);
  CHECK(timer_calls(&seen) == 1);       /* a one-shot runs once */
  CHECK(!HOST(timer_is_active)(timer)); /* and has stopped */
  CHECK(HOST(timer_stop)(timer));       /* stopping a stopped timer: true */
  /* A one-shot that has run, given a longer period: still not active, and no call. */
  CHECK(HOST(timer_set_period)(timer, 300U));
  CHECK(!HOST(timer_is_active)(timer));
  host_sleep_ms(400U);
  CHECK(timer_calls(&seen) == 1);
  CHECK(!HOST(timer_is_active)(timer));
  /* Started again: one more call, after the new period, never early. */
  t0 = host_us();
  CHECK(HOST(timer_start)(timer));
  CHECK(wait_for_calls(&seen, 2, 5000U));
  elapsed = host_us() - t0;
  CHECK(elapsed >= 280000U);
  CHECK(HOST(timer_delete_static)(timer));
  CHECK(!HOST(timer_start)(&storage)); /* ended: refused */
  CHECK(!HOST(timer_stop)(&storage));
  CHECK(!HOST(timer_set_period)(&storage, 10U));
  CHECK(!HOST(timer_is_active)(&storage));
  CHECK(!HOST(timer_delete_static)(&storage));

  /* Periodic, from the heap: a call every period while it runs, none after stop. */
  timer_seen_reset(&seen, NULL);
  timer = HOST(timer_create_heap)(timer_fn, &seen, 20U, true);
  CHECK(timer != NULL);
  t0 = host_us();
  CHECK(HOST(timer_start)(timer));
  host_sleep_ms(500U);
  CHECK(HOST(timer_stop)(timer));
  elapsed = host_us() - t0;
  calls = timer_calls(&seen);
  printf("  periodic, 20 ms: %d calls in %llu us\n", calls, (unsigned long long)elapsed);
  CHECK(calls >= 5);
  CHECK((uint64_t)calls <= ((elapsed / 20000U) + 1U)); /* never early */
  CHECK(!HOST(timer_is_active)(timer));
  host_sleep_ms(150U);
  CHECK(timer_calls(&seen) == calls); /* exact on the hosts: no call after stop */
  CHECK(HOST(timer_delete_heap)(timer));

  /* Stop waits for a call in flight. */
  timer_seen_reset(&seen, &storage);
  test_lock();
  seen.sleep_ms = 200U;
  test_unlock();
  timer = HOST(timer_create_static)(&storage, timer_fn, &seen, 10U, false);
  CHECK(timer == &storage);
  CHECK(HOST(timer_start)(timer));
  CHECK(wait_for_calls(&seen, 1, 5000U)); /* in its call now, for 200 ms */
  t0 = host_us();
  CHECK(HOST(timer_stop)(timer));
  elapsed = host_us() - t0;
  printf("  stop waited %llu us for the call in flight\n", (unsigned long long)elapsed);
  CHECK(timer_finished(&seen)); /* the call had returned when stop did */
  CHECK(HOST(timer_delete_static)(timer));
}

static void test_R25_timer_changes(void)
{
  HOST(timer_t) storage;
  HOST(timer_t) *timer;
  timer_seen_t seen;
  uint64_t t0;
  uint64_t elapsed;
  int calls;
  int delete_true;
  int stop_false;

  printf("R25 timers: set_period, calls from the callback, delete\n");
  /* set_period restarts a running timer from now: its first deadline is dropped. */
  timer_seen_reset(&seen, &storage);
  timer = HOST(timer_create_static)(&storage, timer_fn, &seen, 200U, false);
  CHECK(timer == &storage);
  CHECK(HOST(timer_start)(timer));
  t0 = host_us();
  CHECK(HOST(timer_set_period)(timer, 600U));
  host_sleep_ms(350U);
  CHECK(timer_calls(&seen) == 0);
  CHECK(HOST(timer_is_active)(timer));
  CHECK(wait_for_calls(&seen, 1, 5000U));
  elapsed = host_us() - t0;
  printf("  restarted with 600 ms: called after %llu us\n", (unsigned long long)elapsed);
  CHECK(elapsed >= 580000U);
  /* On a stopped timer: it stays stopped, and its next start uses the period. */
  CHECK(HOST(timer_set_period)(timer, 50U));
  CHECK(!HOST(timer_is_active)(timer));
  host_sleep_ms(150U);
  CHECK(timer_calls(&seen) == 1);
  CHECK(HOST(timer_start)(timer));
  CHECK(wait_for_calls(&seen, 2, 5000U));
  CHECK(!HOST(timer_set_period)(timer, 0U));
  CHECK(HOST(timer_delete_static)(timer));

  /* From the callback itself: delete is false; stop stops it without waiting for itself. */
  timer_seen_reset(&seen, &storage);
  test_lock();
  seen.try_delete = true;
  seen.stop_at = 3;
  test_unlock();
  timer = HOST(timer_create_static)(&storage, timer_fn, &seen, 20U, true);
  CHECK(timer == &storage);
  CHECK(HOST(timer_start)(timer));
  CHECK(wait_for_calls(&seen, 3, 5000U));
  host_sleep_ms(150U);
  test_lock();
  calls = seen.calls;
  delete_true = seen.delete_true;
  stop_false = seen.stop_false;
  test_unlock();
  CHECK(calls == 3);
  CHECK(delete_true == 0);
  CHECK(stop_false == 0);
  CHECK(!HOST(timer_is_active)(timer));
  CHECK(HOST(timer_delete_static)(timer));

  /* Delete while it runs: no call after delete returns. */
  timer_seen_reset(&seen, NULL);
  timer = HOST(timer_create_heap)(timer_fn, &seen, 10U, true);
  CHECK(timer != NULL);
  CHECK(HOST(timer_start)(timer));
  CHECK(wait_for_calls(&seen, 2, 5000U));
  CHECK(HOST(timer_delete_heap)(timer));
  calls = timer_calls(&seen);
  host_sleep_ms(100U);
  CHECK(timer_calls(&seen) == calls);

  /* Bad arguments. */
  CHECK(HOST(timer_create_static)(NULL, timer_fn, &seen, 10U, true) == NULL);
  CHECK(HOST(timer_create_static)(&storage, NULL, &seen, 10U, true) == NULL);
  CHECK(HOST(timer_create_static)(&storage, timer_fn, &seen, 0U, true) == NULL);
  CHECK(HOST(timer_create_heap)(NULL, &seen, 10U, true) == NULL);
  CHECK(HOST(timer_create_heap)(timer_fn, &seen, 0U, true) == NULL);
  CHECK(!HOST(timer_start)(NULL));
  CHECK(!HOST(timer_stop)(NULL));
  CHECK(!HOST(timer_set_period)(NULL, 10U));
  CHECK(!HOST(timer_is_active)(NULL));
  CHECK(!HOST(timer_delete_static)(NULL));
  CHECK(!HOST(timer_delete_heap)(NULL));
}

/* ------------------------------------------------------------------------------------- */
/*  R26: thread flags                                                                     */
/* ------------------------------------------------------------------------------------- */

/* The flag thread tells the main thread it has made its poll. */
static test_wake_t s_flag_step;

static void flags_thread_entry(void *arg)
{
  uint32_t got = 0U;
  uint64_t t0;
  uint64_t elapsed;

  (void)arg;
  /* ANY, forever: the main thread sets 0x2. */
  TCHECK(HOST(thread_flags_wait)(0x3U, RTOSAL_FLAGS_ANY, RTOSAL_WAIT_FOREVER, &got) &&
         (got == 0x2U));
  /* No CLEAR: a second wait for the same bits is true at once. */
  got = 0U;
  TCHECK(HOST(thread_flags_wait)(0x3U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got) &&
         (got == 0x2U));
  TCHECK(HOST(thread_flags_get)() == 0x2U);
  TCHECK(HOST(thread_flags_clear)(0x2U));
  TCHECK(HOST(thread_flags_get)() == 0U);
  /* An ALL | CLEAR poll with half the bits set leaves them set. */
  TCHECK(HOST(thread_flags_set)(HOST(thread_self)(), 0x10U));
  got = 99U;
  TCHECK(!HOST(thread_flags_wait)(0x30U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR, RTOSAL_NO_WAIT,
                                  &got) && (got == 0U));
  TCHECK(HOST(thread_flags_get)() == 0x10U);
  test_wake_give(s_flag_step);
  /* ALL | CLEAR, forever: the main thread sets the other half. */
  TCHECK(HOST(thread_flags_wait)(0x30U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                 RTOSAL_WAIT_FOREVER, &got) && (got == 0x30U));
  TCHECK(HOST(thread_flags_get)() == 0U);
  /* A timeout. */
  t0 = host_us();
  got = 99U;
  TCHECK(!HOST(thread_flags_wait)(0x100U, RTOSAL_FLAGS_ANY, 200U, &got) && (got == 0U));
  elapsed = host_us() - t0;
  TCHECK((elapsed >= 180000U) && (elapsed < 1200000U));
  /* Bad arguments, with bit 0 set: false all the same. */
  TCHECK(HOST(thread_flags_set)(HOST(thread_self)(), 0x1U));
  TCHECK(!HOST(thread_flags_wait)(0U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  TCHECK(!HOST(thread_flags_wait)(0x1U, 4U, RTOSAL_NO_WAIT, &got));
  TCHECK(!HOST(thread_flags_clear)(0U));
  TCHECK(HOST(thread_flags_get)() == 0x1U);
}

static void test_R26_thread_flags(void)
{
  HOST(thread_t) *thread;
  uint32_t got = 99U;

  printf("R26 thread flags\n");
  s_flag_step = test_wake_new();
  CHECK(s_flag_step != NULL);
  thread = HOST(thread_create_heap)(0U, flags_thread_entry, NULL, host_priority(), "flags");
  CHECK(thread != NULL);
  if ((thread != NULL) && (s_flag_step != NULL))
  {
    host_sleep_ms(50U); /* it waits by now, or the bits are there when it does */
    CHECK(HOST(thread_flags_set)(thread, 0x2U));
    CHECK(test_wake_wait(s_flag_step, 5000U)); /* it has made its poll */
    CHECK(HOST(thread_flags_set)(thread, 0x20U));
    CHECK(!HOST(thread_flags_set)(thread, 0U));
    CHECK(HOST(thread_join)(thread));
    collect_thread_checks();
    CHECK(HOST(thread_delete_heap)(thread));
  }
  /* The main thread isn't one of OpenRTOSAL's. */
  CHECK(!HOST(thread_flags_wait)(0x1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got) && (got == 0U));
  CHECK(!HOST(thread_flags_clear)(0x1U));
  CHECK(HOST(thread_flags_get)() == 0U);
  CHECK(!HOST(thread_flags_set)(NULL, 0x1U));
  CHECK(test_wake_free(s_flag_step));
}

/* ------------------------------------------------------------------------------------- */
/*  R27: memory pools                                                                     */
/* ------------------------------------------------------------------------------------- */

#define POOL_BLOCK 24U
#define POOL_COUNT 4U

/* One word more than needed, for the misaligned buffer. */
static HOST(pool_word_t) s_pool_buffer[HOST_POOL_WORDS(POOL_BLOCK, POOL_COUNT) + 1U];
static HOST(pool_word_t) s_small_buffer[HOST_POOL_WORDS(1U, 3U)];
static HOST(pool_t) *s_pool;
static void *s_pool_block;

static void pool_waiter(void)
{
  void *block = HOST(pool_alloc)(s_pool, RTOSAL_WAIT_FOREVER);

  TCHECK(block != NULL);
  test_lock();
  s_pool_block = block;
  test_unlock();
}

/* R27 on one pool of @p count blocks, all free: they are all handed out, aligned and apart,
 * and all taken back; it leaves them free. */
static void pool_checks(HOST(pool_t) *pool, uint32_t block_size, uint32_t count)
{
  void *blocks[8];
  unsigned char foreign[16];
  uint64_t t0;
  uint64_t elapsed;
  uint32_t i;
  uint32_t j;
  bool all = true;

  CHECK(HOST(pool_available)(pool) == count);
  for (i = 0U; i < count; i++)
  {
    blocks[i] = HOST(pool_alloc)(pool, (i == 0U) ? RTOSAL_WAIT_FOREVER : RTOSAL_NO_WAIT);
    all = (blocks[i] != NULL) && (((uintptr_t)blocks[i] % HOST_POOL_ALIGN) == 0U) && all;
    if (blocks[i] != NULL)
    {
      (void)memset(blocks[i], 0xA5, block_size); /* the whole block is the caller's */
    }
  }
  CHECK(all);
  for (i = 0U; i < count; i++)
  {
    for (j = i + 1U; j < count; j++)
    {
      uintptr_t a = (uintptr_t)blocks[i];
      uintptr_t b = (uintptr_t)blocks[j];

      all = (((a > b) ? (a - b) : (b - a)) >= block_size) && all; /* apart */
    }
  }
  CHECK(all);
  CHECK(HOST(pool_available)(pool) == 0U);
  t0 = host_us();
  CHECK(HOST(pool_alloc)(pool, RTOSAL_NO_WAIT) == NULL);
  elapsed = host_us() - t0;
  CHECK(elapsed < 100000U);
  t0 = host_us();
  CHECK(HOST(pool_alloc)(pool, 200U) == NULL);
  elapsed = host_us() - t0;
  CHECK(elapsed >= 180000U);
  CHECK(elapsed < 1200000U);
  CHECK(!HOST(pool_free)(pool, NULL));
  CHECK(!HOST(pool_free)(pool, foreign));
  CHECK(!HOST(pool_free)(pool, (unsigned char *)blocks[0] + 1)); /* not a block's start */
  CHECK(HOST(pool_available)(pool) == 0U);
  for (i = 0U; i < count; i++)
  {
    all = HOST(pool_free)(pool, blocks[i]) && all;
  }
  CHECK(all);
  CHECK(HOST(pool_available)(pool) == count);
}

static void test_R27_pools(void)
{
  HOST(pool_t) storage;
  HOST(pool_t) *pool;
  test_thread_t waiter = {pool_waiter, 0};
  void *blocks[POOL_COUNT];
  const void *got;
  uint32_t i;
  bool all = true;

  printf("R27 memory pools (blocks aligned to %lu)\n", (unsigned long)HOST_POOL_ALIGN);
  CHECK((HOST_POOL_ALIGN >= 4U) && ((HOST_POOL_ALIGN & (HOST_POOL_ALIGN - 1U)) == 0U));
  pool = HOST(pool_create_static)(&storage, s_pool_buffer,
                                  HOST_POOL_WORDS(POOL_BLOCK, POOL_COUNT), POOL_BLOCK,
                                  POOL_COUNT);
  CHECK(pool == &storage);
  pool_checks(pool, POOL_BLOCK, POOL_COUNT);

  /* A waiting alloc, woken by a free; delete is false while it waits. */
  for (i = 0U; i < POOL_COUNT; i++)
  {
    blocks[i] = HOST(pool_alloc)(pool, RTOSAL_NO_WAIT);
    all = (blocks[i] != NULL) && all;
  }
  CHECK(all);
  s_pool = pool;
  s_pool_block = NULL;
  CHECK(thread_start(&waiter));
  for (i = 0U; (i < 5000U) && (pool_waiters(pool) == 0U); i++)
  {
    host_sleep_ms(1U);
  }
  CHECK(pool_waiters(pool) == 1U);
  CHECK(!HOST(pool_delete_static)(pool));
  CHECK(HOST(pool_free)(pool, blocks[2]));
  thread_join(&waiter);
  collect_thread_checks();
  test_lock();
  got = s_pool_block;
  test_unlock();
  CHECK(got == blocks[2]);
  for (i = 0U; i < POOL_COUNT; i++)
  {
    all = HOST(pool_free)(pool, blocks[i]) && all;
  }
  CHECK(all);
  CHECK(HOST(pool_available)(pool) == POOL_COUNT);
  CHECK(HOST(pool_delete_static)(pool));
  CHECK(HOST(pool_alloc)(&storage, RTOSAL_NO_WAIT) == NULL); /* ended: refused */
  CHECK(HOST(pool_available)(&storage) == 0U);
  CHECK(!HOST(pool_delete_static)(&storage));

  /* Blocks smaller than a pointer: each still holds one while free. */
  pool = HOST(pool_create_static)(&storage, s_small_buffer, HOST_POOL_WORDS(1U, 3U), 1U, 3U);
  CHECK(pool == &storage);
  pool_checks(pool, 1U, 3U);
  CHECK(HOST(pool_delete_static)(pool));

  /* From the heap; delete is allowed with blocks still out. */
  pool = HOST(pool_create_heap)(100U, 5U);
  CHECK(pool != NULL);
  pool_checks(pool, 100U, 5U);
  CHECK(HOST(pool_alloc)(pool, RTOSAL_NO_WAIT) != NULL);
  CHECK(HOST(pool_delete_heap)(pool));

  /* Creation refused. */
  CHECK(HOST(pool_create_static)(&storage, s_pool_buffer,
                                 HOST_POOL_WORDS(POOL_BLOCK, POOL_COUNT) - 1U, POOL_BLOCK,
                                 POOL_COUNT) == NULL); /* too short */
  CHECK(HOST(pool_create_static)(&storage,
                                 (HOST(pool_word_t) *)(void *)((unsigned char *)s_pool_buffer + 1),
                                 HOST_POOL_WORDS(POOL_BLOCK, POOL_COUNT), POOL_BLOCK,
                                 POOL_COUNT) == NULL); /* misaligned */
  CHECK(HOST(pool_create_static)(NULL, s_pool_buffer, HOST_POOL_WORDS(POOL_BLOCK, POOL_COUNT),
                                 POOL_BLOCK, POOL_COUNT) == NULL);
  CHECK(HOST(pool_create_static)(&storage, NULL, HOST_POOL_WORDS(POOL_BLOCK, POOL_COUNT),
                                 POOL_BLOCK, POOL_COUNT) == NULL);
  CHECK(HOST(pool_create_static)(&storage, s_pool_buffer,
                                 HOST_POOL_WORDS(POOL_BLOCK, POOL_COUNT), 0U, POOL_COUNT) ==
        NULL);
  CHECK(HOST(pool_create_static)(&storage, s_pool_buffer,
                                 HOST_POOL_WORDS(POOL_BLOCK, POOL_COUNT), POOL_BLOCK, 0U) ==
        NULL);
  CHECK(HOST(pool_create_heap)(0U, 4U) == NULL);
  CHECK(HOST(pool_create_heap)(16U, 0U) == NULL);
  CHECK(HOST(pool_create_heap)(0x10000U, 0x10000U) == NULL); /* above UINT32_MAX bytes */
  CHECK(HOST(pool_create_heap)(0xFFFFFFFFU, 2U) == NULL);

  CHECK(HOST(pool_alloc)(NULL, RTOSAL_NO_WAIT) == NULL);
  CHECK(!HOST(pool_free)(NULL, blocks[0]));
  CHECK(HOST(pool_available)(NULL) == 0U);
  CHECK(!HOST(pool_delete_static)(NULL));
  CHECK(!HOST(pool_delete_heap)(NULL));
}

/* ------------------------------------------------------------------------------------- */
/*  R28: a wake adapter as a timer callback (the gates are checked above, when compiled)  */
/* ------------------------------------------------------------------------------------- */

static void test_R28_wake_as_timer_callback(void)
{
  const rtosal_timer_fn_t wake_fn = HOST(wake); /* the timer callback type, no cast */
  test_wake_t wake = test_wake_new();

  printf("R28 a wake adapter as a timer callback\n");
  CHECK(wake != NULL);
  if (wake != NULL)
  {
    HOST(timer_t) *timer = HOST(timer_create_heap)(wake_fn, wake, 30U, false);

    CHECK(timer != NULL);
    CHECK(HOST(timer_start)(timer));
    CHECK(test_wake_wait(wake, 5000U));
    CHECK(HOST(timer_delete_heap)(timer));
    CHECK(test_wake_free(wake));
  }
}

/* ------------------------------------------------------------------------------------- */
/*  R29: threads nobody joins                                                             */
/* ------------------------------------------------------------------------------------- */

#define DETACHED 100U

static HOST(semaphore_t) *s_detached_done; /* given by each detached thread, last */
static int s_detached_runs;                /* under the test's lock */
static int s_detached_bad;                 /* runs that saw a wrong argument, a self or flags */

static void detached_entry(void *arg)
{
  bool ok = (arg == (void *)&s_detached_runs) && (HOST(thread_self)() == NULL) &&
            (HOST(thread_flags_get)() == 0U);

  test_lock();
  s_detached_runs++;
  if (!ok)
  {
    s_detached_bad++;
  }
  test_unlock();
  (void)HOST(semaphore_give)(s_detached_done);
}

/* Wait for @p count gives of s_detached_done: true if all came in time. */
static bool detached_wait(uint32_t count)
{
  uint32_t i;
  bool all = true;

  for (i = 0U; (i < count) && all; i++)
  {
    all = HOST(semaphore_take)(s_detached_done, 5000U);
  }

  return all;
}

#if defined(__linux__)
/* Under SCHED_BATCH, which glibc can't set explicitly, threads at the caller's own priority
 * inherit its scheduling and start. */
static void sched_batch_r29(void)
{
  struct sched_param param;
  int policy = 0;
  HOST(thread_t) *t;
  thread_seen_t seen = s_blank_seen;

  (void)memset(&param, 0, sizeof(param));
  if ((pthread_getschedparam(pthread_self(), &policy, &param) == 0) && (policy == SCHED_OTHER))
  {
    param.sched_priority = 0;
    if (pthread_setschedparam(pthread_self(), 3 /* SCHED_BATCH */, &param) == 0)
    {
      CHECK(HOST(thread_create_detached)(0U, detached_entry, &s_detached_runs, host_priority(),
                                         "batch"));
      CHECK(detached_wait(1U));
      t = HOST(thread_create_heap)(0U, seeing_entry, &seen, host_priority(), "batch");
      CHECK(t != NULL);
      if (t != NULL)
      {
        CHECK(HOST(thread_join)(t));
        CHECK(HOST(thread_delete_heap)(t));
        CHECK(seen.runs == 1);
      }
      param.sched_priority = 0;
      CHECK(pthread_setschedparam(pthread_self(), SCHED_OTHER, &param) == 0);
    }
    else
    {
      printf("  (SCHED_BATCH refused here: skipped)\n");
    }
  }
}
#endif

static void test_R29_detached_threads(void)
{
  uint32_t i;
  uint32_t made = 0U;

  printf("R29 threads nobody joins\n");
  s_detached_done = HOST(semaphore_create_heap)(DETACHED, 0U);
  CHECK(s_detached_done != NULL);
  if (s_detached_done == NULL)
  {
    return;
  }
  for (i = 0U; i < DETACHED; i++)
  {
    if (HOST(thread_create_detached)(0U, detached_entry, &s_detached_runs, host_priority(),
                                     "detached"))
    {
      made++;
    }
  }
  CHECK(made == DETACHED);
  CHECK(detached_wait(made));
  CHECK(HOST(thread_create_detached)(256U * 1024U, detached_entry, &s_detached_runs,
                                     host_priority(), "sized"));
  CHECK(detached_wait(1U));
  CHECK(!HOST(thread_create_detached)(0U, NULL, NULL, host_priority(), "none"));
  CHECK(!HOST(thread_create_detached)(0U, detached_entry, &s_detached_runs,
                                      host_bad_priority(), "bad"));
#if defined(__linux__)
  sched_batch_r29();
#endif
  test_lock();
  CHECK(s_detached_bad == 0);
  CHECK(s_detached_runs >= (int)DETACHED + 1);
  test_unlock();
  host_sleep_ms(20U); /* the last threads return from their give */
  CHECK(HOST(semaphore_delete_heap)(s_detached_done));
}

/* ------------------------------------------------------------------------------------- */
/*  R30: calloc and free                                                                  */
/* ------------------------------------------------------------------------------------- */

/* Whether @p bytes bytes at @p p are all 0. */
static bool all_zero(const uint8_t *p, size_t bytes)
{
  size_t i;
  bool zero = true;

  for (i = 0U; (i < bytes) && zero; i++)
  {
    zero = (p[i] == 0U);
  }

  return zero;
}

static void test_R30_calloc(void)
{
  int round;
  uint8_t *p;

  printf("R30 calloc and free\n");
  for (round = 0; round < 3; round++) /* later rounds likely get memory used before */
  {
    p = (uint8_t *)HOST(calloc)(100U, 40U);
    CHECK(p != NULL);
    if (p != NULL)
    {
      CHECK(all_zero(p, 4000U));
      (void)memset(p, 0xA5, 4000U);
      HOST(free)(p);
    }
  }
  CHECK(HOST(calloc)(0U, 8U) == NULL);
  CHECK(HOST(calloc)(8U, 0U) == NULL);
  CHECK(HOST(calloc)(0x10000U, 0x10000U) == NULL);       /* 2^32: above 32 bits */
  CHECK(HOST(calloc)(0xFFFFFFFFU, 0xFFFFFFFFU) == NULL); /* (2^32 - 1)^2 */
  HOST(free)(NULL);
}

/* ------------------------------------------------------------------------------------- */
/*  R31: sleep                                                                            */
/* ------------------------------------------------------------------------------------- */

static void test_R31_sleep(void)
{
  uint64_t t0;
  uint64_t took;

  printf("R31 sleep\n");
  t0 = HOST(time_ms64)();
  HOST(sleep_ms)(0U);
  took = HOST(time_ms64)() - t0;
  CHECK(took < 50U); /* no wait (a generous bound for a busy machine) */
  t0 = HOST(time_ms64)();
  HOST(sleep_ms)(50U);
  took = HOST(time_ms64)() - t0;
  CHECK(took >= 50U);
  CHECK(took < 1000U);
  printf("  sleep_ms(50) took %lu ms\n", (unsigned long)took);
}

/* ------------------------------------------------------------------------------------- */
/*  R32: Win32's waits on the performance counter, and its stacks                         */
/* ------------------------------------------------------------------------------------- */

#if defined(_WIN32)
/* The performance counter in microseconds, rounded down as the adapter's own clock is, so a
 * wait's length taken on it is never shorter than the adapter's. */
static uint64_t qpc_floor_us(void)
{
  LARGE_INTEGER counter;
  LARGE_INTEGER frequency;
  uint64_t c;
  uint64_t f;

  (void)QueryPerformanceCounter(&counter);
  (void)QueryPerformanceFrequency(&frequency);
  c = (uint64_t)counter.QuadPart;
  f = (uint64_t)frequency.QuadPart;
  return ((c / f) * 1000000U) + (((c % f) * 1000000U) / f);
}

/* The memory the process has committed (its private bytes). */
static uint64_t private_usage(void)
{
  PROCESS_MEMORY_COUNTERS_EX counters;
  uint64_t bytes = 0U;

  (void)memset(&counters, 0, sizeof(counters));
  counters.cb = (DWORD)sizeof(counters);
  if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&counters,
                           (DWORD)sizeof(counters)) != FALSE)
  {
    bytes = (uint64_t)counters.PrivateUsage;
  }

  return bytes;
}

static HOST(semaphore_t) *s_stack_steps;

/* Runs until the main thread has measured: gives once started, waits at the gate, gives
 * again at its end. */
static void big_stack_entry(void *arg)
{
  (void)arg;
  (void)HOST(semaphore_give)(s_stack_steps);
  wait_at_gate();
  (void)HOST(semaphore_give)(s_stack_steps);
}

/* Uses 512 KiB of its stack (probed a page at a time), then gives. */
static void deep_stack_entry(void *arg)
{
  volatile uint8_t deep[512U * 1024U];
  size_t i;

  (void)arg;
  for (i = 0U; i < sizeof(deep); i += 4096U)
  {
    deep[i] = (uint8_t)(i >> 12);
  }
  deep[sizeof(deep) - 1U] = 1U;
  (void)HOST(semaphore_give)(s_stack_steps);
}

/* The committed memory while a thread with a 64 MiB stack runs, above what it was before. */
static uint64_t big_stack_growth(bool detached)
{
  uint64_t before = private_usage();
  uint64_t during = before;
  HOST(thread_t) *t = NULL;
  bool started;

  if (detached)
  {
    started = HOST(thread_create_detached)(64U * 1024U * 1024U, big_stack_entry, NULL,
                                           host_priority(), "big");
  }
  else
  {
    t = HOST(thread_create_heap)(64U * 1024U * 1024U, big_stack_entry, NULL, host_priority(),
                                 "big");
    started = (t != NULL);
  }
  CHECK(started);
  if (started)
  {
    CHECK(HOST(semaphore_take)(s_stack_steps, 5000U));
    during = private_usage();
    test_wake_give(s_gate);
    CHECK(HOST(semaphore_take)(s_stack_steps, 5000U));
    if (t != NULL)
    {
      CHECK(HOST(thread_join)(t));
      CHECK(HOST(thread_delete_heap)(t));
    }
  }

  return (during > before) ? (during - before) : 0U;
}

static void test_R32_win32(void)
{
  HOST(semaphore_t) *sem = HOST(semaphore_create_heap)(1U, 0U);
  HOST(queue_t) *queue = HOST(queue_create_heap)(4U, 1U);
  HOST(event_flags_t) *flags = HOST(event_flags_create_heap)();
  uint32_t ms;
  uint32_t item = 0U;
  uint64_t t0;
  uint64_t took;
  uint64_t shortest = UINT64_MAX; /* the least of took - ms * 1000, in µs */
  int early = 0;
  int kind;
  uint64_t growth;

  printf("R32 Win32: waits never early on the performance counter; stacks reserved\n");
  CHECK((sem != NULL) && (queue != NULL) && (flags != NULL));
  for (ms = 1U; (ms <= 40U) && (sem != NULL) && (queue != NULL) && (flags != NULL); ms += 3U)
  {
    for (kind = 0; kind < 4; kind++)
    {
      t0 = qpc_floor_us();
      if (kind == 0)
      {
        CHECK(!HOST(semaphore_take)(sem, ms));
      }
      else if (kind == 1)
      {
        CHECK(!HOST(queue_receive)(queue, &item, ms));
      }
      else if (kind == 2)
      {
        CHECK(!HOST(event_flags_wait)(flags, 0x1U, RTOSAL_FLAGS_ANY, ms, NULL));
      }
      else
      {
        HOST(sleep_ms)(ms);
      }
      took = qpc_floor_us() - t0;
      if (took < ((uint64_t)ms * 1000U))
      {
        early++;
      }
      else if ((took - ((uint64_t)ms * 1000U)) < shortest)
      {
        shortest = took - ((uint64_t)ms * 1000U);
      }
      else
      {
        /* late, as allowed */
      }
    }
  }
  CHECK(early == 0);
  printf("  %d early; the closest ended %lu us after its time\n", early,
         (unsigned long)shortest);
  CHECK(HOST(semaphore_delete_heap)(sem));
  CHECK(HOST(queue_delete_heap)(queue));
  CHECK(HOST(event_flags_delete_heap)(flags));

  s_stack_steps = HOST(semaphore_create_heap)(2U, 0U);
  CHECK(s_stack_steps != NULL);
  if (s_stack_steps != NULL)
  {
    growth = big_stack_growth(true);
    printf("  a 64 MiB detached thread's stack committed %lu KiB\n",
           (unsigned long)(growth / 1024U));
    CHECK(growth < (16U * 1024U * 1024U));
    growth = big_stack_growth(false);
    printf("  a 64 MiB heap thread's stack committed %lu KiB\n", (unsigned long)(growth / 1024U));
    CHECK(growth < (16U * 1024U * 1024U));
    CHECK(HOST(thread_create_detached)(16U * 1024U, deep_stack_entry, NULL, host_priority(),
                                       "deep"));
    CHECK(HOST(semaphore_take)(s_stack_steps, 5000U));
    host_sleep_ms(20U); /* the thread returns from its give */
    CHECK(HOST(semaphore_delete_heap)(s_stack_steps));
  }
}
#endif

/* ------------------------------------------------------------------------------------- */
/*  R33: a contended mutex stays fast                                                     */
/* ------------------------------------------------------------------------------------- */

#define CONTENDERS 8
#define CONTENDED_LOCKS 50000L

static HOST(recursive_mutex_t) *s_contended;
static long s_contended_sum; /* under s_contended */

static void contender(void)
{
  long i;

  for (i = 0; i < CONTENDED_LOCKS; i++)
  {
    (void)HOST(recursive_lock)(s_contended, true);
    s_contended_sum++;
    (void)HOST(recursive_lock)(s_contended, false);
  }
}

/* 0.6.0's POSIX mutex, built on a condition variable, took about 10 s here (each unlock woke a
 * waiter that mostly found the mutex taken again); a native one takes tens of ms. */
static void test_R33_contention(void)
{
  test_thread_t t[CONTENDERS];
  int started = 0;
  int i;
  uint64_t t0;
  uint64_t took;

  printf("R33 a contended mutex stays fast\n");
  s_contended = HOST(recursive_mutex_create_heap)();
  CHECK(s_contended != NULL);
  if (s_contended == NULL)
  {
    return;
  }
  s_contended_sum = 0;
  t0 = host_us();
  for (i = 0; i < CONTENDERS; i++)
  {
    t[i].fn = contender;
    if (thread_start(&t[i]))
    {
      started++;
    }
  }
  CHECK(started == CONTENDERS);
  for (i = 0; i < started; i++)
  {
    thread_join(&t[i]);
  }
  took = host_us() - t0;
  CHECK(s_contended_sum == (long)started * CONTENDED_LOCKS);
  CHECK(took < 5000000U); /* a generous bound: the old mutex needed twice that */
  printf("  %d threads x %ld locks and unlocks: %lu ms\n", started, CONTENDED_LOCKS,
         (unsigned long)(took / 1000U));
  CHECK(HOST(recursive_mutex_delete_heap)(s_contended));
}

/* ------------------------------------------------------------------------------------- */
/*  R34: timed locks wake when the mutex is freed                                         */
/* ------------------------------------------------------------------------------------- */

#define MIXED_ROUNDS 5000L

static HOST(mutex_t) *s_mixed;
static long s_mixed_sum;      /* under s_mixed */
static uint64_t s_timed_took; /* the waiter's time, read after the join */

/* Waits up to 10 s for s_mixed, which the main thread frees after about 100 ms. */
static void timed_waiter(void)
{
  uint64_t t0 = host_us();

  TCHECK(HOST(mutex_lock)(s_mixed, 10000U));
  s_timed_took = host_us() - t0;
  TCHECK(HOST(mutex_unlock)(s_mixed));
}

/* Locks with a timeout far longer than the others hold the mutex: every lock must succeed. */
static void timed_contender(void)
{
  long i;
  long failed = 0;

  for (i = 0; i < MIXED_ROUNDS; i++)
  {
    if (HOST(mutex_lock)(s_mixed, 30000U))
    {
      s_mixed_sum++;
      (void)HOST(mutex_unlock)(s_mixed);
    }
    else
    {
      failed++;
    }
  }
  TCHECK(failed == 0);
}

/* Locks through the lock hook, which waits forever. */
static void forever_contender(void)
{
  long i;

  for (i = 0; i < MIXED_ROUNDS; i++)
  {
    (void)HOST(lock)(s_mixed, true);
    s_mixed_sum++;
    (void)HOST(lock)(s_mixed, false);
  }
}

/* Where the system has no timed lock (Win32, macOS), a timed waiter sleeps until an unlock
 * wakes it: a missed wake-up would show as a lock that takes its whole timeout. */
static void test_R34_timed_wake(void)
{
  test_thread_t waiter = {timed_waiter, 0};
  test_thread_t t[CONTENDERS];
  int started = 0;
  int i;
  uint64_t t0;
  uint64_t took;

  printf("R34 timed locks wake when the mutex is freed\n");
  s_mixed = HOST(mutex_create_heap)();
  CHECK(s_mixed != NULL);
  if (s_mixed == NULL)
  {
    return;
  }
  CHECK(HOST(mutex_lock)(s_mixed, RTOSAL_NO_WAIT));
  s_timed_took = 0U;
  CHECK(thread_start(&waiter));
  host_sleep_ms(100U); /* the waiter sleeps in its timed lock */
  CHECK(HOST(mutex_unlock)(s_mixed));
  thread_join(&waiter);
  collect_thread_checks();
  printf("  a 10 s timed lock, freed after about 100 ms: locked after %lu ms\n",
         (unsigned long)(s_timed_took / 1000U));
  CHECK(s_timed_took < 5000000U); /* woken by the unlock, not by its deadline */

  s_mixed_sum = 0;
  t0 = host_us();
  for (i = 0; i < CONTENDERS; i++)
  {
    t[i].fn = ((i % 2) == 0) ? timed_contender : forever_contender;
    if (thread_start(&t[i]))
    {
      started++;
    }
  }
  CHECK(started == CONTENDERS);
  for (i = 0; i < started; i++)
  {
    thread_join(&t[i]);
  }
  took = host_us() - t0;
  collect_thread_checks();
  CHECK(s_mixed_sum == (long)started * MIXED_ROUNDS);
  CHECK(took < 20000000U); /* a missed wake-up would hold a timed lock for its 30 s */
  printf("  %d threads, half with timed locks, x %ld locks: %lu ms\n", started, MIXED_ROUNDS,
         (unsigned long)(took / 1000U));
  CHECK(HOST(mutex_delete_heap)(s_mixed));
}

/* ------------------------------------------------------------------------------------- */
/*  R35: a short hold doesn't swallow a timed waiter's wake-up                            */
/* ------------------------------------------------------------------------------------- */

#define POKE_ROUNDS 30

static HOST(mutex_t) *s_poked;
static uint64_t s_poke_until; /* set before the round's threads start */
static uint64_t s_hold_until;
static uint64_t s_poked_took; /* the waiter's time, read after the join */
static int s_poke_deleted;    /* deletes that went through, read after the join */

/* Waits up to 2 s for s_poked, then holds it until the poker has stopped. */
static void poked_waiter(void)
{
  uint64_t t0;

  adapter_wake(); /* tell the main thread it is about to wait */
  t0 = host_us();
  TCHECK(HOST(mutex_lock)(s_poked, 2000U));
  s_poked_took = host_us() - t0;
  while (host_us() < s_hold_until)
  {
    host_sleep_ms(1U);
  }
  TCHECK(HOST(mutex_unlock)(s_poked));
}

/* Calls that must fail and change nothing, while the mutex is held or waited on. */
static void poker(void)
{
  int deleted = 0;

  while (host_us() < s_poke_until)
  {
    (void)HOST(mutex_unlock)(s_poked); /* not the owner */
    if (HOST(mutex_delete_static)(s_poked))
    {
      deleted++;
    }
  }
  s_poke_deleted = deleted;
}

/* An unlock by a thread that doesn't hold the mutex (on POSIX threads) and a delete that is
 * refused take the system's lock for a moment. Where a timed waiter sleeps on a condition
 * variable, such a moment may come just as the waiter tries the lock after its wake-up: the
 * call must then wake it again, or it sleeps to its timeout with the mutex free. */
static void test_R35_short_holds(void)
{
  HOST(mutex_t) storage;
  test_thread_t waiter = {poked_waiter, 0};
  test_thread_t pokes = {poker, 0};
  uint64_t worst = 0U;
  uint64_t t0;
  int deleted = 0;
  int round;

  printf("R35 a short hold doesn't swallow a timed waiter's wake-up\n");
  s_poked = HOST(mutex_create_static)(&storage);
  CHECK(s_poked == &storage);
  for (round = 0; (round < POKE_ROUNDS) && (s_poked != NULL); round++)
  {
    CHECK(HOST(mutex_lock)(s_poked, RTOSAL_WAIT_FOREVER));
    t0 = host_us();
    s_poke_until = t0 + 60000U;
    s_hold_until = t0 + 80000U;
    s_poked_took = 0U;
    s_poke_deleted = 0;
    CHECK(thread_start(&waiter));
    CHECK(adapter_wait(5000U)); /* the waiter is about to lock */
    CHECK(thread_start(&pokes));
    host_sleep_ms(20U); /* the waiter sleeps in its timed lock */
    CHECK(HOST(mutex_unlock)(s_poked));
    thread_join(&waiter);
    thread_join(&pokes);
    if (s_poked_took > worst)
    {
      worst = s_poked_took;
    }
    deleted += s_poke_deleted;
  }
  collect_thread_checks();
  printf("  %d rounds: the slowest timed lock took %lu ms\n", POKE_ROUNDS,
         (unsigned long)(worst / 1000U));
  CHECK(worst < 1000000U); /* a swallowed wake-up holds it to its 2 s timeout */
  CHECK(deleted == 0);
  CHECK(HOST(mutex_delete_static)(&storage));
}

/* ------------------------------------------------------------------------------------- */
/*  R36: the last user may end the mutex as soon as it has it                             */
/* ------------------------------------------------------------------------------------- */

#define LAST_USER_ROUNDS 1000

static HOST(mutex_t) *s_last;    /* this round's mutex, alone in s_last_page */
static void *s_last_page;
static uintptr_t s_last_cpu;     /* the processor both threads run on; 0 for none */
static bool s_last_timed;        /* this round the last user locks with a timeout */
static test_wake_t s_last_ready; /* the last user runs where and as it should */
static test_wake_t s_last_go;    /* the first user holds the mutex */
static int s_last_unplaced;      /* threads that couldn't take their processor or priority */
static int s_last_broken;        /* rounds a thread gave up on: no more rounds after one */

#if defined(_WIN32)
/* A page of its own, open (read and write) or closed (any touch faults). */
static void *page_new(void)
{
  return VirtualAlloc(NULL, sizeof(HOST(mutex_t)), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}

static bool page_open(void *page, bool open)
{
  DWORD was = 0U;

  return VirtualProtect(page, sizeof(HOST(mutex_t)), open ? PAGE_READWRITE : PAGE_NOACCESS,
                        &was) != FALSE;
}

static void page_free(void *page)
{
  (void)VirtualFree(page, 0U, MEM_RELEASE);
}

/* The processor the caller runs on now, if the process may use it (so two tests run side by
 * side seldom pick the same one), else the lowest it may use; as an affinity mask. */
static uintptr_t one_cpu(void)
{
  DWORD_PTR process = 0U;
  DWORD_PTR system = 0U;
  DWORD here = GetCurrentProcessorNumber();
  uintptr_t cpu = 0U;

  if (GetProcessAffinityMask(GetCurrentProcess(), &process, &system) != FALSE)
  {
    cpu = (uintptr_t)(process & (~process + 1U)); /* its lowest bit */
    if ((here < (sizeof(DWORD_PTR) * 8U)) && ((process & ((DWORD_PTR)1U << here)) != 0U))
    {
      cpu = (uintptr_t)((DWORD_PTR)1U << here);
    }
  }
  return cpu;
}

/* Run the caller on @p cpu only, above normal priority or at it, without the system's
 * temporary boosts: true if all of it took. Normal, not lower, for the one below, so that
 * other work on that processor shares it instead of starving it. */
static bool run_on_cpu(uintptr_t cpu, bool above)
{
  HANDLE self = GetCurrentThread();

  return (cpu != 0U) && (SetThreadAffinityMask(self, (DWORD_PTR)cpu) != 0U) &&
         (SetThreadPriorityBoost(self, TRUE) != FALSE) &&
         (SetThreadPriority(self, above ? THREAD_PRIORITY_HIGHEST : THREAD_PRIORITY_NORMAL) !=
          FALSE);
}
#else
static size_t page_bytes(void)
{
  long bytes = sysconf(_SC_PAGESIZE);

  return (bytes > 0) ? (size_t)bytes : 4096U;
}

/* A page of its own, open (read and write) or closed (any touch faults). */
static void *page_new(void)
{
  void *page = NULL;

  return (posix_memalign(&page, page_bytes(), page_bytes()) == 0) ? page : NULL;
}

static bool page_open(void *page, bool open)
{
  return mprotect(page, page_bytes(), open ? (PROT_READ | PROT_WRITE) : PROT_NONE) == 0;
}

static void page_free(void *page)
{
  (void)page_open(page, true);
  free(page);
}

#if defined(__linux__)
/* The processor the caller runs on now, if the process may use it (so two tests run side by
 * side seldom pick the same one), else the lowest it may use; plus 1. */
static uintptr_t one_cpu(void)
{
  cpu_set_t set;
  int here = sched_getcpu();
  size_t cpu;
  uintptr_t found = 0U;

  CPU_ZERO(&set);
  if (sched_getaffinity(0, sizeof(set), &set) == 0)
  {
    if ((here >= 0) && ((size_t)here < (size_t)CPU_SETSIZE) && CPU_ISSET((size_t)here, &set))
    {
      found = (uintptr_t)here + 1U;
    }
    for (cpu = 0U; (cpu < (size_t)CPU_SETSIZE) && (found == 0U); cpu++)
    {
      if (CPU_ISSET(cpu, &set))
      {
        found = (uintptr_t)cpu + 1U;
      }
    }
  }
  return found;
}

/* Run the caller on @p cpu only; below normal as SCHED_IDLE, which a thread of any other
 * policy that wakes on that processor preempts at once. True if all of it took. */
static bool run_on_cpu(uintptr_t cpu, bool above)
{
  cpu_set_t set;
  struct sched_param param;
  bool done = false;

  if (cpu != 0U)
  {
    CPU_ZERO(&set);
    CPU_SET((size_t)(cpu - 1U), &set);
    (void)memset(&param, 0, sizeof(param));
    done = (sched_setaffinity(0, sizeof(set), &set) == 0) &&
           (above || (pthread_setschedparam(pthread_self(), SCHED_IDLE, &param) == 0));
  }
  return done;
}
#else
/* Elsewhere (macOS) the threads run where the system puts them. */
static uintptr_t one_cpu(void)
{
  return 0U;
}

static bool run_on_cpu(uintptr_t cpu, bool above)
{
  (void)cpu;
  (void)above;
  return false;
}
#endif
#endif

static void last_count(int *count)
{
  test_lock();
  (*count)++;
  test_unlock();
}

/* Locks the mutex, lets the last user wait for it, then unlocks it. */
static void first_user(void)
{
  bool ready;
  bool locked = false;

  if (!run_on_cpu(s_last_cpu, false))
  {
    last_count(&s_last_unplaced);
  }
  ready = test_wake_wait(s_last_ready, 5000U);
  TCHECK(ready);
  if (ready)
  {
    locked = HOST(mutex_lock)(s_last, RTOSAL_NO_WAIT);
    TCHECK(locked);
  }
  if (locked)
  {
    test_wake_give(s_last_go);          /* placed: the last user runs now, until it waits */
    TCHECK(HOST(mutex_unlock)(s_last)); /* and again from the release, before this returns */
  }
  else
  {
    last_count(&s_last_broken); /* no go: the last user gives up too */
  }
}

/* Waits for the mutex; then, its last user, unlocks it, ends it and closes its page. Without
 * the go it leaves the mutex alone: the first user may not hold it yet. */
static void last_user(void)
{
  bool go;

  if (!run_on_cpu(s_last_cpu, true))
  {
    last_count(&s_last_unplaced);
  }
  test_wake_give(s_last_ready);
  go = test_wake_wait(s_last_go, 5000U);
  TCHECK(go);
  if (go)
  {
    TCHECK(HOST(mutex_lock)(s_last, s_last_timed ? 10000U : RTOSAL_WAIT_FOREVER));
    TCHECK(HOST(mutex_unlock)(s_last));
    TCHECK(HOST(mutex_delete_static)(s_last));
    TCHECK(page_open(s_last_page, false)); /* from here, a touch of the mutex faults */
  }
  else
  {
    last_count(&s_last_broken);
  }
}

/* POSIX: a mutex "can be destroyed immediately after it is unlocked" (pthread_mutex_destroy()'s
 * rationale). So a thread may end and free the mutex as soon as it has locked and unlocked it,
 * even while the thread that unlocked it before is still in its unlock call, and no call may
 * touch the mutex once it has let it go; here such a touch crashes. Placed on one processor,
 * the waiter runs the moment the release wakes it, so a touch after the release crashes in
 * the first round. */
static void test_R36_last_user(void)
{
  test_thread_t first = {first_user, 0};
  test_thread_t last = {last_user, 0};
  bool started = true;
  int round;

  printf("R36 the last user may end the mutex as soon as it has it\n");
  s_last_page = page_new();
  s_last_ready = test_wake_new();
  s_last_go = test_wake_new();
  s_last_cpu = one_cpu();
  s_last_unplaced = 0;
  s_last_broken = 0;
  CHECK((s_last_page != NULL) && (s_last_ready != NULL) && (s_last_go != NULL));
  for (round = 0; (round < LAST_USER_ROUNDS) && started && (s_last_broken == 0) &&
                  (s_last_page != NULL) && (s_last_ready != NULL) && (s_last_go != NULL);
       round++)
  {
    CHECK(page_open(s_last_page, true));
    s_last = HOST(mutex_create_static)((HOST(mutex_t) *)s_last_page);
    CHECK(s_last != NULL);
    s_last_timed = ((round % 2) != 0);
    started = thread_start(&first);
    if (started)
    {
      started = thread_start(&last);
      if (!started)
      {
        test_wake_give(s_last_ready); /* the first user goes on alone */
      }
      thread_join(&first);
    }
    if (started)
    {
      thread_join(&last);
    }
    CHECK(started);
  }
  collect_thread_checks();
  printf("  %d rounds, %s\n", round,
         (s_last_unplaced == 0) ? "both threads on one processor, the waiter above"
                                : "the threads where the system put them");
  if (s_last_page != NULL)
  {
    page_free(s_last_page);
  }
  CHECK((s_last_ready == NULL) || test_wake_free(s_last_ready));
  CHECK((s_last_go == NULL) || test_wake_free(s_last_go));
}

int main(void)
{
  HOST(recursive_mutex_t) recursive_storage;
  void *heap_lock;

  (void)setvbuf(stdout, NULL, _IONBF, 0U); /* a crash still shows the test it reached */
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
  test_R21_time();
  test_R22_event_flags();
  test_R23_event_flags_threads();
  test_R24_timers();
  test_R25_timer_changes();
  test_R26_thread_flags();
  test_R27_pools();
  test_R28_wake_as_timer_callback();
  test_R29_detached_threads();
  test_R30_calloc();
  test_R31_sleep();
#if defined(_WIN32)
  test_R32_win32();
#endif
  test_R33_contention();
  test_R34_timed_wake();
  test_R35_short_holds();
  test_R36_last_user();
  CHECK(test_wake_free(s_gate));
  collect_thread_checks();
  printf("%d checks, %d failures\n", s_checks, s_failures);
  return (s_failures == 0) ? 0 : 1;
}
