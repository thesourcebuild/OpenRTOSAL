# Event flags and thread flags

An event-flags group holds a set of bits. Any task, and on the RTOSes an interrupt, sets bits
in it; a task waits until any of some bits are set, or all of them, and can clear the bits it
waited for as it wakes. Thread flags are the same kind of bits sent to one thread: each thread
OpenRTOSAL created has its own, anyone may set them, and only the thread itself waits for them.
Back to the [README](README.md).

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`; `e` is the group a
create helper returned.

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
| `rtosal_<rtos>_event_flags_wait(e, bits, mode, ms, got)` | waits up to `ms` until any or all of `bits` are set (`mode`, [below](#waiting-the-modes)) | `true` if that happened in time, with `*got` = the group's bits `& bits` then; `false` on a timeout, for NULL, `bits` 0 or outside the usable bits, or a bad `mode`, with `*got` = 0 |

`bits`, `mode`, `ms` and the returns are `uint32_t`; `got` may be NULL. Two arguments differ
from this table:

- **CMSIS-RTOS2's `_create_static` takes a control block and its size:**
  `rtosal_cmsis_event_flags_create_static(cb_mem, cb_size)` (the size is in
  [CREATING_OBJECTS.md](CREATING_OBJECTS.md#settings-per-rtos)).
- **ThreadX's `_create_heap` takes the byte pool:** `rtosal_threadx_event_flags_create_heap(pool)`.

| RTOS | Handle (`e`) | `storage` for `_create_static` |
|---|---|---|
| FreeRTOS | `EventGroupHandle_t` | `rtosal_freertos_event_flags_t` (`StaticEventGroup_t`) |
| CMSIS-RTOS2 | `osEventFlagsId_t` | `cb_mem` of `cb_size` bytes |
| ThreadX | `rtosal_threadx_event_flags_t *` | `rtosal_threadx_event_flags_t` (`TX_EVENT_FLAGS_GROUP`) |
| Zephyr | `rtosal_zephyr_event_flags_t *` | `rtosal_zephyr_event_flags_t` (`struct k_event`) |
| POSIX threads | `rtosal_pthread_event_flags_t *` | `rtosal_pthread_event_flags_t` (OpenRTOSAL's own) |
| Win32 | `rtosal_win32_event_flags_t *` | `rtosal_win32_event_flags_t` (OpenRTOSAL's own) |

On FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr a group made with the RTOS's own call works with
these functions too; on POSIX threads and Win32 it must come from the helpers
([CREATING_OBJECTS.md](CREATING_OBJECTS.md#what-must-come-from-the-helpers)).

Not every adapter has every function. The macros `RTOSAL_<RTOS>_HAS_EVENT_FLAGS` (set, clear,
get, wait), `..._EVENT_FLAGS_STATIC`, `..._EVENT_FLAGS_HEAP` and `..._EVENT_FLAGS_FROM_ISR` are 1
where their functions exist ([Per RTOS](#per-rtos)); a function that doesn't exist isn't
declared.

## Waiting: the modes

`mode` is one of these, in `rtosal.h`, optionally ORed with `RTOSAL_FLAGS_CLEAR`:

- **`RTOSAL_FLAGS_ANY` (0):** wait until any of `bits` is set. `*got` tells which of them were.
- **`RTOSAL_FLAGS_ALL` (1):** wait until all of `bits` are set. `*got` is then `bits`.
- **`RTOSAL_FLAGS_CLEAR` (2):** when the wait succeeds, clear the bits waited for (`bits`), in
  the same step as the check, so no bit set in between is lost. Other bits stay as they are.

Any other bit in `mode` gives `false`. `ms` follows the rules of every call that waits
([TIME.md](TIME.md#timeouts)).

- **Without `RTOSAL_FLAGS_CLEAR` the bits stay set:** a second wait for them returns `true` at
  once. Clear them with `event_flags_clear`, or wait with `RTOSAL_FLAGS_CLEAR`.
- **A wait that fails clears nothing:** a timeout, or an `RTOSAL_NO_WAIT` poll with
  `RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR` that finds only half the bits, leaves them set.
- **`*got` is `value & bits`** at the moment the condition held, before the clear; bits outside
  `bits` never show in it.

## The usable bits

Each adapter has a mask of the bits a group can hold, `RTOSAL_<RTOS>_EVENT_FLAGS_BITS`. `set`,
`clear` and `wait` return `false` for `bits` outside it, checked before the RTOS sees them.

| RTOS | `RTOSAL_<RTOS>_EVENT_FLAGS_BITS` |
|---|---|
| FreeRTOS | `0x00FFFFFF` with a 32-bit tick (ESP-IDF and most ports); `0x000000FF` with a 16-bit tick; `0xFFFFFFFF` with a 64-bit tick. FreeRTOS keeps an event group's top 8 bits for itself and asserts on them. |
| CMSIS-RTOS2 | `0x7FFFFFFF` on RTX and Zephyr's layer, `0x00FFFFFF` elsewhere (CMSIS-FreeRTOS holds 24 bits); a build-wide definition of `RTOSAL_CMSIS_EVENT_FLAGS_BITS` sets it for another layer |
| ThreadX, Zephyr, POSIX threads, Win32 | `0xFFFFFFFF`: all 32 |

Bits 0 to 23 work everywhere but FreeRTOS with a 16-bit tick (bits 0 to 7).

## Several waiters with RTOSAL_FLAGS_CLEAR

Without `RTOSAL_FLAGS_CLEAR`, a set wakes every waiter it satisfies, on every RTOS. With it,
when several threads wait for the same bits, the RTOSes differ:

| RTOS | One set of the bits |
|---|---|
| FreeRTOS, CMSIS-FreeRTOS, ThreadX, Zephyr, Zephyr's CMSIS layer | releases every waiter it satisfies, then clears the bits |
| RTX, POSIX threads, Win32 | releases the first waiter, which clears the bits as it takes them; the others wait on |

Portable code doesn't rely on either: with `RTOSAL_FLAGS_CLEAR`, let one thread wait for each
bit; for several waiters, wait without it and clear the bits yourself.

## From an interrupt

`event_flags_set_from_isr` exists on FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr (POSIX threads
and Win32 have no interrupts).

- **Deferred on FreeRTOS and CMSIS-FreeRTOS:** the set is queued to the timer task
  (`xEventGroupSetBitsFromISR()`, through `xTimerPendFunctionCallFromISR()`), so the bits appear
  when the timer task runs, not when the call returns. `true` means queued; `false` also when
  the timer task's queue is full. It needs the timer task: on FreeRTOS `configUSE_TIMERS 1` and
  `INCLUDE_xTimerPendFunctionCall 1`, without which it isn't declared; on CMSIS-FreeRTOS also
  `configUSE_OS2_EVENTFLAGS_FROM_ISR 1`, without which it returns `false`.
- **At once on RTX, ThreadX, Zephyr and Zephyr's CMSIS layer.**
- On ThreadX and Zephyr, `event_flags_set`, `event_flags_clear` and `event_flags_get` may also
  run in an interrupt (and in a ThreadX timer callback). Elsewhere everything but
  `event_flags_set_from_isr` is for tasks, and `event_flags_wait` is for tasks everywhere.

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

## Ending a group

End a group only when no task waits on it, with its own pair: `_delete_static` for
`_create_static`, `_delete_heap` for `_create_heap`.

- **ThreadX, POSIX threads and Win32** return `false` while a thread waits on the group, and
  end nothing. ThreadX also refuses a delete in `tx_application_define()`, in an interrupt and in
  a timer callback.
- **FreeRTOS, CMSIS-RTOS2 and Zephyr** can't tell, and end the group anyway: deleting a group a
  task waits on is your error there. Zephyr's `_delete_static` has nothing to end and returns
  `true`. CMSIS-FreeRTOS built with `heap_1` can't delete a group: both deletes return `false`.

## Per RTOS

- **FreeRTOS:** event groups. `RTOSAL_FREERTOS_HAS_EVENT_FLAGS` is 1 unless the build sets
  `configUSE_EVENT_GROUPS 0`; a build without `event_groups.c` must set it. The static helpers
  also need `configSUPPORT_STATIC_ALLOCATION 1`, the heap ones
  `configSUPPORT_DYNAMIC_ALLOCATION 1`; `event_flags_set_from_isr` also needs the timer task (above)
  and isn't declared under the MPU wrappers. Forever waits wait again on `portMAX_DELAY`.
- **CMSIS-RTOS2:** `osEventFlagsNew()` and the other `osEventFlags` calls. A build whose layer
  has no event flags (CMSIS-FreeRTOS without `event_groups.c`) defines
  `RTOSAL_CMSIS_NO_EVENT_FLAGS` for every file; then none of these functions is declared. On
  Zephyr's layer heap groups come from a pool of `CONFIG_CMSIS_V2_EVT_FLAGS_MAX_COUNT` (5 by
  default).
- **ThreadX:** a `TX_EVENT_FLAGS_GROUP`; the wait is `tx_event_flags_get()`, whose clear is
  part of the same call. Always declared.
- **Zephyr:** a `k_event`. The functions need `CONFIG_EVENTS=y` and Zephyr 4.3 or later (the
  clearing wait is `k_event_wait_safe()`, new in 4.3); the heap helpers also need Zephyr's heap
  (`RTOSAL_ZEPHYR_HAS_HEAP`). `RTOSAL_WAIT_FOREVER` is `K_FOREVER`.
- **POSIX threads and Win32:** OpenRTOSAL's own group (the bits under a lock, with a condition
  variable that a set wakes every waiter on). It must come from the helpers.

More in [docs/freertos.md](docs/freertos.md#event-flags),
[docs/cmsis.md](docs/cmsis.md#event-flags), [docs/threadx.md](docs/threadx.md#event-flags),
[docs/zephyr.md](docs/zephyr.md#event-flags), [docs/posix.md](docs/posix.md#event-flags) and
[docs/win32.md](docs/win32.md#event-flags).

## Thread flags

Thread flags are bits that belong to one thread. Any thread (and on the RTOSes an interrupt)
sets them with the thread's handle; the thread itself waits for them, clears them and reads
them. They save a group per thread when the signals all go to one receiver.

`t` is a thread from `rtosal_<rtos>_thread_create_static()` or `_create_heap()`
([THREADS.md](THREADS.md)).

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_thread_flags_set(t, bits)` | ORs `bits` into thread `t`'s flags, waking its wait if that now holds | `true` when done; `false` for NULL, `bits` 0 or outside the usable bits |
| `rtosal_<rtos>_thread_flags_set_from_isr(t, bits)` | the same from an interrupt (not on the hosts) | as `thread_flags_set`; on CMSIS-RTOS2 also `false` while `t` is still being created |
| `rtosal_<rtos>_thread_flags_wait(bits, mode, ms, got)` | the **calling** thread waits up to `ms` for any or all of its `bits` | as `event_flags_wait`; also `false` in a thread OpenRTOSAL didn't create |
| `rtosal_<rtos>_thread_flags_clear(bits)` | clears the calling thread's `bits` | `true` when done; `false` for `bits` 0 or outside the usable bits, or in a thread OpenRTOSAL didn't create |
| `rtosal_<rtos>_thread_flags_get()` | reads the calling thread's flags | the flags; 0 in a thread OpenRTOSAL didn't create |

`mode`, `*got` and the timeout work as for event flags ([above](#waiting-the-modes)), and so do
the two rules: without `RTOSAL_FLAGS_CLEAR` the bits stay set, so a second wait returns at once;
a wait that fails clears nothing. Only the thread clears its own flags, so nothing set by
others is lost between its check and its clear.

### Only threads OpenRTOSAL created

Thread flags live in OpenRTOSAL's thread records, or in the RTOS's per-thread state of those
threads. So:

- **`thread_flags_wait`, `_clear` and `_get` act on the calling thread**, and return `false`
  (or 0) in any thread OpenRTOSAL didn't create: one made with the RTOS's own call, `main()` on
  the hosts and on Zephyr, a timer's thread or callback, and `tx_application_define()`.
- **Never call them from an interrupt.** Zephyr returns `false` or 0 there; on ThreadX they
  would act on the interrupted thread's flags.
- **They find the calling thread with `thread_self()`**
  ([THREADS.md](THREADS.md#the-calling-thread-thread_self)). On FreeRTOS and CMSIS-RTOS2 that
  costs a critical section (on CMSIS `osKernelLock()`) and a walk of the list of live threads
  per call. On Zephyr they need `CONFIG_THREAD_CUSTOM_DATA`
  (`RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_SELF`).
- **`thread_flags_set` takes the handle** and needs no calling thread: it works from any
  thread, and `thread_flags_set_from_isr` from an interrupt. On POSIX threads, Win32 and Zephyr
  a set still works on a thread that has ended but isn't deleted yet. Never set the flags of a
  deleted thread.

### The usable thread-flag bits

| RTOS | `RTOSAL_<RTOS>_THREAD_FLAGS_BITS` |
|---|---|
| FreeRTOS | `0xFFFFFFFF` (a task notification's 32 bits) |
| CMSIS-RTOS2 | `0x7FFFFFFF & ~RTOSAL_CMSIS_WAKE_FLAG`: bits 0 to 30 but the wake's (`0x7FFFFFFE` by default) |
| ThreadX, Zephyr, POSIX threads, Win32 | `0xFFFFFFFF` |

### Thread flags per RTOS

- **FreeRTOS:** a task notification, `RTOSAL_FREERTOS_FLAGS_INDEX`, separate from the wake's
  (`RTOSAL_FREERTOS_NOTIFY_INDEX`): the wake doesn't change the flags, and a set doesn't wake
  `rtosal_freertos_wait()`. The index is `RTOSAL_FREERTOS_NOTIFY_INDEX + 1` (1 by default) unless
  the build defines it, so thread flags need `configTASK_NOTIFICATION_ARRAY_ENTRIES` of 2 or more.
  With the default index outside the array, thread flags aren't declared; an index the build
  defines outside the array, or equal to the wake's, is an `#error`. **ESP-IDF's array has 1
  entry by default:** set `CONFIG_FREERTOS_TASK_NOTIFICATION_ARRAY_ENTRIES` to 2 or more for
  thread flags. Don't use that notification of an OpenRTOSAL thread for anything else. Thread
  flags exist where OpenRTOSAL's threads do (`RTOSAL_FREERTOS_HAS_THREAD`).
- **CMSIS-RTOS2:** the layer's thread flags (`osThreadFlagsSet()` and the others). The wake
  shares them: **`RTOSAL_CMSIS_WAKE_FLAG` is reserved** for it (0x1 by default; a single bit
  below bit 31, or the build stops with an `#error`). A set of it returns `false`, since it would
  wake `rtosal_cmsis_wait()` for nothing, and `get` and `*got` never show it. Bit 31 is never a
  flag on any layer. Thread flags go with the threads (`RTOSAL_CMSIS_NO_THREADS` drops both), and
  on Zephyr's layer they need Zephyr 4.2 or later.
- **ThreadX:** a `TX_EVENT_FLAGS_GROUP` in each thread's record, created before the thread
  first runs, so flags set in `tx_application_define()` right after the create are seen.
  `thread_flags_set` and `_set_from_isr` may run in threads, interrupts, timer callbacks and
  `tx_application_define()`.
- **Zephyr:** a `k_event` in each thread's record. The functions need `CONFIG_EVENTS=y` and
  Zephyr 4.3 or later; `wait`, `clear` and `get` also need `CONFIG_THREAD_CUSTOM_DATA`.
  `set` and `set_from_isr` may run in an interrupt.
- **POSIX threads and Win32:** the flags in the thread's record, under a lock with a condition
  variable.

On ThreadX, Zephyr and the hosts the flags make the thread record larger
([THREADS.md](THREADS.md#records-stacks-and-memory)).

### A thread-flags example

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
