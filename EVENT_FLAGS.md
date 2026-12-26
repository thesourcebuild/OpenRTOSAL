# Event flags and thread flags

An event-flags group is a set of bits that tasks share. You set bits in it, and a task waits
for them.

- Any task can set bits. On FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr, an interrupt can too.
- A task waits until any of some bits are set, or until all of them are.
- The task can clear the bits it waited for as it wakes.

Thread flags are the same kind of bits, but they belong to one thread. See
[Thread flags](#thread-flags) below.

The [README](README.md) lists the other topics.

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`. `e` is the group
you got from a create helper.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_event_flags_create_static(storage)` | a group in your memory, every bit clear | the group, or NULL |
| `rtosal_<rtos>_event_flags_create_heap()` | the same, in memory the helper allocates | the group, or NULL |
| `rtosal_<rtos>_event_flags_delete_static(e)` | ends a group made by `_create_static` | `true` when done ([below](#ending-a-group)) |
| `rtosal_<rtos>_event_flags_delete_heap(e)` | ends a group made by `_create_heap`, then frees its memory | `true` when done |
| `rtosal_<rtos>_event_flags_set(e, bits)` | ORs `bits` in, waking the waits they satisfy | `true` when done; `false` for NULL, `bits` 0 or `bits` outside the usable bits |
| `rtosal_<rtos>_event_flags_set_from_isr(e, bits)` | the same from an interrupt (not on the hosts) | `true` when done or, on FreeRTOS and CMSIS-FreeRTOS, queued ([below](#from-an-interrupt)) |
| `rtosal_<rtos>_event_flags_clear(e, bits)` | clears `bits` | `true` when done; `false` as for `set` |
| `rtosal_<rtos>_event_flags_get(e)` | reads the bits | the bits set now; 0 for NULL |
| `rtosal_<rtos>_event_flags_wait(e, bits, mode, ms, got)` | waits up to `ms` until any or all of `bits` are set (`mode`, [below](#wait-modes)) | `true` if that happened in time, with `*got` = the group's bits `& bits` then; `false` on a timeout, for NULL, `bits` 0 or outside the usable bits, or a bad `mode`, with `*got` = 0 |

`bits`, `mode`, `ms` and the returns are `uint32_t`. `got` may be NULL.

Two adapters take different arguments:

- CMSIS-RTOS2: `rtosal_cmsis_event_flags_create_static(cb_mem, cb_size)`. The sizes are in
  [CREATING_OBJECTS.md](CREATING_OBJECTS.md#settings-per-rtos).
- ThreadX: `rtosal_threadx_event_flags_create_heap(pool)`. The argument is the byte pool.

`event_flags_set_from_isr` exists only on FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr. POSIX
threads and Win32 have no interrupts. On FreeRTOS, CMSIS-RTOS2 and Zephyr, which event-flag
functions exist depends on your configuration. The macro `RTOSAL_<RTOS>_HAS_EVENT_FLAGS` is 1
when they do. Each `docs/<rtos>.md` page lists the other macros and what they need.

## Wait modes

`mode` says what to wait for. Use one of these, from `rtosal.h`:

- `RTOSAL_FLAGS_ANY` (0) waits until any of `bits` is set. `*got` tells you which ones.
- `RTOSAL_FLAGS_ALL` (1) waits until all of `bits` are set. `*got` is then `bits`.

You may add `RTOSAL_FLAGS_CLEAR` (2) with `|`. Then a wait that succeeds also clears the bits
it waited for. The check and the clear happen in one step, so a bit set in between is never
lost. Other bits stay as they are. Any other bit in `mode` makes the wait return `false`.

Three rules hold on every RTOS:

- Without `RTOSAL_FLAGS_CLEAR`, the bits stay set. A second wait for them returns `true` at
  once. Clear them with `event_flags_clear`, or wait with `RTOSAL_FLAGS_CLEAR`.
- A wait that fails clears nothing. For example, an `RTOSAL_NO_WAIT` poll with
  `RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR` that finds only half the bits leaves them set.
- `*got` shows the group's bits at the moment the wait succeeded, before the clear. It shows
  only bits from `bits`.

## Timeouts

`ms` follows the rules of every call that waits. `RTOSAL_NO_WAIT` (0) checks once and doesn't
wait. `RTOSAL_WAIT_FOREVER` waits until the bits are set. Any other value waits up to that many
milliseconds, rounded up to whole ticks. [TIME.md](TIME.md#timeouts) has the details.

## Several waiters

Without `RTOSAL_FLAGS_CLEAR`, a set wakes every waiter that it satisfies, on every RTOS.

With `RTOSAL_FLAGS_CLEAR`, when several threads wait for the same bits, the RTOSes differ. Some
let every waiter through and then clear the bits. Others let only the first one through. So
with `RTOSAL_FLAGS_CLEAR`, let only one thread wait for each bit. If several threads must wait
for the same bits, wait without it, and clear the bits yourself.

## Example

An interrupt reports received data, a task waits for that or for the end of a transmission:

```c
#define EV_RX 0x01U
#define EV_TX 0x02U

static rtosal_zephyr_event_flags_t s_ev_storage;
static rtosal_zephyr_event_flags_t *s_ev;            /* NULL if creating failed */

void uart_isr(void)
{
  (void)rtosal_zephyr_event_flags_set_from_isr(s_ev, EV_RX);
}

/* at start-up: */
s_ev = rtosal_zephyr_event_flags_create_static(&s_ev_storage);

/* in the task: */
uint32_t got;

if (rtosal_zephyr_event_flags_wait(s_ev, EV_RX | EV_TX, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                   100U, &got))      /* waits up to 100 ms */
{
  if ((got & EV_RX) != 0U)
  {
    /* read the data */
  }
  if ((got & EV_TX) != 0U)
  {
    /* send the next frame */
  }
}
```

## Handles and memory

| RTOS | Handle (`e`) | `storage` for `_create_static` |
|---|---|---|
| FreeRTOS | `EventGroupHandle_t` | `rtosal_freertos_event_flags_t` (`StaticEventGroup_t`) |
| CMSIS-RTOS2 | `osEventFlagsId_t` | `cb_mem` of `cb_size` bytes |
| ThreadX | `rtosal_threadx_event_flags_t *` | `rtosal_threadx_event_flags_t` (`TX_EVENT_FLAGS_GROUP`) |
| Zephyr | `rtosal_zephyr_event_flags_t *` | `rtosal_zephyr_event_flags_t` (`struct k_event`) |
| POSIX threads | `rtosal_pthread_event_flags_t *` | `rtosal_pthread_event_flags_t` (OpenRTOSAL's own) |
| Win32 | `rtosal_win32_event_flags_t *` | `rtosal_win32_event_flags_t` (OpenRTOSAL's own) |

On FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr, a group made with the RTOS's own call also works
with these functions. On POSIX threads and Win32, a group must come from a create helper
([CREATING_OBJECTS.md](CREATING_OBJECTS.md#what-must-come-from-the-helpers)).

## The usable bits

A group can't always hold all 32 bits. `RTOSAL_<RTOS>_EVENT_FLAGS_BITS` is the mask of the bits
it can hold. `set`, `clear` and `wait` return `false` for any bit outside it.

| RTOS | Usable bits | `RTOSAL_<RTOS>_EVENT_FLAGS_BITS` |
|---|---|---|
| FreeRTOS with a 32-bit tick (most ports) | 24 | `0x00FFFFFF` |
| FreeRTOS with a 16-bit tick | 8 | `0x000000FF` |
| FreeRTOS with a 64-bit tick | 32 | `0xFFFFFFFF` |
| CMSIS-RTOS2 on RTX or Zephyr's layer | 31 | `0x7FFFFFFF` |
| CMSIS-RTOS2 on other layers | 24 by default | `0x00FFFFFF` |
| ThreadX, Zephyr, POSIX threads, Win32 | 32 | `0xFFFFFFFF` |

Bits 0 to 23 work everywhere, except on FreeRTOS with a 16-bit tick (bits 0 to 7).

## From an interrupt

From an interrupt, use `event_flags_set_from_isr`. It exists on FreeRTOS, CMSIS-RTOS2, ThreadX
and Zephyr.

On FreeRTOS and CMSIS-FreeRTOS the set doesn't happen at once. It goes to the timer task, and
the bits appear when that task runs. So `true` means the set is queued, and `false` can also
mean that the queue is full. This needs the timer task. The settings are in
[docs/freertos.md](docs/freertos.md#event-flags) and
[docs/cmsis.md](docs/cmsis.md#event-flags). On the other RTOSes the bits are set at once.

The other event-flag calls are for tasks. On ThreadX and Zephyr, `event_flags_set`,
`event_flags_clear` and `event_flags_get` also work in an interrupt. `event_flags_wait` is for
tasks on every RTOS.

## Ending a group

Delete a group only when no task is waiting on it. Use the delete that matches the create:
`_delete_static` for `_create_static`, `_delete_heap` for `_create_heap`.

ThreadX, POSIX threads and Win32 refuse to delete a group while a thread waits on it. The
delete then returns `false`. FreeRTOS, CMSIS-RTOS2 and Zephyr can't tell, and delete the group
anyway.

## Per RTOS

How each RTOS does event flags, with its settings and special cases:

- FreeRTOS: [docs/freertos.md](docs/freertos.md#event-flags)
- CMSIS-RTOS2: [docs/cmsis.md](docs/cmsis.md#event-flags)
- ThreadX: [docs/threadx.md](docs/threadx.md#event-flags)
- Zephyr: [docs/zephyr.md](docs/zephyr.md#event-flags)
- POSIX threads: [docs/posix.md](docs/posix.md#event-flags)
- Win32: [docs/win32.md](docs/win32.md#event-flags)

## Thread flags

Thread flags are bits that belong to one thread. Each thread that OpenRTOSAL creates has its
own.

- Any thread can set them, with the thread's handle. On FreeRTOS, CMSIS-RTOS2, ThreadX and
  Zephyr, an interrupt can too.
- Only the thread itself waits for them, clears them and reads them.

Use them when all the signals go to one thread. They save you a group for each thread.

`t` is a thread from `rtosal_<rtos>_thread_create_static()` or `_create_heap()`
([THREADS.md](THREADS.md)).

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_thread_flags_set(t, bits)` | ORs `bits` into thread `t`'s flags, waking its wait if that now holds | `true` when done; `false` for NULL, `bits` 0 or outside the usable bits |
| `rtosal_<rtos>_thread_flags_set_from_isr(t, bits)` | the same from an interrupt (not on the hosts) | as `thread_flags_set`; on CMSIS-RTOS2 also `false` while `t` is still being created |
| `rtosal_<rtos>_thread_flags_wait(bits, mode, ms, got)` | the **calling** thread waits up to `ms` for any or all of its `bits` | as `event_flags_wait`; also `false` in a thread OpenRTOSAL didn't create |
| `rtosal_<rtos>_thread_flags_clear(bits)` | clears the calling thread's `bits` | `true` when done; `false` for `bits` 0 or outside the usable bits, or in a thread OpenRTOSAL didn't create |
| `rtosal_<rtos>_thread_flags_get()` | reads the calling thread's flags | the flags; 0 in a thread OpenRTOSAL didn't create |

The wait works like the event-flags wait, with the same [modes](#wait-modes), rules and
[timeouts](#timeouts). Without `RTOSAL_FLAGS_CLEAR` the bits stay set, so a second wait returns
at once. A wait that fails clears nothing. Only the thread clears its own flags, so no bit that
another thread sets is lost between the thread's check and its clear.

All 32 bits are usable (`RTOSAL_<RTOS>_THREAD_FLAGS_BITS` is `0xFFFFFFFF`), except on
CMSIS-RTOS2. There, bit 31 is never a flag, and the wake keeps one bit for itself
([below](#thread-flags-per-rtos)).

### Only threads OpenRTOSAL created

- `thread_flags_wait`, `_clear` and `_get` act on the calling thread. In any other thread they
  return `false` or 0. That includes a thread made with the RTOS's own call, `main()` on the
  hosts and on Zephyr, a timer's thread or callback, and `tx_application_define()`.
- **Never call them from an interrupt.** On ThreadX they would act on the flags of the thread
  that was interrupted.
- `thread_flags_set` takes the thread's handle, so it works from any thread.
  `thread_flags_set_from_isr` works from an interrupt.
- Never set the flags of a deleted thread.

### Example

A worker that handles data until it is told to stop:

```c
#define FLAG_DATA 0x01U
#define FLAG_STOP 0x02U

static void worker(void *arg)
{
  uint32_t got = 0U;

  (void)arg;
  while ((got & FLAG_STOP) == 0U)
  {
    if (!rtosal_pthread_thread_flags_wait(FLAG_DATA | FLAG_STOP,
                                          RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                          RTOSAL_WAIT_FOREVER, &got))
    {
      break;                                       /* not an OpenRTOSAL thread */
    }
    if ((got & FLAG_DATA) != 0U)
    {
      /* handle the data */
    }
  }
}

/* in another thread (priority 0: Linux's default policy, THREADS.md): */
rtosal_pthread_thread_t *t = rtosal_pthread_thread_create_heap(0U, worker, NULL, 0, NULL);

(void)rtosal_pthread_thread_flags_set(t, FLAG_DATA);
/* ... */
(void)rtosal_pthread_thread_flags_set(t, FLAG_STOP);
if ((t != NULL) && rtosal_pthread_thread_join(t))
{
  (void)rtosal_pthread_thread_delete_heap(t);
}
```

## Thread flags per RTOS

How each RTOS does thread flags, with its settings and limits. Each page's "What's available"
lists the macros `RTOSAL_<RTOS>_HAS_THREAD_FLAGS`, `_THREAD_FLAGS_SELF` and
`_THREAD_FLAGS_FROM_ISR`, which are 1 where the functions exist.

- FreeRTOS: [docs/freertos.md](docs/freertos.md#thread-flags). Thread flags use a task
  notification of their own, `RTOSAL_FREERTOS_FLAGS_INDEX`. Don't use it for anything else.
- CMSIS-RTOS2: [docs/cmsis.md](docs/cmsis.md#thread-flags). The wake uses one thread flag,
  `RTOSAL_CMSIS_WAKE_FLAG` (`0x1` by default). Don't use that bit: a set of it returns `false`.
- ThreadX: [docs/threadx.md](docs/threadx.md#thread-flags)
- Zephyr: [docs/zephyr.md](docs/zephyr.md#thread-flags)
- POSIX threads: [docs/posix.md](docs/posix.md#thread-flags)
- Win32: [docs/win32.md](docs/win32.md#thread-flags)
