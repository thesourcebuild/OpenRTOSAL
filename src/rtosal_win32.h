/**
 * @file rtosal_win32.h
 * @brief OpenRTOSAL with Win32 threads (Windows Vista or later): OpenRTOSAL's own mutex (with
 *        a timed lock, and recursive) as the lock, an auto-reset event as the wake, its wait,
 *        semaphores, queues, threads, and helpers that create them.
 *
 * Build: CMake links rtosal_win32; elsewhere add rtosal_win32.c and src/ to the build.
 *
 * Usage, the lock and the wake:
 *
 *   static rtosal_win32_mutex_t s_lock;
 *   HANDLE wake;
 *
 *   owlink_set_lock(&wifi, rtosal_win32_lock, rtosal_win32_mutex_create_static(&s_lock));
 *   wake = rtosal_win32_wake_create_heap();            // an auto-reset event
 *   if (wake != NULL)                                  // a NULL wake would make wait spin
 *   {
 *     <library>_set_wake(rtosal_win32_wake, wake);
 *   }
 *   for (;;)                                           // in the thread that waits
 *   {
 *     if (rtosal_win32_wait(wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating: _static means memory you give; _heap means the helper allocates it (with
 * malloc(), or, for the wake event, Windows itself). _create_static(&storage) or
 * _create_heap() give the object, or NULL on failure. The wake is an event, always a kernel
 * object, so it has only _wake_create_heap() (CreateEventW()) and _wake_delete_heap()
 * (CloseHandle()); threads, whose stack Windows always allocates, have only the _heap pair.
 * End each object with its own pair: _delete_static for _create_static, _delete_heap for
 * _create_heap. Create an object once; end it only when no thread holds or waits on it and
 * after the library has let go of it. The mutex, the semaphore and the queue must come from
 * these helpers, and the thread records from the thread helpers; the wake may be any
 * auto-reset event.
 *
 * The mutex (MUTEXES.md) is OpenRTOSAL's own: an SRW lock and a condition variable, an owner
 * and a depth. Only a mutex made by rtosal_win32_mutex_create_static() / _heap() (or the
 * recursive helpers) works: since 0.3.0 the lock no longer takes a raw SRWLOCK, and
 * rtosal_win32_mutex_t m = SRWLOCK_INIT; still compiles but isn't a working lock. Each call
 * first checks the object's first 4 bytes (read with memcpy()) for the mutex's own value and
 * returns false otherwise, so a raw SRWLOCK, or a mutex ended by _delete_static(), is refused
 * in practice: not by guarantee (those bytes could hold any value), and only while the
 * memory still exists (using a mutex after _delete_heap() is a use-after-free). The semaphore
 * and the queue have values of their own, so neither passes as a mutex. Changed in 0.3.0: a
 * second lock by the owner of a plain mutex returns false at once (it used to deadlock), and
 * an unlock by a thread that doesn't hold it returns false (it used to be undefined). A
 * recursive mutex counts its owner's locks, up to UINT32_MAX, each needing its own unlock.
 * The owner is kept by thread id, and Windows reuses the id of a thread that has exited: a
 * mutex left locked by a thread that exited may look owned by a newer thread with its id. No
 * priority inheritance. Delete returns false while the mutex is held or a thread waits on it.
 *
 *   static rtosal_win32_mutex_t s_m;
 *   rtosal_win32_mutex_t *m = rtosal_win32_mutex_create_static(&s_m);
 *
 *   if (rtosal_win32_mutex_lock(m, 100U))                     // up to 100 ms
 *   {
 *     ...
 *     (void)rtosal_win32_mutex_unlock(m);
 *   }
 *
 * Calls that wait take ms: RTOSAL_NO_WAIT (0) doesn't wait, RTOSAL_WAIT_FOREVER waits until
 * done, anything else up to that many milliseconds, against GetTickCount64() (whose ticks
 * are about 15.6 ms, so a wait can end up to a tick early or late). Side by side with
 * rtosal_win32_wait(): there 0 still sleeps a millisecond, and there is no forever
 * (0xFFFFFFFF is about 49.7 days); here rtosal_win32_queue_receive(q, &m, <library>_poll())
 * returns at once when the poll returns 0. A wait that ends in an error other than its
 * timeout returns false. Every function here is declared on every Win32 build (no
 * configuration gates); none may be called from an interrupt (on a host: an APC or a
 * signal handler).
 *
 * Semaphores (SEMAPHORES.md), binary (max 1) and counting:
 *
 *   rtosal_win32_semaphore_t *s = rtosal_win32_semaphore_create_heap(1U, 0U);
 *   (void)rtosal_win32_semaphore_give(s);                      // false at max
 *   if (rtosal_win32_semaphore_take(s, 100U)) { ... }          // up to 100 ms
 *
 * max 0, initial above max, or NULL storage give NULL. They are OpenRTOSAL's own (a Win32
 * semaphore can't report its count). A host has no _give_from_isr.
 *
 * Queues (QUEUES.md): length items of item_size bytes, copied in and out, first in first out:
 *
 *   static rtosal_win32_queue_t s_queue;
 *   static unsigned char s_items[8U * sizeof(msg_t)];
 *   rtosal_win32_queue_t *q = rtosal_win32_queue_create_static(&s_queue, s_items,
 *                                                             sizeof(msg_t), 8U);
 *   (void)rtosal_win32_queue_send(q, &msg, RTOSAL_NO_WAIT);             // a producer
 *   if (rtosal_win32_queue_receive(q, &msg, RTOSAL_WAIT_FOREVER))       // the consumer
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
 * wakes pile up, up to length). Keep the rtosal_win32_queue_wake_t and its item alive while
 * a library holds the hook, and treat any item received as a reason to poll:
 *
 *   static rtosal_win32_queue_wake_t s_qwake;        // .queue = q, .item = &s_poll_msg
 *
 *   <library>_set_wake(rtosal_win32_queue_wake, &s_qwake);
 *   for (;;)                                         // in the thread that polls
 *   {
 *     if (rtosal_win32_queue_receive(q, &msg, <library>_poll()))
 *     {
 *       ...                                          // handle msg unless it is the poll's
 *     }
 *   }
 *
 * Threads (THREADS.md):
 *
 *   static void worker(void *arg) { ... }            // returning ends the thread
 *
 *   rtosal_win32_thread_t *t = rtosal_win32_thread_create_heap(0U, worker, &ctx,
 *                                                              THREAD_PRIORITY_NORMAL, NULL);
 *   if (rtosal_win32_thread_join(t))                // waits until worker() has returned
 *   {
 *     (void)rtosal_win32_thread_delete_heap(t);
 *   }
 *
 * Join waits until the thread has ended; joining again returns true again, several threads
 * may join one at once, and joining yourself returns false. Delete releases a thread once it
 * has ended: a thread can't be stopped safely here, so delete returns false (and releases
 * nothing) while it runs, and from inside the thread itself; delete only after every join
 * has returned. The priority is one of the documented THREAD_PRIORITY_ values, from
 * THREAD_PRIORITY_IDLE to THREAD_PRIORITY_TIME_CRITICAL; any other value gives NULL or false.
 * stack_bytes 0 gives the default stack. The name is ignored. self() is NULL in a thread
 * OpenRTOSAL didn't create. Suspend returns once the thread has really stopped
 * (SuspendThread(), then GetThreadContext()); suspends nest (each needs its own resume), and
 * a thread suspended while it holds a lock, even the C runtime's heap lock, deadlocks
 * whoever needs that lock next. Resuming a thread that isn't suspended returns true and does
 * nothing.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_WIN32_H
#define RTOSAL_WIN32_H

#include <windows.h>
#include "rtosal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Storage for a mutex: OpenRTOSAL's own; only its helpers set it up. */
typedef struct
{
  uint32_t magic;           /* first: the check that this is a live mutex */
  SRWLOCK lock;             /* guards the fields below */
  CONDITION_VARIABLE cond;  /* woken when the mutex becomes free */
  DWORD owner;              /* thread id; meaningful only while depth > 0 */
  uint32_t depth;           /* 0: free */
  uint32_t waiters;         /* threads waiting on cond */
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

/** A thread's record (the handle). */
typedef struct
{
  HANDLE thread;
  rtosal_thread_fn_t entry;
  void *arg;
  volatile LONG cancel;     /* set when creation fails: the thread returns at once */
} rtosal_win32_thread_t;

/* ---- The lock, the wake and the wait ------------------------------------------------- */

/** The lock (rtosal_lock_fn_t): @p mutex is an rtosal_win32_mutex_t * made by a helper.
 *  take: rtosal_win32_mutex_lock(mutex, RTOSAL_WAIT_FOREVER); else
 *  rtosal_win32_mutex_unlock(mutex). False for NULL, an object that isn't a live mutex, a
 *  plain mutex its owner locks again, an unlock by a thread that doesn't hold it, or an
 *  error. */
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

/* ---- Mutexes ------------------------------------------------------------------------- */

/** Lock @p mutex, waiting up to @p ms (RTOSAL_NO_WAIT: try once; RTOSAL_WAIT_FOREVER: until
 *  held): true if locked; false if not in time, NULL, not a live mutex, a plain mutex its
 *  owner locks again, a recursive one at UINT32_MAX, or an error. */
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

/* ---- Semaphores ---------------------------------------------------------------------- */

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

/* ---- Queues -------------------------------------------------------------------------- */

/** A queue with its control block in @p storage and its items in @p buffer (item_size *
 *  length bytes); NULL by the rules above. */
rtosal_win32_queue_t *rtosal_win32_queue_create_static(rtosal_win32_queue_t *storage,
                                                       void *buffer, uint32_t item_size,
                                                       uint32_t length);

/** End a queue made by _create_static(): true when it ended; false while a thread waits. */
bool rtosal_win32_queue_delete_static(rtosal_win32_queue_t *queue);

/** A queue from one malloc() (control block and items); NULL by the rules above. */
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

/* ---- Threads ------------------------------------------------------------------------- */

/** A thread with its record from malloc() and its stack from Windows (@p stack_bytes, 0: the
 *  default size), running entry(arg) at once at @p priority; @p name is ignored. NULL for a
 *  NULL entry, a priority that isn't a documented THREAD_PRIORITY_ value, or on failure. */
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

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_WIN32_H */
