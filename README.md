# OpenRTOSAL

OpenRTOSAL is a set of small RTOS adapters. Each adapter gives you the same functions on its
RTOS: FreeRTOS, CMSIS-RTOS2, ThreadX, Zephyr, POSIX threads or Win32. It is plain C99, with one
`.h` and one `.c` file per RTOS, under the MIT license.

It is made for libraries. A library that runs in several tasks needs a **lock**. A library that
sees events, such as a Wi-Fi driver or a socket, needs a **wake**: a way to wake the task that
waits for it. With OpenRTOSAL, the library declares these two hooks with one shape, and stays
free of any RTOS. The application picks the RTOS when it hands the library an adapter's
functions. [OpenWiFiLink](https://github.com/thesourcebuild/OpenWiFiLink) uses it this way.

Each adapter has these, on every RTOS that can support them:

- the lock, the wake, and the **wait** of the task that is woken
- mutexes with a timeout, and recursive mutexes
- semaphores, binary and counting
- queues
- threads, also threads nobody joins
- monotonic time, and sleep
- event flags and thread flags
- software timers
- fixed-block memory pools
- calloc and free
- the scheduler's start, on FreeRTOS and CMSIS-RTOS2
- helpers that create each object

OpenRTOSAL allocates memory only when you ask it to: in the `_create_heap` helpers, in threads
nobody joins, and in its calloc.

[CHANGELOG.md](CHANGELOG.md) has the changes in each version, and how to upgrade.

## The three functions

Every adapter gives you the same three functions, named after its RTOS
(`rtosal_freertos_lock`, `rtosal_zephyr_wait`, ...):

| Call | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_lock(mutex, true)` | locks the mutex, waiting as long as needed | `true` once locked |
| `rtosal_<rtos>_lock(mutex, false)` | unlocks it | `true` once unlocked |
| `rtosal_<rtos>_wake(object)` | wakes the task that sleeps in `rtosal_<rtos>_wait()` | nothing; it never waits |
| `rtosal_<rtos>_wait(object, ms)`; on FreeRTOS and CMSIS-RTOS2 `rtosal_<rtos>_wait(ms)` | sleeps until woken, or until `ms` have passed | `true` if woken, `false` if the time ran out |

- The lock is one function for both directions, because a library takes it as one hook. The
  second argument says lock or unlock. It returns `false` for a NULL handle, for an RTOS
  error, and when the RTOS refuses, such as an unlock by a task that doesn't hold the mutex.
  [MUTEXES.md](MUTEXES.md) says which RTOS refuses what. Never call the lock from an interrupt.
- The wake is what you hand to a library that sees events, so that it can wake your task. The
  [Adapters](#adapters) table says if you may also call it from an interrupt.
- The wait is for your own task. On FreeRTOS and CMSIS-RTOS2 it takes no object:
  `rtosal_freertos_wait(ms)` and `rtosal_cmsis_wait(ms)` wait on the calling task's own
  notification or thread flag.

On the RTOSes, the wait rounds `ms` up to ticks, at least one. So `wait(0)` still sleeps a
tick, and a poll loop never spins. POSIX threads and Win32 have no ticks. They wait in
milliseconds, and there `wait(0)` sleeps 1 ms. The wait has no "forever". Its longest wait is
`0xFFFFFFFF` ms, about 49.7 days, if the RTOS's longest timeout allows it. It ends sooner with
a 16-bit FreeRTOS tick, with a tick faster than 1 kHz, and with Zephyr's 32-bit timeouts. Each
`docs/<rtos>.md` has the numbers.

A library declares its lock and wake hooks with these two types, from `rtosal.h`:

```c
typedef bool (*rtosal_lock_fn_t)(void *arg, bool take);  /* the lock */
typedef void (*rtosal_wake_fn_t)(void *arg);             /* the wake */
```

Every adapter's lock and wake fit these types directly, with no cast, in C and in C++. This is
why OpenRTOSAL fits any library. The lock returns a plain `bool`, not an error code, so each
library can turn `false` into its own error code.

## Example

This is FreeRTOS, with a library such as OpenWiFiLink:

```c
static rtosal_freertos_mutex_t s_mutex;               /* the lock's memory */

/* in the task that waits, once the scheduler runs: */
TaskHandle_t self = rtosal_freertos_wake_self();

owlink_set_lock(&wifi, rtosal_freertos_lock, rtosal_freertos_mutex_create_static(&s_mutex));
if (self != NULL)                                     /* NULL before the scheduler runs */
{
  owlink_pico_w_set_wake(rtosal_freertos_wake, self);
}
for (;;)
{
  if (rtosal_freertos_wait(owlink_poll(&wifi)))       /* woken by the hook */
  {
    owlink_wake(&wifi);
  }
}
```

If the helper returns NULL, `owlink_set_lock()` tries the lock, and that fails. Then it keeps no
lock and returns false. So check what it returns where a missing lock matters.

Each adapter's page, `docs/<rtos>.md`, shows this setup on its RTOS. This one is in
[docs/freertos.md](docs/freertos.md). The list of pages is under [Adapters](#adapters).

## Creating the objects

Every object has two helpers that create it. `_create_static` makes it in memory you give.
`_create_heap` makes it in memory the helper allocates. Each returns the object, or NULL if it
failed. Each has its own delete: `_delete_static` and `_delete_heap`.

```c
static rtosal_zephyr_mutex_t s_mutex;
rtosal_zephyr_mutex_t *mutex = rtosal_zephyr_mutex_create_static(&s_mutex);
```

[CREATING_OBJECTS.md](CREATING_OBJECTS.md) has the helpers for the lock and the wake on each
RTOS, the settings they need, and how to hand them to a library. It also says which objects
must come from the helpers, and how to end objects.

## Calls that wait

Some calls wait, with a time limit in milliseconds: the timed mutex lock, the semaphore take,
the queue send and receive, the event-flag and thread-flag waits, and the pool alloc.

- `RTOSAL_NO_WAIT` (0) tries once, and returns at once.
- `RTOSAL_WAIT_FOREVER` (`0xFFFFFFFF`) waits until the call succeeds.
- Any other value is a limit. On the RTOSes it is rounded up to ticks, at least one, and kept
  below the RTOS's "forever". The hosts wait in milliseconds.

Some RTOSes can end a forever wait early. Where the adapter can tell, it then waits again.
`rtosal_<rtos>_wait()` has its own rules, given above. [TIME.md](TIME.md#timeouts) and each
`docs/<rtos>.md` have the details.

## Mutexes

Besides the lock hook, every adapter has a lock with a timeout, `rtosal_<rtos>_mutex_lock(m,
ms)`, and `rtosal_<rtos>_mutex_unlock(m)`. It also has a recursive mutex, which its owner may
lock again. [MUTEXES.md](MUTEXES.md) has both, and what each RTOS does when a mutex is locked
twice or unlocked by the wrong task.

## Semaphores

A semaphore is a counter that tasks give and take. One set of functions serves both kinds: a
binary semaphore has a maximum of 1, and a counting one a higher maximum.
[SEMAPHORES.md](SEMAPHORES.md) has give, take with a timeout, count, and give from an interrupt.

## Queues

A queue holds up to `length` items of `item_size` bytes each. Items are copied in and out, first
in, first out. [QUEUES.md](QUEUES.md) has every queue function, the size limits, and the
**queue wake**: a wake hook that sends an item, so a library can wake a task that waits on its
queue.

## Threads

A thread runs an entry function of yours, and ends when that function returns. You create it,
wait until it has ended (join), then delete it. A thread nobody joins,
`rtosal_<rtos>_thread_create_detached()`, returns only whether the thread started. You don't
join or delete it: the RTOS frees what it used when it ends. On FreeRTOS and CMSIS-FreeRTOS its
entry must not return. [THREADS.md](THREADS.md) has the functions, priorities and stacks, and
[threads nobody joins](THREADS.md#threads-nobody-joins).

## Time

`rtosal_<rtos>_time_ms()` gives milliseconds from an arbitrary start, as a `uint32_t` that
wraps. Compare two times with unsigned subtraction, and the wrap does no harm.
`rtosal_<rtos>_sleep_ms(ms)` sleeps at least `ms`, and nothing wakes it early.
[TIME.md](TIME.md) has the time functions, and [sleep](TIME.md#sleep).

## Event flags

An event-flag group holds bits that tasks set and clear. A task waits, with a timeout, until any
or all of some bits are set, and can clear them as it takes them.
[EVENT_FLAGS.md](EVENT_FLAGS.md) has the functions. How many bits you can use depends on the
RTOS (`RTOSAL_<RTOS>_EVENT_FLAGS_BITS`).

## Thread flags

Thread flags are the same kind of bits, sent to one thread that OpenRTOSAL created. Other tasks
set them. Only that thread waits for them, clears them and reads them.
[EVENT_FLAGS.md](EVENT_FLAGS.md#thread-flags) has them.

## Timers

A software timer calls a function of yours once, or every period. The callback runs in a timer
task on some RTOSes and in an interrupt on others, so it must never wait.
[TIMERS.md](TIMERS.md) has the functions, where the callback runs, and how to end a timer.

## Memory pools

A memory pool hands out blocks of one size from a buffer, without the C heap and without
fragmentation. Every block is aligned for a `uint64_t` or a pointer. [POOLS.md](POOLS.md) has
the functions and the buffer sizes.

## calloc and free

`rtosal_<rtos>_calloc(count, size)` gives zeroed memory, and `rtosal_<rtos>_free(p)` gives it
back. They exist on FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32. calloc returns NULL for a
count or size of 0, for a product above `0xFFFFFFFF` (or `SIZE_MAX`), and when there is no
memory. free does nothing for NULL.

On an RTOS the memory is the RTOS's, never the C library's heap. FreeRTOS uses
`pvPortMalloc()`. CMSIS-RTOS2 makes a memory pool of one block from the kernel, and uses
Zephyr's system heap on Zephyr's layer. The hosts use `calloc()`. Each `docs/<rtos>.md` has the
settings and the cost.

## The scheduler

On FreeRTOS and CMSIS-RTOS2, `rtosal_<rtos>_scheduler_running()` says whether the scheduler
has started. It is also `true` while the scheduler is suspended or locked.
`rtosal_<rtos>_scheduler_start()` starts it. It returns only if the start failed or the
scheduler already runs, and then it returns `false`.

CMSIS-RTOS2 also has `rtosal_cmsis_scheduler_init()`, which calls `osKernelInitialize()` while
the kernel is still inactive. Start-up code calls it before it creates anything. On Zephyr's
CMSIS layer the kernel runs before `main()`. There, running and init are `true`, and start is
`false`. The hosts have nothing to start: `RTOSAL_PTHREAD_HAS_SCHEDULER` and
`RTOSAL_WIN32_HAS_SCHEDULER` are 0.

## Adapters

The hooks and the wait:

| RTOS | Header | Lock (`arg`) | Wake (`arg`) | Wait | Wake from an interrupt |
|---|---|---|---|---|---|
| FreeRTOS (V10.4.0+) | [rtosal_freertos.h](src/rtosal_freertos.h) | `SemaphoreHandle_t` | `TaskHandle_t` (notification `RTOSAL_FREERTOS_NOTIFY_INDEX`) | `rtosal_freertos_wait(ms)` | `rtosal_freertos_wake_from_isr` |
| CMSIS-RTOS2 | [rtosal_cmsis.h](src/rtosal_cmsis.h) | `osMutexId_t` | `osThreadId_t` (flag `RTOSAL_CMSIS_WAKE_FLAG`) | `rtosal_cmsis_wait(ms)` | the same wake |
| ThreadX | [rtosal_threadx.h](src/rtosal_threadx.h) | `rtosal_threadx_mutex_t *` | `rtosal_threadx_wake_t *` (a semaphore, ceiling 1) | `rtosal_threadx_wait(wake, ms)` | the same wake |
| Zephyr | [rtosal_zephyr.h](src/rtosal_zephyr.h) | `rtosal_zephyr_mutex_t *` | `rtosal_zephyr_wake_t *` (a semaphore, limit 1) | `rtosal_zephyr_wait(wake, ms)` | the same wake |
| POSIX threads | [rtosal_pthread.h](src/rtosal_pthread.h) | `rtosal_pthread_mutex_t *` | `rtosal_pthread_wake_t *` | `rtosal_pthread_wait(wake, ms)` | (host) |
| Win32 | [rtosal_win32.h](src/rtosal_win32.h) | `rtosal_win32_mutex_t *` | an auto-reset event `HANDLE` | `rtosal_win32_wait(event, ms)` | (host) |

The handles that the other functions take. Each `_create_static` or `_create_heap` helper
returns one. A recursive mutex has the same handle type as a mutex.

| RTOS | Mutex | Semaphore | Queue | Thread |
|---|---|---|---|---|
| FreeRTOS | `SemaphoreHandle_t` | `SemaphoreHandle_t` | `QueueHandle_t` | `rtosal_freertos_thread_t *` |
| CMSIS-RTOS2 | `osMutexId_t` | `osSemaphoreId_t` | `osMessageQueueId_t` | `rtosal_cmsis_thread_t *` |
| ThreadX | `rtosal_threadx_mutex_t *` | `rtosal_threadx_semaphore_t *` | `rtosal_threadx_queue_t *` | `rtosal_threadx_thread_t *` |
| Zephyr | `rtosal_zephyr_mutex_t *` | `rtosal_zephyr_semaphore_t *` | `rtosal_zephyr_queue_t *` | `rtosal_zephyr_thread_t *` |
| POSIX threads | `rtosal_pthread_mutex_t *` | `rtosal_pthread_semaphore_t *` | `rtosal_pthread_queue_t *` | `rtosal_pthread_thread_t *` |
| Win32 | `rtosal_win32_mutex_t *` | `rtosal_win32_semaphore_t *` | `rtosal_win32_queue_t *` | `rtosal_win32_thread_t *` |

| RTOS | Event flags | Timer | Memory pool |
|---|---|---|---|
| FreeRTOS | `EventGroupHandle_t` | `rtosal_freertos_timer_t *` | `rtosal_freertos_pool_t *` |
| CMSIS-RTOS2 | `osEventFlagsId_t` | `rtosal_cmsis_timer_t *` | `rtosal_cmsis_pool_t *` |
| ThreadX | `rtosal_threadx_event_flags_t *` | `rtosal_threadx_timer_t *` | `rtosal_threadx_pool_t *` |
| Zephyr | `rtosal_zephyr_event_flags_t *` | `rtosal_zephyr_timer_t *` | `rtosal_zephyr_pool_t *` |
| POSIX threads | `rtosal_pthread_event_flags_t *` | `rtosal_pthread_timer_t *` | `rtosal_pthread_pool_t *` |
| Win32 | `rtosal_win32_event_flags_t *` | `rtosal_win32_timer_t *` | `rtosal_win32_pool_t *` |

Each adapter has its own page, with its setup, the settings each function needs, where each
function may be called, and its limits. What each adapter requires:

| RTOS | Page | Requires |
|---|---|---|
| FreeRTOS | [docs/freertos.md](docs/freertos.md) | V10.4.0 or later; V10.4.4 or later for timers. `configUSE_TASK_NOTIFICATIONS 1` (FreeRTOS's default; 0 is an `#error`). A build without FreeRTOS's `event_groups.c` defines `configUSE_EVENT_GROUPS 0`. |
| CMSIS-RTOS2 | [docs/cmsis.md](docs/cmsis.md) | On Zephyr's CMSIS layer: Zephyr 4.2 or later for thread flags, 4.5.1 or later for timers with `CONFIG_SMP`, and Zephyr's system heap (`CONFIG_HEAP_MEM_POOL_SIZE` above 0) for memory pools. CMSIS-FreeRTOS without `configUSE_OS2_TIMER` or without event flags: `RTOSAL_CMSIS_NO_TIMERS` or `RTOSAL_CMSIS_NO_EVENT_FLAGS` ([Setup](docs/cmsis.md#setup)). |
| ThreadX | [docs/threadx.md](docs/threadx.md) | Time and timers need ThreadX's timer (no `TX_NO_TIMER`). |
| Zephyr | [docs/zephyr.md](docs/zephyr.md) | Zephyr 4.3 or later, with `CONFIG_EVENTS`, for event flags and thread flags; 4.5.1 or later for timers with `CONFIG_SMP`. |
| POSIX threads | [docs/posix.md](docs/posix.md) | A build for the host, or a cross build for Linux or macOS, where CMake finds POSIX threads; `_POSIX_C_SOURCE 200809L` in a strict C99 build ([Building](#building)). |
| Win32 | [docs/win32.md](docs/win32.md) | Windows Vista or later (`_WIN32_WINNT` `0x0600` or above, where a build defines it). |

A function that your configuration can't support isn't declared. Calling it is then a compile
error with GCC 14 or later, Clang 16 or later, and C++. With older GCC or Clang, or with MSVC
compiling C, it is a warning ("implicit declaration") and then a link error.

**Gate macros** say which functions an adapter declares. They are named
`RTOSAL_<RTOS>_HAS_<FEATURE>`, and each is defined as 0 or 1. Each `docs/<rtos>.md` lists them,
with the settings they need.

The CMSIS-RTOS2 adapter sees only `cmsis_os2.h`, not the layer's configuration. So it leaves out
only what its build-wide definitions rule out, and on Zephyr's layer what the Zephyr version and
the system heap rule out. Its lock, wake and wait, and its mutex, semaphore and queue functions,
are always declared. Where the layer can't support them, they give NULL or `false` at run time.
[docs/cmsis.md](docs/cmsis.md#whats-available) has the details.

## Building

### With CMake

Add the folder, then link the adapter's library from your target:

```cmake
add_subdirectory(<OpenRTOSAL>)
target_link_libraries(app PRIVATE rtosal_freertos)
```

The libraries are `rtosal_<name>`, with the alias `OpenRTOSAL::<name>`. `<name>` is `freertos`,
`cmsis`, `threadx` or `zephyr`. A build for the host, or a cross build for Linux, macOS or
Windows, also has `pthread` where CMake finds POSIX threads (it links the threads library), and
`win32` on Windows. A bare-metal build, such as the Pico SDK's, has neither. They are
INTERFACE libraries, so the adapter compiles in your target, with your RTOS's include paths and
configuration.

Link it from one compiled target only: the executable, or a library that links it `PRIVATE`.
INTERFACE libraries may pass it on. **A compiled library that links it `PUBLIC` or `INTERFACE`
compiles it twice,** silently, as two copies that may be configured differently. Two libraries
that both add OpenRTOSAL share one set of targets.

### With ESP-IDF

This folder is an ESP-IDF component named `OpenRTOSAL`, with the FreeRTOS adapter. Add the
folder to `EXTRA_COMPONENT_DIRS`, and write `REQUIRES OpenRTOSAL` in the component that uses it.

ESP-IDF names a component after its folder, so the folder must be named exactly `OpenRTOSAL`.
GitHub's "Download ZIP" unpacks to `OpenRTOSAL-main`: rename it. Two libraries that use it share
the one component. The component requires `esp_timer` itself (`PRIV_REQUIRES esp_timer`), for
the time functions.

### With Zephyr

In the application's `CMakeLists.txt`:

```cmake
target_sources(app PRIVATE <OpenRTOSAL>/src/rtosal_zephyr.c)
target_include_directories(app PRIVATE <OpenRTOSAL>/src)
```

For the CMSIS-RTOS2 adapter on Zephyr's CMSIS layer, add `rtosal_cmsis.c` the same way. Also add
the include path below, because Zephyr gives `cmsis_os2.h` only to its own library
(`tests/zephyr_cmsis` does this):

```cmake
target_include_directories(app PRIVATE ${ZEPHYR_BASE}/include/zephyr/portability)
```

### By hand

Add `src/rtosal_<name>.c` to the build, and `src/` to the include paths.

For POSIX threads in a strict C99 build, a file that includes `rtosal_pthread.h` must define
`_POSIX_C_SOURCE 200809L` before any include.

### C++

`rtosal.h` and every adapter's header wrap their declarations in `extern "C"`. So C++ code can
include them and call the adapters directly.

### Settings for the whole build

Some adapters have settings of their own, which you define for the whole build, never for one
file. They must reach the adapter's `.c` file. Some of them decide which functions the header
declares, so every file must see the same value.

- FreeRTOS has two: [Build-wide definitions](docs/freertos.md#build-wide-definitions).
- CMSIS-RTOS2 has several: [Setup](docs/cmsis.md#setup).
- POSIX threads has one, optional: [Setup](docs/posix.md#setup).
- ThreadX, Zephyr and Win32 have none.

## Tests

The host test, `tests/test_rtosal_threads.c`, runs the host's adapter under real threads: Win32
on Windows, and POSIX threads elsewhere. It checks each feature, on objects that the helpers
made. A C++ file checks that the host's header works from C++ with no casts. Run it with the
`desktop` preset:

```sh
cmake --preset desktop
cmake --build --preset desktop
ctest --preset desktop
```

It ends with `<n> checks, 0 failures` when it passes. On Linux, ctest also runs the host test
a second time with the POSIX mutex's other timed lock (the one macOS uses), and a test of the
POSIX mutex at the C library's limit of recursive locks. On Linux, macOS or WSL, the
`sanitize` preset runs them under AddressSanitizer and UndefinedBehaviorSanitizer.
[docs/posix.md](docs/posix.md#tests) lists what the host test checks (R01 to R35).

The other tests run the RTOS adapters on hosted ports of their RTOS, or only compile them. They
are not part of the default ctest, because each needs the RTOS's sources. A run that passes ends
with a line `... <n> checks, 0 failures`. Each test's page has its commands:

- Zephyr on `native_sim` (`tests/zephyr`): the Zephyr adapter in six configurations.
  [docs/zephyr.md](docs/zephyr.md#tests).
- CMSIS-RTOS2 on Zephyr's CMSIS layer (`tests/zephyr_cmsis`, also on `native_sim`): every CMSIS
  function linked against the layer, and most of them run. [docs/cmsis.md](docs/cmsis.md#tests).
- CMSIS-RTOS2, compiled seven ways against CMSIS 6 and CMSIS-RTX: the build-wide definitions.
  [docs/cmsis.md](docs/cmsis.md#tests).
- FreeRTOS on its POSIX port (`tests/freertos_posix`): F01 to F16, in three builds.
  [docs/freertos.md](docs/freertos.md#tests).
- FreeRTOS on its Windows port (`tests/freertos_win32`): compiled only, with MSVC and MinGW.
  [docs/freertos.md](docs/freertos.md#tests).
- FreeRTOS on two cores (`tests/freertos_pico_smp`), on a Pico W: thread delete across cores, a
  real tick wrap, and thread flags across cores. [docs/freertos.md](docs/freertos.md#tests).
- FreeRTOS with the MPU wrappers: compiled only, to check what is left out.
  [docs/freertos.md](docs/freertos.md#tests).
- ThreadX on its Linux port (`tests/threadx_linux`): X01 to X13, in two programs.
  [docs/threadx.md](docs/threadx.md#tests).
- POSIX threads under ThreadSanitizer, the macOS code path on Linux, and a cross build for
  arm64 Linux. [docs/posix.md](docs/posix.md#tests).

## Adding an RTOS

1. Write `src/rtosal_<name>.h` and `src/rtosal_<name>.c`. Include `rtosal.h`, which brings
   `<stdbool.h>` and `<stdint.h>`, and the RTOS's own headers only. The `.c` may also include
   OpenRTOSAL's internal `src/rtosal_time_math.h`. It does the tick arithmetic (ticks to
   milliseconds, a tick count combined with its overflow count, a one-shot timer's expiry),
   and it isn't part of the API.
2. Write [the three functions](#the-three-functions), with the same names and arguments. The
   lock waits as long as it takes, returns `false` for NULL and for an RTOS error, and is never
   taken from an interrupt. The wake returns at once. The wait rounds up, and never spins.
3. Where the RTOS can do them, write the functions of each topic page, with the same names,
   arguments and rules. Each topic page lists them. Every object gets its four creation
   helpers ([CREATING_OBJECTS.md](CREATING_OBJECTS.md)). Also write threads nobody joins,
   [calloc and free](#calloc-and-free), `sleep_ms` and, where the RTOS has a scheduler to start,
   [the scheduler functions](#the-scheduler).
4. Name the types after the RTOS, such as `rtosal_<name>_mutex_t`, `rtosal_<name>_wake_t` and
   the queue wake's `rtosal_<name>_queue_wake_t`. Define `RTOSAL_<NAME>_EVENT_FLAGS_BITS`,
   `RTOSAL_<NAME>_THREAD_FLAGS_BITS`, `RTOSAL_<NAME>_POOL_ALIGN` and
   `RTOSAL_<NAME>_POOL_WORDS(block_size, count)`.
5. Write the `_from_isr` functions only where the RTOS has interrupts.
6. Calls that wait take `RTOSAL_NO_WAIT`, `RTOSAL_WAIT_FOREVER` or milliseconds
   ([Calls that wait](#calls-that-wait)).
7. Each function returns NULL or `false` when it fails. A function that the RTOS's
   configuration can't support isn't declared. Add a gate macro `RTOSAL_<NAME>_HAS_<FEATURE>`
   for each feature, defined as 0 or 1.
8. Keep the header's comments short. The file comment has at most 12 lines: what the adapter
   covers, how to build it, and where its docs are. Each function, type or gate macro has at
   most two lines: what it does, what it returns, and where it may be called.
9. Write `docs/<name>.md`: the setup, the gates and the settings they need, where each function
   may be called, the limits, and what isn't tested.
10. Add rows to the tables in this README and in the topic pages. Add the INTERFACE library to
    [CMakeLists.txt](CMakeLists.txt), and a test where it can run.

## License

MIT: see [LICENSE](LICENSE).
