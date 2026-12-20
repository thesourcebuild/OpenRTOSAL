/**
 * @file rtosal_threadx.h
 * @brief OpenRTOSAL on ThreadX (Eclipse ThreadX): a mutex as the lock, a semaphore with a
 *        ceiling of 1 as the wake, its wait, helpers that create both, a mutex lock with a
 *        timeout, the recursive mutex, semaphores, queues and threads.
 *
 * ThreadX's own API is prefixed tx_ and its types TX_ ("tx" stands for ThreadX). With the
 * helpers and the rtosal_threadx_* types below, your code needs no tx_ call to create and use
 * these objects; the _heap helpers take a byte pool you create (tx_byte_pool_create()), and a
 * queue's buffer and a thread's stack are arrays of ThreadX's ULONG.
 *
 * Build: CMake links rtosal_threadx; elsewhere add rtosal_threadx.c and src/ to the build.
 *
 * Usage, the lock and the wake:
 *
 *   static rtosal_threadx_mutex_t s_mutex;
 *   static rtosal_threadx_wake_t s_wake;
 *   rtosal_threadx_wake_t *wake;
 *
 *   // in the thread that waits (a library that tests the lock needs a running thread):
 *   owlink_set_lock(&wifi, rtosal_threadx_lock, rtosal_threadx_mutex_create_static(&s_mutex));
 *   wake = rtosal_threadx_wake_create_static(&s_wake);
 *   if (wake != NULL)                                    // a NULL wake would make wait spin
 *   {
 *     <library>_set_wake(rtosal_threadx_wake, wake);
 *   }
 *   for (;;)
 *   {
 *     if (rtosal_threadx_wait(wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating: _static = memory you give; _heap = the helper allocates it, here from a ThreadX
 * byte pool you pass (so "heap" means that pool). _create_static(&storage, ...) and
 * _create_heap(pool, ...) give the object, or NULL on failure (a _heap helper then gives the
 * memory back). End each object with its own pair: _delete_static for _create_static,
 * _delete_heap for _create_heap (which frees only after ThreadX deleted the object). Create
 * an object once (ThreadX refuses a second create on the same storage); end it only when no
 * thread holds or waits on it and after every library has let go of it. Every function
 * below is always declared: no ThreadX setting removes one.
 *
 * Which objects must come from these helpers: the semaphore and the queue (their records
 * hold the maximum and the item size) and the thread (its record holds the entry). A mutex
 * or a wake object made with tx_mutex_create() or tx_semaphore_create() works too.
 *
 * Timeouts: mutex_lock, recursive_mutex_lock, semaphore_take, queue_send and queue_receive
 * take milliseconds: RTOSAL_NO_WAIT (0) is TX_NO_WAIT, RTOSAL_WAIT_FOREVER is
 * TX_WAIT_FOREVER, anything else is rounded up to ticks, at least one, below
 * TX_WAIT_FOREVER. rtosal_threadx_wait() keeps its own rules: 0 still sleeps one tick (so a
 * poll loop never spins) and there is no "forever" (0xFFFFFFFF ms is its longest finite
 * wait); so queue_receive(q, &m, <library>_poll()) doesn't block when the poll returns 0.
 * Milliseconds become ticks with TX_TIMER_TICKS_PER_SECOND (100 unless the build defines
 * it): it must match the rate the port really ticks at.
 *
 * In tx_application_define() (before the scheduler runs) creating anything is allowed.
 * Thread join, delete and set_priority return false there and thread_self() returns NULL:
 * the adapter checks tx_thread_identify() itself. Everything else ThreadX refuses there, it
 * refuses through its error checking: every _delete_* of a mutex, wake, semaphore or queue
 * (TX_CALLER_ERROR: false, nothing freed), and every lock, take, send or receive that would
 * wait (TX_WAIT_ERROR: false). A build that defines TX_DISABLE_ERROR_CHECKING loses those
 * checks, and the calls are then undefined in tx_application_define() and in an interrupt:
 * don't make them there. That build also loses ThreadX's checks of handles (a deleted or
 * never created object) and of a stack below TX_MINIMUM_STACK.
 *
 * The lock and the mutex: tx_mutex_get() / tx_mutex_put(), priority inheritance
 * (TX_INHERIT). The lock is mutex_lock(m, RTOSAL_WAIT_FOREVER) / mutex_unlock(m); in your own
 * code the mutex can also be locked with a timeout:
 *
 *   if (rtosal_threadx_mutex_lock(&s_mutex, 50U))                  // waits up to 50 ms
 *   {
 *     ...
 *     (void)rtosal_threadx_mutex_unlock(&s_mutex);
 *   }
 *
 * A ThreadX mutex is always recursive: its owner may lock it again (true, with no limit
 * checked) and each lock needs its own unlock; a library that never nests its lock doesn't
 * notice. rtosal_threadx_recursive_mutex_t is therefore the same type, and every recursive_*
 * function (rtosal_threadx_recursive_lock, the hook, too) calls the plain one. Unlocking a
 * mutex the caller doesn't own gives false (TX_NOT_OWNED). When a thread ends or is deleted
 * holding a mutex, ThreadX releases it.
 *
 * The wake puts the semaphore with a ceiling of 1 (tx_semaphore_ceiling_put()), so wakes
 * never pile up; it is allowed from an interrupt.
 *
 * Semaphores, binary (max 1) and counting:
 *
 *   static rtosal_threadx_semaphore_t s_items;
 *   rtosal_threadx_semaphore_t *items;
 *
 *   items = rtosal_threadx_semaphore_create_static(&s_items, 8U, 0U);     // max 8, empty
 *   (void)rtosal_threadx_semaphore_give(items);                    // or _give_from_isr()
 *   if (rtosal_threadx_semaphore_take(items, 100U))                // waits up to 100 ms
 *   {
 *     ...
 *   }
 *
 * Give is tx_semaphore_ceiling_put() with the semaphore's max (false at the max:
 * TX_CEILING_EXCEEDED); give and give_from_isr are allowed from an interrupt, take is for
 * threads (in tx_application_define() only with RTOSAL_NO_WAIT). Create gives NULL for max 0
 * or initial above max. Count is tx_semaphore_info_get()'s count (0 for NULL).
 *
 * Queues: up to length items of item_size bytes, copied in and out, first in first out.
 *
 *   typedef struct { uint8_t kind; uint16_t value; } msg_t;
 *   static rtosal_threadx_queue_t s_queue;
 *   static ULONG s_queue_buf[RTOSAL_THREADX_QUEUE_WORDS(sizeof(msg_t), 8U)];
 *   rtosal_threadx_queue_t *q;
 *   msg_t m = { 1U, 42U };
 *
 *   q = rtosal_threadx_queue_create_static(&s_queue, s_queue_buf, (uint32_t)sizeof(msg_t),
 *                                          8U);
 *   (void)rtosal_threadx_queue_send(q, &m, RTOSAL_NO_WAIT);
 *   if (rtosal_threadx_queue_receive(q, &m, RTOSAL_WAIT_FOREVER))
 *   {
 *     ...
 *   }
 *
 * ThreadX moves whole ULONG words, 1 to TX_QUEUE_MESSAGE_MAX_SIZE (16 unless the build
 * defines it) per message, so item_size is rounded up to words and every send and receive
 * copies through a local buffer of TX_QUEUE_MESSAGE_MAX_SIZE ULONGs on the caller's stack
 * (the rounding's tail zeroed): any item_size from 1 to TX_QUEUE_MESSAGE_MAX_SIZE *
 * sizeof(ULONG) bytes works (64 with a 32-bit ULONG); bigger gives NULL. The buffer is ULONG
 * (so a byte array can't be passed by mistake) of RTOSAL_THREADX_QUEUE_WORDS(item_size,
 * length) words. Limits, else NULL: item_size and length not 0; item_size * length (for
 * _heap plus the record) fits uint32_t; the words times length times sizeof(ULONG) (for
 * _heap plus the record) fits ULONG. _heap takes the record and the buffer from the pool in
 * one block.
 *
 * - send (tx_queue_send()) and receive (tx_queue_receive()): false when still full or still
 *   empty after the timeout, for a NULL queue or item, or a ThreadX error.
 * - send_from_isr is send without waiting, for an interrupt; rtosal_threadx_queue_wake may
 *   run in an interrupt too. Receive, count, reset, create and delete are for threads.
 * - There is no peek: ThreadX has none.
 * - count is tx_queue_info_get()'s count (0 for NULL).
 * - reset is tx_queue_flush(): only when no thread is blocked sending. ThreadX resumes
 *   blocked senders with success and throws their items away: their send returns true and
 *   the item is lost.
 * - End a queue only when no thread is blocked on it and every library holding a queue wake
 *   on it has let go.
 *
 * The queue wake (rtosal_wake_fn_t) sends arg->item to arg->queue without waiting; keep the
 * rtosal_threadx_queue_wake_t and the item alive while a library holds the hook. Wakes pile
 * up, up to length; when the queue is full the wake's item is dropped. So the receiver
 * treats any item it receives as a reason to poll the library:
 *
 *   static const msg_t s_poll_msg = { 0U, 0U };
 *   static rtosal_threadx_queue_wake_t s_qwake;
 *
 *   s_qwake.queue = q;
 *   s_qwake.item = &s_poll_msg;
 *   <library>_set_wake(rtosal_threadx_queue_wake, &s_qwake);
 *   for (;;)
 *   {
 *     if (rtosal_threadx_queue_receive(q, &m, RTOSAL_WAIT_FOREVER))
 *     {
 *       handle(&m);                                 // your own message, or the wake's
 *       (void)<library>_poll();                     // any item: poll the library too
 *     }
 *   }
 *
 * Threads: entry(arg) runs in a new thread (rtosal_thread_fn_t); returning from it ends the
 * thread.
 *
 *   static rtosal_threadx_thread_t s_worker;
 *   static ULONG s_worker_stack[1024];
 *   rtosal_threadx_thread_t *worker;
 *
 *   worker = rtosal_threadx_thread_create_static(&s_worker, s_worker_stack,
 *                                                (uint32_t)sizeof(s_worker_stack), work,
 *                                                &ctx, 10U, "worker");
 *   ...
 *   if (rtosal_threadx_thread_join(worker))              // waits until work() returned
 *   {
 *     (void)rtosal_threadx_thread_delete_static(worker);
 *   }
 *
 * - Priority: ThreadX's UINT, below TX_MAX_PRIORITIES (lower is more urgent), checked first
 *   (out of range gives NULL / false); the preemption threshold is set equal to it, with no
 *   time slice. set_priority is tx_thread_priority_change() (the threshold with it).
 * - Stack: a ULONG array, stack_bytes in bytes; 0 or a NULL stack gives NULL. A stack too
 *   small for the port stays the caller's error, as with tx_thread_create() (ThreadX's error
 *   checking refuses one below TX_MINIMUM_STACK). _heap takes the record and the stack from
 *   the pool in one block.
 * - Name: may be NULL. ThreadX keeps the pointer, not a copy: the string must outlive the
 *   thread. It is passed as (CHAR *)name unless the build defines TX_ENABLE_CONST_NAMES.
 * - Where: create in a running thread or in tx_application_define(), never in an interrupt.
 *   No thread function may be called from an interrupt or a timer's expiry function: there
 *   tx_thread_identify() gives the interrupted thread (or ThreadX's timer thread).
 * - Join, then delete. join waits until entry has returned (no timeout); joining again
 *   returns true again, several threads may join at once, and joining yourself returns
 *   false. Delete every thread, also after it has ended, and only after every join has
 *   returned, never while one waits. Deleting from inside the thread itself returns false.
 *   A thread that hasn't ended is stopped by delete (tx_thread_terminate(), then
 *   tx_thread_delete()): ThreadX releases the mutexes it held, but a semaphore it took as a
 *   lock stays taken and it may leave data half-written. After true the storage and stack
 *   may be reused (static) or are freed (heap). Deleting a thread twice is undefined.
 * - self: the calling thread's handle; NULL in a thread these helpers didn't create (one
 *   made with tx_thread_create(), say) and in tx_application_define().
 * - suspend / resume: tx_thread_suspend() / tx_thread_resume(). A thread suspended while it
 *   waits (in a sleep, on a queue, a mutex) stays waiting and is suspended when the wait
 *   ends; resuming it before then cancels that (true). Resuming a thread that isn't
 *   suspended gives false (TX_RESUME_ERROR), and so does suspending or resuming one that has
 *   ended.
 * - There is no sleep function: rtosal_threadx_wait() sleeps and can be woken.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_THREADX_H
#define RTOSAL_THREADX_H

#include "rtosal.h"
#include "tx_api.h"

#ifdef __cplusplus
extern "C" {
#endif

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
 *  argument, and the semaphore put when the entry has returned. */
typedef struct
{
  TX_THREAD thread;
  rtosal_thread_fn_t entry;
  void *arg;
  TX_SEMAPHORE done;
} rtosal_threadx_thread_t;

/* ---- The lock, the wake and the wait ----------------------------------------------------- */

/** The lock (rtosal_lock_fn_t): @p mutex is an rtosal_threadx_mutex_t *. Locks it with
 *  mutex_lock(mutex, RTOSAL_WAIT_FOREVER) when @p take, else unlocks it with
 *  mutex_unlock(mutex). */
bool rtosal_threadx_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p wake is the rtosal_threadx_wake_t * the waiting thread
 *  waits on. From a thread or an interrupt. */
void rtosal_threadx_wake(void *wake);

/** Sleep on @p wake until a wake or @p ms (rounded up to ticks, at least one): true when
 *  woken; false for NULL. */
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

/** Lock @p mutex, waiting up to @p ms (see Timeouts): true if locked (also again by its
 *  owner); false if not in time, for NULL, or a ThreadX error. Threads only. */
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

/** Take one, waiting up to @p ms (see Timeouts): true if taken. Threads only. */
bool rtosal_threadx_semaphore_take(rtosal_threadx_semaphore_t *sem, uint32_t ms);

/** The current count; 0 for NULL or a ThreadX error. */
uint32_t rtosal_threadx_semaphore_count(rtosal_threadx_semaphore_t *sem);

/* ---- Queues ------------------------------------------------------------------------------ */

/** A queue in @p storage of @p length items of @p item_size bytes, kept in @p buffer of
 *  RTOSAL_THREADX_QUEUE_WORDS(item_size, length) ULONGs; NULL for NULL, a size out of the
 *  limits above, or on failure. */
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

/** Empty @p queue (tx_queue_flush(); see reset above): true when done. */
bool rtosal_threadx_queue_reset(rtosal_threadx_queue_t *queue);

/** The queue wake (rtosal_wake_fn_t): @p arg is an rtosal_threadx_queue_wake_t *; sends its
 *  item without waiting (dropped when full); nothing for a NULL arg, queue or item. From a
 *  thread or an interrupt. */
void rtosal_threadx_queue_wake(void *arg);

/* ---- Threads (never from an interrupt) --------------------------------------------------- */

/** A thread in @p storage on @p stack of @p stack_bytes, running @p entry(@p arg) at once at
 *  @p priority, named @p name (kept, not copied; may be NULL): the handle, or NULL. */
rtosal_threadx_thread_t *rtosal_threadx_thread_create_static(rtosal_threadx_thread_t *storage,
                                                             ULONG *stack, uint32_t stack_bytes,
                                                             rtosal_thread_fn_t entry, void *arg,
                                                             UINT priority, const char *name);

/** End a thread made by _thread_create_static(), stopping it first if it hasn't ended: true
 *  when done; false for NULL, from the thread itself, in tx_application_define(), or a
 *  ThreadX error. */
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

/** Resume @p thread (tx_thread_resume()): true when done; false for NULL, a thread that
 *  isn't suspended (TX_RESUME_ERROR), or another error. */
bool rtosal_threadx_thread_resume(rtosal_threadx_thread_t *thread);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_THREADX_H */
