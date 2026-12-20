# OpenRTOSAL

Small RTOS adapters with the same functions on every RTOS: FreeRTOS, CMSIS-RTOS2, ThreadX,
Zephyr, POSIX threads and Win32. Plain C99, one file pair per RTOS, MIT. It allocates memory
only in the `_create_heap` helpers, if you use them.

Each adapter has a library's **lock** and **wake** hooks and the **wait** of the task that is
woken; mutexes with a timeout, and recursive mutexes; semaphores, binary and counting;
queues; threads; and helpers that create all of these.

A library that may be used from several tasks takes a lock hook; a library that sees events
(a Wi-Fi driver, a socket) can take a wake hook to signal the task that waits for it. With
OpenRTOSAL the library declares its hooks with one shape and stays RTOS-free; the
application picks the RTOS by handing it the adapters.
[OpenWiFiLink](https://github.com/thesourcebuild/OpenWiFiLink) uses it this way.

## The three functions

Every adapter gives you the same three functions, named after its RTOS
(`rtosal_freertos_lock`, `rtosal_zephyr_wait`, ...):

| Call | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_lock(mutex, true)` | locks the mutex, waiting as long as needed | `true` once locked |
| `rtosal_<rtos>_lock(mutex, false)` | unlocks it | `true` once unlocked |
| `rtosal_<rtos>_wake(object)` | wakes the task that sleeps in `rtosal_<rtos>_wait()` | nothing; it never waits |
| `rtosal_<rtos>_wait(object, ms)` | sleeps until woken, or until `ms` have passed | `true` if woken, `false` if the time ran out |

- **The lock is one function for both directions** (the second argument says lock or
  unlock), because a library takes it as one hook. It returns `false` for a NULL handle, an
  RTOS error, or a mutex the RTOS says the caller may not lock or unlock (such as an unlock
  by a task that doesn't hold it; [MUTEXES.md](MUTEXES.md) says which RTOS refuses what).
  Never call it from an interrupt.
- **The wake** is what you hand to a library that sees events, such as a Wi-Fi driver, so it
  can wake your task. Which context may call it (a task, an interrupt) is in the
  [Adapters](#adapters) table.
- **The wait** is for your own task. On FreeRTOS and CMSIS-RTOS2 it takes no object: it
  waits on the calling task's own notification or flag. Milliseconds are rounded up to
  ticks, at least one, so `wait(0)` still sleeps a tick instead of spinning. It has no
  "forever": `0xFFFFFFFF` is its longest wait, about 49.7 days.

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
returns false, so check what it returns where a missing lock matters. Each header has a
usage block like this one.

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
send and receive) take that limit in milliseconds: `RTOSAL_NO_WAIT` (0) tries once and
returns at once, `RTOSAL_WAIT_FOREVER` waits until done, and any other value is rounded up
to ticks. `rtosal_<rtos>_wait()` keeps its own rules, above. The details per RTOS are in
[QUEUES.md](QUEUES.md#timeouts).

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

A helper the RTOS's configuration can't support isn't declared: calling it is an error with
GCC 14+, Clang 16+ and C++; elsewhere (older GCC or Clang, MSVC compiling C) a warning
("implicit declaration") and then a link error. Each topic file lists the settings.

## Building

- **CMake:** `add_subdirectory(<OpenRTOSAL>)`, then link `rtosal_<name>` (alias
  `OpenRTOSAL::<name>`): `freertos`, `cmsis`, `threadx`, `zephyr`, and on a host build
  `pthread` (with the threads library) and `win32`. They are INTERFACE libraries, so the
  adapter compiles in your target with your RTOS's include paths and configuration.
  **Link it from one compiled target:** the executable, or a library with `PRIVATE`;
  INTERFACE libraries may pass it on. A compiled library that links it `PUBLIC` or
  `INTERFACE` compiles it twice, silently, as two copies that may be configured
  differently. Two libraries that both add OpenRTOSAL share one set of targets.
- **ESP-IDF:** this folder is a component, `OpenRTOSAL`, with the FreeRTOS adapter: add it
  to `EXTRA_COMPONENT_DIRS` and `REQUIRES OpenRTOSAL` in the component that uses it.
  ESP-IDF names a component after its folder, so the folder must be named exactly
  `OpenRTOSAL` (GitHub's "Download ZIP" unpacks to `OpenRTOSAL-main`: rename it). Two
  libraries that use it share the one component.
- **Zephyr:** `target_sources(app PRIVATE <OpenRTOSAL>/src/rtosal_zephyr.c)` and
  `target_include_directories(app PRIVATE <OpenRTOSAL>/src)`.
- **Zephyr with the CMSIS-RTOS2 adapter** (`rtosal_cmsis.c` on Zephyr's CMSIS layer): also
  `target_include_directories(app PRIVATE ${ZEPHYR_BASE}/include/zephyr/portability)`,
  because Zephyr gives `cmsis_os2.h` only to its own library (`tests/zephyr_cmsis` does
  this).
- **By hand:** add `src/rtosal_<name>.c` and `src/` to the build.
- **POSIX threads in a strict C99 build:** a file that includes `rtosal_pthread.h` defines
  `_POSIX_C_SOURCE 200809L` before any include.

These settings are definitions for the whole build, not for one file: they must reach the
adapter's `.c`, and some decide which functions the header declares, so every file must see
the same value.

- `RTOSAL_FREERTOS_NOTIFY_INDEX`: the task notification the FreeRTOS wake uses (0 unless
  defined; below `configTASK_NOTIFICATION_ARRAY_ENTRIES`). Under ESP-IDF:
  `idf_build_set_property(COMPILE_DEFINITIONS "RTOSAL_FREERTOS_NOTIFY_INDEX=1" APPEND)`.
- `RTOSAL_CMSIS_WAKE_FLAG`: the thread flag the CMSIS-RTOS2 wake uses (`0x1` unless defined).
- `RTOSAL_CMSIS_RTX`: on CMSIS-RTX. The adapter then uses RTX's own control-block types from
  `rtx_os.h` and skips its owner check before an unlock (RTX refuses that unlock itself).
- `RTOSAL_CMSIS_THREAD_CB_SIZE` and `RTOSAL_CMSIS_SEMAPHORE_CB_SIZE`: the control-block sizes
  of a static CMSIS thread, on layers other than RTX and Zephyr's. Define both or neither
  (one alone is an `#error`); they decide the layout of `rtosal_cmsis_thread_storage_t`.
  Without them `rtosal_cmsis_thread_create_static` isn't declared.
- `RTOSAL_CMSIS_NO_THREADS`: no CMSIS thread functions at all. Needed on CMSIS-FreeRTOS
  built with `configUSE_OS2_THREAD_SUSPEND_RESUME 0` ([THREADS.md](THREADS.md)).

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

A C++ file compiles the host header's helpers, hooks, queue wake and thread entry with no
casts.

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

It ends with `<n> checks, 0 failures` when it passes.

The RTOS adapters run on hosted ports of their RTOS, outside the default ctest because each
needs the RTOS's sources. Each run ends with a line `... <n> checks, 0 failures` when it
passes.

- **Zephyr** on `native_sim`, in a Zephyr workspace (`west`). Four builds: `prj.conf` has a
  heap, heap threads and `rtosal_zephyr_thread_self`; `heap_off.conf` and
  `no_mem_pool.conf` build without a heap, where every `_create_heap` helper (the heap
  thread's too) isn't declared; `no_custom_data.conf` builds without
  `CONFIG_THREAD_CUSTOM_DATA`, where `rtosal_zephyr_thread_self` isn't declared. The run's
  `BUILD` line shows which of them the build has, and it ends with
  `OPENRTOSAL ZEPHYR: <n> checks, 0 failures`.

  ```sh
  west build -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr -d build/rtosal
  ./build/rtosal/zephyr/zephyr.exe -stop_at=60
  west build -p always -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr -d build/rtosal_heap_off -- -DEXTRA_CONF_FILE=heap_off.conf
  ./build/rtosal_heap_off/zephyr/zephyr.exe -stop_at=60
  ```

  `no_mem_pool.conf` and `no_custom_data.conf` build and run the same way.

- **CMSIS-RTOS2 on Zephyr's CMSIS layer** (`tests/zephyr_cmsis`, also with `west` on
  `native_sim`): the build links every CMSIS adapter function against Zephyr's layer, with
  the full warning set as errors. The run checks one thing: a queue whose size a layer's
  32-bit arithmetic would wrap gives NULL before any CMSIS call. It must print
  `OPENRTOSAL ZEPHYR CMSIS: <n> checks, 0 failures`.

  ```sh
  west build -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr_cmsis -d build/rtosal_cmsis
  ./build/rtosal_cmsis/zephyr/zephyr.exe -stop_at=5
  ```

- **FreeRTOS** on its POSIX port (Linux or WSL), with the kernel from
  [FreeRTOS-Kernel](https://github.com/FreeRTOS/FreeRTOS-Kernel), V11 or later (F01-F07).
  A second build, in its own folder, adds `INCLUDE_xSemaphoreGetMutexHolder 1`: then an
  unlock of a mutex another task holds returns `false`, and the test checks that too.

  ```sh
  cmake -S tests/freertos_posix -B build/freertos_posix -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>
  cmake --build build/freertos_posix
  ./build/freertos_posix/rtosal_freertos_posix
  cmake -S tests/freertos_posix -B build/freertos_posix_holder -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel> -DCMAKE_C_FLAGS=-DINCLUDE_xSemaphoreGetMutexHolder=1
  cmake --build build/freertos_posix_holder
  ./build/freertos_posix_holder/rtosal_freertos_posix
  ```

- **FreeRTOS on two cores** (`tests/freertos_pico_smp`), on a Pico W (a Pico 2 W works too:
  add `-DPICO_BOARD=pico2_w`). It checks that a thread delete never waits: while the other
  core still runs the thread, delete returns `false`, and the test calls it again. Build it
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
  <n> checks, 0 failures
  PASS
  ```

  It passes with `0 failures` and `PASS`. The `false` counts show the retry at work and
  depend on timing (S02's is normally at least 1). The test's `FreeRTOSConfig.h` sets
  `INCLUDE_xTimerPendFunctionCall 1`, which the Pico SDK's FreeRTOS port needs for its
  sync interop.

- **FreeRTOS with the MPU wrappers** (compiled only): `rtosal_freertos.c` with
  `arm-none-eabi-gcc` against the `ARM_CM4_MPU` port, once with MPU wrappers v1 and once
  with v2. With the wrappers OpenRTOSAL's FreeRTOS threads aren't built, so it must
  compile, and `nm` must list no `rtosal_freertos_thread_*` function:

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
  `rtosal_threadx_linux` (X01-X07) and `rtosal_threadx_linux_nocheck` (X08: the adapter
  built with `TX_DISABLE_ERROR_CHECKING`, where only its own checks refuse a thread join,
  delete or priority change in `tx_application_define()`). Each exits 0 only with no
  failure.

  ```sh
  cmake -S tests/threadx_linux -B build/threadx_linux -DTHREADX_PATH=<threadx>
  cmake --build build/threadx_linux
  ./build/threadx_linux/rtosal_threadx_linux
  ./build/threadx_linux/rtosal_threadx_linux_nocheck
  ```

- **CMSIS-RTOS2, compiled** with the full warning set against `cmsis_os2.h`
  ([ARM-software/CMSIS_6](https://github.com/ARM-software/CMSIS_6), `CMSIS/RTOS2/Include`),
  five ways: with the thread control-block sizes; without them (then
  `rtosal_cmsis_thread_create_static` and `rtosal_cmsis_thread_delete_static` aren't
  defined); with `RTOSAL_CMSIS_NO_THREADS`; against CMSIS-RTX's own header
  ([ARM-software/CMSIS-RTX](https://github.com/ARM-software/CMSIS-RTX), tested with 5.9.1)
  with `RTOSAL_CMSIS_RTX`; and with both `RTOSAL_CMSIS_RTX` and `RTOSAL_CMSIS_NO_THREADS`.
  Any sizes do for the first; RTX needs nothing more (its `RTE_Components.h` is only
  included when `_RTE_` is defined).

  ```sh
  F="-std=c99 -pedantic -Wall -Wextra -Wshadow -Wconversion -Wundef -Wstrict-prototypes -Wmissing-prototypes -Werror"
  OS2=<CMSIS_6>/CMSIS/RTOS2/Include
  RTX=<CMSIS-RTX>
  gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_THREAD_CB_SIZE=92 -DRTOSAL_CMSIS_SEMAPHORE_CB_SIZE=80 -c src/rtosal_cmsis.c
  gcc $F -Isrc -I$OS2 -c src/rtosal_cmsis.c
  gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_NO_THREADS -c src/rtosal_cmsis.c
  gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_RTX -I$RTX/Include -I$RTX/Config -c src/rtosal_cmsis.c
  gcc $F -Isrc -I$OS2 -DRTOSAL_CMSIS_RTX -DRTOSAL_CMSIS_NO_THREADS -I$RTX/Include -I$RTX/Config -c src/rtosal_cmsis.c
  ```

  After each `RTOSAL_CMSIS_NO_THREADS` build, `nm -u rtosal_cmsis.o` must list none of
  `osThreadNew`, `osThreadTerminate`, `osThreadSuspend` and `osThreadResume`.

## Adding an RTOS

1. `src/rtosal_<name>.h` / `.c`, including `rtosal.h` and the RTOS's own headers only.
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
     ([THREADS.md](THREADS.md)).

   Calls that wait take `RTOSAL_NO_WAIT`, `RTOSAL_WAIT_FOREVER` or milliseconds. Each
   function returns NULL (or `false`) on failure; one the RTOS's configuration can't support
   isn't declared.
3. A usage block in the header, rows in the tables above and in the topic files, the
   INTERFACE library in [CMakeLists.txt](CMakeLists.txt), and a test where it can run.

## Changes in 0.3.0

**The creation helpers are renamed,** so that each name says which memory it uses:
`_create_static` and `_delete_static` for memory you give, `_create_heap` and `_delete_heap`
for memory the helper allocates. Their arguments, return values and behaviour don't change.

| 0.2.0 | 0.3.0 |
|---|---|
| `rtosal_<rtos>_mutex_init(...)` | `rtosal_<rtos>_mutex_create_static(...)` |
| `rtosal_<rtos>_mutex_deinit(m)` | `rtosal_<rtos>_mutex_delete_static(m)` |
| `rtosal_<rtos>_mutex_create(...)` | `rtosal_<rtos>_mutex_create_heap(...)` |
| `rtosal_<rtos>_mutex_delete(m)` | `rtosal_<rtos>_mutex_delete_heap(m)` |
| `rtosal_<rtos>_wake_init(...)` (ThreadX, Zephyr, POSIX threads) | `rtosal_<rtos>_wake_create_static(...)` |
| `rtosal_<rtos>_wake_deinit(w)` (ThreadX, Zephyr, POSIX threads) | `rtosal_<rtos>_wake_delete_static(w)` |
| `rtosal_<rtos>_wake_create(...)` (ThreadX, Zephyr, POSIX threads) | `rtosal_<rtos>_wake_create_heap(...)` |
| `rtosal_<rtos>_wake_delete(w)` (ThreadX, Zephyr, POSIX threads) | `rtosal_<rtos>_wake_delete_heap(w)` |
| `rtosal_win32_wake_create()` | `rtosal_win32_wake_create_heap()` |
| `rtosal_win32_wake_delete(event)` | `rtosal_win32_wake_delete_heap(event)` |
| `RTOSAL_FREERTOS_HAS_MUTEX_INIT` | `RTOSAL_FREERTOS_HAS_MUTEX_STATIC` |
| `RTOSAL_FREERTOS_HAS_MUTEX_CREATE` | `RTOSAL_FREERTOS_HAS_MUTEX_HEAP` |

No old name is kept as an alias. An old name is now undeclared: calling one is an error with
GCC 14+, Clang 16+ and any C++ compiler; elsewhere (older GCC or Clang, MSVC compiling C) a
warning ("implicit declaration") and then a link error. Rename the calls as in the table.

Behaviour changes:

- **POSIX threads and Win32: the lock now takes only a mutex made by OpenRTOSAL's
  helpers.** `rtosal_pthread_mutex_t` and `rtosal_win32_mutex_t` are now OpenRTOSAL's own
  mutex (it has a timed lock and a recursive kind), no longer a `pthread_mutex_t` or an
  `SRWLOCK`. **A raw native mutex (made with `PTHREAD_MUTEX_INITIALIZER`,
  `pthread_mutex_init()`, `SRWLOCK_INIT` or `InitializeSRWLock()`) no longer works, and the
  compiler can't tell you,** because the hook takes `void *`; even
  `rtosal_win32_mutex_t m = SRWLOCK_INIT;` still compiles. Create the mutex with
  `rtosal_pthread_mutex_create_static()` / `rtosal_pthread_mutex_create_heap()` (Win32:
  `rtosal_win32_mutex_create_static()` / `rtosal_win32_mutex_create_heap()`). Each call
  first checks for a value of OpenRTOSAL's in the object's first 4 bytes, so a raw mutex is
  caught in practice: the lock returns `false` (a library that tests the lock when it is
  given one then refuses it) instead of reading past the object. In practice, not by
  guarantee: see [MUTEXES.md](MUTEXES.md).
- **Win32 mutexes:** a second lock of a plain mutex by its owner used to deadlock and now
  returns `false` at once; an unlock by a thread that doesn't hold it used to be undefined
  and now returns `false`; deleting a mutex that is held or waited on used to return `true`
  and now returns `false`.
- **An unlock by a task that doesn't hold the mutex returns `false`** where it used to trip
  an assert: on FreeRTOS built with `INCLUDE_xSemaphoreGetMutexHolder 1` (and
  `configUSE_MUTEXES 1`), and on CMSIS-FreeRTOS, where the CMSIS adapter now asks
  `osMutexGetOwner()` first (not under `__ZEPHYR__` or `RTOSAL_CMSIS_RTX`, whose layers
  refuse such an unlock themselves).
- **CMSIS-RTOS2: a lock whose wait is cut short now waits again.** On RTX and
  CMSIS-FreeRTOS, suspending or resuming a thread that waits for the lock ends its wait with
  `osErrorTimeout`: 0.2.0's lock then returned `false`, 0.3.0's waits again while the kernel
  runs. The same on CMSIS-FreeRTOS built with `INCLUDE_vTaskSuspend 0`, where the forever
  wait is a finite `portMAX_DELAY` that can run out. Where the kernel can't block at all (RTX
  before `osKernelStart()` or with the kernel locked), the lock still returns `false`, as
  before.
- **CMSIS-RTOS2 now calls `osKernelGetState()`** on every layer but Zephyr's: every forever
  wait and every thread function check the kernel's state. RTX and CMSIS-FreeRTOS have it;
  a build on another layer that lacks it stops linking, even one that only uses the lock.
- **CMSIS-RTOS2 now has threads, which need `osThreadSuspend()` and `osThreadResume()`.**
  CMSIS-FreeRTOS built with `configUSE_OS2_THREAD_SUSPEND_RESUME 0` doesn't have them, so a
  build there that only used the lock would stop linking: define `RTOSAL_CMSIS_NO_THREADS`
  for the whole build, which leaves out every CMSIS thread function and type.
- **POSIX threads: `rtosal_pthread_wait()` no longer spins on an error.** It used to wait
  again on any result other than a timeout, so an `EINVAL` made it spin; now an error other
  than its timeout returns `false`.

New:

- **Timeouts:** `RTOSAL_NO_WAIT` and `RTOSAL_WAIT_FOREVER` in `rtosal.h`, for every call
  that waits except `rtosal_<rtos>_wait()`, which keeps its own rules.
- **Mutexes** ([MUTEXES.md](MUTEXES.md)): a lock with a timeout,
  `rtosal_<rtos>_mutex_lock(m, ms)` / `rtosal_<rtos>_mutex_unlock(m)`; and the recursive
  mutex, with its creation helpers, its lock and unlock, and its hook
  `rtosal_<rtos>_recursive_lock`.
- **Semaphores**, binary and counting ([SEMAPHORES.md](SEMAPHORES.md)).
- **Queues** ([QUEUES.md](QUEUES.md)): send (also from an interrupt), receive, peek, count
  and reset, and the queue wake.
- **Threads** ([THREADS.md](THREADS.md)): the entry type `rtosal_thread_fn_t` in `rtosal.h`;
  create (static and heap), join, delete, the calling thread's handle, priority, suspend and
  resume.
- **Settings macros** for the new helpers, 1 where they exist. FreeRTOS:
  `RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX`, `RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_STATIC`,
  `RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_HEAP`, `RTOSAL_FREERTOS_HAS_SEMAPHORE_STATIC`,
  `RTOSAL_FREERTOS_HAS_SEMAPHORE_HEAP`, `RTOSAL_FREERTOS_HAS_COUNTING_SEMAPHORE`,
  `RTOSAL_FREERTOS_HAS_QUEUE_STATIC`, `RTOSAL_FREERTOS_HAS_QUEUE_HEAP`,
  `RTOSAL_FREERTOS_HAS_THREAD`, `RTOSAL_FREERTOS_HAS_THREAD_SELF`,
  `RTOSAL_FREERTOS_HAS_THREAD_STATIC`, `RTOSAL_FREERTOS_HAS_THREAD_HEAP`,
  `RTOSAL_FREERTOS_HAS_THREAD_PRIORITY`. CMSIS-RTOS2: `RTOSAL_CMSIS_HAS_THREAD`,
  `RTOSAL_CMSIS_HAS_THREAD_STATIC`, `RTOSAL_CMSIS_HAS_THREAD_HEAP`,
  `RTOSAL_CMSIS_HAS_THREAD_SELF`, `RTOSAL_CMSIS_HAS_THREAD_PRIORITY`. Zephyr:
  `RTOSAL_ZEPHYR_HAS_THREAD`, `RTOSAL_ZEPHYR_HAS_THREAD_STATIC`,
  `RTOSAL_ZEPHYR_HAS_THREAD_HEAP`, `RTOSAL_ZEPHYR_HAS_THREAD_SELF`,
  `RTOSAL_ZEPHYR_HAS_THREAD_PRIORITY`. ThreadX, POSIX threads and Win32 have none: their
  functions are always declared.
- **CMSIS-RTOS2:** `rtosal_cmsis_cb_word_t`, to declare a control block's memory aligned for
  any object; the build definitions `RTOSAL_CMSIS_RTX`, `RTOSAL_CMSIS_THREAD_CB_SIZE` /
  `RTOSAL_CMSIS_SEMAPHORE_CB_SIZE` and `RTOSAL_CMSIS_NO_THREADS` ([Building](#building)).
- **ThreadX:** `RTOSAL_THREADX_QUEUE_WORDS(item_size, length)`, the size of a queue's
  buffer.
- **Tests:** the host test's R09-R20; FreeRTOS F05-F07, and a second build with the
  mutex-holder switch; ThreadX X05-X07, and X08 without ThreadX's error checking; Zephyr's
  queues, threads, mutexes and semaphores, with a build without thread custom data; the
  CMSIS adapter linked and run on Zephyr's CMSIS layer; compiles against CMSIS-RTX's header
  and without the thread functions; FreeRTOS with the MPU wrappers; and FreeRTOS threads on
  both cores of a Pico W.

## Changes in 0.2.0

- **Creation helpers on every adapter,** static and dynamic, with storage types
  (`rtosal_<rtos>_mutex_t`, `rtosal_<rtos>_wake_t`): see
  [CREATING_OBJECTS.md](CREATING_OBJECTS.md). Nothing that worked in 0.1.0 changes,
  except the next point.
- **`rtosal_pthread_wake_init()` returns the wake's pointer, or NULL,** instead of `true` or
  `false`. In a condition it works as before (`if (rtosal_pthread_wake_init(&w))`); a
  comparison with `true` no longer does: compare with `!= NULL`.
- **FreeRTOS:** `rtosal_freertos_wake_self()` gives the waiting task's handle, and NULL before
  the scheduler has started.
- **Tests:** every helper on the host (R08), a C++ compile of the host header, FreeRTOS on its
  POSIX port, ThreadX on its Linux port, and Zephyr with and without a heap.

## License

MIT: see [LICENSE](LICENSE).
