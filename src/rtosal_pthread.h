/**
 * @file rtosal_pthread.h
 * @brief OpenRTOSAL with POSIX threads (Linux, macOS): the lock, wake and wait, mutexes,
 *        semaphores, queues, threads (also detached), time, sleep, event and thread flags,
 *        timers, memory pools, calloc and free, on pthread mutexes and condition variables.
 *
 * Build: link rtosal_pthread (CMake), or add rtosal_pthread.c, src/ and the threads library;
 * a strict C99 file that includes this header defines _POSIX_C_SOURCE 200809L first.
 * Details: docs/posix.md; shared rules: the topic docs (README.md lists them).
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_PTHREAD_H
#define RTOSAL_PTHREAD_H

#include <pthread.h>
#include <stddef.h>
#include "rtosal.h"

/** Gates (docs/posix.md): every feature is declared on POSIX. A host has no interrupts, so no
 *  _from_isr function is declared and the _FROM_ISR gates are 0. */
#define RTOSAL_PTHREAD_HAS_TIME_MS 1
#define RTOSAL_PTHREAD_HAS_TIME_MS64 1
#define RTOSAL_PTHREAD_HAS_TIME_MS_FROM_ISR 0
#define RTOSAL_PTHREAD_HAS_EVENT_FLAGS 1
#define RTOSAL_PTHREAD_HAS_EVENT_FLAGS_STATIC 1
#define RTOSAL_PTHREAD_HAS_EVENT_FLAGS_HEAP 1
#define RTOSAL_PTHREAD_HAS_EVENT_FLAGS_FROM_ISR 0
#define RTOSAL_PTHREAD_HAS_TIMER 1
#define RTOSAL_PTHREAD_HAS_TIMER_STATIC 1
#define RTOSAL_PTHREAD_HAS_TIMER_HEAP 1
#define RTOSAL_PTHREAD_HAS_THREAD_FLAGS 1
#define RTOSAL_PTHREAD_HAS_THREAD_FLAGS_SELF 1
#define RTOSAL_PTHREAD_HAS_THREAD_FLAGS_FROM_ISR 0
#define RTOSAL_PTHREAD_HAS_POOL 1
#define RTOSAL_PTHREAD_HAS_POOL_STATIC 1
#define RTOSAL_PTHREAD_HAS_POOL_HEAP 1
#define RTOSAL_PTHREAD_HAS_POOL_FROM_ISR 0
#define RTOSAL_PTHREAD_HAS_THREAD_DETACHED 1
#define RTOSAL_PTHREAD_HAS_CALLOC 1
#define RTOSAL_PTHREAD_HAS_SLEEP 1
/** No scheduler to start on a host: no scheduler function is declared. */
#define RTOSAL_PTHREAD_HAS_SCHEDULER 0

/** The usable event-flag bits: all 32. */
#define RTOSAL_PTHREAD_EVENT_FLAGS_BITS 0xFFFFFFFFU

/** The usable thread-flag bits: all 32. */
#define RTOSAL_PTHREAD_THREAD_FLAGS_BITS 0xFFFFFFFFU

/** 1 where the mutex's timed lock is pthread_mutex_clocklock() on CLOCK_MONOTONIC (glibc 2.30
 *  and later), else 0: a condition variable. Define it 0 for the whole build to force that. */
#if !defined(RTOSAL_PTHREAD_MUTEX_CLOCKLOCK)
#if defined(__GLIBC__) && !defined(__APPLE__) &&                                             \
    ((__GLIBC__ > 2) || ((__GLIBC__ == 2) && (__GLIBC_MINOR__ >= 30)))
#define RTOSAL_PTHREAD_MUTEX_CLOCKLOCK 1
#else
#define RTOSAL_PTHREAD_MUTEX_CLOCKLOCK 0
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Storage for a mutex: a native recursive pthread mutex and OpenRTOSAL's count of its
 *  locks; only its helpers set it up. */
typedef struct
{
  uint32_t magic;        /* first: the check that this is a live mutex */
  pthread_mutex_t lock;  /* the mutex itself: native, recursive */
  pthread_mutex_t gate;  /* guards the counts of waiters (held only briefly); without
                            clocklock, also held by the unlock that frees the mutex while it
                            releases lock */
#if !RTOSAL_PTHREAD_MUTEX_CLOCKLOCK
  pthread_cond_t freed;  /* wakes a timed waiter when the mutex becomes free */
  uint32_t timed;        /* under gate: of the waiters, those in a timed wait */
#endif
  uint32_t depth;        /* under lock: the owner's locks, 0 when free */
  uint32_t waiters;      /* under gate: threads waiting for lock */
  bool recursive;
} rtosal_pthread_mutex_t;

/** Storage for a recursive mutex: the same type, made by the recursive helpers. */
typedef rtosal_pthread_mutex_t rtosal_pthread_recursive_mutex_t;

/** What the waiting thread waits on: a wake sets pending and signals. */
typedef struct
{
  pthread_mutex_t mutex;
  pthread_cond_t cond;
  bool pending;
} rtosal_pthread_wake_t;

/** Storage for a semaphore: OpenRTOSAL's own; only its helpers set it up. */
typedef struct
{
  uint32_t magic;
  pthread_mutex_t lock;
  pthread_cond_t cond;   /* signalled when count goes up */
  uint32_t count;
  uint32_t max;
  uint32_t waiters;
} rtosal_pthread_semaphore_t;

/** Storage for a queue's control block: OpenRTOSAL's own ring; only its helpers set it up. */
typedef struct
{
  uint32_t magic;
  pthread_mutex_t lock;
  pthread_cond_t not_empty;
  pthread_cond_t not_full;
  unsigned char *buffer; /* length items of item_size bytes */
  uint32_t item_size;
  uint32_t length;
  uint32_t head;         /* the oldest item */
  uint32_t count;
  uint32_t waiters;
} rtosal_pthread_queue_t;

/** The queue wake's argument: the queue, and the item each wake sends. */
typedef struct
{
  rtosal_pthread_queue_t *queue;
  const void *item;
} rtosal_pthread_queue_wake_t;

/** A thread's record (the handle), with the thread's flags. */
typedef struct
{
  pthread_t id;          /* under lock: stored by the thread and by its creator */
  rtosal_thread_fn_t entry;
  void *arg;
  bool ended;            /* under lock: the entry has returned */
  pthread_mutex_t lock;
  pthread_cond_t cond;   /* broadcast when ended, and when flags are set while it waits */
  uint32_t flags;        /* under lock: the thread flags */
  uint32_t flag_waiters; /* under lock: 1 while the thread waits for its flags */
} rtosal_pthread_thread_t;

/** Storage for event flags: OpenRTOSAL's own; only its helpers set them up. */
typedef struct
{
  uint32_t magic;
  pthread_mutex_t lock;
  pthread_cond_t cond;   /* broadcast when bits are set */
  uint32_t bits;
  uint32_t waiters;
} rtosal_pthread_event_flags_t;

/** Storage for a timer: OpenRTOSAL's own, with a thread of its own that calls fn; only its
 *  helpers set it up. */
typedef struct
{
  uint32_t magic;
  pthread_mutex_t lock;   /* guards the fields below */
  pthread_cond_t cond;    /* broadcast on each change of state and after each call */
  pthread_t thread;       /* the timer's thread */
  rtosal_timer_fn_t fn;
  void *arg;
  uint32_t period;        /* ms */
  bool periodic;
  uint32_t state;         /* stopped, running, or deleted */
  bool in_callback;       /* fn is running */
  uint32_t generation;    /* one more on each start, stop and set_period */
  uint64_t next_deadline; /* the next call, on rtosal_pthread_time_ms64()'s clock */
  uint32_t waiters;       /* threads in stop, waiting for a call to end */
} rtosal_pthread_timer_t;

/** A word of a pool's buffer: its alignment is every block's. */
typedef union
{
  uint64_t u64;
  void *ptr;
} rtosal_pthread_pool_word_t;

/** Only for RTOSAL_PTHREAD_POOL_ALIGN: a word after a char. */
typedef struct
{
  char c;
  rtosal_pthread_pool_word_t w;
} rtosal_pthread_pool_align_t;

/** Every block's alignment: that of rtosal_pthread_pool_word_t (8; 4 on ABIs such as i386). */
#define RTOSAL_PTHREAD_POOL_ALIGN ((uint32_t)offsetof(rtosal_pthread_pool_align_t, w))

/** A block's place in a pool: @p block_size rounded up to RTOSAL_PTHREAD_POOL_ALIGN, at
 *  least a pointer (a free block holds the next). */
#define RTOSAL_PTHREAD_POOL_STRIDE(block_size)                                               \
  (((((uint64_t)(block_size) < (uint64_t)sizeof(void *)) ? (uint64_t)sizeof(void *)          \
                                                          : (uint64_t)(block_size)) +        \
    RTOSAL_PTHREAD_POOL_ALIGN - 1U) / RTOSAL_PTHREAD_POOL_ALIGN * RTOSAL_PTHREAD_POOL_ALIGN)

/** The length, in rtosal_pthread_pool_word_t, of a static pool's buffer for @p count blocks of
 *  @p block_size bytes. */
#define RTOSAL_PTHREAD_POOL_WORDS(block_size, count)                                         \
  ((uint32_t)(((RTOSAL_PTHREAD_POOL_STRIDE(block_size) * (uint64_t)(count)) +                \
               sizeof(rtosal_pthread_pool_word_t) - 1U) / sizeof(rtosal_pthread_pool_word_t)))

/** Storage for a memory pool: OpenRTOSAL's own free list; only its helpers set it up. */
typedef struct
{
  uint32_t magic;
  pthread_mutex_t lock;
  pthread_cond_t cond;    /* signalled when a block is freed */
  void *free_list;        /* the first free block; each free block holds the next */
  unsigned char *buffer;  /* count blocks, block_size bytes apart */
  uint32_t block_size;    /* the stride: RTOSAL_PTHREAD_POOL_STRIDE() */
  uint32_t count;
  uint32_t free_count;
  uint32_t waiters;
} rtosal_pthread_pool_t;

/* Every function below may be called from any thread, never from a signal handler; the timer
 * functions not from a timer callback either (docs/posix.md). */

/* ---- The lock, the wake and the wait ------------------------------------------------- */

/** The lock (rtosal_lock_fn_t) on a mutex made by a helper: take locks it waiting forever,
 *  else unlocks it; false for NULL, a non-mutex, a relock of a plain mutex, a non-owner. */
bool rtosal_pthread_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p wake is the rtosal_pthread_wake_t * the waiting thread
 *  waits on. */
void rtosal_pthread_wake(void *wake);

/** Sleep until a wake or @p ms (at least 1): true when woken; false for NULL, when the time
 *  ran out, or on an error. */
bool rtosal_pthread_wait(rtosal_pthread_wake_t *wake, uint32_t ms);

/** The wake object in @p wake; NULL for NULL or on failure (what was set up is undone). */
rtosal_pthread_wake_t *rtosal_pthread_wake_create_static(rtosal_pthread_wake_t *wake);

/** End a wake object made by _wake_create_static(): true when both its parts ended. */
bool rtosal_pthread_wake_delete_static(rtosal_pthread_wake_t *wake);

/** The wake object from malloc(); NULL on failure. */
rtosal_pthread_wake_t *rtosal_pthread_wake_create_heap(void);

/** End a wake object made by _wake_create_heap() and free it, only once it ended. */
bool rtosal_pthread_wake_delete_heap(rtosal_pthread_wake_t *wake);

/* ---- Mutexes (MUTEXES.md) ------------------------------------------------------------ */

/** Lock @p mutex, waiting up to @p ms: true if locked; false if not in time, NULL, not a live
 *  mutex, a plain mutex its owner locks again, a recursive one at UINT32_MAX, or an error. */
bool rtosal_pthread_mutex_lock(rtosal_pthread_mutex_t *mutex, uint32_t ms);

/** Unlock @p mutex: true when done; false if the caller doesn't hold it, NULL, or not a live
 *  mutex. */
bool rtosal_pthread_mutex_unlock(rtosal_pthread_mutex_t *mutex);

/** A mutex in @p storage; NULL for NULL or on failure. */
rtosal_pthread_mutex_t *rtosal_pthread_mutex_create_static(rtosal_pthread_mutex_t *storage);

/** End a mutex made by _mutex_create_static(): true when it ended; false while it is held
 *  or waited on. */
bool rtosal_pthread_mutex_delete_static(rtosal_pthread_mutex_t *mutex);

/** A mutex from malloc(); NULL on failure. */
rtosal_pthread_mutex_t *rtosal_pthread_mutex_create_heap(void);

/** End a mutex made by _mutex_create_heap() and free it, only once it ended. */
bool rtosal_pthread_mutex_delete_heap(rtosal_pthread_mutex_t *mutex);

/** The recursive mutex's lock hook (rtosal_lock_fn_t), as rtosal_pthread_lock(). */
bool rtosal_pthread_recursive_lock(void *mutex, bool take);

/** As rtosal_pthread_mutex_lock(), counting the owner's locks. */
bool rtosal_pthread_recursive_mutex_lock(rtosal_pthread_recursive_mutex_t *mutex,
                                         uint32_t ms);

/** As rtosal_pthread_mutex_unlock(): one unlock for each lock. */
bool rtosal_pthread_recursive_mutex_unlock(rtosal_pthread_recursive_mutex_t *mutex);

/** A recursive mutex in @p storage; NULL for NULL or on failure. */
rtosal_pthread_recursive_mutex_t *rtosal_pthread_recursive_mutex_create_static(
    rtosal_pthread_recursive_mutex_t *storage);

/** End a recursive mutex made by _create_static(), as _mutex_delete_static(). */
bool rtosal_pthread_recursive_mutex_delete_static(rtosal_pthread_recursive_mutex_t *mutex);

/** A recursive mutex from malloc(); NULL on failure. */
rtosal_pthread_recursive_mutex_t *rtosal_pthread_recursive_mutex_create_heap(void);

/** End a recursive mutex made by _create_heap() and free it, only once it ended. */
bool rtosal_pthread_recursive_mutex_delete_heap(rtosal_pthread_recursive_mutex_t *mutex);

/* ---- Semaphores (SEMAPHORES.md) ------------------------------------------------------ */

/** A semaphore in @p storage counting from @p initial up to @p max; NULL for NULL storage,
 *  max 0, initial above max, or on failure. */
rtosal_pthread_semaphore_t *rtosal_pthread_semaphore_create_static(
    rtosal_pthread_semaphore_t *storage, uint32_t max, uint32_t initial);

/** End a semaphore made by _create_static(): true when it ended; false while a thread waits
 *  on it. */
bool rtosal_pthread_semaphore_delete_static(rtosal_pthread_semaphore_t *semaphore);

/** A semaphore from malloc(), as _create_static(). */
rtosal_pthread_semaphore_t *rtosal_pthread_semaphore_create_heap(uint32_t max,
                                                                 uint32_t initial);

/** End a semaphore made by _create_heap() and free it, only once it ended. */
bool rtosal_pthread_semaphore_delete_heap(rtosal_pthread_semaphore_t *semaphore);

/** Add one (waking a waiting taker): true if given; false at max, NULL, or not a live
 *  semaphore. */
bool rtosal_pthread_semaphore_give(rtosal_pthread_semaphore_t *semaphore);

/** Take one, waiting up to @p ms: true if taken. */
bool rtosal_pthread_semaphore_take(rtosal_pthread_semaphore_t *semaphore, uint32_t ms);

/** The current count; 0 for NULL or not a live semaphore. */
uint32_t rtosal_pthread_semaphore_count(rtosal_pthread_semaphore_t *semaphore);

/* ---- Queues (QUEUES.md) -------------------------------------------------------------- */

/** A queue with its control block in @p storage and its items in @p buffer (item_size *
 *  length bytes); NULL for NULL, a size 0, or item_size * length above UINT32_MAX. */
rtosal_pthread_queue_t *rtosal_pthread_queue_create_static(rtosal_pthread_queue_t *storage,
                                                           void *buffer, uint32_t item_size,
                                                           uint32_t length);

/** End a queue made by _create_static(): true when it ended; false while a thread waits. */
bool rtosal_pthread_queue_delete_static(rtosal_pthread_queue_t *queue);

/** A queue from one malloc() (control block and items); NULL as _create_static(). */
rtosal_pthread_queue_t *rtosal_pthread_queue_create_heap(uint32_t item_size, uint32_t length);

/** End a queue made by _create_heap() and free it, only once it ended. */
bool rtosal_pthread_queue_delete_heap(rtosal_pthread_queue_t *queue);

/** Copy @p item to the back, waiting up to @p ms for room: true if sent; false if still
 *  full, NULL, or not a live queue. */
bool rtosal_pthread_queue_send(rtosal_pthread_queue_t *queue, const void *item, uint32_t ms);

/** Take the oldest item into @p item, waiting up to @p ms for one: true if received. */
bool rtosal_pthread_queue_receive(rtosal_pthread_queue_t *queue, void *item, uint32_t ms);

/** Copy the oldest item into @p item without taking it, never waiting: true if there was
 *  one. */
bool rtosal_pthread_queue_peek(rtosal_pthread_queue_t *queue, void *item);

/** How many items are in the queue now; 0 for NULL or not a live queue. */
uint32_t rtosal_pthread_queue_count(rtosal_pthread_queue_t *queue);

/** Empty the queue: true when done. */
bool rtosal_pthread_queue_reset(rtosal_pthread_queue_t *queue);

/** The queue wake (rtosal_wake_fn_t): @p arg is an rtosal_pthread_queue_wake_t *; sends its
 *  item without waiting (dropped when full). */
void rtosal_pthread_queue_wake(void *arg);

/* ---- Threads (THREADS.md) ------------------------------------------------------------ */

/** A thread (record in @p storage, stack in @p stack) running entry(arg) at once; @p name is
 *  ignored. NULL for NULL, stack_bytes 0, a priority out of range, or on failure. */
rtosal_pthread_thread_t *rtosal_pthread_thread_create_static(rtosal_pthread_thread_t *storage,
                                                             void *stack,
                                                             uint32_t stack_bytes,
                                                             rtosal_thread_fn_t entry,
                                                             void *arg, int priority,
                                                             const char *name);

/** A thread with its record from malloc() and its stack from the system (stack_bytes 0: the
 *  default size); otherwise as _create_static(). */
rtosal_pthread_thread_t *rtosal_pthread_thread_create_heap(uint32_t stack_bytes,
                                                           rtosal_thread_fn_t entry,
                                                           void *arg, int priority,
                                                           const char *name);

/** Release a thread made by _create_static() once it has ended (pthread_join()): true when
 *  done; false for NULL, from the thread itself, or while it runs. */
bool rtosal_pthread_thread_delete_static(rtosal_pthread_thread_t *thread);

/** Release a thread made by _create_heap() once it has ended, and free its record. */
bool rtosal_pthread_thread_delete_heap(rtosal_pthread_thread_t *thread);

/** Wait until the thread has ended: true once it has; false for NULL or the calling thread
 *  itself. */
bool rtosal_pthread_thread_join(rtosal_pthread_thread_t *thread);

/** The calling thread's handle; NULL in a thread OpenRTOSAL didn't create. */
rtosal_pthread_thread_t *rtosal_pthread_thread_self(void);

/** Change the thread's priority, keeping its policy: true when done; false for NULL, out of
 *  that policy's range, or an error. */
bool rtosal_pthread_thread_set_priority(rtosal_pthread_thread_t *thread, int priority);

/** A thread nobody joins (PTHREAD_CREATE_DETACHED, no record): true if it started; the
 *  arguments as _create_heap()'s. The system frees its stack when it ends. */
bool rtosal_pthread_thread_create_detached(uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                           void *arg, int priority, const char *name);

/* ---- calloc, free and sleep ---------------------------------------------------------- */

/** @p count items of @p size bytes from calloc(), zeroed; NULL for 0, a product above
 *  0xFFFFFFFF (or SIZE_MAX), or no memory. */
void *rtosal_pthread_calloc(uint32_t count, uint32_t size);

/** Free memory from rtosal_pthread_calloc(); NULL does nothing. */
void rtosal_pthread_free(void *p);

/** Sleep at least @p ms (nanosleep(), carried on after a signal); 0 doesn't wait. */
void rtosal_pthread_sleep_ms(uint32_t ms);

/* ---- Time (TIME.md) ------------------------------------------------------------------ */

/** Milliseconds on CLOCK_MONOTONIC (an arbitrary origin), wrapping modulo 2^32: compare with
 *  (uint32_t)(now - start) >= period. */
uint32_t rtosal_pthread_time_ms(void);

/** Milliseconds on CLOCK_MONOTONIC, the same count as rtosal_pthread_time_ms() without the
 *  wrap. */
uint64_t rtosal_pthread_time_ms64(void);

/* ---- Event flags (EVENT_FLAGS.md) ---------------------------------------------------- */

/** Event flags in @p storage, all bits clear; NULL for NULL or on failure. */
rtosal_pthread_event_flags_t *rtosal_pthread_event_flags_create_static(
    rtosal_pthread_event_flags_t *storage);

/** End event flags made by _create_static(): true when they ended; false while a thread
 *  waits on them. */
bool rtosal_pthread_event_flags_delete_static(rtosal_pthread_event_flags_t *flags);

/** Event flags from malloc(); NULL on failure. */
rtosal_pthread_event_flags_t *rtosal_pthread_event_flags_create_heap(void);

/** End event flags made by _create_heap() and free them, only once they ended. */
bool rtosal_pthread_event_flags_delete_heap(rtosal_pthread_event_flags_t *flags);

/** OR @p bits in, waking the waiters whose condition now holds: true when done; false for
 *  NULL, bits 0, or not live event flags. */
bool rtosal_pthread_event_flags_set(rtosal_pthread_event_flags_t *flags, uint32_t bits);

/** Clear @p bits: true when done; false for NULL, bits 0, or not live event flags. */
bool rtosal_pthread_event_flags_clear(rtosal_pthread_event_flags_t *flags, uint32_t bits);

/** The bits set now; 0 for NULL or not live event flags. */
uint32_t rtosal_pthread_event_flags_get(rtosal_pthread_event_flags_t *flags);

/** Wait up to @p ms until any or all (@p mode) of @p bits are set: true if so, *got = the set
 *  bits of @p bits (0 on false); RTOSAL_FLAGS_CLEAR clears them. False for bad bits or mode. */
bool rtosal_pthread_event_flags_wait(rtosal_pthread_event_flags_t *flags, uint32_t bits,
                                     uint32_t mode, uint32_t ms, uint32_t *got);

/* ---- Thread flags (EVENT_FLAGS.md), in OpenRTOSAL's threads -------------------------- */

/** OR @p bits into @p thread's flags, waking it if its wait now holds: true when done; false
 *  for NULL or bits 0. */
bool rtosal_pthread_thread_flags_set(rtosal_pthread_thread_t *thread, uint32_t bits);

/** The calling thread waits for its flags, as rtosal_pthread_event_flags_wait(); false also in
 *  a thread OpenRTOSAL didn't create. */
bool rtosal_pthread_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms,
                                      uint32_t *got);

/** Clear the calling thread's @p bits: true when done; false for bits 0 or in a thread
 *  OpenRTOSAL didn't create. */
bool rtosal_pthread_thread_flags_clear(uint32_t bits);

/** The calling thread's flags; 0 in a thread OpenRTOSAL didn't create. */
uint32_t rtosal_pthread_thread_flags_get(void);

/* ---- Timers (TIMERS.md): fn runs in the timer's own thread --------------------------- */

/** A stopped timer in @p storage calling fn(arg) every @p period_ms ms (@p periodic) or once,
 *  with its own thread; NULL for NULL storage or fn, period_ms 0, or on failure. */
rtosal_pthread_timer_t *rtosal_pthread_timer_create_static(rtosal_pthread_timer_t *storage,
                                                           rtosal_timer_fn_t fn, void *arg,
                                                           uint32_t period_ms, bool periodic);

/** End a timer made by _create_static(), waiting for a call in flight and its thread: true
 *  when done; false for NULL, from its own callback, or while a stop waits. */
bool rtosal_pthread_timer_delete_static(rtosal_pthread_timer_t *timer);

/** A timer from malloc(), as _create_static(). */
rtosal_pthread_timer_t *rtosal_pthread_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                         uint32_t period_ms, bool periodic);

/** End a timer made by _create_heap() and free it, only once it ended. */
bool rtosal_pthread_timer_delete_heap(rtosal_pthread_timer_t *timer);

/** Start the timer, or restart a running one: the next call period ms from now. True when
 *  done; false for NULL or not a live timer. */
bool rtosal_pthread_timer_start(rtosal_pthread_timer_t *timer);

/** Stop the timer, then wait for a call in flight (not from its own callback): no call
 *  follows. True when done, also when stopped; false for NULL or not a live timer. */
bool rtosal_pthread_timer_stop(rtosal_pthread_timer_t *timer);

/** Set the period: a running timer restarts from now with it, a stopped one keeps it for its
 *  next start. True when done; false for NULL, period_ms 0, or not a live timer. */
bool rtosal_pthread_timer_set_period(rtosal_pthread_timer_t *timer, uint32_t period_ms);

/** Whether the timer runs (a one-shot stops just before its call); false for NULL or not a
 *  live timer. */
bool rtosal_pthread_timer_is_active(rtosal_pthread_timer_t *timer);

/* ---- Memory pools (POOLS.md) --------------------------------------------------------- */

/** A pool of @p count blocks of @p block_size bytes in @p buffer (@p buffer_words words, at
 *  least RTOSAL_PTHREAD_POOL_WORDS()); NULL for NULL, 0, a short or misaligned buffer. */
rtosal_pthread_pool_t *rtosal_pthread_pool_create_static(rtosal_pthread_pool_t *storage,
                                                         rtosal_pthread_pool_word_t *buffer,
                                                         uint32_t buffer_words,
                                                         uint32_t block_size, uint32_t count);

/** End a pool made by _create_static() (its blocks become invalid): true when it ended;
 *  false while a thread waits in alloc. */
bool rtosal_pthread_pool_delete_static(rtosal_pthread_pool_t *pool);

/** A pool from one malloc() (control block and blocks); NULL for 0 or above UINT32_MAX
 *  bytes. */
rtosal_pthread_pool_t *rtosal_pthread_pool_create_heap(uint32_t block_size, uint32_t count);

/** End a pool made by _create_heap() and free it, only once it ended. */
bool rtosal_pthread_pool_delete_heap(rtosal_pthread_pool_t *pool);

/** A free block, aligned to RTOSAL_PTHREAD_POOL_ALIGN, waiting up to @p ms for one; NULL if
 *  none in time, NULL, or not a live pool. */
void *rtosal_pthread_pool_alloc(rtosal_pthread_pool_t *pool, uint32_t ms);

/** Return @p block to the pool: true when done; false for NULL or a pointer that isn't a
 *  block of this pool (a double free is undefined). */
bool rtosal_pthread_pool_free(rtosal_pthread_pool_t *pool, void *block);

/** How many blocks are free now; 0 for NULL or not a live pool. */
uint32_t rtosal_pthread_pool_available(rtosal_pthread_pool_t *pool);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_PTHREAD_H */
