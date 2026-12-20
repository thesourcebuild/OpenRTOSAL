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

Either way, you hand it on the same way:

```c
owlink_set_lock(&wifi, rtosal_zephyr_lock, mutex);
```

This file covers the lock's mutex and the wake object. The other objects have the same
pairs, each in its own file: the recursive mutex in [MUTEXES.md](MUTEXES.md), semaphores in
[SEMAPHORES.md](SEMAPHORES.md), queues in [QUEUES.md](QUEUES.md) and threads in
[THREADS.md](THREADS.md). The rules at the end of this file hold for all of them.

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

## Handing them to a library

**Where the wait takes an object** (ThreadX, Zephyr, POSIX threads, Win32), check that the
wake isn't NULL before the loop. A wait on NULL returns at once, so the loop would spin:

```c
static rtosal_zephyr_wake_t s_wake;
rtosal_zephyr_wake_t *wake = rtosal_zephyr_wake_create_static(&s_wake);

if (wake != NULL)
{
  <library>_set_wake(rtosal_zephyr_wake, wake);
  for (;;)
  {
    if (rtosal_zephyr_wait(wake, owlink_poll(&wifi)))
    {
      owlink_wake(&wifi);
    }
  }
}
```

On FreeRTOS and CMSIS-RTOS2 a NULL from `_wake_self()` doesn't spin: the wait still sleeps
its full time, and the task is just never woken early.

**Hand the lock to the library from a running task.** Some libraries test the lock once
when you give it to them: OpenWiFiLink's `owlink_set_lock()` locks and unlocks it straight
away, so a NULL or broken mutex shows up at once instead of later. An RTOS only lets a
running task wait on a mutex, so make that call from the task that will use the library,
after the kernel has started. Creating the mutex can happen anywhere.

On ThreadX this matters most: the usual setup function, `tx_application_define()`, runs
before any thread exists, and there `tx_mutex_get()` with `TX_WAIT_FOREVER` fails
(`TX_WAIT_ERROR`). So the test lock fails, `owlink_set_lock()` returns false, and no lock is
set. Create the mutex there, and hand it over in the thread:

```c
static rtosal_threadx_mutex_t s_mutex_storage;
static rtosal_threadx_mutex_t *s_mutex;                  /* NULL if creating failed */

void tx_application_define(void *first_unused_memory)
{
  s_mutex = rtosal_threadx_mutex_create_static(&s_mutex_storage);  /* creating is fine here */
  tx_thread_create(&s_wifi_thread, "wifi", wifi_thread, 0, /* ... */);
}

static void wifi_thread(ULONG arg)                         /* a running thread */
{
  owlink_init(&wifi, &port, NULL, SSID, PASSWORD);
  owlink_set_lock(&wifi, rtosal_threadx_lock, s_mutex);    /* here, not above */
  /* ... the polling loop ... */
}
```

## Settings per RTOS

A helper your RTOS's configuration can't support isn't declared. Calling it is then an error
with GCC 14+, Clang 16+ and C++; elsewhere (older GCC or Clang, MSVC compiling C) a warning
("implicit declaration") and then a link error.

- **FreeRTOS:** the mutex helpers need `configUSE_MUTEXES 1`.
  `rtosal_freertos_mutex_create_static()` also needs `configSUPPORT_STATIC_ALLOCATION 1`, and
  `rtosal_freertos_mutex_create_heap()` needs `configSUPPORT_DYNAMIC_ALLOCATION 1`.
  `rtosal_freertos_wake_self()` needs `INCLUDE_xTaskGetCurrentTaskHandle 1` or
  `configUSE_MUTEXES 1`. It returns NULL before the scheduler has started, if FreeRTOS can
  tell (`INCLUDE_xTaskGetSchedulerState 1` or `configUSE_TIMERS 1`).
  `RTOSAL_FREERTOS_HAS_MUTEX_STATIC`, `RTOSAL_FREERTOS_HAS_MUTEX_HEAP` and
  `RTOSAL_FREERTOS_HAS_WAKE_SELF` are 1 for the helpers that exist.
- **CMSIS-RTOS2:** there is no storage type, because the size of a control block depends on
  the implementation underneath. Give a buffer (`cb_mem`) and its size in bytes (`cb_size`).
  A NULL `cb_mem` gives NULL (the layer would otherwise allocate silently). The size must
  fit the implementation, for every CMSIS object OpenRTOSAL creates:

  | Implementation | `cb_size` | Mutex | Semaphore | Queue | Thread |
  |---|---|---|---|---|---|
  | CMSIS-RTX | exactly | `osRtxMutexCbSize` | `osRtxSemaphoreCbSize` | `osRtxMessageQueueCbSize` | `osRtxThreadCbSize` |
  | CMSIS-FreeRTOS | at least | `sizeof(StaticSemaphore_t)` | `sizeof(StaticSemaphore_t)` | `sizeof(StaticQueue_t)` | `sizeof(StaticTask_t)` |
  | Zephyr's layer | at least | `sizeof(struct cmsis_rtos_mutex_cb)` | `sizeof(struct cmsis_rtos_semaphore_cb)` | `sizeof(struct cmsis_rtos_msgq_cb)` | `sizeof(struct cmsis_rtos_thread_cb)` |

  A recursive mutex is a mutex here. RTX's sizes come from CMSIS-RTX's `rtx_os.h`; Zephyr's
  types from `<zephyr/portability/cmsis_types.h>`. Declare `cb_mem` with the
  implementation's own type where it has one (RTX: `osRtxMutex_t`, ...; Zephyr:
  `struct cmsis_rtos_mutex_cb`, ...), otherwise as an array of `rtosal_cmsis_cb_word_t`,
  which is aligned for any object:

  ```c
  static osRtxMutex_t s_mutex_cb;               /* RTX; Zephyr: struct cmsis_rtos_mutex_cb */
  osMutexId_t m = rtosal_cmsis_mutex_create_static(&s_mutex_cb, sizeof(s_mutex_cb));
  ```

  RTX 5.9.1 checks `cb_mem` only for NULL, so a misaligned control block faults later
  instead of being refused. With RTX's `OS_OBJ_PTR_CHECK` control blocks must lie in RTX's
  own memory sections, so every `_create_static` helper gives NULL there. On CMSIS-FreeRTOS
  the `_create_static` helpers need `configSUPPORT_STATIC_ALLOCATION 1` and the
  `_create_heap` helpers `configSUPPORT_DYNAMIC_ALLOCATION 1` (otherwise they give NULL). On
  Zephyr's layer the heap mutexes come from a pool of `CONFIG_CMSIS_V2_MUTEX_MAX_COUNT` (5
  by default); when it is used up, a create waits up to 100 ms and then gives NULL.
- **ThreadX:** the `_create_heap` helpers take a byte pool you create
  (`tx_byte_pool_create()`). Creating works in `tx_application_define()` and in threads;
  `_delete_static` and `_delete_heap` work only in threads (in `tx_application_define()` they
  return false and free nothing, as long as ThreadX's error checking is on, which it is
  unless the build defines `TX_DISABLE_ERROR_CHECKING`). ThreadX refuses to create an object
  again in storage that is in use: the helper returns NULL. Every ThreadX helper is always
  declared. **About `tx_`:** it is ThreadX's own prefix ("tx" for ThreadX), not
  OpenRTOSAL's. With the helpers and the `rtosal_threadx_*` types, your code creates the lock
  and the wake without any `tx_` call; only the byte pool and threads you create yourself
  still use ThreadX's own calls.
- **Zephyr:** the `_create_heap` helpers need Zephyr's heap: `K_HEAP_MEM_POOL_SIZE` above 0
  (set by `CONFIG_HEAP_MEM_POOL_SIZE`, plus what subsystems add, with
  `CONFIG_KERNEL_MEM_POOL`). `RTOSAL_ZEPHYR_HAS_HEAP` is 1 when they exist. With
  `CONFIG_USERSPACE` they are for kernel-mode threads only. The mutex's and the wake's
  `_delete_static` have nothing to end (Zephyr keeps no list of them): they return true, and
  false only for NULL.
- **POSIX threads and Win32:** the `_create_heap` helpers use `malloc()`; the Win32 wake uses
  `CreateEventW()`. No setting removes any of their functions.

## What must come from the helpers

Some objects work only if OpenRTOSAL's helpers made them, because they are OpenRTOSAL's own
structures, or because the helper sets up something the other functions rely on:

- **POSIX threads and Win32:** the mutex (and the recursive mutex), the semaphore and the
  queue. They are OpenRTOSAL's own. Since 0.3.0 a raw `pthread_mutex_t` or `SRWLOCK` doesn't
  work as the lock ([MUTEXES.md](MUTEXES.md)).
- **POSIX threads:** also the wake, `rtosal_pthread_wake_t`: its helper sets its condition
  variable to the monotonic clock.
- **ThreadX:** the semaphore and the queue: their records also hold the maximum and the item
  size.
- **Every RTOS:** the threads, from the thread helpers: their records hold what the thread
  runs.

Everything else works however it was made, so code that creates its objects with the RTOS's
own calls keeps working:

- **FreeRTOS:** a mutex from `xSemaphoreCreateMutexStatic()` or `xSemaphoreCreateMutex()`,
  the wake's task from `xTaskGetCurrentTaskHandle()`, and any semaphore or queue handle.
- **CMSIS-RTOS2:** `osMutexNew()`, `osSemaphoreNew()`, `osMessageQueueNew()`, and the wake's
  thread from `osThreadGetId()`.
- **ThreadX:** a mutex from `tx_mutex_create()`, and the wake from `tx_semaphore_create()`
  (count 0).
- **Zephyr:** `k_mutex_init()`, the wake from `k_sem_init(sem, 0, 1)`, a semaphore from
  `k_sem_init()`, and a queue from `k_msgq_init()`.
- **Win32:** the wake from `CreateEventW()`, as an auto-reset event.
- **POSIX threads:** nothing: the mutex, the semaphore, the queue and the wake must all come
  from the helpers.

## Three rules for every object

1. **Create it once.** Creating it again in storage that is in use silently resets it on
   FreeRTOS; ThreadX refuses, and the helper returns NULL. (A CMSIS thread on Zephyr's layer
   has a stricter rule: [THREADS.md](THREADS.md).)
2. **End it only when nothing uses it:** no task holds it or waits on it, and every library
   has let go of it first (for the lock and the wake with OpenWiFiLink:
   `owlink_set_lock(&wifi, NULL, NULL)` and the port's `set_wake(NULL, NULL)`). Some
   adapters refuse to end an object in use (the POSIX and Win32 ones return false while a
   thread holds or waits on it), but on most RTOSes ending it then is undefined.
3. **End it with its own pair:** `_delete_static` for `_create_static`, `_delete_heap` for
   `_create_heap`.

**CMSIS-FreeRTOS built with `heap_1`** (`USE_FreeRTOS_HEAP_1`) can't delete anything: its
`osMutexDelete()`, `osSemaphoreDelete()`, `osMessageQueueDelete()` and `osThreadTerminate()`
always fail, so every CMSIS `_delete_static` and `_delete_heap` returns false there.

What a mutex does when its owner locks it again, or when another task unlocks it, and which
RTOS's mutexes have priority inheritance, is in [MUTEXES.md](MUTEXES.md).
