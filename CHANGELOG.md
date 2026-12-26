# Changelog

OpenRTOSAL's versions, newest first. From 0.4.0 on, each version has an **Upgrading** list:
what can break, and how to fix it.

## 0.6.3

One fix to the host mutexes, found by OpenFFTP_Lwip: an unlock could read the mutex after
another thread had already deleted it and freed its memory.

### Fixed

- **An unlock could touch a mutex that was already freed.** Thread A unlocks the mutex.
  Thread B then takes it, unlocks it, deletes it and frees its memory while A's unlock call is
  still running. A then read the mutex to look for a sleeping timed waiter. POSIX says its own
  mutex "can be destroyed immediately after it is unlocked", so OpenRTOSAL's must allow this
  too. It affected Win32, and POSIX threads without `pthread_mutex_clocklock()` (macOS, older
  glibc, other C libraries). OpenFFTP_Lwip's test crashed after about 100,000 rounds on Win32
  and 29,000 on the macOS code path; on that path a delete could also return `false`.
  - Now the unlock that frees the mutex releases the system's lock while it holds the mutex's
    second lock (the gate), and delete takes the gate too. Nothing touches the mutex after the
    gate is let go.
  - A refused delete releases the same way, so it is safe too.
  - POSIX threads with glibc 2.30 or later didn't have the fault, and don't change.
- **Cost on Win32:** the unlock takes the gate in shared mode, so unlocks don't keep each other
  out (only a timed lock or a delete waiting for the gate holds them up). A lock and unlock
  nobody else wants went from about 38 to 54 ns. 8 threads sharing one mutex 200,000 times
  each went from about 210 to 245 ms (with the gate exclusive, as first tried, about 320 ms).

### Upgrading

- **Win32: the mutex's storage changed.** `timed` in `rtosal_win32_mutex_t` is now a
  `uint32_t` guarded by the gate. Rebuild everything that includes `rtosal_win32.h`.
- **The version is 0.6.3** (`version`, `RTOSAL_VERSION` in `rtosal.h`).

### Tested

- **New check, R36:** in 1,000 rounds one thread unlocks the mutex while another waits for
  it. That one locks, unlocks and deletes it, then makes its memory page inaccessible. On
  Windows and Linux both threads run on one processor and the waiter runs the moment the
  release wakes it. 0.6.2 crashed in the first round on Win32 and on the condition-variable
  build. Now 100,000 rounds pass on Win32, and on Linux with glibc, the condition-variable
  build, and that build under AddressSanitizer.
- **The host test's output is unbuffered,** so a test that crashes still shows where.
- **Run:** the host tests on Linux (the `desktop` and `sanitize` presets; ThreadSanitizer on
  the condition-variable build, with no reports), MinGW and MSVC; arm64 Linux under QEMU.
- **Not run:** macOS itself, C libraries other than glibc, and 32-bit Windows.

## 0.6.2

One fix to 0.6.1's host mutexes, found in review: a timed lock could miss its wake-up.

### Fixed

- **A timed lock could wait its whole timeout with the mutex free.** Where a timed lock
  sleeps on a condition variable (Win32; POSIX threads on macOS, older glibc and other C
  libraries), two calls hold the system's lock for a moment without taking the mutex: a
  delete that is refused, and on POSIX threads an unlock by a thread that doesn't hold the
  mutex. When that moment came just as a woken timed waiter tried the lock, the waiter slept
  again, and nothing woke it before its timeout. Both calls now wake a sleeping timed waiter
  after that moment. POSIX threads with glibc 2.30 or later (`pthread_mutex_clocklock()`)
  wasn't affected.

### Upgrading

- **POSIX threads: `RTOSAL_PTHREAD_MUTEX_CLOCKLOCK` may be defined 0 for the whole build,**
  to use the condition variable with glibc too. That is how to run ThreadSanitizer from GCC
  13 without false reports. Nothing changes without it.
- **The version is 0.6.2** (`version`, `RTOSAL_VERSION` in `rtosal.h`).

### Tested

- **New check, R35:** in 30 rounds a thread keeps calling unlock (not the owner) and delete
  (refused) while a 2 s timed lock waits. With 0.6.1 it failed on Win32 and on the
  condition-variable build (a lock took its whole 2 s); now the slowest takes 20 to 34 ms.
- **New ctest build on Linux:** `test_rtosal_threads_condvar`, the host test with
  `RTOSAL_PTHREAD_MUTEX_CLOCKLOCK=0`, so the condition-variable timed lock runs in every
  Linux test run.
- **Run:** the host tests on Linux (the `desktop` and `sanitize` presets; ThreadSanitizer on
  the condition-variable build, with no reports), MinGW and MSVC; the macOS code path on
  Linux; arm64 Linux under QEMU.
- **Not run:** macOS itself, C libraries other than glibc, and 32-bit Windows.

## 0.6.1

The host mutexes, on POSIX threads and Win32, were slow when several threads wanted the same
mutex. Both now use the system's own lock. The docs are shorter and plainer.

### Fixed

- **POSIX threads: a mutex that several threads wanted at once was very slow.** It was built
  on a condition variable. Each unlock woke a waiting thread, which mostly found the mutex
  taken again and went back to sleep. OpenFFTP_Lwip's transfers on Linux ran 7 to 15 times
  slower because of it. The mutex now wraps a native recursive `pthread_mutex_t`, which does
  the locking. On Linux, 8 threads each locking and unlocking one mutex 200,000 times took
  41 s before and about 0.2 s now.
- **Win32: the same design, with the same cost.** The mutex now holds an SRW lock that its
  owner holds, with the owner's thread id beside it. The same 8 threads took 1.15 s before
  and 0.15 s now, less than a native `CRITICAL_SECTION` takes (0.29 s).

Both behave as before: the same results for a second lock by the owner, an unlock by another
thread, a timed lock, and a delete while held or waited on.

### Upgrading

- **`rtosal_pthread_mutex_t` and `rtosal_win32_mutex_t` changed their fields.** Recompile
  everything that includes `rtosal_pthread.h` or `rtosal_win32.h`. A static mutex still needs
  only its storage.
- **POSIX threads: the timed lock.** With glibc 2.30 or later it is `pthread_mutex_clocklock()`
  on `CLOCK_MONOTONIC`, and `rtosal_pthread.c` defines `_GNU_SOURCE` on Linux for it.
  Elsewhere (macOS has no timed mutex lock at all; older glibc; other C libraries) a timed
  lock that has to wait sleeps on a condition variable in the mutex, and an unlock that frees
  the mutex wakes it. The new `RTOSAL_PTHREAD_MUTEX_CLOCKLOCK` in `rtosal_pthread.h` says which
  (1: `pthread_mutex_clocklock()`).
- **POSIX threads: a recursive mutex's depth** is now `UINT32_MAX` or the C library's limit,
  whichever is lower. glibc allows `UINT32_MAX`, macOS 65,535. One more lock returns `false`,
  as before.
- **Win32: a timed lock that has to wait** sleeps on a condition variable in the mutex, woken
  by an unlock. A lock with `RTOSAL_WAIT_FOREVER` waits in `AcquireSRWLockExclusive()`. Its
  deadline is still on the performance counter, and it never ends early.
- **ThreadSanitizer from GCC 13** reports false data races after a timed lock on glibc that
  had to wait: it has no interceptor for `pthread_mutex_clocklock()`
  ([docs/posix.md](docs/posix.md#tests)).
- **The version is 0.6.1** (`version`, `RTOSAL_VERSION` in `rtosal.h`).

### Docs

- The topic pages (MUTEXES.md, SEMAPHORES.md, QUEUES.md, THREADS.md, TIME.md, EVENT_FLAGS.md,
  TIMERS.md, POOLS.md) and README.md are shorter and in plain words. What one RTOS does
  differently moved to that RTOS's page, `docs/<rtos>.md`.
- Each test's description and commands moved from README.md to a "Tests" section in
  `docs/<rtos>.md`.

### Tested

- **Run:** the host test on Linux (the `desktop` and `sanitize` presets, and ThreadSanitizer),
  with MinGW and with MSVC; its macOS code path on Linux (`tests/apple_on_linux`), also under
  ASan, UBSan and ThreadSanitizer; and the cross build for arm64 Linux, run under QEMU's user
  mode. Two new checks:
  - R33: 8 threads share one recursive mutex 50,000 times each, in under 5 s. 0.6.0's POSIX
    mutex took about 10 s; now 0.04 to 0.06 s on Linux and on Windows.
  - R34: a 10 s timed lock returns about 100 ms after the holder unlocks, on every host; and
    8 threads, half with timed locks and half waiting forever, share one mutex with no lock
    failing.
- **New test, Linux only:** `tests/test_rtosal_mutex_cap.c` wraps the pthread mutex calls to
  give one mutex a limit of 16 recursive locks, and checks the lock and the unlock at that
  limit, also on the macOS code path.
- **Not changed:** the FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr adapters see only the version,
  and weren't rerun.
- **Not run:** macOS itself, C libraries other than glibc, and 32-bit Windows.

## 0.6.0

What OpenFFTP_Lwip needs to run its FreeRTOS, CMSIS-RTOS2, POSIX and Win32 ports on
OpenRTOSAL: threads nobody joins, calloc and free, sleep and the scheduler's start on those
four adapters, and six fixes. ThreadX and Zephyr's own adapter are unchanged, and no existing
function changed its signature.

### New

- **Threads nobody joins** ([THREADS.md](THREADS.md#threads-nobody-joins)):
  `rtosal_<rtos>_thread_create_detached(stack_bytes, entry, arg, priority, name)` starts a
  thread and keeps no record of it; it returns `true` if the thread started, and the RTOS
  frees what the thread used when it ends. Its arguments are checked as `_create_heap`
  checks them, and `thread_self()` is NULL in it.
  - **FreeRTOS:** `xTaskCreate()` alone. The entry must not return: it ends with
    `vTaskDelete(NULL)`. The stack's words must fit `configSTACK_DEPTH_TYPE`, `xTaskCreate()`'s
    depth type (16 bits by default before V11), else `false`. It needs only
    `configSUPPORT_DYNAMIC_ALLOCATION 1`, not the switches of OpenRTOSAL's own threads.
  - **CMSIS-RTOS2:** `osThreadNew()` with `osThreadDetached`, without `malloc()`; declared also
    with `RTOSAL_CMSIS_NO_THREADS`. On CMSIS-FreeRTOS the entry must not return (it ends with
    `osThreadExit()`).
  - **POSIX threads:** `PTHREAD_CREATE_DETACHED`. **Win32:** `_beginthreadex()`, then
    `CloseHandle()`. On both, the entry and its argument travel in a small `malloc()` block,
    which the new thread frees before it runs the entry.
- **calloc and free** ([README](README.md#calloc-and-free)): `rtosal_<rtos>_calloc(count,
  size)` gives zeroed memory, NULL for a count or size of 0, a product above `0xFFFFFFFF` (or
  `SIZE_MAX`), or no memory; `rtosal_<rtos>_free(p)` gives it back, NULL doing nothing. The
  memory is FreeRTOS's heap (`pvPortMalloc()`); on CMSIS-RTOS2 a memory pool of one block from
  the kernel, 8-byte aligned, never the C library's heap (Zephyr's system heap on Zephyr's
  layer); the C library's `calloc()` on the hosts.
- **Sleep** ([TIME.md](TIME.md#sleep)): `rtosal_<rtos>_sleep_ms(ms)` sleeps at least `ms`,
  rounded up to ticks as the timed waits are: `vTaskDelay()`, `osDelay()`, `nanosleep()` (again
  for the rest after a signal), or `Sleep()` until the performance counter has passed the time.
  0 doesn't wait; `0xFFFFFFFF` asks for the longest delay the RTOS has.
- **The scheduler** ([README](README.md#the-scheduler)): `rtosal_freertos_scheduler_running()`
  and `rtosal_freertos_scheduler_start()`; `rtosal_cmsis_scheduler_running()`,
  `rtosal_cmsis_scheduler_init()` (`osKernelInitialize()` while the kernel is inactive) and
  `rtosal_cmsis_scheduler_start()`. Running is `true` once started, also while suspended or
  locked; start returns only if it failed or the scheduler runs already, with `false`.
- **Gate macros** on the four adapters, each 0 or 1: `RTOSAL_<RTOS>_HAS_THREAD_DETACHED`,
  `RTOSAL_<RTOS>_HAS_CALLOC`, `RTOSAL_<RTOS>_HAS_SLEEP` and `RTOSAL_<RTOS>_HAS_SCHEDULER` (0 on
  POSIX threads and Win32, which have nothing to start). On FreeRTOS: detached threads and
  calloc need `configSUPPORT_DYNAMIC_ALLOCATION 1` and no MPU wrappers, sleep
  `INCLUDE_vTaskDelay 1`, the scheduler `INCLUDE_xTaskGetSchedulerState 1` or
  `configUSE_TIMERS 1`. On CMSIS-RTOS2 calloc follows the pools; the rest is always there.
- **Tests:** the host test's R29-R32; FreeRTOS F13-F16, and a third FreeRTOS build with a
  16-bit `configSTACK_DEPTH_TYPE`; `tests/freertos_win32`, the FreeRTOS adapter compiled on
  FreeRTOS's Windows port with MSVC and MinGW; the new calls on Zephyr's CMSIS layer;
  `tests/apple_on_linux`, a stand-in that runs the POSIX adapter's macOS code path on Linux;
  a cross build for arm64 Linux.

### Upgrading

- **Win32: timed waits end later than before, never earlier.** The mutex, semaphore, queue,
  event-flag, thread-flag and pool waits keep their deadlines on the performance counter, in
  microseconds, and wait again when Windows ends them early. In 0.4.0 they measured against
  `GetTickCount64()` and could end up to a tick (about 15.6 ms) early. `rtosal_win32_wait()`,
  the wake's wait, is unchanged.
- **Win32: thread stacks are reserved, not committed.** `stack_bytes` goes to
  `_beginthreadex()` with `STACK_SIZE_PARAM_IS_A_RESERVATION`, never below the program's
  default reserve (its executable's `SizeOfStackReserve`). A large stack no longer adds to the
  commit charge at once, so a program short of memory finds out when the stack grows, not at
  create; a small `stack_bytes` keeps the room to grow it had before.
- **POSIX threads: a thread created at the caller's own priority inherits the caller's
  scheduling** (`PTHREAD_INHERIT_SCHED`), for `_create_static` and `_create_heap` too. Before,
  the same policy and priority were set explicitly, which glibc refuses for `SCHED_BATCH` and
  `SCHED_IDLE`: creates from such a thread now work, and nothing else changes.
- **FreeRTOS: `configUSE_TASK_NOTIFICATIONS 0` is now an `#error`** that names the switch; the
  link failed before. The wake and thread flags are task notifications: keep it 1, FreeRTOS's
  default.
- **CMake: a cross build for an operating system now gets the host adapters:**
  `rtosal_pthread` in a cross build for Linux or macOS (where `FindThreads` finds threads) and
  `rtosal_win32` in one for Windows, so `find_package(Threads)` now runs in such builds. A
  bare-metal cross build, the Pico SDK's included (whose platform file sets `UNIX` on a Linux
  host), still gets neither.
- **CMSIS-RTOS2 with `RTOSAL_CMSIS_NO_THREADS` now references `osThreadNew()`,** for
  `rtosal_cmsis_thread_create_detached`. Every layer has it; `osThreadTerminate()`,
  `osThreadSuspend()` and `osThreadResume()` are still left out.
- **The version is 0.6.0** (`version`, `RTOSAL_VERSION` in `rtosal.h`). OpenFFTP_Lwip refuses
  anything older.

### Fixed

- **FreeRTOS on its Windows port (`MSVC-MingW`):** that port defines `portYIELD_FROM_ISR(x)`
  as `return x`, for its simulated interrupt handlers (V11.3.3 does), so 0.4.0's adapter didn't
  compile there (`void` functions returning a value), and its other `_from_isr` functions
  returned `woken` instead of their own result. The adapter now yields through a macro of its
  own, which does nothing under `_WIN32`.
- **Win32: a timed wait could end early**, by up to a tick of `GetTickCount64()` (above).
- **Win32: a thread's whole stack was committed at once** (above).
- **POSIX threads on macOS: a step of the wall clock backward made a timed wait late,** by the
  step (0.4.0 fixed the step forward). Every timed wait, the timers' included, is now a
  relative one, `pthread_cond_timedwait_relative_np()`, for the time left on
  `CLOCK_MONOTONIC`; `rtosal_pthread.c` defines `_DARWIN_C_SOURCE` on macOS for it.
- **CMake: a cross build for ARM Linux got no POSIX target**, nor one for Windows a Win32 target
  (above).

### Tested

- **Run:** the host test with MinGW, MSVC and Linux (the `desktop` and `sanitize` presets),
  and its macOS code path on Linux (`tests/apple_on_linux`, also under ASan and UBSan); R32's
  checks also against Win32 adapters with each fix undone, where they fail. FreeRTOS on its
  POSIX port, V11.3.3 in three builds and Raspberry Pi's V11.1.0+. The CMSIS adapter on
  Zephyr 4.5.1's CMSIS layer, in its four builds.
- **Compiled:** the FreeRTOS adapter on FreeRTOS's Windows port (MSVC and MinGW: 0.4.0's
  fails there), with the MPU wrappers v1 and v2, and in a matrix of `FreeRTOSConfig.h`
  switches (the notifications `#error` included); the CMSIS adapter seven ways, and for
  Cortex-M4; the Pico SMP app; a cross build for arm64 Linux; a Pico-SDK-like cross configure,
  which must define no `rtosal_pthread`.
- **Not run:** macOS itself (fix 7 runs only through the stand-in); RTX5 and CMSIS-FreeRTOS at
  run time, where OpenFFTP_Lwip's tests run the new CMSIS calls on RTX5 in QEMU; ESP-IDF (no
  ESP-IDF Python environment here; ESP-IDF v6.1's `FreeRTOSConfig.h` turns on every new
  gate's switches); 32-bit Windows; boards. ThreadX and Zephyr's own adapter see only the
  version, and weren't rerun.

## 0.4.0

Five features, on every RTOS that can support them: monotonic time, event flags, software
timers, thread flags and fixed-block memory pools. Where the RTOS has the feature, the adapter
uses it; where it lacks the feature but has the parts, OpenRTOSAL builds its own; where neither
works, or the configuration leaves out what it needs, the functions aren't declared. The
headers now keep short comments, and each RTOS's details are in a page of its own,
`docs/<rtos>.md`.

### New

| Feature | The RTOS's own | Built by OpenRTOSAL |
|---|---|---|
| Time | FreeRTOS's tick count with its overflow count (`esp_timer` on ESP-IDF); CMSIS-RTOS2's tick count (Zephyr's uptime on its CMSIS layer); ThreadX's `tx_time_get()`; Zephyr's `k_uptime_get()`; POSIX `CLOCK_MONOTONIC`; Win32's performance counter | |
| Event flags | FreeRTOS event groups, CMSIS-RTOS2 event flags, ThreadX event-flag groups, Zephyr `k_event` | POSIX threads, Win32 |
| Software timers | FreeRTOS timers, CMSIS-RTOS2 timers, ThreadX timers, Zephyr `k_timer` | POSIX threads, Win32 (one host thread per timer) |
| Thread flags | FreeRTOS task notifications, CMSIS-RTOS2 thread flags | ThreadX (an event-flag group in each thread's record), Zephyr (a `k_event` in each thread's record), POSIX threads, Win32 |
| Memory pools | CMSIS-RTOS2 memory pools, ThreadX block pools, Zephyr memory slabs | FreeRTOS (a free list and a counting semaphore), POSIX threads, Win32 |

- **Time** ([TIME.md](TIME.md)): `rtosal_<rtos>_time_ms()`, milliseconds from an arbitrary
  origin, wrapping modulo 2^32; `rtosal_<rtos>_time_ms64()` where a count that wide exists
  (FreeRTOS with a tick of 32 bits or more, CMSIS-RTOS2 on Zephyr's layer, Zephyr, POSIX
  threads, Win32); `rtosal_<rtos>_time_ms_from_isr()` on the RTOSes.
- **Event flags** ([EVENT_FLAGS.md](EVENT_FLAGS.md)): creation helpers, set (also from an
  interrupt on the RTOSes), clear, get, and a wait for any or all of some bits, which can clear
  the bits it waited for. The wait modes `RTOSAL_FLAGS_ANY`, `RTOSAL_FLAGS_ALL` and
  `RTOSAL_FLAGS_CLEAR` are in `rtosal.h`.
- **Thread flags** ([EVENT_FLAGS.md](EVENT_FLAGS.md)): bits sent to one thread OpenRTOSAL
  created (set, and set from an interrupt on the RTOSes), which the thread waits for, clears
  and reads with the event flags' modes.
- **Software timers** ([TIMERS.md](TIMERS.md)): creation helpers (a timer is created
  stopped), start, stop, set the period, and whether it runs. The callback type
  `rtosal_timer_fn_t` is in `rtosal.h`, and a wake adapter has its shape.
- **Memory pools** ([POOLS.md](POOLS.md)): creation helpers (static in a buffer sized with
  `RTOSAL_<RTOS>_POOL_WORDS()`, or heap), alloc with a timeout, alloc from an interrupt, free
  (which refuses a pointer that isn't one of the pool's blocks), and the free count. Every
  block is aligned to `RTOSAL_<RTOS>_POOL_ALIGN`.
- **Gate macros** for every new feature on every adapter (`RTOSAL_<RTOS>_HAS_TIME_MS64`,
  `RTOSAL_<RTOS>_HAS_TIMER`, ...), each defined as 0 or 1, and the usable bits
  `RTOSAL_<RTOS>_EVENT_FLAGS_BITS` and `RTOSAL_<RTOS>_THREAD_FLAGS_BITS`.
- **FreeRTOS:** the build-wide definition `RTOSAL_FREERTOS_FLAGS_INDEX`, and
  `RTOSAL_FREERTOS_MPU_WRAPPERS`.
- **CMSIS-RTOS2:** the build-wide definitions `RTOSAL_CMSIS_NO_TIMERS`,
  `RTOSAL_CMSIS_NO_EVENT_FLAGS`, `RTOSAL_CMSIS_EVENT_FLAGS_BITS`, `RTOSAL_CMSIS_TIMER_CB_SIZE`
  and `RTOSAL_CMSIS_POOL_CB_SIZE` ([Building](README.md#building)).
- **Docs:** a page per RTOS ([docs/freertos.md](docs/freertos.md),
  [docs/cmsis.md](docs/cmsis.md), [docs/threadx.md](docs/threadx.md),
  [docs/zephyr.md](docs/zephyr.md), [docs/posix.md](docs/posix.md),
  [docs/win32.md](docs/win32.md)), and the topic docs `TIME.md`, `EVENT_FLAGS.md`,
  `TIMERS.md` and `POOLS.md`.
- **Tests:** the host test's R21-R28; FreeRTOS F08-F12, and the Pico app's S03 (a real 32-bit
  tick wrap) and S04 (thread flags across both cores); ThreadX X09-X13; Zephyr R20-R26, with
  the `no_events.conf` and `timeout32.conf` builds; the CMSIS adapter's new features run on
  Zephyr's CMSIS layer, with a `timeout32.conf` build too; compiles of the CMSIS adapter with
  `RTOSAL_CMSIS_NO_TIMERS` and `RTOSAL_CMSIS_NO_EVENT_FLAGS`.

### Upgrading

- **Thread records grew on ThreadX, Zephyr, POSIX threads and Win32:** each thread now
  carries its flags (a `TX_EVENT_FLAGS_GROUP`, a `k_event`, or OpenRTOSAL's own). Recompile
  every file that declares a thread's storage (`rtosal_threadx_thread_t`,
  `rtosal_zephyr_thread_t`, `rtosal_pthread_thread_t`) or includes those headers. A ThreadX
  heap thread takes `sizeof(TX_EVENT_FLAGS_GROUP)` more from its byte pool, and every ThreadX
  thread one more ThreadX object. FreeRTOS's and CMSIS-RTOS2's thread records didn't change.
- **FreeRTOS: the adapter now links FreeRTOS's event-group functions.** A build without
  FreeRTOS's `event_groups.c`, on any kernel version, defines `configUSE_EVENT_GROUPS 0` in its
  `FreeRTOSConfig.h`; the event-flag functions are then left out.
- **CMSIS-RTOS2: the adapter now links the layer's `osTimer` and `osEventFlags` functions.** A
  CMSIS-FreeRTOS build without `configUSE_OS2_TIMER` defines `RTOSAL_CMSIS_NO_TIMERS` for the
  whole build; a build without event flags (CMSIS-FreeRTOS without FreeRTOS's
  `event_groups.c`, or another layer without them) defines `RTOSAL_CMSIS_NO_EVENT_FLAGS`.
- **CMSIS-RTOS2: `RTOSAL_CMSIS_WAKE_FLAG` must be a single bit below bit 31,** else the build
  stops with an `#error`. That bit is the wake's, and isn't available as a thread flag
  (`RTOSAL_CMSIS_THREAD_FLAGS_BITS` leaves it out).
- **CMSIS-RTOS2 on Zephyr's CMSIS layer: memory pools need Zephyr's system heap**
  (`CONFIG_HEAP_MEM_POOL_SIZE` above 0), since the layer's `osMemoryPoolNew()` calls
  `k_calloc()`. Without a heap the pool functions aren't declared, and the rest of the adapter
  links as before.
- **ESP-IDF: the component now has `PRIV_REQUIRES esp_timer`,** for the FreeRTOS adapter's
  time functions. ESP-IDF provides `esp_timer`; only a build that leaves that component out
  has to bring it back.
- **Minimum versions for the new features:** FreeRTOS V10.4.4 for timers; Zephyr 4.3, with
  `CONFIG_EVENTS`, for event flags and thread flags; Zephyr 4.2 for CMSIS-RTOS2 thread flags
  on Zephyr's CMSIS layer; Zephyr 4.5.1 for timers with `CONFIG_SMP`, on the Zephyr adapter
  and on Zephyr's CMSIS layer. Below them those functions aren't declared; the features of
  0.3.0 keep their requirements.
- **The headers' comments are short now:** a file comment and one or two lines per function,
  type and gate macro (what it does, what it returns, where it may be called). The usage
  blocks, caveats and per-RTOS rules moved to `docs/<rtos>.md` and the topic docs: look there
  for what the 0.3.0 headers said.

### Fixed

- **Zephyr's 32-bit timeouts:** with `CONFIG_TIMEOUT_64BIT=n`, every finite wait of the Zephyr
  adapter, and of the CMSIS-RTOS2 adapter on Zephyr's CMSIS layer, is now capped at
  `INT32_MAX / 2` ticks, 0.3.0's waits included (0.3.0 capped the Zephyr adapter's at
  `INT32_MAX - 1` ticks, and the CMSIS adapter's only below `osWaitForever`). Zephyr adds the
  ticks elapsed since the last tick it processed, plus one, to a timeout in 32 bits and keeps
  the sum in a signed delta, so a longer wait wrapped negative: on Zephyr 4.5.1 it then never
  ended, and every later timeout stalled behind it. With 64-bit timeouts, Zephyr's default,
  nothing changes.
- **`rtosal_cmsis_wait()` on Zephyr's CMSIS layer** now rounds up to whole milliseconds. The
  layer rounds a thread-flag wait down to milliseconds, so with a tick faster than 1 kHz,
  `rtosal_cmsis_wait(0)` returned at once, and a poll loop could spin; it now sleeps 1 ms.
- **ThreadX: `rtosal_threadx_thread_resume()` returns `true`** when it cancels a suspension
  still pending on a thread that was waiting (ThreadX's `TX_SUSPEND_LIFTED`). It returned
  `false` although the suspension was cancelled; the documentation already said `true`.
- **POSIX threads and Win32: joining yourself no longer hangs** when the thread's key
  (`pthread_setspecific()`) or TLS slot (`TlsSetValue()`) couldn't be set. Join and delete
  now compare the caller's thread id with the record's, instead of using `thread_self()`,
  which is NULL in such a thread.
- **POSIX threads on macOS: a timed wait no longer ends early when the wall clock steps
  forward.** macOS's condition variables run on `CLOCK_REALTIME`, and every timed wait (the
  wake's, the timed mutex lock, semaphores, queues, event flags, thread flags, pools) put its
  deadline there once, so a step forward of the wall clock cut the wait short. Each wait now
  keeps its deadline on `CLOCK_MONOTONIC`, converts it at every wait, and waits again for the
  rest; a step backward can still make one wait late.
- **Docs that didn't match the code:** the README's three functions (the FreeRTOS and
  CMSIS-RTOS2 waits take no object; the hosts wait in milliseconds, not ticks; which CMSIS
  functions are left out, and which fail at run time instead); the longest finite wait on
  FreeRTOS and CMSIS-RTOS2 (`portMAX_DELAY - 1` / `osWaitForever - 1` ticks: about 49.7 days
  only with a 32-bit tick at 1 kHz); on macOS, the POSIX adapter's waits run on
  `CLOCK_REALTIME`.

### Changed

- **FreeRTOS thread flags use task notification `RTOSAL_FREERTOS_NOTIFY_INDEX + 1`** unless
  `RTOSAL_FREERTOS_FLAGS_INDEX` is defined, so a build that moved the wake to index 1 gets
  thread flags at 2. A task notification at that index which an OpenRTOSAL thread uses for
  something else must move, or `RTOSAL_FREERTOS_FLAGS_INDEX` be defined, before that thread
  uses thread flags. With a notification array of 1 entry (ESP-IDF's default) thread flags
  are left out.
- **`rtosal_cmsis.h` includes `<zephyr/portability/cmsis_types.h>` under `__ZEPHYR__` in
  every build** (0.3.0: only with the thread functions), since the timer and pool storage
  need it, and `<zephyr/version.h>`, for the version gates. `rtosal_zephyr.h` now includes
  `<zephyr/version.h>` and `<stddef.h>`; `rtosal_freertos.h` includes FreeRTOS's
  `event_groups.h` and `timers.h`.
- **The CMSIS control-block size table** in [CREATING_OBJECTS.md](CREATING_OBJECTS.md) has
  columns for the timer, event flags and memory pool.
- **The FreeRTOS POSIX test builds its own copy of the port's `wait_for_event.c`**
  (`tests/freertos_posix/wait_for_event.c`), which unlocks the event's mutex when a thread is
  cancelled in `pthread_cond_wait()`. With the port's own copy, its `vPortCancelThread()`
  could leave that mutex locked, and a `vTaskDelete()` of another task hung now and then. The
  bug is the port's, not OpenRTOSAL's; the kernel is untouched.
- **The headers are slimmed** to a file comment of at most 12 lines and at most two comment
  lines per function, type and gate macro; what they said moved to `docs/<rtos>.md` and the
  topic docs, nothing dropped.

## 0.3.0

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
  `RTOSAL_CMSIS_SEMAPHORE_CB_SIZE` and `RTOSAL_CMSIS_NO_THREADS` ([Building](README.md#building)).
- **ThreadX:** `RTOSAL_THREADX_QUEUE_WORDS(item_size, length)`, the size of a queue's
  buffer.
- **Tests:** the host test's R09-R20; FreeRTOS F05-F07, and a second build with the
  mutex-holder switch; ThreadX X05-X07, and X08 without ThreadX's error checking; Zephyr's
  queues, threads, mutexes and semaphores, with a build without thread custom data; the
  CMSIS adapter linked and run on Zephyr's CMSIS layer; compiles against CMSIS-RTX's header
  and without the thread functions; FreeRTOS with the MPU wrappers; and FreeRTOS threads on
  both cores of a Pico W.

## 0.2.0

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
