# OpenRTOSAL

Small RTOS adapters for a library's **lock** and **wake** hooks, and the **wait** of the task
that is woken: FreeRTOS, CMSIS-RTOS2, ThreadX, Zephyr, POSIX threads and Win32. Plain C99,
no allocation, one file pair per RTOS, MIT.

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
  can wake your task. Which context may call it (a task, an interrupt) is in the table
  below.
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

## Adapters

| RTOS | Header | Lock (`arg`) | Wake (`arg`) | Wait | Wake from an interrupt |
|---|---|---|---|---|---|
| FreeRTOS (V10.4.0+) | [rtosal_freertos.h](src/rtosal_freertos.h) | `SemaphoreHandle_t` | `TaskHandle_t` (notification `RTOSAL_FREERTOS_NOTIFY_INDEX`) | `rtosal_freertos_wait(ms)` | `rtosal_freertos_wake_from_isr` |
| CMSIS-RTOS2 | [rtosal_cmsis.h](src/rtosal_cmsis.h) | `osMutexId_t` | `osThreadId_t` (flag `RTOSAL_CMSIS_WAKE_FLAG`) | `rtosal_cmsis_wait(ms)` | the same wake |
| ThreadX | [rtosal_threadx.h](src/rtosal_threadx.h) | `TX_MUTEX *` | `TX_SEMAPHORE *`, ceiling 1 | `rtosal_threadx_wait(sem, ms)` | the same wake |
| Zephyr | [rtosal_zephyr.h](src/rtosal_zephyr.h) | `struct k_mutex *` | `struct k_sem *`, limit 1 | `rtosal_zephyr_wait(sem, ms)` | the same wake |
| POSIX threads | [rtosal_pthread.h](src/rtosal_pthread.h) | `pthread_mutex_t *` | `rtosal_pthread_wake_t *` | `rtosal_pthread_wait(wake, ms)` | (host) |
| Win32 | [rtosal_win32.h](src/rtosal_win32.h) | `SRWLOCK *` | auto-reset event `HANDLE` | `rtosal_win32_wait(event, ms)` | (host) |

Every lock adapter returns `false` for a NULL handle. Each header has a usage block. With
FreeRTOS, for a library such as OpenWiFiLink:

```c
static StaticSemaphore_t s_mutex_buf;
SemaphoreHandle_t mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);

owlink_set_lock(&wifi, rtosal_freertos_lock, mutex);
owlink_pico_w_set_wake(rtosal_freertos_wake, xTaskGetCurrentTaskHandle());
for (;;)                                         /* the task that waits */
{
  if (rtosal_freertos_wait(owlink_poll(&wifi)))  /* woken by the hook */
  {
    owlink_wake(&wifi);
  }
}
```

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
void tx_application_define(void *first_unused_memory)
{
  tx_mutex_create(&s_mutex, "wifi", TX_NO_INHERIT);        /* creating is fine here */
  tx_semaphore_create(&s_wake, "wifi wake", 0);
  tx_thread_create(&s_wifi_thread, "wifi", wifi_thread, 0, /* ... */);
}

static void wifi_thread(ULONG arg)                         /* a running thread */
{
  owlink_init(&wifi, &port, NULL, SSID, PASSWORD);
  owlink_set_lock(&wifi, rtosal_threadx_lock, &s_mutex);   /* here, not above */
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
under real threads: the lock excludes (four threads, an exact total), a wake before the
wait, no wake (false after its time), a wait of 0 blocks for a moment, wakes don't pile up,
a wake from another thread, NULL handles.

```sh
cmake --preset desktop
cmake --build --preset desktop
ctest --preset desktop
```

On Linux, macOS or WSL the `sanitize` preset runs it under ASan and UBSan. ThreadSanitizer:
build it with `-fsanitize=thread`; on a WSL kernel with high ASLR entropy run it under
`setarch $(uname -m) -R`.

`tests/zephyr/` runs the same checks with the Zephyr adapter on `native_sim`, in a Zephyr
workspace (`west`):

```sh
west build -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr -d build/rtosal
./build/rtosal/zephyr/zephyr.exe -stop_at=60
```

The CMSIS-RTOS2 and ThreadX adapters are compiled against `cmsis_os2.h`
([ARM-software/CMSIS_6](https://github.com/ARM-software/CMSIS_6), `CMSIS/RTOS2/Include`) and
`tx_api.h` with the Linux port's `tx_port.h`
([eclipse-threadx/threadx](https://github.com/eclipse-threadx/threadx), `common/inc`,
`ports/linux/gnu/inc`) with the full warning set; the FreeRTOS adapter in OpenWiFiLink's
Pico W and ESP-IDF builds.

## Adding an RTOS

1. `src/rtosal_<name>.h` / `.c`, including `rtosal.h` and the RTOS's own headers only.
2. The three functions above, with the same names and arguments: the lock waits as long as it takes, returns `false`
   for NULL and for an RTOS error, and is never taken from an interrupt; the wake returns at
   once; the wait rounds up and never spins.
3. A usage block in the header, a row in the table, the INTERFACE library in
   [CMakeLists.txt](CMakeLists.txt), and a test where it can run.

## License

MIT: see [LICENSE](LICENSE).
