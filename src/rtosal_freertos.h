/**
 * @file rtosal_freertos.h
 * @brief OpenRTOSAL on FreeRTOS: a mutex as the lock, the waiting task's notification as the
 *        wake, its wait; a mutex lock with a timeout, recursive mutexes, semaphores, queues
 *        and threads, with helpers that create them. FreeRTOS V10.4.0 or later (indexed task
 *        notifications).
 *
 * Build: CMake links rtosal_freertos; ESP-IDF adds this repository's folder as the component
 * OpenRTOSAL (REQUIRES OpenRTOSAL); elsewhere add rtosal_freertos.c and src/ to the build.
 *
 * Usage, in the task that waits, once the scheduler runs:
 *
 *   static rtosal_freertos_mutex_t s_mutex;
 *   TaskHandle_t self;
 *
 *   owlink_set_lock(&wifi, rtosal_freertos_lock, rtosal_freertos_mutex_create_static(&s_mutex));
 *   self = rtosal_freertos_wake_self();
 *   if (self != NULL)                                  // NULL before the scheduler runs
 *   {
 *     owlink_pico_w_set_wake(rtosal_freertos_wake, self);
 *   }
 *   for (;;)
 *   {
 *     if (rtosal_freertos_wait(owlink_poll(&wifi)))    // woken by the hook
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * Creating the mutex: rtosal_freertos_mutex_create_static(&storage) in your memory
 * (xSemaphoreCreateMutexStatic(): configSUPPORT_STATIC_ALLOCATION 1), or
 * rtosal_freertos_mutex_create_heap() from FreeRTOS's heap (xSemaphoreCreateMutex():
 * configSUPPORT_DYNAMIC_ALLOCATION 1); both need configUSE_MUTEXES 1, else they aren't
 * declared. Either gives NULL on failure. A FreeRTOS mutex has priority inheritance. Give a
 * storage to one object at a time (creating again in storage that is in use resets the
 * object); end an object only when no task holds it or waits on it, and after the library has
 * let go of it. End each object with its own pair: _delete_static for _create_static,
 * _delete_heap for _create_heap.
 *
 * The wake has no object: it is the waiting task's notification RTOSAL_FREERTOS_NOTIFY_INDEX
 * (0 by default). rtosal_freertos_wake_self() gives the calling task's handle, so call it in
 * the task that waits: called anywhere else it gives that context's task, and the hook would
 * wake the wrong one. Before the scheduler has started it gives NULL, when
 * xTaskGetSchedulerState() exists (INCLUDE_xTaskGetSchedulerState 1 or configUSE_TIMERS 1;
 * without either there is no such check). It needs INCLUDE_xTaskGetCurrentTaskHandle 1 or
 * configUSE_MUTEXES 1.
 *
 * A task that uses notification index 0 for something else sets another for the whole build
 * (it must reach rtosal_freertos.c): under ESP-IDF,
 * idf_build_set_property(COMPILE_DEFINITIONS "RTOSAL_FREERTOS_NOTIFY_INDEX=1" APPEND) in the
 * project's CMakeLists.txt; elsewhere a definition on the target that compiles this file. It
 * must be below configTASK_NOTIFICATION_ARRAY_ENTRIES.
 *
 * Which wake: rtosal_freertos_wake() where the hook runs in a task,
 * rtosal_freertos_wake_from_isr() where it runs in an interrupt. The latter requests a
 * context switch with portYIELD_FROM_ISR() before the interrupt returns: right on the
 * Cortex-M, Xtensa and RISC-V ports; check the port's documentation on others. The same holds
 * for every _from_isr function below.
 *
 * A library that tests the lock when it is given one (OpenWiFiLink's owlink_set_lock()) is
 * handed it from a task with the scheduler running.
 *
 * Timeouts. The calls that wait (mutex_lock, recursive_mutex_lock, semaphore_take,
 * queue_send, queue_receive) take ms: RTOSAL_NO_WAIT (0) tries once; RTOSAL_WAIT_FOREVER
 * waits until done (it waits on portMAX_DELAY again and again, so it holds with
 * INCLUDE_vTaskSuspend 0 too); any other value is rounded up to ticks, at least one, below
 * portMAX_DELAY. With a 16-bit TickType_t a finite wait is capped at 0xFFFE ticks, so a long
 * one ends early. A call waits only in a task, with the scheduler running and not suspended.
 * rtosal_freertos_wait() keeps its own rules (rtosal.h): there 0 still sleeps a tick and there
 * is no "forever" (0xFFFFFFFF is its longest finite wait, about 49.7 days). So
 * rtosal_freertos_queue_receive(q, &m, lib_poll()) doesn't block when the poll returns 0,
 * while rtosal_freertos_wait(lib_poll()) sleeps a tick.
 *
 * Mutexes. rtosal_freertos_mutex_lock(m, ms) locks with a timeout and
 * rtosal_freertos_mutex_unlock(m) unlocks; the lock hook is these two, waiting forever. Never
 * from an interrupt. A task that locks a plain mutex it already holds waits: false after the
 * timeout (RTOSAL_WAIT_FOREVER deadlocks). An unlock by a task that doesn't hold the mutex
 * trips FreeRTOS's assert (in xTaskPriorityDisinherit()) unless the build has
 * INCLUDE_xSemaphoreGetMutexHolder 1 (and configUSE_MUTEXES 1): then that unlock (the hook's
 * too) returns false when another task holds the mutex, at the cost of a critical section per
 * unlock. The switch is 0 by default upstream, 1 in ESP-IDF. A binary semaphore used as the
 * lock has no holder and still unlocks. An unlock of a mutex nobody holds returns false.
 *
 *   if (rtosal_freertos_mutex_lock(m, 50U))                     // up to 50 ms
 *   {
 *     ...
 *     (void)rtosal_freertos_mutex_unlock(m);
 *   }
 *
 * Recursive mutexes (configUSE_RECURSIVE_MUTEXES 1: RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX, else
 * none of their functions is declared): the holder may lock again, and each lock needs its own
 * unlock; FreeRTOS counts the depth in UBaseType_t, unchecked. The storage is
 * rtosal_freertos_recursive_mutex_t, the hook for a library rtosal_freertos_recursive_lock.
 * An unlock by a task that doesn't hold it returns false. Use a mutex only with the calls of
 * its kind: mixing plain and recursive calls on one mutex is wrong.
 *
 * Semaphores, binary and counting: max 1 makes a binary one (always there), max above 1 a
 * counting one, which needs configUSE_COUNTING_SEMAPHORES 1
 * (RTOSAL_FREERTOS_HAS_COUNTING_SEMAPHORE): without it such a create gives NULL. max and
 * initial must fit UBaseType_t; max 0, initial above max or a NULL storage gives NULL. A give
 * at max returns false. rtosal_freertos_semaphore_give_from_isr() is the give for an
 * interrupt; take, count, create and delete are for tasks. End a semaphore only when no task
 * waits on it.
 *
 *   static rtosal_freertos_semaphore_t s_sem;
 *   SemaphoreHandle_t sem = rtosal_freertos_semaphore_create_static(&s_sem, 4U, 0U);
 *
 *   (void)rtosal_freertos_semaphore_give_from_isr(sem);         // in the interrupt
 *   if (rtosal_freertos_semaphore_take(sem, 100U))              // in the task
 *   {
 *     ...
 *   }
 *
 * Queues. A queue holds up to length items of item_size bytes each, copied in and out by
 * value, first in first out:
 *
 *   static rtosal_freertos_queue_t s_queue;                     // the control block
 *   static uint8_t s_items[8U * sizeof(msg_t)];                 // item_size * length bytes
 *   QueueHandle_t q;
 *   msg_t m;
 *
 *   q = rtosal_freertos_queue_create_static(&s_queue, s_items, sizeof(msg_t), 8U);
 *   (void)rtosal_freertos_queue_send(q, &m, RTOSAL_NO_WAIT);    // in a task
 *   (void)rtosal_freertos_queue_send_from_isr(q, &m);           // in an interrupt
 *   if (rtosal_freertos_queue_receive(q, &m, RTOSAL_WAIT_FOREVER))
 *   {
 *     ...
 *   }
 *
 * or rtosal_freertos_queue_create_heap(sizeof(msg_t), 8U) from FreeRTOS's heap. item_size and
 * length are uint32_t; 0 for either, a NULL storage or buffer, a value that doesn't fit
 * UBaseType_t (8 or 16 bits on some ports), or item_size * length beyond uint32_t or size_t
 * (for the heap, with the control block) gives NULL, checked before anything is allocated.
 * A NULL queue or item makes send, send_from_isr, receive and peek return false. Peek never
 * waits. Only send_from_isr and rtosal_freertos_queue_wake_from_isr run in an interrupt;
 * receive, peek, count, reset, create and delete are for tasks. Reset only when no task is
 * blocked sending (FreeRTOS lets one blocked sender send into the emptied queue). End a queue
 * only when no task is blocked on it and every library holding a queue wake on it has let go.
 *
 * The queue wake: a wake hook that sends an item, so that a task blocked in queue_receive on
 * its own messages is also woken by a library. rtosal_freertos_queue_wake from a task,
 * rtosal_freertos_queue_wake_from_isr from an interrupt, each with &arg:
 *
 *   static const msg_t s_poll = { MSG_POLL };
 *   static rtosal_freertos_queue_wake_t s_wake;
 *
 *   s_wake.queue = q;
 *   s_wake.item = &s_poll;
 *   lib_set_wake(rtosal_freertos_queue_wake, &s_wake);
 *   for (;;)
 *   {
 *     if (rtosal_freertos_queue_receive(q, &m, lib_poll()))     // any item: poll again
 *     {
 *       handle(&m);                                             // s_poll needs nothing
 *     }
 *   }
 *
 * It sends without waiting: when the queue is full the wake's item is dropped. In a queue that
 * carries only wakes one is then already waiting; in a queue shared with the task's own
 * messages the task is busy anyway; so the receiver treats any received item as a reason to
 * poll the library, as above. Queue wakes pile up, up to length. A NULL arg, arg->queue or
 * arg->item makes it do nothing. Keep arg and its item alive while a library holds the hook.
 *
 * Threads (RTOSAL_FREERTOS_HAS_THREAD):
 *
 *   static rtosal_freertos_thread_t s_worker;                   // the record
 *   static StackType_t s_stack[512];
 *   rtosal_freertos_thread_t *t;
 *
 *   t = rtosal_freertos_thread_create_static(&s_worker, s_stack, sizeof(s_stack), worker,
 *                                            &ctx, tskIDLE_PRIORITY + 1U, "worker");
 *   ...
 *   (void)rtosal_freertos_thread_join(t);                       // until worker() returned
 *   ...
 *   if ((t != NULL) && rtosal_freertos_thread_delete_static(t)) // in the poll loop; false
 *   {                                                           // on multi-core means "call
 *     t = NULL;                                                 // me again later"
 *   }
 *
 * The entry, rtosal_thread_fn_t, runs with its arg; when it returns the thread has ended: its
 * joiners return, and it parks itself (suspended for good; a resume only parks it again).
 * Join, then delete: rtosal_freertos_thread_join(t) waits until t has ended; joining again
 * returns true again; several tasks may join at once; joining yourself returns false. Every
 * thread is deleted by its owner with its own pair, after every join has returned (never while
 * one waits). Deleting a thread that hasn't ended stops it (vTaskSuspend(), then
 * vTaskDelete()): it may hold a lock or leave data half-written. Delete from inside the thread
 * returns false. After true the storage and stack may be reused (static) or are freed (heap).
 * Deleting a thread twice is undefined.
 *
 * Multi-core (configNUMBER_OF_CORES above 1): delete never waits. It suspends the thread, then
 * asks each core which task it runs (xTaskGetCurrentTaskHandleForCore()); while a core still
 * runs the thread it returns false and releases nothing: call it again later (from the poll
 * loop, as above). Even a delete right after join may return false, once or more, until the
 * other core has switched away, because the ended thread may still be on its way to parking
 * itself. On one core this never happens. Kernels from before V11 name the core count
 * differently and have no per-core call: with configNUM_CORES or portNUM_PROCESSORS above 1
 * and no configNUMBER_OF_CORES (the old SMP branch, older ESP-IDF), RTOSAL_FREERTOS_HAS_THREAD
 * is 0.
 *
 * With the MPU wrappers (portUSING_MPU_WRAPPERS 1) RTOSAL_FREERTOS_HAS_THREAD is 0 too: under
 * wrappers v2 a task handle isn't the address of its control block, and under v1 OpenRTOSAL's
 * threads would be unprivileged, where the critical section that guards the list of live
 * threads faults (with configALLOW_UNPRIVILEGED_CRITICAL_SECTIONS 0, FreeRTOS's advice).
 *
 * Thread gates: RTOSAL_FREERTOS_HAS_THREAD needs INCLUDE_vTaskSuspend 1, INCLUDE_vTaskDelete 1,
 * the current-task call (INCLUDE_xTaskGetCurrentTaskHandle 1 or configUSE_MUTEXES 1) and the
 * scheduler-state call (INCLUDE_xTaskGetSchedulerState 1 or configUSE_TIMERS 1); it gives
 * join, self (RTOSAL_FREERTOS_HAS_THREAD_SELF, the same gate), suspend and resume.
 * RTOSAL_FREERTOS_HAS_THREAD_STATIC adds configSUPPORT_STATIC_ALLOCATION 1 (create_static,
 * delete_static); RTOSAL_FREERTOS_HAS_THREAD_HEAP both allocation switches (create_heap,
 * delete_heap: one pvPortMalloc() for the record and the stack);
 * RTOSAL_FREERTOS_HAS_THREAD_PRIORITY adds INCLUDE_vTaskPrioritySet 1 (set_priority).
 *
 * Stacks are StackType_t; stack_bytes is in bytes (sizeof the array). 0, a size that isn't a
 * whole number of StackType_t, or a word count beyond the type of xTaskCreateStatic()'s depth
 * (configSTACK_DEPTH_TYPE from V11.1; uint32_t before, and in ESP-IDF's own FreeRTOS) gives
 * NULL. A stack too small for the port stays the caller's error, as with xTaskCreateStatic().
 * Priorities are UBaseType_t below configMAX_PRIORITIES (higher is more urgent): out of range
 * gives NULL or false, never an assert. The name may be NULL; FreeRTOS copies it (up to
 * configMAX_TASK_NAME_LEN).
 *
 * Where: threads may be created in a task, or in main() before the scheduler starts; before it
 * runs, join, delete and set_priority return false and self() gives NULL. No thread function
 * may be called from an interrupt (vTaskResume() from an ISR corrupts the lists; self() takes
 * a critical section). rtosal_freertos_thread_self() gives NULL in a task OpenRTOSAL didn't
 * create. Resuming a thread that isn't suspended returns true and does nothing. A new thread
 * of higher priority than its creator runs inside the create call, and may call self() and
 * set_priority(self()) at once. (TaskHandle_t)&t->tcb is the FreeRTOS task, for calls
 * OpenRTOSAL doesn't wrap (core affinity, notifications); never delete it directly. There is
 * no sleep: rtosal_freertos_wait(ms) sleeps and can be woken.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_FREERTOS_H
#define RTOSAL_FREERTOS_H

#include "rtosal.h"

#if defined(ESP_PLATFORM)
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#else
#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"
#include "task.h"
#endif

/** The waiting task's notification used for the wake. */
#ifndef RTOSAL_FREERTOS_NOTIFY_INDEX
#define RTOSAL_FREERTOS_NOTIFY_INDEX 0
#endif

#if !defined(configTASK_NOTIFICATION_ARRAY_ENTRIES)
#error "OpenRTOSAL's FreeRTOS adapter needs FreeRTOS V10.4.0 or later (indexed task notifications)"
#elif (RTOSAL_FREERTOS_NOTIFY_INDEX) >= (configTASK_NOTIFICATION_ARRAY_ENTRIES)
#error "RTOSAL_FREERTOS_NOTIFY_INDEX must be below configTASK_NOTIFICATION_ARRAY_ENTRIES"
#endif

/* Which helpers this configuration has. FreeRTOS.h defines every switch used here, except
 * the core counts and the MPU switch, which are tested with defined() first. */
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

/* Threads: none with the MPU wrappers, none on a multi-core kernel from before V11, else
 * where the calls they need exist. */
#if (defined(portUSING_MPU_WRAPPERS) && (portUSING_MPU_WRAPPERS == 1)) ||                       \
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

/** The queue wake's argument: rtosal_freertos_queue_wake() sends *item to queue. */
typedef struct
{
  QueueHandle_t queue; /**< the queue the wake sends to */
  const void *item;    /**< what it sends: the queue's item_size bytes, kept alive by you */
} rtosal_freertos_queue_wake_t;

/** The lock (rtosal_lock_fn_t): @p mutex is a SemaphoreHandle_t. Locks waiting as long as
 *  needed (rtosal_freertos_mutex_lock() with RTOSAL_WAIT_FOREVER), or unlocks
 *  (rtosal_freertos_mutex_unlock()). False for NULL, and for an unlock that
 *  rtosal_freertos_mutex_unlock() refuses. */
bool rtosal_freertos_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t) from a task: @p task is the waiting task's TaskHandle_t. */
void rtosal_freertos_wake(void *task);

/** The wake from an interrupt: as rtosal_freertos_wake(), from an ISR. */
void rtosal_freertos_wake_from_isr(void *task);

/** Sleep until a wake or @p ms (rounded up to ticks, at least one): true when woken. */
bool rtosal_freertos_wait(uint32_t ms);

/** Lock @p mutex, waiting up to @p ms (RTOSAL_NO_WAIT, RTOSAL_WAIT_FOREVER or milliseconds):
 *  true if locked; false if not in time, or for NULL. From a task only. */
bool rtosal_freertos_mutex_lock(SemaphoreHandle_t mutex, uint32_t ms);

/** Unlock @p mutex: true when done; false for NULL, for a mutex nobody holds, and (with
 *  INCLUDE_xSemaphoreGetMutexHolder 1 and configUSE_MUTEXES 1) for a mutex another task
 *  holds; without that switch such an unlock trips FreeRTOS's assert. From a task only. */
bool rtosal_freertos_mutex_unlock(SemaphoreHandle_t mutex);

#if RTOSAL_FREERTOS_HAS_MUTEX_STATIC
/** A mutex in @p storage (xSemaphoreCreateMutexStatic()); NULL for a NULL @p storage. */
SemaphoreHandle_t rtosal_freertos_mutex_create_static(rtosal_freertos_mutex_t *storage);

/** End a mutex made by rtosal_freertos_mutex_create_static(): its storage may be reused.
 *  False for NULL. */
bool rtosal_freertos_mutex_delete_static(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_MUTEX_HEAP
/** A mutex from FreeRTOS's heap (xSemaphoreCreateMutex()); NULL when it is full. */
SemaphoreHandle_t rtosal_freertos_mutex_create_heap(void);

/** End a mutex made by rtosal_freertos_mutex_create_heap() and free it. False for NULL. */
bool rtosal_freertos_mutex_delete_heap(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX
/** Lock a recursive mutex, again if the task holds it already, waiting up to @p ms: true if
 *  locked; false if not in time, or for NULL. From a task only. */
bool rtosal_freertos_recursive_mutex_lock(SemaphoreHandle_t mutex, uint32_t ms);

/** Undo one lock of a recursive mutex: true when done; false for NULL, or when the calling
 *  task doesn't hold it. */
bool rtosal_freertos_recursive_mutex_unlock(SemaphoreHandle_t mutex);

/** The lock (rtosal_lock_fn_t) on a recursive mutex: @p take true locks (waiting as long as
 *  needed), false undoes one lock. */
bool rtosal_freertos_recursive_lock(void *mutex, bool take);
#endif

#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_STATIC
/** A recursive mutex in @p storage (xSemaphoreCreateRecursiveMutexStatic()); NULL for a NULL
 *  @p storage. */
SemaphoreHandle_t
rtosal_freertos_recursive_mutex_create_static(rtosal_freertos_recursive_mutex_t *storage);

/** End a recursive mutex made by rtosal_freertos_recursive_mutex_create_static(). False for
 *  NULL. */
bool rtosal_freertos_recursive_mutex_delete_static(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_HEAP
/** A recursive mutex from FreeRTOS's heap (xSemaphoreCreateRecursiveMutex()); NULL when it
 *  is full. */
SemaphoreHandle_t rtosal_freertos_recursive_mutex_create_heap(void);

/** End a recursive mutex made by rtosal_freertos_recursive_mutex_create_heap() and free it.
 *  False for NULL. */
bool rtosal_freertos_recursive_mutex_delete_heap(SemaphoreHandle_t mutex);
#endif

#if RTOSAL_FREERTOS_HAS_SEMAPHORE_STATIC
/** A semaphore in @p storage counting up to @p max, starting at @p initial (binary for max
 *  1, counting above). NULL for a NULL @p storage, max 0, initial above max, a value that
 *  doesn't fit UBaseType_t, or max above 1 without configUSE_COUNTING_SEMAPHORES 1. */
SemaphoreHandle_t rtosal_freertos_semaphore_create_static(rtosal_freertos_semaphore_t *storage,
                                                          uint32_t max, uint32_t initial);

/** End a semaphore made by rtosal_freertos_semaphore_create_static(). False for NULL. */
bool rtosal_freertos_semaphore_delete_static(SemaphoreHandle_t semaphore);
#endif

#if RTOSAL_FREERTOS_HAS_SEMAPHORE_HEAP
/** A semaphore from FreeRTOS's heap, as rtosal_freertos_semaphore_create_static(); NULL
 *  also when the heap is full. */
SemaphoreHandle_t rtosal_freertos_semaphore_create_heap(uint32_t max, uint32_t initial);

/** End a semaphore made by rtosal_freertos_semaphore_create_heap() and free it. False for
 *  NULL. */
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

/** The semaphore's count now; 0 for NULL. */
uint32_t rtosal_freertos_semaphore_count(SemaphoreHandle_t semaphore);

#if RTOSAL_FREERTOS_HAS_QUEUE_STATIC
/** A queue of @p length items of @p item_size bytes: the control block in @p storage, the
 *  items in @p buffer (item_size * length bytes). NULL for a NULL @p storage or @p buffer, a
 *  size 0, a value that doesn't fit UBaseType_t, or a product beyond uint32_t or size_t. */
QueueHandle_t rtosal_freertos_queue_create_static(rtosal_freertos_queue_t *storage,
                                                  uint8_t *buffer, uint32_t item_size,
                                                  uint32_t length);

/** End a queue made by rtosal_freertos_queue_create_static(): no task may be blocked on it.
 *  False for NULL. */
bool rtosal_freertos_queue_delete_static(QueueHandle_t queue);
#endif

#if RTOSAL_FREERTOS_HAS_QUEUE_HEAP
/** A queue from FreeRTOS's heap (xQueueCreate()), as rtosal_freertos_queue_create_static();
 *  the product with the control block must fit uint32_t and size_t. NULL also when the heap
 *  is full. */
QueueHandle_t rtosal_freertos_queue_create_heap(uint32_t item_size, uint32_t length);

/** End a queue made by rtosal_freertos_queue_create_heap() and free it: no task may be
 *  blocked on it. False for NULL. */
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

/** How many items are in @p queue now; 0 for NULL. */
uint32_t rtosal_freertos_queue_count(QueueHandle_t queue);

/** Empty @p queue (only while no task is blocked sending): true when done, false for NULL. */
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
/** A thread's record: in your memory for rtosal_freertos_thread_create_static(), from
 *  FreeRTOS's heap for rtosal_freertos_thread_create_heap(). The handle is its address. Its
 *  fields are OpenRTOSAL's, except that (TaskHandle_t)&t->tcb is the FreeRTOS task. */
typedef struct rtosal_freertos_thread
{
  StaticTask_t tcb;                    /**< the task (first: its handle is this address) */
  rtosal_thread_fn_t entry;            /**< what the thread runs */
  void *arg;                           /**< entry's argument */
  StaticSemaphore_t done_buf;          /**< storage for done */
  SemaphoreHandle_t done;              /**< given once when entry has returned */
  struct rtosal_freertos_thread *next; /**< the list of live threads */
} rtosal_freertos_thread_t;

/** Wait until @p thread has ended (its entry has returned): true once it has, again on every
 *  later join; false for NULL, the calling thread itself, or before the scheduler runs. */
bool rtosal_freertos_thread_join(rtosal_freertos_thread_t *thread);

/** The calling thread's handle; NULL in a task OpenRTOSAL didn't create, and before the
 *  scheduler starts. */
rtosal_freertos_thread_t *rtosal_freertos_thread_self(void);

/** Stop @p thread (vTaskSuspend()): true when done, false for NULL. */
bool rtosal_freertos_thread_suspend(rtosal_freertos_thread_t *thread);

/** Restart @p thread (vTaskResume()): true when done (also when it wasn't suspended: then
 *  nothing is done); false for NULL. */
bool rtosal_freertos_thread_resume(rtosal_freertos_thread_t *thread);
#endif

#if RTOSAL_FREERTOS_HAS_THREAD_STATIC
/** A thread in your memory, started at once: the record in @p storage, the stack in @p stack
 *  (@p stack_bytes bytes, a whole number of StackType_t); it runs @p entry(@p arg) at
 *  @p priority (below configMAX_PRIORITIES), named @p name (may be NULL). NULL for a NULL
 *  @p storage, @p stack or @p entry, a stack size of 0, not in whole words or beyond the
 *  depth type, a priority out of range, a @p storage whose thread hasn't been deleted, or
 *  when FreeRTOS refuses. */
rtosal_freertos_thread_t *rtosal_freertos_thread_create_static(rtosal_freertos_thread_t *storage,
                                                               StackType_t *stack,
                                                               uint32_t stack_bytes,
                                                               rtosal_thread_fn_t entry,
                                                               void *arg, UBaseType_t priority,
                                                               const char *name);

/** Release a thread made by rtosal_freertos_thread_create_static(), stopping it first if it
 *  hasn't ended: true when done, then its storage and stack may be reused. False for NULL,
 *  from the thread itself, before the scheduler runs, and on multi-core while a core still
 *  runs it (call again later). */
bool rtosal_freertos_thread_delete_static(rtosal_freertos_thread_t *thread);
#endif

#if RTOSAL_FREERTOS_HAS_THREAD_HEAP
/** A thread from FreeRTOS's heap, as rtosal_freertos_thread_create_static(): one
 *  pvPortMalloc() for the record and the stack. NULL also when the heap is full. */
rtosal_freertos_thread_t *rtosal_freertos_thread_create_heap(uint32_t stack_bytes,
                                                             rtosal_thread_fn_t entry, void *arg,
                                                             UBaseType_t priority,
                                                             const char *name);

/** Release a thread made by rtosal_freertos_thread_create_heap() and free it, as
 *  rtosal_freertos_thread_delete_static(). */
bool rtosal_freertos_thread_delete_heap(rtosal_freertos_thread_t *thread);
#endif

#if RTOSAL_FREERTOS_HAS_THREAD_PRIORITY
/** Change @p thread's priority (vTaskPrioritySet()): true when done; false for NULL, a
 *  priority not below configMAX_PRIORITIES, or before the scheduler runs. */
bool rtosal_freertos_thread_set_priority(rtosal_freertos_thread_t *thread,
                                         UBaseType_t priority);
#endif

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_FREERTOS_H */
