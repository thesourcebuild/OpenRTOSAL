/**
 * @file rtosal_zephyr.h
 * @brief OpenRTOSAL on Zephyr: the lock (k_mutex), the wake (k_sem) and its wait; mutexes,
 *        semaphores, queues (k_msgq), threads, time, event and thread flags (k_event), timers
 *        (k_timer), memory pools (k_mem_slab), and helpers that create them.
 *
 * Build: target_sources(app PRIVATE <OpenRTOSAL>/src/rtosal_zephyr.c) and
 * target_include_directories(app PRIVATE <OpenRTOSAL>/src) in the app's CMakeLists.txt.
 * Gates, Kconfig options, versions, contexts: docs/zephyr.md; shared rules: the topic docs.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_ZEPHYR_H
#define RTOSAL_ZEPHYR_H

#include <stddef.h>
#include <zephyr/kernel.h>
#include <zephyr/version.h>
#include "rtosal.h"

/* The _heap helpers: Zephyr's system heap (k_malloc()) exists. */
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

/* self(): CONFIG_THREAD_CUSTOM_DATA. */
#if defined(CONFIG_THREAD_CUSTOM_DATA)
#define RTOSAL_ZEPHYR_HAS_THREAD_SELF 1
#else
#define RTOSAL_ZEPHYR_HAS_THREAD_SELF 0
#endif

/* Time in ms (32-bit and 64-bit), also from an interrupt: always. */
#define RTOSAL_ZEPHYR_HAS_TIME_MS 1
#define RTOSAL_ZEPHYR_HAS_TIME_MS64 1
#define RTOSAL_ZEPHYR_HAS_TIME_MS_FROM_ISR 1

/* Event flags and thread flags (set, set_from_isr): CONFIG_EVENTS and Zephyr 4.3 or later
 *  (k_event_wait_safe()). */
#if defined(CONFIG_EVENTS) && (ZEPHYR_VERSION_CODE >= ZEPHYR_VERSION(4, 3, 0))
#define RTOSAL_ZEPHYR_HAS_EVENT_FLAGS 1
#define RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_STATIC 1
#define RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_FROM_ISR 1
#define RTOSAL_ZEPHYR_HAS_THREAD_FLAGS 1
#define RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_FROM_ISR 1
#else
#define RTOSAL_ZEPHYR_HAS_EVENT_FLAGS 0
#define RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_STATIC 0
#define RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_FROM_ISR 0
#define RTOSAL_ZEPHYR_HAS_THREAD_FLAGS 0
#define RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_FROM_ISR 0
#endif

/* The heap event flags: event flags and the heap. */
#if RTOSAL_ZEPHYR_HAS_EVENT_FLAGS && RTOSAL_ZEPHYR_HAS_HEAP
#define RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_HEAP 1
#else
#define RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_HEAP 0
#endif

/* Thread flags of the calling thread (wait, clear, get): thread flags and self(). */
#if RTOSAL_ZEPHYR_HAS_THREAD_FLAGS && RTOSAL_ZEPHYR_HAS_THREAD_SELF
#define RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_SELF 1
#else
#define RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_SELF 0
#endif

/* Timers: a system clock, and not SMP before Zephyr 4.5.1 (k_timer_stop() can lose a race
 *  with an expiry on another CPU there). */
#if defined(CONFIG_SYS_CLOCK_EXISTS) &&                                                          \
    !(defined(CONFIG_SMP) && (ZEPHYR_VERSION_CODE < ZEPHYR_VERSION(4, 5, 1)))
#define RTOSAL_ZEPHYR_HAS_TIMER 1
#define RTOSAL_ZEPHYR_HAS_TIMER_STATIC 1
#else
#define RTOSAL_ZEPHYR_HAS_TIMER 0
#define RTOSAL_ZEPHYR_HAS_TIMER_STATIC 0
#endif

/* The heap timer: timers and the heap. */
#if RTOSAL_ZEPHYR_HAS_TIMER && RTOSAL_ZEPHYR_HAS_HEAP
#define RTOSAL_ZEPHYR_HAS_TIMER_HEAP 1
#else
#define RTOSAL_ZEPHYR_HAS_TIMER_HEAP 0
#endif

/* Memory pools (alloc, free, available, also from an interrupt), static: always. */
#define RTOSAL_ZEPHYR_HAS_POOL 1
#define RTOSAL_ZEPHYR_HAS_POOL_STATIC 1
#define RTOSAL_ZEPHYR_HAS_POOL_FROM_ISR 1

/* The heap pool: the heap. */
#if RTOSAL_ZEPHYR_HAS_HEAP
#define RTOSAL_ZEPHYR_HAS_POOL_HEAP 1
#else
#define RTOSAL_ZEPHYR_HAS_POOL_HEAP 0
#endif

/** The bits an event flags group can hold (all 32). */
#define RTOSAL_ZEPHYR_EVENT_FLAGS_BITS 0xFFFFFFFFU

/** The bits a thread's flags can hold (all 32). */
#define RTOSAL_ZEPHYR_THREAD_FLAGS_BITS 0xFFFFFFFFU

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
#if RTOSAL_ZEPHYR_HAS_THREAD_FLAGS
  struct k_event flags; /* the thread flags */
#endif
} rtosal_zephyr_thread_t;

#if RTOSAL_ZEPHYR_HAS_EVENT_FLAGS
/** Storage for an event flags group. */
typedef struct k_event rtosal_zephyr_event_flags_t;
#endif

#if RTOSAL_ZEPHYR_HAS_TIMER
/** A timer's record, which is its handle (the k_timer first). The fields are OpenRTOSAL's. */
typedef struct
{
  struct k_timer timer;
  rtosal_timer_fn_t fn;
  void *arg;
  uint64_t period; /* ticks */
  bool periodic;
  uint8_t state;          /* stopped, running (read for periodic timers), being deleted */
  struct k_spinlock lock; /* guards state and period */
} rtosal_zephyr_timer_t;
#endif

/** A pool buffer's element: a static buffer is an array of these. */
typedef union
{
  uint64_t u64;
  void *ptr;
} rtosal_zephyr_pool_word_t;

/** Helper for RTOSAL_ZEPHYR_POOL_ALIGN (not for use). */
struct rtosal_zephyr_pool_align_helper
{
  char c;
  rtosal_zephyr_pool_word_t w;
};

/** Every block's alignment: rtosal_zephyr_pool_word_t's (8, or 4 on ABIs such as i386). */
#define RTOSAL_ZEPHYR_POOL_ALIGN ((uint32_t)offsetof(struct rtosal_zephyr_pool_align_helper, w))

/** The words a static pool's buffer needs: @p count blocks of @p block_size bytes, each
 *  rounded up to RTOSAL_ZEPHYR_POOL_ALIGN (and to at least a pointer). */
#define RTOSAL_ZEPHYR_POOL_WORDS(block_size, count)                                            \
  ((uint32_t)((((((((uint64_t)(block_size) < (uint64_t)sizeof(void *))                       \
                     ? (uint64_t)sizeof(void *)                                              \
                     : (uint64_t)(block_size)) +                                             \
                    RTOSAL_ZEPHYR_POOL_ALIGN - 1U) /                                           \
                   RTOSAL_ZEPHYR_POOL_ALIGN) *                                                 \
                  RTOSAL_ZEPHYR_POOL_ALIGN * (uint64_t)(count)) +                              \
                 sizeof(rtosal_zephyr_pool_word_t) - 1U) /                                     \
              sizeof(rtosal_zephyr_pool_word_t)))

/** A pool's record, which is its handle: the k_mem_slab and its blocks' bounds. */
typedef struct
{
  struct k_mem_slab slab;
  uintptr_t base;  /* the first block */
  uint32_t stride; /* bytes per block */
  uint32_t count;
} rtosal_zephyr_pool_t;

/* ---- The lock, the wake and the wait ---- */

/** The lock (rtosal_lock_fn_t): @p mutex is an rtosal_zephyr_mutex_t *. Waits forever;
 *  false for NULL or when the call fails. Threads only. */
bool rtosal_zephyr_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p wake is the rtosal_zephyr_wake_t * the waiting thread
 *  waits on. From a thread or an interrupt. */
void rtosal_zephyr_wake(void *wake);

/** Sleep on @p wake until a wake or @p ms (at least 1; rounded up to ticks): true when woken;
 *  false for NULL. Threads only. */
bool rtosal_zephyr_wait(rtosal_zephyr_wake_t *wake, uint32_t ms);

/* ---- Mutexes ---- */

/** A mutex in @p storage (k_mutex_init()); NULL for NULL or on failure. Threads or start-up
 *  code. */
rtosal_zephyr_mutex_t *rtosal_zephyr_mutex_create_static(rtosal_zephyr_mutex_t *storage);

/** End a mutex made by _mutex_create_static(): nothing to end; false for NULL. */
bool rtosal_zephyr_mutex_delete_static(rtosal_zephyr_mutex_t *mutex);

/** Lock @p mutex, waiting up to @p ms: true if locked (also by its owner again); false if not
 *  in time, for NULL or on an error. Threads only. */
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

/** A thread in @p storage on @p stack (K_THREAD_STACK_DEFINE(), K_THREAD_STACK_SIZEOF()),
 *  started at once, running @p entry(@p arg); NULL on a bad argument. Threads or start-up. */
rtosal_zephyr_thread_t *rtosal_zephyr_thread_create_static(rtosal_zephyr_thread_t *storage,
                                                           k_thread_stack_t *stack,
                                                           uint32_t stack_bytes,
                                                           rtosal_thread_fn_t entry, void *arg,
                                                           int priority, const char *name);

/** Release a thread made by _thread_create_static(), stopping it if it hasn't ended: true when
 *  done; false for NULL, from itself, before the kernel runs or on an error. Threads only. */
bool rtosal_zephyr_thread_delete_static(rtosal_zephyr_thread_t *thread);

/** Wait until @p thread has ended: true once it has (also again); false for NULL, the caller
 *  itself, before the kernel runs or on an error. Threads only. */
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

/* ---- Time ---- */

/** Milliseconds since an arbitrary origin, wrapping modulo 2^32 (k_uptime_get_32()). Any
 *  context. */
uint32_t rtosal_zephyr_time_ms(void);

/** Milliseconds since the kernel started, 64-bit (k_uptime_get()). Any context. */
uint64_t rtosal_zephyr_time_ms64(void);

/** rtosal_zephyr_time_ms(), under the name every adapter has for interrupts. */
uint32_t rtosal_zephyr_time_ms_from_isr(void);

#if RTOSAL_ZEPHYR_HAS_EVENT_FLAGS
/* ---- Event flags ---- */

/** An event flags group in @p storage (k_event_init()), all bits clear; NULL for NULL.
 *  Threads or start-up code. */
rtosal_zephyr_event_flags_t *rtosal_zephyr_event_flags_create_static(
    rtosal_zephyr_event_flags_t *storage);

/** End a group made by _event_flags_create_static(): nothing to end (Zephyr can't tell
 *  whether a thread waits); false for NULL. */
bool rtosal_zephyr_event_flags_delete_static(rtosal_zephyr_event_flags_t *flags);

/** OR @p bits into the group (k_event_post()): true when done; false for NULL or @p bits 0.
 *  From a thread or an interrupt. */
bool rtosal_zephyr_event_flags_set(rtosal_zephyr_event_flags_t *flags, uint32_t bits);

/** The same as _event_flags_set(), under the name every adapter has for interrupts. */
bool rtosal_zephyr_event_flags_set_from_isr(rtosal_zephyr_event_flags_t *flags, uint32_t bits);

/** Clear @p bits (k_event_clear()): true when done; false for NULL or @p bits 0. From a thread
 *  or an interrupt. */
bool rtosal_zephyr_event_flags_clear(rtosal_zephyr_event_flags_t *flags, uint32_t bits);

/** The group's bits now; 0 for NULL. From a thread or an interrupt. */
uint32_t rtosal_zephyr_event_flags_get(rtosal_zephyr_event_flags_t *flags);

/** Wait up to @p ms until any or all (@p mode) of @p bits are set: true if so, *@p got (may be
 *  NULL) = the bits then set among @p bits (0 on false). Threads only. */
bool rtosal_zephyr_event_flags_wait(rtosal_zephyr_event_flags_t *flags, uint32_t bits,
                                    uint32_t mode, uint32_t ms, uint32_t *got);
#endif

#if RTOSAL_ZEPHYR_HAS_THREAD_FLAGS
/* ---- Thread flags (threads made by OpenRTOSAL) ---- */

/** OR @p bits into @p thread's flags: true when done; false for NULL or @p bits 0. From a
 *  thread or an interrupt. */
bool rtosal_zephyr_thread_flags_set(rtosal_zephyr_thread_t *thread, uint32_t bits);

/** The same as _thread_flags_set(), under the name every adapter has for interrupts. */
bool rtosal_zephyr_thread_flags_set_from_isr(rtosal_zephyr_thread_t *thread, uint32_t bits);
#endif

#if RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_SELF
/** The calling thread waits up to @p ms for any or all (@p mode) of @p bits, as
 *  _event_flags_wait(); false in a thread OpenRTOSAL didn't create. Threads only. */
bool rtosal_zephyr_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms, uint32_t *got);

/** Clear the calling thread's @p bits: true when done; false for @p bits 0 or in a thread
 *  OpenRTOSAL didn't create. Threads only. */
bool rtosal_zephyr_thread_flags_clear(uint32_t bits);

/** The calling thread's flags; 0 in a thread OpenRTOSAL didn't create. Threads only. */
uint32_t rtosal_zephyr_thread_flags_get(void);
#endif

#if RTOSAL_ZEPHYR_HAS_TIMER
/* ---- Timers (threads only: never from an interrupt or a timer callback) ---- */

/** A stopped timer in @p storage calling @p fn(@p arg) in an interrupt, @p period_ms after
 *  each start (again and again if @p periodic); NULL for NULL storage or fn, or a bad period. */
rtosal_zephyr_timer_t *rtosal_zephyr_timer_create_static(rtosal_zephyr_timer_t *storage,
                                                         rtosal_timer_fn_t fn, void *arg,
                                                         uint32_t period_ms, bool periodic);

/** End a timer made by _timer_create_static(), waiting for a callback in flight on another
 *  CPU: true when done (the storage may be reused); false for NULL or after a delete. */
bool rtosal_zephyr_timer_delete_static(rtosal_zephyr_timer_t *timer);

/** Start the timer, or restart a running one: the next call is a period from now. True when
 *  done; false for NULL or once delete has started. */
bool rtosal_zephyr_timer_start(rtosal_zephyr_timer_t *timer);

/** Stop the timer (true also when stopped); a callback already running may finish. False for
 *  NULL or once delete has started. */
bool rtosal_zephyr_timer_stop(rtosal_zephyr_timer_t *timer);

/** A new period: a running timer restarts with it from now, a stopped one keeps it for its
 *  next start. False for NULL, a bad period, or once delete has started. */
bool rtosal_zephyr_timer_set_period(rtosal_zephyr_timer_t *timer, uint32_t period_ms);

/** Whether the timer runs (a one-shot that has fired doesn't); false for NULL or once delete
 *  has started. */
bool rtosal_zephyr_timer_is_active(rtosal_zephyr_timer_t *timer);
#endif

/* ---- Memory pools ---- */

/** A pool of @p count blocks of @p block_size bytes in @p buffer (@p buffer_words words, from
 *  RTOSAL_ZEPHYR_POOL_WORDS()); NULL on a bad argument or a short or misaligned buffer. */
rtosal_zephyr_pool_t *rtosal_zephyr_pool_create_static(rtosal_zephyr_pool_t *storage,
                                                       rtosal_zephyr_pool_word_t *buffer,
                                                       uint32_t buffer_words,
                                                       uint32_t block_size, uint32_t count);

/** End a pool made by _pool_create_static(): nothing to end (its blocks become invalid);
 *  false for NULL. */
bool rtosal_zephyr_pool_delete_static(rtosal_zephyr_pool_t *pool);

/** A free block (RTOSAL_ZEPHYR_POOL_ALIGN-aligned), waiting up to @p ms for one; NULL if none
 *  came in time, or for NULL. Threads only. */
void *rtosal_zephyr_pool_alloc(rtosal_zephyr_pool_t *pool, uint32_t ms);

/** A free block without waiting; NULL if none, or for NULL. From an interrupt or a thread. */
void *rtosal_zephyr_pool_alloc_from_isr(rtosal_zephyr_pool_t *pool);

/** Return @p block to @p pool: true when done; false for NULL or a pointer that isn't one of
 *  the pool's blocks. From a thread or an interrupt. */
bool rtosal_zephyr_pool_free(rtosal_zephyr_pool_t *pool, void *block);

/** The same as _pool_free(), under the name every adapter has for interrupts. */
bool rtosal_zephyr_pool_free_from_isr(rtosal_zephyr_pool_t *pool, void *block);

/** How many blocks are free now; 0 for NULL. From a thread or an interrupt. */
uint32_t rtosal_zephyr_pool_available(rtosal_zephyr_pool_t *pool);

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

/** A pool from Zephyr's heap (k_aligned_alloc(): its record and its blocks); NULL as for
 *  _pool_create_static(), or when the heap is full. */
rtosal_zephyr_pool_t *rtosal_zephyr_pool_create_heap(uint32_t block_size, uint32_t count);

/** Free a pool made by _pool_create_heap() (its blocks become invalid); false for NULL. */
bool rtosal_zephyr_pool_delete_heap(rtosal_zephyr_pool_t *pool);
#endif

#if RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_HEAP
/** An event flags group from Zephyr's heap; NULL when it is full. */
rtosal_zephyr_event_flags_t *rtosal_zephyr_event_flags_create_heap(void);

/** Free a group made by _event_flags_create_heap(); false for NULL. */
bool rtosal_zephyr_event_flags_delete_heap(rtosal_zephyr_event_flags_t *flags);
#endif

#if RTOSAL_ZEPHYR_HAS_TIMER_HEAP
/** A timer from Zephyr's heap, as _timer_create_static(); NULL also when the heap is full.
 *  Threads only. */
rtosal_zephyr_timer_t *rtosal_zephyr_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                       uint32_t period_ms, bool periodic);

/** End a timer made by _timer_create_heap() as _timer_delete_static(), then free it: true
 *  when done; false for NULL or after a delete. Threads only. */
bool rtosal_zephyr_timer_delete_heap(rtosal_zephyr_timer_t *timer);
#endif

#if RTOSAL_ZEPHYR_HAS_THREAD_HEAP
/** A thread whose record and stack the helper allocates (docs/zephyr.md), started at once;
 *  NULL as for _thread_create_static(), or when an allocation fails. Threads only. */
rtosal_zephyr_thread_t *rtosal_zephyr_thread_create_heap(uint32_t stack_bytes,
                                                         rtosal_thread_fn_t entry, void *arg,
                                                         int priority, const char *name);

/** Release a thread made by _thread_create_heap() as _thread_delete_static(), then free its
 *  record and stack: false also when Zephyr refuses to free the stack. Threads only. */
bool rtosal_zephyr_thread_delete_heap(rtosal_zephyr_thread_t *thread);
#endif

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_ZEPHYR_H */
