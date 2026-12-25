/**
 * @file rtosal_freertos.h
 * @brief OpenRTOSAL on FreeRTOS V10.4.0 or later: the lock, wake and wait hooks; mutexes,
 *        semaphores, queues, threads (also detached), time, sleep, event and thread flags,
 *        software timers, memory pools, calloc and free, and the scheduler's start.
 *
 * Build: CMake links rtosal_freertos; ESP-IDF adds this repository's folder as the component
 * OpenRTOSAL (REQUIRES OpenRTOSAL); elsewhere add rtosal_freertos.c and src/ to the build.
 * Gates and the settings they need, contexts, limits, ESP-IDF and SMP: docs/freertos.md;
 * the rules every RTOS shares: the topic docs (README.md lists them).
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_FREERTOS_H
#define RTOSAL_FREERTOS_H

#include <stddef.h>

#include "rtosal.h"

#if defined(ESP_PLATFORM)
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#else
#include "FreeRTOS.h"
#include "event_groups.h"
#include "queue.h"
#include "semphr.h"
#include "task.h"
#include "timers.h"
#endif

/** The waiting task's notification used for the wake: 0 unless defined build-wide. */
#ifndef RTOSAL_FREERTOS_NOTIFY_INDEX
#define RTOSAL_FREERTOS_NOTIFY_INDEX 0
#endif

#if !defined(configTASK_NOTIFICATION_ARRAY_ENTRIES)
#error "OpenRTOSAL's FreeRTOS adapter needs FreeRTOS V10.4.0 or later (indexed task notifications)"
#elif (RTOSAL_FREERTOS_NOTIFY_INDEX) >= (configTASK_NOTIFICATION_ARRAY_ENTRIES)
#error "RTOSAL_FREERTOS_NOTIFY_INDEX must be below configTASK_NOTIFICATION_ARRAY_ENTRIES"
#endif

/* The wake and thread flags are task notifications: without them the link would fail on
 * FreeRTOS's notify functions, without naming the cause. */
#if defined(configUSE_TASK_NOTIFICATIONS) && (configUSE_TASK_NOTIFICATIONS != 1)
#error "OpenRTOSAL's FreeRTOS adapter needs configUSE_TASK_NOTIFICATIONS 1 (FreeRTOS's default)"
#endif

/** The notification used for thread flags: RTOSAL_FREERTOS_NOTIFY_INDEX + 1 unless defined
 *  build-wide; the default outside the array drops thread flags, a defined one is an #error. */
#if defined(RTOSAL_FREERTOS_FLAGS_INDEX)
#if ((RTOSAL_FREERTOS_FLAGS_INDEX) < 0) ||                                                        \
    ((RTOSAL_FREERTOS_FLAGS_INDEX) >= (configTASK_NOTIFICATION_ARRAY_ENTRIES))
#error "RTOSAL_FREERTOS_FLAGS_INDEX must be below configTASK_NOTIFICATION_ARRAY_ENTRIES"
#endif
#else
#define RTOSAL_FREERTOS_FLAGS_INDEX ((RTOSAL_FREERTOS_NOTIFY_INDEX) + 1)
#endif
#if (RTOSAL_FREERTOS_FLAGS_INDEX) == (RTOSAL_FREERTOS_NOTIFY_INDEX)
#error "RTOSAL_FREERTOS_FLAGS_INDEX must differ from RTOSAL_FREERTOS_NOTIFY_INDEX"
#endif

/* Which helpers this configuration has (docs/freertos.md). FreeRTOS.h defines every switch
 * used here, except the core counts, the MPU switch and the tick width, tested first. */
#if (configSUPPORT_STATIC_ALLOCATION == 1) && (configUSE_MUTEXES == 1)
#define RTOSAL_FREERTOS_HAS_MUTEX_STATIC 1
#else
#define RTOSAL_FREERTOS_HAS_MUTEX_STATIC 0
#endif
#if (configSUPPORT_DYNAMIC_ALLOCATION == 1) && (configUSE_MUTEXES == 1)
#define RTOSAL_FREERTOS_HAS_MUTEX_HEAP 1
#else
#define RTOSAL_FREERTOS_HAS_MUTEX_HEAP 0
#endif
#if (INCLUDE_xTaskGetCurrentTaskHandle == 1) || (configUSE_MUTEXES == 1)
#define RTOSAL_FREERTOS_HAS_WAKE_SELF 1
#else
#define RTOSAL_FREERTOS_HAS_WAKE_SELF 0
#endif

/* Recursive mutexes (FreeRTOS itself refuses them without configUSE_MUTEXES 1). */
#if (configUSE_RECURSIVE_MUTEXES == 1)
#define RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX 1
#else
#define RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX 0
#endif
#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX && (configSUPPORT_STATIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_STATIC 1
#else
#define RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_STATIC 0
#endif
#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX && (configSUPPORT_DYNAMIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_HEAP 1
#else
#define RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_HEAP 0
#endif

/* Semaphores and queues: each kind of memory needs its allocation switch. */
#if (configSUPPORT_STATIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_SEMAPHORE_STATIC 1
#define RTOSAL_FREERTOS_HAS_QUEUE_STATIC 1
#else
#define RTOSAL_FREERTOS_HAS_SEMAPHORE_STATIC 0
#define RTOSAL_FREERTOS_HAS_QUEUE_STATIC 0
#endif
#if (configSUPPORT_DYNAMIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_SEMAPHORE_HEAP 1
#define RTOSAL_FREERTOS_HAS_QUEUE_HEAP 1
#else
#define RTOSAL_FREERTOS_HAS_SEMAPHORE_HEAP 0
#define RTOSAL_FREERTOS_HAS_QUEUE_HEAP 0
#endif
#if (configUSE_COUNTING_SEMAPHORES == 1)
#define RTOSAL_FREERTOS_HAS_COUNTING_SEMAPHORE 1
#else
#define RTOSAL_FREERTOS_HAS_COUNTING_SEMAPHORE 0
#endif

/** 1 with the MPU wrappers (portUSING_MPU_WRAPPERS 1): then threads, thread flags, timers,
 *  pools and the event-flag set from an interrupt aren't declared. */
#if defined(portUSING_MPU_WRAPPERS) && (portUSING_MPU_WRAPPERS == 1)
#define RTOSAL_FREERTOS_MPU_WRAPPERS 1
#else
#define RTOSAL_FREERTOS_MPU_WRAPPERS 0
#endif

/* Threads: none with the MPU wrappers, none on a multi-core kernel from before V11, else
 * where the calls they need exist. */
#if RTOSAL_FREERTOS_MPU_WRAPPERS ||                                                             \
    (!defined(configNUMBER_OF_CORES) &&                                                         \
     ((defined(configNUM_CORES) && (configNUM_CORES > 1)) ||                                    \
      (defined(portNUM_PROCESSORS) && (portNUM_PROCESSORS > 1))))
#define RTOSAL_FREERTOS_HAS_THREAD 0
#elif (INCLUDE_vTaskSuspend == 1) && (INCLUDE_vTaskDelete == 1) &&                              \
    RTOSAL_FREERTOS_HAS_WAKE_SELF &&                                                            \
    ((INCLUDE_xTaskGetSchedulerState == 1) || (configUSE_TIMERS == 1))
#define RTOSAL_FREERTOS_HAS_THREAD 1
#else
#define RTOSAL_FREERTOS_HAS_THREAD 0
#endif
#define RTOSAL_FREERTOS_HAS_THREAD_SELF RTOSAL_FREERTOS_HAS_THREAD
#if RTOSAL_FREERTOS_HAS_THREAD && (configSUPPORT_STATIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_THREAD_STATIC 1
#else
#define RTOSAL_FREERTOS_HAS_THREAD_STATIC 0
#endif
#if RTOSAL_FREERTOS_HAS_THREAD_STATIC && (configSUPPORT_DYNAMIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_THREAD_HEAP 1
#else
#define RTOSAL_FREERTOS_HAS_THREAD_HEAP 0
#endif
#if RTOSAL_FREERTOS_HAS_THREAD && (INCLUDE_vTaskPrioritySet == 1)
#define RTOSAL_FREERTOS_HAS_THREAD_PRIORITY 1
#else
#define RTOSAL_FREERTOS_HAS_THREAD_PRIORITY 0
#endif

/* Time: time_ms64 where the tick count is at least 32 bits wide; the usable event-flag bits
 * follow the same width (FreeRTOS keeps an event group's top 8 bits). */
#define RTOSAL_FREERTOS_HAS_TIME_MS 1
#define RTOSAL_FREERTOS_HAS_TIME_MS_FROM_ISR 1
#if defined(configTICK_TYPE_WIDTH_IN_BITS) &&                                                   \
    (configTICK_TYPE_WIDTH_IN_BITS == TICK_TYPE_WIDTH_16_BITS)
#define RTOSAL_FREERTOS_HAS_TIME_MS64 0
#define RTOSAL_FREERTOS_EVENT_FLAGS_BITS 0x000000FFU
#elif defined(configTICK_TYPE_WIDTH_IN_BITS) &&                                                 \
    (configTICK_TYPE_WIDTH_IN_BITS == TICK_TYPE_WIDTH_32_BITS)
#define RTOSAL_FREERTOS_HAS_TIME_MS64 1
#define RTOSAL_FREERTOS_EVENT_FLAGS_BITS 0x00FFFFFFU
#elif defined(configTICK_TYPE_WIDTH_IN_BITS)
#define RTOSAL_FREERTOS_HAS_TIME_MS64 1
#define RTOSAL_FREERTOS_EVENT_FLAGS_BITS 0xFFFFFFFFU
#elif (configUSE_16_BIT_TICKS == 1)
#define RTOSAL_FREERTOS_HAS_TIME_MS64 0
#define RTOSAL_FREERTOS_EVENT_FLAGS_BITS 0x000000FFU
#else
#define RTOSAL_FREERTOS_HAS_TIME_MS64 1
#define RTOSAL_FREERTOS_EVENT_FLAGS_BITS 0x00FFFFFFU
#endif

/* Event flags: event groups (configUSE_EVENT_GROUPS from V11; always there before); the set
 * from an interrupt is deferred to the timer task. */
#if !defined(configUSE_EVENT_GROUPS) || (configUSE_EVENT_GROUPS == 1)
#define RTOSAL_FREERTOS_HAS_EVENT_FLAGS 1
#else
#define RTOSAL_FREERTOS_HAS_EVENT_FLAGS 0
#endif
#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS && (configSUPPORT_STATIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_EVENT_FLAGS_STATIC 1
#else
#define RTOSAL_FREERTOS_HAS_EVENT_FLAGS_STATIC 0
#endif
#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS && (configSUPPORT_DYNAMIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_EVENT_FLAGS_HEAP 1
#else
#define RTOSAL_FREERTOS_HAS_EVENT_FLAGS_HEAP 0
#endif
#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS && (configUSE_TIMERS == 1) &&                              \
    (INCLUDE_xTimerPendFunctionCall == 1) && !RTOSAL_FREERTOS_MPU_WRAPPERS
#define RTOSAL_FREERTOS_HAS_EVENT_FLAGS_FROM_ISR 1
#else
#define RTOSAL_FREERTOS_HAS_EVENT_FLAGS_FROM_ISR 0
#endif

/* Timers: the timer task, pended function calls, kernel V10.4.4 or later (before, the timer
 * task could queue commands to itself), no MPU wrappers; the heap kind needs static too. */
#if (configUSE_TIMERS == 1) && (INCLUDE_xTimerPendFunctionCall == 1) &&                         \
    !RTOSAL_FREERTOS_MPU_WRAPPERS && defined(tskKERNEL_VERSION_MAJOR) &&                        \
    defined(tskKERNEL_VERSION_MINOR) && defined(tskKERNEL_VERSION_BUILD) &&                     \
    ((tskKERNEL_VERSION_MAJOR > 10) ||                                                          \
     ((tskKERNEL_VERSION_MAJOR == 10) &&                                                        \
      ((tskKERNEL_VERSION_MINOR > 4) ||                                                         \
       ((tskKERNEL_VERSION_MINOR == 4) && (tskKERNEL_VERSION_BUILD >= 4)))))
#define RTOSAL_FREERTOS_HAS_TIMER 1
#else
#define RTOSAL_FREERTOS_HAS_TIMER 0
#endif
#if RTOSAL_FREERTOS_HAS_TIMER && (configSUPPORT_STATIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_TIMER_STATIC 1
#else
#define RTOSAL_FREERTOS_HAS_TIMER_STATIC 0
#endif
#if RTOSAL_FREERTOS_HAS_TIMER_STATIC && (configSUPPORT_DYNAMIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_TIMER_HEAP 1
#else
#define RTOSAL_FREERTOS_HAS_TIMER_HEAP 0
#endif

/* Thread flags: OpenRTOSAL's threads, with RTOSAL_FREERTOS_FLAGS_INDEX inside the
 * notification array. */
#if RTOSAL_FREERTOS_HAS_THREAD &&                                                               \
    ((RTOSAL_FREERTOS_FLAGS_INDEX) < (configTASK_NOTIFICATION_ARRAY_ENTRIES))
#define RTOSAL_FREERTOS_HAS_THREAD_FLAGS 1
#else
#define RTOSAL_FREERTOS_HAS_THREAD_FLAGS 0
#endif
#define RTOSAL_FREERTOS_HAS_THREAD_FLAGS_SELF RTOSAL_FREERTOS_HAS_THREAD_FLAGS
#define RTOSAL_FREERTOS_HAS_THREAD_FLAGS_FROM_ISR RTOSAL_FREERTOS_HAS_THREAD_FLAGS

/** The usable thread-flag bits (a task notification value). */
#define RTOSAL_FREERTOS_THREAD_FLAGS_BITS 0xFFFFFFFFU

/* Memory pools: a counting semaphore, no MPU wrappers; the heap kind needs static too. */
#if (configUSE_COUNTING_SEMAPHORES == 1) && !RTOSAL_FREERTOS_MPU_WRAPPERS
#define RTOSAL_FREERTOS_HAS_POOL 1
#else
#define RTOSAL_FREERTOS_HAS_POOL 0
#endif
#define RTOSAL_FREERTOS_HAS_POOL_FROM_ISR RTOSAL_FREERTOS_HAS_POOL
#if RTOSAL_FREERTOS_HAS_POOL && (configSUPPORT_STATIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_POOL_STATIC 1
#else
#define RTOSAL_FREERTOS_HAS_POOL_STATIC 0
#endif
#if RTOSAL_FREERTOS_HAS_POOL_STATIC && (configSUPPORT_DYNAMIC_ALLOCATION == 1)
#define RTOSAL_FREERTOS_HAS_POOL_HEAP 1
#else
#define RTOSAL_FREERTOS_HAS_POOL_HEAP 0
#endif

/* A thread nobody joins (xTaskCreate() alone, no record) and calloc/free (FreeRTOS's heap):
 * the heap, no MPU wrappers (an unprivileged task couldn't reach the entry's data or the
 * heap). Neither needs the calls OpenRTOSAL's own threads need. */
#if (configSUPPORT_DYNAMIC_ALLOCATION == 1) && !RTOSAL_FREERTOS_MPU_WRAPPERS
#define RTOSAL_FREERTOS_HAS_THREAD_DETACHED 1
#define RTOSAL_FREERTOS_HAS_CALLOC 1
#else
#define RTOSAL_FREERTOS_HAS_THREAD_DETACHED 0
#define RTOSAL_FREERTOS_HAS_CALLOC 0
#endif

/* Sleep: vTaskDelay(). */
#if (INCLUDE_vTaskDelay == 1)
#define RTOSAL_FREERTOS_HAS_SLEEP 1
#else
#define RTOSAL_FREERTOS_HAS_SLEEP 0
#endif

/* The scheduler's start and state: xTaskGetSchedulerState(). */
#if (INCLUDE_xTaskGetSchedulerState == 1) || (configUSE_TIMERS == 1)
#define RTOSAL_FREERTOS_HAS_SCHEDULER 1
#else
#define RTOSAL_FREERTOS_HAS_SCHEDULER 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Storage for a mutex in your memory (rtosal_freertos_mutex_create_static()). */
typedef StaticSemaphore_t rtosal_freertos_mutex_t;

/** Storage for a recursive mutex (rtosal_freertos_recursive_mutex_create_static()). */
typedef StaticSemaphore_t rtosal_freertos_recursive_mutex_t;

/** Storage for a semaphore (rtosal_freertos_semaphore_create_static()). */
typedef StaticSemaphore_t rtosal_freertos_semaphore_t;

/** Storage for a queue's control block (rtosal_freertos_queue_create_static()). */
typedef StaticQueue_t rtosal_freertos_queue_t;

/** Storage for an event-flag group (rtosal_freertos_event_flags_create_static()). */
typedef StaticEventGroup_t rtosal_freertos_event_flags_t;

/** The queue wake's argument: rtosal_freertos_queue_wake() sends *item to queue. */
typedef struct
{
  QueueHandle_t queue; /**< the queue the wake sends to */
  const void *item;    /**< what it sends: the queue's item_size bytes, kept alive by you */
} rtosal_freertos_queue_wake_t;

/** A timer's record: in your memory (create_static) or from FreeRTOS's heap (create_heap); the
 *  handle is its address. Its fields are OpenRTOSAL's. */
typedef struct rtosal_freertos_timer
{
  StaticTimer_t timer;  /**< the FreeRTOS timer (first: its handle is this address) */
  rtosal_timer_fn_t fn; /**< the callback */
  void *arg;            /**< its argument */
  TickType_t period;    /**< the period in ticks */
  bool periodic;        /**< periodic (true) or one-shot */
  uint8_t state;        /**< stopped, running, or a step of its delete */
  uint64_t start;       /**< the tick count (with its overflow count) at the last start */
} rtosal_freertos_timer_t;

/** A pool buffer's element: rtosal_freertos_pool_create_static() takes an array of them. */
typedef union
{
  uint64_t u64; /**< for the alignment of uint64_t */
  void *ptr;    /**< and of a pointer */
} rtosal_freertos_pool_word_t;

/** Helper for RTOSAL_FREERTOS_POOL_ALIGN (offsetof on a named struct). */
typedef struct
{
  char c;                        /**< a byte before */
  rtosal_freertos_pool_word_t w; /**< aligned after it */
} rtosal_freertos_pool_align_t;

/** The alignment of every pool block (a size_t): that of rtosal_freertos_pool_word_t. */
#define RTOSAL_FREERTOS_POOL_ALIGN offsetof(rtosal_freertos_pool_align_t, w)

/** A block's size in a pool: @p block_size, at least a pointer, rounded up to the alignment. */
#define RTOSAL_FREERTOS_POOL_BLOCK(block_size)                                                  \
  (((((block_size) < sizeof(void *)) ? sizeof(void *) : (block_size)) +                       \
    RTOSAL_FREERTOS_POOL_ALIGN - 1U) /                                                          \
   RTOSAL_FREERTOS_POOL_ALIGN * RTOSAL_FREERTOS_POOL_ALIGN)

/** The rtosal_freertos_pool_word_t count of a static pool's buffer of @p count blocks of
 *  @p block_size bytes. */
#define RTOSAL_FREERTOS_POOL_WORDS(block_size, count)                                           \
  (((RTOSAL_FREERTOS_POOL_BLOCK(block_size) * (count)) + sizeof(rtosal_freertos_pool_word_t) -  \
    1U) /                                                                                       \
   sizeof(rtosal_freertos_pool_word_t))

/** A memory pool's record: the storage for create_static, from FreeRTOS's heap for
 *  create_heap; the handle is its address. Its fields are OpenRTOSAL's. */
typedef struct
{
  StaticSemaphore_t sem_buf; /**< storage for sem */
  SemaphoreHandle_t sem;     /**< counts the free blocks; an alloc that waits waits on it */
  void *free;                /**< the free blocks, each linking the next in its first bytes */
  uint8_t *base;             /**< the first block */
  uint32_t stride;           /**< bytes from one block to the next */
  uint32_t count;            /**< how many blocks */
} rtosal_freertos_pool_t;

/** The lock (rtosal_lock_fn_t) on @p mutex, a SemaphoreHandle_t: locks waiting as long as
 *  needed, or unlocks; false for NULL and an unlock mutex_unlock refuses. From a task only. */
bool rtosal_freertos_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t) from a task: @p task is the waiting task's TaskHandle_t. */
void rtosal_freertos_wake(void *task);

/** The wake from an interrupt: as rtosal_freertos_wake(), from an ISR. */
void rtosal_freertos_wake_from_isr(void *task);

/** Sleep until a wake or @p ms (rounded up to ticks, at least one): true when woken. From the
 *  task that waits. */
bool rtosal_freertos_wait(uint32_t ms);

/** Lock @p mutex, waiting up to @p ms (RTOSAL_NO_WAIT, RTOSAL_WAIT_FOREVER or milliseconds):
 *  true if locked; false if not in time, or for NULL. From a task only. */
bool rtosal_freertos_mutex_lock(SemaphoreHandle_t mutex, uint32_t ms);

/** Unlock @p mutex: true when done; false for NULL, a mutex nobody holds, and (holder check
 *  on: docs/freertos.md) a mutex another task holds. From a task only. */
bool rtosal_freertos_mutex_unlock(SemaphoreHandle_t mutex);

#if RTOSAL_FREERTOS_HAS_MUTEX_STATIC
/** A mutex in @p storage (xSemaphoreCreateMutexStatic()); NULL for a NULL @p storage. From a
 *  task. */
SemaphoreHandle_t rtosal_freertos_mutex_create_static(rtosal_freertos_mutex_t *storage);

/** End a mutex made by rtosal_freertos_mutex_create_static(): its storage may be reused.
 *  False for NULL. From a task. */
bool rtosal_freertos_mutex_delete_static(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_MUTEX_HEAP
/** A mutex from FreeRTOS's heap (xSemaphoreCreateMutex()); NULL when it is full. From a
 *  task. */
SemaphoreHandle_t rtosal_freertos_mutex_create_heap(void);

/** End a mutex made by rtosal_freertos_mutex_create_heap() and free it. False for NULL.
 *  From a task. */
bool rtosal_freertos_mutex_delete_heap(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX
/** Lock a recursive mutex, again if the task holds it already, waiting up to @p ms: true if
 *  locked; false if not in time, or for NULL. From a task only. */
bool rtosal_freertos_recursive_mutex_lock(SemaphoreHandle_t mutex, uint32_t ms);

/** Undo one lock of a recursive mutex: true when done; false for NULL, or when the calling
 *  task doesn't hold it. From a task only. */
bool rtosal_freertos_recursive_mutex_unlock(SemaphoreHandle_t mutex);

/** The lock (rtosal_lock_fn_t) on a recursive mutex: @p take true locks (waiting as long as
 *  needed), false undoes one lock. From a task only. */
bool rtosal_freertos_recursive_lock(void *mutex, bool take);
#endif

#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_STATIC
/** A recursive mutex in @p storage (xSemaphoreCreateRecursiveMutexStatic()); NULL for a NULL
 *  @p storage. From a task. */
SemaphoreHandle_t
rtosal_freertos_recursive_mutex_create_static(rtosal_freertos_recursive_mutex_t *storage);

/** End a recursive mutex made by rtosal_freertos_recursive_mutex_create_static(). False for
 *  NULL. From a task. */
bool rtosal_freertos_recursive_mutex_delete_static(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_HEAP
/** A recursive mutex from FreeRTOS's heap (xSemaphoreCreateRecursiveMutex()); NULL when it
 *  is full. From a task. */
SemaphoreHandle_t rtosal_freertos_recursive_mutex_create_heap(void);

/** End a recursive mutex made by rtosal_freertos_recursive_mutex_create_heap() and free it.
 *  False for NULL. From a task. */
bool rtosal_freertos_recursive_mutex_delete_heap(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_SEMAPHORE_STATIC
/** A semaphore in @p storage counting up to @p max (1: binary), starting at @p initial. NULL
 *  for NULL, max 0, initial above max, or a max FreeRTOS can't take. From a task. */
SemaphoreHandle_t rtosal_freertos_semaphore_create_static(rtosal_freertos_semaphore_t *storage,
                                                          uint32_t max, uint32_t initial);

/** End a semaphore made by rtosal_freertos_semaphore_create_static(): no task may wait on it.
 *  False for NULL. From a task. */
bool rtosal_freertos_semaphore_delete_static(SemaphoreHandle_t semaphore);
#endif

#if RTOSAL_FREERTOS_HAS_SEMAPHORE_HEAP
/** A semaphore from FreeRTOS's heap, as rtosal_freertos_semaphore_create_static(); NULL
 *  also when the heap is full. From a task. */
SemaphoreHandle_t rtosal_freertos_semaphore_create_heap(uint32_t max, uint32_t initial);

/** End a semaphore made by rtosal_freertos_semaphore_create_heap() and free it. False for
 *  NULL. From a task. */
bool rtosal_freertos_semaphore_delete_heap(SemaphoreHandle_t semaphore);
#endif

/** Add one to @p semaphore (or hand it to a waiting task): true if given; false at max, or
 *  for NULL. From a task. */
bool rtosal_freertos_semaphore_give(SemaphoreHandle_t semaphore);

/** rtosal_freertos_semaphore_give() from an interrupt (xSemaphoreGiveFromISR(), then
 *  portYIELD_FROM_ISR()). */
bool rtosal_freertos_semaphore_give_from_isr(SemaphoreHandle_t semaphore);

/** Take one from @p semaphore, waiting up to @p ms: true if taken. From a task only. */
bool rtosal_freertos_semaphore_take(SemaphoreHandle_t semaphore, uint32_t ms);

/** The semaphore's count now; 0 for NULL. From a task. */
uint32_t rtosal_freertos_semaphore_count(SemaphoreHandle_t semaphore);

#if RTOSAL_FREERTOS_HAS_QUEUE_STATIC
/** A queue of @p length items of @p item_size bytes: the control block in @p storage, the
 *  items in @p buffer. NULL for NULL, a size 0, or sizes FreeRTOS can't take. From a task. */
QueueHandle_t rtosal_freertos_queue_create_static(rtosal_freertos_queue_t *storage,
                                                  uint8_t *buffer, uint32_t item_size,
                                                  uint32_t length);

/** End a queue made by rtosal_freertos_queue_create_static(): no task may be blocked on it.
 *  False for NULL. From a task. */
bool rtosal_freertos_queue_delete_static(QueueHandle_t queue);
#endif

#if RTOSAL_FREERTOS_HAS_QUEUE_HEAP
/** A queue from FreeRTOS's heap (xQueueCreate()), as rtosal_freertos_queue_create_static();
 *  NULL also when the heap is full. From a task. */
QueueHandle_t rtosal_freertos_queue_create_heap(uint32_t item_size, uint32_t length);

/** End a queue made by rtosal_freertos_queue_create_heap() and free it: no task may be
 *  blocked on it. False for NULL. From a task. */
bool rtosal_freertos_queue_delete_heap(QueueHandle_t queue);
#endif

/** Copy @p item to the back of @p queue, waiting up to @p ms for room: true if sent; false
 *  if still full, or for a NULL queue or item. From a task. */
bool rtosal_freertos_queue_send(QueueHandle_t queue, const void *item, uint32_t ms);

/** rtosal_freertos_queue_send() from an interrupt, never waiting (xQueueSendFromISR(), then
 *  portYIELD_FROM_ISR()). */
bool rtosal_freertos_queue_send_from_isr(QueueHandle_t queue, const void *item);

/** Take the oldest item of @p queue into @p item, waiting up to @p ms for one: true if
 *  received; false if still empty, or for a NULL queue or item. From a task only. */
bool rtosal_freertos_queue_receive(QueueHandle_t queue, void *item, uint32_t ms);

/** Copy the oldest item into @p item without taking it; never waits: true if there was
 *  one; false for a NULL queue or item. From a task only. */
bool rtosal_freertos_queue_peek(QueueHandle_t queue, void *item);

/** How many items are in @p queue now; 0 for NULL. From a task. */
uint32_t rtosal_freertos_queue_count(QueueHandle_t queue);

/** Empty @p queue (only while no task is blocked sending): true when done, false for NULL.
 *  From a task. */
bool rtosal_freertos_queue_reset(QueueHandle_t queue);

/** The queue wake (rtosal_wake_fn_t) from a task: @p arg is an
 *  rtosal_freertos_queue_wake_t; sends its item without waiting (dropped when full). */
void rtosal_freertos_queue_wake(void *arg);

/** The queue wake from an interrupt: as rtosal_freertos_queue_wake(), from an ISR. */
void rtosal_freertos_queue_wake_from_isr(void *arg);

#if RTOSAL_FREERTOS_HAS_WAKE_SELF
/** The calling task's handle, the wake's object: call it in the task that waits. NULL before
 *  the scheduler has started, where xTaskGetSchedulerState() exists. */
TaskHandle_t rtosal_freertos_wake_self(void);
#endif

#if RTOSAL_FREERTOS_HAS_THREAD
/** A thread's record: in your memory (create_static) or from FreeRTOS's heap (create_heap);
 *  the handle is its address. (TaskHandle_t)&t->tcb is the FreeRTOS task. */
typedef struct rtosal_freertos_thread
{
  StaticTask_t tcb;                    /**< the task (first: its handle is this address) */
  rtosal_thread_fn_t entry;            /**< what the thread runs */
  void *arg;                           /**< entry's argument */
  StaticSemaphore_t done_buf;          /**< storage for done */
  SemaphoreHandle_t done;              /**< given once when entry has returned */
  struct rtosal_freertos_thread *next; /**< the list of live threads */
} rtosal_freertos_thread_t;

/** Wait until @p thread has ended: true once its entry has returned (again on every later
 *  join); false for NULL, itself, or before the scheduler runs. From a task only. */
bool rtosal_freertos_thread_join(rtosal_freertos_thread_t *thread);

/** The calling thread's handle; NULL in a task OpenRTOSAL didn't create, and before the
 *  scheduler starts. From a task. */
rtosal_freertos_thread_t *rtosal_freertos_thread_self(void);

/** Stop @p thread (vTaskSuspend()): true when done, false for NULL. From a task. */
bool rtosal_freertos_thread_suspend(rtosal_freertos_thread_t *thread);

/** Restart @p thread (vTaskResume()): true when done (also when it wasn't suspended: then
 *  nothing is done); false for NULL. From a task. */
bool rtosal_freertos_thread_resume(rtosal_freertos_thread_t *thread);
#endif

#if RTOSAL_FREERTOS_HAS_THREAD_STATIC
/** A thread in @p storage and @p stack (@p stack_bytes), running @p entry(@p arg) at once;
 *  NULL for bad arguments or a storage in use. From a task or start-up code. */
rtosal_freertos_thread_t *rtosal_freertos_thread_create_static(rtosal_freertos_thread_t *storage,
                                                               StackType_t *stack,
                                                               uint32_t stack_bytes,
                                                               rtosal_thread_fn_t entry,
                                                               void *arg, UBaseType_t priority,
                                                               const char *name);

/** Release a thread made by create_static (stopped if it hasn't ended): true when done; false
 *  for NULL, from itself, before the scheduler, while another core runs it. From a task. */
bool rtosal_freertos_thread_delete_static(rtosal_freertos_thread_t *thread);
#endif

#if RTOSAL_FREERTOS_HAS_THREAD_HEAP
/** A thread from FreeRTOS's heap (record and stack, one pvPortMalloc()), as create_static;
 *  NULL also when the heap is full. From a task or start-up code. */
rtosal_freertos_thread_t *rtosal_freertos_thread_create_heap(uint32_t stack_bytes,
                                                             rtosal_thread_fn_t entry, void *arg,
                                                             UBaseType_t priority,
                                                             const char *name);

/** Release a thread made by rtosal_freertos_thread_create_heap() and free it, as
 *  rtosal_freertos_thread_delete_static(). From a task. */
bool rtosal_freertos_thread_delete_heap(rtosal_freertos_thread_t *thread);
#endif

#if RTOSAL_FREERTOS_HAS_THREAD_PRIORITY
/** Change @p thread's priority (vTaskPrioritySet()): true when done; false for NULL, a
 *  priority not below configMAX_PRIORITIES, or before the scheduler runs. From a task. */
bool rtosal_freertos_thread_set_priority(rtosal_freertos_thread_t *thread,
                                         UBaseType_t priority);
#endif

#if RTOSAL_FREERTOS_HAS_THREAD_DETACHED
/** A thread nobody joins (xTaskCreate(), no record): true if it started. @p entry must not
 *  return: it ends with vTaskDelete(NULL) (docs/freertos.md). From a task or start-up code. */
bool rtosal_freertos_thread_create_detached(uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                            void *arg, UBaseType_t priority, const char *name);
#endif

/** Milliseconds since an arbitrary origin, wrapping modulo 2^32. From a task. */
uint32_t rtosal_freertos_time_ms(void);

#if RTOSAL_FREERTOS_HAS_TIME_MS64
/** Milliseconds since the same origin as rtosal_freertos_time_ms(), in 64 bits. From a task. */
uint64_t rtosal_freertos_time_ms64(void);
#endif

/** rtosal_freertos_time_ms() from an interrupt. */
uint32_t rtosal_freertos_time_ms_from_isr(void);

#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS_STATIC
/** An event-flag group in @p storage, all bits clear; NULL for a NULL @p storage. From a task
 *  or start-up code. */
EventGroupHandle_t
rtosal_freertos_event_flags_create_static(rtosal_freertos_event_flags_t *storage);

/** End a group made by rtosal_freertos_event_flags_create_static(): no task may wait on it.
 *  False for NULL. From a task. */
bool rtosal_freertos_event_flags_delete_static(EventGroupHandle_t flags);
#endif

#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS_HEAP
/** An event-flag group from FreeRTOS's heap; NULL when it is full. From a task or start-up
 *  code. */
EventGroupHandle_t rtosal_freertos_event_flags_create_heap(void);

/** End a group made by rtosal_freertos_event_flags_create_heap() and free it: no task may
 *  wait on it. False for NULL. From a task. */
bool rtosal_freertos_event_flags_delete_heap(EventGroupHandle_t flags);
#endif

#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS
/** Set @p bits in @p flags: true when done; false for NULL, @p bits 0 or outside
 *  RTOSAL_FREERTOS_EVENT_FLAGS_BITS. From a task. */
bool rtosal_freertos_event_flags_set(EventGroupHandle_t flags, uint32_t bits);

/** Clear @p bits in @p flags: true when done; false as rtosal_freertos_event_flags_set().
 *  From a task. */
bool rtosal_freertos_event_flags_clear(EventGroupHandle_t flags, uint32_t bits);

/** The bits set in @p flags now; 0 for NULL. From a task. */
uint32_t rtosal_freertos_event_flags_get(EventGroupHandle_t flags);

/** Wait up to @p ms until any or all (@p mode, RTOSAL_FLAGS_*) of @p bits are set: true if
 *  in time, *@p got (may be NULL) = the bits & @p bits then (0 on false). From a task only. */
bool rtosal_freertos_event_flags_wait(EventGroupHandle_t flags, uint32_t bits, uint32_t mode,
                                      uint32_t ms, uint32_t *got);
#endif

#if RTOSAL_FREERTOS_HAS_EVENT_FLAGS_FROM_ISR
/** rtosal_freertos_event_flags_set() from an interrupt, deferred to the timer task: true when
 *  queued; false as set, or when the timer task's queue is full. */
bool rtosal_freertos_event_flags_set_from_isr(EventGroupHandle_t flags, uint32_t bits);
#endif

#if RTOSAL_FREERTOS_HAS_TIMER_STATIC
/** A stopped timer in @p storage calling @p fn(@p arg) every @p period_ms (@p periodic) or
 *  once; NULL for NULL storage or fn, or a period 0 or too long. From a task only. */
rtosal_freertos_timer_t *rtosal_freertos_timer_create_static(rtosal_freertos_timer_t *storage,
                                                             rtosal_timer_fn_t fn, void *arg,
                                                             uint32_t period_ms, bool periodic);

/** End a timer made by create_static: false until the timer task has let go of it (call again
 *  later), then true and its storage may be reused. From a task only. */
bool rtosal_freertos_timer_delete_static(rtosal_freertos_timer_t *timer);
#endif

#if RTOSAL_FREERTOS_HAS_TIMER_HEAP
/** A stopped timer from FreeRTOS's heap, as rtosal_freertos_timer_create_static(); NULL also
 *  when the heap is full. From a task only. */
rtosal_freertos_timer_t *rtosal_freertos_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                           uint32_t period_ms, bool periodic);

/** End a timer made by create_heap, as rtosal_freertos_timer_delete_static(); freed on true.
 *  From a task only. */
bool rtosal_freertos_timer_delete_heap(rtosal_freertos_timer_t *timer);
#endif

#if RTOSAL_FREERTOS_HAS_TIMER
/** Start @p timer, or restart it: the next call one period from now. True when queued; false
 *  for NULL, a full timer queue, or once delete has started. From a task only. */
bool rtosal_freertos_timer_start(rtosal_freertos_timer_t *timer);

/** Stop @p timer (true also when stopped): false for NULL, a full timer queue, or once delete
 *  has started. From a task only. */
bool rtosal_freertos_timer_stop(rtosal_freertos_timer_t *timer);

/** Set the period: a running timer restarts from now, a stopped one keeps it for its start.
 *  False for NULL, 0, too long, a full queue, or once delete has started. From a task only. */
bool rtosal_freertos_timer_set_period(rtosal_freertos_timer_t *timer, uint32_t period_ms);

/** Whether @p timer runs (may be briefly stale: docs/freertos.md); false for NULL. From a task
 *  only. */
bool rtosal_freertos_timer_is_active(rtosal_freertos_timer_t *timer);
#endif

#if RTOSAL_FREERTOS_HAS_THREAD_FLAGS
/** Set @p bits in @p thread's flags: true when done; false for NULL or @p bits 0. From a
 *  task. */
bool rtosal_freertos_thread_flags_set(rtosal_freertos_thread_t *thread, uint32_t bits);

/** rtosal_freertos_thread_flags_set() from an interrupt. */
bool rtosal_freertos_thread_flags_set_from_isr(rtosal_freertos_thread_t *thread, uint32_t bits);

/** The calling thread waits as rtosal_freertos_event_flags_wait() on its own flags; false
 *  also in a task OpenRTOSAL didn't create. From an OpenRTOSAL thread. */
bool rtosal_freertos_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms,
                                       uint32_t *got);

/** Clear @p bits of the calling thread's flags: true when done; false for @p bits 0 or in a
 *  task OpenRTOSAL didn't create. From an OpenRTOSAL thread. */
bool rtosal_freertos_thread_flags_clear(uint32_t bits);

/** The calling thread's flags; 0 in a task OpenRTOSAL didn't create. From an OpenRTOSAL
 *  thread. */
uint32_t rtosal_freertos_thread_flags_get(void);
#endif

#if RTOSAL_FREERTOS_HAS_POOL_STATIC
/** A pool of @p count blocks of @p block_size bytes in @p buffer (@p buffer_words long), the
 *  record in @p storage; NULL for bad arguments. From a task or start-up code. */
rtosal_freertos_pool_t *rtosal_freertos_pool_create_static(rtosal_freertos_pool_t *storage,
                                                           rtosal_freertos_pool_word_t *buffer,
                                                           uint32_t buffer_words,
                                                           uint32_t block_size, uint32_t count);

/** End a pool made by create_static (its blocks become invalid): no task may wait in alloc.
 *  False for NULL. From a task. */
bool rtosal_freertos_pool_delete_static(rtosal_freertos_pool_t *pool);
#endif

#if RTOSAL_FREERTOS_HAS_POOL_HEAP
/** A pool from FreeRTOS's heap, record and blocks in one pvPortMalloc(); NULL as
 *  create_static, or when the heap is full. From a task or start-up code. */
rtosal_freertos_pool_t *rtosal_freertos_pool_create_heap(uint32_t block_size, uint32_t count);

/** End a pool made by rtosal_freertos_pool_create_heap() and free it, as delete_static.
 *  False for NULL. From a task. */
bool rtosal_freertos_pool_delete_heap(rtosal_freertos_pool_t *pool);
#endif

#if RTOSAL_FREERTOS_HAS_POOL
/** A free block of @p pool, waiting up to @p ms for one; NULL if none in time, or for NULL.
 *  From a task only. */
void *rtosal_freertos_pool_alloc(rtosal_freertos_pool_t *pool, uint32_t ms);

/** Return @p block to @p pool: true when done; false for NULL or a pointer that isn't one of
 *  its blocks (a double free is undefined). From a task. */
bool rtosal_freertos_pool_free(rtosal_freertos_pool_t *pool, void *block);

/** How many blocks of @p pool are free now; 0 for NULL. From a task. */
uint32_t rtosal_freertos_pool_available(rtosal_freertos_pool_t *pool);

/** rtosal_freertos_pool_alloc() from an interrupt, never waiting. */
void *rtosal_freertos_pool_alloc_from_isr(rtosal_freertos_pool_t *pool);

/** rtosal_freertos_pool_free() from an interrupt. */
bool rtosal_freertos_pool_free_from_isr(rtosal_freertos_pool_t *pool, void *block);
#endif

#if RTOSAL_FREERTOS_HAS_CALLOC
/** @p count items of @p size bytes from FreeRTOS's heap (pvPortMalloc()), zeroed; NULL for 0,
 *  a product above 0xFFFFFFFF (or SIZE_MAX), or a full heap. From a task or start-up code. */
void *rtosal_freertos_calloc(uint32_t count, uint32_t size);

/** Free memory from rtosal_freertos_calloc() (vPortFree()); NULL does nothing. From a task or
 *  start-up code. */
void rtosal_freertos_free(void *p);
#endif

#if RTOSAL_FREERTOS_HAS_SLEEP
/** Sleep @p ms, rounded up to ticks (vTaskDelay()): 0 doesn't wait, 0xFFFFFFFF waits
 *  portMAX_DELAY ticks. From a task only. */
void rtosal_freertos_sleep_ms(uint32_t ms);
#endif

#if RTOSAL_FREERTOS_HAS_SCHEDULER
/** Whether the scheduler has started: true also while it is suspended. From anywhere a task
 *  or start-up code runs. */
bool rtosal_freertos_scheduler_running(void);

/** Start the scheduler (vTaskStartScheduler()) unless it runs: returns only if it couldn't
 *  start, ran already, or ended (vTaskEndScheduler()), with false. From start-up code. */
bool rtosal_freertos_scheduler_start(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_FREERTOS_H */
