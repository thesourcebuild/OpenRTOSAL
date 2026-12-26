# Time and timeouts

OpenRTOSAL reads one clock on every RTOS. It counts milliseconds, and it only goes forward. Use
it to measure how long something took, or to time work in a poll loop without sleeping.

This page also has the timeout rules that every call that waits follows. The
[README](README.md) lists the other topics.

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_time_ms()` | reads the clock | milliseconds from an arbitrary origin, wrapping modulo 2^32 (`uint32_t`) |
| `rtosal_<rtos>_time_ms64()` | the same count without the wrap, where the RTOS keeps one ([Per RTOS](#per-rtos)) | milliseconds from the same origin (`uint64_t`) |
| `rtosal_<rtos>_time_ms_from_isr()` | `time_ms` from an interrupt, on the RTOS adapters | as `time_ms` |
| `rtosal_<rtos>_sleep_ms(ms)` | sleeps at least `ms`, on FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32 ([below](#sleep)) | nothing |

Where both exist, `time_ms()` is the low 32 bits of `time_ms64()`.

Not every adapter has every function:

- `time_ms` exists everywhere, except on ThreadX built with `TX_NO_TIMER`
  ([below](#threadx-without-a-timer-tx_no_timer)).
- `time_ms64` exists on FreeRTOS with a tick of 32 bits or more, on CMSIS-RTOS2 with Zephyr's
  layer, and on Zephyr, POSIX threads and Win32. ThreadX doesn't have it.
- `time_ms_from_isr` exists on FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr. POSIX threads and
  Win32 have no interrupts.

The macros `RTOSAL_<RTOS>_HAS_TIME_MS`, `RTOSAL_<RTOS>_HAS_TIME_MS64` and
`RTOSAL_<RTOS>_HAS_TIME_MS_FROM_ISR` are 1 where the function exists, and 0 where it doesn't.

The clock moves in steps of one tick on the RTOSes, for example 10 ms at 100 Hz. On ESP-IDF and
the hosts it moves in steps of 1 ms.

## Comparing times across the wrap

`time_ms()` wraps to 0 after `0xFFFFFFFF`, about every 49.7 days. To compare two times,
subtract first, in `uint32_t`:

```c
if ((uint32_t)(now - start) >= period)
{
  /* period ms have passed since start */
}
```

The difference is right across the wrap, for any interval up to `0xFFFFFFFF` ms. The cast keeps
it 32 bits wide, whatever the size of `int`.

Never compare against a deadline, as in `now >= start + period`. Near the wrap, `start + period`
wraps first, and the test goes wrong.

An example, with `start` read 256 ms before the wrap and `period` 300 ms. Both answers are
right:

| When | `start` | `now` | `(uint32_t)(now - start)` | `>= 300` |
|---|---|---|---|---|
| 16 ms later | `0xFFFFFF00` | `0xFFFFFF10` | 16 | no |
| 400 ms later, past the wrap | `0xFFFFFF00` | `0x00000090` | 400 | yes |

The deadline form fails here. `start + 300` wraps to `0x0000002C`. So 16 ms later,
`now >= deadline` (`0xFFFFFF10 >= 0x2C`) is already true, 284 ms too early.

In a poll loop, you can time work with the clock instead of a sleep:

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

On most setups `time_ms()` wraps cleanly. On a few it can jump, once in a long while, for
example at a tick rate that doesn't divide 1000. Each `docs/<rtos>.md` page says when.

## Not a calendar time

The clock starts at an arbitrary point. Usually that is the moment the kernel started, or on
ESP-IDF and the hosts the boot. So the count doesn't tell you the date or the time of day. It
doesn't follow changes to the wall clock, and it differs from one run to the next. For a date,
use an RTC, SNTP or the host's calendar functions.

## Timeouts

Every call that waits takes a timeout `ms`, a `uint32_t` in milliseconds. These calls are the
timed locks (`mutex_lock`, `recursive_mutex_lock`), `semaphore_take`, `queue_send`,
`queue_receive`, `event_flags_wait`, `thread_flags_wait` and `pool_alloc`. The lock hooks and
`thread_join` have no timeout: they always wait until done.

`ms` has three kinds of value:

- `RTOSAL_NO_WAIT` (0) tries once and doesn't wait.
- `RTOSAL_WAIT_FOREVER` (`0xFFFFFFFF`) waits until done.
- Any other value waits up to that many milliseconds. On the RTOSes it is rounded up to whole
  ticks, at least one. It is also kept below the RTOS's "forever", so it never turns into one.
  The hosts have no ticks, so there a wait is that many milliseconds.

A wait counted in ticks can end up to one tick early. It ends on a tick interrupt, and the
first one may come right after the wait starts.

What "forever" is on each RTOS, and the longest finite wait:

| RTOS | "Forever" | Longest finite wait |
|---|---|---|
| FreeRTOS | `portMAX_DELAY`, waited again and again | `portMAX_DELAY - 1` ticks: about 49.7 days with a 32-bit tick at 1 kHz |
| CMSIS-RTOS2 | `osWaitForever` | `osWaitForever - 1` ticks: about 49.7 days at 1 kHz |
| ThreadX | `TX_WAIT_FOREVER` | `TX_WAIT_FOREVER - 1` ticks: any `ms` at 1 kHz or slower |
| Zephyr | `K_FOREVER` | any `ms` with 64-bit timeouts, Zephyr's default |
| POSIX threads, Win32 | no deadline | `0xFFFFFFFE` ms, about 49.7 days |

On Zephyr and on Zephyr's CMSIS layer with `CONFIG_TIMEOUT_64BIT=n`, every finite wait is
capped at `INT32_MAX / 2` ticks. That is about 29.8 hours at 10 kHz.

A "forever" wait can still end early with `false` in a few cases. On ThreadX, for example, a
delete of the object ends it, and on Zephyr a reset of the queue does. Each `docs/<rtos>.md`
page lists them.

## The wait of the three functions

`rtosal_<rtos>_wait()` is the wait of [the three functions](README.md#the-three-functions). It
has its own rules:

- 0 still sleeps one tick, so a poll loop never spins. On the hosts it sleeps 1 ms, and on
  Zephyr's CMSIS layer at least 1 ms.
- There is no "forever". `0xFFFFFFFF` is a long finite wait, capped like the other waits.
- On ThreadX built with `TX_NO_TIMER`, it waits until woken.

So, when a library's poll returns 0 ("poll me again now"):

```c
(void)rtosal_freertos_wait(lib_poll());                  /* sleeps one tick */
(void)rtosal_freertos_queue_receive(q, &m, lib_poll());  /* returns at once */
```

The same holds on every adapter. `rtosal_cmsis_wait(lib_poll())`,
`rtosal_zephyr_wait(wake, lib_poll())` and the others sleep a tick (or a millisecond) on 0. A
`queue_receive` with 0 doesn't block at all.

## ThreadX without a timer (TX_NO_TIMER)

ThreadX built with `TX_NO_TIMER` has no clock, so it has no timeouts either:

- The time functions and the timer functions ([TIMERS.md](TIMERS.md)) aren't declared.
- No finite wait ever ends by time. A call with a finite `ms` waits until it succeeds, as with
  `RTOSAL_WAIT_FOREVER`. `RTOSAL_NO_WAIT` still returns at once.
- `rtosal_threadx_wait(wake, ms)` waits until woken, whatever `ms` is, even 0. So a poll loop
  runs only when the library wakes it, and the wake must be connected.

More in [docs/threadx.md](docs/threadx.md).

## Sleep

`rtosal_<rtos>_sleep_ms(ms)` sleeps at least `ms`. Call it from a thread, never from an
interrupt. Nothing wakes it early. For a poll loop that a library may wake, use the wait above.

It exists on FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32. There the macro
`RTOSAL_<RTOS>_HAS_SLEEP` is 1. ThreadX and Zephyr don't have it.

- 0 doesn't wait. It calls nothing, so it doesn't even yield.
- Any other value is rounded up to ticks like the timed waits, at least one. Like any wait
  counted in ticks, it can still be up to one tick shorter in real time. The hosts sleep in
  their own clock's units.
- `0xFFFFFFFF` (`RTOSAL_WAIT_FOREVER`) asks for the longest delay the RTOS has:

| RTOS | The call | `0xFFFFFFFF` |
|---|---|---|
| FreeRTOS | `vTaskDelay()` | `portMAX_DELAY` ticks: a long finite delay (`vTaskDelay()` has no "forever") |
| CMSIS-RTOS2 | `osDelay()` | `osWaitForever`: forever on RTX; on CMSIS-FreeRTOS `portMAX_DELAY` ticks; on Zephyr's layer forever with 32-bit timeouts, `0xFFFFFFFF` ticks with 64-bit ones |
| POSIX threads | `nanosleep()` | `0xFFFFFFFF` ms, about 49.7 days |
| Win32 | `Sleep()` | `Sleep(INFINITE)`: forever |

## Per RTOS

How each RTOS keeps time and handles timeouts, with its limits and special cases:

- FreeRTOS: [time](docs/freertos.md#time), [timeouts](docs/freertos.md#timeouts)
- CMSIS-RTOS2: [time](docs/cmsis.md#time), [timeouts](docs/cmsis.md#timeouts)
- ThreadX: [time](docs/threadx.md#time), [timeouts](docs/threadx.md#timeouts). In
  `tx_application_define()` and in a timer callback, pass only `RTOSAL_NO_WAIT`: ThreadX refuses
  any other timeout there.
- Zephyr: [time](docs/zephyr.md#time), [limits](docs/zephyr.md#limits)
- POSIX threads: [time](docs/posix.md#time), [timeouts](docs/posix.md#timeouts-and-the-clock)
- Win32: [time](docs/win32.md#time), [timeouts](docs/win32.md#timeouts-and-the-clocks)
