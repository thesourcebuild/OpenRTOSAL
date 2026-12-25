# Time and timeouts

OpenRTOSAL reads one clock on every RTOS: a count of milliseconds that only goes forward, for
measuring intervals and for timing work in a poll loop without sleeping. It also gives every
call that waits the same timeout rules. This file covers both. Back to the
[README](README.md).

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_time_ms()` | reads the clock | milliseconds from an arbitrary origin, wrapping modulo 2^32 (`uint32_t`) |
| `rtosal_<rtos>_time_ms64()` | the same count without the wrap, where the RTOS keeps one ([Per RTOS](#per-rtos)) | milliseconds from the same origin (`uint64_t`) |
| `rtosal_<rtos>_time_ms_from_isr()` | `time_ms` from an interrupt, on the RTOS adapters | as `time_ms` |
| `rtosal_<rtos>_sleep_ms(ms)` | sleeps at least `ms`, on FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32 ([below](#sleep)) | nothing |

Where both exist, `time_ms()` is the low 32 bits of `time_ms64()`.

Not every adapter has every function. The macros `RTOSAL_<RTOS>_HAS_TIME_MS`,
`RTOSAL_<RTOS>_HAS_TIME_MS64` and `RTOSAL_<RTOS>_HAS_TIME_MS_FROM_ISR` are defined on every
adapter, as 1 where the function exists and 0 where it doesn't (then it isn't declared):

- **`time_ms`:** everywhere, except ThreadX built with `TX_NO_TIMER`
  ([below](#threadx-without-a-timer-tx_no_timer)).
- **`time_ms64`:** FreeRTOS with a tick type of 32 bits or more, CMSIS-RTOS2 on Zephyr's layer
  only, Zephyr, POSIX threads and Win32. Never on ThreadX, whose clock is a `ULONG` that wraps.
- **`time_ms_from_isr`:** FreeRTOS, CMSIS-RTOS2, ThreadX (not under `TX_NO_TIMER`) and Zephyr.
  POSIX threads and Win32 have no interrupts.

## Comparing times across the wrap

`time_ms()` wraps to 0 after `0xFFFFFFFF`, about every 49.7 days. Compare times by subtracting
first, in `uint32_t`:

```c
if ((uint32_t)(now - start) >= period)
{
  /* period ms have passed since start */
}
```

The difference is right across the wrap, for any interval up to `0xFFFFFFFF` ms. The cast keeps
it 32 bits wide whatever the size of `int`. Never compare against a deadline
(`now >= start + period`): near the wrap, `start + period` wraps first.

A worked example, with `start` read 256 ms before the wrap and `period` 300 ms:

| When | `start` | `now` | `(uint32_t)(now - start)` | `>= 300` |
|---|---|---|---|---|
| 16 ms later | `0xFFFFFF00` | `0xFFFFFF10` | 16 | no: right |
| 400 ms later, past the wrap | `0xFFFFFF00` | `0x00000090` | 400 | yes: right |

The deadline form fails here: `start + 300` is `0x0000002C` once it wraps, so 16 ms later
`now >= deadline` (`0xFFFFFF10 >= 0x2C`) is already true, 284 ms early.

In a poll loop, timing work with the clock instead of a sleep:

```c
static uint32_t s_last;

void app_poll(void)                               /* called from the task's loop */
{
  uint32_t now = rtosal_zephyr_time_ms();

  if ((uint32_t)(now - s_last) >= 1000U)          /* once a second, across the wrap too */
  {
    s_last += 1000U;                              /* steady rate; s_last = now restarts */
    /* ... the work ... */
  }
}
```

For intervals longer than 49.7 days, use `time_ms64()` where it exists.

## Not a calendar time

The origin is arbitrary: usually the moment the kernel started (FreeRTOS shifts it by
`configINITIAL_TICK_COUNT`; ThreadX's `tx_time_set()` moves it), and on ESP-IDF and the hosts
typically the boot. The count says nothing about the date or the time of day, doesn't follow
changes to the wall clock, and differs from one run to the next. For a date, use an RTC, SNTP
or the host's calendar functions.

## Per RTOS

| RTOS | Source | Exact modulo 2^32 | `time_ms64` | From an interrupt |
|---|---|---|---|---|
| FreeRTOS | the tick count and its overflow count, read together (`vTaskSetTimeOutState()`) | at any tick rate (below) | with a tick type of 32 bits or more | `rtosal_freertos_time_ms_from_isr`; the other two from a task |
| FreeRTOS on ESP-IDF | `esp_timer_get_time()`, microseconds since boot | always | yes | all three |
| CMSIS-RTOS2: RTX, CMSIS-FreeRTOS, other layers | `osKernelGetTickCount()` (32 bits) and `osKernelGetTickFreq()` | at rates that divide 1000 (1000 Hz, RTX's default; 500, 250, 200, 100 Hz) | no | all, `_from_isr` being the same call |
| CMSIS-RTOS2 on Zephyr's layer | `k_uptime_get_32()`, `k_uptime_get()` | always | yes | all |
| ThreadX | `tx_time_get()` (a `ULONG`) and `TX_TIMER_TICKS_PER_SECOND` | at rates that divide 1000 (100 Hz, ThreadX's default; 1000, 500, 250, 200 Hz); at any rate with a 64-bit `ULONG` | no | `_from_isr`, the same call |
| Zephyr | `k_uptime_get_32()`, `k_uptime_get()` | always | yes | all |
| POSIX threads | `clock_gettime(CLOCK_MONOTONIC)` | always | yes | no interrupts |
| Win32 | `QueryPerformanceCounter()` and `QueryPerformanceFrequency()` | always | yes | no interrupts |

The resolution is one tick on the RTOSes (10 ms at 100 Hz) and 1 ms on ESP-IDF and the hosts.
"Exact modulo 2^32" means `time_ms()` wraps cleanly, so the rule above holds across the wrap.
Elsewhere it jumps, rarely:

- **FreeRTOS** (not on ESP-IDF) combines the tick count and the overflow count into one count of
  W bits: 8 times `sizeof(TickType_t) + sizeof(UBaseType_t)`, at most 64. That is 64 on the
  common 32-bit ports, the tick count alone with a 64-bit tick (the POSIX port), 40 or 48 with a
  32-bit tick and an 8- or 16-bit `UBaseType_t` (34 years and more at 1 kHz), and 24 on
  AVR-like ports (16-bit ticks, 8-bit `UBaseType_t`). `time_ms()` jumps once every 2^W ticks
  when W is under 32 (about 4.7 hours at 1 kHz with W 24), or when the rate doesn't divide
  1000. Nothing needs to read the clock once per wrap. With a 16-bit tick there is no
  `time_ms64`.
- **CMSIS-RTOS2 off Zephyr:** at a rate that doesn't divide 1000 (1024 Hz, 10 kHz) it jumps once
  every 2^32 ticks, when the tick count wraps (about 48.5 days at 1024 Hz). The layer needs a
  32-bit tick count: a 16-bit one would wrap the time every 2^16 ticks.
- **ThreadX:** with a 32-bit `ULONG` at a rate that doesn't divide 1000, once every 2^32 ticks;
  and whenever `tx_time_set()` sets the clock, so an interval measured across it means nothing.
  `TX_TIMER_TICKS_PER_SECOND` must match the rate the port really ticks at.
- **Zephyr, Zephyr's CMSIS layer, ESP-IDF, POSIX threads and Win32:** never.

Where each may be called:

- **FreeRTOS:** `time_ms` and `time_ms64` from a task, `time_ms_from_isr` from an interrupt; on
  ESP-IDF all three anywhere.
- **CMSIS-RTOS2:** all of them in threads, interrupts and timer callbacks.
- **ThreadX:** `time_ms` in threads, timer callbacks and `tx_application_define()` (where it
  reads 0 unless `tx_time_set()` was called), `time_ms_from_isr` in interrupts.
- **Zephyr:** anywhere, start-up code included.
- **POSIX threads and Win32:** any thread.

More in [docs/freertos.md](docs/freertos.md#time), [docs/cmsis.md](docs/cmsis.md#time),
[docs/threadx.md](docs/threadx.md#time), [docs/zephyr.md](docs/zephyr.md#time),
[docs/posix.md](docs/posix.md#time) and [docs/win32.md](docs/win32.md#time).

## ThreadX without a timer (TX_NO_TIMER)

ThreadX built with `TX_NO_TIMER` (with `TX_TIMER_PROCESS_IN_ISR`, which ThreadX requires with
it) has no clock and no timeouts:

- `rtosal_threadx_time_ms`, `rtosal_threadx_time_ms_from_isr` and the timer functions
  ([TIMERS.md](TIMERS.md)) aren't declared (`RTOSAL_THREADX_HAS_TIME_MS` and
  `RTOSAL_THREADX_HAS_TIMER` are 0).
- **No finite wait ever expires.** Every call with a finite `ms` waits until it succeeds, as
  with `RTOSAL_WAIT_FOREVER`; `RTOSAL_NO_WAIT` still returns at once.
- **`rtosal_threadx_wait(wake, ms)` waits until woken**, whatever `ms`, even 0 (which otherwise
  sleeps one tick). A poll loop then polls only when the library wakes it, so the wake must be
  connected.

More in [docs/threadx.md](docs/threadx.md).

## Timeouts

Every call that waits takes a timeout `ms`, a `uint32_t` in milliseconds: the timed locks
(`mutex_lock`, `recursive_mutex_lock`), `semaphore_take`, `queue_send`, `queue_receive`,
`event_flags_wait`, `thread_flags_wait` and `pool_alloc`. (The lock hooks and `thread_join`
always wait until done.)

- **`RTOSAL_NO_WAIT` (0):** don't wait: try once and return.
- **`RTOSAL_WAIT_FOREVER` (`0xFFFFFFFF`):** wait until done.
- **Any other value:** rounded up to the RTOS's ticks, at least one, and capped at the longest
  finite timeout the RTOS has (its "forever" minus one tick, or less, below), so it never turns
  into "forever". The hosts have no ticks: there a wait is that many milliseconds on the clock.

A wait counted in ticks ends on a tick interrupt, so it can be up to one tick shorter than
`ms`, depending on where in the tick it started.

"Forever" on each RTOS, and whether OpenRTOSAL waits again when the RTOS ends it early:

- **FreeRTOS:** waits on `portMAX_DELAY` again and again, so it holds even with
  `INCLUDE_vTaskSuspend 0`.
- **CMSIS-RTOS2:** waits with `osWaitForever`, and again while the call ends with
  `osErrorTimeout` and the kernel is running: on RTX and CMSIS-FreeRTOS, suspending or resuming
  a thread that waits ends its wait early with that result. Each new wait blocks, so nothing
  spins. If the wait times out while the kernel isn't running, it isn't retried: `false` (RTX
  can't block before `osKernelStart()` or with the kernel locked, and returns at once; a wait
  that can succeed at once still succeeds). `rtosal_cmsis_pool_alloc` makes one call even for
  forever, so it may end early ([POOLS.md](POOLS.md)).
- **ThreadX:** `TX_WAIT_FOREVER` (and `RTOSAL_NO_WAIT` is `TX_NO_WAIT`). ThreadX ends one early
  only for `tx_thread_wait_abort()` or a delete of the object, and both give `false`.
- **Zephyr:** `K_FOREVER` (and `RTOSAL_NO_WAIT` is `K_NO_WAIT`). A reset of a queue ends the waits
  on it with `false` ([QUEUES.md](QUEUES.md#resetting-a-queue)).
- **POSIX threads and Win32:** no deadline.

The longest finite wait:

| RTOS | Longest finite wait |
|---|---|
| FreeRTOS | `portMAX_DELAY - 1` ticks: about 49.7 days with a 32-bit tick at 1 kHz (4.97 days at 10 kHz); `0xFFFE` ticks with a 16-bit tick (about 65.5 s at 1 kHz); any `ms` with a 64-bit tick |
| CMSIS-RTOS2 | `osWaitForever - 1` ticks: about 49.7 days at 1 kHz; on Zephyr's layer with `CONFIG_TIMEOUT_64BIT=n`, `INT32_MAX / 2` ticks (as Zephyr) |
| ThreadX | `TX_WAIT_FOREVER - 1` ticks: any `ms` with a 32-bit `ULONG` at 1 kHz or slower |
| Zephyr | any `ms` with 64-bit timeouts (Zephyr's default); with `CONFIG_TIMEOUT_64BIT=n`, `INT32_MAX / 2` ticks: about 29.8 hours at 10 kHz, 12.4 days at 1 kHz, and at 100 Hz no `uint32_t` of milliseconds reaches it |
| POSIX threads, Win32 | `0xFFFFFFFE` ms, about 49.7 days |

**Zephyr's 32-bit timeouts:** without `CONFIG_TIMEOUT_64BIT`, Zephyr adds the ticks elapsed
since its last tick, plus one, to a timeout in 32 bits and keeps the sum in a signed delta, so
a count near `INT32_MAX` wraps negative. Depending on the Zephyr version, such a wait then ends
at once, or never ends and stalls every later timeout. So both the Zephyr adapter and the
CMSIS-RTOS2 adapter on Zephyr's layer cap every finite wait at `INT32_MAX / 2` ticks there. A
capped wait is still long and finite: it ends after the cap, never at once, and never turns
into `K_FOREVER` ([docs/zephyr.md](docs/zephyr.md#limits)).

Other points per RTOS:

- **FreeRTOS:** a call waits only in a task, with the scheduler running and not suspended.
- **CMSIS-RTOS2:** on RTX and CMSIS-FreeRTOS a finite wait may end early (`false`) when its
  thread is suspended or resumed. On CMSIS-FreeRTOS no call with a timeout may wait while the
  kernel is locked, and no thread may suspend itself then: FreeRTOS asserts.
- **ThreadX:** milliseconds become ticks with `TX_TIMER_TICKS_PER_SECOND` (100 unless the build
  defines it), which must match the rate the port really ticks at. In
  `tx_application_define()` and in a timer callback, wait only with `RTOSAL_NO_WAIT`: with
  ThreadX's error checking any other timeout is refused there (`false`, `TX_WAIT_ERROR`), even
  when the call could succeed at once; a build that defines `TX_DISABLE_ERROR_CHECKING` loses
  that check, and such a call is then undefined. Under `TX_NO_TIMER` finite waits don't expire
  ([above](#threadx-without-a-timer-tx_no_timer)).
- **POSIX threads:** deadlines are on `CLOCK_MONOTONIC`. macOS has no
  `pthread_condattr_setclock()`, so there each wait is a relative one
  (`pthread_cond_timedwait_relative_np()`) for the time left on `CLOCK_MONOTONIC`, and waits
  again if it ends before the deadline: a step of the wall clock, either way, moves nothing.
- **Win32:** deadlines are on the performance counter, the clock of `time_ms`, in
  microseconds: a wait that Windows ends a little early (its timer ticks every 15.6 ms or so)
  waits again for the rest, so it never ends before its time, and may end up to a timer tick
  late. `rtosal_win32_wait()`, the wake's wait, is the exception: it is one
  `WaitForSingleObject()` ([docs/win32.md](docs/win32.md#the-lock-the-wake-and-the-wait)).

### The wait of the three functions

`rtosal_<rtos>_wait()`, the wait of the three functions in the README, keeps its own rules. 0
still sleeps one tick (a millisecond on the hosts, and on Zephyr's CMSIS layer at least a
millisecond), so a poll loop never spins. There is no "forever": `0xFFFFFFFF` is a long finite
wait, capped as above (about 49.7 days with a 32-bit tick at 1 kHz). On ThreadX under
`TX_NO_TIMER` it waits until woken. So, when a library's poll returns 0 ("poll me again
now"):

```c
(void)rtosal_freertos_wait(lib_poll());                  /* sleeps one tick */
(void)rtosal_freertos_queue_receive(q, &m, lib_poll());  /* returns at once */
```

The same holds on every adapter: `rtosal_cmsis_wait(lib_poll())`,
`rtosal_zephyr_wait(wake, lib_poll())` and the others sleep a tick (or a millisecond) on 0,
while a `queue_receive` with 0 doesn't block at all.

## Sleep

`rtosal_<rtos>_sleep_ms(ms)` sleeps at least `ms`, from a thread (never an interrupt), and
nothing wakes it early: for a poll loop that a library may wake, use the wait above. It exists
on FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32, with the gate `RTOSAL_<RTOS>_HAS_SLEEP`
(on FreeRTOS `INCLUDE_vTaskDelay 1`; 1 elsewhere). ThreadX and Zephyr don't have it.

- **0 doesn't wait:** it calls nothing, so it doesn't even yield.
- **Any other value** is rounded up to ticks as the timed waits are, at least one, so a tick
  count measures at least `ms` (a wait counted in ticks may still be up to one tick shorter in
  real time, as above). The hosts sleep in their own clock's units.
- **`0xFFFFFFFF` (`RTOSAL_WAIT_FOREVER`) asks for the longest delay the RTOS has:**

| RTOS | The call | `0xFFFFFFFF` |
|---|---|---|
| FreeRTOS | `vTaskDelay()` | `portMAX_DELAY` ticks: a long finite delay (`vTaskDelay()` has no "forever") |
| CMSIS-RTOS2 | `osDelay()` | `osWaitForever`: forever on RTX; on CMSIS-FreeRTOS `portMAX_DELAY` ticks; on Zephyr's layer forever with 32-bit timeouts, `0xFFFFFFFF` ticks with 64-bit ones |
| POSIX threads | `nanosleep()`, again for the rest after a signal (`EINTR`) | `0xFFFFFFFF` ms, about 49.7 days |
| Win32 | `Sleep()`, again until the performance counter has passed the time (`Sleep()` may end a little early) | `Sleep(INFINITE)`: forever |
