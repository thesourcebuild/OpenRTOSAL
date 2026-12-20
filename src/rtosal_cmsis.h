/**
 * @file rtosal_cmsis.h
 * @brief OpenRTOSAL on CMSIS-RTOS2 (RTX5, CMSIS-FreeRTOS, Zephyr's layer, ...): a mutex as
 *        the lock, a thread flag as the wake, its wait; mutexes with a timeout, recursive
 *        mutexes, semaphores, queues with a queue wake, threads, and the helpers that
 *        create them.
 *
 * Build: CMake links rtosal_cmsis; elsewhere add rtosal_cmsis.c and src/ to the build. An
 * application on Zephyr's CMSIS layer adds
 *   target_include_directories(app PRIVATE ${ZEPHYR_BASE}/include/zephyr/portability)
 * (Zephyr gives cmsis_os2.h only to its own library). These definitions decide which
 * functions exist and the layout of rtosal_cmsis_thread_storage_t, so the build defines them
 * for every file, not only rtosal_cmsis.c:
 *   RTOSAL_CMSIS_RTX            on CMSIS-RTX: its own control-block types (rtx_os.h) and no
 *                               owner check before an unlock (RTX refuses one itself)
 *   RTOSAL_CMSIS_NO_THREADS     no thread functions (below)
 *   RTOSAL_CMSIS_THREAD_CB_SIZE and RTOSAL_CMSIS_SEMAPHORE_CB_SIZE
 *                               a static thread's control blocks, in bytes (below)
 *   RTOSAL_CMSIS_WAKE_FLAG      the wake's thread flag (0x1 by default)
 *
 * Usage, in the thread that waits, once the kernel runs:
 *
 *   osMutexId_t mutex = rtosal_cmsis_mutex_create_heap(); // or _create_static(cb_mem, size)
 *   osThreadId_t self = rtosal_cmsis_wake_self();
 *
 *   owlink_set_lock(&wifi, rtosal_cmsis_lock, mutex);     // a library's lock hook
 *   if (self != NULL)                                     // NULL: no early wake, only the time
 *   {
 *     <library>_set_wake(rtosal_cmsis_wake, self);
 *   }
 *   for (;;)
 *   {
 *     if (rtosal_cmsis_wait(owlink_poll(&wifi)))
 *     {
 *       owlink_wake(&wifi);
 *     }
 *   }
 *
 * The kernel's state: on every layer but Zephyr's (which has none, and whose kernel runs
 * before main()), the adapter calls osKernelGetState(): RTX and CMSIS-FreeRTOS have it, and
 * any other layer must provide it (every forever wait and every thread function use it).
 *
 * Creating objects: _create_static(...) in memory you give, _create_heap(...) from the
 * RTOS's memory; NULL on failure. Create an object once. End each object with its own pair:
 * _delete_static for _create_static, _delete_heap for _create_heap (true when the layer's
 * delete is osOK), and only when no thread holds or waits on it and after every library has
 * let go of it. A control block's size must fit the implementation:
 *   object     CMSIS-RTX (exactly)      CMSIS-FreeRTOS (at least)  Zephyr (at least)
 *   mutex      osRtxMutexCbSize         StaticSemaphore_t          cmsis_rtos_mutex_cb
 *   semaphore  osRtxSemaphoreCbSize     StaticSemaphore_t          cmsis_rtos_semaphore_cb
 *   queue      osRtxMessageQueueCbSize  StaticQueue_t              cmsis_rtos_msgq_cb
 *   thread     osRtxThreadCbSize        StaticTask_t               cmsis_rtos_thread_cb
 * (sizeof each type; a recursive mutex is a mutex there. Zephyr's are struct cmsis_rtos_*_cb
 * from <zephyr/portability/cmsis_types.h>; RTX's sizes come from CMSIS-RTX's rtx_os.h.)
 * Declare cb_mem with the implementation's own type where it has one (Zephyr: struct
 * cmsis_rtos_*_cb; RTX: osRtx*_t), otherwise as an array aligned for any object (of
 * rtosal_cmsis_cb_word_t). RTX 5.9.1 refuses a queue's mq_mem not 4-byte aligned and a stack
 * not 8-byte aligned, but checks cb_mem only for NULL: a misaligned control block faults
 * later instead. With RTX's OS_OBJ_PTR_CHECK control blocks must lie in RTX's own memory
 * sections, so the _create_static helpers give NULL there. CMSIS-FreeRTOS's static creators
 * need configSUPPORT_STATIC_ALLOCATION 1, its heap ones configSUPPORT_DYNAMIC_ALLOCATION 1
 * (else NULL). A NULL cb_mem gives NULL (the layer would otherwise allocate silently). On
 * Zephyr's layer heap mutexes (recursive ones too), semaphores (and heap threads' done
 * semaphores) and queues come from slabs of CONFIG_CMSIS_V2_MUTEX_MAX_COUNT,
 * CONFIG_CMSIS_V2_SEMAPHORE_MAX_COUNT and CONFIG_CMSIS_V2_MSGQ_MAX_COUNT (5 each by default);
 * a full slab makes the create wait up to 100 ms, then NULL. CMSIS-FreeRTOS built with heap_1
 * (USE_FreeRTOS_HEAP_1): osThreadTerminate, osSemaphoreDelete, osMessageQueueDelete and
 * osMutexDelete always fail there, so every _delete_* here returns false, static ones
 * included.
 *
 * Timeouts (ms) of the calls that wait (mutex_lock, recursive_mutex_lock, semaphore_take,
 * queue_send and queue_receive): RTOSAL_NO_WAIT doesn't wait. RTOSAL_WAIT_FOREVER waits with
 * osWaitForever, and again while the call ends with osErrorTimeout and the kernel is running:
 * on RTX and CMSIS-FreeRTOS suspending or resuming a blocked thread ends its wait early with
 * that result (each retry blocks; nothing spins). When the kernel isn't running (RTX can't
 * block before osKernelStart() or with the kernel locked, and returns at once) a forever wait
 * gives false. Any other value is rounded up to kernel ticks, at least one, below
 * osWaitForever; such a finite wait may end early (false) when its thread is suspended or
 * resumed. On CMSIS-FreeRTOS no wait with a timeout (the lock and timed lock, queues,
 * semaphores) may run while the kernel is locked, and no thread may suspend itself then:
 * FreeRTOS asserts. The wait rtosal_cmsis_wait(ms) keeps its own rules: 0 still sleeps one tick
 * (a poll loop never spins) and it has no "forever" (0xFFFFFFFF is its longest finite wait,
 * about 49.7 days). So rtosal_cmsis_wait(lib_poll()) sleeps a tick when the poll returns 0,
 * while rtosal_cmsis_queue_receive(q, &m, lib_poll()) then doesn't block at all.
 *
 * Interrupts: the wake, semaphore_give_from_isr(), queue_send_from_isr() and the queue wake may
 * run in an interrupt (timeout 0, which CMSIS-RTOS2 allows there). Everything else is for
 * threads.
 *
 * Mutexes: rtosal_cmsis_lock() is the hook-shaped lock (rtosal_lock_fn_t): it is
 * mutex_lock(m, RTOSAL_WAIT_FOREVER) / mutex_unlock(m). Both creators ask for priority
 * inheritance (osMutexPrioInherit); the recursive ones add osMutexRecursive (CMSIS-FreeRTOS
 * needs configUSE_RECURSIVE_MUTEXES 1, else NULL), whose owner may lock again, each lock
 * with its own unlock, up to osRtxMutexLockLimit (255) deep on RTX. Don't mix the plain and
 * the recursive calls on one mutex. A plain mutex locked again by its owner: RTX and
 * CMSIS-FreeRTOS wait until the timeout (RTOSAL_NO_WAIT: false at once; forever deadlocks);
 * Zephyr's layer allows it (it ignores the recursive flag: a k_mutex always nests). An unlock
 * by a thread that doesn't hold the mutex returns false: RTX (osErrorResource) and Zephyr's
 * layer (-EPERM) refuse it themselves; elsewhere (CMSIS-FreeRTOS would assert) the adapter
 * first asks osMutexGetOwner() and returns false when the owner is another thread, which
 * costs two calls per unlock; defining RTOSAL_CMSIS_RTX on RTX drops that check, and it is
 * never compiled under __ZEPHYR__. A mutex nobody holds: false. Zephyr's -EPERM is a runtime
 * check (CHECKIF): an assert with CONFIG_ASSERT_ON_ERRORS, skipped with
 * CONFIG_NO_RUNTIME_CHECKS. A library that tests the lock when it is given one is handed it
 * from a thread with the kernel running.
 *
 *   static osRtxMutex_t s_mutex_cb;                  // RTX; Zephyr: struct cmsis_rtos_mutex_cb
 *   osMutexId_t m = rtosal_cmsis_mutex_create_static(&s_mutex_cb, sizeof(s_mutex_cb));
 *   if (rtosal_cmsis_mutex_lock(m, 100U))            // up to 100 ms
 *   {
 *     (void)rtosal_cmsis_mutex_unlock(m);
 *   }
 *
 * Semaphores, binary (max 1) and counting: max at least 1 and initial at most max, else NULL
 * (RTX: max at most osRtxSemaphoreTokenLimit, 65535). give returns false at max
 * (osErrorResource); give_from_isr is the same call, for an interrupt; take waits as above;
 * count is osSemaphoreGetCount() (0 for NULL). Zephyr's layer checks "at max" and gives in
 * two steps, without a lock.
 *
 *   osSemaphoreId_t s = rtosal_cmsis_semaphore_create_heap(1U, 0U); // binary, empty
 *   (void)rtosal_cmsis_semaphore_give(s);                           // in another thread
 *   if (rtosal_cmsis_semaphore_take(s, RTOSAL_WAIT_FOREVER)) { ... }
 *
 * Queues: length items of item_size bytes, copied in and out by value, first in first out
 * (priority 0). No peek: CMSIS-RTOS2 has none, so rtosal_cmsis_queue_peek() isn't declared.
 * Sizes: 0 for item_size or length, or a NULL cb_mem or mq_mem, gives NULL. One limit:
 * create_static gives NULL unless item_size * length (in 64-bit arithmetic) is at most
 * mq_size and, under RTOSAL_CMSIS_RTX, unless osRtxMessageQueueMemSize(length, item_size)
 * is too (RTX's own layout: give it that much); the layers check a 32-bit product that can
 * wrap, so the adapter checks first. create_heap calls osMessageQueueNew(length, item_size,
 * NULL) (a NULL attribute block is the only heap form every layer accepts) and gives NULL
 * unless item_size * length fits in uint32_t (under RTOSAL_CMSIS_RTX, RTX's rounded size
 * too); on Zephyr's layer the items come from Zephyr's heap and must also fit
 * CONFIG_CMSIS_V2_MSGQ_MAX_DYNAMIC_SIZE (0 by default: heap queues are NULL until it is
 * raised; checked first, as the layer would assert). A NULL item makes send, send_from_isr
 * and receive return false. Reset only when no thread is blocked sending (RTX may then put
 * their items into the emptied queue; Zephyr's layer wakes them with an error). End a queue
 * only when no thread waits on it and every library holding a queue wake on it has let go.
 *
 *   // 8 items of 4 bytes; RTX (with RTOSAL_CMSIS_RTX) wants osRtxMessageQueueMemSize(8, 4)
 *   // bytes for them, the other layers 8 * 4.
 *   static osRtxMessageQueue_t s_q_cb;               // RTX; Zephyr: struct cmsis_rtos_msgq_cb
 *   static uint32_t s_q_mem[osRtxMessageQueueMemSize(8U, 4U) / 4U];
 *   osMessageQueueId_t q = rtosal_cmsis_queue_create_static(&s_q_cb, sizeof(s_q_cb), s_q_mem,
 *                                                           sizeof(s_q_mem), 4U, 8U);
 *   uint32_t m = 7U;
 *   (void)rtosal_cmsis_queue_send(q, &m, RTOSAL_NO_WAIT);
 *   if (rtosal_cmsis_queue_receive(q, &m, 100U)) { ... }
 *
 * The queue wake: rtosal_cmsis_queue_wake(&arg) sends arg.item to arg.queue without waiting,
 * from a thread or an interrupt, and has the wake hook's shape, so it passes to any library's
 * set-wake call. Keep arg and its item alive while a library holds the hook. When the queue
 * is full the wake's item is dropped: a queue that carries only wakes already has one
 * waiting, and in a queue shared with the thread's own messages the thread is busy anyway,
 * so treat any received item as a reason to poll the library. A NULL arg, queue or item does
 * nothing.
 *
 *   static const uint32_t s_poll_msg = 0U;
 *   static rtosal_cmsis_queue_wake_t s_qwake;                    // { queue, item }
 *   s_qwake.queue = q;
 *   s_qwake.item = &s_poll_msg;
 *   lib_set_wake(rtosal_cmsis_queue_wake, &s_qwake);
 *   for (;;)
 *   {
 *     if (rtosal_cmsis_queue_receive(q, &m, lib_poll()))         // a message or a wake
 *     {
 *       lib_wake();                                               // and handle m if yours
 *     }
 *   }
 *
 * The wake sets the thread flag RTOSAL_CMSIS_WAKE_FLAG on the waiting thread.
 * rtosal_cmsis_wake_self() gives the calling thread's id (osThreadGetId()): call it in the
 * thread that waits. osThreadFlagsSet() is allowed from an interrupt, so the one wake serves
 * both contexts.
 *
 * Threads (RTOSAL_CMSIS_HAS_THREAD): a thread runs entry(arg) and ends when entry returns
 * (OpenRTOSAL's own start function then parks it). Join, then delete: join(t) waits until
 * it has ended (again true on a second join; several threads may join at once; joining
 * yourself is false); delete_static(t) / delete_heap(t) release it, also after it has ended,
 * and only after every join has returned. Delete from the thread itself is false; a thread
 * that hasn't ended is stopped with osThreadTerminate(), and may then hold a lock or leave
 * data half-written. A static thread already deleted gives false (deleting any other thread
 * twice is undefined). No thread function may be called from an interrupt. Gates:
 * RTOSAL_CMSIS_HAS_THREAD (1 unless RTOSAL_CMSIS_NO_THREADS) gates every thread function;
 * RTOSAL_CMSIS_HAS_THREAD_STATIC (create_static, delete_static and the storage type) also
 * needs the control blocks' types or sizes (below); RTOSAL_CMSIS_HAS_THREAD_HEAP,
 * _HAS_THREAD_SELF and _HAS_THREAD_PRIORITY equal RTOSAL_CMSIS_HAS_THREAD.
 *   - Threads are detached (never osThreadJoinable or osThreadJoin): CMSIS-FreeRTOS refuses
 *     joinable threads, and RTX frees a joined one.
 *   - Priorities are osPriority_t, osPriorityIdle + 1 to osPriorityISR - 1 (higher = more
 *     urgent); anything else gives NULL / false. name may be NULL; the layers keep the
 *     pointer, so the string must outlive the thread.
 *   - Stacks: uint64_t *, stack_bytes in bytes. create_static needs a stack (0 bytes gives
 *     NULL); off Zephyr it must be 8-byte aligned and its size a multiple of 8 (RTX's rule:
 *     checked, else NULL), and a non-zero create_heap size too; create_heap with 0 takes the
 *     layer's default. A stack too small for the port is the caller's error, as with
 *     osThreadNew(). On Zephyr's layer the static stack comes from K_THREAD_STACK_DEFINE()
 *     with K_THREAD_STACK_SIZEOF() (guard and MPU alignment; osThreadNew() hands it straight
 *     to k_thread_create()), passed as uint64_t * through a void * variable (GCC warns on
 *     any cast from Zephyr's packed stack element, even through (void *)), and is at most
 *     CONFIG_CMSIS_V2_THREAD_MAX_STACK_SIZE, else NULL (the layer would assert).
 *   - The static storage, rtosal_cmsis_thread_storage_t, holds the record and the thread's
 *     and its done semaphore's control blocks, typed so they are aligned: Zephyr's struct
 *     cmsis_rtos_*_cb under __ZEPHYR__, RTX's osRtx*_t under RTOSAL_CMSIS_RTX, otherwise
 *     arrays of RTOSAL_CMSIS_THREAD_CB_SIZE and RTOSAL_CMSIS_SEMAPHORE_CB_SIZE bytes (table
 *     above; they are passed exactly, as RTX wants), which the build defines for every file;
 *     without them create_static and delete_static aren't declared.
 *   - Heap threads: the record comes from the C library's malloc() (CMSIS-RTOS2 has no
 *     general allocator), which must be thread-safe there: RTX makes the C library
 *     thread-safe only with Arm Compiler 6; GCC with newlib needs CMSIS-Compiler's OS
 *     interface, CMSIS-FreeRTOS with newlib likewise. With Zephyr's common malloc (minimal
 *     libc, picolibc) it needs CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE (0 by default with
 *     MINIMAL_LIBC, where create_heap is then always NULL); newlib and the host C library on
 *     native_sim have their own. Control block, stack and done semaphore come from the layer.
 *     On Zephyr's layer: with no stack given, osThreadNew() ignores the size asked for and
 *     uses CONFIG_CMSIS_V2_THREAD_DYNAMIC_STACK_SIZE (512 by default), so a larger
 *     stack_bytes gives NULL; at most CONFIG_CMSIS_V2_THREAD_DYNAMIC_MAX_COUNT heap threads
 *     can ever be made (0 by default: create_heap is NULL until it is raised), and their
 *     control blocks come from a pool of CONFIG_CMSIS_V2_THREAD_MAX_COUNT (15 by default)
 *     that is never returned; a heap thread's done semaphore takes a slot of
 *     CONFIG_CMSIS_V2_SEMAPHORE_MAX_COUNT, shared with heap semaphores.
 *   - Where: in a running thread, and after osKernelInitialize() before osKernelStart(),
 *     where nothing else runs (before osKernelInitialize() create gives NULL). Before the
 *     kernel runs, and on RTX and CMSIS-FreeRTOS also with the kernel locked (both checked
 *     with osKernelGetState()), join, delete and set_priority return false and self returns
 *     NULL; create returns NULL with the kernel locked; so do they all when osKernelLock()
 *     refuses a running thread (RTX with RTX_SAFETY_CLASS). Suspend and resume are not
 *     refused before the start (RTX and FreeRTOS allow them); with the kernel locked a thread
 *     suspending itself is refused on RTX (osErrorResource) and asserts on CMSIS-FreeRTOS.
 *     Zephyr's layer has no state to check.
 *   - self(): the calling thread's handle, found in a list of live records (guarded by
 *     osKernelLock(), which on Zephyr's layer is k_sched_lock(): one CPU only); NULL in a
 *     thread OpenRTOSAL didn't create (on Zephyr's layer osThreadGetId() is NULL in threads
 *     the layer didn't create), and while a delete of that thread is in progress.
 *   - suspend / resume: osThreadSuspend() / osThreadResume(). Resuming a thread that isn't
 *     suspended: RTX and CMSIS-FreeRTOS give false for a ready or running thread, but wake a
 *     blocked one (true): its finite wait ends early, and an OpenRTOSAL forever wait waits
 *     again; Zephyr's layer gives true and does nothing.
 *   - One core only: CMSIS has no per-core query, so delete can't tell whether a thread
 *     still runs on another core (on multi-core FreeRTOS use the FreeRTOS adapter).
 *   - CMSIS-FreeRTOS without osThreadSuspend() / osThreadResume()
 *     (configUSE_OS2_THREAD_SUSPEND_RESUME 0) defines RTOSAL_CMSIS_NO_THREADS for every
 *     file: no thread function or thread type is then declared or compiled.
 *   - Zephyr's layer never removes a thread from its list: a static thread's storage is
 *     never freed and never reused for another thread (creating again on the same control
 *     block corrupts the layer's list), and heap slots don't come back.
 *   - No sleep function: rtosal_cmsis_wait(ms) sleeps and can be woken.
 *
 *   static void worker(void *arg) { ... }                     // returning ends the thread
 *
 *   static rtosal_cmsis_thread_storage_t s_worker;
 *   static uint64_t s_worker_stack[1024 / 8];                 // Zephyr: K_THREAD_STACK_DEFINE
 *   rtosal_cmsis_thread_t *t;
 *
 *   t = rtosal_cmsis_thread_create_static(&s_worker, s_worker_stack, sizeof(s_worker_stack),
 *                                         worker, NULL, osPriorityNormal, "worker");
 *   ...
 *   if (rtosal_cmsis_thread_join(t))                          // worker() has returned
 *   {
 *     (void)rtosal_cmsis_thread_delete_static(t);
 *   }
 *
 *   t = rtosal_cmsis_thread_create_heap(0U, worker, NULL, osPriorityNormal, "worker2");
 *   if ((t != NULL) && rtosal_cmsis_thread_join(t))
 *   {
 *     (void)rtosal_cmsis_thread_delete_heap(t);
 *   }
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_CMSIS_H
#define RTOSAL_CMSIS_H

#include "rtosal.h"
#include "cmsis_os2.h"
#if defined(RTOSAL_CMSIS_RTX)
#include "rtx_os.h" /* the static queue's size check, and RTX's control-block types */
#endif

/** The waiting thread's flag used for the wake. */
#ifndef RTOSAL_CMSIS_WAKE_FLAG
#define RTOSAL_CMSIS_WAKE_FLAG 0x00000001U
#endif

/* The thread functions exist unless the build defines RTOSAL_CMSIS_NO_THREADS. */
#if defined(RTOSAL_CMSIS_NO_THREADS)
#define RTOSAL_CMSIS_HAS_THREAD 0
#else
#define RTOSAL_CMSIS_HAS_THREAD 1
#endif

#if RTOSAL_CMSIS_HAS_THREAD && defined(__ZEPHYR__)
#include <zephyr/portability/cmsis_types.h>
#endif

/* create_static also needs the control blocks' types or sizes. */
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

#ifdef __cplusplus
extern "C" {
#endif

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
/** A static thread's memory, except its stack: the record first, then the control blocks of
 *  the thread and of its done semaphore. */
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

/* ---- The hooks and the wait ---- */

/** The lock (rtosal_lock_fn_t): @p mutex is an osMutexId_t. @p take true is
 *  rtosal_cmsis_mutex_lock(mutex, RTOSAL_WAIT_FOREVER), false rtosal_cmsis_mutex_unlock(). */
bool rtosal_cmsis_lock(void *mutex, bool take);

/** The wake (rtosal_wake_fn_t): @p thread is the waiting thread's osThreadId_t. From a
 *  thread or an interrupt. */
void rtosal_cmsis_wake(void *thread);

/** Sleep until a wake or @p ms (rounded up to kernel ticks, at least one): true when woken. */
bool rtosal_cmsis_wait(uint32_t ms);

/** The calling thread's id, the wake's object: call it in the thread that waits. */
osThreadId_t rtosal_cmsis_wake_self(void);

/* ---- Mutexes ---- */

/** A mutex whose control block is @p cb_mem, @p cb_size bytes (the size the implementation
 *  asks for, above); NULL for a NULL @p cb_mem or on failure. */
osMutexId_t rtosal_cmsis_mutex_create_static(void *cb_mem, uint32_t cb_size);

/** End a mutex made by rtosal_cmsis_mutex_create_static(): true when osMutexDelete() is osOK. */
bool rtosal_cmsis_mutex_delete_static(osMutexId_t mutex);

/** A mutex from the RTOS's memory; NULL on failure. */
osMutexId_t rtosal_cmsis_mutex_create_heap(void);

/** End a mutex made by rtosal_cmsis_mutex_create_heap(): true when osMutexDelete() is osOK. */
bool rtosal_cmsis_mutex_delete_heap(osMutexId_t mutex);

/** Lock @p mutex, waiting up to @p ms (RTOSAL_NO_WAIT, RTOSAL_WAIT_FOREVER or milliseconds):
 *  true if locked; false if not in time, for NULL, or on an RTOS error. */
bool rtosal_cmsis_mutex_lock(osMutexId_t mutex, uint32_t ms);

/** Unlock @p mutex: true when done; false for NULL, a mutex the caller doesn't hold, or an
 *  RTOS error. */
bool rtosal_cmsis_mutex_unlock(osMutexId_t mutex);

/** A recursive mutex whose control block is @p cb_mem, @p cb_size bytes; NULL for a NULL
 *  @p cb_mem or on failure. */
osMutexId_t rtosal_cmsis_recursive_mutex_create_static(void *cb_mem, uint32_t cb_size);

/** End a recursive mutex made by rtosal_cmsis_recursive_mutex_create_static(). */
bool rtosal_cmsis_recursive_mutex_delete_static(osMutexId_t mutex);

/** A recursive mutex from the RTOS's memory; NULL on failure. */
osMutexId_t rtosal_cmsis_recursive_mutex_create_heap(void);

/** End a recursive mutex made by rtosal_cmsis_recursive_mutex_create_heap(). */
bool rtosal_cmsis_recursive_mutex_delete_heap(osMutexId_t mutex);

/** Lock a recursive mutex, waiting up to @p ms; its owner may lock it again. */
bool rtosal_cmsis_recursive_mutex_lock(osMutexId_t mutex, uint32_t ms);

/** Undo one lock of a recursive mutex: true when done. */
bool rtosal_cmsis_recursive_mutex_unlock(osMutexId_t mutex);

/** The lock hook (rtosal_lock_fn_t) on a recursive mutex. */
bool rtosal_cmsis_recursive_lock(void *mutex, bool take);

/* ---- Semaphores ---- */

/** A semaphore counting up to @p max (1: binary), starting at @p initial, whose control block
 *  is @p cb_mem, @p cb_size bytes; NULL for a NULL @p cb_mem, @p max 0, @p initial above
 *  @p max, or on failure. */
osSemaphoreId_t rtosal_cmsis_semaphore_create_static(void *cb_mem, uint32_t cb_size,
                                                     uint32_t max, uint32_t initial);

/** End a semaphore made by rtosal_cmsis_semaphore_create_static() (no thread may wait). */
bool rtosal_cmsis_semaphore_delete_static(osSemaphoreId_t sem);

/** A semaphore from the RTOS's memory; NULL as above. */
osSemaphoreId_t rtosal_cmsis_semaphore_create_heap(uint32_t max, uint32_t initial);

/** End a semaphore made by rtosal_cmsis_semaphore_create_heap() (no thread may wait). */
bool rtosal_cmsis_semaphore_delete_heap(osSemaphoreId_t sem);

/** Add one (or hand it to a waiting thread): true if given; false at max, for NULL, or on an
 *  RTOS error. */
bool rtosal_cmsis_semaphore_give(osSemaphoreId_t sem);

/** The same from an interrupt. */
bool rtosal_cmsis_semaphore_give_from_isr(osSemaphoreId_t sem);

/** Take one, waiting up to @p ms: true if taken. Threads only. */
bool rtosal_cmsis_semaphore_take(osSemaphoreId_t sem, uint32_t ms);

/** The current count (0 for NULL). */
uint32_t rtosal_cmsis_semaphore_count(osSemaphoreId_t sem);

/* ---- Queues ---- */

/** A queue of @p length items of @p item_size bytes: its control block in @p cb_mem,
 *  @p cb_size bytes, its items in @p mq_mem, @p mq_size bytes; NULL as above. */
osMessageQueueId_t rtosal_cmsis_queue_create_static(void *cb_mem, uint32_t cb_size,
                                                    void *mq_mem, uint32_t mq_size,
                                                    uint32_t item_size, uint32_t length);

/** End a queue made by rtosal_cmsis_queue_create_static(): true when done. */
bool rtosal_cmsis_queue_delete_static(osMessageQueueId_t queue);

/** A queue from the RTOS's memory; NULL as above. */
osMessageQueueId_t rtosal_cmsis_queue_create_heap(uint32_t item_size, uint32_t length);

/** End a queue made by rtosal_cmsis_queue_create_heap(): true when done. */
bool rtosal_cmsis_queue_delete_heap(osMessageQueueId_t queue);

/** Copy @p item to the back, waiting up to @p ms for room: true if sent; false if still
 *  full, for a NULL @p queue or @p item, or on an RTOS error. */
bool rtosal_cmsis_queue_send(osMessageQueueId_t queue, const void *item, uint32_t ms);

/** The same from an interrupt, never waiting. */
bool rtosal_cmsis_queue_send_from_isr(osMessageQueueId_t queue, const void *item);

/** Take the oldest item into @p item, waiting up to @p ms for one: true if received. */
bool rtosal_cmsis_queue_receive(osMessageQueueId_t queue, void *item, uint32_t ms);

/** How many items are in it now (0 for NULL). */
uint32_t rtosal_cmsis_queue_count(osMessageQueueId_t queue);

/** Empty it (only when no thread is blocked sending): true when done. */
bool rtosal_cmsis_queue_reset(osMessageQueueId_t queue);

/** The queue wake (rtosal_wake_fn_t): @p arg is a rtosal_cmsis_queue_wake_t; sends its item
 *  without waiting, dropped when the queue is full. From a thread or an interrupt. */
void rtosal_cmsis_queue_wake(void *arg);

/* ---- Threads ---- */

#if RTOSAL_CMSIS_HAS_THREAD_STATIC
/** A thread in your memory (@p storage, and @p stack of @p stack_bytes), started at once,
 *  running @p entry(@p arg) at @p priority; @p name may be NULL. The handle, or NULL. */
rtosal_cmsis_thread_t *rtosal_cmsis_thread_create_static(rtosal_cmsis_thread_storage_t *storage,
                                                         uint64_t *stack, uint32_t stack_bytes,
                                                         rtosal_thread_fn_t entry, void *arg,
                                                         osPriority_t priority,
                                                         const char *name);

/** Release a thread made by rtosal_cmsis_thread_create_static(), stopping it first if it
 *  hasn't ended: true when done (the storage and stack may then be reused, except on Zephyr's
 *  layer). */
bool rtosal_cmsis_thread_delete_static(rtosal_cmsis_thread_t *thread);
#endif

#if RTOSAL_CMSIS_HAS_THREAD
/** The same, the record from malloc() and the rest from the layer; @p stack_bytes 0 is the
 *  layer's default. The handle, or NULL. */
rtosal_cmsis_thread_t *rtosal_cmsis_thread_create_heap(uint32_t stack_bytes,
                                                       rtosal_thread_fn_t entry, void *arg,
                                                       osPriority_t priority,
                                                       const char *name);

/** Release a thread made by rtosal_cmsis_thread_create_heap(), stopping it first if it
 *  hasn't ended, and free its record: true when done. */
bool rtosal_cmsis_thread_delete_heap(rtosal_cmsis_thread_t *thread);

/** Wait until @p thread has ended (no timeout): true once it has; false for NULL, yourself,
 *  the kernel not running, or an RTOS error. */
bool rtosal_cmsis_thread_join(rtosal_cmsis_thread_t *thread);

/** The calling thread's handle; NULL as above. */
rtosal_cmsis_thread_t *rtosal_cmsis_thread_self(void);

/** Change its priority (osPriorityIdle + 1 to osPriorityISR - 1): true when done. */
bool rtosal_cmsis_thread_set_priority(rtosal_cmsis_thread_t *thread, osPriority_t priority);

/** Stop it (osThreadSuspend()): true when done. */
bool rtosal_cmsis_thread_suspend(rtosal_cmsis_thread_t *thread);

/** Restart it (osThreadResume()): true when done (see above for a thread not suspended). */
bool rtosal_cmsis_thread_resume(rtosal_cmsis_thread_t *thread);
#endif

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_CMSIS_H */
