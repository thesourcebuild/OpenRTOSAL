# OpenRTOSAL

Small RTOS adapters with the same functions on every RTOS: FreeRTOS, CMSIS-RTOS2, ThreadX,
Zephyr, POSIX threads and Win32. Plain C99, one file pair per RTOS, MIT. It allocates memory
only in the `_create_heap` helpers, the threads nobody joins and its calloc, if you use them.

Each adapter has a library's **lock** and **wake** hooks and the **wait** of the task that is
woken; mutexes with a timeout, and recursive mutexes; semaphores, binary and counting;
queues; threads, also ones nobody joins; monotonic time and sleep; event flags and thread
flags; software timers; fixed-block memory pools; calloc and free; the scheduler's start
(FreeRTOS, CMSIS-RTOS2); and helpers that create the objects, on every RTOS that can support
them.

A library that may be used from several tasks takes a lock hook; a library that sees events
(a Wi-Fi driver, a socket) can take a wake hook to signal the task that waits for it. With
OpenRTOSAL the library declares its hooks with one shape and stays RTOS-free; the
application picks the RTOS by handing it the adapters.
[OpenWiFiLink](https://github.com/thesourcebuild/OpenWiFiLink) uses it this way.

Each version's changes, and how to upgrade: [CHANGELOG.md](CHANGELOG.md).

## The three functions

Every adapter gives you the same three functions, named after its RTOS
(`rtosal_freertos_lock`, `rtosal_zephyr_wait`, ...):

| Call | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_lock(mutex, true)` | locks the mutex, waiting as long as needed | `true` once locked |
| `rtosal_<rtos>_lock(mutex, false)` | unlocks it | `true` once unlocked |
| `rtosal_<rtos>_wake(object)` | wakes the task that sleeps in `rtosal_<rtos>_wait()` | nothing; it never waits |
| `rtosal_<rtos>_wait(object, ms)`; on FreeRTOS and CMSIS-RTOS2 `rtosal_<rtos>_wait(ms)` | sleeps until woken, or until `ms` have passed | `true` if woken, `false` if the time ran out |

- **The lock is one function for both directions** (the second argument says lock or
  unlock), because a library takes it as one hook. It returns `false` for a NULL handle, an
  RTOS error, or a mutex the RTOS says the caller may not lock or unlock (such as an unlock
  by a task that doesn't hold it; [MUTEXES.md](MUTEXES.md) says which RTOS refuses what).
  Never call it from an interrupt.
- **The wake** is what you hand to a library that sees events, such as a Wi-Fi driver, so it
  can wake your task. Which context may call it (a task, an interrupt) is in the
  [Adapters](#adapters) table.
- **The wait** is for your own task. On FreeRTOS and CMSIS-RTOS2 it takes no object,
  `rtosal_freertos_wait(ms)` and `rtosal_cmsis_wait(ms)`: it waits on the calling task's own
  notification or thread flag. On the RTOSes, milliseconds are rounded up to ticks, at least
  one, so `wait(0)` still sleeps a tick instead of spinning; POSIX threads and Win32 have no
  ticks and wait in milliseconds, where `wait(0)` sleeps 1 ms. It has no "forever":
  `0xFFFFFFFF` ms is its longest wait, about 49.7 days, as far as the RTOS's longest timeout
  allows (with a 16-bit FreeRTOS tick, a tick faster than 1 kHz, or Zephyr's 32-bit timeouts
  it ends sooner: `docs/<rtos>.md`).

**Why this fits any library:** a library declares its lock and wake hooks with these two
types (`rtosal.h` names them):

```c
typedef bool (*rtosal_lock_fn_t)(void *arg, bool take);  /* the lock */
typedef void (*rtosal_wake_fn_t)(void *arg);             /* the wake */
```

Every adapter then passes in directly, with no cast, in C and C++. The lock returns a plain
`bool` rather than an error enum, so each library can turn `false` into its own error code.

## Example

With FreeRTOS, for a library such as OpenWiFiLink:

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

If the helper returns NULL, `owlink_set_lock()`'s trial lock fails: it keeps no lock and
returns false, so check what it returns where a missing lock matters. Each adapter's page,
`docs/<rtos>.md`, shows this setup on its RTOS ([docs/freertos.md](docs/freertos.md) for
this one; the list is under [Adapters](#adapters)).

## Creating the objects

Every object has two helpers that create it: `_create_static` in memory you give, and
`_create_heap` in memory the helper allocates. Each returns the object, or NULL if it
failed, and each has its own way to end the object: `_delete_static` and `_delete_heap`.

```c
static rtosal_zephyr_mutex_t s_mutex;
rtosal_zephyr_mutex_t *mutex = rtosal_zephyr_mutex_create_static(&s_mutex);
```

**[CREATING_OBJECTS.md](CREATING_OBJECTS.md)** has the helpers for the lock and the wake on
each RTOS, the settings they need, how to hand them to a library, which objects must come
from the helpers, and the rules for ending objects.

## Calls that wait

The calls that wait with a time limit (the timed mutex lock, the semaphore take, the queue
send and receive, the event-flag and thread-flag waits, the pool alloc) take that limit in
milliseconds: `RTOSAL_NO_WAIT` (0) tries once and returns at once, `RTOSAL_WAIT_FOREVER`
(`0xFFFFFFFF`) waits until done, and any other value is rounded up to ticks on the RTOSes
(the hosts wait in milliseconds), at least one, and kept below the RTOS's "forever". Where
an RTOS can end a forever wait early, the adapter waits again where it can tell.
`rtosal_<rtos>_wait()` keeps its own rules, above. The details per RTOS are in
[QUEUES.md](QUEUES.md#timeouts) and each `docs/<rtos>.md`.

## Mutexes

Besides the hook-shaped lock, every adapter has a lock with a timeout,
`rtosal_<rtos>_mutex_lock(m, ms)` / `rtosal_<rtos>_mutex_unlock(m)`, and a recursive mutex,
which its owner may lock again. **[MUTEXES.md](MUTEXES.md)** has both, what each RTOS does
when a mutex is locked twice or unlocked by the wrong task, and OpenRTOSAL's own mutex on
POSIX threads and Win32.

## Semaphores

One set of functions for binary and counting semaphores: a binary semaphore is one whose
maximum is 1. Give, take with a timeout, count, and (on the RTOSes, not the hosts) give from
an interrupt. **[SEMAPHORES.md](SEMAPHORES.md)** has them.

## Queues

A queue holds up to `length` items of `item_size` bytes each, copied in and out by value,
first in first out:

```c
typedef struct { uint8_t kind; uint32_t value; } msg_t;

static rtosal_freertos_queue_t s_queue;              /* the control block */
static uint8_t s_items[8U * sizeof(msg_t)];          /* room for 8 items */
QueueHandle_t q = rtosal_freertos_queue_create_static(&s_queue, s_items, sizeof(msg_t), 8U);
msg_t m = { 1U, 42U };

(void)rtosal_freertos_queue_send(q, &m, RTOSAL_NO_WAIT);           /* in one task */
if (rtosal_freertos_queue_receive(q, &m, RTOSAL_WAIT_FOREVER))     /* in another */
{
  /* ... */
}
```

**[QUEUES.md](QUEUES.md)** has every queue function (send from an interrupt, peek, count,
reset), the limits on each RTOS, and the **queue wake**: a wake hook that sends an item, so a
task that waits on its own queue is also woken by a library.

## Threads

A thread runs an entry function of yours and ends when that function returns. You create it
in your memory or the helper's, wait until it has ended (join), then delete it. Other
functions give the calling thread's handle, change the priority (each RTOS's own numbers),
and suspend and resume a thread. **[THREADS.md](THREADS.md)** has the life of a thread, the
functions, priorities and stacks on each RTOS, and where threads may be created.

A thread nobody joins, `rtosal_<rtos>_thread_create_detached(stack_bytes, entry, arg,
priority, name)` (FreeRTOS, CMSIS-RTOS2, POSIX threads, Win32), keeps no record: it returns
only whether the thread started, and the RTOS frees what it used when it ends. On FreeRTOS and
CMSIS-FreeRTOS its entry must not return (it ends with `vTaskDelete(NULL)` or
`osThreadExit()`); [THREADS.md](THREADS.md#threads-nobody-joins) has the rest.

## Time

`rtosal_<rtos>_time_ms()` gives milliseconds from an arbitrary origin as a `uint32_t` that
wraps modulo 2^32, so a poll loop times things with unsigned subtraction:

```c
uint32_t start = rtosal_freertos_time_ms();

/* ... later, in the poll loop: */
if ((uint32_t)(rtosal_freertos_time_ms() - start) >= 500U)    /* 500 ms have passed */
{
  /* ... */
}
```

Where the RTOS has a count that wide, `rtosal_<rtos>_time_ms64()` counts in 64 bits, and the
RTOS adapters have `rtosal_<rtos>_time_ms_from_isr()` for interrupts. It is not a calendar
time. **[TIME.md](TIME.md)** has the wrap rule, the resolution, and the tick rates that are
exact on each RTOS.

`rtosal_<rtos>_sleep_ms(ms)` (FreeRTOS, CMSIS-RTOS2, POSIX threads, Win32) sleeps at least
`ms`, rounded up to ticks as the timed waits are; 0 doesn't wait, and `0xFFFFFFFF` asks for
the longest delay the RTOS has. Unlike the wait, nothing wakes it early
([TIME.md](TIME.md#sleep)).

## Event flags

An event-flag group holds bits that tasks set and clear. A task waits, with a timeout, until
any (`RTOSAL_FLAGS_ANY`) or all (`RTOSAL_FLAGS_ALL`) of some bits are set, and with
`RTOSAL_FLAGS_CLEAR` clears the bits it waited for as it takes them. How many bits are usable
depends on the RTOS (`RTOSAL_<RTOS>_EVENT_FLAGS_BITS`): 24 on FreeRTOS with 32-bit ticks and
on CMSIS-FreeRTOS, 31 on CMSIS-RTX and Zephyr's CMSIS layer, 32 on ThreadX, Zephyr and the
hosts.

```c
#define EV_RX 0x1U
#define EV_TX 0x2U

static rtosal_freertos_event_flags_t s_events;
EventGroupHandle_t ev = rtosal_freertos_event_flags_create_static(&s_events);
uint32_t got;

(void)rtosal_freertos_event_flags_set(ev, EV_RX);                   /* in one task */
if (rtosal_freertos_event_flags_wait(ev, EV_RX | EV_TX, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                     100U, &got))                    /* in another */
{
  /* got: which of EV_RX and EV_TX were set; both are clear again */
}
```

**[EVENT_FLAGS.md](EVENT_FLAGS.md)** has the functions, the set from an interrupt, and what
each RTOS does when several tasks wait on the same bits.

## Thread flags

Thread flags are the same kind of bits, sent to one thread that OpenRTOSAL created:
`rtosal_<rtos>_thread_flags_set(t, bits)` (and `_set_from_isr` on the RTOSes), while the
thread itself waits for them, clears them and reads them with `thread_flags_wait`,
`thread_flags_clear` and `thread_flags_get`, with the event flags' modes. On FreeRTOS they use
a task notification of their own (`RTOSAL_FREERTOS_FLAGS_INDEX`), on CMSIS-RTOS2 the thread's
flags beside the wake's. **[EVENT_FLAGS.md](EVENT_FLAGS.md)** has them too.

## Timers

A software timer calls a function of yours, of the type `rtosal_timer_fn_t` in `rtosal.h`,
once or every period. It is created stopped; `start` starts or restarts it, `stop` stops it,
`set_period` changes its period, and `is_active` says whether it runs. A wake adapter has the
callback's shape, so a timer can wake the task that waits:

```c
static rtosal_freertos_timer_t s_tick;
rtosal_freertos_timer_t *t;

/* in the task that waits: a wake every 100 ms */
t = rtosal_freertos_timer_create_static(&s_tick, rtosal_freertos_wake,
                                        rtosal_freertos_wake_self(), 100U, true);
(void)rtosal_freertos_timer_start(t);
```

The callback runs in a timer task on some RTOSes and in an interrupt on others (Zephyr), so it
must never wait. **[TIMERS.md](TIMERS.md)** has where it runs on each RTOS and what it may
call, what can still run after `stop`, and the rules for delete (on FreeRTOS a timer delete
may return `false`: call it again later).

## Memory pools

A memory pool hands out blocks of one size from a buffer, without the C heap and without
fragmentation: `rtosal_<rtos>_pool_alloc(p, ms)` with a timeout (and `_alloc_from_isr` on the
RTOSes), `pool_free` and `pool_available`. Every block is aligned to
`RTOSAL_<RTOS>_POOL_ALIGN`, the alignment of a union of `uint64_t` and `void *`, and
`RTOSAL_<RTOS>_POOL_WORDS(block_size, count)` gives a static buffer's size:

```c
static rtosal_freertos_pool_t s_pool;
static rtosal_freertos_pool_word_t s_blocks[RTOSAL_FREERTOS_POOL_WORDS(sizeof(msg_t), 8U)];

rtosal_freertos_pool_t *p = rtosal_freertos_pool_create_static(
    &s_pool, s_blocks, (uint32_t)(sizeof(s_blocks) / sizeof(s_blocks[0])),
    (uint32_t)sizeof(msg_t), 8U);
msg_t *m = (msg_t *)rtosal_freertos_pool_alloc(p, RTOSAL_NO_WAIT);   /* NULL when none free */
```

A free checks that the pointer is one of the pool's blocks. **[POOLS.md](POOLS.md)** has the
functions, the buffer sizes and each RTOS's pools.

## calloc and free

`rtosal_<rtos>_calloc(count, size)` gives zeroed memory, and `rtosal_<rtos>_free(p)` gives it
back (NULL does nothing), on FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32. It returns NULL
for a count or size of 0, a product above `0xFFFFFFFF` (or `SIZE_MAX`), or no memory. The
memory is the RTOS's, never the C library's heap on an RTOS: FreeRTOS's `pvPortMalloc()`; on
CMSIS-RTOS2 a memory pool of one block from the kernel (refused from `0x7FFFFFF1` bytes on),
or Zephyr's system heap on Zephyr's layer; `calloc()` on the hosts. Each `docs/<rtos>.md`
has its settings and cost.

## The scheduler

On FreeRTOS and CMSIS-RTOS2, `rtosal_<rtos>_scheduler_running()` says whether the scheduler
has started (also while it is suspended or locked), and `rtosal_<rtos>_scheduler_start()`
starts it: it returns only if the start failed or the scheduler runs already, with `false`.
CMSIS-RTOS2 also has `rtosal_cmsis_scheduler_init()`, `osKernelInitialize()` while the kernel
is still inactive, which start-up code calls before it creates anything. On Zephyr's CMSIS
layer the kernel runs before `main()`: running and init are `true`, start is `false`. The
hosts have nothing to start (`RTOSAL_PTHREAD_HAS_SCHEDULER` and `RTOSAL_WIN32_HAS_SCHEDULER`
are 0).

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

The handles the other functions take (each `_create_static` / `_create_heap` helper returns
one). A recursive mutex has the same handle type as a mutex.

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

Each adapter's page has its setup, the settings each function needs, where each function may
be called, and its limits. The requirements:

| RTOS | Page | Requires |
|---|---|---|
| FreeRTOS | [docs/freertos.md](docs/freertos.md) | V10.4.0 or later; V10.4.4 or later for timers. `configUSE_TASK_NOTIFICATIONS 1` (FreeRTOS's default; 0 is an `#error`). A build without FreeRTOS's `event_groups.c` defines `configUSE_EVENT_GROUPS 0`. |
| CMSIS-RTOS2 | [docs/cmsis.md](docs/cmsis.md) | On Zephyr's CMSIS layer: Zephyr 4.2 or later for thread flags, 4.5.1 or later for timers with `CONFIG_SMP`, and Zephyr's system heap (`CONFIG_HEAP_MEM_POOL_SIZE` above 0) for memory pools. CMSIS-FreeRTOS without `configUSE_OS2_TIMER` or without event flags: `RTOSAL_CMSIS_NO_TIMERS` or `RTOSAL_CMSIS_NO_EVENT_FLAGS` ([Building](#building)). |
| ThreadX | [docs/threadx.md](docs/threadx.md) | Time and timers need ThreadX's timer (no `TX_NO_TIMER`). |
| Zephyr | [docs/zephyr.md](docs/zephyr.md) | Zephyr 4.3 or later, with `CONFIG_EVENTS`, for event flags and thread flags; 4.5.1 or later for timers with `CONFIG_SMP`. |
| POSIX threads | [docs/posix.md](docs/posix.md) | A build for the host, or a cross build for Linux or macOS, where CMake finds POSIX threads; `_POSIX_C_SOURCE 200809L` in a strict C99 build ([Building](#building)). |
| Win32 | [docs/win32.md](docs/win32.md) | Windows Vista or later (`_WIN32_WINNT` `0x0600` or above, where a build defines it). |

**A function the configuration can't support isn't declared,** so calling it is an error with
GCC 14+, Clang 16+ and C++; elsewhere (older GCC or Clang, MSVC compiling C) a warning
("implicit declaration") and then a link error. Gate macros, `RTOSAL_<RTOS>_HAS_<FEATURE>`,
each defined as 0 or 1, say which functions an adapter declares; each `docs/<rtos>.md` lists
them with the settings they need. The CMSIS-RTOS2 adapter sees only `cmsis_os2.h`, not the
layer's configuration: it leaves out only what build-wide definitions
(`RTOSAL_CMSIS_NO_THREADS`, `RTOSAL_CMSIS_NO_TIMERS`, `RTOSAL_CMSIS_NO_EVENT_FLAGS`, the
control-block sizes) and, on Zephyr's layer, the Zephyr version and system heap rule out. Its
lock, wake and wait and its mutex, semaphore and queue functions are always declared, and give
NULL or `false` at run time where the layer's configuration can't support them.

## Building

- **CMake:** `add_subdirectory(<OpenRTOSAL>)`, then link `rtosal_<name>` (alias
  `OpenRTOSAL::<name>`): `freertos`, `cmsis`, `threadx`, `zephyr`, and, in a build for the
  host or a cross build for Linux, macOS or Windows (not a bare-metal one, such as the Pico
  SDK's), `pthread` (with the threads library) and `win32`. They are INTERFACE libraries, so the
  adapter compiles in your target with your RTOS's include paths and configuration.
  **Link it from one compiled target:** the executable, or a library with `PRIVATE`;
  INTERFACE libraries may pass it on. A compiled library that links it `PUBLIC` or
  `INTERFACE` compiles it twice, silently, as two copies that may be configured
  differently. Two libraries that both add OpenRTOSAL share one set of targets.
- **ESP-IDF:** this folder is a component, `OpenRTOSAL`, with the FreeRTOS adapter: add it
  to `EXTRA_COMPONENT_DIRS` and `REQUIRES OpenRTOSAL` in the component that uses it.
  ESP-IDF names a component after its folder, so the folder must be named exactly
  `OpenRTOSAL` (GitHub's "Download ZIP" unpacks to `OpenRTOSAL-main`: rename it). Two
  libraries that use it share the one component. The component requires `esp_timer` itself
  (`PRIV_REQUIRES esp_timer`), for the time functions.
- **Zephyr:** `target_sources(app PRIVATE <OpenRTOSAL>/src/rtosal_zephyr.c)` and
  `target_include_directories(app PRIVATE <OpenRTOSAL>/src)`.
- **Zephyr with the CMSIS-RTOS2 adapter** (`rtosal_cmsis.c` on Zephyr's CMSIS layer): also
  `target_include_directories(app PRIVATE ${ZEPHYR_BASE}/include/zephyr/portability)`,
  because Zephyr gives `cmsis_os2.h` only to its own library (`tests/zephyr_cmsis` does
  this).
- **By hand:** add `src/rtosal_<name>.c` and `src/` to the build.
- **POSIX threads in a strict C99 build:** a file that includes `rtosal_pthread.h` defines
  `_POSIX_C_SOURCE 200809L` before any include.
- **C++:** `rtosal.h` and every adapter's header wrap their declarations in `extern "C"`, so
  C++ code includes them and calls the adapters directly.

These settings are definitions for the whole build, not for one file: they must reach the
adapter's `.c`, and some decide which functions the header declares, so every file must see
the same value.

- `RTOSAL_FREERTOS_NOTIFY_INDEX`: the task notification the FreeRTOS wake uses (0 unless
  defined; below `configTASK_NOTIFICATION_ARRAY_ENTRIES`, else an `#error`). Under ESP-IDF:
  `idf_build_set_property(COMPILE_DEFINITIONS "RTOSAL_FREERTOS_NOTIFY_INDEX=1" APPEND)`.
- `RTOSAL_FREERTOS_FLAGS_INDEX`: the task notification FreeRTOS thread flags use
  (`RTOSAL_FREERTOS_NOTIFY_INDEX + 1` unless defined). Defined, it must be below
  `configTASK_NOTIFICATION_ARRAY_ENTRIES` and differ from `RTOSAL_FREERTOS_NOTIFY_INDEX`, else
  an `#error`; the default outside the array leaves thread flags out
  ([docs/freertos.md](docs/freertos.md#build-wide-definitions)).
- `RTOSAL_CMSIS_WAKE_FLAG`: the thread flag the CMSIS-RTOS2 wake uses (`0x1` unless defined).
  It must be a single bit below bit 31, else an `#error`, and that bit isn't available as a
  CMSIS thread flag (`RTOSAL_CMSIS_THREAD_FLAGS_BITS` leaves it out).
- `RTOSAL_CMSIS_RTX`: on CMSIS-RTX. The adapter then uses RTX's own control-block types from
  `rtx_os.h` and skips its owner check before an unlock (RTX refuses that unlock itself).
- `RTOSAL_CMSIS_THREAD_CB_SIZE` and `RTOSAL_CMSIS_SEMAPHORE_CB_SIZE`: the control-block sizes
  of a static CMSIS thread, on layers other than RTX and Zephyr's. Define both or neither
  (one alone is an `#error`); they decide the layout of `rtosal_cmsis_thread_storage_t`.
  Without them `rtosal_cmsis_thread_create_static` isn't declared.
- `RTOSAL_CMSIS_TIMER_CB_SIZE` and `RTOSAL_CMSIS_POOL_CB_SIZE`: the control-block sizes, in
  bytes, of a static CMSIS timer and memory pool, on layers other than RTX and Zephyr's. They
  decide the layout of `rtosal_cmsis_timer_storage_t` and `rtosal_cmsis_pool_storage_t`;
  without them `rtosal_cmsis_timer_create_static` and `rtosal_cmsis_pool_create_static`
  aren't declared. The sizes for each layer are in
  [CREATING_OBJECTS.md](CREATING_OBJECTS.md).
- `RTOSAL_CMSIS_NO_THREADS`: no CMSIS thread or thread-flag functions, all but
  `rtosal_cmsis_thread_create_detached` (which needs only `osThreadNew()`). Needed on
  CMSIS-FreeRTOS built with `configUSE_OS2_THREAD_SUSPEND_RESUME 0` ([THREADS.md](THREADS.md)).
- `RTOSAL_CMSIS_NO_TIMERS`: no CMSIS timer functions. Needed on a layer without timers, such
  as CMSIS-FreeRTOS built without `configUSE_OS2_TIMER`.
- `RTOSAL_CMSIS_NO_EVENT_FLAGS`: no CMSIS event-flag functions. Needed on a layer without
  event flags, such as CMSIS-FreeRTOS built without FreeRTOS's `event_groups.c`.
- `RTOSAL_CMSIS_EVENT_FLAGS_BITS`: the usable CMSIS event-flag bits, `0x7FFFFFFF` on RTX and
  Zephyr's layer and `0x00FFFFFF` elsewhere (CMSIS-FreeRTOS's 24 bits) unless defined; define
  it for a layer with other limits.

## Tests

`tests/test_rtosal_threads.c` runs the host's adapter (Win32 on Windows, POSIX threads
elsewhere) under real threads, on objects the helpers made:

- **R01-R07, the lock, the wake and the wait:** the lock excludes (four threads, an exact
  total, on a mutex in static memory and on one from the heap), a wake before the wait, no
  wake (false after its time), a wait of 0 blocks for a moment, wakes don't pile up, a wake
  from another thread, NULL handles.
- **R08:** every creation helper of the lock and the wake.
- **R09-R12, queues:** first in first out, peek, count, reset, the size limits, each kind
  of timeout, four producers and one consumer with an exact sum, the queue wake.
- **R13-R16, threads:** the entry and its argument, join (twice, and two joiners at once),
  `self()`, priorities, delete of a running thread (`false`, then `true` after join), delete
  and join from inside the thread, NULL handles; suspend and resume on Win32.
- **R17-R20:** the timed lock (a raw `pthread_mutex_t` or `SRWLOCK` is refused), the
  recursive mutex, semaphores, and R01 again on a recursive mutex.
- **R21, time:** `time_ms` and `time_ms64` agree, never go back and follow a 200 ms sleep;
  the wrap rule across 2^32; OpenRTOSAL's internal tick arithmetic on synthetic inputs
  (`tests/time_math_cases.h`).
- **R22-R23, event flags:** set, get, clear; any, all and clear waits and what they report; a
  failed all-and-clear poll clears nothing; timeouts; waiters woken by other threads; delete
  `false` while they wait.
- **R24-R25, timers:** a one-shot runs once (and stays stopped after a longer `set_period`), a
  periodic one repeats and is never early, no call after `stop` (which waits for a call in
  flight), `set_period` on running and stopped timers, delete `false` from the callback, no
  call after delete.
- **R26, thread flags:** waits woken by the main thread, a second wait for bits already set,
  an all-and-clear poll with half the bits that leaves them set, a timeout, `false` and 0 in a
  thread OpenRTOSAL didn't create.
- **R27, memory pools:** every block handed out once, aligned and apart, then NULL; foreign
  and misaligned pointers refused; an alloc woken by a free; delete `false` while it waits.
- **R28:** a wake adapter as a timer callback, and the gate macros (checked when compiled).
- **R29, threads nobody joins:** 100 run with their argument, see `self()` NULL and no
  thread flags, and end leaving nothing behind (the `sanitize` preset's leak check); a set
  stack size; a NULL entry and a bad priority refused; on Linux, with the main thread under
  `SCHED_BATCH`, a detached and a heap thread at its own priority start (inherited).
- **R30, calloc and free:** zeroed, also memory used before; counts and sizes of 0 and
  products above 32 bits give NULL; `free(NULL)`.
- **R31, sleep:** 0 returns at once; 50 ms is never under 50 ms on `time_ms64`.
- **R32, Win32:** the semaphore's, queue's and event flags' timeouts and the sleep are never
  early on the performance counter, in microseconds; a 64 MiB stack (detached and heap
  threads) is reserved, not committed; a thread asked for 16 KiB of stack can still use
  512 KiB.

A C++ file compiles the host header's helpers, hooks, queue wake and thread entry with no
casts, a wake as a timer callback, the event-flag, timer and pool handles, a detached thread
with a C++ entry, calloc, free and sleep.

```sh
cmake --preset desktop
cmake --build --preset desktop
ctest --preset desktop
```

On Linux, macOS or WSL the `sanitize` preset runs it under ASan and UBSan. ThreadSanitizer
(on a WSL kernel with high ASLR entropy, run it under `setarch $(uname -m) -R` as here):

```sh
gcc -std=c99 -g -O1 -fsanitize=thread -Isrc tests/test_rtosal_threads.c src/rtosal_pthread.c -lpthread -o tsan
setarch $(uname -m) -R ./tsan
```

The POSIX adapter's macOS code path (relative waits) runs on Linux too, built with
`-D__APPLE__` and `tests/apple_on_linux`, a stand-in for macOS's
`pthread_cond_timedwait_relative_np()` ([docs/posix.md](docs/posix.md#not-tested-here) has the
command).

It ends with `<n> checks, 0 failures` when it passes.

The RTOS adapters run on hosted ports of their RTOS, outside the default ctest because each
needs the RTOS's sources. Each run ends with a line `... <n> checks, 0 failures` when it
passes.

- **Zephyr** on `native_sim`, in a Zephyr workspace (`west`). Six builds: `prj.conf` has a
  heap, heap threads, `rtosal_zephyr_thread_self` and `CONFIG_EVENTS`; `heap_off.conf` and
  `no_mem_pool.conf` build without a heap, where every `_create_heap` helper (the heap
  thread's too) isn't declared; `no_custom_data.conf` builds without
  `CONFIG_THREAD_CUSTOM_DATA`, where `rtosal_zephyr_thread_self` (and the thread-flag calls
  on the calling thread) isn't declared; `no_events.conf` builds without `CONFIG_EVENTS`,
  where the event-flag and thread-flag functions aren't declared; `timeout32.conf` builds
  with 32-bit timeouts (`CONFIG_TIMEOUT_64BIT=n`) at 10 kHz. R20-R26 run time, event flags,
  thread flags, timers, memory pools, the `_from_isr` functions in a `k_timer`'s expiry (an
  interrupt), and long waits: with `timeout32.conf`, a wait far above `INT32_MAX / 2` ticks
  still waits, and a timer period above it is refused. The run's `BUILD` line shows which
  functions the build has, and it ends with `OPENRTOSAL ZEPHYR: <n> checks, 0 failures`.

  ```sh
  west build -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr -d build/rtosal
  ./build/rtosal/zephyr/zephyr.exe -stop_at=60
  west build -p always -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr -d build/rtosal_heap_off -- -DEXTRA_CONF_FILE=heap_off.conf
  ./build/rtosal_heap_off/zephyr/zephyr.exe -stop_at=60
  ```

  `no_mem_pool.conf`, `no_custom_data.conf`, `no_events.conf` and `timeout32.conf` build and
  run the same way.

- **CMSIS-RTOS2 on Zephyr's CMSIS layer** (`tests/zephyr_cmsis`, also with `west` on
  `native_sim`): the build links every CMSIS adapter function against Zephyr's layer, with
  the full warning set as errors. The run checks that a queue whose size a layer's 32-bit
  arithmetic would wrap gives NULL before any CMSIS call, then runs on the layer: time, event
  flags, timers, thread flags (in a thread OpenRTOSAL creates, set from the system workqueue
  and from a `k_timer` interrupt), static and heap memory pools, threads nobody joins, calloc
  and free (8-byte aligned), sleep and the kernel's state. It must print
  `OPENRTOSAL ZEPHYR CMSIS: <n> checks, 0 failures`. Without the Zephyr SDK, `native_sim`
  builds with the host's GCC: `export ZEPHYR_TOOLCHAIN_VARIANT=host` first.

  ```sh
  west build -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr_cmsis -d build/rtosal_cmsis
  ./build/rtosal_cmsis/zephyr/zephyr.exe -stop_at=20
  ```

  Three more builds, each in its own folder: `-- -DRTOSAL_CMSIS_NO_THREADS=ON` (no thread
  functions but the detached create, for every file); `-- -DEXTRA_CONF_FILE=timeout32.conf`
  (32-bit timeouts at 10 kHz: the long-wait cap, and `rtosal_cmsis_wait()` rounding up to
  whole milliseconds); and `-- -DCONFIG_HEAP_MEM_POOL_SIZE=0` (no system heap: the pool
  functions and calloc aren't declared).

- **FreeRTOS** on its POSIX port (Linux or WSL), with the kernel from
  [FreeRTOS-Kernel](https://github.com/FreeRTOS/FreeRTOS-Kernel), V11 or later (F01-F16).
  F08-F12 run time (with the internal tick arithmetic on synthetic 16-, 32- and 64-bit
  ticks), event flags (with the set from an interrupt, deferred to the timer task), timers
  (with a delete from a task above the timer task: `false` until the timer task has run, also
  with a full timer queue), thread flags and memory pools; F13-F16 run threads nobody joins
  (which end with `vTaskDelete(NULL)`), calloc and free, sleep (0 with the scheduler
  suspended, where a `vTaskDelay()` would assert) and the scheduler's state, before and after
  `main()` starts it with `rtosal_freertos_scheduler_start()`. The test's `FreeRTOSConfig.h`
  turns on timers, `INCLUDE_xTimerPendFunctionCall` and a notification array of 2. A second
  build, in its own folder, adds `INCLUDE_xSemaphoreGetMutexHolder 1`: then an unlock of a
  mutex another task holds returns `false`, and the test checks that too. A third adds
  `configSTACK_DEPTH_TYPE uint16_t` (FreeRTOS's default before V11): then a detached thread's
  stack of 65536 words is refused rather than cut short, and the test checks that. Tested
  with V11.3.3 and Raspberry Pi's V11.1.0+. The test builds its own
  copy of the port's `wait_for_event.c` (`tests/freertos_posix/wait_for_event.c`), fixed to
  unlock the event's mutex when a thread is cancelled: with the port's own, a `vTaskDelete()`
  of another task could hang now and then (a port bug; the kernel itself is untouched).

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

- **FreeRTOS on its Windows port** (`tests/freertos_win32`, compiled only, on Windows):
  `rtosal_freertos.c` against the `MSVC-MingW` port, with MSVC (`/W4 /WX`) and with MinGW
  (GCC's full warning set as errors). That port defines `portYIELD_FROM_ISR(x)` as
  `return x` (V11.3.3 does), which the adapter must not expand. Tested with V11.3.3:

  ```sh
  cmake -S tests/freertos_win32 -B build/freertos_win32 -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>
  cmake --build build/freertos_win32
  cmake -S tests/freertos_win32 -B build/freertos_win32_mingw -G Ninja -DCMAKE_C_COMPILER=gcc -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>
  cmake --build build/freertos_win32_mingw
  ```

- **FreeRTOS on two cores** (`tests/freertos_pico_smp`), on a Pico W (a Pico 2 W works too:
  add `-DPICO_BOARD=pico2_w`). It checks that a thread delete never waits: while the other
  core still runs the thread, delete returns `false`, and the test calls it again. It also
  runs a real 32-bit tick wrap (the tick count starts 10 s before it): `time_ms` and
  `time_ms64` against the hardware timer, `time_ms_from_isr` from a hardware alarm interrupt,
  and a one-shot timer across the wrap; and thread flags across both cores. Build it
  with the [Pico SDK](https://github.com/raspberrypi/pico-sdk) and Raspberry Pi's
  [FreeRTOS-Kernel](https://github.com/raspberrypi/FreeRTOS-Kernel), which has the RP2040
  and RP2350 ports (the Raspberry Pi Pico VS Code extension opens the folder too):

  ```sh
  cmake -S tests/freertos_pico_smp -B build/freertos_pico_smp -G Ninja -DPICO_SDK_PATH=<pico-sdk> -DPICO_TOOLCHAIN_PATH=<arm-none-eabi toolchain> -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>
  cmake --build build/freertos_pico_smp
  ```

  Copy `build/freertos_pico_smp/rtosal_freertos_pico_smp.uf2` to the board (hold BOOTSEL
  while plugging it in) and open its USB serial port. Every 5 seconds it prints:

  ```text
  S01 1000 threads: 1000 joined, 1000 deleted, <c> ran on core 1; delete returned false <f> time(s), at most <m> in a row
  S02 a thread spinning on core 1: delete returned false <f> time(s), then true; stopped
  S03 tick wrap: <d> ms across it (hardware <h> ms), time_ms64 <m>, one-shot ok
  S04 thread flags across cores: ok
  <n> checks, 0 failures
  PASS
  ```

  It passes with `0 failures` and `PASS`. The `false` counts show the retry at work and
  depend on timing (S02's is normally at least 1). The test's `FreeRTOSConfig.h` sets
  `INCLUDE_xTimerPendFunctionCall 1`, which the Pico SDK's FreeRTOS port needs for its
  sync interop and OpenRTOSAL's timers need too, `configINITIAL_TICK_COUNT` 10 s before the
  wrap, and a notification array of 2.

- **FreeRTOS with the MPU wrappers** (compiled only): `rtosal_freertos.c` with
  `arm-none-eabi-gcc` against the `ARM_CM4_MPU` port, once with MPU wrappers v1 and once
  with v2. With the wrappers OpenRTOSAL's FreeRTOS threads (detached ones too), thread
  flags, timers, pools, calloc and free and event-flag set from an interrupt aren't built, so
  it must compile, and `nm` must list no `rtosal_freertos_thread_*`, `rtosal_freertos_timer_*`
  or `rtosal_freertos_pool_*` function, no `rtosal_freertos_calloc` or `rtosal_freertos_free`,
  and no `rtosal_freertos_event_flags_set_from_isr`:

  ```sh
  arm-none-eabi-gcc -mcpu=cortex-m4 -mthumb -std=c99 -Wall -Wextra -Wundef -Werror -Isrc -I<config> -isystem <FreeRTOS-Kernel>/include -isystem <FreeRTOS-Kernel>/portable/GCC/ARM_CM4_MPU -c src/rtosal_freertos.c -o rtosal_freertos.o
  arm-none-eabi-nm rtosal_freertos.o
  ```

  `<config>` holds a `FreeRTOSConfig.h` that includes `tests/freertos_posix`'s and then
  sets a 32-bit tick (`configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS`),
  `configMAX_SYSCALL_INTERRUPT_PRIORITY`, `configENFORCE_SYSTEM_CALLS_FROM_KERNEL_ONLY 1`,
  and `configUSE_MPU_WRAPPERS_V1` 1 (v1) or 0 (v2, which also needs
  `configSYSTEM_CALL_STACK_SIZE`). The kernel's folders go in with `-isystem`: with `-I`,
  `task.h` trips `-Wundef` on every port but the ARMv8-M ones.

- **ThreadX** on its Linux port (64-bit, Linux or WSL), with the sources from
  [eclipse-threadx/threadx](https://github.com/eclipse-threadx/threadx). Two programs:
  `rtosal_threadx_linux` (X01-X07, X09-X13) and `rtosal_threadx_linux_nocheck` (X08: the
  adapter built with `TX_DISABLE_ERROR_CHECKING`, where only its own checks refuse a thread
  join, delete or priority change in `tx_application_define()`). X09-X13 run time (across a
  real 32-bit clock wrap through `tx_time_set()`), event flags, timers (whose callbacks find
  their records through ThreadX's `_tx_timer_expired_timer_ptr`), thread flags and block
  pools, also in `tx_application_define()`. Each program exits 0 only with no failure.

  ```sh
  cmake -S tests/threadx_linux -B build/threadx_linux -DTHREADX_PATH=<threadx>
  cmake --build build/threadx_linux
  ./build/threadx_linux/rtosal_threadx_linux
  ./build/threadx_linux/rtosal_threadx_linux_nocheck
  ```

- **CMSIS-RTOS2, compiled** with the full warning set against `cmsis_os2.h`
  ([ARM-software/CMSIS_6](https://github.com/ARM-software/CMSIS_6), `CMSIS/RTOS2/Include`),
  seven ways: with the thread, timer and pool control-block sizes; without them (then
  `rtosal_cmsis_thread_create_static`, `rtosal_cmsis_timer_create_static`,
  `rtosal_cmsis_pool_create_static` and their deletes aren't defined); with
  `RTOSAL_CMSIS_NO_THREADS`; with `RTOSAL_CMSIS_NO_TIMERS`; with
  `RTOSAL_CMSIS_NO_EVENT_FLAGS`; against CMSIS-RTX's own header
  ([ARM-software/CMSIS-RTX](https://github.com/ARM-software/CMSIS-RTX), tested with 5.9.1)
  with `RTOSAL_CMSIS_RTX`; and with both `RTOSAL_CMSIS_RTX` and `RTOSAL_CMSIS_NO_THREADS`.
  Any sizes do for the first; RTX needs nothing more (its `RTE_Components.h` is only
  included when `_RTE_` is defined).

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
  `osThreadTerminate`, `osThreadSuspend` and `osThreadResume` (it lists `osThreadNew`, for
  the detached create); after the `RTOSAL_CMSIS_NO_TIMERS` build no `osTimer` function, and
  after the `RTOSAL_CMSIS_NO_EVENT_FLAGS` build no `osEventFlags` function.

- **A cross build for Linux** (on Linux or WSL), configured and built with the host's CMake
  and `aarch64-linux-gnu-gcc`: it must make the `pthread` target and build the host test
  (not run, unless the host can run ARM binaries):

  ```sh
  cmake -S . -B build/aarch64 -G Ninja -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++
  cmake --build build/aarch64
  ```

## Adding an RTOS

1. `src/rtosal_<name>.h` / `.c`, including `rtosal.h` (which brings `<stdbool.h>` and
   `<stdint.h>`) and the RTOS's own headers only. The `.c` may also include OpenRTOSAL's
   internal `src/rtosal_time_math.h` (ticks to milliseconds, a tick count combined with its
   overflow count, a one-shot timer's expiry), which isn't part of the API.
2. The three functions above, with the same names and arguments: the lock waits as long as
   it takes, returns `false` for NULL and for an RTOS error, and is never taken from an
   interrupt; the wake returns at once; the wait rounds up and never spins. Then, where the
   RTOS can do it, the functions of the topic files, with the same names, arguments and
   rules:
   - the creation helpers for the mutex and, if the wake needs an object, for the wake:
     `rtosal_<name>_mutex_create_static(&storage)` / `rtosal_<name>_mutex_delete_static(m)`
     and `rtosal_<name>_mutex_create_heap()` / `rtosal_<name>_mutex_delete_heap(m)`, with
     the storage types `rtosal_<name>_mutex_t` / `rtosal_<name>_wake_t`
     ([CREATING_OBJECTS.md](CREATING_OBJECTS.md));
   - `mutex_lock(m, ms)` and `mutex_unlock(m)`; the recursive mutex: its four creation
     helpers, `recursive_mutex_lock`, `recursive_mutex_unlock` and `recursive_lock`
     ([MUTEXES.md](MUTEXES.md));
   - semaphores: their four creation helpers, `semaphore_give`, `semaphore_give_from_isr`
     (where the RTOS has interrupts), `semaphore_take` and `semaphore_count`
     ([SEMAPHORES.md](SEMAPHORES.md));
   - queues: their four creation helpers, `queue_send`, `queue_send_from_isr`,
     `queue_receive`, `queue_peek` (where the RTOS has one), `queue_count`, `queue_reset`,
     and the queue wake `queue_wake` with its argument type `rtosal_<name>_queue_wake_t`
     ([QUEUES.md](QUEUES.md));
   - threads: their four creation helpers, `thread_join`, `thread_self`,
     `thread_set_priority`, `thread_suspend` and `thread_resume`
     ([THREADS.md](THREADS.md));
   - time: `time_ms`, `time_ms64` where the RTOS has a count that wide, and
     `time_ms_from_isr` where it has interrupts ([TIME.md](TIME.md));
   - event flags: their four creation helpers, `event_flags_set`, `event_flags_set_from_isr`,
     `event_flags_clear`, `event_flags_get` and `event_flags_wait`, with the usable bits in
     `RTOSAL_<NAME>_EVENT_FLAGS_BITS` ([EVENT_FLAGS.md](EVENT_FLAGS.md));
   - thread flags: `thread_flags_set`, `thread_flags_set_from_isr`, `thread_flags_wait`,
     `thread_flags_clear` and `thread_flags_get`, with `RTOSAL_<NAME>_THREAD_FLAGS_BITS`
     ([EVENT_FLAGS.md](EVENT_FLAGS.md));
   - timers: their four creation helpers, `timer_start`, `timer_stop`, `timer_set_period` and
     `timer_is_active` ([TIMERS.md](TIMERS.md));
   - memory pools: their four creation helpers, `pool_alloc`, `pool_alloc_from_isr`,
     `pool_free`, `pool_free_from_isr` and `pool_available`, with `RTOSAL_<NAME>_POOL_ALIGN`
     and `RTOSAL_<NAME>_POOL_WORDS(block_size, count)` ([POOLS.md](POOLS.md));
   - threads nobody joins: `thread_create_detached` ([THREADS.md](THREADS.md)); `calloc` and
     `free` ([calloc and free](#calloc-and-free)); `sleep_ms` ([TIME.md](TIME.md)); and, where
     the RTOS has a scheduler to start, `scheduler_running` and `scheduler_start`
     ([The scheduler](#the-scheduler));
   - a gate macro `RTOSAL_<NAME>_HAS_<FEATURE>` for each of these features, defined as 0 or
     1.

   The `_from_isr` functions exist only where the RTOS has interrupts.

   Calls that wait take `RTOSAL_NO_WAIT`, `RTOSAL_WAIT_FOREVER` or milliseconds. Each
   function returns NULL (or `false`) on failure; one the RTOS's configuration can't support
   isn't declared. The header's comments stay short: a file comment of at most 12 lines
   (what the adapter covers, how to build it, where its docs are), and at most two lines per
   function, type or gate macro (what it does, what it returns, where it may be called).
3. A `docs/<name>.md` page (setup, gates and the settings they need, where each function may
   be called, limits, what isn't tested), rows in the tables above and in the topic files,
   the INTERFACE library in [CMakeLists.txt](CMakeLists.txt), and a test where it can run.

## License

MIT: see [LICENSE](LICENSE).
