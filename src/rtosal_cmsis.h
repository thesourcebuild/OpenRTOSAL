/**
 * @file rtosal_cmsis.h
 * @brief OpenRTOSAL on CMSIS-RTOS2 (CMSIS-RTX, CMSIS-FreeRTOS, Zephyr's layer, ...): lock,
 *        wake, wait; mutexes, semaphores, queues, threads (also detached), time, sleep, event
 *        and thread flags, timers, memory pools, calloc and free, and the kernel's start.
 *
 * Build: CMake links rtosal_cmsis; elsewhere add rtosal_cmsis.c and src/ to the build (on
 * Zephyr's layer also ${ZEPHYR_BASE}/include/zephyr/portability). Build-wide definitions,
 * limits, contexts and each layer's rules: docs/cmsis.md; shared rules: the topic docs.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_CMSIS_H
#define RTOSAL_CMSIS_H

#include <stddef.h>
#include "rtosal.h"
#include "cmsis_os2.h"
#if defined(RTOSAL_CMSIS_RTX)
#include "rtx_os.h" /* RTX's control-block types, and the static queue's size check */
#endif
#if defined(__ZEPHYR__)
#include <zephyr/version.h>
#include <zephyr/portability/cmsis_types.h> /* Zephyr's control-block types */
#endif

/** The thread flag the wake sets (0x1 by default): a single bit below bit 31, reserved for
 *  the wake (not a usable thread flag). */
#ifndef RTOSAL_CMSIS_WAKE_FLAG
#define RTOSAL_CMSIS_WAKE_FLAG 0x00000001U
#endif
#if ((RTOSAL_CMSIS_WAKE_FLAG) == 0) || ((RTOSAL_CMSIS_WAKE_FLAG) > 0x40000000) || \
  (((RTOSAL_CMSIS_WAKE_FLAG) & ((RTOSAL_CMSIS_WAKE_FLAG) - 1)) != 0)
#error "OpenRTOSAL: RTOSAL_CMSIS_WAKE_FLAG must be a single bit below bit 31"
#endif

/* ---- Which functions exist (each macro is 0 or 1) ---- */

/** Threads: 1 unless the build defines RTOSAL_CMSIS_NO_THREADS; _HEAP, _SELF and _PRIORITY
 *  equal it. */
#if defined(RTOSAL_CMSIS_NO_THREADS)
#define RTOSAL_CMSIS_HAS_THREAD 0
#else
#define RTOSAL_CMSIS_HAS_THREAD 1
#endif

/** Static threads also need the control blocks' types (RTX, Zephyr) or both
 *  RTOSAL_CMSIS_THREAD_CB_SIZE and RTOSAL_CMSIS_SEMAPHORE_CB_SIZE. */
#if RTOSAL_CMSIS_HAS_THREAD && (defined(__ZEPHYR__) || defined(RTOSAL_CMSIS_RTX))
#define RTOSAL_CMSIS_HAS_THREAD_STATIC 1
#elif RTOSAL_CMSIS_HAS_THREAD && defined(RTOSAL_CMSIS_THREAD_CB_SIZE) && \
  defined(RTOSAL_CMSIS_SEMAPHORE_CB_SIZE)
#define RTOSAL_CMSIS_HAS_THREAD_STATIC 1
#elif RTOSAL_CMSIS_HAS_THREAD && \
  (defined(RTOSAL_CMSIS_THREAD_CB_SIZE) || defined(RTOSAL_CMSIS_SEMAPHORE_CB_SIZE))
#error "OpenRTOSAL: define both RTOSAL_CMSIS_THREAD_CB_SIZE and RTOSAL_CMSIS_SEMAPHORE_CB_SIZE"
#else
#define RTOSAL_CMSIS_HAS_THREAD_STATIC 0
#endif
#define RTOSAL_CMSIS_HAS_THREAD_HEAP RTOSAL_CMSIS_HAS_THREAD
#define RTOSAL_CMSIS_HAS_THREAD_SELF RTOSAL_CMSIS_HAS_THREAD
#define RTOSAL_CMSIS_HAS_THREAD_PRIORITY RTOSAL_CMSIS_HAS_THREAD

/** Time: time_ms and time_ms_from_isr on every layer; time_ms64 on Zephyr's layer only. */
#define RTOSAL_CMSIS_HAS_TIME_MS 1
#define RTOSAL_CMSIS_HAS_TIME_MS_FROM_ISR 1
#if defined(__ZEPHYR__)
#define RTOSAL_CMSIS_HAS_TIME_MS64 1
#else
#define RTOSAL_CMSIS_HAS_TIME_MS64 0
#endif

/** Event flags (all, static, heap, from an interrupt): 1 unless the build defines
 *  RTOSAL_CMSIS_NO_EVENT_FLAGS. */
#if defined(RTOSAL_CMSIS_NO_EVENT_FLAGS)
#define RTOSAL_CMSIS_HAS_EVENT_FLAGS 0
#else
#define RTOSAL_CMSIS_HAS_EVENT_FLAGS 1
#endif
#define RTOSAL_CMSIS_HAS_EVENT_FLAGS_STATIC RTOSAL_CMSIS_HAS_EVENT_FLAGS
#define RTOSAL_CMSIS_HAS_EVENT_FLAGS_HEAP RTOSAL_CMSIS_HAS_EVENT_FLAGS
#define RTOSAL_CMSIS_HAS_EVENT_FLAGS_FROM_ISR RTOSAL_CMSIS_HAS_EVENT_FLAGS

/** The usable event-flag bits: 31 on RTX and Zephyr's layer, else 24 (CMSIS-FreeRTOS's
 *  limit); a build-wide definition overrides it. */
#ifndef RTOSAL_CMSIS_EVENT_FLAGS_BITS
#if defined(RTOSAL_CMSIS_RTX) || defined(__ZEPHYR__)
#define RTOSAL_CMSIS_EVENT_FLAGS_BITS 0x7FFFFFFFU
#else
#define RTOSAL_CMSIS_EVENT_FLAGS_BITS 0x00FFFFFFU
#endif
#endif

/** Timers (and _HEAP): 1 unless the build defines RTOSAL_CMSIS_NO_TIMERS, or on Zephyr's
 *  layer with CONFIG_SMP before Zephyr 4.5.1. */
#if defined(RTOSAL_CMSIS_NO_TIMERS)
#define RTOSAL_CMSIS_HAS_TIMER 0
#elif defined(__ZEPHYR__) && defined(CONFIG_SMP)
#if ZEPHYR_VERSION_CODE >= ZEPHYR_VERSION(4, 5, 1)
#define RTOSAL_CMSIS_HAS_TIMER 1
#else
#define RTOSAL_CMSIS_HAS_TIMER 0
#endif
#else
#define RTOSAL_CMSIS_HAS_TIMER 1
#endif
#define RTOSAL_CMSIS_HAS_TIMER_HEAP RTOSAL_CMSIS_HAS_TIMER

/** Static timers also need the control block's type (RTX, Zephyr) or
 *  RTOSAL_CMSIS_TIMER_CB_SIZE. */
#if RTOSAL_CMSIS_HAS_TIMER && (defined(__ZEPHYR__) || defined(RTOSAL_CMSIS_RTX) || \
                               defined(RTOSAL_CMSIS_TIMER_CB_SIZE))
#define RTOSAL_CMSIS_HAS_TIMER_STATIC 1
#else
#define RTOSAL_CMSIS_HAS_TIMER_STATIC 0
#endif

/** Thread flags (set; the caller's wait, clear, get; from an interrupt): with the thread
 *  functions, and on Zephyr's layer from Zephyr 4.2. */
#if RTOSAL_CMSIS_HAS_THREAD && defined(__ZEPHYR__)
#if ZEPHYR_VERSION_CODE >= ZEPHYR_VERSION(4, 2, 0)
#define RTOSAL_CMSIS_HAS_THREAD_FLAGS 1
#else
#define RTOSAL_CMSIS_HAS_THREAD_FLAGS 0
#endif
#else
#define RTOSAL_CMSIS_HAS_THREAD_FLAGS RTOSAL_CMSIS_HAS_THREAD
#endif
#define RTOSAL_CMSIS_HAS_THREAD_FLAGS_SELF RTOSAL_CMSIS_HAS_THREAD_FLAGS
#define RTOSAL_CMSIS_HAS_THREAD_FLAGS_FROM_ISR RTOSAL_CMSIS_HAS_THREAD_FLAGS

/** The usable thread-flag bits: bits 0 to 30 except RTOSAL_CMSIS_WAKE_FLAG. */
#define RTOSAL_CMSIS_THREAD_FLAGS_BITS (0x7FFFFFFFU & ~(uint32_t)(RTOSAL_CMSIS_WAKE_FLAG))

/** Memory pools (alloc, free, available, heap, from an interrupt): 1, except on Zephyr's
 *  layer without a system heap (its osMemoryPoolNew() calls k_calloc()). */
#if defined(__ZEPHYR__) && !defined(K_HEAP_MEM_POOL_SIZE)
#define RTOSAL_CMSIS_HAS_POOL 0
#elif defined(__ZEPHYR__)
#if K_HEAP_MEM_POOL_SIZE > 0
#define RTOSAL_CMSIS_HAS_POOL 1
#else
#define RTOSAL_CMSIS_HAS_POOL 0
#endif
#else
#define RTOSAL_CMSIS_HAS_POOL 1
#endif
#define RTOSAL_CMSIS_HAS_POOL_HEAP RTOSAL_CMSIS_HAS_POOL
#define RTOSAL_CMSIS_HAS_POOL_FROM_ISR RTOSAL_CMSIS_HAS_POOL

/** Static pools also need the control block's type (RTX, Zephyr) or
 *  RTOSAL_CMSIS_POOL_CB_SIZE. */
#if RTOSAL_CMSIS_HAS_POOL && (defined(__ZEPHYR__) || defined(RTOSAL_CMSIS_RTX) || \
                              defined(RTOSAL_CMSIS_POOL_CB_SIZE))
#define RTOSAL_CMSIS_HAS_POOL_STATIC 1
#else
#define RTOSAL_CMSIS_HAS_POOL_STATIC 0
#endif

/** A thread nobody joins (osThreadNew(), detached, no record): 1, also with
 *  RTOSAL_CMSIS_NO_THREADS (it needs only osThreadNew()). */
#define RTOSAL_CMSIS_HAS_THREAD_DETACHED 1

/** calloc and free: with the memory pools (a pool of one block each; Zephyr's system heap on
 *  Zephyr's layer). */
#define RTOSAL_CMSIS_HAS_CALLOC RTOSAL_CMSIS_HAS_POOL

/** Sleep (osDelay()) and the kernel's start and state: 1. */
#define RTOSAL_CMSIS_HAS_SLEEP 1
#define RTOSAL_CMSIS_HAS_SCHEDULER 1

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Types ---- */

/** Memory aligned for any object a control block holds: declare cb_mem as an array of it
 *  where the implementation has no type of its own. */
typedef union
{
  uint64_t u64;
  void *ptr;
} rtosal_cmsis_cb_word_t;

/** The queue wake's argument: @p item is sent to @p queue. Both stay alive while a library
 *  holds the hook. */
typedef struct
{
  osMessageQueueId_t queue;
  const void *item;
} rtosal_cmsis_queue_wake_t;

#if RTOSAL_CMSIS_HAS_THREAD
/** A thread's record and handle. Its fields belong to OpenRTOSAL. */
typedef struct rtosal_cmsis_thread_s
{
  osThreadId_t id;                    /**< the layer's id; NULL until known */
  osSemaphoreId_t done;               /**< released once entry has returned */
  rtosal_thread_fn_t entry;
  void *arg;
  struct rtosal_cmsis_thread_s *next; /**< the live list */
} rtosal_cmsis_thread_t;
#endif

#if RTOSAL_CMSIS_HAS_THREAD_STATIC
/** A static thread's memory, except its stack: the record, then the control blocks of the
 *  thread and of its done semaphore (arrays of the _CB_SIZE definitions off RTX and Zephyr). */
typedef struct
{
  rtosal_cmsis_thread_t head;
#if defined(__ZEPHYR__)
  struct cmsis_rtos_thread_cb thread_cb;
  struct cmsis_rtos_semaphore_cb semaphore_cb;
#elif defined(RTOSAL_CMSIS_RTX)
  osRtxThread_t thread_cb;
  osRtxSemaphore_t semaphore_cb;
#else
  rtosal_cmsis_cb_word_t thread_cb[((RTOSAL_CMSIS_THREAD_CB_SIZE) +
                                    sizeof(rtosal_cmsis_cb_word_t) - 1U) /
                                   sizeof(rtosal_cmsis_cb_word_t)];
  rtosal_cmsis_cb_word_t semaphore_cb[((RTOSAL_CMSIS_SEMAPHORE_CB_SIZE) +
                                       sizeof(rtosal_cmsis_cb_word_t) - 1U) /
                                      sizeof(rtosal_cmsis_cb_word_t)];
#endif
} rtosal_cmsis_thread_storage_t;
#endif

#if RTOSAL_CMSIS_HAS_TIMER
/** A timer's record and handle. Its fields belong to OpenRTOSAL. */
typedef struct
{
  osTimerId_t id;
  uint32_t period; /**< ticks */
  uint32_t start;  /**< the tick count at the last start */
  uint8_t state;
  bool periodic;
} rtosal_cmsis_timer_t;
#endif

#if RTOSAL_CMSIS_HAS_TIMER_STATIC
/** A static timer's memory: the record, then the layer's control block (an array of
 *  RTOSAL_CMSIS_TIMER_CB_SIZE bytes off RTX and Zephyr). */
typedef struct
{
  rtosal_cmsis_timer_t head;
#if defined(__ZEPHYR__)
  struct cmsis_rtos_timer_cb cb;
#elif defined(RTOSAL_CMSIS_RTX)
  osRtxTimer_t cb;
#else
  rtosal_cmsis_cb_word_t cb[((RTOSAL_CMSIS_TIMER_CB_SIZE) + sizeof(rtosal_cmsis_cb_word_t) -
                             1U) /
                            sizeof(rtosal_cmsis_cb_word_t)];
#endif
} rtosal_cmsis_timer_storage_t;
#endif

#if RTOSAL_CMSIS_HAS_POOL
/** A memory pool's buffer element: declare a static pool's buffer as an array of it. */
typedef union
{
  uint64_t u64;
  void *ptr;
} rtosal_cmsis_pool_word_t;

/** Only for RTOSAL_CMSIS_POOL_ALIGN: a pool word after a char. */
typedef struct
{
  char c;
  rtosal_cmsis_pool_word_t w;
} rtosal_cmsis_pool_align_t;

/** Every pool block's alignment in bytes: that of rtosal_cmsis_pool_word_t (8 where the ABI
 *  aligns uint64_t to 8, else 4). */
#define RTOSAL_CMSIS_POOL_ALIGN ((uint32_t)offsetof(rtosal_cmsis_pool_align_t, w))

/** A block's size in a pool: @p block_size rounded up to RTOSAL_CMSIS_POOL_ALIGN, at least a
 *  pointer. */
#define RTOSAL_CMSIS_POOL_BLOCK_SIZE(block_size)                                       \
  (((((size_t)(block_size) < sizeof(void *)) ? sizeof(void *) : (size_t)(block_size)) + \
    RTOSAL_CMSIS_POOL_ALIGN - 1U) /                                                    \
   RTOSAL_CMSIS_POOL_ALIGN * RTOSAL_CMSIS_POOL_ALIGN)

/** A static pool's buffer length, in rtosal_cmsis_pool_word_t, for @p count blocks of
 *  @p block_size bytes. */
#define RTOSAL_CMSIS_POOL_WORDS(block_size, count)                                    \
  (((RTOSAL_CMSIS_POOL_BLOCK_SIZE(block_size) * (size_t)(count)) +                    \
    sizeof(rtosal_cmsis_pool_word_t) - 1U) /                                          \
   sizeof(rtosal_cmsis_pool_word_t))

/** A memory pool's record and handle. Its fields belong to OpenRTOSAL. */
typedef struct
{
  osMemoryPoolId_t id;
  uint8_t *base;  /**< the first block */
  uint32_t block; /**< the block size (stride) */
  uint32_t count;
} rtosal_cmsis_pool_t;
#endif

#if RTOSAL_CMSIS_HAS_POOL_STATIC
/** A static pool's memory except its buffer: the record, then the layer's control block (an
 *  array of RTOSAL_CMSIS_POOL_CB_SIZE bytes off RTX and Zephyr). */
typedef struct
{
  rtosal_cmsis_pool_t head;
#if defined(__ZEPHYR__)
  struct cmsis_rtos_mempool_cb cb;
#elif defined(RTOSAL_CMSIS_RTX)
  osRtxMemoryPool_t cb;
#else
  rtosal_cmsis_cb_word_t cb[((RTOSAL_CMSIS_POOL_CB_SIZE) + sizeof(rtosal_cmsis_cb_word_t) -
                             1U) /
                            sizeof(rtosal_cmsis_cb_word_t)];
#endif
} rtosal_cmsis_pool_storage_t;
#endif

/* ---- The hooks and the wait ---- */

/** The lock (rtosal_lock_fn_t): @p mutex is an osMutexId_t; take is mutex_lock(mutex,
 *  RTOSAL_WAIT_FOREVER), release mutex_unlock(): true when done. Threads only. */
bool rtosal_cmsis_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): sets RTOSAL_CMSIS_WAKE_FLAG on @p thread, an osThreadId_t.
 *  From a thread, an interrupt or a timer callback. */
void rtosal_cmsis_wake(void *thread);

/** Sleep until a wake or @p ms (rounded up to kernel ticks, at least one; no forever): true
 *  when woken. In the thread that waits. */
bool rtosal_cmsis_wait(uint32_t ms);

/** The calling thread's id, the wake's object: call it in the thread that waits. */
osThreadId_t rtosal_cmsis_wake_self(void);

/* ---- Mutexes ---- */

/** A mutex in @p cb_mem, @p cb_size bytes (docs/cmsis.md has the sizes): the id, or NULL for
 *  a NULL @p cb_mem or on failure. Threads and start-up code. */
osMutexId_t rtosal_cmsis_mutex_create_static(void *cb_mem, uint32_t cb_size);

/** End a mutex made by rtosal_cmsis_mutex_create_static(): true when osMutexDelete() is osOK.
 *  Threads only. */
bool rtosal_cmsis_mutex_delete_static(osMutexId_t mutex);

/** A mutex from the RTOS's memory: the id, or NULL. Threads and start-up code. */
osMutexId_t rtosal_cmsis_mutex_create_heap(void);

/** End a mutex made by rtosal_cmsis_mutex_create_heap(): true when osMutexDelete() is osOK.
 *  Threads only. */
bool rtosal_cmsis_mutex_delete_heap(osMutexId_t mutex);

/** Lock @p mutex, waiting up to @p ms: true if locked; false if not in time, for NULL, or on
 *  an RTOS error. Threads only. */
bool rtosal_cmsis_mutex_lock(osMutexId_t mutex, uint32_t ms);

/** Unlock @p mutex: true when done; false for NULL, a mutex the caller doesn't hold, or an
 *  RTOS error. Threads only. */
bool rtosal_cmsis_mutex_unlock(osMutexId_t mutex);

/** A recursive mutex in @p cb_mem, @p cb_size bytes: the id, or NULL for a NULL @p cb_mem or
 *  on failure. Threads and start-up code. */
osMutexId_t rtosal_cmsis_recursive_mutex_create_static(void *cb_mem, uint32_t cb_size);

/** End a recursive mutex made by rtosal_cmsis_recursive_mutex_create_static(): true when
 *  done. Threads only. */
bool rtosal_cmsis_recursive_mutex_delete_static(osMutexId_t mutex);

/** A recursive mutex from the RTOS's memory: the id, or NULL. Threads and start-up code. */
osMutexId_t rtosal_cmsis_recursive_mutex_create_heap(void);

/** End a recursive mutex made by rtosal_cmsis_recursive_mutex_create_heap(): true when done.
 *  Threads only. */
bool rtosal_cmsis_recursive_mutex_delete_heap(osMutexId_t mutex);

/** Lock a recursive mutex, waiting up to @p ms (its owner may lock it again): true if
 *  locked. Threads only. */
bool rtosal_cmsis_recursive_mutex_lock(osMutexId_t mutex, uint32_t ms);

/** Undo one lock of a recursive mutex: true when done. Threads only. */
bool rtosal_cmsis_recursive_mutex_unlock(osMutexId_t mutex);

/** The lock hook (rtosal_lock_fn_t) on a recursive mutex. Threads only. */
bool rtosal_cmsis_recursive_lock(void *mutex, bool take);

/* ---- Semaphores ---- */

/** A semaphore counting to @p max (1: binary) from @p initial, in @p cb_mem (@p cb_size
 *  bytes): the id; NULL for a NULL @p cb_mem, @p max 0 or @p initial > @p max. Start-up too. */
osSemaphoreId_t rtosal_cmsis_semaphore_create_static(void *cb_mem, uint32_t cb_size,
                                                     uint32_t max, uint32_t initial);

/** End a semaphore made by rtosal_cmsis_semaphore_create_static() (no thread may wait): true
 *  when done. Threads only. */
bool rtosal_cmsis_semaphore_delete_static(osSemaphoreId_t sem);

/** A semaphore from the RTOS's memory: the id, or NULL as above. Threads and start-up code. */
osSemaphoreId_t rtosal_cmsis_semaphore_create_heap(uint32_t max, uint32_t initial);

/** End a semaphore made by rtosal_cmsis_semaphore_create_heap() (no thread may wait): true
 *  when done. Threads only. */
bool rtosal_cmsis_semaphore_delete_heap(osSemaphoreId_t sem);

/** Add one (or hand it to a waiting thread): true if given; false at max, for NULL, or on an
 *  RTOS error. Threads only. */
bool rtosal_cmsis_semaphore_give(osSemaphoreId_t sem);

/** The same from an interrupt. */
bool rtosal_cmsis_semaphore_give_from_isr(osSemaphoreId_t sem);

/** Take one, waiting up to @p ms: true if taken. Threads only. */
bool rtosal_cmsis_semaphore_take(osSemaphoreId_t sem, uint32_t ms);

/** The current count (0 for NULL). Threads only. */
uint32_t rtosal_cmsis_semaphore_count(osSemaphoreId_t sem);

/* ---- Queues ---- */

/** A queue of @p length items of @p item_size bytes in @p cb_mem (@p cb_size bytes) and
 *  @p mq_mem (@p mq_size bytes): the id, or NULL. Threads and start-up code. */
osMessageQueueId_t rtosal_cmsis_queue_create_static(void *cb_mem, uint32_t cb_size,
                                                    void *mq_mem, uint32_t mq_size,
                                                    uint32_t item_size, uint32_t length);

/** End a queue made by rtosal_cmsis_queue_create_static(): true when done. Threads only. */
bool rtosal_cmsis_queue_delete_static(osMessageQueueId_t queue);

/** A queue from the RTOS's memory: the id, or NULL. Threads and start-up code. */
osMessageQueueId_t rtosal_cmsis_queue_create_heap(uint32_t item_size, uint32_t length);

/** End a queue made by rtosal_cmsis_queue_create_heap(): true when done. Threads only. */
bool rtosal_cmsis_queue_delete_heap(osMessageQueueId_t queue);

/** Copy @p item to the back, waiting up to @p ms for room: true if sent; false if still
 *  full, for a NULL @p queue or @p item, or on an RTOS error. Threads only. */
bool rtosal_cmsis_queue_send(osMessageQueueId_t queue, const void *item, uint32_t ms);

/** The same from an interrupt, never waiting. */
bool rtosal_cmsis_queue_send_from_isr(osMessageQueueId_t queue, const void *item);

/** Take the oldest item into @p item, waiting up to @p ms for one: true if received. Threads
 *  only. */
bool rtosal_cmsis_queue_receive(osMessageQueueId_t queue, void *item, uint32_t ms);

/** How many items are in it now (0 for NULL). Threads only. */
uint32_t rtosal_cmsis_queue_count(osMessageQueueId_t queue);

/** Empty it (only when no thread is blocked sending): true when done. Threads only. */
bool rtosal_cmsis_queue_reset(osMessageQueueId_t queue);

/** The queue wake (rtosal_wake_fn_t): @p arg is a rtosal_cmsis_queue_wake_t; sends its item
 *  without waiting, dropped when the queue is full. From a thread or an interrupt. */
void rtosal_cmsis_queue_wake(void *arg);

/* ---- Threads ---- */

#if RTOSAL_CMSIS_HAS_THREAD_STATIC
/** A thread in @p storage with @p stack (@p stack_bytes), started at once, running
 *  @p entry(@p arg) at @p priority: the handle, or NULL. Threads and start-up code. */
rtosal_cmsis_thread_t *rtosal_cmsis_thread_create_static(rtosal_cmsis_thread_storage_t *storage,
                                                         uint64_t *stack, uint32_t stack_bytes,
                                                         rtosal_thread_fn_t entry, void *arg,
                                                         osPriority_t priority,
                                                         const char *name);

/** Release a thread made by rtosal_cmsis_thread_create_static(), stopping it first if it
 *  hasn't ended: true when done. Another thread only. */
bool rtosal_cmsis_thread_delete_static(rtosal_cmsis_thread_t *thread);
#endif

#if RTOSAL_CMSIS_HAS_THREAD
/** The same, the record from malloc() and the rest from the layer (@p stack_bytes 0: the
 *  layer's default): the handle, or NULL. Threads and start-up code. */
rtosal_cmsis_thread_t *rtosal_cmsis_thread_create_heap(uint32_t stack_bytes,
                                                       rtosal_thread_fn_t entry, void *arg,
                                                       osPriority_t priority,
                                                       const char *name);

/** Release a thread made by rtosal_cmsis_thread_create_heap(), stopping it first if it
 *  hasn't ended, and free its record: true when done. Another thread only. */
bool rtosal_cmsis_thread_delete_heap(rtosal_cmsis_thread_t *thread);

/** Wait until @p thread has ended (no timeout): true once it has; false for NULL, yourself,
 *  the kernel not running, or an RTOS error. Threads only. */
bool rtosal_cmsis_thread_join(rtosal_cmsis_thread_t *thread);

/** The calling thread's handle; NULL in a thread OpenRTOSAL didn't create. Threads only. */
rtosal_cmsis_thread_t *rtosal_cmsis_thread_self(void);

/** Change its priority (osPriorityIdle + 1 to osPriorityISR - 1): true when done. Threads
 *  only. */
bool rtosal_cmsis_thread_set_priority(rtosal_cmsis_thread_t *thread, osPriority_t priority);

/** Stop it (osThreadSuspend()): true when done. Threads only. */
bool rtosal_cmsis_thread_suspend(rtosal_cmsis_thread_t *thread);

/** Restart it (osThreadResume()): true when done. Threads only. */
bool rtosal_cmsis_thread_resume(rtosal_cmsis_thread_t *thread);
#endif

/** A thread nobody joins (osThreadNew(), detached, no record): true if it started. On
 *  CMSIS-FreeRTOS @p entry must not return (docs/cmsis.md). Threads and start-up code. */
bool rtosal_cmsis_thread_create_detached(uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                         void *arg, osPriority_t priority, const char *name);

/* ---- Time ---- */

/** Milliseconds from an arbitrary origin, wrapping modulo 2^32 (compare with unsigned
 *  subtraction). Threads, interrupts and timer callbacks. */
uint32_t rtosal_cmsis_time_ms(void);

/** The same, from an interrupt. */
uint32_t rtosal_cmsis_time_ms_from_isr(void);

#if RTOSAL_CMSIS_HAS_TIME_MS64
/** Milliseconds since boot, not wrapping (Zephyr's layer). Threads, interrupts and timer
 *  callbacks. */
uint64_t rtosal_cmsis_time_ms64(void);
#endif

/* ---- Event flags ---- */

#if RTOSAL_CMSIS_HAS_EVENT_FLAGS
/** An event-flags group in @p cb_mem, @p cb_size bytes: the id, or NULL for a NULL @p cb_mem
 *  or on failure. Threads and start-up code. */
osEventFlagsId_t rtosal_cmsis_event_flags_create_static(void *cb_mem, uint32_t cb_size);

/** End a group made by rtosal_cmsis_event_flags_create_static() (no thread may wait): true
 *  when done. Threads only. */
bool rtosal_cmsis_event_flags_delete_static(osEventFlagsId_t flags);

/** An event-flags group from the RTOS's memory: the id, or NULL. Threads and start-up code. */
osEventFlagsId_t rtosal_cmsis_event_flags_create_heap(void);

/** End a group made by rtosal_cmsis_event_flags_create_heap() (no thread may wait): true when
 *  done. Threads only. */
bool rtosal_cmsis_event_flags_delete_heap(osEventFlagsId_t flags);

/** OR @p bits in: true when done; false for NULL, or @p bits 0 or outside
 *  RTOSAL_CMSIS_EVENT_FLAGS_BITS. Threads only. */
bool rtosal_cmsis_event_flags_set(osEventFlagsId_t flags, uint32_t bits);

/** The same from an interrupt: true when done or queued (CMSIS-FreeRTOS defers it). */
bool rtosal_cmsis_event_flags_set_from_isr(osEventFlagsId_t flags, uint32_t bits);

/** Clear @p bits: true when done; false for NULL, or @p bits 0 or outside the usable bits.
 *  Threads only. */
bool rtosal_cmsis_event_flags_clear(osEventFlagsId_t flags, uint32_t bits);

/** The bits set now (0 for NULL). Threads only. */
uint32_t rtosal_cmsis_event_flags_get(osEventFlagsId_t flags);

/** Wait up to @p ms until any or all (@p mode) of @p bits are set: true if in time, *@p got
 *  (if not NULL) the value & @p bits (0 on false). Threads only. */
bool rtosal_cmsis_event_flags_wait(osEventFlagsId_t flags, uint32_t bits, uint32_t mode,
                                   uint32_t ms, uint32_t *got);
#endif

/* ---- Thread flags ---- */

#if RTOSAL_CMSIS_HAS_THREAD_FLAGS
/** OR @p bits into @p thread's flags: true when done; false for NULL, or @p bits 0 or
 *  outside RTOSAL_CMSIS_THREAD_FLAGS_BITS. Threads only. */
bool rtosal_cmsis_thread_flags_set(rtosal_cmsis_thread_t *thread, uint32_t bits);

/** The same from an interrupt; also false while @p thread is still being created. */
bool rtosal_cmsis_thread_flags_set_from_isr(rtosal_cmsis_thread_t *thread, uint32_t bits);

/** The calling thread waits up to @p ms for any or all (@p mode) of @p bits: as
 *  rtosal_cmsis_event_flags_wait(). In a thread OpenRTOSAL created. */
bool rtosal_cmsis_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms, uint32_t *got);

/** Clear the calling thread's @p bits: true when done; false for bad @p bits or in a thread
 *  OpenRTOSAL didn't create. */
bool rtosal_cmsis_thread_flags_clear(uint32_t bits);

/** The calling thread's flags (0 in a thread OpenRTOSAL didn't create). */
uint32_t rtosal_cmsis_thread_flags_get(void);
#endif

/* ---- Timers ---- */

#if RTOSAL_CMSIS_HAS_TIMER_STATIC
/** A stopped timer in @p storage that calls @p fn(@p arg) once or (@p periodic) every
 *  @p period_ms: the handle; NULL for a NULL @p fn, a period 0 or too long. Start-up too. */
rtosal_cmsis_timer_t *rtosal_cmsis_timer_create_static(rtosal_cmsis_timer_storage_t *storage,
                                                       rtosal_timer_fn_t fn, void *arg,
                                                       uint32_t period_ms, bool periodic);

/** End a timer made by rtosal_cmsis_timer_create_static(): true when done (false again
 *  after). Threads only, not its callback. */
bool rtosal_cmsis_timer_delete_static(rtosal_cmsis_timer_t *timer);
#endif

#if RTOSAL_CMSIS_HAS_TIMER
/** The same, the record from malloc() and the control block from the layer: the handle, or
 *  NULL. Threads and start-up code. */
rtosal_cmsis_timer_t *rtosal_cmsis_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                     uint32_t period_ms, bool periodic);

/** End a timer made by rtosal_cmsis_timer_create_heap() and free its record: true when done.
 *  Threads only, not its callback. */
bool rtosal_cmsis_timer_delete_heap(rtosal_cmsis_timer_t *timer);

/** Start it, or restart it: the next call one period from now. True when done; false if
 *  the command can't be queued, or once delete has started. Threads only. */
bool rtosal_cmsis_timer_start(rtosal_cmsis_timer_t *timer);

/** Stop it (a stopped timer: true): true when done; false when the layer can't tell yet
 *  (stop again), or once delete has started. Threads only. */
bool rtosal_cmsis_timer_stop(rtosal_cmsis_timer_t *timer);

/** A new period: a running timer restarts with it, a stopped one keeps it for its next
 *  start. True when done; false for 0 or too long, or as start. Threads only. */
bool rtosal_cmsis_timer_set_period(rtosal_cmsis_timer_t *timer, uint32_t period_ms);

/** Whether it runs (briefly stale right after start, stop or a one-shot's end on some
 *  layers: docs/cmsis.md). Threads only. */
bool rtosal_cmsis_timer_is_active(rtosal_cmsis_timer_t *timer);
#endif

/* ---- Memory pools ---- */

#if RTOSAL_CMSIS_HAS_POOL_STATIC
/** A pool of @p count blocks of @p block_size bytes in @p buffer (@p buffer_words, at least
 *  RTOSAL_CMSIS_POOL_WORDS(), aligned): the handle, or NULL. Threads and start-up code. */
rtosal_cmsis_pool_t *rtosal_cmsis_pool_create_static(rtosal_cmsis_pool_storage_t *storage,
                                                     rtosal_cmsis_pool_word_t *buffer,
                                                     uint32_t buffer_words,
                                                     uint32_t block_size, uint32_t count);

/** End a pool made by rtosal_cmsis_pool_create_static() (its blocks become invalid): true
 *  when done. Threads only. */
bool rtosal_cmsis_pool_delete_static(rtosal_cmsis_pool_t *pool);
#endif

#if RTOSAL_CMSIS_HAS_POOL
/** The same, record and buffer from malloc() and the control block from the layer: the
 *  handle, or NULL. Threads and start-up code. */
rtosal_cmsis_pool_t *rtosal_cmsis_pool_create_heap(uint32_t block_size, uint32_t count);

/** End a pool made by rtosal_cmsis_pool_create_heap() and free its memory: true when done.
 *  Threads only. */
bool rtosal_cmsis_pool_delete_heap(rtosal_cmsis_pool_t *pool);

/** A free block, waiting up to @p ms for one (a forever wait may end early): the block, or
 *  NULL. Threads only. */
void *rtosal_cmsis_pool_alloc(rtosal_cmsis_pool_t *pool, uint32_t ms);

/** A free block without waiting, from an interrupt: the block, or NULL. */
void *rtosal_cmsis_pool_alloc_from_isr(rtosal_cmsis_pool_t *pool);

/** Return @p block: true when done; false for NULL or a pointer that isn't a block of
 *  @p pool. Threads only. */
bool rtosal_cmsis_pool_free(rtosal_cmsis_pool_t *pool, void *block);

/** The same from an interrupt. */
bool rtosal_cmsis_pool_free_from_isr(rtosal_cmsis_pool_t *pool, void *block);

/** How many blocks are free now (0 for NULL). Threads only. */
uint32_t rtosal_cmsis_pool_available(rtosal_cmsis_pool_t *pool);
#endif

/* ---- calloc, free, sleep and the kernel's start ---- */

#if RTOSAL_CMSIS_HAS_CALLOC
/** @p count items of @p size bytes from the kernel, zeroed, 8-byte aligned; NULL for 0, too
 *  much (docs/cmsis.md) or no memory. Threads, and start-up code after scheduler_init. */
void *rtosal_cmsis_calloc(uint32_t count, uint32_t size);

/** Free memory from rtosal_cmsis_calloc(); NULL does nothing. Threads only. */
void rtosal_cmsis_free(void *p);
#endif

/** Sleep @p ms, rounded up to ticks (osDelay()): 0 doesn't wait, 0xFFFFFFFF passes
 *  osWaitForever (forever on RTX; the layer's longest delay elsewhere). Threads only. */
void rtosal_cmsis_sleep_ms(uint32_t ms);

/** Whether the kernel has started: true while running, locked or suspended; always true on
 *  Zephyr's layer. Threads and start-up code. */
bool rtosal_cmsis_scheduler_running(void);

/** Initialize the kernel (osKernelInitialize()) while it is still inactive: true once it is
 *  initialized (also when it was already, and always on Zephyr's layer). Start-up code. */
bool rtosal_cmsis_scheduler_init(void);

/** Start the kernel (osKernelStart()) when it isn't running yet. Returns only when it couldn't
 *  start, or ran already (always on Zephyr's layer): false. Start-up code. */
bool rtosal_cmsis_scheduler_start(void);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_CMSIS_H */
