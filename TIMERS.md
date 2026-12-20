# Software timers

A software timer calls a function of yours, its callback, a period after it is started: once
(a one-shot timer) or every period until it is stopped (a periodic one). OpenRTOSAL creates
timers stopped; you start, stop and restart them, change their period, and delete them. Where
the callback runs differs most between the RTOSes, so that comes first. Back to the
[README](README.md).

## Where the callback runs

The callback has one type on every RTOS, `rtosal_timer_fn_t` in `rtosal.h`, the shape of a
wake hook:

```c
typedef void (*rtosal_timer_fn_t)(void *arg);
```

| RTOS | The callback runs in | It may call | Calls that can still run after `stop` returns |
|---|---|---|---|
| FreeRTOS, CMSIS-FreeRTOS | the timer task (the daemon, at `configTIMER_TASK_PRIORITY`) | task functions with `RTOSAL_NO_WAIT`, and the wakes (`rtosal_freertos_wake`, `rtosal_cmsis_wake`); never a `_from_isr` function (on RISC-V `portYIELD_FROM_ISR()` switches context at once) | several: a late timer task runs every missed period of a periodic timer, back to back, before it reaches the stop. On CMSIS-FreeRTOS a one-shot whose start the timer task hasn't taken when its period passes can't be stopped: it runs once, a period after the timer task takes the start |
| RTX | its timer thread | task functions with `RTOSAL_NO_WAIT` | several: RTX queues one call per expiry |
| ThreadX | its timer thread (`TX_TIMER_THREAD_PRIORITY`); with `TX_TIMER_PROCESS_IN_ISR`, the timer interrupt | functions that never wait: `RTOSAL_NO_WAIT` calls, the `_from_isr` functions, the wakes, the sets; with `TX_TIMER_PROCESS_IN_ISR`, interrupt-safe functions only | at most one, and only when `stop`'s caller is more urgent than the timer thread (a smaller priority number than `TX_TIMER_THREAD_PRIORITY`); none with `TX_TIMER_PROCESS_IN_ISR` on one core |
| Zephyr, Zephyr's CMSIS layer | **an interrupt** (the system clock's) | interrupt-safe functions only: the wakes and the `_from_isr` functions | none on one CPU; on SMP, a call already running on another CPU may finish |
| POSIX threads, Win32 | the timer's own thread | anything that doesn't wait long, and no lock that `stop`'s caller may hold | none: `stop` waits for a call in flight |

**The portable rule:** a callback must not wait (any wait stalls every other timer behind it),
and on Zephyr, on Zephyr's CMSIS layer and on ThreadX with `TX_TIMER_PROCESS_IN_ISR` it may call
only interrupt-safe functions. **A wake is always a safe callback:** pass
`rtosal_<rtos>_wake` (or the queue wake, [QUEUES.md](QUEUES.md#the-queue-wake)) as `fn`, with
its object as `arg`, and do the work in the task it wakes.

- **Calls already due may still run after `stop` returns**, as the last column says, on every
  RTOS but the hosts. Tolerate one or more late calls, or have the callback check a state of
  your own.
- **A timer's calls never overlap one another.** On the hosts each timer has its own thread, so
  the callbacks of two timers can run at the same time; guard what they share.
- In a callback, `thread_self()` is NULL and the thread-flag waits return `false`: no callback
  runs in an OpenRTOSAL thread.

More in [docs/freertos.md](docs/freertos.md#timers), [docs/cmsis.md](docs/cmsis.md#timers),
[docs/threadx.md](docs/threadx.md#timers), [docs/zephyr.md](docs/zephyr.md#timers),
[docs/posix.md](docs/posix.md#timers) and [docs/win32.md](docs/win32.md#timers).

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`; `t` is the timer a
create helper returned.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_timer_create_static(storage, fn, arg, period_ms, periodic)` | a stopped timer in your memory that calls `fn(arg)` `period_ms` after each start, once or (`periodic`) every period | the timer; NULL for a NULL `storage` or `fn`, a period 0 or too long, or a failure |
| `rtosal_<rtos>_timer_create_heap(fn, arg, period_ms, periodic)` | the same, in memory the helper allocates | as `timer_create_static` |
| `rtosal_<rtos>_timer_delete_static(t)` | stops and ends a timer made by `_create_static` | `true` when done ([below](#ending-a-timer)) |
| `rtosal_<rtos>_timer_delete_heap(t)` | the same for `_create_heap`, then frees its memory | as `timer_delete_static` |
| `rtosal_<rtos>_timer_start(t)` | starts the timer, or restarts a running one: the next call `period_ms` from now | `true` when done; `false` for NULL, when the command can't be queued (FreeRTOS, CMSIS-FreeRTOS), or once delete has started |
| `rtosal_<rtos>_timer_stop(t)` | stops the timer; stopping a stopped timer is `true` | `true` when done; `false` for NULL, when the adapter can't tell yet (CMSIS-FreeRTOS: stop again), when the command can't be queued, or once delete has started |
| `rtosal_<rtos>_timer_set_period(t, period_ms)` | sets the period: a running timer restarts with it from now, a stopped one keeps it for its next start | `true` when done; `false` for NULL, a period 0 or too long, when the restart can't be queued, or once delete has started |
| `rtosal_<rtos>_timer_is_active(t)` | whether the timer runs | `true` while it runs; `false` for NULL; may be briefly stale ([below](#start-stop-set_period-and-is_active)) |

`period_ms` is `uint32_t`, `periodic` is `bool`. **ThreadX's `_create_heap` takes the byte
pool first:** `rtosal_threadx_timer_create_heap(pool, fn, arg, period_ms, periodic)`.

| RTOS | Handle (`t`) | `storage` for `_create_static` |
|---|---|---|
| FreeRTOS | `rtosal_freertos_timer_t *` | `rtosal_freertos_timer_t` |
| CMSIS-RTOS2 | `rtosal_cmsis_timer_t *` | `rtosal_cmsis_timer_storage_t` (the record and the layer's control block) |
| ThreadX | `rtosal_threadx_timer_t *` | `rtosal_threadx_timer_t` |
| Zephyr | `rtosal_zephyr_timer_t *` | `rtosal_zephyr_timer_t` |
| POSIX threads | `rtosal_pthread_timer_t *` | `rtosal_pthread_timer_t` |
| Win32 | `rtosal_win32_timer_t *` | `rtosal_win32_timer_t` |

Each is a record of OpenRTOSAL's (the callback, its argument, the period, the state), so a timer
must come from the helpers on every RTOS.

Not every adapter has every function. The macros `RTOSAL_<RTOS>_HAS_TIMER` (start, stop,
set_period, is_active), `..._TIMER_STATIC` and `..._TIMER_HEAP` are 1 where their functions exist
([Per RTOS](#per-rtos)); a function that doesn't exist isn't declared.

## Start, stop, set_period and is_active

The functions behave the same on every RTOS, whatever the RTOS's own calls do:

- **`start` always restarts:** on a running timer too, the next call comes `period_ms` after the
  start (on FreeRTOS, after the timer task takes the command).
- **`set_period` restarts only a running timer.** A stopped timer, or a one-shot that has run,
  stays stopped and uses the new period at its next `start`.
- **A one-shot that has run reads stopped**, and stays so, also after a `set_period`.
- **`is_active` may be briefly stale** on the RTOSes, so use it as a hint, never to synchronise:
  on FreeRTOS and CMSIS-FreeRTOS the commands go through the timer task's queue and a one-shot's
  end is worked out from the tick count, so it can read "stopped" a little early (by the timer
  task's lag), never late; on ThreadX a one-shot that is due but not yet taken by the timer
  thread still reads active; on Zephyr a one-shot can read stopped while its expiry is due but
  not yet handled (the call still comes). It is exact on the hosts.
- **A `set_period` that races a one-shot's expiry** (it fires between the check and the restart)
  can let both the old expiry and the restarted one run.
- **On FreeRTOS and CMSIS-FreeRTOS, `start`, `stop` and `set_period` queue a command** to the
  timer task without waiting, and return `false` when its queue (`configTIMER_QUEUE_LENGTH`) is
  full: call again. A task more urgent than the timer task must block between retries (from its
  poll loop, say): a busy retry starves the timer task.

## Calls on one timer must not overlap

Make the calls on one timer from one thread, or under a lock of your own. The adapters call the
RTOS outside any lock of theirs (a FreeRTOS queue send can't run inside a critical section on
ESP-IDF; ThreadX's adapter has no lock), so overlapping `start`, `stop` and `set_period` on one
timer could lose a start. Zephyr and the hosts happen to serialise them; don't rely on it. Calls
on different timers may overlap freely.

## Threads only, never from a callback

**Every timer function is for threads (tasks) only:** never from an interrupt, and never from a
timer callback, its own timer's or another's. Zephyr's CMSIS layer refuses them there
(`osErrorISR`); on Zephyr a delete in an interrupt returns `false`; ThreadX refuses a create or
a delete in a callback; on the hosts a delete from the timer's own callback returns `false`, and
a stop there stops without waiting.

The creates may also run in start-up code on CMSIS-RTOS2 (after `osKernelInitialize()`) and on
ThreadX (`tx_application_define()`, where `start` works too: the timer runs once the scheduler
does).

## Periods

- **`period_ms` is rounded up to ticks**, at least one. The hosts have no ticks: 1 to
  `0xFFFFFFFF` ms.
- **0 gives NULL or `false`, and so does a period too long for the RTOS**, checked in 64 bits:

  | RTOS | Longest period |
  |---|---|
  | FreeRTOS | `portMAX_DELAY` ticks: `0xFFFF` with a 16-bit tick (65.5 s at 1 kHz), about 49.7 days with a 32-bit tick at 1 kHz, any `period_ms` with a 64-bit tick |
  | CMSIS-RTOS2 | `UINT32_MAX` ticks; on Zephyr's layer with `CONFIG_TIMEOUT_64BIT=n`, `INT32_MAX / 2` ticks |
  | ThreadX | a `ULONG`'s maximum in ticks: any `period_ms` with a 32-bit `ULONG` at 1 kHz or slower |
  | Zephyr | any `period_ms` with 64-bit timeouts (the default); with `CONFIG_TIMEOUT_64BIT=n`, `INT32_MAX / 2` ticks (about 29.8 hours at 10 kHz) |
  | POSIX threads, Win32 | `0xFFFFFFFF` ms |

- **Missed periods:** when the timer task, the tick or the host thread runs late, FreeRTOS,
  CMSIS-FreeRTOS, RTX, Zephyr (with 64-bit timeouts) and the hosts run every due call, back to
  back, to catch up; ThreadX doesn't catch up, and the later calls shift. The portable rule: a
  periodic callback may run late, back to back, or less often than the period says. To keep
  time, read `time_ms()` in it ([TIME.md](TIME.md)).

## Ending a timer

`_delete_static` and `_delete_heap` stop the timer and end it. **Once a delete has started,
`start`, `stop` and `set_period` return `false`** (and `is_active` `false`): only a delete may
follow, on the RTOSes where one can return `false`. After a delete has returned `true`, nothing
on that timer returns `true` again; after `_delete_heap` its memory is gone. Keep `arg` alive
until no call can run any more.

- **FreeRTOS:** the delete queues commands to the timer task and **returns `false` ("call again
  later") until the timer task has let go of the timer**; then `true`, no call runs any more, and
  the storage may be used again. A task less urgent than the timer task gets `true` at once
  (each command runs the timer task); a more urgent task, or one on another core, gets `false`
  until the timer task has run, and must block between retries.
- **CMSIS-RTOS2:** on RTX, every call already queued (one per expiry, possibly several) may still
  run after the delete, so `arg` must outlive them. On CMSIS-FreeRTOS, don't delete until the
  timer task has taken the stop, and don't use the storage again until it has taken the delete
  (the layer frees its callback record at once while the queued command still uses the
  storage); built with `heap_1`, the deletes always return `false`. On Zephyr's layer from
  Zephyr 4.5.1 the delete waits for a call running on another CPU.
- **ThreadX:** the delete is safe when its caller isn't more urgent than the timer thread (the
  same or a larger priority number than `TX_TIMER_THREAD_PRIORITY`), and always with
  `TX_TIMER_PROCESS_IN_ISR` on one core. A more urgent caller can delete while a call is in
  flight, which then reads the deleted record. In `tx_application_define()`, an interrupt or a
  callback ThreadX refuses the delete (`false`); the timer is stopped all the same, and only a
  delete from a thread may follow.
- **Zephyr:** from Zephyr 4.5.1 the delete waits for a call running on another CPU
  (`k_timer_cleanup()`); before, it only stops the timer, which is enough on one CPU (on SMP the
  timers then aren't declared). After `true` no call runs any more.
- **POSIX threads and Win32:** `stop` and the delete **wait for a call in flight**, and the
  delete then ends the timer's thread. So never call them while holding a lock the callback
  takes: that deadlocks. A delete returns `false` from the timer's own callback, and while
  another thread waits in `stop`.

## Example

A periodic timer that wakes a polling task at least every 100 ms, on FreeRTOS. The wake is the
callback and the task's handle its argument:

```c
static rtosal_freertos_timer_t s_tick_storage;
static rtosal_freertos_timer_t *s_tick;                  /* NULL when not running */

static void poll_task(void *arg)
{
  TaskHandle_t self = rtosal_freertos_wake_self();       /* this task */

  (void)arg;
  if (self != NULL)
  {
    s_tick = rtosal_freertos_timer_create_static(&s_tick_storage, rtosal_freertos_wake, self,
                                                 100U, true);
    if ((s_tick != NULL) && rtosal_freertos_timer_start(s_tick))
    {
      for (;;)
      {
        (void)rtosal_freertos_wait(lib_poll());          /* woken at least every 100 ms */
        /* ... the task's periodic work ... */
      }
    }
  }
}
```

To end it, from the same task: `false` means "call again later", from the next pass of the
loop:

```c
if ((s_tick != NULL) && rtosal_freertos_timer_delete_static(s_tick))
{
  s_tick = NULL;
}
```

## Per RTOS

- **FreeRTOS:** a FreeRTOS timer inside OpenRTOSAL's record (`xTimerCreateStatic()`; a heap timer
  is the same in one `pvPortMalloc()`). The timers need `configUSE_TIMERS 1`,
  `INCLUDE_xTimerPendFunctionCall 1` and kernel V10.4.4 or later, and aren't declared under the
  MPU wrappers; the static ones also need `configSUPPORT_STATIC_ALLOCATION 1`, the heap ones both
  allocation switches.
- **CMSIS-RTOS2:** `osTimerNew()` and the other `osTimer` calls, with `fn` and `arg` passed
  straight to the layer. A layer without timers (CMSIS-FreeRTOS without `configUSE_OS2_TIMER`)
  defines `RTOSAL_CMSIS_NO_TIMERS` for every file. Static timers need RTX
  (`RTOSAL_CMSIS_RTX`), Zephyr's layer or a build-wide `RTOSAL_CMSIS_TIMER_CB_SIZE`
  ([CREATING_OBJECTS.md](CREATING_OBJECTS.md#settings-per-rtos)). The heap record comes from
  `malloc()`. On Zephyr's layer with `CONFIG_SMP`, timers need Zephyr 4.5.1 or later.
- **ThreadX:** a `TX_TIMER` in the record. Not declared under `TX_NO_TIMER`
  ([TIME.md](TIME.md#threadx-without-a-timer-tx_no_timer)).
- **Zephyr:** a `k_timer` in the record. The timers need `CONFIG_SYS_CLOCK_EXISTS`, and on SMP
  Zephyr 4.5.1 or later; the heap ones also need Zephyr's heap (`RTOSAL_ZEPHYR_HAS_HEAP`).
- **POSIX threads and Win32:** OpenRTOSAL's own: each timer has a thread of its own, from its
  create to its delete, which waits on a condition variable until the next call is due (on the
  monotonic clock, or Win32's performance counter). So each timer costs a thread, and a create
  gives NULL when the thread can't be made.
