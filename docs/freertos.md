# FreeRTOS

`rtosal_freertos` runs OpenRTOSAL on FreeRTOS V10.4.0 or later, ESP-IDF's FreeRTOS included.
The lock is a FreeRTOS mutex, and the wake is the waiting task's own task notification, with
its wait. The adapter adds timed and recursive mutexes, semaphores, queues, threads, time,
event flags, thread flags, software timers and memory pools, each with helpers that create it
in your memory or from FreeRTOS's heap. This page has what is particular to FreeRTOS; the rules
every adapter shares are in the topic docs. Back to the [README](../README.md).

## Setup

**Build.** With CMake, link `rtosal_freertos` (alias `OpenRTOSAL::freertos`) from the target
that has FreeRTOS's include paths and your `FreeRTOSConfig.h`. Elsewhere, add
`src/rtosal_freertos.c` and `src/` to the build. On ESP-IDF this folder is a component: see
[ESP-IDF](#esp-idf).

The header includes `<stddef.h>`, `rtosal.h`, and FreeRTOS's `FreeRTOS.h`, `event_groups.h`,
`queue.h`, `semphr.h`, `task.h` and `timers.h`; under `ESP_PLATFORM` the same headers from
`freertos/` (`freertos/FreeRTOS.h`, ...). `rtosal_freertos.c` also includes `<string.h>`,
OpenRTOSAL's internal `rtosal_time_math.h` and, on ESP-IDF, `esp_timer.h`.

**Versions.** The adapter needs FreeRTOS V10.4.0 or later, for its indexed task
notifications: without `configTASK_NOTIFICATION_ARRAY_ENTRIES` the build stops with an
`#error` saying so. Timers need V10.4.4 or later ([Timers](#timers)). Tested with
FreeRTOS-Kernel V11 on its POSIX port, and built for the RP2040 with Raspberry Pi's fork of
the kernel ([Not tested here](#not-tested-here)).

**Event groups.** The adapter's object file references FreeRTOS's event-group functions. A
build without FreeRTOS's `event_groups.c`, on any kernel version, defines
`configUSE_EVENT_GROUPS 0` in its `FreeRTOSConfig.h`: then the event-flag functions aren't
declared and nothing references them. Newer kernels have this switch themselves; on older
ones only the adapter reads it, so the definition works on every version.

## FreeRTOSConfig.h switches

The adapter reads FreeRTOS's switches through `FreeRTOS.h`, so compile it with the same
`FreeRTOSConfig.h` as the kernel. `FreeRTOS.h` defines a default for every switch the header
tests, except the core counts, the MPU switch, the tick width, `configUSE_EVENT_GROUPS` and
the kernel version, which the header tests with `defined()` first, so it builds under
`-Wundef`.

| Switch | What it gives here |
|---|---|
| `configTASK_NOTIFICATION_ARRAY_ENTRIES` | Required. The wake's notification must be below it, and so must the thread flags' (2 or more entries by default): [Build-wide definitions](#build-wide-definitions). |
| `configUSE_TASK_NOTIFICATIONS` | Required: 1, FreeRTOS's default. The wake and thread flags are task notifications; 0 is an `#error`, which names it (else the link would fail on FreeRTOS's notify functions). |
| `configSUPPORT_STATIC_ALLOCATION` | Every `_create_static` helper. Also the heap timers and heap pools, which are static FreeRTOS objects inside one `pvPortMalloc()` block. |
| `configSUPPORT_DYNAMIC_ALLOCATION` | Every `_create_heap` helper; threads nobody joins; calloc and free. |
| `INCLUDE_vTaskDelay` | `rtosal_freertos_sleep_ms`. |
| `configUSE_MUTEXES` | The mutex helpers; `rtosal_freertos_wake_self` and threads (or `INCLUDE_xTaskGetCurrentTaskHandle`); the holder check ([Mutexes](#mutexes)). FreeRTOS refuses recursive mutexes without it. |
| `INCLUDE_xSemaphoreGetMutexHolder` | The holder check on unlock, with `configUSE_MUTEXES 1`. |
| `configUSE_RECURSIVE_MUTEXES` | Recursive mutexes. |
| `configUSE_COUNTING_SEMAPHORES` | Semaphores with a maximum above 1 (without it such a create gives NULL); memory pools. |
| `INCLUDE_vTaskSuspend`, `INCLUDE_vTaskDelete` | Threads, and so thread flags. |
| `INCLUDE_xTaskGetCurrentTaskHandle` | `rtosal_freertos_wake_self` and threads (or `configUSE_MUTEXES`). |
| `INCLUDE_xTaskGetSchedulerState` | Threads (or `configUSE_TIMERS`); `rtosal_freertos_wake_self`'s NULL before the scheduler starts (or `configUSE_TIMERS`); the scheduler functions (or `configUSE_TIMERS`). |
| `INCLUDE_vTaskPrioritySet` | `rtosal_freertos_thread_set_priority`. |
| `configUSE_EVENT_GROUPS` | Event flags, unless defined as 0. |
| `configUSE_TIMERS` | Timers and `rtosal_freertos_event_flags_set_from_isr`, together with `INCLUDE_xTimerPendFunctionCall`. |
| `INCLUDE_xTimerPendFunctionCall` | The same two: the event-flag set from an interrupt is a pended function call, and a timer's delete queues one. FreeRTOS's `timers.c` stops the build when it is 1 and `configUSE_TIMERS` is 0. |
| `configTIMER_TASK_PRIORITY`, `configTIMER_TASK_STACK_DEPTH` | The timer task, where timer callbacks, deferred event-flag sets and timer deletes run ([The timer task](#the-timer-task)). |
| `configTIMER_QUEUE_LENGTH` | How many timer commands and deferred sets can wait. A full queue makes `timer_start`, `timer_stop`, `timer_set_period` and `event_flags_set_from_isr` return `false`, and a timer delete take another call. |
| `configTICK_TYPE_WIDTH_IN_BITS`, or `configUSE_16_BIT_TICKS` on kernels without it | `rtosal_freertos_time_ms64` (a tick of 32 bits or more), the usable event-flag bits, the longest wait and timer period. |
| `configTICK_RATE_HZ` | Milliseconds to ticks; the time functions. |
| `configINITIAL_TICK_COUNT` | Where `rtosal_freertos_time_ms` starts (not on ESP-IDF). |
| `configMAX_PRIORITIES` | Thread priorities are below it. |
| `configMAX_TASK_NAME_LEN` | FreeRTOS copies a thread's name up to it. |
| `configSTACK_DEPTH_TYPE` | The type of `xTaskCreate()`'s stack depth, which limits a detached thread's stack (16 bits by default before V11, `StackType_t` from V11); from V11.1 also `xTaskCreateStatic()`'s, which limits the other threads' stacks (before V11.1 that one is `uint32_t`). |
| `configNUMBER_OF_CORES`; `configNUM_CORES`, `portNUM_PROCESSORS` | Multi-core ([SMP](#smp)). |
| `portUSING_MPU_WRAPPERS` | With 1, no threads (detached ones too), thread flags, timers, pools, calloc and free, or `event_flags_set_from_isr` ([The MPU wrappers](#the-mpu-wrappers)). |

## What's available

Every gate macro is defined as 0 or 1, so `#if` works under `-Wundef`. A function whose gate
is 0 isn't declared, so a call is a compile error that names it.

| Gate (`RTOSAL_FREERTOS_HAS_...`) | 1 when | Functions |
|---|---|---|
| `MUTEX_STATIC` | `configSUPPORT_STATIC_ALLOCATION 1` and `configUSE_MUTEXES 1` | `mutex_create_static`, `mutex_delete_static` |
| `MUTEX_HEAP` | `configSUPPORT_DYNAMIC_ALLOCATION 1` and `configUSE_MUTEXES 1` | `mutex_create_heap`, `mutex_delete_heap` |
| `WAKE_SELF` | `INCLUDE_xTaskGetCurrentTaskHandle 1` or `configUSE_MUTEXES 1` | `wake_self` |
| `RECURSIVE_MUTEX` | `configUSE_RECURSIVE_MUTEXES 1` | `recursive_mutex_lock`, `recursive_mutex_unlock`, `recursive_lock` |
| `RECURSIVE_MUTEX_STATIC`, `RECURSIVE_MUTEX_HEAP` | `RECURSIVE_MUTEX`, and the static or dynamic allocation switch | their `_create_` and `_delete_` helpers |
| `SEMAPHORE_STATIC`, `QUEUE_STATIC` | `configSUPPORT_STATIC_ALLOCATION 1` | the static semaphore and queue helpers |
| `SEMAPHORE_HEAP`, `QUEUE_HEAP` | `configSUPPORT_DYNAMIC_ALLOCATION 1` | the heap semaphore and queue helpers |
| `COUNTING_SEMAPHORE` | `configUSE_COUNTING_SEMAPHORES 1` | none: without it a semaphore create with a maximum above 1 gives NULL |
| `THREAD` | no MPU wrappers, not a multi-core kernel from before V11, `INCLUDE_vTaskSuspend 1`, `INCLUDE_vTaskDelete 1`, `WAKE_SELF`, and `INCLUDE_xTaskGetSchedulerState 1` or `configUSE_TIMERS 1` | `thread_join`, `thread_suspend`, `thread_resume`, and the type `rtosal_freertos_thread_t` |
| `THREAD_SELF` | as `THREAD` | `thread_self` |
| `THREAD_STATIC` | `THREAD` and static allocation | `thread_create_static`, `thread_delete_static` |
| `THREAD_HEAP` | `THREAD_STATIC` and dynamic allocation | `thread_create_heap`, `thread_delete_heap` (one `pvPortMalloc()` for the record and the stack) |
| `THREAD_PRIORITY` | `THREAD` and `INCLUDE_vTaskPrioritySet 1` | `thread_set_priority` |
| `TIME_MS`, `TIME_MS_FROM_ISR` | always | `time_ms`, `time_ms_from_isr` |
| `TIME_MS64` | a tick of 32 bits or more: `configTICK_TYPE_WIDTH_IN_BITS` isn't `TICK_TYPE_WIDTH_16_BITS` where the kernel has that switch, else `configUSE_16_BIT_TICKS` is 0 | `time_ms64` |
| `EVENT_FLAGS` | `configUSE_EVENT_GROUPS` not defined, or 1 | `event_flags_set`, `_clear`, `_get`, `_wait` |
| `EVENT_FLAGS_STATIC`, `EVENT_FLAGS_HEAP` | `EVENT_FLAGS`, and the static or dynamic allocation switch | their `_create_` and `_delete_` helpers |
| `EVENT_FLAGS_FROM_ISR` | `EVENT_FLAGS`, `configUSE_TIMERS 1`, `INCLUDE_xTimerPendFunctionCall 1`, no MPU wrappers | `event_flags_set_from_isr` |
| `TIMER` | `configUSE_TIMERS 1`, `INCLUDE_xTimerPendFunctionCall 1`, kernel V10.4.4 or later (`tskKERNEL_VERSION_MAJOR`, `_MINOR`, `_BUILD`), no MPU wrappers | `timer_start`, `_stop`, `_set_period`, `_is_active` |
| `TIMER_STATIC` | `TIMER` and static allocation | `timer_create_static`, `timer_delete_static` |
| `TIMER_HEAP` | `TIMER_STATIC` and dynamic allocation | `timer_create_heap`, `timer_delete_heap` |
| `THREAD_FLAGS`, `THREAD_FLAGS_SELF`, `THREAD_FLAGS_FROM_ISR` | `THREAD`, and `RTOSAL_FREERTOS_FLAGS_INDEX` below `configTASK_NOTIFICATION_ARRAY_ENTRIES` | `thread_flags_set`; `_wait`, `_clear`, `_get`; `_set_from_isr` |
| `POOL`, `POOL_FROM_ISR` | `configUSE_COUNTING_SEMAPHORES 1`, no MPU wrappers | `pool_alloc`, `_free`, `_available`; `_alloc_from_isr`, `_free_from_isr` |
| `POOL_STATIC` | `POOL` and static allocation | `pool_create_static`, `pool_delete_static` |
| `POOL_HEAP` | `POOL_STATIC` and dynamic allocation | `pool_create_heap`, `pool_delete_heap` |
| `THREAD_DETACHED` | `configSUPPORT_DYNAMIC_ALLOCATION 1`, no MPU wrappers | `thread_create_detached` |
| `CALLOC` | `configSUPPORT_DYNAMIC_ALLOCATION 1`, no MPU wrappers | `calloc`, `free` |
| `SLEEP` | `INCLUDE_vTaskDelay 1` | `sleep_ms` |
| `SCHEDULER` | `INCLUDE_xTaskGetSchedulerState 1` or `configUSE_TIMERS 1` | `scheduler_running`, `scheduler_start` |

The lock, the wake, the wait, `mutex_lock` and `mutex_unlock`, the semaphore give, take and
count (and `semaphore_give_from_isr`), the queue send, receive, peek, count and reset (and
`queue_send_from_isr`) and the queue wakes have no gate: they are always declared. The
semaphore creates stay declared without `configUSE_COUNTING_SEMAPHORES`: a maximum above 1
then gives NULL at run time. Every type is always declared, except `rtosal_freertos_thread_t`
(only with `RTOSAL_FREERTOS_HAS_THREAD`).

Other constants: `RTOSAL_FREERTOS_EVENT_FLAGS_BITS` and `RTOSAL_FREERTOS_THREAD_FLAGS_BITS`
(the usable bits: [Event flags](#event-flags), [Thread flags](#thread-flags));
`RTOSAL_FREERTOS_MPU_WRAPPERS` (below); `RTOSAL_FREERTOS_POOL_ALIGN`,
`RTOSAL_FREERTOS_POOL_BLOCK()` and `RTOSAL_FREERTOS_POOL_WORDS()` ([Memory
pools](#memory-pools)).

**NULL handles:** every function that takes a handle returns `false`, 0 or NULL for NULL (the
wakes do nothing), checked before FreeRTOS is called.

### The MPU wrappers

`RTOSAL_FREERTOS_MPU_WRAPPERS` is 1 with `portUSING_MPU_WRAPPERS 1`. Then, under both wrapper
versions, these aren't declared:

- **Threads**, and so thread flags: under wrappers v2 a task handle isn't the address of its
  control block; under v1 OpenRTOSAL's threads would be unprivileged, where the critical
  section that guards the list of live threads faults (with
  `configALLOW_UNPRIVILEGED_CRITICAL_SECTIONS 0`, FreeRTOS's advice).
- **Timers:** their delete needs `xTimerPendFunctionCall()`, which is privileged, and whose MPU
  wrapper was removed in V10.5.0.
- **Pools:** they take critical sections, which fault in unprivileged tasks.
- **Threads nobody joins:** `xTaskCreate()` (`MPU_xTaskCreate()`) without `portPRIVILEGE_BIT`
  in the priority, which OpenRTOSAL's priority check refuses, makes an unprivileged task that
  can't reach the entry's data.
- **calloc and free:** FreeRTOS's heap is privileged data (`PRIVILEGED_DATA` in `heap_4.c`),
  so they would fault in an unprivileged task.
- **`rtosal_freertos_event_flags_set_from_isr`:** under wrappers v2 without
  `configUSE_TRACE_FACILITY`, `xEventGroupSetBitsFromISR()` becomes a pended raw
  `xEventGroupSetBits()` on an index handle.

The time functions, the other event-flag functions, sleep and the scheduler functions are
declared.

## Build-wide definitions

Two definitions are OpenRTOSAL's own. They decide which functions the header declares, so
define them for the whole build: for `rtosal_freertos.c` and for every file that includes
`rtosal_freertos.h`, with the same value. On ESP-IDF, in the project's `CMakeLists.txt`:

```cmake
idf_build_set_property(COMPILE_DEFINITIONS "RTOSAL_FREERTOS_NOTIFY_INDEX=1" APPEND)
```

Elsewhere, as a compile definition on the target that compiles `rtosal_freertos.c` and on
every target that includes the header.

| Definition | Unless defined | Rules |
|---|---|---|
| `RTOSAL_FREERTOS_NOTIFY_INDEX` | 0 | The task notification the wake and `rtosal_freertos_wait` use. It must be below `configTASK_NOTIFICATION_ARRAY_ENTRIES`, else the build stops with an `#error`. Move it when a task uses notification 0 for something else. |
| `RTOSAL_FREERTOS_FLAGS_INDEX` | `RTOSAL_FREERTOS_NOTIFY_INDEX + 1` | The task notification thread flags use. Defined, it must be from 0 to below `configTASK_NOTIFICATION_ARRAY_ENTRIES`, else `#error`. Left to its default, an index outside the array just leaves thread flags out (not declared). Equal to `RTOSAL_FREERTOS_NOTIFY_INDEX`: `#error`. |

The default follows the wake: with the wake moved to 1, thread flags use 2. With the defaults,
thread flags need `configTASK_NOTIFICATION_ARRAY_ENTRIES` of 2 or more. Every other
notification index of an OpenRTOSAL thread is yours.

## Where each function may be called

FreeRTOS runs code in four places here: tasks; interrupts; `main()` before
`vTaskStartScheduler()`; and the timer task, where timer callbacks run.

| Functions | Where |
|---|---|
| The lock hooks, `rtosal_freertos_wait`, and every call with a timeout: `mutex_lock` (and `mutex_unlock`), `recursive_mutex_lock` (and its unlock), `semaphore_take`, `queue_send`, `queue_receive`, `event_flags_wait`, `thread_flags_wait`, `pool_alloc` | a task, with the scheduler running and not suspended |
| Thread, event-flag and pool creates (`_create_static`, `_create_heap`), `thread_create_detached`, `calloc`, `free`, `scheduler_running` | a task, or `main()` before the scheduler starts |
| `sleep_ms` (but 0) | a task, with the scheduler running and not suspended |
| `scheduler_start` | `main()` |
| `wake_self`, `thread_self`, and `thread_flags_wait`, `_clear` and `_get` | the task they act on: the calling one (thread flags: a thread OpenRTOSAL created) |
| Every timer function, create and delete included | a task; never an interrupt or a timer callback |
| Every other function without `_from_isr`: the mutex, semaphore and queue creates and every delete; `wake`, `queue_wake`, `semaphore_give`, `semaphore_count`, `queue_peek`, `queue_count`, `queue_reset`, `event_flags_set`, `_clear`, `_get`, `thread_flags_set`, `pool_free`, `pool_available`, `thread_join`, `thread_suspend`, `thread_resume`, `thread_set_priority`, `time_ms`, `time_ms64` | a task |
| Every `_from_isr` function: `wake_from_isr`, `queue_wake_from_isr`, `semaphore_give_from_isr`, `queue_send_from_isr`, `time_ms_from_isr`, `event_flags_set_from_isr`, `thread_flags_set_from_isr`, `pool_alloc_from_isr`, `pool_free_from_isr` | an interrupt |

- **The `_from_isr` functions** request a context switch with `portYIELD_FROM_ISR()` before
  they return: right on the Cortex-M, Xtensa and RISC-V ports; on others, check the port's
  documentation. As with FreeRTOS's own `FromISR` calls, the interrupt's priority must be one
  FreeRTOS allows (on ports with `configMAX_SYSCALL_INTERRUPT_PRIORITY`, no more urgent than
  it). Never call them from a task or a timer callback.
- **FreeRTOS's Windows port** (`MSVC-MingW`) defines `portYIELD_FROM_ISR(x)` as `return x`,
  for its simulated interrupt handlers, which return whether to switch. Under `_WIN32` the
  adapter therefore doesn't yield in its `_from_isr` functions: a simulated interrupt handler
  that calls one returns its own result, as the port asks.
- **No thread function in an interrupt:** `vTaskResume()` from an interrupt corrupts the
  lists, and `thread_self()` takes a critical section.
- **Before the scheduler starts**, in `main()`: threads (detached ones too), event-flag groups
  and pools may be created there, and `calloc` may be called. `thread_join`, the thread deletes
  and `thread_set_priority` return `false`,
  `thread_self()` returns NULL, and `wake_self()` returns NULL where FreeRTOS can tell
  (`INCLUDE_xTaskGetSchedulerState 1` or `configUSE_TIMERS 1`). Nothing waits there.
- On ESP-IDF the time functions read `esp_timer`, which works in any context ([Time](#time)).

### The timer task

FreeRTOS's timer task (its daemon, at `configTIMER_TASK_PRIORITY`) runs three things for
OpenRTOSAL, one at a time, in the order they were queued: timer callbacks, the sets of
`rtosal_freertos_event_flags_set_from_isr`, and the marker that ends a timer's delete.

- **A timer callback runs in a task.** It may call task functions that don't wait: any call
  with `RTOSAL_NO_WAIT`, `event_flags_set`, `thread_flags_set`, `semaphore_give`, `pool_free`,
  and the wakes `rtosal_freertos_wake` and `rtosal_freertos_queue_wake`.
- **Never from a callback:** a `_from_isr` function (on RISC-V `portYIELD_FROM_ISR` switches
  context directly); a call that waits, which would hold up every timer, every deferred set
  and every timer delete; and any timer function, on any timer.
- **A wake adapter has the callback's shape** (`rtosal_timer_fn_t`), so it is always a safe
  callback.
- **Priority matters:** a task below the timer task sees each timer command taken at once;
  above it, a command waits until the timer task runs ([Timers](#timers)).

## The lock, the wake and the wait

- **The lock** is `rtosal_freertos_lock(mutex, take)` on a `SemaphoreHandle_t`: it locks with
  `rtosal_freertos_mutex_lock(mutex, RTOSAL_WAIT_FOREVER)` and unlocks with
  `rtosal_freertos_mutex_unlock(mutex)`. `false` for NULL, and for an unlock that
  `mutex_unlock` refuses ([Mutexes](#mutexes)). From a task only. On a recursive mutex the hook
  is `rtosal_freertos_recursive_lock`.
- **The wake has no object of its own:** it is the waiting task's notification
  `RTOSAL_FREERTOS_NOTIFY_INDEX` (0 unless defined). `rtosal_freertos_wake(task)` gives it from
  a task (`xTaskNotifyGiveIndexed()`), `rtosal_freertos_wake_from_isr(task)` from an
  interrupt; `task` is the waiting task's `TaskHandle_t`. Hand a library the one that matches
  where its hook runs. Both do nothing for NULL.
- **`rtosal_freertos_wake_self()`** gives the calling task's handle, so call it in the task
  that waits: called anywhere else it gives that context's task, and the hook would wake the
  wrong one. Before the scheduler has started it gives NULL, where FreeRTOS can tell
  (`INCLUDE_xTaskGetSchedulerState 1` or `configUSE_TIMERS 1`; without either there is no
  such check). It needs `INCLUDE_xTaskGetCurrentTaskHandle 1` or `configUSE_MUTEXES 1`
  (`RTOSAL_FREERTOS_HAS_WAKE_SELF`).
- **The wait** is `rtosal_freertos_wait(ms)`, with no object: it takes the calling task's
  notification (`ulTaskNotifyTakeIndexed()`, clearing it, so wakes don't pile up) and returns
  `true` when woken. A NULL from `wake_self()` doesn't make it spin: it still sleeps its full
  time. Its timeout rules are in [Timeouts](#timeouts).
- **Hand the lock to a library from a task**, with the scheduler running: a library that tests
  the lock when it is given one locks it then, and only a running task can wait on a mutex.

```c
static rtosal_freertos_mutex_t s_mutex;

static void lib_task(void *arg)                        /* the task that waits */
{
  TaskHandle_t self = rtosal_freertos_wake_self();     /* NULL before the scheduler runs */

  (void)arg;
  lib_set_lock(rtosal_freertos_lock, rtosal_freertos_mutex_create_static(&s_mutex));
  if (self != NULL)
  {
    lib_set_wake(rtosal_freertos_wake, self);
  }
  for (;;)
  {
    if (rtosal_freertos_wait(lib_poll()))              /* woken by the hook */
    {
      lib_wake();
    }
  }
}
```

### Timeouts

The calls with a timeout (`mutex_lock`, `recursive_mutex_lock`, `semaphore_take`,
`queue_send`, `queue_receive`, `event_flags_wait`, `thread_flags_wait`, `pool_alloc`) take
milliseconds:

- `RTOSAL_NO_WAIT` (0) tries once.
- `RTOSAL_WAIT_FOREVER` waits on `portMAX_DELAY` again and again until done, so it holds with
  `INCLUDE_vTaskSuspend 0` too, where `portMAX_DELAY` is a finite wait. Each call blocks, so
  this never spins.
- Any other value is rounded up to ticks (`configTICK_RATE_HZ`), at least one, and capped at
  the longest finite timeout, `portMAX_DELAY - 1` ticks: `0xFFFFFFFE` ticks with a 32-bit tick
  (about 49.7 days at 1 kHz, 4.97 days at 10 kHz), `0xFFFE` ticks with a 16-bit tick (65.5 s
  at 1 kHz), so a longer wait ends early. With a 64-bit tick no `uint32_t` value reaches the
  cap.
- A call waits only in a task, with the scheduler running and not suspended.
- A wait counts tick interrupts, and the first may come at once, so a wait can end up to a
  tick early.

`rtosal_freertos_wait` keeps its own rules: every `ms` is rounded up the same way, so 0 still
sleeps one tick (a poll loop never spins), and there is no "forever": `0xFFFFFFFF` ms is its
longest wait, with the same tick cap (about 49.7 days with a 32-bit tick at 1 kHz). So, when a
library's poll returns 0, `rtosal_freertos_queue_receive(q, &m, lib_poll())` returns at once,
while `rtosal_freertos_wait(lib_poll())` sleeps a tick.

Shared rules: the README's [Calls that wait](../README.md#calls-that-wait).

## Creating objects

`_create_static(&storage, ...)` creates the object in memory you give; `_create_heap(...)`
takes it from FreeRTOS's heap.

| Object | Static storage | `_create_heap` |
|---|---|---|
| Mutex | `rtosal_freertos_mutex_t` (`StaticSemaphore_t`): `xSemaphoreCreateMutexStatic()` | `xSemaphoreCreateMutex()` |
| Recursive mutex | `rtosal_freertos_recursive_mutex_t` (`StaticSemaphore_t`): `xSemaphoreCreateRecursiveMutexStatic()` | `xSemaphoreCreateRecursiveMutex()` |
| Semaphore | `rtosal_freertos_semaphore_t` (`StaticSemaphore_t`) | `xSemaphoreCreateBinary()` or `xSemaphoreCreateCounting()` |
| Queue | `rtosal_freertos_queue_t` (`StaticQueue_t`), and a `uint8_t` buffer of `item_size * length` bytes | `xQueueCreate()` |
| Thread | `rtosal_freertos_thread_t`, and a `StackType_t` stack | one `pvPortMalloc()` for the record and the stack |
| Event flags | `rtosal_freertos_event_flags_t` (`StaticEventGroup_t`) | `xEventGroupCreate()` |
| Timer | `rtosal_freertos_timer_t` | one `pvPortMalloc()` for the record |
| Memory pool | `rtosal_freertos_pool_t`, and a buffer of `rtosal_freertos_pool_word_t` | one `pvPortMalloc()` for the record and the blocks |

- **Each create gives the object, or NULL** on failure: a NULL storage, a bad argument (checked
  before FreeRTOS is called, so never an assert), or a full heap. A helper that allocated a
  block gives it back when the create fails.
- **End each object with its own pair:** `_delete_static` for `_create_static`, `_delete_heap`
  for `_create_heap`. Every delete returns `false` for NULL. After `true` the storage may be
  reused (static) or is freed (heap). A timer's delete can take several calls
  ([Timers](#timers)).
- **Give a storage to one object at a time:** FreeRTOS doesn't check, and creating again in
  storage that is in use resets the object. A thread's storage is the exception: the helper
  refuses one whose thread hasn't been deleted (NULL).
- **End an object only when no task holds it or waits on it**, and after the library has let
  go of it. FreeRTOS can't tell whether a task waits on a mutex, semaphore, queue, event-flag
  group or pool, so those deletes don't refuse.
- **What must come from the helpers:** threads, timers and pools (their records are
  OpenRTOSAL's). A mutex, semaphore, queue or event-flag group made with FreeRTOS's own calls
  works with every function that takes its handle: those handles are FreeRTOS's own types.

Shared rules: [CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

## Mutexes

- `rtosal_freertos_mutex_lock(m, ms)` is `xSemaphoreTake()` with the [timeouts](#timeouts)
  above: `true` if locked, `false` if not in time or for NULL.
  `rtosal_freertos_mutex_unlock(m)` is `xSemaphoreGive()`: `true` when done. Every mutex
  function, the recursive ones too, is for tasks only, never an interrupt.
- A FreeRTOS mutex has priority inheritance.
- A task that locks a plain mutex it already holds waits: `false` after the timeout, and
  `RTOSAL_WAIT_FOREVER` deadlocks.
- An unlock of a mutex nobody holds returns `false`.
- **The holder check.** An unlock by a task that doesn't hold the mutex trips FreeRTOS's
  assert (in `xTaskPriorityDisinherit()`), unless the build has
  `INCLUDE_xSemaphoreGetMutexHolder 1` and `configUSE_MUTEXES 1`. With both, the adapter asks
  `xSemaphoreGetMutexHolder()` first, and such an unlock (the hook's too) returns `false` when
  another task holds the mutex, at the cost of a critical section per unlock. The switch is 0
  by default upstream and 1 on ESP-IDF. A binary semaphore used as the lock has no holder, and
  its unlock still goes through.
- **Recursive mutexes** need `configUSE_RECURSIVE_MUTEXES 1`
  (`RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX`; without it none of their functions is declared):
  `xSemaphoreTakeRecursive()` and `xSemaphoreGiveRecursive()`. The holder may lock again, and
  each lock needs its own unlock; FreeRTOS counts the depth in `UBaseType_t`, unchecked. An
  unlock by a task that doesn't hold it returns `false` (FreeRTOS checks that itself). The
  storage is `rtosal_freertos_recursive_mutex_t`, the hook for a library
  `rtosal_freertos_recursive_lock`.
- Use a mutex only with the calls of its kind: mixing plain and recursive calls on one mutex
  is wrong.

```c
if (rtosal_freertos_mutex_lock(m, 50U))                  /* up to 50 ms */
{
  /* ... */
  (void)rtosal_freertos_mutex_unlock(m);
}
```

Shared rules: [MUTEXES.md](../MUTEXES.md).

## Semaphores

- **One create for both kinds:** a maximum of 1 makes a binary semaphore
  (`xSemaphoreCreateBinary*()`, given once for an initial count of 1), which is always
  available. A maximum above 1 makes a counting one (`xSemaphoreCreateCounting*()`), which
  needs `configUSE_COUNTING_SEMAPHORES 1` (`RTOSAL_FREERTOS_HAS_COUNTING_SEMAPHORE`): without
  it such a create gives NULL, and the create stays declared.
- `max` and `initial` must fit `UBaseType_t` (8 or 16 bits on some ports). `max` 0, `initial`
  above `max` or a NULL storage gives NULL.
- A give at the maximum returns `false`. `rtosal_freertos_semaphore_give_from_isr()` is the
  give for an interrupt (`xSemaphoreGiveFromISR()`, then `portYIELD_FROM_ISR()`); the give,
  take, count, create and delete are for tasks. The count is `uxSemaphoreGetCount()`, 0 for
  NULL.
- Give is `xSemaphoreGive()` and take is `xSemaphoreTake()`. The functions work on any
  `SemaphoreHandle_t`, however it was made.
- End a semaphore only when no task waits on it. Deleting one that a task waits on is
  undefined.

```c
static rtosal_freertos_semaphore_t s_sem;
SemaphoreHandle_t sem = rtosal_freertos_semaphore_create_static(&s_sem, 4U, 0U);

(void)rtosal_freertos_semaphore_give_from_isr(sem);      /* in the interrupt */
if (rtosal_freertos_semaphore_take(sem, 100U))           /* in the task */
{
  /* ... */
}
```

Shared rules: [SEMAPHORES.md](../SEMAPHORES.md).

## Queues

- A queue holds up to `length` items of `item_size` bytes each, copied in and out by value,
  first in first out: `xQueueSend()`, `xQueueReceive()`, `xQueuePeek()`.
- **Static:** the control block in `rtosal_freertos_queue_t`, the items in a `uint8_t` buffer
  of `item_size * length` bytes. **Heap:** `xQueueCreate()`.
- The static create is `xQueueCreateStatic()`, and delete is `vQueueDelete()`.
  `rtosal_freertos_queue_send_from_isr` is `xQueueSendFromISR()`, then `portYIELD_FROM_ISR()`
  (nothing on the Windows port). The functions work on any `QueueHandle_t`, however it was made.
- **Limits, else NULL**, checked before anything is allocated: `item_size` and `length` are
  `uint32_t`, not 0, and each must fit `UBaseType_t` (8 or 16 bits on some ports);
  `item_size * length` must fit `uint32_t` and `size_t` (for the heap queue, with its control
  block); the storage and buffer must not be NULL.
- A NULL queue or item makes send, `send_from_isr`, receive and peek return `false`. Peek never
  waits. The count is `uxQueueMessagesWaiting()`, 0 for NULL.
- Only `queue_send_from_isr` and `rtosal_freertos_queue_wake_from_isr` run in an interrupt;
  send, receive, peek, count, reset, create and delete are for tasks.
- **Reset** (`xQueueReset()`) only while no task is blocked sending: FreeRTOS lets one blocked
  sender send into the emptied queue.
- **The queue wake:** `rtosal_freertos_queue_wake` (from a task) and
  `rtosal_freertos_queue_wake_from_isr` (from an interrupt) take a
  `rtosal_freertos_queue_wake_t` (its `queue` and `item`) and send the item without waiting:
  when the queue is full the item is dropped, so the receiver treats any item it gets as a
  reason to poll the library. Queue wakes pile up, up to `length`. A NULL argument, queue or
  item makes it do nothing. Keep the argument and its item alive while a library holds the
  hook.
- **End a queue** only when no task is blocked on it and every library holding a queue wake on
  it has let go.
  Deleting a queue that a task waits on is undefined.

```c
typedef struct { uint8_t kind; uint32_t value; } msg_t;

static rtosal_freertos_queue_t s_queue;                  /* the control block */
static uint8_t s_items[8U * sizeof(msg_t)];              /* item_size * length bytes */
QueueHandle_t q = rtosal_freertos_queue_create_static(&s_queue, s_items,
                                                      (uint32_t)sizeof(msg_t), 8U);
msg_t m = { 1U, 42U };

(void)rtosal_freertos_queue_send(q, &m, RTOSAL_NO_WAIT); /* in a task */
(void)rtosal_freertos_queue_send_from_isr(q, &m);        /* in an interrupt */
if (rtosal_freertos_queue_receive(q, &m, RTOSAL_WAIT_FOREVER))
{
  /* ... */
}
```

Shared rules, and the queue wake's example: [QUEUES.md](../QUEUES.md).

## Threads

- **The record** (`rtosal_freertos_thread_t`) starts with FreeRTOS's `StaticTask_t`, so the
  handle is its address, and `(TaskHandle_t)&t->tcb` is the FreeRTOS task, for calls
  OpenRTOSAL doesn't wrap (core affinity, notifications at other indexes); never delete that
  task directly. The record also holds the entry, its argument, a binary semaphore given once
  when the entry has returned, and a link in the list of live threads. Its fields are
  OpenRTOSAL's. It lives in your memory (`_create_static`) or in FreeRTOS's heap
  (`_create_heap`, one `pvPortMalloc()` with the stack).
- **Create** (`xTaskCreateStatic()`) starts the thread at once, running `entry(arg)`. It gives
  NULL for a NULL storage, stack or entry, a bad stack size or priority (below), a storage
  whose thread hasn't been deleted, or when FreeRTOS refuses. The record joins the list of
  live threads before the task exists, so a new thread more urgent than its creator, which
  runs inside the create call, may call `thread_self()` and `set_priority(thread_self())` at
  once.
- **Stacks** are `StackType_t` arrays, with `stack_bytes` in bytes (the array's `sizeof`). 0,
  a size that isn't a whole number of `StackType_t`, or a word count beyond the type of
  `xTaskCreateStatic()`'s depth (`configSTACK_DEPTH_TYPE` from V11.1; `uint32_t` before, and in
  ESP-IDF's FreeRTOS) gives NULL. A stack too small for the port stays the caller's error, as
  with `xTaskCreateStatic()`.
- **Priorities** are `UBaseType_t` below `configMAX_PRIORITIES`, higher being more urgent: out
  of range gives NULL or `false`, never an assert. `thread_set_priority` is
  `vTaskPrioritySet()`.
- **Names** may be NULL; FreeRTOS copies them, up to `configMAX_TASK_NAME_LEN`.
- **When the entry returns**, the thread has ended: its joiners return, and it parks itself
  (suspended for good; a resume only parks it again).
  The entry runs inside a start function of OpenRTOSAL's, which is why it may return: a FreeRTOS
  task function that returns is a fault.
- **Join** waits on the record's semaphore, peeked and never taken, so every joiner returns,
  now and later. `false` for NULL, the calling thread itself, and before the scheduler runs.
- **Delete** is the owner's, with the pair that matches the create, after every join has
  returned (never while one waits). It stops a thread that hasn't ended with
  `vTaskSuspend()`, then `vTaskDelete()`, so the thread may hold a lock or leave data
  half-written. `false` for NULL, from the thread itself,
  before the scheduler runs, and for a record that holds no live thread (so a second delete of
  a static thread is `false`; of a heap thread it is a use of freed memory). On multi-core it
  is also `false` while a core still runs the thread: call it again later ([SMP](#smp)).
- **`thread_self()`** walks the list of live threads in a critical section: NULL in a task
  OpenRTOSAL didn't create, and before the scheduler starts.
- **Suspend and resume** are `vTaskSuspend()` and `vTaskResume()`. Resuming a thread that
  isn't suspended returns `true` and does nothing.
- **A thread nobody joins**, `rtosal_freertos_thread_create_detached(stack_bytes, entry, arg,
  priority, name)`, is `xTaskCreate(entry, name, depth, arg, priority, NULL)` and nothing
  more: no record, no semaphore, no start function. `true` if FreeRTOS created it. The entry
  runs as the task itself, so **it must not return**: it ends with `vTaskDelete(NULL)`, and
  the idle task then frees its task and stack. `thread_self()` is NULL in it, and it has no
  thread flags. The checks are `_create_heap`'s (an entry, a priority below
  `configMAX_PRIORITIES`, a non-zero whole number of `StackType_t`), and the words must fit
  `configSTACK_DEPTH_TYPE`, `xTaskCreate()`'s depth type (16 bits by default before V11): a
  stack of 65536 words or more on such a kernel gives `false` rather than one cut short. It
  needs only `configSUPPORT_DYNAMIC_ALLOCATION 1` (`RTOSAL_FREERTOS_HAS_THREAD_DETACHED`), not
  the switches of OpenRTOSAL's own threads, so it is also there on a multi-core kernel from
  before V11. It may be called before the scheduler starts.
- **Sleep:** `rtosal_freertos_sleep_ms(ms)` is `vTaskDelay()` ([Time](#time)).

```c
static rtosal_freertos_thread_t s_worker;                     /* the record */
static StackType_t s_stack[512];
rtosal_freertos_thread_t *t;

t = rtosal_freertos_thread_create_static(&s_worker, s_stack, (uint32_t)sizeof(s_stack),
                                         worker, &ctx, tskIDLE_PRIORITY + 1U, "worker");
/* ... */
(void)rtosal_freertos_thread_join(t);                         /* until worker() returned */
/* ... then, in the poll loop: */
if ((t != NULL) && rtosal_freertos_thread_delete_static(t))   /* false on multi-core: */
{                                                             /* call again later */
  t = NULL;
}
```

Shared rules: [THREADS.md](../THREADS.md).

## Time

- **`rtosal_freertos_time_ms()`** gives milliseconds from an arbitrary origin (the kernel's
  start, shifted by `configINITIAL_TICK_COUNT`; on ESP-IDF, boot), wrapping modulo 2^32, so
  `(uint32_t)(now - start) >= period` compares across the wrap. **`rtosal_freertos_time_ms64()`**
  counts from the same origin in 64 bits; it is declared with a tick of 32 bits or more
  (`RTOSAL_FREERTOS_HAS_TIME_MS64`). **`rtosal_freertos_time_ms_from_isr()`** is `time_ms` from
  an interrupt. None of them is a calendar time. The resolution is one tick.
- **How it counts.** `vTaskSetTimeOutState()` reads the tick count and FreeRTOS's count of its
  overflows together. OpenRTOSAL combines them into one count of W bits, W =
  `8 * sizeof(TickType_t) + 8 * sizeof(UBaseType_t)` (64 at most), and converts it as
  `ticks / rate * 1000 + (ticks % rate) * 1000 / rate`: no overflow, at any rate, rounded down.
  The widths come from the types, not from the configuration, since some ports fix
  `TickType_t` (the POSIX port on x86_64 has 64 bits). Nothing has to be called once per tick
  wrap.

| Tick count | `UBaseType_t` | W | Ports |
|---|---|---|---|
| 32 bits | 32 bits | 64 | Cortex-M, RP2040, RISC-V |
| 64 bits | 64 bits | 64: the tick count alone | the POSIX port on x86_64 |
| 32 bits | 16 or 8 bits | 48 or 40 (34 years or more at 1 kHz) | |
| 16 bits | 8 bits | 24 | AVR |

- **When `time_ms` jumps:** with W of 32 or more and a `configTICK_RATE_HZ` that divides 1000,
  never: it wraps cleanly modulo 2^32. Otherwise it may jump once every 2^W ticks, when the
  combined count wraps: on AVR (W = 24) every 2^24 ticks, about 4.7 hours at 1 kHz; with W of
  40 or more, after decades at 1 kHz. With a 32-bit tick and an 8- or 16-bit `UBaseType_t`,
  `time_ms64` itself spans 40 or 48 bits.
- **From an interrupt**, `time_ms_from_isr` takes `taskENTER_CRITICAL_FROM_ISR()` around
  `vTaskInternalSetTimeOutState()` (which `task.h` marks "internal use"). On V11 SMP the
  interrupt's critical section takes the kernel's ISR lock, which the tick increment takes
  too, so the read is consistent with the other core. `time_ms` and `time_ms64` are for tasks:
  `vTaskSetTimeOutState()` takes a task-level critical section.
- **On ESP-IDF** (`ESP_PLATFORM`, except its `linux` target) all three read
  `esp_timer_get_time()`, 64-bit microseconds since boot, divided by 1000; it works in any
  context. ESP-IDF's `taskENTER_CRITICAL_FROM_ISR()` only masks interrupts on one core and
  doesn't keep the other core's tick update away, so the upstream path isn't used there. On
  the `linux` target (where `esp_timer` is headers only) it is.
  So on ESP-IDF the clock moves in steps of 1 ms, not one tick, and `time_ms()` wraps cleanly
  modulo 2^32: it never jumps.

Shared rules: [TIME.md](../TIME.md).

## Event flags

- **FreeRTOS event groups.** The handle is `EventGroupHandle_t`; the static storage is
  `rtosal_freertos_event_flags_t` (`StaticEventGroup_t`, `xEventGroupCreateStatic()`), the
  heap group `xEventGroupCreate()`.
- The functions exist when `RTOSAL_FREERTOS_HAS_EVENT_FLAGS` is 1. It is 1 unless the build sets
  `configUSE_EVENT_GROUPS 0`, which a build without FreeRTOS's `event_groups.c` must do ([What's
  available](#whats-available)).
- **Usable bits** (`RTOSAL_FREERTOS_EVENT_FLAGS_BITS`): FreeRTOS keeps the top 8 bits of an
  event group for itself and asserts on them, so the mask follows the tick width:

  | Tick | `RTOSAL_FREERTOS_EVENT_FLAGS_BITS` |
  |---|---|
  | 16 bits | `0x000000FF` (8 bits) |
  | 32 bits (Cortex-M, RP2040, ESP-IDF) | `0x00FFFFFF` (24 bits) |
  | 64 bits | `0xFFFFFFFF` (FreeRTOS has 56; the API takes 32) |

  The width is read as for `time_ms64`'s gate: `configTICK_TYPE_WIDTH_IN_BITS` where the
  kernel has it, else `configUSE_16_BIT_TICKS`.
- **Set** (`xEventGroupSetBits()`) and **clear** (`xEventGroupClearBits()`): `false` for NULL,
  `bits` 0 or outside the mask, checked before FreeRTOS, which would assert. **Get**: 0 for
  NULL.
- **Wait** is `xEventGroupWaitBits()`: `false` for NULL, `bits` 0 or outside the mask, a `mode`
  bit other than `RTOSAL_FLAGS_ALL` and `RTOSAL_FLAGS_CLEAR`, or a timeout. With
  `RTOSAL_FLAGS_CLEAR`, FreeRTOS clears the bits waited for, atomically, and only on success.
  `*got` is the group's bits masked with `bits` when the condition held (before the clear); 0
  on `false`. A forever wait loops on `portMAX_DELAY`.
- **Several waiters on the same bits with `RTOSAL_FLAGS_CLEAR`:** FreeRTOS releases every waiter
  one set satisfies, then clears the bits. Other RTOSes differ: don't rely on it.
- **`rtosal_freertos_event_flags_set_from_isr` is deferred to the timer task:**
  `xEventGroupSetBitsFromISR()` queues the set (a pended function call), and the bits appear
  when the timer task runs. `true` means queued; `false` when the timer queue is full, and for
  NULL, `bits` 0 or outside the mask. It requests a switch with `portYIELD_FROM_ISR()`. It
  needs `configUSE_TIMERS 1` and `INCLUDE_xTimerPendFunctionCall 1`, and no MPU wrappers.
- **Delete** (`vEventGroupDelete()`): FreeRTOS can't tell whether a task waits (the delete
  releases waiters), so it returns `true` for any group that isn't NULL. End a group only when
  no task waits on it.
- **Contexts:** create in a task or before the scheduler starts; delete, set, clear and get in
  a task; wait in a task only; `set_from_isr` in an interrupt.

```c
#define EV_RX 0x1U
#define EV_TX 0x2U

static rtosal_freertos_event_flags_t s_events;
EventGroupHandle_t ev = rtosal_freertos_event_flags_create_static(&s_events);
uint32_t got;

(void)rtosal_freertos_event_flags_set_from_isr(ev, EV_RX);       /* in an interrupt */
if (rtosal_freertos_event_flags_wait(ev, EV_RX | EV_TX, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                     100U, &got))                 /* in a task */
{
  /* got: which of EV_RX and EV_TX were set; both are clear again */
}
```

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Timers

FreeRTOS's software timers, run by the timer task.

- **Requirements:** `configUSE_TIMERS 1`, `INCLUDE_xTimerPendFunctionCall 1`, no MPU wrappers,
  and kernel **V10.4.4 or later** (read from `tskKERNEL_VERSION_MAJOR`, `_MINOR` and
  `_BUILD`). Before V10.4.4 the timer task could queue a command to itself (a START for a late
  auto-reload timer), so the delete's marker could run before the timer was really done; on
  such a kernel no timer function is declared.
- **The record** (`rtosal_freertos_timer_t`) holds FreeRTOS's `StaticTimer_t` first, the
  callback and its argument, the period in ticks, one-shot or periodic, a state, and the
  combined tick count at the last start. Its fields are OpenRTOSAL's; the handle is its
  address. A heap timer is the same record from one `pvPortMalloc()`, so `_create_heap` also
  needs static allocation.
  The timer is a FreeRTOS timer made with `xTimerCreateStatic()` inside that record.
- **The callback runs in the timer task**, through the adapter's wrapper, which finds the
  record with `pvTimerGetTimerID()` and calls `fn(arg)`; the wrapper writes no state. What it
  may call: [The timer task](#the-timer-task).
- **Created stopped.** NULL for a NULL storage or `fn`, or a period 0 or too long.
- **Periods:** `period_ms` is rounded up to ticks, at least one, and checked in 64 bits
  against `portMAX_DELAY`: up to `0xFFFF` ticks with a 16-bit tick (65.5 s at 1 kHz); with a
  32-bit tick, every `uint32_t` period at 1 kHz or slower (at 10 kHz, up to about 4.97 days);
  with a 64-bit tick, any.
- **`start`** sends `xTimerChangePeriod(t, period, 0)`, which starts a stopped or expired timer
  and restarts a running one. The next call comes one period after the timer task takes the
  command, not after `start` returns.
- **`stop`** always sends `xTimerStop(t, 0)`, also when the record says stopped: a one-shot
  whose start the timer task hasn't taken yet would otherwise still fire. So stopping a
  stopped timer is `true` when the queue has room.
- **`set_period`:** a running timer restarts from now with the new period (a new start,
  `xTimerChangePeriod()`); a stopped one stays stopped and uses it at its next start. A
  `set_period` racing a one-shot's expiry, between the adapter's check and the command, can
  let both the old expiry and the restart run.
- **A full queue:** `start`, `stop` and `set_period` send their command without waiting and
  return `false` when the timer queue (`configTIMER_QUEUE_LENGTH`) is full: call again. The
  record changes only after the command was queued, so a `false` leaves it as it was.
- **`is_active`** (and "running" in `set_period`): the record says running, and it isn't a
  one-shot whose period has passed since its start. This can be briefly stale: it says "not
  running" early by the timer task's lag, never late; in that window `set_period` doesn't
  restart, so the queued run keeps its old period. Every call that evaluates the rule
  (`is_active`, `stop`, `start`, and `set_period` before it stores the period) latches such a
  one-shot to stopped, so it never reads as running again, also after a `set_period` with a
  longer period.
- **The start is the combined tick count** of [Time](#time) (W bits), read before the command
  is sent, and compared modulo 2^W. A one-shot first looked at 2^W ticks or more after its
  start can read as running again, for up to one period: only on ports where W is small (24
  on AVR: about 4.7 hours at 1 kHz); W is 64 on common ports.
- **Missed periods:** a late timer task runs every due expiry of a periodic timer, back to
  back (FreeRTOS's `prvReloadTimer()`).
- **After `stop`:** callbacks already due may still run after `stop` returns. A late timer
  task runs every missed period of a periodic timer back to back before it reaches the STOP,
  so several can run; the calls end once the timer task has taken it.
- **Calls on one timer must not overlap:** the caller serialises them (one task, or its own
  lock). The commands are sent outside the adapter's lock (on ESP-IDF a queue send can't run
  inside a critical section), so overlapping calls could lose a start.
- **Contexts:** every timer function is for tasks only: never an interrupt, never a timer
  callback (the timer's own included).
- The record's state is changed under the adapter's lock: a critical section, on ESP-IDF a
  file-static `portMUX_TYPE` ([ESP-IDF](#esp-idf)).

**Delete is a state machine** in the record:

1. RUNNING or STOPPED, then DELETE_REQUESTED: delete was called, nothing queued yet.
2. DELETE_QUEUED: `xTimerDelete(t, 0)` is queued.
3. MARKER_QUEUED: a marker, `xTimerPendFunctionCall(marker, t, 0, 0)`, is queued behind it.
4. RELEASED: the timer task has run the marker.

- **Each call queues whichever of the two commands are still due, each exactly once** across
  calls: under the adapter's lock it advances the state before each send, and steps it back
  if the send fails (a full queue), but only as far as DELETE_REQUESTED. Only the marker
  writes RELEASED: it can run during the send (with the caller below the timer task, or the
  timer task on another core).
- **The marker runs after the DELETE**, since the timer task's queue is first in first out and,
  from V10.4.4, the timer task never queues to itself; and after any callback in flight.
- **`_delete_static` and `_delete_heap` return `false` ("call again later") until RELEASED.**
  After `true` nothing is pending, no callback runs any more, and the storage may be reused
  (static) or is freed (heap). Keep `arg` alive until then.
- **A caller below the timer task's priority** (the usual case: the timer task is often the
  most urgent) gets `true` at once, since each send switches to the timer task. **A caller
  above it, or on another core, gets `false` until the timer task has run, and must block
  between retries:** call again from the poll loop, or after a `vTaskDelay(1)`. A busy retry
  starves the timer task, and on one core never ends.
- **Once delete has started**, `start`, `stop` and `set_period` return `false` and `is_active`
  `false`: only `delete` may follow. After `true`, no call on the timer, delete included (a
  heap timer is freed).

```c
static rtosal_freertos_timer_t s_tick;
rtosal_freertos_timer_t *t;

/* in the task that waits: a wake every 100 ms */
t = rtosal_freertos_timer_create_static(&s_tick, rtosal_freertos_wake,
                                        rtosal_freertos_wake_self(), 100U, true);
(void)rtosal_freertos_timer_start(t);
/* ... later, in the poll loop: */
if ((t != NULL) && rtosal_freertos_timer_delete_static(t))    /* false: call again later */
{
  t = NULL;                                                   /* the storage is free */
}
```

Shared rules: [TIMERS.md](../TIMERS.md).

## Thread flags

- **On OpenRTOSAL's threads only.** `rtosal_freertos_thread_flags_set(t, bits)` and
  `rtosal_freertos_thread_flags_set_from_isr(t, bits)` take the thread's record;
  `thread_flags_wait`, `_clear` and `_get` act on the calling thread, and give `false` or 0 in
  a task OpenRTOSAL didn't create. That check is `rtosal_freertos_thread_self()`: a critical
  section and a walk of the list of live threads, on every call.
- **A task notification of their own,** `RTOSAL_FREERTOS_FLAGS_INDEX`,
  `RTOSAL_FREERTOS_NOTIFY_INDEX + 1` unless defined ([Build-wide
  definitions](#build-wide-definitions)). The wake and thread flags stay apart:
  `rtosal_freertos_wait()` isn't woken by thread flags, and the wake doesn't change them. Don't
  use the flags' notification of `(TaskHandle_t)&t->tcb` for anything else.
- **Gate** (`RTOSAL_FREERTOS_HAS_THREAD_FLAGS`, `_SELF`, `_FROM_ISR`): threads, and the flags'
  index inside `configTASK_NOTIFICATION_ARRAY_ENTRIES`. With the default index outside the
  array (an array of 1 entry, say) thread flags are simply not declared; an index defined
  outside the array, or equal to the wake's, stops the build with an `#error`. **ESP-IDF's
  array has 1 entry by default,** so thread flags are off there until
  `CONFIG_FREERTOS_TASK_NOTIFICATION_ARRAY_ENTRIES` is 2 or more ([ESP-IDF](#esp-idf)).
- **32 usable bits** (`RTOSAL_FREERTOS_THREAD_FLAGS_BITS` is `0xFFFFFFFF`). `set` and `clear`
  return `false` for `bits` 0, and `set` for a NULL thread.
- **`set`** is `xTaskNotifyIndexed()` with `eSetBits`; `set_from_isr` is
  `xTaskNotifyIndexedFromISR()`, then `portYIELD_FROM_ISR()`.
- **The wait never loses a bit:** only the owner clears its flags, and the clear reports what
  it took. Each pass reads the value (`ulTaskNotifyValueClearIndexed(NULL, idx, 0)`). If the
  condition holds, then with `RTOSAL_FLAGS_CLEAR` it clears the bits waited for
  (`ulTaskNotifyValueClearIndexed(NULL, idx, bits)`, whose return gives `*got`), else `*got`
  is the value masked with `bits`, and it returns `true`. Otherwise `RTOSAL_NO_WAIT` returns
  `false`, a finite wait whose time has run out (`vTaskSetTimeOutState()`,
  `xTaskCheckForTimeOut()`) returns `false`, and any other wait blocks in
  `xTaskNotifyWaitIndexed(idx, 0, 0, NULL, remaining)`, which clears nothing, then reads
  again. It never uses `xTaskNotifyWait()`'s clear on exit, which would drop bits. Each pass
  that doesn't end blocks, so nothing spins.
- **Contexts:** `set` in a task, `set_from_isr` in an interrupt, `wait`, `clear` and `get` in
  an OpenRTOSAL thread (the calling one).
- **Not declared where threads aren't:** with the MPU wrappers, on multi-core kernels from
  before V11, or without the switches threads need.

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Memory pools

FreeRTOS has no fixed-block pool, so this one is OpenRTOSAL's own (like CMSIS-FreeRTOS's): a
free list under the adapter's lock, and a counting semaphore that counts the free blocks; an
alloc that waits, waits on the semaphore. It needs `configUSE_COUNTING_SEMAPHORES 1`, and isn't
declared under the MPU wrappers.

- **Alignment:** `RTOSAL_FREERTOS_POOL_ALIGN` (a `size_t`, an `offsetof` on the helper struct
  `rtosal_freertos_pool_align_t`) is the alignment of `rtosal_freertos_pool_word_t`, a union of
  `uint64_t` and `void *`, and so of every block: 8 where the ABI aligns `uint64_t` to 8
  (x86_64, ARM EABI, Xtensa), 4 on i386 SysV.
- **Sizes:** a block takes `RTOSAL_FREERTOS_POOL_BLOCK(block_size)` bytes: `block_size`, at
  least `sizeof(void *)` (the free list's link), rounded up to `RTOSAL_FREERTOS_POOL_ALIGN`.
  There is no per-block overhead: `RTOSAL_FREERTOS_POOL_WORDS(block_size, count)` elements of
  `rtosal_freertos_pool_word_t` hold `count` blocks. Both macros are integer constant
  expressions without casts, usable as an array's size in C and C++.
- **`pool_create_static(storage, buffer, buffer_words, block_size, count)`** gives NULL for a
  NULL storage or buffer, `block_size` or `count` 0, a `count` beyond `UBaseType_t` (the
  semaphore's count), a buffer not aligned to `RTOSAL_FREERTOS_POOL_ALIGN`, a `buffer_words`
  too small, or sizes beyond `uint32_t` or `size_t` (checked in 64 bits).
- **`pool_create_heap(block_size, count)`** takes one `pvPortMalloc()` for the record and the
  blocks, with a static semaphore inside, so it needs static allocation too.
  `pvPortMalloc()` aligns only to `portBYTE_ALIGNMENT`, so the blocks start at the first
  aligned address after the record (up to `RTOSAL_FREERTOS_POOL_ALIGN - 1` bytes of pad).
- **Blocks come out** in address order at first, then the last freed first.
- **`pool_alloc(p, ms)`** waits up to `ms` (a forever wait loops on `portMAX_DELAY`);
  `pool_alloc_from_isr` never waits. **`pool_available`** is the semaphore's count, 0 for
  NULL.
- **`pool_free`, `pool_free_from_isr`:** `false` for NULL, or a pointer that isn't a block of
  this pool (outside it, or not at a block's start), checked before any FreeRTOS call. A
  double free is undefined: the block is linked twice. (When every block was already free,
  the semaphore's give fails and free returns `false`, but the list is corrupt by then.)
- **Delete** is allowed while blocks are allocated (they become invalid). FreeRTOS can't tell
  whether a task waits in `pool_alloc`, so delete returns `true` for any pool that isn't
  NULL: end a pool only when no task waits.
- **Contexts:** create in a task or before the scheduler starts; delete, free and available in
  a task; alloc in a task only; `alloc_from_isr` and `free_from_isr` in an interrupt (they
  take the adapter's lock with `taskENTER_CRITICAL_FROM_ISR()`, on ESP-IDF with
  `taskENTER_CRITICAL_ISR()` on its `portMUX_TYPE`).

```c
static rtosal_freertos_pool_t s_pool;
static rtosal_freertos_pool_word_t s_blocks[RTOSAL_FREERTOS_POOL_WORDS(sizeof(msg_t), 8U)];

rtosal_freertos_pool_t *p = rtosal_freertos_pool_create_static(
    &s_pool, s_blocks, (uint32_t)(sizeof(s_blocks) / sizeof(s_blocks[0])),
    (uint32_t)sizeof(msg_t), 8U);
msg_t *m = (msg_t *)rtosal_freertos_pool_alloc(p, RTOSAL_NO_WAIT);   /* NULL when none free */

if (m != NULL)
{
  /* ... */
  (void)rtosal_freertos_pool_free(p, m);
}
```

Shared rules: [POOLS.md](../POOLS.md).

## calloc, free, sleep and the scheduler

- **calloc** (`RTOSAL_FREERTOS_HAS_CALLOC`: `configSUPPORT_DYNAMIC_ALLOCATION 1`, no MPU
  wrappers) is `pvPortMalloc()` and `memset()`: FreeRTOS's heap, aligned to
  `portBYTE_ALIGNMENT`, never the C library's (unless the heap is `heap_3.c`, which wraps
  `malloc()`). NULL for a count or size of 0, a product above `0xFFFFFFFF` (or `SIZE_MAX`),
  checked before FreeRTOS is called, or a full heap. **free** is `vPortFree()`; NULL does
  nothing. From a task, or `main()` before the scheduler starts.
- **Sleep** (`RTOSAL_FREERTOS_HAS_SLEEP`: `INCLUDE_vTaskDelay 1`),
  `rtosal_freertos_sleep_ms(ms)`, is `vTaskDelay()` with `ms` rounded up to ticks as the timed
  waits are, at least one, below `portMAX_DELAY`. 0 calls nothing (so it is safe anywhere,
  also with the scheduler suspended). `0xFFFFFFFF` is `vTaskDelay(portMAX_DELAY)`: the longest
  delay, still finite (`vTaskDelay()` has no "forever"). From a task, with the scheduler
  running and not suspended.
- **The scheduler** (`RTOSAL_FREERTOS_HAS_SCHEDULER`: `INCLUDE_xTaskGetSchedulerState 1` or
  `configUSE_TIMERS 1`): `rtosal_freertos_scheduler_running()` is `xTaskGetSchedulerState()`
  not being `taskSCHEDULER_NOT_STARTED`, so it is `true` also while the scheduler is suspended.
  `rtosal_freertos_scheduler_start()` calls `vTaskStartScheduler()` when it isn't running yet,
  and returns `false`: only if the start failed (no memory for the idle or timer task), on a
  port where `vTaskEndScheduler()` ends it (the POSIX port), or at once when it runs already.
  On ESP-IDF the scheduler runs before `app_main()`: running is `true`, start is `false`.

## ESP-IDF

- **The component.** This repository's folder is the ESP-IDF component `OpenRTOSAL`, with the
  FreeRTOS adapter: add it to `EXTRA_COMPONENT_DIRS`, and `REQUIRES OpenRTOSAL` in the
  component that uses it. ESP-IDF names a component after its folder, so the folder must be
  named exactly `OpenRTOSAL`. The component declares `PRIV_REQUIRES esp_timer` itself: the
  time functions read `esp_timer_get_time()`, and `esp_timer` isn't one of ESP-IDF's common
  requirements (a `MINIMAL_BUILD` project leaves it out).
- **Build-wide definitions** go in the project's `CMakeLists.txt`, with
  `idf_build_set_property(COMPILE_DEFINITIONS "..." APPEND)`
  ([Build-wide definitions](#build-wide-definitions)).
- **Time** comes from `esp_timer` (microseconds since boot), in any context ([Time](#time)).
  ESP-IDF's `linux` target uses the upstream tick count instead.
- **The adapter's lock:** ESP-IDF's FreeRTOS guards the list of live threads, the timer
  records and the pools' free lists with one file-static `portMUX_TYPE`, taken with
  `taskENTER_CRITICAL(&mux)`, and in an interrupt with `taskENTER_CRITICAL_ISR(&mux)` (there
  `vTaskSuspendAll()` stops scheduling on one core only). With `CONFIG_FREERTOS_SMP` the
  kernel's own critical sections are used, as elsewhere.
- **The holder check is on:** ESP-IDF sets `INCLUDE_xSemaphoreGetMutexHolder 1`
  ([Mutexes](#mutexes)).
- **Thread flags** need `CONFIG_FREERTOS_TASK_NOTIFICATION_ARRAY_ENTRIES` of 2 or more (1 by
  default), in menuconfig or in `sdkconfig.defaults`. An existing `sdkconfig` overrides the
  defaults: delete it, or change the value in menuconfig.
- **Timers and `event_flags_set_from_isr`** need `CONFIG_FREERTOS_USE_TIMERS`, which gives
  both `configUSE_TIMERS` and `INCLUDE_xTimerPendFunctionCall`. ESP-IDF's FreeRTOS (V10.5.1 in
  ESP-IDF v6.1) is newer than V10.4.4. The deferred event-flag set goes through
  `xTimerPendFunctionCallFromISR()` (the trace facility is off by default); either way it runs
  in the timer task.
- **24 usable event-flag bits**, with ESP-IDF's 32-bit ticks.
- **Threads nobody joins** are `xTaskCreate()`, which ESP-IDF turns into an unpinned task
  (`tskNO_AFFINITY`). ESP-IDF's `StackType_t` is a byte, so the stack's "words" are bytes, and
  its `configSTACK_DEPTH_TYPE` is `uint32_t`. A task function that returns makes ESP-IDF abort:
  end with `vTaskDelete(NULL)`.
- **Dual core:** where ESP-IDF's FreeRTOS defines `configNUMBER_OF_CORES`, every function is
  built for the dual-core ESP32 (81 `rtosal_freertos_*` functions with a notification array
  of 2, built with 0.4.0; 0.6.0's six new ones have their switches on in ESP-IDF v6.1's
  `FreeRTOSConfig.h`, but weren't built on ESP-IDF here). Older ESP-IDF versions
  (`configNUM_CORES` or `portNUM_PROCESSORS` above 1, without `configNUMBER_OF_CORES`) have no
  threads and no thread flags ([SMP](#smp)), but threads nobody joins.

## SMP

- **V11 SMP** (`configNUMBER_OF_CORES` above 1, such as the RP2040): every feature is declared.
  The adapter's lock is the kernel's critical section, which takes the kernel's locks.
- **Thread delete never waits.** It suspends the thread, then asks each core which task it
  runs (`xTaskGetCurrentTaskHandleForCore()`); while a core still runs the thread it returns
  `false` and releases nothing: call it again later, from the poll loop. Even a delete right
  after join may return `false`, once or more, until the other core has switched away,
  because the ended thread may still be on its way to parking itself. On one core this never
  happens.
- **`time_ms_from_isr`** is consistent across cores: the interrupt's critical section takes
  the kernel's ISR lock, which the tick increment takes too.
- **Timers:** a delete's marker may run on the other core while the delete is still sending
  (only the marker writes RELEASED, so that is safe). A caller on another core than the timer
  task may get `false` from a timer delete until the timer task has run: block between
  retries.
- **Thread flags** work across cores: a thread on one core is woken by sets from the other.
- **Kernels from before V11** name the core count differently (`configNUM_CORES`,
  `portNUM_PROCESSORS`) and have no per-core call. With either above 1 and no
  `configNUMBER_OF_CORES` (the old SMP branch, older ESP-IDF), `RTOSAL_FREERTOS_HAS_THREAD` is
  0: no threads and no thread flags.

## Limits

| What | Limit |
|---|---|
| A finite timeout | Rounded up to ticks, at most `portMAX_DELAY - 1` ticks: about 49.7 days with a 32-bit tick at 1 kHz (4.97 days at 10 kHz), 65.5 s with a 16-bit tick at 1 kHz; with a 64-bit tick, any `uint32_t` value. |
| `rtosal_freertos_wait` | At least one tick; at most `0xFFFFFFFF` ms, with the same tick cap. |
| Any wait | Can end up to a tick early. |
| Timer period | 1 to `portMAX_DELAY` ticks: `0xFFFF` with a 16-bit tick; every `uint32_t` ms at 1 kHz or slower with a 32-bit tick. |
| Event flags | 8, 24 or 32 bits, by tick width (`RTOSAL_FREERTOS_EVENT_FLAGS_BITS`). |
| Thread flags | 32 bits. |
| Semaphore | A maximum that fits `UBaseType_t`. |
| Recursive mutex | Depth counted in `UBaseType_t`, unchecked. |
| Queue | `item_size` and `length` each fit `UBaseType_t`; `item_size * length` fits `uint32_t` and `size_t` (heap: with the control block). |
| Thread | A stack of whole `StackType_t`, its word count within the depth's type (a detached thread: `configSTACK_DEPTH_TYPE`); a priority below `configMAX_PRIORITIES`. |
| `calloc` | `count * size` up to `0xFFFFFFFF`, and `size_t`. |
| `sleep_ms` | As a finite timeout; `0xFFFFFFFF` is `portMAX_DELAY` ticks. |
| Memory pool | `count` fits `UBaseType_t`; the block and `count` blocks fit `uint32_t` and `size_t` (heap: with the record and the pad). |
| `time_ms` | Wraps modulo 2^32 ms (about 49.7 days); may jump once every 2^W ticks ([Time](#time)). |
| One-shot timer's `is_active` | Exact only within 2^W ticks of its start (W = 64 on common ports). |

## Tests

**On FreeRTOS's POSIX port** (`tests/freertos_posix`, on Linux or WSL), with the kernel from
[FreeRTOS-Kernel](https://github.com/FreeRTOS/FreeRTOS-Kernel), V11 or later (F01-F16).
Tested with V11.3.3 and Raspberry Pi's V11.1.0+.

- F08-F12 run time (with the internal tick arithmetic on synthetic 16-, 32- and 64-bit
  ticks), event flags (with the set from an interrupt, deferred to the timer task), timers
  (with a delete from a task above the timer task: `false` until the timer task has run, also
  with a full timer queue), thread flags and memory pools.
- F13-F16 run threads nobody joins (which end with `vTaskDelete(NULL)`), calloc and free,
  sleep (0 with the scheduler suspended, where a `vTaskDelay()` would assert) and the
  scheduler's state, before and after `main()` starts it with
  `rtosal_freertos_scheduler_start()`.
- The test's `FreeRTOSConfig.h` turns on timers, `INCLUDE_xTimerPendFunctionCall` and a
  notification array of 2.
- A second build, in its own folder, adds `INCLUDE_xSemaphoreGetMutexHolder 1`: then an
  unlock of a mutex another task holds returns `false`, and the test checks that too.
- A third adds `configSTACK_DEPTH_TYPE uint16_t` (FreeRTOS's default before V11): then a
  detached thread's stack of 65536 words is refused rather than cut short, and the test
  checks that.
- The test builds its own copy of the port's `wait_for_event.c`
  (`tests/freertos_posix/wait_for_event.c`), fixed to unlock the event's mutex when a thread
  is cancelled. With the port's own, a `vTaskDelete()` of another task could hang now and then
  (a port bug; the kernel itself is untouched).

```sh
cmake -S tests/freertos_posix -B build/freertos_posix -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>
cmake --build build/freertos_posix
./build/freertos_posix/rtosal_freertos_posix
cmake -S tests/freertos_posix -B build/freertos_posix_holder -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel> -DCMAKE_C_FLAGS=-DINCLUDE_xSemaphoreGetMutexHolder=1
cmake --build build/freertos_posix_holder
./build/freertos_posix_holder/rtosal_freertos_posix
cmake -S tests/freertos_posix -B build/freertos_posix_depth16 -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel> -DCMAKE_C_FLAGS=-DconfigSTACK_DEPTH_TYPE=uint16_t
cmake --build build/freertos_posix_depth16
./build/freertos_posix_depth16/rtosal_freertos_posix
```

Each run ends with a line `... <n> checks, 0 failures` when it passes.

**On FreeRTOS's Windows port** (`tests/freertos_win32`, compiled only, on Windows):
`rtosal_freertos.c` against the `MSVC-MingW` port, with MSVC (`/W4 /WX`) and with MinGW (GCC's
full warning set as errors). That port defines `portYIELD_FROM_ISR(x)` as `return x` (V11.3.3
does), which the adapter must not expand. Tested with V11.3.3:

```sh
cmake -S tests/freertos_win32 -B build/freertos_win32 -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>
cmake --build build/freertos_win32
cmake -S tests/freertos_win32 -B build/freertos_win32_mingw -G Ninja -DCMAKE_C_COMPILER=gcc -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>
cmake --build build/freertos_win32_mingw
```

**On two cores** (`tests/freertos_pico_smp`), on a Pico W (a Pico 2 W works too: add
`-DPICO_BOARD=pico2_w`):

- A thread delete never waits: while the other core still runs the thread, delete returns
  `false`, and the test calls it again.
- A real 32-bit tick wrap (the tick count starts 10 s before it): `time_ms` and `time_ms64`
  against the hardware timer, `time_ms_from_isr` from a hardware alarm interrupt, and a
  one-shot timer across the wrap.
- Thread flags across both cores.

Build it with the [Pico SDK](https://github.com/raspberrypi/pico-sdk) and Raspberry Pi's
[FreeRTOS-Kernel](https://github.com/raspberrypi/FreeRTOS-Kernel), which has the RP2040 and
RP2350 ports (the Raspberry Pi Pico VS Code extension opens the folder too):

```sh
cmake -S tests/freertos_pico_smp -B build/freertos_pico_smp -G Ninja -DPICO_SDK_PATH=<pico-sdk> -DPICO_TOOLCHAIN_PATH=<arm-none-eabi toolchain> -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>
cmake --build build/freertos_pico_smp
```

Copy `build/freertos_pico_smp/rtosal_freertos_pico_smp.uf2` to the board (hold BOOTSEL while
plugging it in) and open its USB serial port. Every 5 seconds it prints:

```text
S01 1000 threads: 1000 joined, 1000 deleted, <c> ran on core 1; delete returned false <f> time(s), at most <m> in a row
S02 a thread spinning on core 1: delete returned false <f> time(s), then true; stopped
S03 tick wrap: <d> ms across it (hardware <h> ms), time_ms64 <m>, one-shot ok
S04 thread flags across cores: ok
<n> checks, 0 failures
PASS
```

It passes with `0 failures` and `PASS`. The `false` counts show the retry at work and depend
on timing (S02's is normally at least 1). The test's `FreeRTOSConfig.h` sets
`INCLUDE_xTimerPendFunctionCall 1`, which the Pico SDK's FreeRTOS port needs for its sync
interop and OpenRTOSAL's timers need too, `configINITIAL_TICK_COUNT` 10 s before the wrap, and
a notification array of 2.

**With the MPU wrappers** (compiled only): `rtosal_freertos.c` with `arm-none-eabi-gcc`
against the `ARM_CM4_MPU` port, once with MPU wrappers v1 and once with v2. With the wrappers,
OpenRTOSAL's FreeRTOS threads (detached ones too), thread flags, timers, pools, calloc and
free and the event-flag set from an interrupt aren't built. So it must compile, and `nm` must
list no `rtosal_freertos_thread_*`, `rtosal_freertos_timer_*` or `rtosal_freertos_pool_*`
function, no `rtosal_freertos_calloc` or `rtosal_freertos_free`, and no
`rtosal_freertos_event_flags_set_from_isr`:

```sh
arm-none-eabi-gcc -mcpu=cortex-m4 -mthumb -std=c99 -Wall -Wextra -Wundef -Werror -Isrc -I<config> -isystem <FreeRTOS-Kernel>/include -isystem <FreeRTOS-Kernel>/portable/GCC/ARM_CM4_MPU -c src/rtosal_freertos.c -o rtosal_freertos.o
arm-none-eabi-nm rtosal_freertos.o
```

`<config>` holds a `FreeRTOSConfig.h` that includes `tests/freertos_posix`'s and then sets a
32-bit tick (`configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS`),
`configMAX_SYSCALL_INTERRUPT_PRIORITY`, `configENFORCE_SYSTEM_CALLS_FROM_KERNEL_ONLY 1`, and
`configUSE_MPU_WRAPPERS_V1` 1 (v1) or 0 (v2, which also needs `configSYSTEM_CALL_STACK_SIZE`).
The kernel's folders go in with `-isystem`: with `-I`, `task.h` trips `-Wundef` on every port
but the ARMv8-M ones.

## Not tested here

The tests (`tests/freertos_posix`, F01-F16) run on FreeRTOS-Kernel V11 on its POSIX port
(V11.3.3, and Raspberry Pi's V11.1.0+): one core, a 64-bit tick at 1 kHz, and the `_from_isr`
calls made inside a critical section (the port's interrupt mask does nothing), plus a second
build with `INCLUDE_xSemaphoreGetMutexHolder 1` and a third with a 16-bit
`configSTACK_DEPTH_TYPE`. The rest:

- **On a board only:** the Pico app (`tests/freertos_pico_smp`) is built here, and its checks
  run only on a Pico W or Pico 2 W: S01 and S02 (thread delete across cores), S03 (a real
  32-bit tick wrap: `time_ms` and `time_ms64` against the hardware timer, `time_ms_from_isr`
  from a hardware alarm interrupt, a one-shot timer across the wrap) and S04 (thread flags
  across both cores). Real interrupts and `portYIELD_FROM_ISR()` run only there.
- **Only compiled:** the MPU wrappers (v1 and v2, the `ARM_CM4_MPU` port); the Windows port
  (`tests/freertos_win32`, MSVC and MinGW); ESP-IDF (a dual-core ESP32 build, with 0.4.0's
  functions; 0.6.0's new ones weren't built on ESP-IDF); and configurations with timers off,
  without
  `INCLUDE_xTimerPendFunctionCall`, with event groups off, with a notification array of 1,
  with a 16-bit tick, with a kernel version below V10.4.4, and multi-core kernels from before
  V11, each checked to declare what its gates say.
- **The time arithmetic** for 16-bit ticks, short overflow counts (W of 24, 40 or 48) and
  rates other than 1 kHz is checked on synthetic inputs (`tests/time_math_cases.h`, in the
  POSIX and host tests), not on such a port. The POSIX port's 64-bit tick never wraps.
- **Kernels before V11:** none ran here; V10.x is only compiled (ESP-IDF's V10.5.1).
