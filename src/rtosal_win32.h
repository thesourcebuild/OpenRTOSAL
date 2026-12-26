/**
 * @file rtosal_win32.h
 * @brief OpenRTOSAL with Win32 threads (Windows Vista or later): the lock, the wake (an
 *        auto-reset event) and its wait, mutexes, semaphores, queues, threads (also detached),
 *        time, event flags, thread flags, timers and memory pools, OpenRTOSAL's own on SRW
 *        locks; calloc, free and sleep.
 *
 * Build: link rtosal_win32 (CMake), or add rtosal_win32.c and src/ to the build.
 * Details: docs/win32.md; shared rules: the topic docs (README.md lists them).
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_WIN32_H
#define RTOSAL_WIN32_H

#include <stddef.h>
#include <windows.h>
#include "rtosal.h"

/** Gates (docs/win32.md): every feature is declared on Win32. A host has no interrupts, so no
 *  _from_isr function is declared and the _FROM_ISR gates are 0. */
#define RTOSAL_WIN32_HAS_TIME_MS 1
#define RTOSAL_WIN32_HAS_TIME_MS64 1
#define RTOSAL_WIN32_HAS_TIME_MS_FROM_ISR 0
#define RTOSAL_WIN32_HAS_EVENT_FLAGS 1
#define RTOSAL_WIN32_HAS_EVENT_FLAGS_STATIC 1
#define RTOSAL_WIN32_HAS_EVENT_FLAGS_HEAP 1
#define RTOSAL_WIN32_HAS_EVENT_FLAGS_FROM_ISR 0
#define RTOSAL_WIN32_HAS_TIMER 1
#define RTOSAL_WIN32_HAS_TIMER_STATIC 1
#define RTOSAL_WIN32_HAS_TIMER_HEAP 1
#define RTOSAL_WIN32_HAS_THREAD_FLAGS 1
#define RTOSAL_WIN32_HAS_THREAD_FLAGS_SELF 1
#define RTOSAL_WIN32_HAS_THREAD_FLAGS_FROM_ISR 0
#define RTOSAL_WIN32_HAS_POOL 1
#define RTOSAL_WIN32_HAS_POOL_STATIC 1
#define RTOSAL_WIN32_HAS_POOL_HEAP 1
#define RTOSAL_WIN32_HAS_POOL_FROM_ISR 0
#define RTOSAL_WIN32_HAS_THREAD_DETACHED 1
#define RTOSAL_WIN32_HAS_CALLOC 1
#define RTOSAL_WIN32_HAS_SLEEP 1
/** No scheduler to start on a host: no scheduler function is declared. */
#define RTOSAL_WIN32_HAS_SCHEDULER 0

/** The usable event-flag bits: all 32. */
#define RTOSAL_WIN32_EVENT_FLAGS_BITS 0xFFFFFFFFU

/** The usable thread-flag bits: all 32. */
#define RTOSAL_WIN32_THREAD_FLAGS_BITS 0xFFFFFFFFU

#ifdef __cplusplus
extern "C" {
#endif

/** Storage for a mutex: an SRW lock its owner holds, the owner and its count of locks; only
 *  its helpers set it up. */
typedef struct
{
  uint32_t magic;             /* first: the check that this is a live mutex */
  SRWLOCK lock;               /* the mutex itself, held by its owner */
  SRWLOCK gate;               /* exclusive: a timed waiter's tries, a delete; shared: the
                                 unlock that frees the mutex, while it releases lock */
  CONDITION_VARIABLE freed;   /* wakes a timed waiter when the mutex becomes free */
  volatile LONG owner;        /* the owner's thread id, 0 when free; set by the owner */
  volatile LONG waiters;      /* threads waiting for the mutex (Interlocked) */
  uint32_t timed;             /* under gate: of the waiters, those in a timed wait */
  uint32_t depth;             /* the owner's locks; only the owner uses it */
  bool recursive;
} rtosal_win32_mutex_t;

/** Storage for a recursive mutex: the same type, made by the recursive helpers. */
typedef rtosal_win32_mutex_t rtosal_win32_recursive_mutex_t;

/** Storage for a semaphore: OpenRTOSAL's own; only its helpers set it up. */
typedef struct
{
  uint32_t magic;
  SRWLOCK lock;
  CONDITION_VARIABLE cond;  /* woken when count goes up */
  uint32_t count;
  uint32_t max;
  uint32_t waiters;
} rtosal_win32_semaphore_t;

/** Storage for a queue's control block: OpenRTOSAL's own ring; only its helpers set it up. */
typedef struct
{
  uint32_t magic;
  SRWLOCK lock;
  CONDITION_VARIABLE not_empty;
  CONDITION_VARIABLE not_full;
  unsigned char *buffer;    /* length items of item_size bytes */
  uint32_t item_size;
  uint32_t length;
  uint32_t head;            /* the oldest item */
  uint32_t count;
  uint32_t waiters;
} rtosal_win32_queue_t;

/** The queue wake's argument: the queue, and the item each wake sends. */
typedef struct
{
  rtosal_win32_queue_t *queue;
  const void *item;
} rtosal_win32_queue_wake_t;

/** A thread's record (the handle), with the thread's flags. */
typedef struct
{
  HANDLE thread;
  rtosal_thread_fn_t entry;
  void *arg;
  volatile LONG cancel;     /* set when creation fails: the thread returns at once */
  SRWLOCK flags_lock;       /* guards the two fields below */
  CONDITION_VARIABLE flags_cond; /* woken when flags are set while the thread waits */
  uint32_t flags;           /* the thread flags */
  uint32_t flag_waiters;    /* 1 while the thread waits for its flags */
} rtosal_win32_thread_t;

/** Storage for event flags: OpenRTOSAL's own; only its helpers set them up. */
typedef struct
{
  uint32_t magic;
  SRWLOCK lock;
  CONDITION_VARIABLE cond;  /* woken, all, when bits are set */
  uint32_t bits;
  uint32_t waiters;
} rtosal_win32_event_flags_t;

/** Storage for a timer: OpenRTOSAL's own, with a thread of its own that calls fn; only its
 *  helpers set it up. */
typedef struct
{
  uint32_t magic;
  SRWLOCK lock;             /* guards the fields below */
  CONDITION_VARIABLE cond;  /* woken, all, on each change of state and after each call */
  HANDLE thread;            /* the timer's thread */
  rtosal_timer_fn_t fn;
  void *arg;
  uint32_t period;          /* ms */
  bool periodic;
  uint32_t state;           /* stopped, running, or deleted */
  bool in_callback;         /* fn is running */
  uint32_t generation;      /* one more on each start, stop and set_period */
  uint64_t next_deadline;   /* the next call, on rtosal_win32_time_ms64()'s clock */
  uint32_t waiters;         /* threads in stop, waiting for a call to end */
} rtosal_win32_timer_t;

/** A word of a pool's buffer: its alignment is every block's. */
typedef union
{
  uint64_t u64;
  void *ptr;
} rtosal_win32_pool_word_t;

/** Only for RTOSAL_WIN32_POOL_ALIGN: a word after a char. */
typedef struct
{
  char c;
  rtosal_win32_pool_word_t w;
} rtosal_win32_pool_align_t;

/** Every block's alignment: that of rtosal_win32_pool_word_t (8 on Windows). */
#define RTOSAL_WIN32_POOL_ALIGN ((uint32_t)offsetof(rtosal_win32_pool_align_t, w))

/** A block's place in a pool: @p block_size rounded up to RTOSAL_WIN32_POOL_ALIGN, at least a
 *  pointer (a free block holds the next). */
#define RTOSAL_WIN32_POOL_STRIDE(block_size)                                                 \
  (((((uint64_t)(block_size) < (uint64_t)sizeof(void *)) ? (uint64_t)sizeof(void *)          \
                                                          : (uint64_t)(block_size)) +        \
    RTOSAL_WIN32_POOL_ALIGN - 1U) / RTOSAL_WIN32_POOL_ALIGN * RTOSAL_WIN32_POOL_ALIGN)

/** The length, in rtosal_win32_pool_word_t, of a static pool's buffer for @p count blocks of
 *  @p block_size bytes. */
#define RTOSAL_WIN32_POOL_WORDS(block_size, count)                                           \
  ((uint32_t)(((RTOSAL_WIN32_POOL_STRIDE(block_size) * (uint64_t)(count)) +                  \
               sizeof(rtosal_win32_pool_word_t) - 1U) / sizeof(rtosal_win32_pool_word_t)))

/** Storage for a memory pool: OpenRTOSAL's own free list; only its helpers set it up. */
typedef struct
{
  uint32_t magic;
  SRWLOCK lock;
  CONDITION_VARIABLE cond;  /* woken when a block is freed */
  void *free_list;          /* the first free block; each free block holds the next */
  unsigned char *buffer;    /* count blocks, block_size bytes apart */
  uint32_t block_size;      /* the stride: RTOSAL_WIN32_POOL_STRIDE() */
  uint32_t count;
  uint32_t free_count;
  uint32_t waiters;
} rtosal_win32_pool_t;

/* Every function below may be called from any thread, never from an APC or a signal handler;
 * the timer functions not from a timer callback either (docs/win32.md). */

/* ---- The lock, the wake and the wait ------------------------------------------------- */

/** The lock (rtosal_lock_fn_t) on a mutex made by a helper: take locks it waiting forever,
 *  else unlocks it; false for NULL, a non-mutex, a relock of a plain mutex, a non-owner. */
bool rtosal_win32_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p event is the auto-reset event HANDLE the waiting thread
 *  waits on. */
void rtosal_win32_wake(void *event);

/** Sleep until a wake or @p ms (at least 1, below INFINITE): true when woken; false for
 *  NULL. */
bool rtosal_win32_wait(HANDLE event, uint32_t ms);

/** The wake object: an auto-reset event (CreateEventW()); NULL on failure. */
HANDLE rtosal_win32_wake_create_heap(void);

/** Close the event (CloseHandle()): true when closed; false for NULL. */
bool rtosal_win32_wake_delete_heap(HANDLE event);

/* ---- Mutexes (MUTEXES.md) ------------------------------------------------------------ */

/** Lock @p mutex, waiting up to @p ms: true if locked; false if not in time, NULL, not a live
 *  mutex, a plain mutex its owner locks again, a recursive one at UINT32_MAX, or an error. */
bool rtosal_win32_mutex_lock(rtosal_win32_mutex_t *mutex, uint32_t ms);

/** Unlock @p mutex: true when done; false if the caller doesn't hold it, NULL, or not a live
 *  mutex. */
bool rtosal_win32_mutex_unlock(rtosal_win32_mutex_t *mutex);

/** A mutex in @p storage; NULL for NULL. */
rtosal_win32_mutex_t *rtosal_win32_mutex_create_static(rtosal_win32_mutex_t *storage);

/** End a mutex made by _mutex_create_static(): true when it ended; false while it is held or
 *  waited on. */
bool rtosal_win32_mutex_delete_static(rtosal_win32_mutex_t *mutex);

/** A mutex from malloc(); NULL on failure. */
rtosal_win32_mutex_t *rtosal_win32_mutex_create_heap(void);

/** End a mutex made by _mutex_create_heap() and free it, only once it ended. */
bool rtosal_win32_mutex_delete_heap(rtosal_win32_mutex_t *mutex);

/** The recursive mutex's lock hook (rtosal_lock_fn_t), as rtosal_win32_lock(). */
bool rtosal_win32_recursive_lock(void *mutex, bool take);

/** As rtosal_win32_mutex_lock(), counting the owner's locks. */
bool rtosal_win32_recursive_mutex_lock(rtosal_win32_recursive_mutex_t *mutex, uint32_t ms);

/** As rtosal_win32_mutex_unlock(): one unlock for each lock. */
bool rtosal_win32_recursive_mutex_unlock(rtosal_win32_recursive_mutex_t *mutex);

/** A recursive mutex in @p storage; NULL for NULL. */
rtosal_win32_recursive_mutex_t *rtosal_win32_recursive_mutex_create_static(
    rtosal_win32_recursive_mutex_t *storage);

/** End a recursive mutex made by _create_static(), as _mutex_delete_static(). */
bool rtosal_win32_recursive_mutex_delete_static(rtosal_win32_recursive_mutex_t *mutex);

/** A recursive mutex from malloc(); NULL on failure. */
rtosal_win32_recursive_mutex_t *rtosal_win32_recursive_mutex_create_heap(void);

/** End a recursive mutex made by _create_heap() and free it, only once it ended. */
bool rtosal_win32_recursive_mutex_delete_heap(rtosal_win32_recursive_mutex_t *mutex);

/* ---- Semaphores (SEMAPHORES.md) ------------------------------------------------------ */

/** A semaphore in @p storage counting from @p initial up to @p max; NULL for NULL storage,
 *  max 0 or initial above max. */
rtosal_win32_semaphore_t *rtosal_win32_semaphore_create_static(rtosal_win32_semaphore_t *storage,
                                                               uint32_t max, uint32_t initial);

/** End a semaphore made by _create_static(): true when it ended; false while a thread waits
 *  on it. */
bool rtosal_win32_semaphore_delete_static(rtosal_win32_semaphore_t *semaphore);

/** A semaphore from malloc(), as _create_static(). */
rtosal_win32_semaphore_t *rtosal_win32_semaphore_create_heap(uint32_t max, uint32_t initial);

/** End a semaphore made by _create_heap() and free it, only once it ended. */
bool rtosal_win32_semaphore_delete_heap(rtosal_win32_semaphore_t *semaphore);

/** Add one (waking a waiting taker): true if given; false at max, NULL, or not a live
 *  semaphore. */
bool rtosal_win32_semaphore_give(rtosal_win32_semaphore_t *semaphore);

/** Take one, waiting up to @p ms: true if taken. */
bool rtosal_win32_semaphore_take(rtosal_win32_semaphore_t *semaphore, uint32_t ms);

/** The current count; 0 for NULL or not a live semaphore. */
uint32_t rtosal_win32_semaphore_count(rtosal_win32_semaphore_t *semaphore);

/* ---- Queues (QUEUES.md) -------------------------------------------------------------- */

/** A queue with its control block in @p storage and its items in @p buffer (item_size *
 *  length bytes); NULL for NULL, a size 0, or item_size * length above UINT32_MAX. */
rtosal_win32_queue_t *rtosal_win32_queue_create_static(rtosal_win32_queue_t *storage,
                                                       void *buffer, uint32_t item_size,
                                                       uint32_t length);

/** End a queue made by _create_static(): true when it ended; false while a thread waits. */
bool rtosal_win32_queue_delete_static(rtosal_win32_queue_t *queue);

/** A queue from one malloc() (control block and items); NULL as _create_static(). */
rtosal_win32_queue_t *rtosal_win32_queue_create_heap(uint32_t item_size, uint32_t length);

/** End a queue made by _create_heap() and free it, only once it ended. */
bool rtosal_win32_queue_delete_heap(rtosal_win32_queue_t *queue);

/** Copy @p item to the back, waiting up to @p ms for room: true if sent; false if still
 *  full, NULL, or not a live queue. */
bool rtosal_win32_queue_send(rtosal_win32_queue_t *queue, const void *item, uint32_t ms);

/** Take the oldest item into @p item, waiting up to @p ms for one: true if received. */
bool rtosal_win32_queue_receive(rtosal_win32_queue_t *queue, void *item, uint32_t ms);

/** Copy the oldest item into @p item without taking it, never waiting: true if there was
 *  one. */
bool rtosal_win32_queue_peek(rtosal_win32_queue_t *queue, void *item);

/** How many items are in the queue now; 0 for NULL or not a live queue. */
uint32_t rtosal_win32_queue_count(rtosal_win32_queue_t *queue);

/** Empty the queue: true when done. */
bool rtosal_win32_queue_reset(rtosal_win32_queue_t *queue);

/** The queue wake (rtosal_wake_fn_t): @p arg is an rtosal_win32_queue_wake_t *; sends its
 *  item without waiting (dropped when full). */
void rtosal_win32_queue_wake(void *arg);

/* ---- Threads (THREADS.md) ------------------------------------------------------------ */

/** A thread (record from malloc(), stack from Windows, @p stack_bytes 0: the default) running
 *  entry(arg) at once; NULL for a NULL entry, a priority not a THREAD_PRIORITY_ value. */
rtosal_win32_thread_t *rtosal_win32_thread_create_heap(uint32_t stack_bytes,
                                                       rtosal_thread_fn_t entry, void *arg,
                                                       int priority, const char *name);

/** Release a thread once it has ended (closing its handle) and free its record: true when
 *  done; false for NULL, from the thread itself, or while it runs. */
bool rtosal_win32_thread_delete_heap(rtosal_win32_thread_t *thread);

/** Wait until the thread has ended: true once it has; false for NULL or the calling thread
 *  itself. */
bool rtosal_win32_thread_join(rtosal_win32_thread_t *thread);

/** The calling thread's handle; NULL in a thread OpenRTOSAL didn't create. */
rtosal_win32_thread_t *rtosal_win32_thread_self(void);

/** Change the thread's priority (SetThreadPriority()): true when done; false for NULL, a
 *  value that isn't a documented THREAD_PRIORITY_ value, or an error. */
bool rtosal_win32_thread_set_priority(rtosal_win32_thread_t *thread, int priority);

/** Stop the thread, returning once it has stopped: true when done; false for NULL or an
 *  error. */
bool rtosal_win32_thread_suspend(rtosal_win32_thread_t *thread);

/** Undo one suspend: true when done (also when it wasn't suspended); false for NULL or an
 *  error. */
bool rtosal_win32_thread_resume(rtosal_win32_thread_t *thread);

/** A thread nobody joins (no record; its handle closed at once): true if it started; the
 *  arguments as _create_heap()'s. */
bool rtosal_win32_thread_create_detached(uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                         void *arg, int priority, const char *name);

/* ---- calloc, free and sleep ---------------------------------------------------------- */

/** @p count items of @p size bytes from calloc(), zeroed; NULL for 0, a product above
 *  0xFFFFFFFF (or SIZE_MAX), or no memory. */
void *rtosal_win32_calloc(uint32_t count, uint32_t size);

/** Free memory from rtosal_win32_calloc(); NULL does nothing. */
void rtosal_win32_free(void *p);

/** Sleep at least @p ms, on the performance counter (Sleep() until then): 0 doesn't wait;
 *  0xFFFFFFFF sleeps for ever (Sleep(INFINITE)). */
void rtosal_win32_sleep_ms(uint32_t ms);

/* ---- Time (TIME.md) ------------------------------------------------------------------ */

/** Milliseconds on QueryPerformanceCounter() (an arbitrary origin), wrapping modulo 2^32:
 *  compare with (uint32_t)(now - start) >= period. */
uint32_t rtosal_win32_time_ms(void);

/** Milliseconds on QueryPerformanceCounter(), the same count as rtosal_win32_time_ms()
 *  without the wrap. */
uint64_t rtosal_win32_time_ms64(void);

/* ---- Event flags (EVENT_FLAGS.md) ---------------------------------------------------- */

/** Event flags in @p storage, all bits clear; NULL for NULL. */
rtosal_win32_event_flags_t *rtosal_win32_event_flags_create_static(
    rtosal_win32_event_flags_t *storage);

/** End event flags made by _create_static(): true when they ended; false while a thread
 *  waits on them. */
bool rtosal_win32_event_flags_delete_static(rtosal_win32_event_flags_t *flags);

/** Event flags from malloc(); NULL on failure. */
rtosal_win32_event_flags_t *rtosal_win32_event_flags_create_heap(void);

/** End event flags made by _create_heap() and free them, only once they ended. */
bool rtosal_win32_event_flags_delete_heap(rtosal_win32_event_flags_t *flags);

/** OR @p bits in, waking the waiters whose condition now holds: true when done; false for
 *  NULL, bits 0, or not live event flags. */
bool rtosal_win32_event_flags_set(rtosal_win32_event_flags_t *flags, uint32_t bits);

/** Clear @p bits: true when done; false for NULL, bits 0, or not live event flags. */
bool rtosal_win32_event_flags_clear(rtosal_win32_event_flags_t *flags, uint32_t bits);

/** The bits set now; 0 for NULL or not live event flags. */
uint32_t rtosal_win32_event_flags_get(rtosal_win32_event_flags_t *flags);

/** Wait up to @p ms until any or all (@p mode) of @p bits are set: true if so, *got = the set
 *  bits of @p bits (0 on false); RTOSAL_FLAGS_CLEAR clears them. False for bad bits or mode. */
bool rtosal_win32_event_flags_wait(rtosal_win32_event_flags_t *flags, uint32_t bits,
                                   uint32_t mode, uint32_t ms, uint32_t *got);

/* ---- Thread flags (EVENT_FLAGS.md), in OpenRTOSAL's threads -------------------------- */

/** OR @p bits into @p thread's flags, waking it if its wait now holds: true when done; false
 *  for NULL or bits 0. */
bool rtosal_win32_thread_flags_set(rtosal_win32_thread_t *thread, uint32_t bits);

/** The calling thread waits for its flags, as rtosal_win32_event_flags_wait(); false also in a
 *  thread OpenRTOSAL didn't create. */
bool rtosal_win32_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms, uint32_t *got);

/** Clear the calling thread's @p bits: true when done; false for bits 0 or in a thread
 *  OpenRTOSAL didn't create. */
bool rtosal_win32_thread_flags_clear(uint32_t bits);

/** The calling thread's flags; 0 in a thread OpenRTOSAL didn't create. */
uint32_t rtosal_win32_thread_flags_get(void);

/* ---- Timers (TIMERS.md): fn runs in the timer's own thread --------------------------- */

/** A stopped timer in @p storage calling fn(arg) every @p period_ms ms (@p periodic) or once,
 *  with its own thread; NULL for NULL storage or fn, period_ms 0, or on failure. */
rtosal_win32_timer_t *rtosal_win32_timer_create_static(rtosal_win32_timer_t *storage,
                                                       rtosal_timer_fn_t fn, void *arg,
                                                       uint32_t period_ms, bool periodic);

/** End a timer made by _create_static(), waiting for a call in flight and its thread: true
 *  when done; false for NULL, from its own callback, or while a stop waits. */
bool rtosal_win32_timer_delete_static(rtosal_win32_timer_t *timer);

/** A timer from malloc(), as _create_static(). */
rtosal_win32_timer_t *rtosal_win32_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                     uint32_t period_ms, bool periodic);

/** End a timer made by _create_heap() and free it, only once it ended. */
bool rtosal_win32_timer_delete_heap(rtosal_win32_timer_t *timer);

/** Start the timer, or restart a running one: the next call period ms from now. True when
 *  done; false for NULL or not a live timer. */
bool rtosal_win32_timer_start(rtosal_win32_timer_t *timer);

/** Stop the timer, then wait for a call in flight (not from its own callback): no call
 *  follows. True when done, also when stopped; false for NULL or not a live timer. */
bool rtosal_win32_timer_stop(rtosal_win32_timer_t *timer);

/** Set the period: a running timer restarts from now with it, a stopped one keeps it for its
 *  next start. True when done; false for NULL, period_ms 0, or not a live timer. */
bool rtosal_win32_timer_set_period(rtosal_win32_timer_t *timer, uint32_t period_ms);

/** Whether the timer runs (a one-shot stops just before its call); false for NULL or not a
 *  live timer. */
bool rtosal_win32_timer_is_active(rtosal_win32_timer_t *timer);

/* ---- Memory pools (POOLS.md) --------------------------------------------------------- */

/** A pool of @p count blocks of @p block_size bytes in @p buffer (@p buffer_words words, at
 *  least RTOSAL_WIN32_POOL_WORDS()); NULL for NULL, 0, a short or misaligned buffer. */
rtosal_win32_pool_t *rtosal_win32_pool_create_static(rtosal_win32_pool_t *storage,
                                                     rtosal_win32_pool_word_t *buffer,
                                                     uint32_t buffer_words, uint32_t block_size,
                                                     uint32_t count);

/** End a pool made by _create_static() (its blocks become invalid): true when it ended;
 *  false while a thread waits in alloc. */
bool rtosal_win32_pool_delete_static(rtosal_win32_pool_t *pool);

/** A pool from one malloc() (control block and blocks); NULL for 0 or above UINT32_MAX
 *  bytes. */
rtosal_win32_pool_t *rtosal_win32_pool_create_heap(uint32_t block_size, uint32_t count);

/** End a pool made by _create_heap() and free it, only once it ended. */
bool rtosal_win32_pool_delete_heap(rtosal_win32_pool_t *pool);

/** A free block, aligned to RTOSAL_WIN32_POOL_ALIGN, waiting up to @p ms for one; NULL if none
 *  in time, NULL, or not a live pool. */
void *rtosal_win32_pool_alloc(rtosal_win32_pool_t *pool, uint32_t ms);

/** Return @p block to the pool: true when done; false for NULL or a pointer that isn't a
 *  block of this pool (a double free is undefined). */
bool rtosal_win32_pool_free(rtosal_win32_pool_t *pool, void *block);

/** How many blocks are free now; 0 for NULL or not a live pool. */
uint32_t rtosal_win32_pool_available(rtosal_win32_pool_t *pool);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_WIN32_H */
