# Creating the objects

How OpenRTOSAL creates the objects its functions take, how to hand the lock and the wake to a
library, and how to end objects. Back to the [README](README.md).

## Two kinds of helper

Every object OpenRTOSAL makes has two creation helpers, one for each kind of memory, and
each has its own way to end the object:

- **`_create_static`: in memory you give.** You declare the storage, usually `static`, of the
  adapter's type (`rtosal_zephyr_mutex_t`, `rtosal_zephyr_wake_t`, ...) and pass its
  address. End the object with `_delete_static`; the storage may then be used again.
- **`_create_heap`: in memory the helper allocates.** End the object with `_delete_heap`,
  which also frees that memory.

The rule is the same on every RTOS: `_static` means memory you give, `_heap` means memory
the helper gets for you. Where it gets it depends on the RTOS: from the RTOS's heap
(FreeRTOS, CMSIS-RTOS2, Zephyr), from the C library's `malloc()` (POSIX threads, Win32), from
a ThreadX byte pool you pass, or, for the Win32 wake event, from Windows itself.

Both return the object to use, or NULL if they failed. In your memory:

```c
static rtosal_zephyr_mutex_t s_mutex;
rtosal_zephyr_mutex_t *mutex = rtosal_zephyr_mutex_create_static(&s_mutex);
```

Allocated by the helper:

```c
rtosal_zephyr_mutex_t *mutex = rtosal_zephyr_mutex_create_heap();
```

Either way, you hand it on the same way, here to a library `lib` whose
`lib_set_lock(fn, arg)` takes a lock hook:

```c
lib_set_lock(rtosal_zephyr_lock, mutex);
```

This file covers the lock's mutex and the wake object, and lists the creation calls of event
flags, timers and memory pools. Each kind of object has its own file: the recursive mutex in
[MUTEXES.md](MUTEXES.md), semaphores in [SEMAPHORES.md](SEMAPHORES.md), queues in
[QUEUES.md](QUEUES.md), threads in [THREADS.md](THREADS.md), event flags and thread flags in
[EVENT_FLAGS.md](EVENT_FLAGS.md), timers in [TIMERS.md](TIMERS.md) and memory pools in
[POOLS.md](POOLS.md). The rules at the end of this file hold for all of them.

## The lock's mutex

| RTOS | In your memory | Allocated by the helper |
|---|---|---|
| FreeRTOS | `rtosal_freertos_mutex_create_static(&storage)` | `rtosal_freertos_mutex_create_heap()` |
| CMSIS-RTOS2 | `rtosal_cmsis_mutex_create_static(cb_mem, cb_size)` | `rtosal_cmsis_mutex_create_heap()` |
| ThreadX | `rtosal_threadx_mutex_create_static(&storage)` | `rtosal_threadx_mutex_create_heap(pool)` |
| Zephyr | `rtosal_zephyr_mutex_create_static(&storage)` | `rtosal_zephyr_mutex_create_heap()` |
| POSIX threads | `rtosal_pthread_mutex_create_static(&storage)` | `rtosal_pthread_mutex_create_heap()` |
| Win32 | `rtosal_win32_mutex_create_static(&storage)` | `rtosal_win32_mutex_create_heap()` |

`storage` is of the type `rtosal_<rtos>_mutex_t`; CMSIS-RTOS2 takes a buffer and its size
instead (below). End the mutex with `rtosal_<rtos>_mutex_delete_static(m)` or
`rtosal_<rtos>_mutex_delete_heap(m)`, as it was made.

## The wake object

**FreeRTOS and CMSIS-RTOS2: nothing to create.** The wake goes straight to the waiting task.
In that task, call `rtosal_freertos_wake_self()` (or `rtosal_cmsis_wake_self()`) and hand
the result to the library. Call it only there: it returns whichever task calls it, and the
hook would wake that one.

**ThreadX, Zephyr and POSIX threads: create a wake object.**

| RTOS | In your memory | Allocated by the helper |
|---|---|---|
| ThreadX | `rtosal_threadx_wake_create_static(&storage)` | `rtosal_threadx_wake_create_heap(pool)` |
| Zephyr | `rtosal_zephyr_wake_create_static(&storage)` | `rtosal_zephyr_wake_create_heap()` |
| POSIX threads | `rtosal_pthread_wake_create_static(&storage)` | `rtosal_pthread_wake_create_heap()` |

`storage` is of the type `rtosal_<rtos>_wake_t`. End the wake with
`rtosal_<rtos>_wake_delete_static(w)` or `rtosal_<rtos>_wake_delete_heap(w)`.

**Win32: create an event.** The wake is an auto-reset event, which Windows always creates
itself, so there is only `rtosal_win32_wake_create_heap()` (`CreateEventW()`), ended by
`rtosal_win32_wake_delete_heap(event)` (`CloseHandle()`).

## Event flags, timers and memory pools

Each has both helpers, where the RTOS and its configuration have the object:

| Object | In your memory | Allocated by the helper |
|---|---|---|
| Event flags | `rtosal_<rtos>_event_flags_create_static(&storage)` | `rtosal_<rtos>_event_flags_create_heap()` |
| Timer | `rtosal_<rtos>_timer_create_static(&storage, fn, arg, period_ms, periodic)` | `rtosal_<rtos>_timer_create_heap(fn, arg, period_ms, periodic)` |
| Memory pool | `rtosal_<rtos>_pool_create_static(&storage, buffer, buffer_words, block_size, count)` | `rtosal_<rtos>_pool_create_heap(block_size, count)` |

`storage` is of the type `rtosal_<rtos>_event_flags_t`, `rtosal_<rtos>_timer_t` or
`rtosal_<rtos>_pool_t`, except on CMSIS-RTOS2. End each with its `_delete_static(x)` or
`_delete_heap(x)`, as it was made. The exceptions:

- **CMSIS-RTOS2:** among these three, only event flags take a control block and its size
  first, as the mutex, the semaphore and the queue do:
  `rtosal_cmsis_event_flags_create_static(cb_mem, cb_size)`. Timers and pools take a typed
  storage record of OpenRTOSAL's instead, which holds the record and the layer's control block:
  `rtosal_cmsis_timer_storage_t` and `rtosal_cmsis_pool_storage_t` (as threads take
  `rtosal_cmsis_thread_storage_t`). There is no `cb_mem` argument for them
  ([Settings per RTOS](#settings-per-rtos)).
- **ThreadX's `_create_heap` helpers take the byte pool first:**
  `rtosal_threadx_event_flags_create_heap(pool)`,
  `rtosal_threadx_timer_create_heap(pool, fn, arg, period_ms, periodic)` and
  `rtosal_threadx_pool_create_heap(byte_pool, block_size, count)`.
- **Win32 has both helpers for these three,** unlike its threads and its wake: a timer's thread
  comes from Windows either way, and `_create_static` puts the record in your memory.

What the arguments mean is in [EVENT_FLAGS.md](EVENT_FLAGS.md), [TIMERS.md](TIMERS.md) and
[POOLS.md](POOLS.md).

## Handing them to a library

**Where the wait takes an object** (ThreadX, Zephyr, POSIX threads, Win32), check that the
wake isn't NULL before the loop. A wait on NULL returns at once, so the loop would spin:

```c
static rtosal_zephyr_wake_t s_wake;
rtosal_zephyr_wake_t *wake = rtosal_zephyr_wake_create_static(&s_wake);

if (wake != NULL)
{
  lib_set_wake(rtosal_zephyr_wake, wake);
  for (;;)
  {
    if (rtosal_zephyr_wait(wake, lib_poll()))
    {
      lib_wake();
    }
  }
}
```

On FreeRTOS and CMSIS-RTOS2 a NULL from `_wake_self()` doesn't spin: the wait still sleeps
its full time, and the task is just never woken early.

**Hand the lock to the library from a running task.** Some libraries test the lock once
when you give it to them: their set-lock call locks and unlocks it straight away, so a NULL
or broken mutex shows up at once instead of later. An RTOS only lets a running task wait on a
mutex, so make that call from the task that will use the library, after the kernel has
started. Creating the mutex can happen anywhere.

On ThreadX this matters most: the usual setup function, `tx_application_define()`, runs
before any thread exists, and there `tx_mutex_get()` with `TX_WAIT_FOREVER` fails
(`TX_WAIT_ERROR`). So the test lock fails, a `lib_set_lock()` that tests it returns false, and
no lock is set. Create the mutex there, and hand it over in the thread:

```c
static rtosal_threadx_mutex_t s_mutex_storage;
static rtosal_threadx_mutex_t *s_mutex;                  /* NULL if creating failed */

void tx_application_define(void *first_unused_memory)
{
  s_mutex = rtosal_threadx_mutex_create_static(&s_mutex_storage);  /* creating is fine here */
  tx_thread_create(&s_lib_thread, "lib", lib_thread, 0, /* ... */);
}

static void lib_thread(ULONG arg)                          /* a running thread */
{
  lib_set_lock(rtosal_threadx_lock, s_mutex);              /* here, not above */
  /* ... the polling loop ... */
}
```

## Settings per RTOS

Which helpers exist depends on the RTOS and its configuration:

- **FreeRTOS, ThreadX and Zephyr:** a helper the configuration can't support isn't declared.
  Where a kind of object can be missing, a macro `RTOSAL_<RTOS>_HAS_...`, defined as 0 or 1,
  says whether its functions exist.
- **CMSIS-RTOS2:** the helpers of threads, event flags, timers and memory pools follow the same
  rule (`RTOSAL_CMSIS_HAS_...`). The mutex, recursive-mutex, semaphore and queue helpers (like
  the lock, the wake and `rtosal_cmsis_wake_self()`) have no such macro: they are always
  declared, and where the layer's configuration can't support them they give NULL (or `false`)
  at run time instead (below).
- **POSIX threads and Win32:** every helper they have is always declared.

Calling a helper that isn't declared is an error with GCC 14+, Clang 16+ and C++; elsewhere
(older GCC or Clang, MSVC compiling C) a warning ("implicit declaration") and then a link
error. The macros of each RTOS are in its `docs/<rtos>.md`.

- **FreeRTOS:** the mutex helpers need `configUSE_MUTEXES 1`.
  `rtosal_freertos_mutex_create_static()` also needs `configSUPPORT_STATIC_ALLOCATION 1`, and
  `rtosal_freertos_mutex_create_heap()` needs `configSUPPORT_DYNAMIC_ALLOCATION 1`.
  `rtosal_freertos_wake_self()` needs `INCLUDE_xTaskGetCurrentTaskHandle 1` or
  `configUSE_MUTEXES 1`. It returns NULL before the scheduler has started, if FreeRTOS can
  tell (`INCLUDE_xTaskGetSchedulerState 1` or `configUSE_TIMERS 1`).
  `RTOSAL_FREERTOS_HAS_MUTEX_STATIC`, `RTOSAL_FREERTOS_HAS_MUTEX_HEAP` and
  `RTOSAL_FREERTOS_HAS_WAKE_SELF` are 1 for the helpers that exist. The other objects follow
  the same switches: their `_create_static` needs `configSUPPORT_STATIC_ALLOCATION 1`, their
  `_create_heap` `configSUPPORT_DYNAMIC_ALLOCATION 1`; a heap thread, timer or pool is one
  `pvPortMalloc()` holding a static object, so its heap helpers need both. The semaphore
  helpers stay declared without `configUSE_COUNTING_SEMAPHORES 1`, and give NULL for a
  maximum above 1 ([SEMAPHORES.md](SEMAPHORES.md)).
- **CMSIS-RTOS2:** the size of a control block depends on the implementation underneath, so
  the mutex, the recursive mutex, the semaphore, the queue and event flags have no storage
  type: give a buffer (`cb_mem`) and its size in bytes (`cb_size`). A NULL `cb_mem` gives NULL
  (the layer would otherwise allocate silently). Threads, timers and pools take OpenRTOSAL's
  storage types instead (`rtosal_cmsis_thread_storage_t`, `rtosal_cmsis_timer_storage_t`,
  `rtosal_cmsis_pool_storage_t`), which hold the record and the control block. The size must
  fit the implementation, for every CMSIS object OpenRTOSAL creates:

  | Implementation | `cb_size` | Mutex | Semaphore | Queue | Thread | Event flags | Timer | Memory pool |
  |---|---|---|---|---|---|---|---|---|
  | CMSIS-RTX | exactly | `osRtxMutexCbSize` | `osRtxSemaphoreCbSize` | `osRtxMessageQueueCbSize` | `osRtxThreadCbSize` | `osRtxEventFlagsCbSize` | `osRtxTimerCbSize` | `osRtxMemoryPoolCbSize` |
  | CMSIS-FreeRTOS | at least | `sizeof(StaticSemaphore_t)` | `sizeof(StaticSemaphore_t)` | `sizeof(StaticQueue_t)` | `sizeof(StaticTask_t)` | `sizeof(StaticEventGroup_t)` | `sizeof(StaticTimer_t) + 2 * sizeof(void *)` | `sizeof(StaticMemPool_t)` |
  | Zephyr's layer | at least | `sizeof(struct cmsis_rtos_mutex_cb)` | `sizeof(struct cmsis_rtos_semaphore_cb)` | `sizeof(struct cmsis_rtos_msgq_cb)` | `sizeof(struct cmsis_rtos_thread_cb)` | `sizeof(struct cmsis_rtos_event_cb)` | `sizeof(struct cmsis_rtos_timer_cb)` | `sizeof(struct cmsis_rtos_mempool_cb)` |

  A recursive mutex is a mutex here. RTX's sizes come from CMSIS-RTX's `rtx_os.h`; Zephyr's
  types from `<zephyr/portability/cmsis_types.h>`. CMSIS-FreeRTOS's timer needs the two extra
  pointers to keep its callback record inside the control block; with `sizeof(StaticTimer_t)`
  alone it would allocate that record. The sizes depend on the build; some measured ones, in
  bytes:

  | Build | Event flags | Timer | Memory pool |
  |---|---|---|---|
  | CMSIS-RTX 5.9.1, Cortex-M4 | 16 | 32 | 36 |
  | CMSIS-FreeRTOS 11.3.0, Cortex-M4F, its default `FreeRTOSConfig.h` | 32 | 52 | 116 |
  | Zephyr 4.5.1's layer, `native_sim/64` | 40 | 128 | 80 |

  Declare `cb_mem` with the implementation's own type where it has one (RTX: `osRtxMutex_t`,
  ...; Zephyr: `struct cmsis_rtos_mutex_cb`, ...), otherwise as an array of
  `rtosal_cmsis_cb_word_t`, which is aligned for any object:

  ```c
  static osRtxMutex_t s_mutex_cb;               /* RTX; Zephyr: struct cmsis_rtos_mutex_cb */
  osMutexId_t m = rtosal_cmsis_mutex_create_static(&s_mutex_cb, sizeof(s_mutex_cb));
  ```

  OpenRTOSAL's storage types hold the right control blocks on RTX (with `RTOSAL_CMSIS_RTX`
  defined) and on Zephyr's layer. On another layer they need the sizes from the table, defined
  for every file of the build: `RTOSAL_CMSIS_THREAD_CB_SIZE` and
  `RTOSAL_CMSIS_SEMAPHORE_CB_SIZE` for a static thread (both or neither),
  `RTOSAL_CMSIS_TIMER_CB_SIZE` for a static timer and `RTOSAL_CMSIS_POOL_CB_SIZE` for a static
  pool. Without them those `_create_static` helpers and their storage types aren't declared.

  At run time: RTX 5.9.1 checks `cb_mem` only for NULL, so a misaligned control block faults
  later instead of being refused. With RTX's `OS_OBJ_PTR_CHECK` control blocks must lie in
  RTX's own memory sections, so every `_create_static` helper gives NULL there (threads,
  timers and pools included). On CMSIS-FreeRTOS the `_create_static` helpers need
  `configSUPPORT_STATIC_ALLOCATION 1` and the `_create_heap` helpers
  `configSUPPORT_DYNAMIC_ALLOCATION 1` (otherwise they give NULL). On Zephyr's layer the heap
  objects' control blocks come from fixed pools, 5 of each kind by default
  (`CONFIG_CMSIS_V2_MUTEX_MAX_COUNT`, `..._SEMAPHORE_MAX_COUNT`, `..._MSGQ_MAX_COUNT`,
  `..._EVT_FLAGS_MAX_COUNT`, `..._TIMER_MAX_COUNT`, `..._MEM_SLAB_MAX_COUNT`); when one is used
  up, a create waits up to 100 ms and then gives NULL. The heap records of threads, timers and
  pools come from the C library's `malloc()`, which must be thread-safe
  ([THREADS.md](THREADS.md#per-rtos)). More in [docs/cmsis.md](docs/cmsis.md#creating-objects).
- **ThreadX:** the `_create_heap` helpers take a byte pool you create
  (`tx_byte_pool_create()`). Creating works in `tx_application_define()` and in threads, never
  in an interrupt or a timer callback; `_delete_static` and `_delete_heap` work only in threads
  (in `tx_application_define()` they return false and free nothing, as long as ThreadX's error
  checking is on, which it is unless the build defines `TX_DISABLE_ERROR_CHECKING`). ThreadX
  refuses to create an object again in storage that is in use: the helper returns NULL. Every
  ThreadX helper is always declared, except the timer helpers in a build with `TX_NO_TIMER`
  ([TIME.md](TIME.md#threadx-without-a-timer-tx_no_timer)). A `_create_heap` helper that fails
  gives its memory back to the byte pool, with one exception: in `tx_application_define()`,
  where ThreadX refuses every delete, `rtosal_threadx_thread_create_heap()` and
  `rtosal_threadx_pool_create_heap()` keep the block when they fail after ThreadX has already
  made one of their objects in it (freeing it would corrupt ThreadX's lists); their
  `_create_static` leaves the storage holding those objects in the same case
  ([docs/threadx.md](docs/threadx.md#creating-objects)). **About `tx_`:** it is ThreadX's own
  prefix ("tx" for ThreadX), not OpenRTOSAL's. With the helpers and the `rtosal_threadx_*`
  types, your code creates the lock and the wake without any `tx_` call; only the byte pool and
  threads you create yourself still use ThreadX's own calls.
- **Zephyr:** the `_create_heap` helpers need Zephyr's heap: `K_HEAP_MEM_POOL_SIZE` above 0.
  That is the larger of `CONFIG_HEAP_MEM_POOL_SIZE` and the sizes subsystems ask for (with
  `CONFIG_KERNEL_MEM_POOL`), so a subsystem can bring the heap with `CONFIG_HEAP_MEM_POOL_SIZE`
  0. `RTOSAL_ZEPHYR_HAS_HEAP` is 1 when they exist. With `CONFIG_USERSPACE` they are for
  kernel-mode threads only. The mutex's, the wake's, event flags' and a pool's `_delete_static`
  have nothing to end (Zephyr keeps no list of them): they return true, and false only for
  NULL. Event flags need `CONFIG_EVENTS=y` and Zephyr 4.3 or later
  ([EVENT_FLAGS.md](EVENT_FLAGS.md#per-rtos)), timers `CONFIG_SYS_CLOCK_EXISTS`
  ([TIMERS.md](TIMERS.md#per-rtos)).
- **POSIX threads and Win32:** the `_create_heap` helpers use `malloc()`; the Win32 wake uses
  `CreateEventW()`. No setting removes any of their functions. Each timer owns a thread from its
  create to its delete, so a timer's create also gives NULL when the thread can't be made.

## What must come from the helpers

Some objects work only if OpenRTOSAL's helpers made them, because they are OpenRTOSAL's own
structures, or because the helper sets up something the other functions rely on:

- **POSIX threads and Win32:** the mutex (and the recursive mutex), the semaphore, the queue,
  event flags, the timer and the pool. They are OpenRTOSAL's own, and each starts with a value
  of its kind that the helpers set and the deletes clear, which every call checks first. So a
  raw `pthread_mutex_t` or `SRWLOCK` doesn't work as the lock ([MUTEXES.md](MUTEXES.md)).
- **POSIX threads:** also the wake, `rtosal_pthread_wake_t`: its helper sets its condition
  variable to the monotonic clock (on macOS, which can't, it waits relatively instead:
  [docs/posix.md](docs/posix.md#timeouts-and-the-clock)).
- **ThreadX:** the semaphore and the queue: their records also hold the maximum and the item
  size.
- **Every RTOS:** the threads, from the thread helpers: their records hold what the thread
  runs, and thread flags exist only in them ([EVENT_FLAGS.md](EVENT_FLAGS.md#thread-flags)).
  Also the timers, whose records hold the callback, its argument and the period, and the
  memory pools, whose records hold the bounds that `pool_free` checks.

Everything else works however it was made, so code that creates its objects with the RTOS's
own calls keeps working:

- **FreeRTOS:** a mutex from `xSemaphoreCreateMutexStatic()` or `xSemaphoreCreateMutex()`,
  the wake's task from `xTaskGetCurrentTaskHandle()`, and any semaphore, queue or event group
  handle.
- **CMSIS-RTOS2:** `osMutexNew()`, `osSemaphoreNew()`, `osMessageQueueNew()`,
  `osEventFlagsNew()`, and the wake's thread from `osThreadGetId()`.
- **ThreadX:** a mutex from `tx_mutex_create()`, the wake from `tx_semaphore_create()`
  (count 0), and event flags from `tx_event_flags_create()`.
- **Zephyr:** `k_mutex_init()`, the wake from `k_sem_init(sem, 0, 1)`, a semaphore from
  `k_sem_init()`, a queue from `k_msgq_init()`, and event flags from `k_event_init()`.
- **Win32:** the wake from `CreateEventW()`, as an auto-reset event.
- **POSIX threads:** nothing: the mutex, the semaphore, the queue, event flags and the wake must
  all come from the helpers.

## Three rules for every object

1. **Create it once.** Creating it again in storage that is in use silently resets it on
   FreeRTOS; ThreadX refuses, and the helper returns NULL. (A CMSIS thread on Zephyr's layer
   has a stricter rule: [THREADS.md](THREADS.md).)
2. **End it only when nothing uses it:** no task holds it or waits on it, no timer callback can
   still run ([TIMERS.md](TIMERS.md#ending-a-timer)), and every library has let go of it first
   (for the lock and the wake: `lib_set_lock(NULL, NULL)` and `lib_set_wake(NULL, NULL)`, in
   whatever form the library has). Some adapters refuse to end an object in use (the POSIX and
   Win32 ones return false while a thread holds or waits on it; ThreadX while a thread waits on
   event flags or a pool), but on most RTOSes ending it then is undefined.
3. **End it with its own pair:** `_delete_static` for `_create_static`, `_delete_heap` for
   `_create_heap`. A delete may return false for a while and need calling again: a FreeRTOS
   timer's, until the timer task has let go of it ([TIMERS.md](TIMERS.md#ending-a-timer)), and a
   thread's on multi-core FreeRTOS ([THREADS.md](THREADS.md)).

**CMSIS-FreeRTOS built with `heap_1`** (`USE_FreeRTOS_HEAP_1`) can't delete anything: its
`osMutexDelete()`, `osSemaphoreDelete()`, `osMessageQueueDelete()`, `osEventFlagsDelete()`,
`osTimerDelete()` and `osThreadTerminate()` always fail, so the CMSIS `_delete_static` and
`_delete_heap` of those objects return false there.

What a mutex does when its owner locks it again, or when another task unlocks it, and which
RTOS's mutexes have priority inheritance, is in [MUTEXES.md](MUTEXES.md).
