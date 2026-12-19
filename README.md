# OpenRTOSAL

Small RTOS adapters for a library's **lock** and **wake** hooks, and the **wait** of the task
that is woken: FreeRTOS, CMSIS-RTOS2, ThreadX, Zephyr, POSIX threads and Win32. Plain C99;
it allocates only in the `_create` helpers, if you use them. One file pair per RTOS, MIT.

A library that may be used from several tasks takes a lock hook; a library that sees events
(a Wi-Fi driver, a socket) can take a wake hook to signal the task that waits for it. With
OpenRTOSAL the library declares its hooks with one shape and stays RTOS-free; the
application picks the RTOS by handing it the adapters. [OpenWiFiLink](https://github.com/thesourcebuild/OpenWiFiLink)
uses it this way.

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
  unlock), because a library takes it as one hook. It returns `false` only for a NULL handle
  or an RTOS error. Never call it from an interrupt.
- **The wake** is what you hand to a library that sees events, such as a Wi-Fi driver, so it
  can wake your task. Which context may call it (a task, an interrupt) is in the
  [Adapters](#adapters) table.
- **The wait** is for your own task. On FreeRTOS and CMSIS-RTOS2 it takes no object: it
  waits on the calling task's own notification or flag. Milliseconds are rounded up to
  ticks, at least one, so `wait(0)` still sleeps a tick instead of spinning.

**Why this fits any library:** a library declares its lock and wake hooks with these two
types (`rtosal.h` names them):

```c
typedef bool (*rtosal_lock_fn_t)(void *arg, bool take);  /* the lock */
typedef void (*rtosal_wake_fn_t)(void *arg);             /* the wake */
```

Every adapter then passes in directly, with no cast, in C and C++. The lock returns a plain
`bool` rather than an error enum, so each library can turn `false` into its own error code.

## Creating the objects

The lock needs a mutex, and on ThreadX, Zephyr, POSIX and Win32 the wake needs an object
too. Each adapter has helpers that create them: `_init(&storage)` in memory you own, or
`_create()` from the heap. Both return the object, or NULL if they failed:

```c
static rtosal_zephyr_mutex_t s_mutex;
owlink_set_lock(&wifi, rtosal_zephyr_lock, rtosal_zephyr_mutex_init(&s_mutex));
```

**[CREATING_OBJECTS.md](CREATING_OBJECTS.md)** has every helper for each RTOS, the settings
they need, and the rules for ending the objects.

## Adapters

| RTOS | Header | Lock (`arg`) | Wake (`arg`) | Wait | Wake from an interrupt |
|---|---|---|---|---|---|
| FreeRTOS (V10.4.0+) | [rtosal_freertos.h](src/rtosal_freertos.h) | `SemaphoreHandle_t` | `TaskHandle_t` (notification `RTOSAL_FREERTOS_NOTIFY_INDEX`) | `rtosal_freertos_wait(ms)` | `rtosal_freertos_wake_from_isr` |
| CMSIS-RTOS2 | [rtosal_cmsis.h](src/rtosal_cmsis.h) | `osMutexId_t` | `osThreadId_t` (flag `RTOSAL_CMSIS_WAKE_FLAG`) | `rtosal_cmsis_wait(ms)` | the same wake |
| ThreadX | [rtosal_threadx.h](src/rtosal_threadx.h) | `rtosal_threadx_mutex_t *` | `rtosal_threadx_wake_t *` (a semaphore, ceiling 1) | `rtosal_threadx_wait(wake, ms)` | the same wake |
| Zephyr | [rtosal_zephyr.h](src/rtosal_zephyr.h) | `rtosal_zephyr_mutex_t *` | `rtosal_zephyr_wake_t *` (a semaphore, limit 1) | `rtosal_zephyr_wait(wake, ms)` | the same wake |
| POSIX threads | [rtosal_pthread.h](src/rtosal_pthread.h) | `rtosal_pthread_mutex_t *` | `rtosal_pthread_wake_t *` | `rtosal_pthread_wait(wake, ms)` | (host) |
| Win32 | [rtosal_win32.h](src/rtosal_win32.h) | `rtosal_win32_mutex_t *` | an auto-reset event `HANDLE` | `rtosal_win32_wait(event, ms)` | (host) |

Every lock adapter returns `false` for a NULL handle. Each header has a usage block. With
FreeRTOS, for a library such as OpenWiFiLink:

```c
static rtosal_freertos_mutex_t s_mutex;               /* the lock's memory */

/* in the task that waits, once the scheduler runs: */
TaskHandle_t self = rtosal_freertos_wake_self();

owlink_set_lock(&wifi, rtosal_freertos_lock, rtosal_freertos_mutex_init(&s_mutex));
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

If a helper returns NULL, `owlink_set_lock()`'s trial lock fails: it keeps no lock and
returns false, so check what it returns where a missing lock matters.

**Where the wait takes an object** (ThreadX, Zephyr, POSIX, Win32), check that the wake
isn't NULL before the loop. A wait on NULL returns at once, so the loop would spin:

```c
static rtosal_zephyr_wake_t s_wake;
rtosal_zephyr_wake_t *wake = rtosal_zephyr_wake_init(&s_wake);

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
  s_mutex = rtosal_threadx_mutex_init(&s_mutex_storage);  /* creating is fine here */
  tx_thread_create(&s_wifi_thread, "wifi", wifi_thread, 0, /* ... */);
}

static void wifi_thread(ULONG arg)                         /* a running thread */
{
  owlink_init(&wifi, &port, NULL, SSID, PASSWORD);
  owlink_set_lock(&wifi, rtosal_threadx_lock, s_mutex);    /* here, not above */
  /* ... the polling loop ... */
}
```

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
- **By hand:** add `src/rtosal_<name>.c` and `src/` to the build.

`RTOSAL_FREERTOS_NOTIFY_INDEX` and `RTOSAL_CMSIS_WAKE_FLAG` change the notification and the
flag: a definition for the whole build, since it must reach the adapter's `.c` (under
ESP-IDF, `idf_build_set_property(COMPILE_DEFINITIONS "RTOSAL_FREERTOS_NOTIFY_INDEX=1" APPEND)`).

## Tests

`tests/test_rtosal_threads.c` runs the host's adapter (Win32 on Windows, pthread elsewhere)
under real threads, on objects the helpers made: the lock excludes (four threads, an exact
total, once on a static mutex and once on a dynamic one), a wake before the wait, no wake
(false after its time), a wait of 0 blocks for a moment, wakes don't pile up, a wake from
another thread, NULL handles, and every creation helper (R08). A C++ file compiles the
host header's helpers into the hook types and the wait with no casts.

```sh
cmake --preset desktop
cmake --build --preset desktop
ctest --preset desktop
```

On Linux, macOS or WSL the `sanitize` preset runs it under ASan and UBSan. ThreadSanitizer:
build it with `-fsanitize=thread`; on a WSL kernel with high ASLR entropy run it under
`setarch $(uname -m) -R`.

The RTOS adapters run on hosted ports of their RTOS, outside the default ctest because each
needs the RTOS's sources:

- **Zephyr** on `native_sim`, in a Zephyr workspace (`west`). `prj.conf` has a heap;
  `heap_off.conf` and `no_mem_pool.conf` build it without one, where the `_create()`
  helpers drop out:

  ```sh
  west build -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr -d build/rtosal
  ./build/rtosal/zephyr/zephyr.exe -stop_at=60
  west build -p always -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr -d build/rtosal_heap_off -- -DEXTRA_CONF_FILE=heap_off.conf
  ```

- **FreeRTOS** on its POSIX port (Linux or WSL), with the kernel from
  [FreeRTOS-Kernel](https://github.com/FreeRTOS/FreeRTOS-Kernel):

  ```sh
  cmake -S tests/freertos_posix -B build/freertos_posix -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>
  cmake --build build/freertos_posix
  ./build/freertos_posix/rtosal_freertos_posix
  ```

- **ThreadX** on its Linux port (64-bit, Linux or WSL), with the sources from
  [eclipse-threadx/threadx](https://github.com/eclipse-threadx/threadx):

  ```sh
  cmake -S tests/threadx_linux -B build/threadx_linux -DTHREADX_PATH=<threadx>
  cmake --build build/threadx_linux
  ./build/threadx_linux/rtosal_threadx_linux
  ```

The CMSIS-RTOS2 adapter is compiled against `cmsis_os2.h`
([ARM-software/CMSIS_6](https://github.com/ARM-software/CMSIS_6), `CMSIS/RTOS2/Include`) with
the full warning set; the FreeRTOS adapter also builds in OpenWiFiLink's Pico W and ESP-IDF
builds.

## Adding an RTOS

1. `src/rtosal_<name>.h` / `.c`, including `rtosal.h` and the RTOS's own headers only.
2. The three functions above, with the same names and arguments: the lock waits as long as
   it takes, returns `false` for NULL and for an RTOS error, and is never taken from an
   interrupt; the wake returns at once; the wait rounds up and never spins. Then the
   creation helpers, where the RTOS can make the object: `_mutex_init(&storage)` /
   `_mutex_deinit()` and `_mutex_create()` / `_mutex_delete()`, the same four for the wake
   if it needs an object, with the storage types `rtosal_<name>_mutex_t` /
   `rtosal_<name>_wake_t`. Each returns NULL (or `false`) on failure; one the RTOS's
   configuration can't support isn't declared.
3. A usage block in the header, rows in the tables above, the INTERFACE library in
   [CMakeLists.txt](CMakeLists.txt), and a test where it can run.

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
