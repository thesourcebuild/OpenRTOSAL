# Software timers

A software timer calls a function of yours, its **callback**, when a set time has passed.

There are two kinds, and they use the same functions:

- A **one-shot** timer calls the callback once, a period after you start it.
- A **periodic** timer calls it every period, until you stop it.

A new timer is stopped. You start it, stop it, change its period and delete it. The
[README](README.md) lists the other topics.

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`. `t` is the timer you
got from a create helper.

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

`period_ms` is `uint32_t`, and `periodic` is `bool`. One adapter takes different arguments:

- ThreadX: `rtosal_threadx_timer_create_heap(pool, fn, arg, period_ms, periodic)`. The first
  argument is the byte pool.

The callback has the same type on every RTOS, `rtosal_timer_fn_t` in `rtosal.h`. It has the
shape of a wake hook:

```c
typedef void (*rtosal_timer_fn_t)(void *arg);
```

Timers need some settings on most RTOSes. The macros `RTOSAL_<RTOS>_HAS_TIMER`,
`RTOSAL_<RTOS>_HAS_TIMER_STATIC` and `RTOSAL_<RTOS>_HAS_TIMER_HEAP` are 1 where the functions
exist. A function that doesn't exist isn't declared. Each `docs/<rtos>.md` page lists what
its timers need.

## Example

A periodic timer that wakes a polling task at least every 100 ms, on FreeRTOS. The wake is the
callback, and the task's handle is its argument:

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

To end it, call the delete from the same task. On FreeRTOS, `false` means "call again later".
So try again on the next pass of the loop:

```c
if ((s_tick != NULL) && rtosal_freertos_timer_delete_static(s_tick))
{
  s_tick = NULL;
}
```

## Handles and memory

| RTOS | Handle (`t`) | `storage` for `_create_static` |
|---|---|---|
| FreeRTOS | `rtosal_freertos_timer_t *` | `rtosal_freertos_timer_t` |
| CMSIS-RTOS2 | `rtosal_cmsis_timer_t *` | `rtosal_cmsis_timer_storage_t` (the record and the layer's control block) |
| ThreadX | `rtosal_threadx_timer_t *` | `rtosal_threadx_timer_t` |
| Zephyr | `rtosal_zephyr_timer_t *` | `rtosal_zephyr_timer_t` |
| POSIX threads | `rtosal_pthread_timer_t *` | `rtosal_pthread_timer_t` |
| Win32 | `rtosal_win32_timer_t *` | `rtosal_win32_timer_t` |

Each handle is a record of OpenRTOSAL's. It holds the callback, its argument, the period and
the state. So on every RTOS, a timer must come from the helpers.

## Where the callback runs

This differs most between the RTOSes:

| RTOS | The callback runs in |
|---|---|
| FreeRTOS, CMSIS-FreeRTOS | the timer task (FreeRTOS's daemon task) |
| RTX | RTX's timer thread |
| ThreadX | ThreadX's timer thread; with `TX_TIMER_PROCESS_IN_ISR`, the timer interrupt |
| Zephyr, Zephyr's CMSIS layer | an interrupt (the system clock's) |
| POSIX threads, Win32 | a thread of the timer's own |

The calls of one timer never overlap. On POSIX threads and Win32 each timer has its own thread,
so the callbacks of two timers can run at the same time. Protect the data they share.

## What the callback may call

- A callback must never wait. A wait holds up every other timer behind it.
- On Zephyr, on Zephyr's CMSIS layer, and on ThreadX with `TX_TIMER_PROCESS_IN_ISR`, the
  callback runs in an interrupt. There it may call only functions that are safe in an
  interrupt.
- On FreeRTOS, never call a `_from_isr` function from a callback.
- Never call a timer function from a callback, on its own timer or on another.
- In a callback, `thread_self()` is NULL and the thread-flag waits return `false`. No callback
  runs in an OpenRTOSAL thread.

A wake is always a safe callback. Pass `rtosal_<rtos>_wake`, or the queue wake
([QUEUES.md](QUEUES.md#the-queue-wake)), as `fn`, and its object as `arg`. Then do the work in
the task it wakes.

## Start, stop, set_period and is_active

These work the same on every RTOS:

- `start` always restarts. On a running timer too, the next call comes `period_ms` after the
  start.
- `stop` stops the timer. Stopping a stopped timer returns `true`.
- `set_period` restarts only a running timer. A stopped timer keeps the new period for its next
  `start`. So does a one-shot that has already run.
- A one-shot that has run reads as stopped.
- `is_active` can be a little out of date on the RTOSes. Use it as a hint, never to
  synchronise. It is exact on POSIX threads and Win32.

Watch out for these:

- **A call can still come after `stop` returns.** On FreeRTOS, CMSIS-RTOS2 and ThreadX, and on
  Zephyr with more than one CPU, a call that was already due may still run. Your callback must
  cope with a late call, or check a flag of your own.
- A `set_period` at the moment a one-shot fires can let both the old call and the new one run.
- On FreeRTOS and CMSIS-FreeRTOS, `start`, `stop` and `set_period` send a command to the timer
  task. They return `false` when its queue is full. Then call again. If your task is more
  urgent than the timer task, block between tries, or the timer task never runs.

## Where to call the timer functions

Call the timer functions from threads (tasks) only. Never call them from an interrupt or from a
timer callback.

On CMSIS-RTOS2 and ThreadX you may also create timers in start-up code. On ThreadX, `start`
works there too, and the timer runs once the scheduler does.

Make the calls on one timer from one thread, or under a lock of your own. If two of them
overlap, a start can be lost. Calls on different timers may overlap freely.

## Periods

`period_ms` is rounded up to whole ticks, at least one. The hosts have no ticks: there a period
is 1 to `0xFFFFFFFF` ms. A period of 0 gives NULL or `false`, and so does a period too long for
the RTOS. Each `docs/<rtos>.md` page has its longest period.

A periodic callback may run late, several times back to back, or less often than the period
says. That happens when the timer task, the tick or the host thread runs late. To keep time,
read `time_ms()` in the callback ([TIME.md](TIME.md)).

## Ending a timer

`_delete_static` and `_delete_heap` stop the timer and end it. Use the delete that matches the
create.

- Once a delete has started, `start`, `stop`, `set_period` and `is_active` return `false`. Only
  a delete may follow.
- After a delete returns `true`, nothing on that timer returns `true` again. After
  `_delete_heap`, its memory is gone.
- Keep `arg` alive until no call can run any more.

Some RTOSes need care:

- FreeRTOS: a delete may return `false`. That means "call again later", because the timer task
  hasn't let go of the timer yet. Call the delete again, for example on the next pass of your
  loop. If your task is more urgent than the timer task, block between tries.
- CMSIS-RTOS2: on RTX, calls already queued can still run after the delete. On CMSIS-FreeRTOS
  the timer task may still use the storage for a while.
- ThreadX: don't delete a timer from a thread more urgent than the timer thread. Its callback
  may still run after the delete.
- POSIX threads and Win32: `stop` and the delete wait for a call that is running. Never call
  them while you hold a lock that the callback takes: that deadlocks.

## Per RTOS

How each RTOS does timers, with its settings, limits and special cases:

- FreeRTOS: [docs/freertos.md](docs/freertos.md#timers)
- CMSIS-RTOS2: [docs/cmsis.md](docs/cmsis.md#timers)
- ThreadX: [docs/threadx.md](docs/threadx.md#timers)
- Zephyr: [docs/zephyr.md](docs/zephyr.md#timers)
- POSIX threads: [docs/posix.md](docs/posix.md#timers)
- Win32: [docs/win32.md](docs/win32.md#timers)
