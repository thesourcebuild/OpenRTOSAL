/**
 * @file rtosal_threadx.h
 * @brief OpenRTOSAL on ThreadX: the lock, the wake and its wait; mutexes (timed, recursive),
 *        semaphores, queues and threads; time, event flags, thread flags, software timers and
 *        block pools; with helpers that create them.
 *
 * Build: CMake links rtosal_threadx; elsewhere add rtosal_threadx.c and src/ to the build.
 * Details (tx_application_define(), TX_DISABLE_ERROR_CHECKING, TX_NO_TIMER, ticks, limits):
 * docs/threadx.md; the rules all adapters share: the topic docs README.md lists.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_THREADX_H
#define RTOSAL_THREADX_H

#include <stddef.h>

#include "rtosal.h"
#include "tx_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- What this build declares: each macro is 0 or 1 -------------------------------------- */

/** Time and timers need ThreadX's clock: 0 under TX_NO_TIMER (where no finite wait expires
 *  either: docs/threadx.md), else 1. */
#ifdef TX_NO_TIMER
#define RTOSAL_THREADX_HAS_TIME_MS 0
#define RTOSAL_THREADX_HAS_TIMER 0
#else
#define RTOSAL_THREADX_HAS_TIME_MS 1
#define RTOSAL_THREADX_HAS_TIMER 1
#endif

/** time_ms_from_isr: as time_ms. time_ms64: never (ThreadX's clock is a ULONG, which wraps). */
#define RTOSAL_THREADX_HAS_TIME_MS_FROM_ISR RTOSAL_THREADX_HAS_TIME_MS
#define RTOSAL_THREADX_HAS_TIME_MS64 0

/** Timers in your memory and from a byte pool: as RTOSAL_THREADX_HAS_TIMER. */
#define RTOSAL_THREADX_HAS_TIMER_STATIC RTOSAL_THREADX_HAS_TIMER
#define RTOSAL_THREADX_HAS_TIMER_HEAP RTOSAL_THREADX_HAS_TIMER

/** Event flags, thread flags and block pools: always declared. */
#define RTOSAL_THREADX_HAS_EVENT_FLAGS 1
#define RTOSAL_THREADX_HAS_EVENT_FLAGS_STATIC 1
#define RTOSAL_THREADX_HAS_EVENT_FLAGS_HEAP 1
#define RTOSAL_THREADX_HAS_EVENT_FLAGS_FROM_ISR 1
#define RTOSAL_THREADX_HAS_THREAD_FLAGS 1
#define RTOSAL_THREADX_HAS_THREAD_FLAGS_SELF 1
#define RTOSAL_THREADX_HAS_THREAD_FLAGS_FROM_ISR 1
#define RTOSAL_THREADX_HAS_POOL 1
#define RTOSAL_THREADX_HAS_POOL_STATIC 1
#define RTOSAL_THREADX_HAS_POOL_HEAP 1
#define RTOSAL_THREADX_HAS_POOL_FROM_ISR 1

/* ---- Types ------------------------------------------------------------------------------- */

/** Storage for a mutex, and for the wake object (a semaphore). */
typedef TX_MUTEX rtosal_threadx_mutex_t;
typedef TX_SEMAPHORE rtosal_threadx_wake_t;

/** A ThreadX mutex is always recursive: the recursive mutex is the same object. */
typedef rtosal_threadx_mutex_t rtosal_threadx_recursive_mutex_t;

/** Storage for a semaphore: ThreadX's semaphore and its maximum. */
typedef struct
{
  TX_SEMAPHORE sem;
  ULONG max;
} rtosal_threadx_semaphore_t;

/** Storage for a queue: ThreadX's queue and the item size in bytes. */
typedef struct
{
  TX_QUEUE queue;
  uint32_t item_size;
} rtosal_threadx_queue_t;

/** The ULONG words a queue's buffer needs: @p item_size rounded up to whole ULONGs, times
 *  @p length. A constant expression for constant arguments, for an array's size. */
#define RTOSAL_THREADX_QUEUE_WORDS(item_size, length) \
  ((((item_size) + sizeof(ULONG) - 1U) / sizeof(ULONG)) * (length))

/** The queue wake's argument: @p item is sent to @p queue. */
typedef struct
{
  rtosal_threadx_queue_t *queue;
  const void *item;
} rtosal_threadx_queue_wake_t;

/** A thread's record: ThreadX's thread first (the handle is the record), the entry, its
 *  argument, the semaphore put when the entry has returned, and the thread's flags. */
typedef struct
{
  TX_THREAD thread;
  rtosal_thread_fn_t entry;
  void *arg;
  TX_SEMAPHORE done;
  TX_EVENT_FLAGS_GROUP flags;
} rtosal_threadx_thread_t;

/** Storage for an event-flags group: ThreadX's own. */
typedef TX_EVENT_FLAGS_GROUP rtosal_threadx_event_flags_t;

/** The usable event-flag and thread-flag bits: all 32. */
#define RTOSAL_THREADX_EVENT_FLAGS_BITS 0xFFFFFFFFU
#define RTOSAL_THREADX_THREAD_FLAGS_BITS 0xFFFFFFFFU

#if RTOSAL_THREADX_HAS_TIMER
/** A timer's record: ThreadX's timer first, a magic word, the callback, its argument, the
 *  period in ticks, whether it repeats, and whether delete has started. */
typedef struct
{
  TX_TIMER timer;
  uint32_t magic;
  rtosal_timer_fn_t fn;
  void *arg;
  ULONG period;
  bool periodic;
  uint32_t state;
} rtosal_threadx_timer_t;
#endif

/** A block pool's buffer is an array of these words, so every block can be aligned. */
typedef union
{
  uint64_t u64;
  void *ptr;
} rtosal_threadx_pool_word_t;

/** A helper for RTOSAL_THREADX_POOL_ALIGN (offsetof on a named struct). */
typedef struct
{
  char c;
  rtosal_threadx_pool_word_t w;
} rtosal_threadx_pool_align_t;

/** Every block's alignment in bytes: rtosal_threadx_pool_word_t's (8, or 4 on ABIs such as
 *  i386 SysV). */
#define RTOSAL_THREADX_POOL_ALIGN offsetof(rtosal_threadx_pool_align_t, w)

/** Bytes from one block to the next: @p block_size plus ThreadX's pointer before each block,
 *  rounded up to RTOSAL_THREADX_POOL_ALIGN. */
#define RTOSAL_THREADX_POOL_STRIDE(block_size)                                              \
  ((((block_size) + sizeof(UCHAR *) + RTOSAL_THREADX_POOL_ALIGN - 1U) /                     \
    RTOSAL_THREADX_POOL_ALIGN) * RTOSAL_THREADX_POOL_ALIGN)

/** Bytes skipped at the start of an aligned buffer, so that each block after its pointer is
 *  aligned. */
#define RTOSAL_THREADX_POOL_PAD \
  ((RTOSAL_THREADX_POOL_ALIGN - (sizeof(UCHAR *) % RTOSAL_THREADX_POOL_ALIGN)) % \
   RTOSAL_THREADX_POOL_ALIGN)

/** The words a static pool's buffer needs for @p count blocks of @p block_size bytes, ThreadX's
 *  overhead included. A constant expression for constant arguments, for an array's size. */
#define RTOSAL_THREADX_POOL_WORDS(block_size, count)                                         \
  ((RTOSAL_THREADX_POOL_PAD + (RTOSAL_THREADX_POOL_STRIDE(block_size) * (count)) +           \
    sizeof(rtosal_threadx_pool_word_t) - 1U) / sizeof(rtosal_threadx_pool_word_t))

/** A block pool's record: ThreadX's pool first, then the first block, the stride and the count
 *  (free checks a block against them; count is 0 once deleted). */
typedef struct
{
  TX_BLOCK_POOL pool;
  UCHAR *first;
  uint32_t stride;
  uint32_t count;
} rtosal_threadx_pool_t;

/* ---- The lock, the wake and the wait ----------------------------------------------------- */

/** The lock (rtosal_lock_fn_t) on @p mutex, an rtosal_threadx_mutex_t *: take locks it with
 *  mutex_lock(mutex, RTOSAL_WAIT_FOREVER), else mutex_unlock(mutex). Threads only. */
bool rtosal_threadx_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p wake is the rtosal_threadx_wake_t * the waiting thread
 *  waits on. From a thread, an interrupt or a timer callback. */
void rtosal_threadx_wake(void *wake);

/** Sleep on @p wake until a wake or @p ms (rounded up to ticks, at least one): true when
 *  woken; false for NULL. Threads only. */
bool rtosal_threadx_wait(rtosal_threadx_wake_t *wake, uint32_t ms);

/* ---- Mutex ------------------------------------------------------------------------------- */

/** A mutex in @p storage (tx_mutex_create(), TX_INHERIT); NULL for NULL or on failure. */
rtosal_threadx_mutex_t *rtosal_threadx_mutex_create_static(rtosal_threadx_mutex_t *storage);

/** End a mutex made by _mutex_create_static(): true when tx_mutex_delete() succeeded. */
bool rtosal_threadx_mutex_delete_static(rtosal_threadx_mutex_t *mutex);

/** A mutex from @p pool (allocated with TX_NO_WAIT); NULL for NULL or on failure (the memory
 *  is given back). */
rtosal_threadx_mutex_t *rtosal_threadx_mutex_create_heap(TX_BYTE_POOL *pool);

/** End a mutex made by _mutex_create_heap() and give its memory back to the pool, only after
 *  tx_mutex_delete() succeeded; true when both did. */
bool rtosal_threadx_mutex_delete_heap(rtosal_threadx_mutex_t *mutex);

/** Lock @p mutex, waiting up to @p ms (RTOSAL_NO_WAIT, RTOSAL_WAIT_FOREVER or rounded up to
 *  ticks): true if locked (also again by its owner); false if not in time. Threads only. */
bool rtosal_threadx_mutex_lock(rtosal_threadx_mutex_t *mutex, uint32_t ms);

/** Unlock @p mutex once: true when done; false if the caller doesn't own it, for NULL, or a
 *  ThreadX error. */
bool rtosal_threadx_mutex_unlock(rtosal_threadx_mutex_t *mutex);

/* ---- Recursive mutex: the same object, each function calls the plain one ----------------- */

/** As rtosal_threadx_mutex_create_static(). */
rtosal_threadx_recursive_mutex_t *rtosal_threadx_recursive_mutex_create_static(
  rtosal_threadx_recursive_mutex_t *storage);

/** As rtosal_threadx_mutex_delete_static(). */
bool rtosal_threadx_recursive_mutex_delete_static(rtosal_threadx_recursive_mutex_t *mutex);

/** As rtosal_threadx_mutex_create_heap(). */
rtosal_threadx_recursive_mutex_t *rtosal_threadx_recursive_mutex_create_heap(TX_BYTE_POOL *pool);

/** As rtosal_threadx_mutex_delete_heap(). */
bool rtosal_threadx_recursive_mutex_delete_heap(rtosal_threadx_recursive_mutex_t *mutex);

/** As rtosal_threadx_mutex_lock(): each lock needs its own unlock. */
bool rtosal_threadx_recursive_mutex_lock(rtosal_threadx_recursive_mutex_t *mutex, uint32_t ms);

/** As rtosal_threadx_mutex_unlock(). */
bool rtosal_threadx_recursive_mutex_unlock(rtosal_threadx_recursive_mutex_t *mutex);

/** The hook-shaped lock for a recursive mutex (rtosal_lock_fn_t), as rtosal_threadx_lock(). */
bool rtosal_threadx_recursive_lock(void *mutex, bool take);

/* ---- Wake object ------------------------------------------------------------------------- */

/** The wake object in @p storage (tx_semaphore_create(), count 0); NULL for NULL or on
 *  failure. */
rtosal_threadx_wake_t *rtosal_threadx_wake_create_static(rtosal_threadx_wake_t *storage);

/** End a wake object made by _wake_create_static(): true when tx_semaphore_delete()
 *  succeeded. */
bool rtosal_threadx_wake_delete_static(rtosal_threadx_wake_t *wake);

/** The wake object from @p pool; NULL for NULL or on failure. */
rtosal_threadx_wake_t *rtosal_threadx_wake_create_heap(TX_BYTE_POOL *pool);

/** End a wake object made by _wake_create_heap() and give its memory back, only after
 *  tx_semaphore_delete() succeeded; true when both did. */
bool rtosal_threadx_wake_delete_heap(rtosal_threadx_wake_t *wake);

/* ---- Semaphores -------------------------------------------------------------------------- */

/** A semaphore in @p storage counting from @p initial up to @p max; NULL for NULL, max 0,
 *  initial above max, or on failure. */
rtosal_threadx_semaphore_t *rtosal_threadx_semaphore_create_static(
  rtosal_threadx_semaphore_t *storage, uint32_t max, uint32_t initial);

/** End a semaphore made by _semaphore_create_static() (no thread may wait on it): true when
 *  tx_semaphore_delete() succeeded. */
bool rtosal_threadx_semaphore_delete_static(rtosal_threadx_semaphore_t *sem);

/** A semaphore from @p pool, as _create_static() (allocated with TX_NO_WAIT); NULL for NULL
 *  or on failure (the memory is given back). */
rtosal_threadx_semaphore_t *rtosal_threadx_semaphore_create_heap(TX_BYTE_POOL *pool,
                                                                 uint32_t max,
                                                                 uint32_t initial);

/** End a semaphore made by _semaphore_create_heap() and give its memory back, only after
 *  ThreadX deleted it; true when both succeeded. */
bool rtosal_threadx_semaphore_delete_heap(rtosal_threadx_semaphore_t *sem);

/** Add one, or hand it straight to a waiting taker: true if given; false at the max, for
 *  NULL, or a ThreadX error. From a thread or an interrupt. */
bool rtosal_threadx_semaphore_give(rtosal_threadx_semaphore_t *sem);

/** The same as give, for an interrupt. */
bool rtosal_threadx_semaphore_give_from_isr(rtosal_threadx_semaphore_t *sem);

/** Take one, waiting up to @p ms (as mutex_lock): true if taken. Threads only. */
bool rtosal_threadx_semaphore_take(rtosal_threadx_semaphore_t *sem, uint32_t ms);

/** The current count; 0 for NULL or a ThreadX error. */
uint32_t rtosal_threadx_semaphore_count(rtosal_threadx_semaphore_t *sem);

/* ---- Queues ------------------------------------------------------------------------------ */

/** A queue in @p storage of @p length items of @p item_size bytes in @p buffer of
 *  RTOSAL_THREADX_QUEUE_WORDS() ULONGs; NULL for NULL, a size out of the limits, or failure. */
rtosal_threadx_queue_t *rtosal_threadx_queue_create_static(rtosal_threadx_queue_t *storage,
                                                           ULONG *buffer, uint32_t item_size,
                                                           uint32_t length);

/** End a queue made by _queue_create_static(): true when tx_queue_delete() succeeded. */
bool rtosal_threadx_queue_delete_static(rtosal_threadx_queue_t *queue);

/** A queue from @p pool (allocated with TX_NO_WAIT); NULL for NULL, a size out of the
 *  limits, or on failure (the memory is given back). */
rtosal_threadx_queue_t *rtosal_threadx_queue_create_heap(TX_BYTE_POOL *pool,
                                                         uint32_t item_size, uint32_t length);

/** End a queue made by _queue_create_heap() and give its memory back, only after ThreadX
 *  deleted it; true when both succeeded. */
bool rtosal_threadx_queue_delete_heap(rtosal_threadx_queue_t *queue);

/** Copy @p item to the back, waiting up to @p ms for room: true if sent. */
bool rtosal_threadx_queue_send(rtosal_threadx_queue_t *queue, const void *item, uint32_t ms);

/** Send from an interrupt (never waits): true if sent. */
bool rtosal_threadx_queue_send_from_isr(rtosal_threadx_queue_t *queue, const void *item);

/** Take the oldest item into @p item, waiting up to @p ms for one: true if received.
 *  Threads only. */
bool rtosal_threadx_queue_receive(rtosal_threadx_queue_t *queue, void *item, uint32_t ms);

/** How many items are in @p queue now; 0 for NULL or a ThreadX error. */
uint32_t rtosal_threadx_queue_count(rtosal_threadx_queue_t *queue);

/** Empty @p queue (tx_queue_flush(): blocked senders' items are lost): true when done. */
bool rtosal_threadx_queue_reset(rtosal_threadx_queue_t *queue);

/** The queue wake (rtosal_wake_fn_t): @p arg is an rtosal_threadx_queue_wake_t *; sends its
 *  item without waiting (dropped when full). From a thread or an interrupt. */
void rtosal_threadx_queue_wake(void *arg);

/* ---- Threads (never from an interrupt) --------------------------------------------------- */

/** A thread in @p storage on @p stack of @p stack_bytes, running @p entry(@p arg) at once at
 *  @p priority, named @p name (kept, not copied; may be NULL): the handle, or NULL. */
rtosal_threadx_thread_t *rtosal_threadx_thread_create_static(rtosal_threadx_thread_t *storage,
                                                             ULONG *stack, uint32_t stack_bytes,
                                                             rtosal_thread_fn_t entry, void *arg,
                                                             UINT priority, const char *name);

/** End a thread made by _thread_create_static(), stopping it first if it hasn't ended: true
 *  when done; false for NULL, from the thread itself or in tx_application_define(). */
bool rtosal_threadx_thread_delete_static(rtosal_threadx_thread_t *thread);

/** As _thread_create_static(), with the record and the stack from @p pool in one block
 *  (allocated with TX_NO_WAIT): the handle, or NULL (the memory is given back). */
rtosal_threadx_thread_t *rtosal_threadx_thread_create_heap(TX_BYTE_POOL *pool,
                                                           uint32_t stack_bytes,
                                                           rtosal_thread_fn_t entry, void *arg,
                                                           UINT priority, const char *name);

/** End a thread made by _thread_create_heap() as _delete_static(), then give its memory
 *  back: true when both succeeded. */
bool rtosal_threadx_thread_delete_heap(rtosal_threadx_thread_t *thread);

/** Wait until @p thread's entry has returned: true once it has (and on every later join);
 *  false for NULL, the caller itself, in tx_application_define(), or a ThreadX error. */
bool rtosal_threadx_thread_join(rtosal_threadx_thread_t *thread);

/** The calling thread's handle; NULL in a thread these helpers didn't create and in
 *  tx_application_define(). */
rtosal_threadx_thread_t *rtosal_threadx_thread_self(void);

/** Change @p thread's priority (and preemption threshold) to @p priority: true when done;
 *  false for NULL, out of range, in tx_application_define(), or a ThreadX error. */
bool rtosal_threadx_thread_set_priority(rtosal_threadx_thread_t *thread, UINT priority);

/** Suspend @p thread (tx_thread_suspend()): true when done; false for NULL or an error. */
bool rtosal_threadx_thread_suspend(rtosal_threadx_thread_t *thread);

/** Resume @p thread (tx_thread_resume()): true when done, also when it cancels a suspend still
 *  pending on a waiting thread; false for NULL, a thread not suspended, or another error. */
bool rtosal_threadx_thread_resume(rtosal_threadx_thread_t *thread);

/* ---- Time (tx_time_get(); not under TX_NO_TIMER) ----------------------------------------- */

#if RTOSAL_THREADX_HAS_TIME_MS
/** Milliseconds from an arbitrary origin, wrapping modulo 2^32: compare (uint32_t)(now - start).
 *  From a thread, a timer callback or tx_application_define(). */
uint32_t rtosal_threadx_time_ms(void);

/** The same as time_ms, for an interrupt. */
uint32_t rtosal_threadx_time_ms_from_isr(void);
#endif

/* ---- Event flags ------------------------------------------------------------------------- */

/** An event-flags group in @p storage, every bit clear; NULL for NULL or on failure. Threads
 *  and tx_application_define(). */
rtosal_threadx_event_flags_t *rtosal_threadx_event_flags_create_static(
  rtosal_threadx_event_flags_t *storage);

/** End a group made by _create_static(): true when done; false for NULL, while a thread waits
 *  on it, or a ThreadX error (in tx_application_define(), say). Threads only. */
bool rtosal_threadx_event_flags_delete_static(rtosal_threadx_event_flags_t *flags);

/** A group from @p pool (allocated with TX_NO_WAIT); NULL for NULL or on failure (the memory
 *  is given back). */
rtosal_threadx_event_flags_t *rtosal_threadx_event_flags_create_heap(TX_BYTE_POOL *pool);

/** End a group made by _create_heap() as _delete_static(), then give its memory back: true
 *  when both succeeded. */
bool rtosal_threadx_event_flags_delete_heap(rtosal_threadx_event_flags_t *flags);

/** OR @p bits in, waking the waits they satisfy: true when done; false for NULL or bits 0.
 *  From a thread, an interrupt, a timer callback or tx_application_define(). */
bool rtosal_threadx_event_flags_set(rtosal_threadx_event_flags_t *flags, uint32_t bits);

/** The same as set, for an interrupt. */
bool rtosal_threadx_event_flags_set_from_isr(rtosal_threadx_event_flags_t *flags, uint32_t bits);

/** Clear @p bits: true when done; false for NULL or bits 0. From a thread, an interrupt or a
 *  timer callback. */
bool rtosal_threadx_event_flags_clear(rtosal_threadx_event_flags_t *flags, uint32_t bits);

/** The bits set now; 0 for NULL. From anywhere. */
uint32_t rtosal_threadx_event_flags_get(rtosal_threadx_event_flags_t *flags);

/** Wait up to @p ms until any or all (@p mode) of @p bits are set: true if in time, with *got =
 *  those bits set (cleared with RTOSAL_FLAGS_CLEAR); else false, *got 0. Threads only. */
bool rtosal_threadx_event_flags_wait(rtosal_threadx_event_flags_t *flags, uint32_t bits,
                                     uint32_t mode, uint32_t ms, uint32_t *got);

/* ---- Thread flags: bits sent to a thread these helpers created --------------------------- */

/** OR @p bits into @p thread's flags: true when done; false for NULL or bits 0. From a thread,
 *  a timer callback or tx_application_define(). */
bool rtosal_threadx_thread_flags_set(rtosal_threadx_thread_t *thread, uint32_t bits);

/** The same as thread_flags_set, for an interrupt. */
bool rtosal_threadx_thread_flags_set_from_isr(rtosal_threadx_thread_t *thread, uint32_t bits);

/** The calling thread waits for its own flags, as event_flags_wait; false in a thread these
 *  helpers didn't create. Threads only. */
bool rtosal_threadx_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms, uint32_t *got);

/** Clear the calling thread's @p bits: true when done; false for bits 0 or in a thread these
 *  helpers didn't create. Threads only. */
bool rtosal_threadx_thread_flags_clear(uint32_t bits);

/** The calling thread's flags; 0 in a thread these helpers didn't create. Threads only. */
uint32_t rtosal_threadx_thread_flags_get(void);

/* ---- Software timers (not under TX_NO_TIMER; threads only, never from a callback) -------- */

#if RTOSAL_THREADX_HAS_TIMER
/** A stopped timer in @p storage that calls @p fn(@p arg) @p period_ms after a start, once or
 *  (@p periodic) every period; NULL for NULL, a NULL fn, period 0 or too large, or failure. */
rtosal_threadx_timer_t *rtosal_threadx_timer_create_static(rtosal_threadx_timer_t *storage,
                                                           rtosal_timer_fn_t fn, void *arg,
                                                           uint32_t period_ms, bool periodic);

/** Stop and end a timer made by _create_static(): true when done; false for NULL or a ThreadX
 *  error (in tx_application_define() or a callback); only delete may follow. */
bool rtosal_threadx_timer_delete_static(rtosal_threadx_timer_t *timer);

/** As _create_static(), with the record from @p pool (allocated with TX_NO_WAIT); NULL for
 *  NULL or on failure (the memory is given back). */
rtosal_threadx_timer_t *rtosal_threadx_timer_create_heap(TX_BYTE_POOL *pool,
                                                         rtosal_timer_fn_t fn, void *arg,
                                                         uint32_t period_ms, bool periodic);

/** End a timer made by _create_heap() as _delete_static(), then give its memory back: true
 *  when both succeeded. */
bool rtosal_threadx_timer_delete_heap(rtosal_threadx_timer_t *timer);

/** Start @p timer, or restart a running one: the next call one period from now. True when
 *  done; false for NULL or once delete has started. */
bool rtosal_threadx_timer_start(rtosal_threadx_timer_t *timer);

/** Stop @p timer (true also when stopped); a callback already due may still run (TIMERS.md).
 *  False for NULL or once delete has started. */
bool rtosal_threadx_timer_stop(rtosal_threadx_timer_t *timer);

/** Set the period: a running timer restarts with it from now, a stopped one uses it at its
 *  next start. False for 0, a period too large, NULL or once delete has started. */
bool rtosal_threadx_timer_set_period(rtosal_threadx_timer_t *timer, uint32_t period_ms);

/** Whether @p timer runs (tx_timer_info_get(); a one-shot that has fired doesn't); false for
 *  NULL. */
bool rtosal_threadx_timer_is_active(rtosal_threadx_timer_t *timer);
#endif

/* ---- Block pools: fixed-size blocks, RTOSAL_THREADX_POOL_ALIGN-aligned ------------------- */

/** A pool in @p storage of @p count blocks of @p block_size bytes in @p buffer of @p buffer_words
 *  (RTOSAL_THREADX_POOL_WORDS()); NULL for NULL, 0, a buffer too small or misaligned, failure. */
rtosal_threadx_pool_t *rtosal_threadx_pool_create_static(rtosal_threadx_pool_t *storage,
                                                         rtosal_threadx_pool_word_t *buffer,
                                                         uint32_t buffer_words,
                                                         uint32_t block_size, uint32_t count);

/** End a pool made by _create_static() (its blocks become invalid): true when done; false for
 *  NULL, while a thread waits in alloc, or a ThreadX error. Threads only. */
bool rtosal_threadx_pool_delete_static(rtosal_threadx_pool_t *pool);

/** As _create_static(), with the record and the buffer from @p byte_pool in one block
 *  (allocated with TX_NO_WAIT); NULL on failure (the memory is given back). */
rtosal_threadx_pool_t *rtosal_threadx_pool_create_heap(TX_BYTE_POOL *byte_pool,
                                                       uint32_t block_size, uint32_t count);

/** End a pool made by _create_heap() as _delete_static(), then give its memory back: true
 *  when both succeeded. */
bool rtosal_threadx_pool_delete_heap(rtosal_threadx_pool_t *pool);

/** A free block, waiting up to @p ms for one (as mutex_lock): the block, or NULL. Threads only
 *  (tx_application_define() with RTOSAL_NO_WAIT). */
void *rtosal_threadx_pool_alloc(rtosal_threadx_pool_t *pool, uint32_t ms);

/** A free block without waiting, for an interrupt or a timer callback: the block, or NULL. */
void *rtosal_threadx_pool_alloc_from_isr(rtosal_threadx_pool_t *pool);

/** Give @p block back: true when done; false for NULL or a pointer that isn't a block of
 *  @p pool. From a thread, an interrupt or a timer callback. */
bool rtosal_threadx_pool_free(rtosal_threadx_pool_t *pool, void *block);

/** The same as free, for an interrupt. */
bool rtosal_threadx_pool_free_from_isr(rtosal_threadx_pool_t *pool, void *block);

/** The free blocks now; 0 for NULL. */
uint32_t rtosal_threadx_pool_available(rtosal_threadx_pool_t *pool);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_THREADX_H */
