/**
 * @file rtosal_zephyr.h
 * @brief OpenRTOSAL on Zephyr: a k_mutex as the lock, a k_sem of limit 1 as the wake, its
 *        wait; the timed and recursive mutex, semaphores (k_sem), queues (k_msgq) and threads
 *        (k_thread); and helpers that create them.
 *
 * Build: target_sources(app PRIVATE <OpenRTOSAL>/src/rtosal_zephyr.c) and
 * target_include_directories(app PRIVATE <OpenRTOSAL>/src) in the application's
 * CMakeLists.txt.
 *
 * Usage (the lock and the wake):
 *
 *   static rtosal_zephyr_mutex_t s_mutex;
 *   static rtosal_zephyr_wake_t s_wake;
 *   rtosal_zephyr_wake_t *wake;
 *
 *   // in the thread that waits:
 *   owlink_set_lock(&wifi, rtosal_zephyr_lock, rtosal_zephyr_mutex_create_static(&s_mutex));
 *   wake = rtosal_zephyr_wake_create_static(&s_wake);
 *   if (wake != NULL)                                // a NULL wake would make wait spin
 *   {
 *     <library>_set_wake(rtosal_zephyr_wake, wake);
 *   }
 *   for (;;)
 *   {
 *     if (rtosal_zephyr_wait(wake, owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating (CREATING_OBJECTS.md): _create_static(&storage) makes an object in memory the
 * caller gives (k_mutex_init(), k_sem_init(), k_msgq_init(), k_thread_create());
 * _create_heap() makes one in memory the helper allocates from Zephyr's system heap
 * (k_malloc(); a thread's record with k_aligned_alloc() and its stack with
 * k_thread_stack_alloc()). The _heap helpers exist only when the build has that heap
 * (RTOSAL_ZEPHYR_HAS_HEAP: K_HEAP_MEM_POOL_SIZE above 0, which is CONFIG_HEAP_MEM_POOL_SIZE
 * plus what subsystems add, with CONFIG_KERNEL_MEM_POOL); the heap thread needs more
 * (Threads, below). NULL on failure. With CONFIG_USERSPACE a k_malloc'd object is not a kernel
 * object: the _heap helpers are for kernel-mode threads only. End each object with its own
 * pair: _delete_static for _create_static, _delete_heap for _create_heap. The mutex's, the
 * wake's and the semaphore's _delete_static have nothing to end (Zephyr keeps no list of
 * them): they return true (false for NULL). Create an object once; end it only when no
 * thread holds or waits on it and after every library has let go of it.
 *
 * The wake: k_sem_give() is allowed from an interrupt, so the one wake serves both contexts.
 * A library that tests the lock when it is given one is handed it from a thread with the
 * kernel running.
 *
 * Timeouts: calls that wait take ms: RTOSAL_NO_WAIT is K_NO_WAIT, RTOSAL_WAIT_FOREVER is
 * K_FOREVER, anything else is K_MSEC(ms), which Zephyr rounds up to ticks (at least one).
 * Without CONFIG_TIMEOUT_64BIT a timeout is a signed 32-bit tick count, so a finite wait is
 * kept below INT32_MAX ticks of CONFIG_SYS_CLOCK_TICKS_PER_SEC: it never becomes K_FOREVER,
 * but a longer one ends early. rtosal_zephyr_wait() keeps its own rules: there 0 still sleeps
 * a tick, and 0xFFFFFFFF is the longest finite wait, not "forever". So
 * rtosal_zephyr_queue_receive(q, &m, <library>_poll()) doesn't block when the poll returns 0,
 * where rtosal_zephyr_wait(wake, 0) sleeps a tick.
 *
 * Mutexes (MUTEXES.md): rtosal_zephyr_mutex_lock(m, ms) / _unlock(m); the hook lock is
 * lock(m, RTOSAL_WAIT_FOREVER) / unlock(m). A k_mutex has priority inheritance and is always
 * recursive: its owner may lock it again (true), and each lock needs its own unlock (the
 * depth is not checked for overflow). So the recursive mutex is the same object:
 * rtosal_zephyr_recursive_mutex_t is the mutex type, and every rtosal_zephyr_recursive_* name
 * is a real function that calls the plain one (each has an address; recursive_lock is an
 * rtosal_lock_fn_t). An unlock by a thread that doesn't hold the mutex (-EPERM), or of a
 * mutex nobody holds (-EINVAL), returns false. Those two, and the queue's -EBUSY below, are
 * Zephyr's runtime checks (CHECKIF): with CONFIG_ASSERT_ON_ERRORS they assert instead, and
 * with CONFIG_NO_RUNTIME_CHECKS they are skipped (the call then goes ahead). Threads only.
 *
 *   static rtosal_zephyr_mutex_t s_m;
 *   rtosal_zephyr_mutex_t *m = rtosal_zephyr_mutex_create_static(&s_m);
 *
 *   if (rtosal_zephyr_mutex_lock(m, 100U))           // up to 100 ms
 *   {
 *     ...
 *     (void)rtosal_zephyr_mutex_unlock(m);
 *   }
 *
 * Semaphores (SEMAPHORES.md): binary (max 1) and counting, a k_sem (k_sem_init(s, initial,
 * max)): max 1 .. K_SEM_MAX_LIMIT and initial at most max, else NULL. k_sem_give() at the
 * limit silently does nothing, so give holds a lock of OpenRTOSAL's (a k_spinlock: a real
 * lock across CPUs on SMP, interrupts masked on one core) around "count below the limit, then
 * k_sem_give()", and returns false at the limit. That is atomic only against gives through
 * OpenRTOSAL, and it reads the k_sem's limit field. In a thread the whole is also wrapped in
 * k_sched_lock() / k_sched_unlock(), so a woken higher-priority taker runs as soon as give
 * returns; in an interrupt (k_is_in_isr()) there is no scheduler lock, and the interrupt's
 * exit reschedules. give checks the context itself, so give and give_from_isr are the same
 * code; give_from_isr is the name every adapter has for interrupts. Under CONFIG_USERSPACE
 * give is for kernel-mode threads. take waits (threads only); count is k_sem_count_get().
 *
 *   static rtosal_zephyr_semaphore_t s_s;
 *   rtosal_zephyr_semaphore_t *s = rtosal_zephyr_semaphore_create_static(&s_s, 1U, 0U);
 *
 *   (void)rtosal_zephyr_semaphore_give_from_isr(s);  // in an interrupt
 *   if (rtosal_zephyr_semaphore_take(s, RTOSAL_WAIT_FOREVER))  // in a thread
 *   {
 *     ...
 *   }
 *
 * Queues (QUEUES.md): up to length items of item_size bytes each, copied in and out, first
 * in first out; a k_msgq. item_size and length 1 or more, and item_size * length (for
 * _create_heap plus sizeof(struct k_msgq)) within uint32_t, else NULL; nothing is allocated
 * before those checks. The static buffer holds item_size * length bytes and needs no
 * alignment (Zephyr's kernel.h says so); the heap queue is one k_malloc() for the k_msgq and
 * its buffer, then k_msgq_init() (not k_msgq_alloc_init(), which takes the calling thread's
 * resource pool). send_from_isr (K_NO_WAIT) and the queue wake may run in an interrupt; a
 * waiting send from an interrupt hits a kernel assert. Receive, peek, count, reset, create
 * and delete are for threads. A NULL queue or item gives false (count gives 0). Reset
 * (k_msgq_purge()) empties the queue; reset only when no thread is blocked sending: Zephyr
 * wakes every blocked sender, and their sends return false. End a queue only when no thread
 * waits on it and every library holding a queue wake on it has let go: k_msgq_cleanup()
 * returns -EBUSY while a thread waits, and _delete_* then returns false (a CHECKIF, as above).
 * Without CONFIG_KERNEL_MEM_POOL, Zephyr's k_msgq_cleanup() doesn't link (it calls k_free(),
 * which that pool provides), so there _delete_static can't ask and returns true.
 *
 *   static rtosal_zephyr_queue_t s_q;
 *   static char s_q_buf[sizeof(struct msg) * 8U];
 *   rtosal_zephyr_queue_t *q =
 *       rtosal_zephyr_queue_create_static(&s_q, s_q_buf, sizeof(struct msg), 8U);
 *   struct msg in, out;
 *
 *   (void)rtosal_zephyr_queue_send(q, &in, RTOSAL_NO_WAIT);
 *   if (rtosal_zephyr_queue_receive(q, &out, RTOSAL_WAIT_FOREVER))
 *   {
 *     ...
 *   }
 *
 * The queue wake: rtosal_zephyr_queue_wake(&arg) sends arg.item to arg.queue without
 * waiting, from a thread or an interrupt. It has the wake hook's shape, so it passes to any
 * library's set-wake call with &arg, which the caller keeps alive, with its item, while the
 * library holds it. A NULL arg, queue or item does nothing. When the queue is full the wake
 * item is dropped, so the receiver treats any item it receives as a reason to poll the
 * library. Wakes pile up, up to length.
 *
 *   static rtosal_zephyr_queue_wake_t s_qw;
 *   static const struct msg s_poll = { MSG_POLL };
 *
 *   s_qw.queue = q;
 *   s_qw.item = &s_poll;
 *   <library>_set_wake(rtosal_zephyr_queue_wake, &s_qw);
 *   for (;;)
 *   {
 *     if (rtosal_zephyr_queue_receive(q, &out, <library>_poll()))
 *     {
 *       ...                                          // any item: the library polls next
 *     }
 *   }
 *
 * Threads (THREADS.md): a thread runs entry(arg) and ends when entry returns. Join, then
 * delete: rtosal_zephyr_thread_join() (k_thread_join(K_FOREVER)) waits until the thread has
 * ended; it may be repeated, and several threads may join one at once. The owner then
 * deletes the thread, also after it has ended, and only after every join has returned.
 * Delete from inside the thread itself, and a join of yourself, return false. Deleting a
 * thread that hasn't ended stops it (k_thread_abort()); a thread stopped this way may hold a
 * lock or leave data half-written. After delete_static returns true the storage and the
 * stack may be reused; delete_heap frees them. The handle is the record
 * (rtosal_zephyr_thread_t, its k_thread first); the trampoline gets it as p1.
 *
 * Priorities are Zephyr's own: K_HIGHEST_APPLICATION_THREAD_PRIO (-CONFIG_NUM_COOP_PRIORITIES)
 * .. K_LOWEST_APPLICATION_THREAD_PRIO (CONFIG_NUM_PREEMPT_PRIORITIES - 1); lower is more
 * urgent, negative is cooperative. Anything else gives NULL or false before Zephyr sees it.
 * The threads run in kernel mode, with no options (no K_FP_REGS, K_USER or K_ESSENTIAL).
 * stack_bytes is in bytes; 0 gives NULL. A static stack must come from
 * K_THREAD_STACK_DEFINE(), and its size from K_THREAD_STACK_SIZEOF(): the macros add the
 * guard area and the MPU/MMU alignment that a plain array lacks. name may be NULL; with
 * CONFIG_THREAD_NAME Zephyr copies it (k_thread_name_set()), otherwise it is ignored.
 *
 * self() is the calling thread's handle: the trampoline stores the record as the thread's
 * custom data before entry runs, and self() accepts it only if it equals k_current_get(), so
 * it is NULL in a thread OpenRTOSAL didn't create. It needs CONFIG_THREAD_CUSTOM_DATA
 * (RTOSAL_ZEPHYR_HAS_THREAD_SELF); don't set custom data (k_thread_custom_data_set()) in
 * OpenRTOSAL's threads. Before the kernel runs (k_is_pre_kernel()) join, delete and
 * set_priority return false and self() NULL. Resuming a thread that isn't suspended does
 * nothing and returns true. No thread function may be called from an interrupt.
 *
 *   K_THREAD_STACK_DEFINE(s_stack, 2048);
 *   static rtosal_zephyr_thread_t s_t;
 *   rtosal_zephyr_thread_t *t = rtosal_zephyr_thread_create_static(
 *       &s_t, s_stack, K_THREAD_STACK_SIZEOF(s_stack), worker, &ctx, 5, "worker");
 *
 *   if ((t != NULL) && rtosal_zephyr_thread_join(t))
 *   {
 *     (void)rtosal_zephyr_thread_delete_static(t);
 *   }
 *
 * The heap thread, rtosal_zephyr_thread_create_heap(stack_bytes, entry, arg, priority, name),
 * exists when RTOSAL_ZEPHYR_HAS_THREAD_HEAP is 1: it needs CONFIG_DYNAMIC_THREAD (marked
 * experimental by Zephyr; it needs CONFIG_THREAD_STACK_INFO), a source of stacks
 * (CONFIG_DYNAMIC_THREAD_ALLOC, or CONFIG_DYNAMIC_THREAD_POOL_SIZE above 0) and the heap. The
 * record comes from the system heap (k_aligned_alloc(), aligned for the k_thread, which needs
 * 16 bytes on x86-64, on ia32 with SSE and on Xtensa HiFi, where k_malloc() gives only a
 * pointer's alignment). The stack (k_thread_stack_alloc()) comes, with
 * CONFIG_DYNAMIC_THREAD_POOL_SIZE above 0 and the default CONFIG_DYNAMIC_THREAD_PREFER_POOL,
 * first from Zephyr's static pool of CONFIG_DYNAMIC_THREAD_STACK_SIZE stacks (a larger
 * request skips it), otherwise, with CONFIG_DYNAMIC_THREAD_ALLOC, from the calling thread's
 * resource pool (CONFIG_DYNAMIC_THREAD_PREFER_ALLOC reverses the order). Threads inherit the
 * system heap as their pool from the thread that creates them, back to main(); a thread given
 * another pool (k_thread_heap_assign()), or none, gets its stack there, or NULL.
 *
 * Kconfig, in short: the _heap helpers need the system heap (CONFIG_HEAP_MEM_POOL_SIZE); the
 * heap thread also CONFIG_DYNAMIC_THREAD, CONFIG_THREAD_STACK_INFO and
 * CONFIG_DYNAMIC_THREAD_ALLOC or CONFIG_DYNAMIC_THREAD_POOL_SIZE; self() needs
 * CONFIG_THREAD_CUSTOM_DATA; names need CONFIG_THREAD_NAME. A helper the configuration can't
 * support isn't declared: calling it is an error with GCC 14+, Clang 16+ and C++, elsewhere a
 * warning ("implicit declaration") and then a link error.
 *
 * Interrupts: only the wake, rtosal_zephyr_queue_send_from_isr(), rtosal_zephyr_queue_wake()
 * and rtosal_zephyr_semaphore_give_from_isr() (or _give()) may run in an interrupt.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_ZEPHYR_H
#define RTOSAL_ZEPHYR_H

#include <zephyr/kernel.h>
#include "rtosal.h"

/* The heap helpers exist when k_malloc() does. */
#if defined(K_HEAP_MEM_POOL_SIZE) && (K_HEAP_MEM_POOL_SIZE > 0)
#define RTOSAL_ZEPHYR_HAS_HEAP 1
#else
#define RTOSAL_ZEPHYR_HAS_HEAP 0
#endif

/* Threads: create_static, delete_static, join, set_priority, suspend and resume, always. */
#define RTOSAL_ZEPHYR_HAS_THREAD 1
#define RTOSAL_ZEPHYR_HAS_THREAD_STATIC 1
#define RTOSAL_ZEPHYR_HAS_THREAD_PRIORITY 1

/* The heap thread: dynamic threads, a source of stacks, and the heap for the record. */
#if RTOSAL_ZEPHYR_HAS_HEAP && defined(CONFIG_DYNAMIC_THREAD) &&                                \
    (defined(CONFIG_DYNAMIC_THREAD_ALLOC) ||                                                     \
     (defined(CONFIG_DYNAMIC_THREAD_POOL_SIZE) && (CONFIG_DYNAMIC_THREAD_POOL_SIZE > 0)))
#define RTOSAL_ZEPHYR_HAS_THREAD_HEAP 1
#else
#define RTOSAL_ZEPHYR_HAS_THREAD_HEAP 0
#endif

/* self() reads the thread's custom data. */
#if defined(CONFIG_THREAD_CUSTOM_DATA)
#define RTOSAL_ZEPHYR_HAS_THREAD_SELF 1
#else
#define RTOSAL_ZEPHYR_HAS_THREAD_SELF 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Storage for a mutex, and for the wake object (a semaphore). */
typedef struct k_mutex rtosal_zephyr_mutex_t;
typedef struct k_sem rtosal_zephyr_wake_t;

/** A recursive mutex: a k_mutex is always recursive, so it is the same type. */
typedef struct k_mutex rtosal_zephyr_recursive_mutex_t;

/** Storage for a semaphore. */
typedef struct k_sem rtosal_zephyr_semaphore_t;

/** Storage for a queue's control block (its items live in a buffer of their own). */
typedef struct k_msgq rtosal_zephyr_queue_t;

/** The queue wake's argument: @p item is sent to @p queue. */
typedef struct
{
  rtosal_zephyr_queue_t *queue;
  const void *item;
} rtosal_zephyr_queue_wake_t;

/** A thread's record, which is its handle: the k_thread first, so the record's address is the
 *  thread's. The fields are OpenRTOSAL's. */
typedef struct
{
  struct k_thread thread;
  rtosal_thread_fn_t entry;
  void *arg;
  k_thread_stack_t *stack; /* a heap thread's stack, to free; NULL for a static thread */
} rtosal_zephyr_thread_t;

/* ---- The lock, the wake and the wait ---- */

/** The lock (rtosal_lock_fn_t): @p mutex is an rtosal_zephyr_mutex_t *. Waits forever;
 *  false for NULL or when the call fails (k_mutex_lock() / k_mutex_unlock() not 0). */
bool rtosal_zephyr_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p wake is the rtosal_zephyr_wake_t * the waiting thread
 *  waits on. From a thread or an interrupt. */
void rtosal_zephyr_wake(void *wake);

/** Sleep on @p wake until a wake or @p ms (at least 1; Zephyr rounds up to ticks): true when
 *  woken; false for NULL. */
bool rtosal_zephyr_wait(rtosal_zephyr_wake_t *wake, uint32_t ms);

/* ---- Mutexes ---- */

/** A mutex in @p storage (k_mutex_init()); NULL for NULL or on failure. */
rtosal_zephyr_mutex_t *rtosal_zephyr_mutex_create_static(rtosal_zephyr_mutex_t *storage);

/** End a mutex made by _mutex_create_static(): nothing to end; false for NULL. */
bool rtosal_zephyr_mutex_delete_static(rtosal_zephyr_mutex_t *mutex);

/** Lock @p mutex, waiting up to @p ms (RTOSAL_NO_WAIT, RTOSAL_WAIT_FOREVER or ms): true if
 *  locked (also by its owner again); false if not in time, for NULL or on an error. Threads
 *  only. */
bool rtosal_zephyr_mutex_lock(rtosal_zephyr_mutex_t *mutex, uint32_t ms);

/** Unlock @p mutex once: true when done; false for NULL, a thread that doesn't hold it
 *  (-EPERM) or a mutex nobody holds (-EINVAL). Threads only. */
bool rtosal_zephyr_mutex_unlock(rtosal_zephyr_mutex_t *mutex);

/* The recursive mutex: the same k_mutex; each function calls its plain counterpart. */
rtosal_zephyr_recursive_mutex_t *rtosal_zephyr_recursive_mutex_create_static(
    rtosal_zephyr_recursive_mutex_t *storage);
bool rtosal_zephyr_recursive_mutex_delete_static(rtosal_zephyr_recursive_mutex_t *mutex);
bool rtosal_zephyr_recursive_mutex_lock(rtosal_zephyr_recursive_mutex_t *mutex, uint32_t ms);
bool rtosal_zephyr_recursive_mutex_unlock(rtosal_zephyr_recursive_mutex_t *mutex);

/** The hook lock (rtosal_lock_fn_t) for a recursive mutex: rtosal_zephyr_lock(). */
bool rtosal_zephyr_recursive_lock(void *mutex, bool take);

/* ---- The wake object ---- */

/** The wake object in @p storage (k_sem_init(), count 0, limit 1); NULL for NULL or on
 *  failure. */
rtosal_zephyr_wake_t *rtosal_zephyr_wake_create_static(rtosal_zephyr_wake_t *storage);

/** End a wake object made by _wake_create_static(): nothing to end; false for NULL. */
bool rtosal_zephyr_wake_delete_static(rtosal_zephyr_wake_t *wake);

/* ---- Semaphores ---- */

/** A semaphore in @p storage with limit @p max and count @p initial (k_sem_init()); NULL for
 *  NULL storage, @p max 0 or above K_SEM_MAX_LIMIT, or @p initial above @p max. */
rtosal_zephyr_semaphore_t *rtosal_zephyr_semaphore_create_static(
    rtosal_zephyr_semaphore_t *storage, uint32_t max, uint32_t initial);

/** End a semaphore made by _semaphore_create_static(): nothing to end; false for NULL. */
bool rtosal_zephyr_semaphore_delete_static(rtosal_zephyr_semaphore_t *sem);

/** Add one, or hand it to a waiting taker: true if given; false at the limit or for NULL.
 *  From a thread or an interrupt (it checks k_is_in_isr()). */
bool rtosal_zephyr_semaphore_give(rtosal_zephyr_semaphore_t *sem);

/** The same as _semaphore_give(), under the name every adapter has for interrupts. */
bool rtosal_zephyr_semaphore_give_from_isr(rtosal_zephyr_semaphore_t *sem);

/** Take one, waiting up to @p ms: true if taken; false if not in time or for NULL. Threads
 *  only. */
bool rtosal_zephyr_semaphore_take(rtosal_zephyr_semaphore_t *sem, uint32_t ms);

/** The current count (k_sem_count_get()); 0 for NULL. */
uint32_t rtosal_zephyr_semaphore_count(rtosal_zephyr_semaphore_t *sem);

/* ---- Queues ---- */

/** A queue in @p storage, its items in @p buffer (@p item_size * @p length bytes, any
 *  alignment); NULL for NULL storage or buffer, a size of 0, or a product above UINT32_MAX. */
rtosal_zephyr_queue_t *rtosal_zephyr_queue_create_static(rtosal_zephyr_queue_t *storage,
                                                         void *buffer, uint32_t item_size,
                                                         uint32_t length);

/** End a queue made by _queue_create_static() (k_msgq_cleanup()): true when done; false for
 *  NULL or while a thread waits on it (-EBUSY; not checked without CONFIG_KERNEL_MEM_POOL). */
bool rtosal_zephyr_queue_delete_static(rtosal_zephyr_queue_t *queue);

/** Copy @p item to the back, waiting up to @p ms for room: true if sent; false if still full,
 *  for a NULL queue or item, or when the queue is reset while waiting. Threads only. */
bool rtosal_zephyr_queue_send(rtosal_zephyr_queue_t *queue, const void *item, uint32_t ms);

/** The same from an interrupt (or a thread), never waiting. */
bool rtosal_zephyr_queue_send_from_isr(rtosal_zephyr_queue_t *queue, const void *item);

/** Take the oldest item into @p item, waiting up to @p ms for one: true if received; false
 *  if none came in time, or for a NULL queue or item. Threads only. */
bool rtosal_zephyr_queue_receive(rtosal_zephyr_queue_t *queue, void *item, uint32_t ms);

/** Copy the oldest item into @p item without taking it; never waits: true if there was one;
 *  false for a NULL queue or item. Threads only. */
bool rtosal_zephyr_queue_peek(rtosal_zephyr_queue_t *queue, void *item);

/** How many items are in the queue now; 0 for NULL. Threads only. */
uint32_t rtosal_zephyr_queue_count(rtosal_zephyr_queue_t *queue);

/** Empty the queue (k_msgq_purge(): blocked senders are woken and their sends return false):
 *  true when done; false for NULL. Threads only. */
bool rtosal_zephyr_queue_reset(rtosal_zephyr_queue_t *queue);

/** The queue wake (rtosal_wake_fn_t): @p arg is an rtosal_zephyr_queue_wake_t *; sends its
 *  item without waiting, dropped when the queue is full. From a thread or an interrupt. */
void rtosal_zephyr_queue_wake(void *arg);

/* ---- Threads (never from an interrupt) ---- */

/** A thread in @p storage on @p stack (K_THREAD_STACK_DEFINE(), @p stack_bytes from
 *  K_THREAD_STACK_SIZEOF()), started at once, running @p entry(@p arg) at @p priority;
 *  @p name may be NULL. NULL for NULL storage, stack or entry, @p stack_bytes 0, or a
 *  priority out of range. */
rtosal_zephyr_thread_t *rtosal_zephyr_thread_create_static(rtosal_zephyr_thread_t *storage,
                                                           k_thread_stack_t *stack,
                                                           uint32_t stack_bytes,
                                                           rtosal_thread_fn_t entry, void *arg,
                                                           int priority, const char *name);

/** Release a thread made by _thread_create_static(), stopping it first if it hasn't ended
 *  (k_thread_abort()): true when done; false for NULL, from the thread itself, before the
 *  kernel runs, or on an error. */
bool rtosal_zephyr_thread_delete_static(rtosal_zephyr_thread_t *thread);

/** Wait until @p thread has ended (k_thread_join(K_FOREVER)): true once it has (again on a
 *  second join); false for NULL, the calling thread itself, before the kernel runs, or on an
 *  error. */
bool rtosal_zephyr_thread_join(rtosal_zephyr_thread_t *thread);

/** Change @p thread's priority (k_thread_priority_set()): true when done; false for NULL, a
 *  priority out of range, or before the kernel runs. */
bool rtosal_zephyr_thread_set_priority(rtosal_zephyr_thread_t *thread, int priority);

/** Stop @p thread (k_thread_suspend(); a thread may suspend itself): true when done; false
 *  for NULL. */
bool rtosal_zephyr_thread_suspend(rtosal_zephyr_thread_t *thread);

/** Restart a suspended @p thread (k_thread_resume(); nothing is done if it isn't suspended):
 *  true when done; false for NULL. */
bool rtosal_zephyr_thread_resume(rtosal_zephyr_thread_t *thread);

#if RTOSAL_ZEPHYR_HAS_THREAD_SELF
/** The calling thread's handle; NULL in a thread OpenRTOSAL didn't create, or before the
 *  kernel runs. */
rtosal_zephyr_thread_t *rtosal_zephyr_thread_self(void);
#endif

#if RTOSAL_ZEPHYR_HAS_HEAP
/* ---- The heap helpers (kernel-mode threads only) ---- */

/** A mutex from Zephyr's heap; NULL when it is full. */
rtosal_zephyr_mutex_t *rtosal_zephyr_mutex_create_heap(void);

/** Free a mutex made by _mutex_create_heap(); false for NULL. */
bool rtosal_zephyr_mutex_delete_heap(rtosal_zephyr_mutex_t *mutex);

/** A recursive mutex from Zephyr's heap (_mutex_create_heap()). */
rtosal_zephyr_recursive_mutex_t *rtosal_zephyr_recursive_mutex_create_heap(void);

/** Free a recursive mutex made by _recursive_mutex_create_heap(); false for NULL. */
bool rtosal_zephyr_recursive_mutex_delete_heap(rtosal_zephyr_recursive_mutex_t *mutex);

/** The wake object from Zephyr's heap; NULL when it is full. */
rtosal_zephyr_wake_t *rtosal_zephyr_wake_create_heap(void);

/** Free a wake object made by _wake_create_heap(); false for NULL. */
bool rtosal_zephyr_wake_delete_heap(rtosal_zephyr_wake_t *wake);

/** A semaphore from Zephyr's heap; NULL as for _semaphore_create_static(), or when the heap
 *  is full. */
rtosal_zephyr_semaphore_t *rtosal_zephyr_semaphore_create_heap(uint32_t max, uint32_t initial);

/** Free a semaphore made by _semaphore_create_heap(); false for NULL. */
bool rtosal_zephyr_semaphore_delete_heap(rtosal_zephyr_semaphore_t *sem);

/** A queue from Zephyr's heap, one k_malloc() for the k_msgq and its buffer; NULL for a size
 *  of 0, a size above UINT32_MAX (checked before allocating), or when the heap is full. */
rtosal_zephyr_queue_t *rtosal_zephyr_queue_create_heap(uint32_t item_size, uint32_t length);

/** End a queue made by _queue_create_heap() and free it: true when done; false for NULL or
 *  while a thread waits on it (-EBUSY; nothing is freed then). */
bool rtosal_zephyr_queue_delete_heap(rtosal_zephyr_queue_t *queue);
#endif

#if RTOSAL_ZEPHYR_HAS_THREAD_HEAP
/** A thread whose record and stack the helper allocates (see Threads above), started at
 *  once; NULL as for _thread_create_static(), or when an allocation fails. */
rtosal_zephyr_thread_t *rtosal_zephyr_thread_create_heap(uint32_t stack_bytes,
                                                         rtosal_thread_fn_t entry, void *arg,
                                                         int priority, const char *name);

/** Release a thread made by _thread_create_heap(), stopping it first if it hasn't ended, and
 *  free its record and stack: true when done; false as for _thread_delete_static(), or when
 *  Zephyr refuses to free the stack (nothing is freed then). */
bool rtosal_zephyr_thread_delete_heap(rtosal_zephyr_thread_t *thread);
#endif

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_ZEPHYR_H */
