# Threads

A thread runs a function of yours, its entry, beside the other tasks. OpenRTOSAL creates it
in your memory or in memory the helper allocates, lets you wait until it has ended, and then
deletes it. Priorities are each RTOS's own numbers. Each thread OpenRTOSAL creates also has
thread flags, bits that other threads and interrupts send it
([EVENT_FLAGS.md](EVENT_FLAGS.md#thread-flags)). Back to the [README](README.md).

## The life of a thread

1. **Create it.** The thread starts at once and runs `entry(arg)`. The entry has one type on
   every RTOS, `rtosal_thread_fn_t` in `rtosal.h`:

   ```c
   typedef void (*rtosal_thread_fn_t)(void *arg);
   ```

2. **It ends when the entry returns.** Returning is the clean way to end a thread on every
   RTOS (OpenRTOSAL runs the entry inside a start function of its own, which handles the
   return; on FreeRTOS a task function that returns would otherwise be a fault). A thread
   nobody joins, on FreeRTOS and CMSIS-FreeRTOS, has no such start function: its entry must
   not return ([below](#threads-nobody-joins)).
3. **Join it:** `rtosal_<rtos>_thread_join(t)` waits until the thread has ended. It has no
   timeout. Joining again returns `true` again, and several threads may join the same thread
   at once.
4. **Delete it:** `rtosal_<rtos>_thread_delete_static(t)` or
   `rtosal_<rtos>_thread_delete_heap(t)`, as it was made. Every thread is deleted by its
   owner, also after it has ended (like a joinable POSIX thread). After `true`, its storage
   and stack may be used again (static) or are freed (heap); a CMSIS thread on Zephyr's
   CMSIS layer is the exception ([Per RTOS](#per-rtos)).

```c
static void worker(void *arg)
{
  /* ... the thread's work ... */
}                                                       /* returning ends the thread */

static rtosal_threadx_thread_t s_worker;                /* the thread's record */
static ULONG s_worker_stack[1024];
rtosal_threadx_thread_t *t;

t = rtosal_threadx_thread_create_static(&s_worker, s_worker_stack,
                                        (uint32_t)sizeof(s_worker_stack), worker, &ctx,
                                        10U, "worker");
/* ... */
if ((t != NULL) && rtosal_threadx_thread_join(t))       /* waits until worker() returned */
{
  (void)rtosal_threadx_thread_delete_static(t);
}
```

The same with memory the helper allocates, on POSIX threads (`stack_bytes` 0 takes the
system's default stack; priority 0 is the only one under Linux's default policy, while
macOS's default policy has another range, so there take one from
`sched_get_priority_min()`):

```c
rtosal_pthread_thread_t *t = rtosal_pthread_thread_create_heap(0U, worker, &ctx, 0, NULL);

if ((t != NULL) && rtosal_pthread_thread_join(t))
{
  (void)rtosal_pthread_thread_delete_heap(t);           /* frees the record */
}
```

The rules of join and delete:

- **Delete only after every join has returned,** never while a thread waits in a join:
  several RTOSes can't delete an object that a thread waits on.
- **Joining yourself returns `false`,** and so does a delete from inside the thread itself.
- **Deleting a thread twice is undefined,** except a static thread on CMSIS-RTOS2, where the
  second delete returns `false`.
- **Deleting a thread that hasn't ended stops it,** where the RTOS can: FreeRTOS
  (`vTaskSuspend()`, then `vTaskDelete()`), CMSIS-RTOS2 (`osThreadTerminate()`), ThreadX
  (`tx_thread_terminate()`, then `tx_thread_delete()`) and Zephyr (`k_thread_abort()`, then
  `k_thread_join()`). A thread stopped this way may hold a lock or leave data half-written:
  prefer to tell it to return, then join it. (ThreadX releases the mutexes such a thread
  held, but a semaphore it took as a lock stays taken.)
- **POSIX threads and Win32 can't stop a thread safely,** so there delete returns `false`,
  and releases nothing, until the thread has ended.

### Multi-core FreeRTOS: delete never waits

On FreeRTOS with more than one core (`configNUMBER_OF_CORES` above 1), delete never waits
for the other core. It suspends the thread, then asks each core which task it runs
(`xTaskGetCurrentTaskHandleForCore()`). While a core still runs the thread, delete returns
`false` and releases nothing: **call it again later**, from your poll loop, say. Even a
delete right after a join may return `false`, once or more, until the other core has
switched away, because the ended thread may still be on its way off that core. On one core
this never happens.

```c
static rtosal_freertos_thread_t s_worker;
static StackType_t s_stack[512];
static rtosal_freertos_thread_t *s_t;

s_t = rtosal_freertos_thread_create_static(&s_worker, s_stack, sizeof(s_stack), worker,
                                           &ctx, tskIDLE_PRIORITY + 1U, "worker");
/* ... */
(void)rtosal_freertos_thread_join(s_t);                 /* until worker() has returned */

/* later, in the poll loop: false on multi-core means "call me again" */
if ((s_t != NULL) && rtosal_freertos_thread_delete_static(s_t))
{
  s_t = NULL;
}
```

`tests/freertos_pico_smp` runs this on both cores of a Pico W
([README, Tests](README.md#tests)).

Older multi-core kernels (from before V11) name the core count differently and have no
per-core call. With `configNUM_CORES` or `portNUM_PROCESSORS` above 1 and no
`configNUMBER_OF_CORES` (the old SMP branch, older ESP-IDF), OpenRTOSAL's FreeRTOS threads
don't exist (`RTOSAL_FREERTOS_HAS_THREAD` is 0).

**CMSIS-RTOS2 threads are for one core only:** CMSIS has no per-core query, so delete can't
tell whether a thread still runs on another core. On multi-core FreeRTOS use the FreeRTOS
adapter.

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`; `t` is the
thread a create helper returned.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_thread_create_static(storage, stack, stack_bytes, entry, arg, priority, name)` | a thread in your memory (its record and its stack), started at once | the thread, or NULL |
| `rtosal_<rtos>_thread_create_heap(stack_bytes, entry, arg, priority, name)` | the same, the helper allocating the record and the stack | the thread, or NULL |
| `rtosal_<rtos>_thread_join(t)` | waits until the thread has ended | `true` once it has; `false` for NULL, the calling thread itself, before the scheduler runs, or an RTOS error |
| `rtosal_<rtos>_thread_delete_static(t)` | releases a thread made by `_create_static`, stopping it first where the RTOS can | `true` when done; `false` for NULL, from the thread itself, before the scheduler runs, while it still runs (POSIX threads, Win32, another core), or an RTOS error |
| `rtosal_<rtos>_thread_delete_heap(t)` | the same for a thread made by `_create_heap`, then frees its memory | as `thread_delete_static` |
| `rtosal_<rtos>_thread_self()` | the calling thread's handle | the thread; NULL in a thread OpenRTOSAL didn't create, and before the scheduler runs |
| `rtosal_<rtos>_thread_set_priority(t, priority)` | changes the thread's priority | `true` when done; `false` for NULL, a priority out of range, before the scheduler runs, or an RTOS error |
| `rtosal_<rtos>_thread_suspend(t)` | stops the thread until it is resumed | `true` when done; `false` for NULL or an RTOS error |
| `rtosal_<rtos>_thread_resume(t)` | lets a suspended thread run again | `true` when done; `false` for NULL or an RTOS error ([below](#suspend-and-resume)) |
| `rtosal_<rtos>_thread_create_detached(stack_bytes, entry, arg, priority, name)` | a thread nobody joins, with no record: FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32 ([below](#threads-nobody-joins)) | `true` if it started, `false` if not |

**ThreadX's `_create_heap` takes the byte pool first:**
`rtosal_threadx_thread_create_heap(pool, stack_bytes, entry, arg, priority, name)`.

`entry` is required (NULL gives NULL). `name` may be NULL. `stack_bytes` is `uint32_t`, in
bytes on every RTOS. The type of `stack` and `priority` is the RTOS's own (below).

Not every adapter has every function:

- **Win32 has no `rtosal_win32_thread_create_static` or `rtosal_win32_thread_delete_static`:**
  Windows always allocates a thread's stack itself.
- **POSIX threads have no `rtosal_pthread_thread_suspend` or `rtosal_pthread_thread_resume`:**
  POSIX has no such calls.
- **FreeRTOS, CMSIS-RTOS2 and Zephyr leave out what the configuration can't support**
  ([below](#settings)). ThreadX, POSIX threads and Win32 always have their functions.

A function that doesn't exist isn't declared: calling it is an error with GCC 14+, Clang 16+
and C++; elsewhere (older GCC or Clang, MSVC compiling C) a warning ("implicit
declaration") and then a link error.

**No thread function may be called from an interrupt** (or from a timer callback,
[TIMERS.md](TIMERS.md)). On FreeRTOS, `vTaskResume()` from an interrupt corrupts the kernel's
lists, and `thread_self()` takes a critical section; on ThreadX, `tx_thread_identify()` in an
interrupt gives the interrupted thread. The one exception is `thread_flags_set_from_isr`
([EVENT_FLAGS.md](EVENT_FLAGS.md#thread-flags)).

## Records, stacks and memory

| RTOS | Handle (`t`) | `_create_static`: `storage` and `stack` | What `_create_heap` allocates |
|---|---|---|---|
| FreeRTOS | `rtosal_freertos_thread_t *` | `rtosal_freertos_thread_t`; a `StackType_t` array | one `pvPortMalloc()` for the record and the stack |
| CMSIS-RTOS2 | `rtosal_cmsis_thread_t *` | `rtosal_cmsis_thread_storage_t`; a `uint64_t` array | the record with `malloc()`; the rest from the layer |
| ThreadX | `rtosal_threadx_thread_t *` | `rtosal_threadx_thread_t`; a `ULONG` array | one block from the byte pool you pass, for the record and the stack |
| Zephyr | `rtosal_zephyr_thread_t *` | `rtosal_zephyr_thread_t`; a stack from `K_THREAD_STACK_DEFINE()` | the record with `k_aligned_alloc()`, the stack with `k_thread_stack_alloc()` |
| POSIX threads | `rtosal_pthread_thread_t *` | `rtosal_pthread_thread_t`; page-aligned memory | the record with `malloc()`; the system allocates the stack |
| Win32 | `rtosal_win32_thread_t *` | none: Windows always allocates the stack | the record with `malloc()`; Windows allocates the stack |

**The record holds the thread's flags on ThreadX, Zephyr, POSIX threads and Win32**
([EVENT_FLAGS.md](EVENT_FLAGS.md#thread-flags)): ThreadX's has a `TX_EVENT_FLAGS_GROUP` (one
more ThreadX object per thread, and that much more from the byte pool for a heap thread),
Zephyr's a `k_event` (when `RTOSAL_ZEPHYR_HAS_THREAD_FLAGS` is 1), and the hosts' the flags with
a lock and a condition variable. So the record's size depends on the headers and the build:
static storage (`rtosal_<rtos>_thread_t`) must be compiled with the same headers as the
adapter. On FreeRTOS and CMSIS-RTOS2 thread flags use the RTOS's own per-thread state (a
task notification, the layer's thread flags), and the record holds nothing for them.

`stack_bytes` and its limits:

- **0 gives NULL**, for every `_create_static`, and for `_create_heap` on FreeRTOS, ThreadX
  and Zephyr. **0 means the default size** for `_create_heap` on CMSIS-RTOS2 (the layer's
  default), POSIX threads and Win32 (the system's default).
- **A stack too small for the port** stays your error, as with the RTOS's own call.
- **FreeRTOS:** `stack_bytes` must be a whole number of `StackType_t`, and the number of
  words must fit the type of `xTaskCreateStatic()`'s depth argument: `configSTACK_DEPTH_TYPE`
  from V11.1 (8 or 16 bits on some small ports); `uint32_t` before, in V11.0 and in
  ESP-IDF's own FreeRTOS. The sizes must also fit `size_t`. Otherwise NULL, never a
  silently shortened stack.
- **CMSIS-RTOS2:** a static stack must be 8-byte aligned and its size a multiple of 8, and
  a non-zero `_create_heap` size must be a multiple of 8. That is RTX's rule; the adapter
  checks it on every layer but Zephyr's. On Zephyr's layer, see [Per RTOS](#per-rtos).
- **ThreadX:** ThreadX's error checking refuses a stack below `TX_MINIMUM_STACK`.
- **Zephyr:** the static stack must come from `K_THREAD_STACK_DEFINE()`, and its size from
  `K_THREAD_STACK_SIZEOF()`: these macros add the guard area and the MPU or MMU alignment
  that a plain array lacks.
- **POSIX threads:** a static stack must be at least `PTHREAD_STACK_MIN` (128 KiB on arm64
  Linux) and page-aligned; glibc doesn't check either.
- **Win32:** the stack is reserved, never less than the program's default reserve (its
  executable's `SizeOfStackReserve`, 1 MiB with MSVC's linker and 2 MiB with MinGW's), and
  Windows commits its pages only as the stack grows into them.

## Threads nobody joins

`rtosal_<rtos>_thread_create_detached(stack_bytes, entry, arg, priority, name)` starts a
thread that nobody joins or deletes: OpenRTOSAL keeps no record of it, so there is no handle,
only `true` if it started and `false` if not. When it ends, the RTOS frees what it used. It
is for a thread that lives as long as the program, or ends on its own, where a record would
only be memory to keep and free.

| RTOS | How | What it allocates | Its end |
|---|---|---|---|
| FreeRTOS | `xTaskCreate()` alone | the task and its stack, from FreeRTOS's heap | the entry must not return: it ends with `vTaskDelete(NULL)`, and the idle task frees it |
| CMSIS-RTOS2 | `osThreadNew()` with `osThreadDetached` | what the layer allocates; no `malloc()` | returning ends it on RTX and Zephyr's layer; on CMSIS-FreeRTOS the entry must not return: it ends with `osThreadExit()` |
| POSIX threads | `PTHREAD_CREATE_DETACHED` | the entry and its argument in a small `malloc()` block, freed by the new thread before the entry runs; the stack from the system | returning ends it; the system frees its stack |
| Win32 | `_beginthreadex()`, then `CloseHandle()` | the same small block; the stack reserved as above | returning ends it |

- **The arguments are checked as `_create_heap` checks them:** `entry` is required, the
  priority must be one the create would take, and `stack_bytes` follows `_create_heap`'s rules
  (0 is the default size on CMSIS-RTOS2, POSIX threads and Win32; on FreeRTOS it gives
  `false`).
- **FreeRTOS:** the words of the stack must fit `configSTACK_DEPTH_TYPE`, the type of
  `xTaskCreate()`'s depth (16 bits by default before V11, `StackType_t` from V11); a larger
  stack gives `false` rather than one silently cut short. It needs only
  `configSUPPORT_DYNAMIC_ALLOCATION 1`, not the switches OpenRTOSAL's own threads need, and
  isn't declared with the MPU wrappers.
- **CMSIS-RTOS2:** it is there with `RTOSAL_CMSIS_NO_THREADS` too, since it needs only
  `osThreadNew()`. It needs the kernel initialized (`rtosal_cmsis_scheduler_init()`). On
  Zephyr's layer its control block and stack come from the layer's fixed sets
  (`CONFIG_CMSIS_V2_THREAD_MAX_COUNT` and `CONFIG_CMSIS_V2_THREAD_DYNAMIC_MAX_COUNT`, whose
  default is 0), which never take one back: that many over the program's life.
- **`thread_self()` is NULL in it,** and so thread flags aren't available to it.

## Priorities

Each RTOS keeps its own numbers. A priority out of range gives NULL from a create and
`false` from `thread_set_priority`, before the RTOS sees it (so never a kernel assert).

| RTOS | Type | Valid priorities | More urgent |
|---|---|---|---|
| FreeRTOS | `UBaseType_t` | 0 to `configMAX_PRIORITIES - 1` | a higher number |
| CMSIS-RTOS2 | `osPriority_t` | `osPriorityIdle + 1` to `osPriorityISR - 1` | a higher number |
| ThreadX | `UINT` | 0 to `TX_MAX_PRIORITIES - 1` | a lower number |
| Zephyr | `int` | `K_HIGHEST_APPLICATION_THREAD_PRIO` to `K_LOWEST_APPLICATION_THREAD_PRIO` | a lower number (negative: cooperative) |
| POSIX threads | `int` | `sched_get_priority_min()` to `sched_get_priority_max()` of the creating thread's policy | a higher number (Linux's default policy, `SCHED_OTHER`, allows only 0) |
| Win32 | `int` | the documented `THREAD_PRIORITY_` values, `THREAD_PRIORITY_IDLE` to `THREAD_PRIORITY_TIME_CRITICAL` | a higher number |

- **ThreadX:** the preemption threshold is set equal to the priority, with no time slice;
  `thread_set_priority` changes both.
- **POSIX threads:** a new thread gets the creating thread's scheduling policy, and
  `thread_set_priority` keeps the thread's policy.

## Where threads may be created

- **FreeRTOS:** in a task, or in `main()` before the scheduler starts.
- **CMSIS-RTOS2:** in a running thread, or after `osKernelInitialize()` and before
  `osKernelStart()`, where nothing else runs. Before `osKernelInitialize()`, and (on RTX and
  CMSIS-FreeRTOS) with the kernel locked, a create gives NULL.
- **ThreadX:** in a thread, or in `tx_application_define()`. A thread made there starts when
  the scheduler starts.
- **Zephyr:** in a thread (Zephyr's kernel already runs when `main()` starts).
  `rtosal_zephyr_thread_create_static` may also run in start-up code (the `PRE_KERNEL_1` and
  `PRE_KERNEL_2` init levels); a thread created there starts when the kernel does.
- **POSIX threads and Win32:** in any thread.
- **Never in an interrupt.**

**Before the scheduler runs, `thread_join`, the deletes and `thread_set_priority` return
`false`, and `thread_self` returns NULL:** on FreeRTOS in `main()` before the scheduler, on
CMSIS-RTOS2 before `osKernelStart()`, on ThreadX in `tx_application_define()`, and on Zephyr
before the kernel runs (start-up code at Zephyr's pre-kernel levels). On ThreadX the adapter
checks this itself, so it holds also in a build that defines `TX_DISABLE_ERROR_CHECKING`. On
CMSIS-RTOS2 (RTX and CMSIS-FreeRTOS) the same calls also refuse while the kernel is locked,
and on RTX built with `RTX_SAFETY_CLASS` whenever `osKernelLock()` refuses the caller.

A new thread of higher priority than its creator may run inside the create call, before it
returns; it may already call `thread_self()` and `thread_set_priority(thread_self(), ...)`.

## The calling thread: thread_self

`rtosal_<rtos>_thread_self()` returns the handle of the calling thread, if OpenRTOSAL
created it; NULL otherwise (in a thread made with the RTOS's own call, in `main()` on the
hosts, before the scheduler runs).

- **CMSIS-RTOS2:** also NULL while a delete of that thread is in progress, and on RTX and
  CMSIS-FreeRTOS with the kernel locked. On Zephyr's layer `osThreadGetId()` is NULL in
  threads the layer didn't create.
- **Zephyr:** `rtosal_zephyr_thread_self` needs `CONFIG_THREAD_CUSTOM_DATA` (the start
  function stores the record as the thread's custom data). Without it, it isn't declared.
  Don't set custom data (`k_thread_custom_data_set()`) in OpenRTOSAL's threads.

## Suspend and resume

`thread_suspend` stops a thread until `thread_resume`; there is no POSIX version. A thread
that is resumed when it isn't suspended:

- **FreeRTOS, Zephyr, Win32:** `true`, nothing happens. (A FreeRTOS thread that has ended
  stays parked: a resume only parks it again.)
- **ThreadX:** `false` (`TX_RESUME_ERROR`); also when suspending or resuming a thread that
  has ended. A thread suspended while it waits (in a sleep, on a queue, a mutex) stays
  waiting and is suspended when the wait ends; resuming it before then cancels that (`true`).
- **CMSIS-RTOS2:** RTX and CMSIS-FreeRTOS give `false` for a thread that is ready or
  running, but wake a thread that is waiting (`true`): its finite wait ends early, and an
  OpenRTOSAL forever wait waits again. Zephyr's layer gives `true` and does nothing. With
  the kernel locked, a thread suspending itself is refused on RTX and asserts on
  CMSIS-FreeRTOS.
- **Win32:** suspend returns once the thread has really stopped (`SuspendThread()`, then
  `GetThreadContext()`). Suspends nest: each needs its own resume. A thread suspended while
  it holds a lock, even the C runtime's heap lock, deadlocks whoever needs that lock next.

## Names

- **FreeRTOS** copies the name (up to `configMAX_TASK_NAME_LEN`).
- **Zephyr** copies it with `CONFIG_THREAD_NAME`, and ignores it without.
- **CMSIS-RTOS2 and ThreadX keep the pointer, not a copy:** the string must outlive the
  thread. ThreadX gets `(CHAR *)name` unless the build defines `TX_ENABLE_CONST_NAMES`.
- **POSIX threads and Win32** ignore it.

## Settings

A function the configuration can't support isn't declared. The macros below are 1 where
their functions exist. Thread flags have macros of their own
([EVENT_FLAGS.md](EVENT_FLAGS.md#thread-flags-per-rtos)).

- **FreeRTOS:**
  - `RTOSAL_FREERTOS_HAS_THREAD` (join, suspend, resume) needs `INCLUDE_vTaskSuspend 1`,
    `INCLUDE_vTaskDelete 1`, the current-task call (`INCLUDE_xTaskGetCurrentTaskHandle 1` or
    `configUSE_MUTEXES 1`) and the scheduler-state call (`INCLUDE_xTaskGetSchedulerState 1`
    or `configUSE_TIMERS 1`). `RTOSAL_FREERTOS_HAS_THREAD_SELF` (thread_self) is the same.
  - `RTOSAL_FREERTOS_HAS_THREAD_STATIC` (`rtosal_freertos_thread_create_static`, its delete)
    also needs `configSUPPORT_STATIC_ALLOCATION 1`.
  - `RTOSAL_FREERTOS_HAS_THREAD_HEAP` (`rtosal_freertos_thread_create_heap`, its delete)
    needs both `configSUPPORT_STATIC_ALLOCATION 1` and `configSUPPORT_DYNAMIC_ALLOCATION 1`.
  - `RTOSAL_FREERTOS_HAS_THREAD_PRIORITY` (`rtosal_freertos_thread_set_priority`) also needs
    `INCLUDE_vTaskPrioritySet 1`.
  - All are 0 with the MPU wrappers (`portUSING_MPU_WRAPPERS 1`, when
    `RTOSAL_FREERTOS_MPU_WRAPPERS` is 1): under wrappers v2 a task
    handle isn't the address of its control block, and under v1 OpenRTOSAL's threads would
    be unprivileged, where the critical section guarding its list of threads faults (with
    `configALLOW_UNPRIVILEGED_CRITICAL_SECTIONS 0`, FreeRTOS's advice). All are 0 on a
    multi-core kernel from before V11 too ([above](#multi-core-freertos-delete-never-waits)).
- **CMSIS-RTOS2:**
  - `RTOSAL_CMSIS_HAS_THREAD` is 1 unless the build defines `RTOSAL_CMSIS_NO_THREADS`; it
    gives every thread function. `RTOSAL_CMSIS_HAS_THREAD_HEAP`,
    `RTOSAL_CMSIS_HAS_THREAD_SELF` and `RTOSAL_CMSIS_HAS_THREAD_PRIORITY` are the same.
  - `RTOSAL_CMSIS_HAS_THREAD_STATIC` (`rtosal_cmsis_thread_create_static`, its delete and
    `rtosal_cmsis_thread_storage_t`) also needs the control blocks' types or sizes: they
    are known on Zephyr's layer (`__ZEPHYR__`) and on RTX (`RTOSAL_CMSIS_RTX`); elsewhere the
    build defines `RTOSAL_CMSIS_THREAD_CB_SIZE` and `RTOSAL_CMSIS_SEMAPHORE_CB_SIZE` (the
    sizes of a thread's and a semaphore's control block, as in
    [CREATING_OBJECTS.md](CREATING_OBJECTS.md)) for every file. Define both or neither: one
    alone is an `#error`.
  - **CMSIS-FreeRTOS without `osThreadSuspend()` and `osThreadResume()`**
    (`configUSE_OS2_THREAD_SUSPEND_RESUME 0`): the thread functions need them, so such a
    build defines `RTOSAL_CMSIS_NO_THREADS` for every file. No thread function or thread type
    is then declared or compiled, but `rtosal_cmsis_thread_create_detached`, which needs only
    `osThreadNew()`.
  - The adapter calls `osKernelGetState()` on every layer but Zephyr's: RTX and
    CMSIS-FreeRTOS have it, and any other layer must provide it.
- **Zephyr:**
  - `RTOSAL_ZEPHYR_HAS_THREAD`, `RTOSAL_ZEPHYR_HAS_THREAD_STATIC` and
    `RTOSAL_ZEPHYR_HAS_THREAD_PRIORITY` are always 1.
  - `RTOSAL_ZEPHYR_HAS_THREAD_SELF` needs `CONFIG_THREAD_CUSTOM_DATA`.
  - `RTOSAL_ZEPHYR_HAS_THREAD_HEAP` (`rtosal_zephyr_thread_create_heap`, its delete) needs
    `CONFIG_DYNAMIC_THREAD` (which Zephyr marks experimental, and which needs
    `CONFIG_THREAD_STACK_INFO`), a source of stacks (`CONFIG_DYNAMIC_THREAD_ALLOC`, or
    `CONFIG_DYNAMIC_THREAD_POOL_SIZE` above 0), and the system heap
    (`CONFIG_HEAP_MEM_POOL_SIZE`).
- **ThreadX, POSIX threads and Win32:** no settings; every function they have is always
  declared.
- **Threads nobody joins:** `RTOSAL_<RTOS>_HAS_THREAD_DETACHED`, on FreeRTOS
  `configSUPPORT_DYNAMIC_ALLOCATION 1` without the MPU wrappers, and 1 on CMSIS-RTOS2, POSIX
  threads and Win32. ThreadX and Zephyr don't have them.

## Per RTOS

- **FreeRTOS:** the record holds the FreeRTOS task (`StaticTask_t`), so
  `(TaskHandle_t)&t->tcb` is the task, for calls OpenRTOSAL doesn't wrap (core affinity,
  notifications); never delete it directly. `rtosal_freertos_thread_create_static` refuses
  (NULL) a record whose thread hasn't been deleted.
- **CMSIS-RTOS2:** threads are detached (never `osThreadJoinable`, never `osThreadJoin()`):
  CMSIS-FreeRTOS refuses joinable threads, and RTX frees a joined one.
  - The static storage, `rtosal_cmsis_thread_storage_t`, holds the record and the control
    blocks of the thread and of a semaphore it uses to signal its end, typed so they are
    correctly aligned.
  - A heap thread's record comes from the C library's `malloc()` (CMSIS-RTOS2 has no general
    allocator), which must be thread-safe there: RTX makes the C library thread-safe only
    with Arm Compiler 6; GCC with newlib needs CMSIS-Compiler's OS interface, and
    CMSIS-FreeRTOS with newlib likewise. With Zephyr's common `malloc()` (minimal libc,
    picolibc) it needs `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE`, which is 0 by default with
    `CONFIG_MINIMAL_LIBC`: `rtosal_cmsis_thread_create_heap` then always gives NULL. Newlib
    and the host C library on `native_sim` have their own `malloc()`.
  - CMSIS-FreeRTOS built with `heap_1` can't terminate a thread, so both deletes return
    `false` there.
  - **On Zephyr's CMSIS layer:**
    - A static stack comes from `K_THREAD_STACK_DEFINE()`, with `K_THREAD_STACK_SIZEOF()`,
      as for Zephyr itself (the layer hands it straight to `k_thread_create()`), and is at
      most `CONFIG_CMSIS_V2_THREAD_MAX_STACK_SIZE` (else NULL; the layer would assert). Pass
      it through a `void *` variable, because a direct cast from Zephyr's stack type trips
      GCC's `-Waddress-of-packed-member`:

      ```c
      K_THREAD_STACK_DEFINE(s_stack, 1024);
      static rtosal_cmsis_thread_storage_t s_worker;
      void *stack = s_stack;
      rtosal_cmsis_thread_t *t = rtosal_cmsis_thread_create_static(
          &s_worker, (uint64_t *)stack, K_THREAD_STACK_SIZEOF(s_stack), worker, NULL,
          osPriorityNormal, "worker");
      ```

    - A heap thread's stack is always `CONFIG_CMSIS_V2_THREAD_DYNAMIC_STACK_SIZE` bytes (512
      by default): the layer ignores the size asked for, so a larger `stack_bytes` gives
      NULL. At most `CONFIG_CMSIS_V2_THREAD_DYNAMIC_MAX_COUNT` heap threads can ever be made
      (0 by default: `rtosal_cmsis_thread_create_heap` gives NULL until you raise it); their
      control blocks come from a pool of `CONFIG_CMSIS_V2_THREAD_MAX_COUNT` (15 by default)
      that is never given back; and each heap thread takes one semaphore from the pool of
      `CONFIG_CMSIS_V2_SEMAPHORE_MAX_COUNT`, shared with heap semaphores.
    - **The layer never removes a thread from its list.** So a static thread's storage is
      never freed and must never be used for another thread (creating again on the same
      control block corrupts the layer's list), and heap slots don't come back. This
      overrides "the storage may be used again" above.
    - The list of threads is guarded by `osKernelLock()`, which there is `k_sched_lock()`:
      one CPU only.
- **ThreadX:** the thread is created without starting (`TX_DONT_START`), its end semaphore
  and its flags group are created, and then it is resumed, so its record is complete before it
  runs. Its start function finds the record with
  `tx_thread_identify()`. `thread_self` is NULL in a thread made with `tx_thread_create()`
  and in `tx_application_define()`.
- **Zephyr:** the handle is the record, which starts with the `k_thread`. OpenRTOSAL's
  threads run in kernel mode with no options (no `K_FP_REGS`, `K_USER` or `K_ESSENTIAL`).
  A heap thread's
  record comes from the system heap with `k_aligned_alloc()`, aligned for the `k_thread`
  (16 bytes on x86-64, on ia32 with SSE and on Xtensa HiFi, where `k_malloc()` gives only a
  pointer's alignment). Its stack comes from `k_thread_stack_alloc()`: with
  `CONFIG_DYNAMIC_THREAD_POOL_SIZE` above 0 and the default
  `CONFIG_DYNAMIC_THREAD_PREFER_POOL`, first from Zephyr's pool of
  `CONFIG_DYNAMIC_THREAD_STACK_SIZE` stacks (a larger request skips it), otherwise, with
  `CONFIG_DYNAMIC_THREAD_ALLOC`, from the calling thread's resource pool
  (`CONFIG_DYNAMIC_THREAD_PREFER_ALLOC` reverses the order). Threads inherit the system heap
  as their pool from their creator, back to `main()`; a thread given another pool
  (`k_thread_heap_assign()`), or none, gets its stack there, or NULL.
  `rtosal_zephyr_thread_delete_heap` returns `false`, and frees nothing, when Zephyr refuses
  to free the stack.
- **POSIX threads:** delete does the one `pthread_join()` once the thread has ended.
  `thread_self` uses a thread-specific key; if the key can't be created, creates give NULL
  and `thread_self` NULL.
- **Win32:** the thread is created suspended, its priority set, then resumed. `thread_self`
  uses a TLS index; if it can't be allocated, creates give NULL and `thread_self` NULL.

## Sleep

`rtosal_<rtos>_sleep_ms(ms)` (FreeRTOS, CMSIS-RTOS2, POSIX threads, Win32) sleeps at least
`ms`, and nothing wakes it early ([TIME.md](TIME.md#sleep)). A poll loop that a library may
wake early uses `rtosal_<rtos>_wait()` instead: it sleeps for a time and returns as soon as
it is woken. On ThreadX and Zephyr, which have no sleep here, give the wait a wake object that
nothing wakes.
