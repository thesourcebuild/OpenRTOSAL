# CMSIS-RTOS2

The CMSIS-RTOS2 adapter, `rtosal_cmsis.h`, runs on any implementation of `cmsis_os2.h`:
CMSIS-RTX (RTX5), CMSIS-FreeRTOS, Zephyr's CMSIS layer, or another layer. The lock is a CMSIS
mutex, the wake is a thread flag, and the wait is `osThreadFlagsWait()`. Beside them it gives
mutexes, recursive mutexes, semaphores, queues with a queue wake, threads, time, event flags,
thread flags, software timers and fixed-block memory pools, each a thin layer over the CMSIS
calls, with helpers that create them. This page has what is specific to CMSIS and to each
layer; the rules every RTOS shares are in the topic docs. Back to the [README](../README.md).

Three names for the layers recur below. **RTX** is CMSIS-RTX built with `RTOSAL_CMSIS_RTX`.
**Zephyr's layer** is any build where `__ZEPHYR__` is defined. **Generic** is every other
build: CMSIS-FreeRTOS, another layer, or RTX without `RTOSAL_CMSIS_RTX`.

## Setup

**Build.** With CMake, link `rtosal_cmsis` (alias `OpenRTOSAL::cmsis`). Elsewhere, add
`src/rtosal_cmsis.c` and `src/` to the build. The header includes `cmsis_os2.h`; with
`RTOSAL_CMSIS_RTX` also `rtx_os.h`; under `__ZEPHYR__` also `<zephyr/version.h>` and
`<zephyr/portability/cmsis_types.h>`. Zephyr gives `cmsis_os2.h` only to its own library, so
an application on Zephyr's layer adds:

```cmake
target_include_directories(app PRIVATE ${ZEPHYR_BASE}/include/zephyr/portability)
```

**Build-wide definitions.** These decide which functions exist and the layout of the storage
types. Define them for the whole build (every file that includes the header, and
`rtosal_cmsis.c`), never for one file.

| Definition | What it does |
|---|---|
| `RTOSAL_CMSIS_RTX` | Define it on CMSIS-RTX. The static thread, timer and pool storage then use RTX's control-block types; queue sizes are checked against RTX's own layout (`osRtxMessageQueueMemSize()`); a timer's state is read with `osTimerIsRunning()`; event flags have 31 bits; and the adapter skips its owner check before a mutex unlock (RTX refuses another thread's unlock itself). |
| `RTOSAL_CMSIS_NO_THREADS` | No thread functions, no thread types, no thread flags, all but `rtosal_cmsis_thread_create_detached` (which needs only `osThreadNew()`). Required on CMSIS-FreeRTOS built with `configUSE_OS2_THREAD_SUSPEND_RESUME 0`. |
| `RTOSAL_CMSIS_NO_TIMERS` | No timer functions or types, and no `osTimer*` call. Required where the layer has no timers (CMSIS-FreeRTOS without `configUSE_OS2_TIMER`). |
| `RTOSAL_CMSIS_NO_EVENT_FLAGS` | No event-flag functions, and no `osEventFlags*` call. Required where the layer has no event flags (CMSIS-FreeRTOS built without `event_groups.c`). |
| `RTOSAL_CMSIS_THREAD_CB_SIZE` and `RTOSAL_CMSIS_SEMAPHORE_CB_SIZE` | Generic layers: the control blocks of a static thread and of its done semaphore, in bytes. Define both or neither (one alone is an `#error`). |
| `RTOSAL_CMSIS_TIMER_CB_SIZE` | Generic layers: a timer's control block, in bytes. |
| `RTOSAL_CMSIS_POOL_CB_SIZE` | Generic layers: a memory pool's control block, in bytes. |
| `RTOSAL_CMSIS_WAKE_FLAG` | The thread flag the wake sets, `0x1` unless defined. It must be one bit from `0x1` to `0x40000000` (anything else is an `#error`). It belongs to the wake: it isn't a usable thread flag. |
| `RTOSAL_CMSIS_EVENT_FLAGS_BITS` | The usable event-flag bits: `0x7FFFFFFF` on RTX and Zephyr's layer, `0x00FFFFFF` (CMSIS-FreeRTOS's 24 bits) elsewhere. Define it for a generic layer with other limits. |

Without a `_CB_SIZE` definition, the static functions of that object and its storage type
aren't declared. The sizes are passed to the layer exactly, as RTX wants; the storage types
round them up to whole `rtosal_cmsis_cb_word_t`. [Creating objects](#creating-objects) lists
the sizes.

**What each layer needs.**

- **CMSIS-RTX:** define `RTOSAL_CMSIS_RTX`. Heap threads, timers and pools take OpenRTOSAL's
  record from the C library's `malloc()`, which must be thread-safe: RTX makes the C library
  thread-safe only with Arm Compiler 6, and GCC with newlib needs CMSIS-Compiler's OS
  interface. Threads nobody joins and `rtosal_cmsis_calloc` don't use `malloc()`.
- **CMSIS-FreeRTOS:**
  - `configUSE_OS2_THREAD_FLAGS 1` (its default) for the wake and the thread flags.
  - `configSUPPORT_STATIC_ALLOCATION 1` for the `_create_static` helpers and
    `configSUPPORT_DYNAMIC_ALLOCATION 1` for the `_create_heap` helpers; without them those
    helpers give NULL.
  - `configUSE_RECURSIVE_MUTEXES 1` for the recursive mutexes (else NULL).
  - `configUSE_OS2_THREAD_SUSPEND_RESUME 1` for threads, else `RTOSAL_CMSIS_NO_THREADS`.
  - `configUSE_OS2_TIMER 1` for timers, else `RTOSAL_CMSIS_NO_TIMERS`.
  - Event groups (`event_groups.c`) for event flags, else `RTOSAL_CMSIS_NO_EVENT_FLAGS`; and
    `configUSE_OS2_EVENTFLAGS_FROM_ISR 1`, with timers and `INCLUDE_xTimerPendFunctionCall 1`,
    for `rtosal_cmsis_event_flags_set_from_isr`.
  - A 32-bit `TickType_t` (as on Cortex-M), for the time and the timers.
  - With newlib, a thread-safe `malloc()` (CMSIS-Compiler's OS interface).
  - Built with `heap_1` (`USE_FreeRTOS_HEAP_1`), the deletes of threads, mutexes,
    semaphores, queues, event flags and timers always fail: every such `_delete_*` returns
    false, static ones included.
- **Zephyr's layer:** `CONFIG_CMSIS_RTOS_V2=y`.
  - Thread flags need Zephyr 4.2 or later.
  - Timers need Zephyr 4.5.1 or later with `CONFIG_SMP`; on one CPU any version.
  - Memory pools need Zephyr's system heap: `K_HEAP_MEM_POOL_SIZE` above 0
    (`CONFIG_HEAP_MEM_POOL_SIZE`, or what a subsystem adds with `HEAP_MEM_POOL_ADD_SIZE_*`).
    The layer's `osMemoryPoolNew()` calls `k_calloc()`, which exists only with that heap, so
    without it the pool functions aren't declared, and neither are calloc and free.
  - Threads nobody joins with the layer's default stack need
    `CONFIG_CMSIS_V2_THREAD_DYNAMIC_MAX_COUNT` above 0 (0 by default): else they give `false`.
  - Heap threads, timers and pools take OpenRTOSAL's record from `malloc()`. With Zephyr's
    common C library (minimal libc, picolibc) that needs `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE`
    above 0; it is 0 by default with `CONFIG_MINIMAL_LIBC`, and those helpers then always give
    NULL. Newlib and the host C library on `native_sim` have their own `malloc()`.
  - Each object's own Kconfig limits are in its section below.
- **Another layer:** it must provide `osKernelGetState()` and a 32-bit tick count
  (`osKernelGetTickCount()`) for the time and the timers. Define the `_CB_SIZE` values for the
  static threads, timers and pools you use, and `RTOSAL_CMSIS_EVENT_FLAGS_BITS` if its event
  flags don't have 24 bits.

## What's available

Every gate macro is defined, as 0 or 1. A function whose gate is 0 isn't declared, and
neither are its types.

| Gate | 1 when |
|---|---|
| `RTOSAL_CMSIS_HAS_THREAD` | `RTOSAL_CMSIS_NO_THREADS` isn't defined |
| `RTOSAL_CMSIS_HAS_THREAD_HEAP`, `RTOSAL_CMSIS_HAS_THREAD_SELF`, `RTOSAL_CMSIS_HAS_THREAD_PRIORITY` | as `RTOSAL_CMSIS_HAS_THREAD` |
| `RTOSAL_CMSIS_HAS_THREAD_STATIC` | `RTOSAL_CMSIS_HAS_THREAD`, on Zephyr's layer, on RTX, or with both `RTOSAL_CMSIS_THREAD_CB_SIZE` and `RTOSAL_CMSIS_SEMAPHORE_CB_SIZE` |
| `RTOSAL_CMSIS_HAS_TIME_MS`, `RTOSAL_CMSIS_HAS_TIME_MS_FROM_ISR` | always |
| `RTOSAL_CMSIS_HAS_TIME_MS64` | on Zephyr's layer |
| `RTOSAL_CMSIS_HAS_EVENT_FLAGS`, `RTOSAL_CMSIS_HAS_EVENT_FLAGS_STATIC`, `RTOSAL_CMSIS_HAS_EVENT_FLAGS_HEAP`, `RTOSAL_CMSIS_HAS_EVENT_FLAGS_FROM_ISR` | `RTOSAL_CMSIS_NO_EVENT_FLAGS` isn't defined |
| `RTOSAL_CMSIS_HAS_TIMER`, `RTOSAL_CMSIS_HAS_TIMER_HEAP` | `RTOSAL_CMSIS_NO_TIMERS` isn't defined, except on Zephyr's layer with `CONFIG_SMP` before Zephyr 4.5.1 |
| `RTOSAL_CMSIS_HAS_TIMER_STATIC` | `RTOSAL_CMSIS_HAS_TIMER`, on Zephyr's layer, on RTX, or with `RTOSAL_CMSIS_TIMER_CB_SIZE` |
| `RTOSAL_CMSIS_HAS_THREAD_FLAGS`, `RTOSAL_CMSIS_HAS_THREAD_FLAGS_SELF`, `RTOSAL_CMSIS_HAS_THREAD_FLAGS_FROM_ISR` | `RTOSAL_CMSIS_HAS_THREAD`, and on Zephyr's layer Zephyr 4.2 or later |
| `RTOSAL_CMSIS_HAS_POOL`, `RTOSAL_CMSIS_HAS_POOL_HEAP`, `RTOSAL_CMSIS_HAS_POOL_FROM_ISR` | always, except on Zephyr's layer without a system heap (`K_HEAP_MEM_POOL_SIZE` not defined, or 0) |
| `RTOSAL_CMSIS_HAS_POOL_STATIC` | `RTOSAL_CMSIS_HAS_POOL`, on Zephyr's layer, on RTX, or with `RTOSAL_CMSIS_POOL_CB_SIZE` |
| `RTOSAL_CMSIS_HAS_THREAD_DETACHED` | always, also with `RTOSAL_CMSIS_NO_THREADS` |
| `RTOSAL_CMSIS_HAS_CALLOC` | as `RTOSAL_CMSIS_HAS_POOL` |
| `RTOSAL_CMSIS_HAS_SLEEP`, `RTOSAL_CMSIS_HAS_SCHEDULER` | always |

The usable bits: `RTOSAL_CMSIS_EVENT_FLAGS_BITS` (see [Setup](#setup)) and
`RTOSAL_CMSIS_THREAD_FLAGS_BITS`, bits 0 to 30 except `RTOSAL_CMSIS_WAKE_FLAG`
(`0x7FFFFFFE` by default).

**Declared, but refused at run time.** The lock, the wake, the wait,
`rtosal_cmsis_wake_self()` and every mutex, recursive-mutex, semaphore and queue function
have no gate at all. These declared functions fail (NULL or false) where the layer's
configuration can't support them, instead of being left out:

- RTX with `OS_OBJ_PTR_CHECK`: every `_create_static` helper gives NULL (control blocks must
  lie in RTX's own sections).
- CMSIS-FreeRTOS: the `_create_static` helpers without `configSUPPORT_STATIC_ALLOCATION 1`,
  the `_create_heap` helpers without `configSUPPORT_DYNAMIC_ALLOCATION 1`, and the recursive
  mutexes without `configUSE_RECURSIVE_MUTEXES 1` give NULL; with `heap_1` the deletes return
  false; without `configUSE_OS2_EVENTFLAGS_FROM_ISR 1`,
  `rtosal_cmsis_event_flags_set_from_isr` returns false.
- Zephyr's layer: `rtosal_cmsis_queue_create_heap` gives NULL above
  `CONFIG_CMSIS_V2_MSGQ_MAX_DYNAMIC_SIZE` (0 by default), and
  `rtosal_cmsis_thread_create_heap` until `CONFIG_CMSIS_V2_THREAD_DYNAMIC_MAX_COUNT` is
  raised (0 by default). A heap create whose slab is full gives NULL after 100 ms
  ([Creating objects](#creating-objects)).

## Where each function may be called

| Functions | Threads | Interrupts | Timer callback |
|---|---|---|---|
| `rtosal_cmsis_wake`, `rtosal_cmsis_queue_wake`, `rtosal_cmsis_time_ms`, `rtosal_cmsis_time_ms64` | yes | yes | yes |
| Every `_from_isr` function | yes | yes | yes |
| Every `_create_static` and `_create_heap` helper, `rtosal_cmsis_thread_create_detached`, `rtosal_cmsis_calloc`, `rtosal_cmsis_free` | yes | no | no |
| `rtosal_cmsis_sleep_ms` | yes | no | no |
| `rtosal_cmsis_scheduler_running`, `rtosal_cmsis_scheduler_init`, `rtosal_cmsis_scheduler_start` | start-up code ([below](#calloc-free-sleep-and-the-kernels-start)) | no | no |
| `rtosal_cmsis_wait`, `rtosal_cmsis_wake_self` | the thread that waits | no | no |
| `rtosal_cmsis_thread_delete_static`, `rtosal_cmsis_thread_delete_heap` | another thread | no | no |
| `rtosal_cmsis_thread_flags_wait`, `rtosal_cmsis_thread_flags_clear`, `rtosal_cmsis_thread_flags_get` | a thread OpenRTOSAL created | no | no |
| The timer functions (start, stop, set_period, is_active, delete) | yes | no | never |
| Everything else (the lock, the locks, takes, sends, receives, counts, gets, deletes, the other thread functions) | yes | no | RTX and CMSIS-FreeRTOS, if it doesn't wait (`RTOSAL_NO_WAIT`) |

**Start-up code** is the time after `osKernelInitialize()` (`rtosal_cmsis_scheduler_init()`)
and before `osKernelStart()` (`rtosal_cmsis_scheduler_start()`), where nothing else runs.
There the creates may run, detached threads and `rtosal_cmsis_calloc` included, and so may
`rtosal_cmsis_thread_suspend` and `rtosal_cmsis_thread_resume`; the other thread functions
refuse until the kernel runs ([Threads](#threads)). Zephyr's kernel runs before `main()`, so
on Zephyr's layer there is no start-up phase: `main()` is a thread.

Where a timer's callback runs depends on the layer:

| Layer | The callback runs in | It may call |
|---|---|---|
| RTX | RTX's timer thread | everything an interrupt may call, and the thread functions that don't wait (`RTOSAL_NO_WAIT`); a wait would hold up every other timer |
| CMSIS-FreeRTOS | the timer service (daemon) task | the same; FreeRTOS doesn't let that task block |
| Zephyr's layer | an interrupt (the `k_timer` expiry) | only what an interrupt may call: the wakes, the time, the `_from_isr` functions |

Code meant for every layer calls only the interrupt column from a callback. On CMSIS each
`_from_isr` function makes the same CMSIS call as its plain form (the layer tells the context
itself), so it also works in a thread and in a callback that runs in one.

## Timeouts

The calls that wait take milliseconds: the locks, `rtosal_cmsis_semaphore_take`,
`rtosal_cmsis_queue_send`, `rtosal_cmsis_queue_receive`, `rtosal_cmsis_event_flags_wait`,
`rtosal_cmsis_thread_flags_wait` and `rtosal_cmsis_pool_alloc`. `rtosal_cmsis_thread_join`
always waits forever, by the same rule.

- `RTOSAL_NO_WAIT` doesn't wait.
- Any other finite value is rounded up to kernel ticks (`osKernelGetTickFreq()`), at least
  one, and capped at the longest finite wait ([Limits](#limits)). Such a wait may end early
  (false) when its thread is suspended or resumed.
- `RTOSAL_WAIT_FOREVER` waits with `osWaitForever`. On RTX and CMSIS-FreeRTOS, suspending or
  resuming a blocked thread ends its wait early with `osErrorTimeout`; the adapter then waits
  again, while the kernel is running. Each retry blocks, so nothing spins. If the wait times
  out while the kernel isn't running, it isn't retried: false. (RTX can't block before
  `osKernelStart()` or with the kernel locked, and returns at once; a wait that can succeed
  at once still succeeds.) `rtosal_cmsis_pool_alloc` is the exception: it makes one call
  even for forever ([Memory pools](#memory-pools)).
- On CMSIS-FreeRTOS no call with a timeout may wait while the kernel is locked, and no thread
  may suspend itself then: FreeRTOS asserts.

`rtosal_cmsis_wait` has rules of its own: 0 still sleeps a tick (on Zephyr's layer at least a
millisecond), so a poll loop never spins, and there is no forever: `0xFFFFFFFF` is a long
finite wait. So `rtosal_cmsis_wait(lib_poll())` sleeps a tick when the poll returns 0, while
`rtosal_cmsis_queue_receive(q, &m, lib_poll())` then doesn't block at all.

**The kernel's state.** The forever waits, the thread functions and the thread flags ask
`osKernelGetState()`. RTX and CMSIS-FreeRTOS have it; another layer must provide it. Zephyr's
layer has no kernel state; its kernel runs before `main()`, so the adapter treats it as
always running.

**Zephyr's 32-bit timeouts.** With `CONFIG_TIMEOUT_64BIT=n`, Zephyr adds a timeout's ticks to
its clock in 32 bits and keeps a signed difference: a long timeout can wrap negative, and on
Zephyr 4.5.1 it then never expires and stalls every later timeout (on some other versions it
ends at once instead). So on
Zephyr's layer with 32-bit timeouts the adapter caps every finite wait at `INT32_MAX / 2`
ticks and refuses a timer period above it. At 100 Hz no millisecond value reaches that cap;
at 10 kHz one of about 29.8 hours does. With 64-bit timeouts (Zephyr's default) the cap is
the usual `osWaitForever - 1` ticks.

Shared rules: [TIME.md](../TIME.md).

## The lock, the wake and the wait

- **The lock**, `rtosal_cmsis_lock(mutex, take)`, takes an `osMutexId_t`: any CMSIS mutex,
  from the helpers or from `osMutexNew()`. A library that tests the lock when it is given one
  should get it from a thread, with the kernel running.
- **The wake**, `rtosal_cmsis_wake(thread)`, sets `RTOSAL_CMSIS_WAKE_FLAG` on the waiting
  thread's `osThreadId_t` (`osThreadFlagsSet()`). CMSIS allows that call in an interrupt, so
  the one wake serves threads, interrupts and timer callbacks. A NULL thread does nothing.
- **The wait**, `rtosal_cmsis_wait(ms)`, takes no object: it waits on the calling thread's
  own flags for `RTOSAL_CMSIS_WAKE_FLAG`, and clears only that flag. It is true when woken,
  false when the time ran out. Wakes don't pile up: several before a wait give one `true`.
- **The wake's object**, `rtosal_cmsis_wake_self()`, is `osThreadGetId()`: call it in the
  thread that waits. NULL means no early wake: the wait still sleeps its full time. On
  Zephyr's layer `osThreadGetId()` is NULL in a thread the layer didn't create, `main()` for
  one, so run the waiting loop in a CMSIS thread there.
- **Zephyr's layer** floors a thread-flag wait's timeout to whole milliseconds, and returns
  at once below one. The adapter rounds the wait up to whole milliseconds there: at 10 kHz,
  `rtosal_cmsis_wait(0)` sleeps 1 ms (10 ticks).
- The wake and [thread flags](#thread-flags) share the thread's flags; the wake's bit is
  reserved for it.

```c
/* In the thread that waits, once the kernel runs. */
osThreadId_t self = rtosal_cmsis_wake_self();

lib_set_lock(rtosal_cmsis_lock, rtosal_cmsis_mutex_create_heap());
if (self != NULL)                          /* NULL: no early wake, only the time */
{
  lib_set_wake(rtosal_cmsis_wake, self);
}
for (;;)
{
  (void)rtosal_cmsis_wait(lib_poll());     /* until woken, or until the poll's time */
}
```

Shared rules: README's [The three functions](../README.md#the-three-functions) and
[CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

## Creating objects

- **`_create_static`** puts the layer's control block in memory you give. Mutexes, recursive
  mutexes, semaphores, queues and event flags take it as `cb_mem` and `cb_size` (bytes);
  threads, timers and pools take OpenRTOSAL's storage types (`rtosal_cmsis_thread_storage_t`,
  `rtosal_cmsis_timer_storage_t`, `rtosal_cmsis_pool_storage_t`), which hold OpenRTOSAL's
  record and the control block. A NULL `cb_mem` gives NULL: the layer would otherwise
  allocate silently.
- **`_create_heap`** takes the control block from the layer's own memory (RTX's memory,
  FreeRTOS's heap, Zephyr's slabs and heap). Threads, timers and pools also
  take OpenRTOSAL's record (and a pool its blocks) from the C library's `malloc()`, which
  must be thread-safe ([Setup](#setup)).
- Each create gives NULL on any failure. A delete is true when the layer's delete returns
  `osOK`.
- The mutex, semaphore, queue and event-flag functions take the layer's ids, so objects made
  with `osMutexNew()`, `osSemaphoreNew()`, `osMessageQueueNew()` or `osEventFlagsNew()` work
  with them too. Threads, timers and pools must come from the helpers: their handles are
  OpenRTOSAL's records.

**Control-block sizes.** `cb_size`, and the `_CB_SIZE` definitions on generic layers, must
fit the implementation:

| Object | CMSIS-RTX (exactly) | CMSIS-FreeRTOS (at least) | Zephyr's layer (at least) |
|---|---|---|---|
| Mutex, recursive mutex | `osRtxMutexCbSize` | `sizeof(StaticSemaphore_t)` | `sizeof(struct cmsis_rtos_mutex_cb)` |
| Semaphore | `osRtxSemaphoreCbSize` | `sizeof(StaticSemaphore_t)` | `sizeof(struct cmsis_rtos_semaphore_cb)` |
| Queue | `osRtxMessageQueueCbSize` | `sizeof(StaticQueue_t)` | `sizeof(struct cmsis_rtos_msgq_cb)` |
| Thread | `osRtxThreadCbSize` | `sizeof(StaticTask_t)` | `sizeof(struct cmsis_rtos_thread_cb)` |
| Event flags | `osRtxEventFlagsCbSize` | `sizeof(StaticEventGroup_t)` | `sizeof(struct cmsis_rtos_event_cb)` |
| Timer | `osRtxTimerCbSize` | `sizeof(StaticTimer_t) + 2 * sizeof(void *)` | `sizeof(struct cmsis_rtos_timer_cb)` |
| Memory pool | `osRtxMemoryPoolCbSize` | `sizeof(StaticMemPool_t)` | `sizeof(struct cmsis_rtos_mempool_cb)` |

RTX's sizes come from CMSIS-RTX's `rtx_os.h`; Zephyr's types from
`<zephyr/portability/cmsis_types.h>`. A static thread on a generic layer needs two sizes:
`RTOSAL_CMSIS_THREAD_CB_SIZE` (the thread) and `RTOSAL_CMSIS_SEMAPHORE_CB_SIZE` (its done
semaphore). CMSIS-FreeRTOS's timer needs the two extra pointers to keep its callback record
inside the control block; with `sizeof(StaticTimer_t)` alone it would allocate that record.
Measured sizes, in bytes (they depend on the build):

| Build | Timer | Event flags | Memory pool |
|---|---|---|---|
| CMSIS-RTX 5.9.1, Cortex-M4 | 32 | 16 | 36 |
| CMSIS-FreeRTOS 11.3.0, Cortex-M4F, its default `FreeRTOSConfig.h` | 52 | 32 | 116 |
| Zephyr 4.5.1's layer, `native_sim/64` | 128 | 40 | 80 |

Declare `cb_mem` with the implementation's own type where it has one (RTX: `osRtxMutex_t`,
...; Zephyr: `struct cmsis_rtos_mutex_cb`, ...), otherwise as an array of
`rtosal_cmsis_cb_word_t`, which is aligned for any object:

```c
static osRtxMutex_t s_mutex_cb;               /* RTX; Zephyr: struct cmsis_rtos_mutex_cb */
osMutexId_t m = rtosal_cmsis_mutex_create_static(&s_mutex_cb, sizeof(s_mutex_cb));
```

Per layer:

- **RTX 5.9.1** checks `cb_mem` only for NULL, so a misaligned control block faults later
  instead of being refused. With RTX's `OS_OBJ_PTR_CHECK` control blocks must lie in RTX's
  own memory sections, so every `_create_static` helper gives NULL there (threads, timers
  and pools included).
- **CMSIS-FreeRTOS:** the allocation switches and `heap_1` are in [Setup](#setup).
- **Zephyr's layer:** heap objects' control blocks come from fixed slabs. When a slab is used
  up, a create waits up to 100 ms, then gives NULL.

  | Heap object | Kconfig | Default |
  |---|---|---|
  | Mutex, recursive mutex | `CONFIG_CMSIS_V2_MUTEX_MAX_COUNT` | 5 |
  | Semaphore, and each heap thread's done semaphore | `CONFIG_CMSIS_V2_SEMAPHORE_MAX_COUNT` | 5 |
  | Queue | `CONFIG_CMSIS_V2_MSGQ_MAX_COUNT` | 5 |
  | Event flags | `CONFIG_CMSIS_V2_EVT_FLAGS_MAX_COUNT` | 5 |
  | Timer | `CONFIG_CMSIS_V2_TIMER_MAX_COUNT` | 5 |
  | Memory pool | `CONFIG_CMSIS_V2_MEM_SLAB_MAX_COUNT` | 5 |
  | Thread | `CONFIG_CMSIS_V2_THREAD_MAX_COUNT`, never returned ([Threads](#threads)) | 15 |

Shared rules: [CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

## Mutexes

- Both creators ask for priority inheritance (`osMutexPrioInherit`); the recursive ones add
  `osMutexRecursive`. CMSIS-FreeRTOS needs `configUSE_RECURSIVE_MUTEXES 1` for them.
- Lock is `osMutexAcquire()`, and unlock is `osMutexRelease()`.
- A recursive mutex nests up to `osRtxMutexLockLimit` (255) deep on RTX; elsewhere as the
  layer allows.
- **A plain mutex locked again by its owner:** RTX and CMSIS-FreeRTOS wait until the timeout
  (`RTOSAL_NO_WAIT`: false at once; a forever lock deadlocks). Zephyr's layer allows it,
  because it ignores the recursive flag: a `k_mutex` always nests.
- **An unlock by a thread that doesn't hold the mutex** returns false. RTX
  (`osErrorResource`) and Zephyr's layer (`-EPERM`) refuse it themselves; Zephyr's check is a
  runtime check (`CHECKIF`): an assert with `CONFIG_ASSERT_ON_ERRORS`, skipped with
  `CONFIG_NO_RUNTIME_CHECKS`. On generic layers CMSIS-FreeRTOS would assert, so the adapter
  first asks `osMutexGetOwner()` and returns false when another thread holds it: two calls
  per unlock. That check is never compiled under `RTOSAL_CMSIS_RTX` or `__ZEPHYR__`.
- Unlocking a mutex nobody holds returns false.

Shared rules: [MUTEXES.md](../MUTEXES.md).

## Semaphores

- Create is `osSemaphoreNew(max, initial, attr)`, and take is `osSemaphoreAcquire()`.
- Give is `osSemaphoreRelease()`: false at the maximum (`osErrorResource`).
  `rtosal_cmsis_semaphore_give_from_isr` is the same call, which CMSIS allows in an
  interrupt.
- The count is `osSemaphoreGetCount()`.
- RTX allows a maximum of at most `osRtxSemaphoreTokenLimit` (65535).
- Zephyr's layer checks "at the maximum" and then gives, in two steps, without a lock.
- Zephyr's layer: heap semaphores share their slab with heap threads' done semaphores
  ([Creating objects](#creating-objects)).

Shared rules: [SEMAPHORES.md](../SEMAPHORES.md).

## Queues

- Items are copied in and out by value, first in first out (put with priority 0). CMSIS has
  no peek, so the adapter has no peek function.
- `rtosal_cmsis_queue_create_static` gives NULL for a NULL `cb_mem` or `mq_mem`, a size 0,
  or unless `item_size * length`, computed in 64 bits, is at most `mq_size`. The layers
  check a 32-bit product that can wrap, so the adapter checks first. Under
  `RTOSAL_CMSIS_RTX`, `osRtxMessageQueueMemSize(length, item_size)` must also be at most
  `mq_size`: RTX has its own layout, so give it that much. RTX 5.9.1 refuses an `mq_mem`
  that isn't 4-byte aligned.
- `rtosal_cmsis_queue_create_heap` calls `osMessageQueueNew(length, item_size, NULL)` (a
  NULL attribute block is the only heap form every layer accepts). It gives NULL unless
  `item_size * length` fits in `uint32_t`, and under `RTOSAL_CMSIS_RTX` RTX's rounded size
  too. On Zephyr's layer the items come from Zephyr's heap and must also fit
  `CONFIG_CMSIS_V2_MSGQ_MAX_DYNAMIC_SIZE`, which is 0 by default: heap queues are NULL until
  you raise it. The adapter checks first, because the layer would assert.
- `rtosal_cmsis_queue_send_from_isr` and the queue wake are `osMessageQueuePut()` with
  timeout 0, which CMSIS allows in an interrupt.
- The queue wake takes an `rtosal_cmsis_queue_wake_t`. Its `queue` is an `osMessageQueueId_t`,
  and its `item` a `const void *`.
- Receive is `osMessageQueueGet()`. The count is `osMessageQueueGetCount()`, reset is
  `osMessageQueueReset()`, and delete is `osMessageQueueDelete()`.
- **Reset** only when no thread is blocked sending: RTX may then put their items into the
  emptied queue, and Zephyr's layer wakes them with an error.

A static queue for 8 items of 4 bytes, sized for RTX (the other layers need only `8 * 4`
bytes):

```c
static osRtxMessageQueue_t s_q_cb;            /* Zephyr: struct cmsis_rtos_msgq_cb */
static uint32_t s_q_mem[osRtxMessageQueueMemSize(8U, 4U) / 4U];
osMessageQueueId_t q = rtosal_cmsis_queue_create_static(&s_q_cb, sizeof(s_q_cb), s_q_mem,
                                                        sizeof(s_q_mem), 4U, 8U);
```

Shared rules: [QUEUES.md](../QUEUES.md).

## Threads

- **Detached.** Threads are created with `osThreadDetached`, never `osThreadJoinable`, and
  never joined with `osThreadJoin()`: CMSIS-FreeRTOS refuses joinable threads, and RTX frees
  a joined one. OpenRTOSAL's own start function runs the entry, then releases the record's
  done semaphore (what join waits for) and parks the thread.
- **Delete** of a thread that hasn't ended stops it with `osThreadTerminate()`; it may then
  hold a lock or leave data half-written. A static thread deleted again gives false. While
  a delete is in progress, `rtosal_cmsis_thread_self()` in that thread gives NULL.
- **Priorities** are `osPriority_t` from `osPriorityIdle + 1` to `osPriorityISR - 1`; higher
  is more urgent. Anything else gives NULL or false.
- **Names** may be NULL. The layers keep the pointer, not a copy, so the string must outlive
  the thread.
- **Stacks** are `uint64_t *`, with `stack_bytes` in bytes. `rtosal_cmsis_thread_create_static`
  needs one (0 bytes gives NULL). Off Zephyr a static stack must be 8-byte aligned and its
  size a multiple of 8, and so must a non-zero `rtosal_cmsis_thread_create_heap` size
  (RTX's rule, checked: else NULL). `stack_bytes` 0 for a heap thread takes the layer's
  default. A stack too small for the port is the caller's error, as with `osThreadNew()`.
- **The static storage**, `rtosal_cmsis_thread_storage_t`, holds the record, then the
  control blocks of the thread and of its done semaphore, typed so they are aligned:
  Zephyr's `struct cmsis_rtos_*_cb`, RTX's `osRtx*_t`, or on generic layers arrays of the two
  `_CB_SIZE` definitions.
- **A heap thread's** record comes from the C library's `malloc()` (CMSIS has no general
  allocator; [Setup](#setup) has what makes it thread-safe), its control block, stack and
  done semaphore from the layer.
- **The kernel's state.** Create a thread in a running thread, or at start-up (after
  `osKernelInitialize()`, before `osKernelStart()`); before `osKernelInitialize()`, and with
  the kernel locked, a create gives NULL. Before the kernel runs, and on RTX and
  CMSIS-FreeRTOS also with it locked, join, delete and `rtosal_cmsis_thread_set_priority`
  return false and `rtosal_cmsis_thread_self()` returns NULL. All of these also refuse when
  `osKernelLock()` refuses a running thread (RTX with `RTX_SAFETY_CLASS`). Suspend and resume
  are allowed before the kernel starts (RTX and FreeRTOS allow them). With the kernel locked,
  a thread suspending itself is refused on RTX (`osErrorResource`) and asserts on
  CMSIS-FreeRTOS.
- **`rtosal_cmsis_thread_self()`** looks for the calling thread in a list of live records,
  under `osKernelLock()`; on Zephyr's layer that is `k_sched_lock()`, which covers one CPU
  only. It is NULL in a thread OpenRTOSAL didn't create.
- **Suspend and resume** are `osThreadSuspend()` and `osThreadResume()`. Resuming a thread
  that isn't suspended: RTX and CMSIS-FreeRTOS give false for a ready or running thread, but
  wake a blocked one (true): its finite wait then ends early, while an OpenRTOSAL forever
  wait waits again. Zephyr's layer gives true and does nothing.
- **One core only.** CMSIS has no per-core query, so delete can't tell whether a thread still
  runs on another core. On multi-core FreeRTOS, use the FreeRTOS adapter.
- **A thread nobody joins**, `rtosal_cmsis_thread_create_detached(stack_bytes, entry, arg,
  priority, name)`, is `osThreadNew(entry, arg, &attr)` with `osThreadDetached`, the name,
  the priority and the stack size, and nothing more: no record, no `malloc()`, no done
  semaphore, no start function. `true` if the layer created it. Its checks are
  `_create_heap`'s (an entry, a priority from `osPriorityIdle + 1` to `osPriorityISR - 1`, a
  heap stack size as above, the kernel initialized), and it is declared also with
  `RTOSAL_CMSIS_NO_THREADS`. Its end depends on the layer: on RTX and Zephyr's layer the entry
  may return, which ends the thread (RTX frees a detached thread's control block and stack);
  **on CMSIS-FreeRTOS the entry runs as the FreeRTOS task itself and must not return**: it
  ends with `osThreadExit()`. `rtosal_cmsis_thread_self()` is NULL in it, and it has no thread
  flags of OpenRTOSAL's (the layer's own `osThreadFlags*` still work). On Zephyr's layer it
  takes a control block and a stack from the layer's fixed sets
  (`CONFIG_CMSIS_V2_THREAD_MAX_COUNT`, `CONFIG_CMSIS_V2_THREAD_DYNAMIC_MAX_COUNT`), which never
  come back: that many over the program's life.
- **Zephyr's layer:**
  - A static stack comes from `K_THREAD_STACK_DEFINE()`, with `K_THREAD_STACK_SIZEOF()` as
    its size (guard and MPU alignment), because `osThreadNew()` hands it straight to
    `k_thread_create()`. Pass it as `uint64_t *` through a `void *` variable: GCC warns on
    any cast from Zephyr's packed stack element, even through `(void *)`
    (`-Waddress-of-packed-member`). It may be at most
    `CONFIG_CMSIS_V2_THREAD_MAX_STACK_SIZE`, else NULL (the layer would assert):

    ```c
    K_THREAD_STACK_DEFINE(s_stack, 1024);
    static rtosal_cmsis_thread_storage_t s_worker;
    void *stack = s_stack;
    rtosal_cmsis_thread_t *t = rtosal_cmsis_thread_create_static(
        &s_worker, (uint64_t *)stack, K_THREAD_STACK_SIZEOF(s_stack), worker, NULL,
        osPriorityNormal, "worker");
    ```

  - A heap thread's stack is always `CONFIG_CMSIS_V2_THREAD_DYNAMIC_STACK_SIZE` bytes (512
    by default): the layer ignores the size asked for, so a larger `stack_bytes` gives NULL.
  - At most `CONFIG_CMSIS_V2_THREAD_DYNAMIC_MAX_COUNT` heap threads can ever be made (0 by
    default: heap threads give NULL until you raise it). Their control blocks come from a
    pool of `CONFIG_CMSIS_V2_THREAD_MAX_COUNT` (15 by default) that is never given back, and
    each takes a slot of `CONFIG_CMSIS_V2_SEMAPHORE_MAX_COUNT` for its done semaphore.
  - The layer never takes a thread off its list. A static thread's storage and stack are
    never free again, even after delete, and must never be used for another thread
    (creating again on the same control block corrupts the layer's list).

```c
static void worker(void *arg) { /* ... */ }    /* returning ends the thread */

static rtosal_cmsis_thread_storage_t s_worker;
static uint64_t s_worker_stack[1024U / 8U];    /* Zephyr: K_THREAD_STACK_DEFINE() */
rtosal_cmsis_thread_t *t;

t = rtosal_cmsis_thread_create_static(&s_worker, s_worker_stack, sizeof(s_worker_stack),
                                      worker, NULL, osPriorityNormal, "worker");
if ((t != NULL) && rtosal_cmsis_thread_join(t))
{
  (void)rtosal_cmsis_thread_delete_static(t);
}
```

Shared rules: [THREADS.md](../THREADS.md).

## Time

- **RTX and generic layers:** `rtosal_cmsis_time_ms()` reads `osKernelGetTickCount()` (32
  bits) and `osKernelGetTickFreq()`. Where the tick rate divides 1000 (1000 Hz, RTX's
  default; 500, 250, 200, 100 Hz), it is `ticks * (1000 / rate)`, exact modulo 2^32. At other
  rates (1024 Hz, or above 1 kHz) it is exact until the 32-bit tick count wraps, every 2^32
  ticks, and then jumps. Its resolution is one tick.
  At 1024 Hz that jump comes about every 48.5 days.
- **Zephyr's layer:** `rtosal_cmsis_time_ms()` is `k_uptime_get_32()`, and
  `rtosal_cmsis_time_ms64()`, which exists only there, is `k_uptime_get()`: milliseconds
  since boot.
  `time_ms()` there wraps cleanly modulo 2^32 at any tick rate: it never jumps.
- `rtosal_cmsis_time_ms_from_isr()` is the same call: `osKernelGetTickCount()` and
  `k_uptime_get_32()` may run in an interrupt.
- A generic layer needs a 32-bit tick count; a 16-bit `TickType_t` would wrap the time at
  2^16 ticks.

Shared rules: [TIME.md](../TIME.md).

## Event flags

- The `osEventFlags*` calls. `rtosal_cmsis_event_flags_create_static(cb_mem, cb_size)` as the
  mutex's; the heap form is `osEventFlagsNew(NULL)`.
- Set, set from an interrupt, clear and wait return false for bits 0 or bits outside
  `RTOSAL_CMSIS_EVENT_FLAGS_BITS`, checked before any CMSIS call; get is masked with it. Any
  result with `osFlagsError` (bit 31) set is an error: false.
- **Wait:** `osFlagsNoClear` unless `RTOSAL_FLAGS_CLEAR` is given, in which case the layer
  clears the bits waited for, atomically. A forever wait waits again on
  `osFlagsErrorTimeout` while the kernel runs ([Timeouts](#timeouts)); a finite wait is one
  call, and may end early (false) on a suspend or resume.
- **From an interrupt:** RTX and Zephyr's layer set the bits at once. CMSIS-FreeRTOS defers
  the set to its timer task (`xEventGroupSetBitsFromISR()`), and only with
  `configUSE_OS2_EVENTFLAGS_FROM_ISR 1` ([Setup](#setup)); `true` then means queued.
  On CMSIS-FreeRTOS, `rtosal_cmsis_event_flags_set_from_isr` also returns `false` when the timer
  task's queue is full.
- **Several waiters on the same bits with `RTOSAL_FLAGS_CLEAR`:** which of them get through
  differs. RTX lets only the first through (it clears for each waiter); CMSIS-FreeRTOS
  releases every waiter whose condition holds, then clears. Don't rely on either.
  Zephyr's layer does as CMSIS-FreeRTOS: it releases every waiter one set satisfies, then clears
  the bits.
- **Delete** can't tell whether a thread waits, so it doesn't refuse: delete only when none
  does.
- Zephyr's layer selects `CONFIG_EVENTS`; its heap groups come from a slab
  ([Creating objects](#creating-objects)).

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Timers

- **What the handle is.** `rtosal_cmsis_timer_t *` is OpenRTOSAL's record: the layer's
  `osTimerId_t`, the period in ticks, the tick count at the last start, a state and whether
  it is periodic. The static storage, `rtosal_cmsis_timer_storage_t`, holds the record and
  the control block (typed on RTX and Zephyr, else `RTOSAL_CMSIS_TIMER_CB_SIZE` bytes). A heap
  timer's record comes from `malloc()`, its control block from the layer.
- **The callback** goes straight to `osTimerNew()` with its argument: no adapter code runs in
  it, and it never touches the record. So the adapter takes no lock for timers: calls on one
  timer must not overlap (one thread, or a lock of yours). Where the callback runs:
  [Where each function may be called](#where-each-function-may-be-called).
- **Periods** are rounded up to ticks, at least one, and may be at most `UINT32_MAX` ticks
  (`INT32_MAX / 2` on Zephyr's layer with 32-bit timeouts). A period of 0 or longer gives
  NULL or false. A timer is created stopped.
- **Start** reads the tick count, then calls `osTimerStart()`, which starts a stopped timer or
  restarts a running one. Only when it succeeds does the record change. On CMSIS-FreeRTOS it
  only queues a command to the timer task: `false` means the command couldn't be queued.
- **Whether it runs** (`rtosal_cmsis_timer_is_active`, and the choice in `set_period` and
  in a generic stop):

  | Layer | The answer |
  |---|---|
  | RTX | `osTimerIsRunning()`, at once; a one-shot that has fired reads stopped |
  | Zephyr's layer | one-shots: `osTimerIsRunning()` (which may read stopped a moment early, while an expiry is due but not yet handled); periodic timers: the record (start sets it, stop clears it) |
  | Generic | the record says started, and for a one-shot its period hasn't yet passed since the start tick: this may say "not running" early, by the timer task's lag, never late; it reads "running" as soon as a start is queued |

  A one-shot read as ended stays ended until the next start.
- **Stop:** a stopped timer gives true. On RTX and Zephyr's layer `osTimerStop()` answers at
  once (`osErrorResource` means "wasn't running": true). On generic layers stop is true when
  `osTimerStop()` succeeds, or when it reports "not running" and the record agrees. Otherwise
  it is false: on CMSIS-FreeRTOS the start may still be queued, so stop again; a caller more
  urgent than the timer task must block between tries, or the timer task never runs.
- **CMSIS-FreeRTOS: a one-shot whose start the timer task hasn't taken by the time its
  period passes can't be stopped.** The record already says "not running", the layer sees
  the timer inactive and sends nothing, so the call comes once, a period after the timer
  task takes the start.
- **Set the period:** a running timer restarts with the new period from now (a new start
  tick); a stopped one keeps it for its next start. A `set_period` that races a one-shot's
  expiry can let both the old expiry and the restart run.
- **Calls after stop returns.** Calls already due may still run. CMSIS-FreeRTOS's timer
  task, when late, runs every missed period of a periodic timer back to back before it
  reaches the stop; RTX queues one call per expiry, so several can run; on Zephyr's layer a
  handler already running finishes.
- On Zephyr's layer, the layer refuses every timer call made from an interrupt or a timer
  callback (`osErrorISR`).
- **Missed periods:** when the timer thread or the timer task runs late, RTX and CMSIS-FreeRTOS
  run every due call of a periodic timer, back to back, to catch up.
- **Delete:** never from the timer's own callback. Once a delete has started, start, stop and
  set_period return false and `is_active` false: only delete may follow (again, after a
  failure). After a static timer's delete, a second delete returns false until the storage
  is created again; a heap timer's record is freed.
  - RTX: every call already queued (one per expiry) may still run after the delete; the
    callback's argument must outlive them.
  - CMSIS-FreeRTOS: the delete is queued to the timer task, which still touches the control
    block. Delete only once the timer task has handled the stop, and don't reuse the storage
    until it has handled the delete.
  - Zephyr's layer, 4.5.1 or later: the adapter first calls `k_timer_cleanup()`, which
    cancels the timer and waits for a handler running on another CPU; then nothing runs
    after the delete. A non-zero result returns false. Before 4.5.1 the layer's delete only
    stops the timer, which is enough on one CPU (and timers aren't declared on SMP).

Shared rules: [TIMERS.md](../TIMERS.md).

## Thread flags

- **Only in threads OpenRTOSAL created.** `rtosal_cmsis_thread_flags_set` and
  `rtosal_cmsis_thread_flags_set_from_isr` take the thread's handle; wait, clear and get act
  on the calling thread and return false or 0 in any other thread (and before the kernel
  runs). Each wait, clear and get first finds the caller with `rtosal_cmsis_thread_self()`:
  one `osKernelLock()` and a walk of the live list.
- `rtosal_cmsis_thread_flags_set` and `rtosal_cmsis_thread_flags_set_from_isr` are
  `osThreadFlagsSet()`.
- **The usable bits** are `RTOSAL_CMSIS_THREAD_FLAGS_BITS`: every layer refuses bit 31, and
  `RTOSAL_CMSIS_WAKE_FLAG` is the wake's. Set, clear and wait return false for bits 0 or
  outside the mask, the wake flag included (setting it would wake the thread's
  `rtosal_cmsis_wait`). Get and `*got` never show the wake flag.
- **`set_from_isr`** reads the thread's id without a lock, so it gives false while the thread
  is still being created.
- **The wait** never lets `osThreadFlagsWait()` clear anything, because CMSIS-FreeRTOS clears
  bits that arrive in part and loses them when the wait then fails. The adapter reads the
  flags with `osThreadFlagsGet()`; when the condition holds it clears the bits itself with
  `osThreadFlagsClear()` (for `RTOSAL_FLAGS_CLEAR`) and returns true; otherwise it blocks in
  `osThreadFlagsWait()` without clearing until the next change, then looks again. A finite
  wait keeps its deadline in ticks across these passes; a condition met at the last moment
  is still true. A result with bit 31 set (an error) ends the wait: false.
- **Zephyr's layer** floors each pass's timeout to whole milliseconds; the adapter rounds the
  remaining ticks up to whole milliseconds there.

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Memory pools

- **What the handle is.** `rtosal_cmsis_pool_t *` is OpenRTOSAL's record: the layer's
  `osMemoryPoolId_t`, the first block's address, the block size (stride) and the count. The
  static storage, `rtosal_cmsis_pool_storage_t`, holds the record and the control block
  (typed on RTX and Zephyr, else `RTOSAL_CMSIS_POOL_CB_SIZE` bytes); the blocks are in a
  buffer you give, passed to the layer as `mp_mem`.
- **Sizes.** Every block is aligned to `RTOSAL_CMSIS_POOL_ALIGN`, the alignment of
  `rtosal_cmsis_pool_word_t`: 8 where the ABI aligns `uint64_t` to 8 (x86_64, Cortex-M), 4
  on i386 SysV. A block's size in the pool is `RTOSAL_CMSIS_POOL_BLOCK_SIZE(block_size)`:
  rounded up to that alignment, and at least a pointer (CMSIS-FreeRTOS keeps its free list
  in the free blocks). CMSIS has no per-block overhead, so a static pool's buffer is
  `RTOSAL_CMSIS_POOL_WORDS(block_size, count)` words.
  `RTOSAL_CMSIS_POOL_ALIGN` is a `uint32_t`.
- **`rtosal_cmsis_pool_create_static`** gives NULL for a NULL storage or buffer, a buffer
  not aligned to `RTOSAL_CMSIS_POOL_ALIGN`, fewer words than `RTOSAL_CMSIS_POOL_WORDS()`,
  `block_size` or `count` 0, or blocks of more than `UINT32_MAX` bytes in all. RTX also
  refuses some large counts of its own (its overflow guard on block size and count).
- **`rtosal_cmsis_pool_create_heap`** makes one `malloc()` for the record and the blocks
  (aligned from the address it got); only the control block comes from the layer.
- **Alloc** is one `osMemoryPoolAlloc()` call, even for `RTOSAL_WAIT_FOREVER`: the layer
  gives only NULL, with no reason, so a retry could spin on an error. A forever alloc may
  therefore end early with NULL, on a suspend or resume, or when the pool is deleted.
  `rtosal_cmsis_pool_alloc_from_isr` is the same with `RTOSAL_NO_WAIT`.
- **Free** first checks the pointer: false for NULL, or for a pointer outside the pool or not
  on a block's start (Zephyr panics on a foreign pointer). A double free stays undefined;
  CMSIS-FreeRTOS refuses one when every block is already free. On Zephyr's layer the adapter
  frees with `k_mem_slab_free()` on the layer's slab, because the layer's
  `osMemoryPoolFree()` frees a block only in a pool whose control block it allocated.
- **Available** is `osMemoryPoolGetSpace()`.
- **Delete** is allowed while blocks are out (they become invalid). It can't tell whether a
  thread waits in alloc, so it doesn't refuse: delete only when none does. After a static
  pool's delete its handle is refused (false, NULL or 0) until it is created again; a heap
  pool's memory is freed.
- **CMSIS-FreeRTOS:** a pool's internal semaphore needs static or dynamic allocation (either
  switch).
- **Zephyr's layer:** pools need the system heap ([Setup](#setup)). Their control blocks come
  from a slab ([Creating objects](#creating-objects)). OpenRTOSAL always gives the layer the
  buffer, so `CONFIG_CMSIS_V2_MEM_SLAB_MAX_DYNAMIC_SIZE` doesn't apply.

```c
static rtosal_cmsis_pool_storage_t s_pool;
static rtosal_cmsis_pool_word_t s_blocks[RTOSAL_CMSIS_POOL_WORDS(sizeof(msg_t), 8U)];
rtosal_cmsis_pool_t *p = rtosal_cmsis_pool_create_static(
    &s_pool, s_blocks, (uint32_t)(sizeof(s_blocks) / sizeof(s_blocks[0])),
    (uint32_t)sizeof(msg_t), 8U);
```

Shared rules: [POOLS.md](../POOLS.md).

## calloc, free, sleep and the kernel's start

- **calloc** (`RTOSAL_CMSIS_HAS_CALLOC`, as the pools) takes its memory from the kernel,
  never from the C library's heap (newlib's `malloc()` isn't thread-safe under RTX5 without
  CMSIS-Compiler's OS interface). On RTX, CMSIS-FreeRTOS and generic layers each call makes a
  memory pool of one block: `osMemoryPoolNew(1, bytes, NULL)` and `osMemoryPoolAlloc(pool, 0)`,
  where `bytes` is `8 + count * size` rounded up to a multiple of 8. The block starts with the
  pool's id; you get the bytes after the first 8, zeroed, so they keep the block's 8-byte
  alignment. **free** reads the id back, then `osMemoryPoolFree()` and
  `osMemoryPoolDelete()`. NULL for a count or size of 0, `bytes` of `0x80000000` or more
  (RTX refuses a block of 2^31 bytes; so at most `0x7FFFFFF0` bytes are asked), the kernel
  not initialized yet (`osKernelGetState()` inactive, or an error), or no memory.
- **What a calloc costs:** one pool's control block and its memory from the layer: on RTX from
  its dynamic memory (or, with object-specific memory, `OS_MEMPOOL_NUM` pools and
  `OS_MEMPOOL_DATA_SIZE` bytes in all, which then bound the live callocs); on CMSIS-FreeRTOS
  two `pvPortMalloc()` blocks and a counting semaphore. It may be called from a thread, or at
  start-up once the kernel is initialized, never from an interrupt.
- **On Zephyr's layer** calloc is `k_aligned_alloc(8, n)` and `memset()`, from Zephyr's system
  heap, and free is `k_free()`; NULL also for a product above `0xFFFFFFFF` (or `SIZE_MAX`). A
  pool per call would take one of the layer's `CONFIG_CMSIS_V2_MEM_SLAB_MAX_COUNT` pool
  control blocks (5 by default), and `k_calloc()`'s pointer-size header could leave the memory
  4 mod 8 on a 32-bit target.
- **Sleep:** `rtosal_cmsis_sleep_ms(ms)` is `osDelay()`, with `ms` rounded up to ticks as the
  timed waits are and capped the same way (Zephyr's 32-bit timeouts included). 0 calls
  nothing. `0xFFFFFFFF` passes `osWaitForever`: forever on RTX, `portMAX_DELAY` ticks on
  CMSIS-FreeRTOS, and on Zephyr's layer forever with 32-bit timeouts, `0xFFFFFFFF` ticks with
  64-bit ones. From a thread only.
- **The kernel's start:**
  - `rtosal_cmsis_scheduler_running()`: `true` when `osKernelGetState()` is running, locked
    or suspended.
  - `rtosal_cmsis_scheduler_init()`: `osKernelInitialize()` while the kernel is inactive;
    `true` once it is initialized, also when it was already (ready, running, locked,
    suspended), `false` on an error. Start-up code calls it before it creates anything:
    OpenRTOSAL's creates, the detached one included, and `rtosal_cmsis_calloc` refuse before
    it (RTX sets up its memory there).
  - `rtosal_cmsis_scheduler_start()`: `osKernelStart()` when the kernel isn't running yet. It
    returns only if the start failed (before `scheduler_init`, for one) or the kernel runs
    already: `false`.
  - **On Zephyr's layer** the kernel runs before `main()`: running and init are `true`, start
    is `false`, and none of them calls the layer.

## Limits

| Limit | Value |
|---|---|
| Longest finite wait | `osWaitForever - 1` ticks, the longest finite timeout CMSIS has: about 49.7 days with a 32-bit tick at 1 kHz, about 4.97 days at 10 kHz. On Zephyr's layer with `CONFIG_TIMEOUT_64BIT=n`: `INT32_MAX / 2` ticks. A longer timeout is cut to it, `rtosal_cmsis_wait(0xFFFFFFFF)` included. |
| Longest timer period | `UINT32_MAX` ticks; `INT32_MAX / 2` ticks on Zephyr's layer with 32-bit timeouts. A longer one is refused. |
| Event-flag bits | `RTOSAL_CMSIS_EVENT_FLAGS_BITS`: by default 31 on RTX and Zephyr's layer, 24 elsewhere |
| Thread-flag bits | `RTOSAL_CMSIS_THREAD_FLAGS_BITS`: 30 (bits 0 to 30, less the wake's) |
| Recursive mutex depth | 255 on RTX (`osRtxMutexLockLimit`); elsewhere the layer's |
| Semaphore maximum | 65535 on RTX (`osRtxSemaphoreTokenLimit`); elsewhere the layer's |
| Queue | `item_size * length` at most `UINT32_MAX` bytes (on RTX its own layout too); on Zephyr's layer a heap queue at most `CONFIG_CMSIS_V2_MSGQ_MAX_DYNAMIC_SIZE` |
| Memory pool | the blocks at most `UINT32_MAX` bytes in all |
| `rtosal_cmsis_calloc` | at most `0x7FFFFFF0` bytes (`count * size`); on Zephyr's layer `0xFFFFFFFF` (and `SIZE_MAX`) |
| `rtosal_cmsis_time_ms()` | wraps every 2^32 ms (about 49.7 days); at a tick rate that doesn't divide 1000, it jumps when the tick count wraps |

## Tests

**On Zephyr's CMSIS layer** (`tests/zephyr_cmsis`, with `west` on `native_sim`): the build
links every CMSIS adapter function against Zephyr's layer, with the full warning set as
errors. The run first checks that a queue whose size a layer's 32-bit arithmetic would wrap
gives NULL before any CMSIS call. Then it runs on the layer: time, event flags, timers, thread
flags (in a thread OpenRTOSAL creates, set from the system workqueue and from a `k_timer`
interrupt), static and heap memory pools, threads nobody joins, calloc and free (8-byte
aligned), sleep and the kernel's state. It must print
`OPENRTOSAL ZEPHYR CMSIS: <n> checks, 0 failures`. Without the Zephyr SDK, `native_sim` builds
with the host's GCC: `export ZEPHYR_TOOLCHAIN_VARIANT=host` first.

```sh
west build -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr_cmsis -d build/rtosal_cmsis
./build/rtosal_cmsis/zephyr/zephyr.exe -stop_at=20
```

Three more builds, each in its own folder:

- `-- -DRTOSAL_CMSIS_NO_THREADS=ON`: no thread functions but the detached create, for every
  file.
- `-- -DEXTRA_CONF_FILE=timeout32.conf`: 32-bit timeouts at 10 kHz, for the long-wait cap,
  and `rtosal_cmsis_wait()` rounding up to whole milliseconds.
- `-- -DCONFIG_HEAP_MEM_POOL_SIZE=0`: no system heap, so the pool functions and calloc aren't
  declared.

**Compiled seven ways** with the full warning set against `cmsis_os2.h`
([ARM-software/CMSIS_6](https://github.com/ARM-software/CMSIS_6), `CMSIS/RTOS2/Include`):

1. with the thread, timer and pool control-block sizes (any sizes do);
2. without them: then `rtosal_cmsis_thread_create_static`, `rtosal_cmsis_timer_create_static`,
   `rtosal_cmsis_pool_create_static` and their deletes aren't defined;
3. with `RTOSAL_CMSIS_NO_THREADS`;
4. with `RTOSAL_CMSIS_NO_TIMERS`;
5. with `RTOSAL_CMSIS_NO_EVENT_FLAGS`;
6. against CMSIS-RTX's own header
   ([ARM-software/CMSIS-RTX](https://github.com/ARM-software/CMSIS-RTX), tested with 5.9.1),
   with `RTOSAL_CMSIS_RTX`. RTX needs nothing more: its `RTE_Components.h` is only included
   when `_RTE_` is defined;
7. with both `RTOSAL_CMSIS_RTX` and `RTOSAL_CMSIS_NO_THREADS`.

```sh
F="-std=c99 -pedantic -Wall -Wextra -Wshadow -Wconversion -Wundef -Wstrict-prototypes -Wmissing-prototypes -Werror"
OS2=<CMSIS_6>/CMSIS/RTOS2/Include
RTX=<CMSIS-RTX>
gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_THREAD_CB_SIZE=92 -DRTOSAL_CMSIS_SEMAPHORE_CB_SIZE=80 -DRTOSAL_CMSIS_TIMER_CB_SIZE=52 -DRTOSAL_CMSIS_POOL_CB_SIZE=116 -c src/rtosal_cmsis.c
gcc $F -Isrc -I$OS2 -c src/rtosal_cmsis.c
gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_NO_THREADS -c src/rtosal_cmsis.c
gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_NO_TIMERS -c src/rtosal_cmsis.c
gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_NO_EVENT_FLAGS -c src/rtosal_cmsis.c
gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_RTX -I$RTX/Include -I$RTX/Config -c src/rtosal_cmsis.c
gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_RTX -DRTOSAL_CMSIS_NO_THREADS -I$RTX/Include -I$RTX/Config -c src/rtosal_cmsis.c
```

After each `RTOSAL_CMSIS_NO_THREADS` build, `nm -u rtosal_cmsis.o` must list none of
`osThreadTerminate`, `osThreadSuspend` and `osThreadResume` (it lists `osThreadNew`, for the
detached create). After the `RTOSAL_CMSIS_NO_TIMERS` build it must list no `osTimer` function,
and after the `RTOSAL_CMSIS_NO_EVENT_FLAGS` build no `osEventFlags` function.

## Not tested here

- **RTX, CMSIS-FreeRTOS and generic layers are only compiled here,** never run: strict C99
  with the full warning set against CMSIS 6.4.0's `cmsis_os2.h` (generic with and without the
  sizes, and with each `RTOSAL_CMSIS_NO_*`), against CMSIS-RTX 5.9.1's `rtx_os.h`, and for
  Cortex-M4 with arm-none-eabi-gcc. What this page says about those layers' behaviour comes
  from their sources (CMSIS-RTX 5.9.1, CMSIS-FreeRTOS 11.3.0 and 11.3.3). The generic
  one-shot rule is tested only on the host. 0.6.0's threads nobody joins, the pool-based
  calloc and free, sleep and the kernel's start run on RTX5 in QEMU in OpenFFTP_Lwip's tests,
  not here.
- **Zephyr's layer runs** on `native_sim/64` with Zephyr 4.5.1 (`tests/zephyr_cmsis`): time,
  event flags, timers, thread flags (in OpenRTOSAL threads, set from a thread and from a
  `k_timer` interrupt), static and heap pools, the queue size check, the 32-bit-timeout
  cap at 10 kHz, threads nobody joins, calloc and free, sleep and the kernel's state; also
  with `RTOSAL_CMSIS_NO_THREADS` and without a system heap. Every other function is linked
  there, not run. Zephyr SMP and versions before 4.5.1 are only compiled (with a forced
  version), and nothing runs on real hardware.
