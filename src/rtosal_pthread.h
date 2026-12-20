/**
 * @file rtosal_pthread.h
 * @brief OpenRTOSAL with POSIX threads (Linux, macOS, other POSIX hosts): OpenRTOSAL's own
 *        mutex (with a timed lock, and recursive) as the lock, a condition variable with a
 *        flag as the wake, its wait, semaphores, queues, threads, and helpers that create
 *        them.
 *
 * Build: CMake links rtosal_pthread (which adds the threads library); elsewhere add
 * rtosal_pthread.c and src/ to the build, and the threads library. A file that includes this
 * header in a strict C99 build defines _POSIX_C_SOURCE 200809L before any include.
 *
 * Usage, the lock and the wake:
 *
 *   static rtosal_pthread_mutex_t s_mutex;
 *   static rtosal_pthread_wake_t s_wake;
 *   rtosal_pthread_wake_t *wake;
 *
 *   owlink_set_lock(&wifi, rtosal_pthread_lock, rtosal_pthread_mutex_create_static(&s_mutex));
 *   wake = rtosal_pthread_wake_create_static(&s_wake);
 *   if (wake != NULL)                                  // a NULL wake would make wait spin
 *   {
 *     <library>_set_wake(rtosal_pthread_wake, wake);
 *   }
 *   for (;;)                                           // in the thread that waits
 *   {
 *     if (rtosal_pthread_wait(wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating: _create_static(&storage) in memory you give, _create_heap() where the helper
 * allocates it (with malloc()); NULL on failure. End each object with its own pair:
 * _delete_static for _create_static, _delete_heap for _create_heap. Create an object once;
 * end it only when no thread holds or waits on it and after the library has let go of it.
 * The mutex, the semaphore, the queue and the wake must come from these helpers (the wake's
 * condition variable is set to the monotonic clock there), and the thread records from the
 * thread helpers.
 *
 * The mutex (MUTEXES.md) is OpenRTOSAL's own: a pthread mutex and a condition variable, an
 * owner and a depth. Only a mutex made by rtosal_pthread_mutex_create_static() / _heap() (or
 * the recursive helpers) works: since 0.3.0 the lock no longer takes a raw pthread_mutex_t.
 * Each call first checks the object's first 4 bytes (read with memcpy()) for the mutex's own
 * value and returns false otherwise, so a raw pthread_mutex_t, or a mutex ended by
 * _delete_static(), is refused in practice: not by guarantee (those bytes could hold any
 * value), and only while the memory still exists (using a mutex after _delete_heap() is a
 * use-after-free). The semaphore and the queue have values of their own, so neither passes
 * as a mutex. A second lock by the owner of a plain mutex returns false at once (no
 * deadlock); a recursive mutex counts it, up to UINT32_MAX locks, each needing its own
 * unlock. An unlock by a thread that doesn't hold it returns false. No priority inheritance.
 * Delete returns false while the mutex is held or a thread waits on it.
 *
 *   static rtosal_pthread_mutex_t s_m;
 *   rtosal_pthread_mutex_t *m = rtosal_pthread_mutex_create_static(&s_m);
 *
 *   if (rtosal_pthread_mutex_lock(m, 100U))                   // up to 100 ms
 *   {
 *     ...
 *     (void)rtosal_pthread_mutex_unlock(m);
 *   }
 *
 * Calls that wait take ms: RTOSAL_NO_WAIT (0) doesn't wait, RTOSAL_WAIT_FOREVER waits until
 * done, anything else up to that many milliseconds. Side by side with rtosal_pthread_wait():
 * there 0 still sleeps a millisecond, and there is no forever (0xFFFFFFFF is about 49.7
 * days); here rtosal_pthread_queue_receive(q, &m, <library>_poll()) returns at once when the
 * poll returns 0. Deadlines are on CLOCK_MONOTONIC. macOS has no pthread_condattr_setclock():
 * there they are on CLOCK_REALTIME, so a step of the wall clock can lengthen or shorten one
 * wait. A wait that ends in an error other than its timeout returns false. Every function
 * here is declared on every POSIX build (no configuration gates); none may be called from an
 * interrupt (on a host: a signal handler). Tested on Linux.
 *
 * Semaphores (SEMAPHORES.md), binary (max 1) and counting:
 *
 *   rtosal_pthread_semaphore_t *s = rtosal_pthread_semaphore_create_heap(1U, 0U);
 *   (void)rtosal_pthread_semaphore_give(s);                    // false at max
 *   if (rtosal_pthread_semaphore_take(s, 100U)) { ... }        // up to 100 ms
 *
 * max 0, initial above max, or NULL storage give NULL. They are OpenRTOSAL's own (macOS has
 * no unnamed sem_t). A host has no _give_from_isr.
 *
 * Queues (QUEUES.md): length items of item_size bytes, copied in and out, first in first out:
 *
 *   static rtosal_pthread_queue_t s_queue;
 *   static unsigned char s_items[8U * sizeof(msg_t)];
 *   rtosal_pthread_queue_t *q = rtosal_pthread_queue_create_static(&s_queue, s_items,
 *                                                                 sizeof(msg_t), 8U);
 *   (void)rtosal_pthread_queue_send(q, &msg, RTOSAL_NO_WAIT);           // a producer
 *   if (rtosal_pthread_queue_receive(q, &msg, RTOSAL_WAIT_FOREVER))     // the consumer
 *   { ... }
 *
 * item_size or length 0, NULL storage or buffer, or item_size * length (for _heap, plus the
 * control block) above UINT32_MAX give NULL, with nothing allocated. A NULL item gives
 * false. Peek copies the oldest item without taking it and never waits. Reset only while no
 * thread is blocked sending: such a sender would then send into the emptied queue. Delete
 * returns false while a thread waits on the queue. A host has no _send_from_isr.
 *
 * The queue wake (rtosal_wake_fn_t) sends arg->item to arg->queue without waiting; it does
 * nothing for a NULL arg, queue or item, and drops the item when the queue is full (queue
 * wakes pile up, up to length). Keep the rtosal_pthread_queue_wake_t and its item alive
 * while a library holds the hook, and treat any item received as a reason to poll:
 *
 *   static rtosal_pthread_queue_wake_t s_qwake;      // .queue = q, .item = &s_poll_msg
 *
 *   <library>_set_wake(rtosal_pthread_queue_wake, &s_qwake);
 *   for (;;)                                         // in the thread that polls
 *   {
 *     if (rtosal_pthread_queue_receive(q, &msg, <library>_poll()))
 *     {
 *       ...                                          // handle msg unless it is the poll's
 *     }
 *   }
 *
 * Threads (THREADS.md):
 *
 *   static void worker(void *arg) { ... }            // returning ends the thread
 *
 *   rtosal_pthread_thread_t *t = rtosal_pthread_thread_create_heap(0U, worker, &ctx, 0,
 *                                                                  NULL);
 *   if (rtosal_pthread_thread_join(t))              // waits until worker() has returned
 *   {
 *     (void)rtosal_pthread_thread_delete_heap(t);
 *   }
 *
 * Join waits until the thread has ended; joining again returns true again, several threads
 * may join one at once, and joining yourself returns false. Delete releases a thread once it
 * has ended: a thread can't be stopped safely here, so delete returns false (and releases
 * nothing) while it runs, and from inside the thread itself; delete only after every join
 * has returned. The priority is under the creating thread's policy and within
 * sched_get_priority_min() .. _max() of that policy (Linux's SCHED_OTHER: only 0); out of
 * range, create gives NULL and set_priority false. The name is ignored. A static stack must
 * be at least PTHREAD_STACK_MIN (128 KiB on arm64 Linux) and page-aligned (glibc doesn't
 * check); stack_bytes 0 gives NULL for _create_static, and the system's default stack for
 * _create_heap. self() is NULL in a thread OpenRTOSAL didn't create. POSIX has no suspend or
 * resume.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_PTHREAD_H
#define RTOSAL_PTHREAD_H

#include <pthread.h>
#include "rtosal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Storage for a mutex: OpenRTOSAL's own; only its helpers set it up. */
typedef struct
{
  uint32_t magic;        /* first: the check that this is a live mutex */
  pthread_mutex_t lock;  /* guards the fields below */
  pthread_cond_t cond;   /* signalled when the mutex becomes free */
  pthread_t owner;       /* meaningful only while depth > 0 */
  uint32_t depth;        /* 0: free */
  uint32_t waiters;      /* threads waiting on cond */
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

/** A thread's record (the handle). */
typedef struct
{
  pthread_t id;          /* written by pthread_create() in the creator */
  rtosal_thread_fn_t entry;
  void *arg;
  bool ended;            /* under lock: the entry has returned */
  pthread_mutex_t lock;
  pthread_cond_t cond;   /* broadcast when ended */
} rtosal_pthread_thread_t;

/* ---- The lock, the wake and the wait ------------------------------------------------- */

/** The lock (rtosal_lock_fn_t): @p mutex is an rtosal_pthread_mutex_t * made by a helper.
 *  take: rtosal_pthread_mutex_lock(mutex, RTOSAL_WAIT_FOREVER); else
 *  rtosal_pthread_mutex_unlock(mutex). False for NULL, an object that isn't a live mutex, a
 *  plain mutex its owner locks again, an unlock by a thread that doesn't hold it, or an
 *  error. */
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

/* ---- Mutexes ------------------------------------------------------------------------- */

/** Lock @p mutex, waiting up to @p ms (RTOSAL_NO_WAIT: try once; RTOSAL_WAIT_FOREVER: until
 *  held): true if locked; false if not in time, NULL, not a live mutex, a plain mutex its
 *  owner locks again, a recursive one at UINT32_MAX, or an error. */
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

/* ---- Semaphores ---------------------------------------------------------------------- */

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

/* ---- Queues -------------------------------------------------------------------------- */

/** A queue with its control block in @p storage and its items in @p buffer (item_size *
 *  length bytes); NULL by the rules above. */
rtosal_pthread_queue_t *rtosal_pthread_queue_create_static(rtosal_pthread_queue_t *storage,
                                                           void *buffer, uint32_t item_size,
                                                           uint32_t length);

/** End a queue made by _create_static(): true when it ended; false while a thread waits. */
bool rtosal_pthread_queue_delete_static(rtosal_pthread_queue_t *queue);

/** A queue from one malloc() (control block and items); NULL by the rules above. */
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

/* ---- Threads ------------------------------------------------------------------------- */

/** A thread with its record in @p storage and its stack in @p stack (@p stack_bytes),
 *  running entry(arg) at once at @p priority; @p name is ignored. NULL for NULL storage,
 *  stack or entry, stack_bytes 0, a priority out of range, or on failure. */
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

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_PTHREAD_H */
