# ThreadX

`rtosal_threadx` runs OpenRTOSAL on ThreadX (Eclipse ThreadX). The lock is a ThreadX mutex,
the wake is a semaphore with a ceiling of 1, and the adapter adds timed and recursive mutexes,
semaphores, queues, threads, time, event flags, thread flags, software timers and block
pools, each with helpers that create it in your memory or from a ThreadX byte pool. ThreadX's
own API is prefixed `tx_` and its types `TX_` ("tx" stands for ThreadX); with the helpers and
the `rtosal_threadx_*` types, your code needs no `tx_` call to create and use these objects.
This page has what is particular to ThreadX; the rules every adapter shares are in the topic
docs. Back to the [README](../README.md).

## Setup

**Build.** With CMake, link `rtosal_threadx` (alias `OpenRTOSAL::threadx`) from the target
that has ThreadX's include paths. Elsewhere, add `src/rtosal_threadx.c` and `src/` to the
build. The header includes `tx_api.h`, `<stddef.h>` and `rtosal.h`. Unless `TX_NO_TIMER` is
defined, `rtosal_threadx.c` also includes ThreadX's internal header `tx_timer.h`, which sits
beside `tx_api.h` in ThreadX's `common/inc`.

**ThreadX's settings.** The adapter reads these; compile it with the same values as ThreadX's
library (in `tx_user.h` or as definitions for the whole build):

| Setting | What it changes here |
|---|---|
| `TX_TIMER_TICKS_PER_SECOND` | Milliseconds to ticks, for every timeout, the time functions and the timer periods (100 unless defined). It must match the rate the port really ticks at. |
| `TX_NO_TIMER` | No time functions and no timers, and no finite wait ever expires ([Timeouts](#timeouts)). ThreadX requires `TX_TIMER_PROCESS_IN_ISR` with it. |
| `TX_TIMER_PROCESS_IN_ISR` | Timer callbacks run in the timer interrupt instead of ThreadX's timer thread. |
| `TX_TIMER_THREAD_PRIORITY` | The timer thread's priority: what a timer stop or delete can still race ([Timers](#timers)). |
| `TX_QUEUE_MESSAGE_MAX_SIZE` | The largest queue item, in `ULONG` words (16 unless defined). |
| `TX_MAX_PRIORITIES` | Thread priorities run from 0 to `TX_MAX_PRIORITIES - 1`. |
| `TX_DISABLE_ERROR_CHECKING` | ThreadX no longer checks the caller, the wait option, the handles or the stack size ([Error checking](#error-checking)). |
| `TX_ENABLE_CONST_NAMES` | A thread's name is passed as it is; otherwise as `(CHAR *)name`. |

`TX_NO_TIMER` is read after `tx_api.h`, so a definition in `tx_user.h` counts. OpenRTOSAL has
no settings of its own on ThreadX.

**Versions.** Tested with Eclipse ThreadX 6.5.2 on its Linux port ([Not tested
here](#not-tested-here)).

## What's available

Mutexes, recursive mutexes, semaphores, queues, the queue wake and threads are always
declared. The other features have gate macros, each defined as 0 or 1, so `#if` works under
`-Wundef`:

| Gate | 1 when |
|---|---|
| `RTOSAL_THREADX_HAS_TIME_MS` | `TX_NO_TIMER` isn't defined |
| `RTOSAL_THREADX_HAS_TIME_MS_FROM_ISR` | as `RTOSAL_THREADX_HAS_TIME_MS` |
| `RTOSAL_THREADX_HAS_TIME_MS64` | never: ThreadX's clock is a `ULONG`, which wraps |
| `RTOSAL_THREADX_HAS_TIMER` | `TX_NO_TIMER` isn't defined |
| `RTOSAL_THREADX_HAS_TIMER_STATIC`, `RTOSAL_THREADX_HAS_TIMER_HEAP` | as `RTOSAL_THREADX_HAS_TIMER` |
| `RTOSAL_THREADX_HAS_EVENT_FLAGS`, `RTOSAL_THREADX_HAS_EVENT_FLAGS_STATIC`, `RTOSAL_THREADX_HAS_EVENT_FLAGS_HEAP`, `RTOSAL_THREADX_HAS_EVENT_FLAGS_FROM_ISR` | always |
| `RTOSAL_THREADX_HAS_THREAD_FLAGS`, `RTOSAL_THREADX_HAS_THREAD_FLAGS_SELF`, `RTOSAL_THREADX_HAS_THREAD_FLAGS_FROM_ISR` | always |
| `RTOSAL_THREADX_HAS_POOL`, `RTOSAL_THREADX_HAS_POOL_STATIC`, `RTOSAL_THREADX_HAS_POOL_HEAP`, `RTOSAL_THREADX_HAS_POOL_FROM_ISR` | always |

Under `TX_NO_TIMER`, `rtosal_threadx_time_ms`, `rtosal_threadx_time_ms_from_isr`, the eight
timer functions and the type `rtosal_threadx_timer_t` aren't declared, so a call is a compile
error that names the function. Every other function is always declared: no ThreadX setting
removes one.

Usable bits: `RTOSAL_THREADX_EVENT_FLAGS_BITS` and `RTOSAL_THREADX_THREAD_FLAGS_BITS` are both
`0xFFFFFFFF`, all 32 bits.

## Where each function may be called

ThreadX runs code in four places: threads; interrupts; `tx_application_define()`, which runs
before the scheduler starts; and timer callbacks, which run in ThreadX's timer thread (with
`TX_TIMER_PROCESS_IN_ISR`, in the timer interrupt: then treat a callback as an interrupt).

| Functions | Thread | Interrupt | `tx_application_define()` | Timer callback |
|---|---|---|---|---|
| Every `_create_static` and `_create_heap` | yes | no | yes | no |
| Every `_delete_static` and `_delete_heap` | yes | no | no | no |
| `rtosal_threadx_lock`, `rtosal_threadx_recursive_lock`, `rtosal_threadx_wait` | yes | no | no | no |
| Calls with a timeout: `mutex_lock` (and its unlock), `recursive_mutex_lock`, `semaphore_take`, `queue_send`, `queue_receive`, `event_flags_wait`, `pool_alloc` | yes | no | only `RTOSAL_NO_WAIT` | only `RTOSAL_NO_WAIT` |
| Calls that never wait: the wake, the queue wake, `semaphore_give`, `queue_send_from_isr`, `event_flags_set`, `event_flags_clear`, `event_flags_get`, `thread_flags_set`, `pool_alloc_from_isr`, `pool_free`, `pool_available`, and their `_from_isr` forms | yes | yes | yes | yes |
| `time_ms` | yes | `time_ms_from_isr` | yes (0 unless `tx_time_set()` ran) | yes |
| Timer `start`, `stop`, `set_period`, `is_active` | yes | no | yes | no |
| `thread_join`, `thread_set_priority` | yes | no | `false` | no |
| `thread_self` | yes | no | NULL | no (NULL) |
| `thread_suspend`, `thread_resume` | yes | no | no | no |
| `thread_flags_wait`, `thread_flags_clear`, `thread_flags_get` | in a helper's thread | no | `false` / 0 | `false` / 0 |
| `semaphore_count`, `queue_count`, `queue_reset` | yes | no | no | no |

- **Creating is allowed anywhere but an interrupt and a timer callback; deleting only in a
  thread.**
- **In `tx_application_define()` and in a timer callback, a call with a timeout is refused
  even when it could succeed at once:** ThreadX checks the wait option before it looks at the
  object, so a `mutex_lock` of a free mutex with 10 ms gives `false` there. Pass
  `RTOSAL_NO_WAIT`.
- **The thread functions and the thread-flag calls on the caller never run in an interrupt**
  or a timer callback: there `tx_thread_identify()` gives the interrupted thread (or ThreadX's
  timer thread), so they would act on the wrong thread. In `tx_application_define()` the
  adapter checks `tx_thread_identify()` itself: join, delete and `set_priority` return `false`
  and `thread_self()` NULL there, also without ThreadX's error checking.
- **The `_from_isr` functions are the same functions as their plain forms** on ThreadX. Code
  meant for every RTOS calls the `_from_isr` form in an interrupt.

### Error checking

With ThreadX's error checking (the default), the "no" cells above for creates, deletes and
calls with a timeout are ThreadX's refusals: `TX_CALLER_ERROR` for a create or delete, and
`TX_WAIT_ERROR` for a wait; the call returns `false` or NULL and frees nothing. A build that
defines `TX_DISABLE_ERROR_CHECKING` loses those checks, and the calls are then undefined in
`tx_application_define()`, in an interrupt and in a timer callback: don't make them there.
That build also loses ThreadX's checks of handles (a deleted or never-created object), of a
second create on live storage, and of a stack below `TX_MINIMUM_STACK`.

The adapter's own checks stay in every build: a NULL handle is refused; thread join, delete
and `set_priority` refuse `tx_application_define()`; and a semaphore, queue, timer or block
pool ended by its `_delete_static` is refused afterwards (its record marks the delete), as
long as its storage exists. After a `_delete_heap`, a call on the object is a use-after-free.

## The lock, the wake and the wait

- **The lock** is `rtosal_threadx_lock(mutex, take)` on a `rtosal_threadx_mutex_t *`: it
  calls `rtosal_threadx_mutex_lock(mutex, RTOSAL_WAIT_FOREVER)` or
  `rtosal_threadx_mutex_unlock(mutex)` ([Mutexes](#mutexes)). It waits, so in
  `tx_application_define()` it is refused: a library that tries its lock when you hand it
  over needs the hand-over in a running thread.
- **The wake** puts the wake object's semaphore with a ceiling of 1
  (`tx_semaphore_ceiling_put()`), so wakes never pile up. It is allowed in a thread, an
  interrupt, a timer callback and `tx_application_define()`.
- **The wait** is `tx_semaphore_get()` on the wake object: `true` when woken; `false` for
  NULL, when the time ran out, or on a ThreadX error. Threads only.
- **The wake object** is a `TX_SEMAPHORE` with count 0. One made with `tx_semaphore_create()`
  works too, as does a mutex made with `tx_mutex_create()`.

```c
static rtosal_threadx_mutex_t s_mutex;
static rtosal_threadx_wake_t s_wake;

static void lib_thread(void *arg)                      /* the thread that waits */
{
  rtosal_threadx_wake_t *wake;

  (void)arg;
  lib_set_lock(rtosal_threadx_lock, rtosal_threadx_mutex_create_static(&s_mutex));
  wake = rtosal_threadx_wake_create_static(&s_wake);
  if (wake != NULL)                                      /* a NULL wake would make wait spin */
  {
    lib_set_wake(rtosal_threadx_wake, wake);
    for (;;)
    {
      if (rtosal_threadx_wait(wake, lib_poll()))         /* woken by the hook */
      {
        lib_wake();
      }
    }
  }
}
```

### Timeouts

The calls with a timeout (`mutex_lock`, `recursive_mutex_lock`, `semaphore_take`,
`queue_send`, `queue_receive`, `event_flags_wait`, `thread_flags_wait`, `pool_alloc`) take
milliseconds:

- `RTOSAL_NO_WAIT` (0) is `TX_NO_WAIT` and `RTOSAL_WAIT_FOREVER` is `TX_WAIT_FOREVER`.
- Any other value is rounded up to ticks with `TX_TIMER_TICKS_PER_SECOND`, at least one tick,
  and capped below `TX_WAIT_FOREVER` (at `0xFFFFFFFE` ticks).
- `rtosal_threadx_wait` keeps its own rules: every `ms` is rounded up the same way, so 0
  still sleeps one tick (a poll loop never spins) and there is no "forever". So
  `rtosal_threadx_queue_receive(q, &m, lib_poll())` returns at once when the poll returns 0,
  where `rtosal_threadx_wait(wake, lib_poll())` sleeps a tick.

**A forever wait can still end early.** ThreadX ends a wait early in two cases:
`tx_thread_wait_abort()` (`TX_WAIT_ABORTED`) and the delete of the object waited on
(`TX_DELETED`). The adapter doesn't wait again after either: the call returns `false` (NULL
for `pool_alloc`), also with `RTOSAL_WAIT_FOREVER`. A thread suspended with
`rtosal_threadx_thread_suspend` while it waits doesn't end its wait ([Threads](#threads)).

**Under `TX_NO_TIMER` no finite wait ever expires.** ThreadX then has no clock to end one, so
every call with a finite timeout waits until it succeeds, like `RTOSAL_WAIT_FOREVER`, and
`RTOSAL_NO_WAIT` still returns at once. `rtosal_threadx_wait` waits until woken whatever
`ms` is, 0 included, so a poll loop there polls only when woken: the library must wake it.

## Creating objects

`_create_static(&storage, ...)` creates the object in memory you give. `_create_heap(pool,
...)` allocates it from a ThreadX byte pool you create with `tx_byte_pool_create()`, with
`TX_NO_WAIT`: on ThreadX, "heap" means that pool. The pool is the first argument (the block
pool's heap helper calls it `byte_pool`).

| Object | Static storage | `_create_heap` takes from the byte pool |
|---|---|---|
| Mutex, recursive mutex | `rtosal_threadx_mutex_t` (`TX_MUTEX`) | the record |
| Wake object | `rtosal_threadx_wake_t` (`TX_SEMAPHORE`) | the record |
| Semaphore | `rtosal_threadx_semaphore_t` | the record |
| Queue | `rtosal_threadx_queue_t`, and a `ULONG` buffer of `RTOSAL_THREADX_QUEUE_WORDS()` words | one block: the record, then the buffer |
| Thread | `rtosal_threadx_thread_t`, and a `ULONG` stack | one block: the record, then the stack |
| Event flags | `rtosal_threadx_event_flags_t` (`TX_EVENT_FLAGS_GROUP`) | the record |
| Timer | `rtosal_threadx_timer_t` | the record |
| Block pool | `rtosal_threadx_pool_t`, and a buffer of `RTOSAL_THREADX_POOL_WORDS()` `rtosal_threadx_pool_word_t` | one block: the record, `RTOSAL_THREADX_POOL_ALIGN` spare bytes, then the blocks |

Each create gives the object, or NULL on failure. A `_heap` helper then gives its memory back,
with one exception. `rtosal_threadx_thread_create_heap` and
`rtosal_threadx_pool_create_heap` can fail after ThreadX has made an object in their block;
when ThreadX then refuses to delete what was made, they return NULL and keep the block,
because it still holds live ThreadX objects on ThreadX's lists. That happens
only in `tx_application_define()` with error checking on (deletes are refused there): for a
thread, when its done semaphore or flags group can't be created or its start fails after
`tx_thread_create()` succeeded; for a pool, when ThreadX made a different number of blocks
than asked. `_create_static` leaves the storage holding those objects in the same case.

- **End each object with its own pair:** `_delete_static` for `_create_static`,
  `_delete_heap` for `_create_heap`. `_delete_heap` gives the memory back only after ThreadX
  deleted the object; when ThreadX refuses, it returns `false` and frees nothing.
- **Create an object once:** ThreadX refuses a second create on storage that holds a live
  object (NULL), and the live object stays as it was.
- **These must come from the helpers:** the semaphore (its record holds the maximum), the
  queue (the item size), the thread (the entry), the timer (the callback) and the block pool
  (the block layout). A mutex made with `tx_mutex_create()`, a wake object made with
  `tx_semaphore_create()` and an event-flags group made with `tx_event_flags_create()` work
  too: those types are ThreadX's own.
- **Names:** the helpers name their ThreadX objects "rtosal mutex", "rtosal wake", "rtosal
  semaphore", "rtosal queue", "rtosal thread done", "rtosal thread flags", "rtosal event
  flags", "rtosal timer" and "rtosal pool", as a debugger shows them.

Shared rules: [CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

## Mutexes

- `tx_mutex_get()` and `tx_mutex_put()`, with priority inheritance (`TX_INHERIT`).
- **A ThreadX mutex is always recursive.** Its owner may lock it again (`true`, with no limit
  checked), and each lock needs its own unlock; a library that never nests its lock doesn't
  notice. So `rtosal_threadx_recursive_mutex_t` is the same type, and every `recursive_`
  function, the hook `rtosal_threadx_recursive_lock` too, calls the plain one.
- `rtosal_threadx_mutex_lock` returns `false` when not locked in time, for NULL, and on a
  ThreadX error (`TX_WAIT_ERROR` for a timeout where waiting is refused, `TX_WAIT_ABORTED`,
  `TX_DELETED`).
- Unlocking a mutex the caller doesn't own gives `false` (`TX_NOT_OWNED`).
- When a thread ends or is deleted while it holds a mutex, ThreadX releases the mutex.

```c
if (rtosal_threadx_mutex_lock(&s_mutex, 50U))           /* waits up to 50 ms */
{
  /* ... */
  (void)rtosal_threadx_mutex_unlock(&s_mutex);
}
```

Shared rules: [MUTEXES.md](../MUTEXES.md).

## Semaphores

- The record is ThreadX's `TX_SEMAPHORE` and the maximum.
- **Give** is `tx_semaphore_ceiling_put()` with the maximum as the ceiling, so it returns
  `false` at the maximum (`TX_CEILING_EXCEEDED`). `semaphore_give` and
  `semaphore_give_from_isr` are the same function, allowed in an interrupt.
- **Take** is `tx_semaphore_get()`; **count** is `tx_semaphore_info_get()`'s count (0 for
  NULL or on a ThreadX error).
- **Delete** only while no thread waits on the semaphore: ThreadX would end that wait with
  `TX_DELETED` (the take returns `false`).
- After `_delete_static`, a call on that semaphore returns `false` (count 0).

Shared rules: [SEMAPHORES.md](../SEMAPHORES.md).

## Queues

- **ThreadX moves whole `ULONG` words,** 1 to `TX_QUEUE_MESSAGE_MAX_SIZE` of them per message
  (16 unless the build defines it), so `item_size` is rounded up to words. Any `item_size`
  from 1 to `TX_QUEUE_MESSAGE_MAX_SIZE * sizeof(ULONG)` bytes works (64 with a 32-bit `ULONG`);
  a bigger one gives NULL.
- **Every send and receive copies through a buffer on the caller's stack** of
  `TX_QUEUE_MESSAGE_MAX_SIZE` `ULONG`s (64 bytes by default with a 32-bit `ULONG`), with the
  rounding's tail zeroed. The queue wake and `queue_send_from_isr` do too, so count it in an
  interrupt's stack.
- **The buffer is a `ULONG` array** (so a byte array can't be passed by mistake) of
  `RTOSAL_THREADX_QUEUE_WORDS(item_size, length)` words, a constant expression for an array's
  size. `_create_heap` takes the record and the buffer from the pool in one block.
- **Limits, else NULL:** `item_size` and `length` not 0; `item_size` at most the largest
  message; `item_size * length` (for `_heap`, plus the record) fits a `uint32_t`; the buffer's
  bytes, words times `length` times `sizeof(ULONG)` (for `_heap`, plus the record), fit a
  `ULONG`.
- Create is `tx_queue_create()`, and delete is `tx_queue_delete()`.
- **Send** is `tx_queue_send()` and **receive** `tx_queue_receive()`: `false` when still full
  or still empty after the timeout, for a NULL queue or item, or on a ThreadX error.
  `queue_send_from_isr` is send with `TX_NO_WAIT`.
- **There is no peek:** ThreadX has none. **Count** is `tx_queue_info_get()`'s count (0 for
  NULL or on a ThreadX error).
- **Reset** is `tx_queue_flush()`. Reset only while no thread is blocked sending: ThreadX
  resumes blocked senders with success and throws their items away, so their send returns
  `true` and the item is lost. A receiver blocked on the empty queue keeps waiting.
- **The queue wake** sends its item with `TX_NO_WAIT` (dropped when the queue is full) and
  does nothing for a NULL argument, queue or item. It may run in a thread, an interrupt or a
  timer callback.
  It takes an `rtosal_threadx_queue_wake_t`, whose `queue` is an `rtosal_threadx_queue_t *` and
  whose `item` is a `const void *`.
- **End a queue** only when no thread is blocked on it (ThreadX would end that call with
  `TX_DELETED`) and every library holding a queue wake on it has let go.
  After `_delete_static`, a call on that queue returns `false` (`queue_count` 0).

```c
typedef struct { uint8_t kind; uint16_t value; } msg_t;

static rtosal_threadx_queue_t s_queue;
static ULONG s_queue_buf[RTOSAL_THREADX_QUEUE_WORDS(sizeof(msg_t), 8U)];

rtosal_threadx_queue_t *q = rtosal_threadx_queue_create_static(&s_queue, s_queue_buf,
                                                               (uint32_t)sizeof(msg_t), 8U);
```

Shared rules: [QUEUES.md](../QUEUES.md).

## Threads

- **The record** (`rtosal_threadx_thread_t`) starts with ThreadX's `TX_THREAD`, so the handle
  is the record. It also holds the entry, its argument, a semaphore ("rtosal thread done")
  put when the entry has returned, and the thread's flags (a `TX_EVENT_FLAGS_GROUP`): three
  ThreadX objects per thread.
- **Create** makes the thread without starting it (`TX_DONT_START`), then its semaphore and
  flags group, then resumes it: the record is complete before the thread first runs, even
  when it is more urgent than the caller and runs inside the create. Its start function finds
  the record with `tx_thread_identify()`.
- **Priority** is ThreadX's `UINT`, below `TX_MAX_PRIORITIES`; a lower number is more urgent.
  It is checked first: out of range gives NULL or `false`. The preemption threshold is set
  equal to the priority, with no time slice. `thread_set_priority` is
  `tx_thread_priority_change()`, which changes the threshold with it.
- **The stack** is a `ULONG` array, with `stack_bytes` in bytes; `stack_bytes` 0 or a NULL
  stack gives NULL. A stack too small for the port stays the caller's error, as with
  `tx_thread_create()`; ThreadX's error checking refuses one below `TX_MINIMUM_STACK`.
  `_create_heap` takes the record and the stack from the pool in one block.
- **The name** may be NULL. ThreadX keeps the pointer, not a copy, so the string must outlive
  the thread.
- **Join** takes the done semaphore and puts it back for the next joiner.
- **Delete** stops a thread that hasn't ended (`tx_thread_terminate()`), then deletes its
  flags group, its semaphore and the thread. ThreadX releases the mutexes such a thread held,
  but a semaphore it took as a lock stays taken, and it may leave data half-written. If
  ThreadX refuses the first delete, only the termination has happened, and a later delete can
  finish. Delete returns `false` for NULL, from the thread itself, in
  `tx_application_define()`, and on a ThreadX error.
  The thread itself goes with `tx_thread_delete()`.
- **`thread_self`** is NULL in a thread these helpers didn't create (one made with
  `tx_thread_create()`, say), in `tx_application_define()` and in a timer callback.
- **Suspend and resume** are `tx_thread_suspend()` and `tx_thread_resume()`. A thread
  suspended while it waits (in a wait, on a queue or a mutex) stays waiting, and is suspended
  when the wait ends; resuming it before then cancels that suspension and returns `true`.
  Resuming a thread that isn't suspended gives `false` (`TX_RESUME_ERROR`), and so does
  suspending or resuming one that has ended.

Shared rules: [THREADS.md](../THREADS.md).

## Time

- **`rtosal_threadx_time_ms`** is `tx_time_get()`, ThreadX's tick count (a `ULONG`), in
  milliseconds. It moves in steps of one tick (10 ms at the default 100 Hz).
- **It wraps cleanly modulo 2^32** when 1000 is a multiple of `TX_TIMER_TICKS_PER_SECOND`
  (100, 1000, 500, 250, 200, 125, 50, ...): ms is ticks times `1000 / rate`, and the 32-bit
  clock's wrap at 2^32 ticks is a whole multiple of 2^32 ms, so `(uint32_t)(now - start)`
  stays right across it. With a 64-bit `ULONG` any rate is clean. With a 32-bit `ULONG` at a
  rate that doesn't divide 1000 (1024, 300, 10000, ...) the value jumps once every 2^32 ticks
  (about 48.5 days at 1024 Hz).
- **The origin** is the kernel's start (the clock starts at 0), or wherever `tx_time_set()`
  put it. `tx_time_set()` makes `time_ms` jump with the clock, so an interval measured across
  it is meaningless. It is not a calendar time.
- **`rtosal_threadx_time_ms_from_isr`** is the same function (`tx_time_get()` is allowed in
  an interrupt). In `tx_application_define()` the clock hasn't ticked yet: 0, unless
  `tx_time_set()` was called.
- **There is no 64-bit time** (`RTOSAL_THREADX_HAS_TIME_MS64` is 0), and under `TX_NO_TIMER`
  no time function at all.

Shared rules: [TIME.md](../TIME.md).

## Event flags

- `rtosal_threadx_event_flags_t` is `TX_EVENT_FLAGS_GROUP`, so a group made with
  `tx_event_flags_create()` works too. All 32 bits are usable; bits 0 gives `false`.
- **Set** is `tx_event_flags_set()` with `TX_OR`; **clear** is `tx_event_flags_set()` of the
  other bits with `TX_AND` (allowed in an interrupt); **get** is
  `tx_event_flags_info_get()`'s current value.
- **Wait** is `tx_event_flags_get()` with `TX_OR`, `TX_AND`, `TX_OR_CLEAR` or `TX_AND_CLEAR`:
  the check and the clear are atomic, and only the bits waited for are cleared. `*got` is the
  group's bits when the wait was satisfied, masked to `bits`; 0 on `false`.
- **Several waiters with `RTOSAL_FLAGS_CLEAR` on the same bits:** ThreadX releases every
  waiter one set satisfies, then clears the bits.
- **Delete** returns `false` while a thread waits on the group: the adapter reads ThreadX's
  count of waiting threads first. A thread that starts waiting between that check and the
  delete gets `TX_DELETED` from ThreadX, and its wait returns `false`.
- `_create_heap` takes one `TX_EVENT_FLAGS_GROUP` from the byte pool.

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Timers

- **The record** (`rtosal_threadx_timer_t`) starts with ThreadX's `TX_TIMER` and holds the
  callback, its argument and the period in ticks. ThreadX passes an expiry function only a
  `ULONG` (narrower than a pointer on some 64-bit ports), so the adapter finds the record
  from ThreadX's internal `_tx_timer_expired_timer_ptr`, set just before each call; that is
  why `rtosal_threadx.c` includes `tx_timer.h`.
- **Created stopped** (`TX_NO_ACTIVATE`). **Start** deactivates, sets the period and activates
  again, so a start restarts a running timer: the next call is one period from now.
  **`set_period`**: a running timer restarts from now with the new period; a stopped one stays
  stopped and uses it at its next start. **Stop** is `tx_timer_deactivate()` (`true` also on a
  stopped timer).
- **Periods** are milliseconds rounded up to ticks, at least one, at most the largest `ULONG`
  in ticks (`0xFFFFFFFF` with a 32-bit `ULONG`): at 1 kHz or slower every `uint32_t` period
  fits; at 1 MHz a period above about 71.6 minutes gives NULL or `false`. 0 gives NULL or
  `false`.
- **Missed periods:** a late call delays the ones after it; ThreadX doesn't catch up.
- **`is_active`** is `tx_timer_info_get()`'s active flag. A one-shot reads inactive from the
  moment the timer thread takes its expiry, before its callback runs; between the tick and
  that moment it still reads active.

**Where the callback runs:** in ThreadX's timer thread, at priority `TX_TIMER_THREAD_PRIORITY`
with no time slice; with `TX_TIMER_PROCESS_IN_ISR`, in the timer interrupt. In the timer
thread it may call what never waits: any call with `RTOSAL_NO_WAIT`, the `_from_isr`
functions, the wakes, `event_flags_set` and `event_flags_clear`, `thread_flags_set`,
`pool_free`, `pool_alloc_from_isr`, `time_ms`. With error checking, ThreadX refuses there any
call that would wait (`TX_WAIT_ERROR`) and any create or delete (`TX_CALLER_ERROR`). With
`TX_TIMER_PROCESS_IN_ISR`, only what an interrupt may call: error checking also refuses the
thread-only calls (`rtosal_threadx_mutex_unlock` gives `false`, for one). In a callback,
`thread_self()` is NULL and the thread-flag calls on the caller give `false` or 0.
`rtosal_threadx_wake` and `rtosal_threadx_queue_wake` have the callback's shape and are always
safe callbacks.

**After stop:** at most one callback already due can still run, and only when the caller of
stop is more urgent than the timer thread (a smaller number than
`TX_TIMER_THREAD_PRIORITY`): the timer thread takes the expiry, enables interrupts and then
calls the callback, and a more urgent thread can stop the timer in between. A caller at the
same priority or a less urgent one sees no call after stop returns: ThreadX doesn't preempt
at equal priority, and the timer thread has no time slice. With `TX_TIMER_THREAD_PRIORITY` 0
(the Linux port's default), no application thread is more urgent. With
`TX_TIMER_PROCESS_IN_ISR` on one core, no call follows a stop.

**Delete** stops the timer and deletes it (`tx_timer_delete()`). By the same reasoning, no
callback runs after it when the caller isn't more urgent than the timer thread. A more
urgent caller can delete while a callback is due or running: a due callback then reads the
record after the delete (static storage: the delete cleared the record's mark, so the
callback isn't called; heap storage: the memory is already back in the byte pool, which is
undefined), and a running one runs to its end. So don't delete timers from a thread more
urgent than the timer thread. More delete rules:

- **Refused** in `tx_application_define()`, in an interrupt and in a timer callback, the
  timer's own included (`TX_CALLER_ERROR`): `false`, and `_delete_heap` frees nothing. But
  the delete has started: the timer is stopped, `start`, `stop` and `set_period` return
  `false` from then on, and a later delete from a thread returns `true`. Without error
  checking those deletes are undefined.
- **A second delete** of a static timer returns `false`.
- **The timer functions are for threads,** never a timer callback (ThreadX itself allows a
  timer to stop in its own callback, but the adapter's rule is threads only); create,
  `start`, `stop`, `set_period` and `is_active` also work in `tx_application_define()`, and a
  timer started there runs once the scheduler does.
- **Calls on one timer must not overlap:** the adapter has no lock of its own.

Shared rules: [TIMERS.md](../TIMERS.md).

## Thread flags

- **Each thread these helpers create has a `TX_EVENT_FLAGS_GROUP`** in its record, so thread
  flags have event flags' ThreadX semantics: 32 bits, an atomic clear of the bits waited for,
  `*got` the bits set masked to `bits`. The group adds `sizeof(TX_EVENT_FLAGS_GROUP)` to the
  record (a heap thread takes that much more from its byte pool) and one ThreadX object per
  thread.
- **The group exists before the thread first runs,** so flags set right after the create,
  also in `tx_application_define()`, reach the thread.
- **`thread_flags_set`** (`tx_event_flags_set()`) and `thread_flags_set_from_isr` work in a
  thread, an interrupt, a timer callback and `tx_application_define()`; `false` for NULL or
  bits 0.
- **`thread_flags_wait`, `_clear` and `_get` act on the calling thread,** found with
  `rtosal_threadx_thread_self`: `false` or 0 in a thread these helpers didn't make, in a
  timer callback and in `tx_application_define()`. Never call them in an interrupt: there
  `tx_thread_identify()` gives the interrupted thread, so they would act on its flags.
- A wait with a timeout is for threads only, as every wait ([Where each function may be
  called](#where-each-function-may-be-called)).

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Memory pools

ThreadX's block pools (`tx_block_pool_create()`), with fixed-size blocks.

- **Overhead:** ThreadX keeps a pointer (`sizeof(UCHAR *)`) before each block: the free-list
  link, and while the block is allocated, its pool. So a block takes
  `RTOSAL_THREADX_POOL_STRIDE(block_size)` bytes: the block size plus that pointer, rounded up
  to `RTOSAL_THREADX_POOL_ALIGN`. On x86_64, a 13-byte block takes 24 bytes, a 1- or 8-byte
  block 16, a 64-byte block 72.
- **Alignment:** every block is aligned to `RTOSAL_THREADX_POOL_ALIGN`, the alignment of
  `rtosal_threadx_pool_word_t` (a union of `uint64_t` and `void *`): 8 where the ABI aligns
  `uint64_t` to 8, 4 on i386 SysV and the like.
  `RTOSAL_THREADX_POOL_ALIGN` is a `size_t`. The pool's record holds a `TX_BLOCK_POOL`.
- **Static buffer:** an array of `rtosal_threadx_pool_word_t` with at least
  `RTOSAL_THREADX_POOL_WORDS(block_size, count)` elements, a constant expression for an
  array's size. The pool starts `RTOSAL_THREADX_POOL_PAD` bytes into it, so that each block
  after its pointer is aligned: 0 on 64-bit ports, 4 on 32-bit ports with 8-byte alignment.
  A misaligned or shorter buffer gives NULL.
- **Heap:** one `tx_byte_allocate()` for the record, `RTOSAL_THREADX_POOL_ALIGN` spare bytes
  and the blocks. `tx_byte_allocate()` aligns only to ThreadX's `ALIGN_TYPE` (a `ULONG`
  unless the port defines it), so the pad is worked out from the address it returns.
- **After the create** the adapter checks that ThreadX made exactly `count` blocks; a port
  whose rounding differs gives NULL, with the pool deleted again.
- **Limits, else NULL:** `block_size` and `count` not 0; `count` fits a `UINT`; the stride
  fits a `UINT` and a `uint32_t`; `count` times the stride fits a `ULONG` and a `uint32_t`
  (for the heap, plus the record and the spare bytes, a `ULONG`); then the byte pool must
  have room.
- **Alloc** is `tx_block_allocate()` with the usual timeouts; `pool_alloc_from_isr` never
  waits.
- **Free** checks the pointer first: `false` for NULL, or a pointer outside the pool's blocks
  or not at a block's start (ThreadX's `tx_block_release()` would read a pool from the bytes
  before any pointer). A double free passes those checks and is undefined.
- **Available** is `tx_block_pool_info_get()`'s count of free blocks.
- **Delete** is allowed with blocks still allocated (they become invalid), and returns
  `false` while a thread waits in alloc (the adapter checks ThreadX's count of waiting
  threads first).

```c
static rtosal_threadx_pool_t s_pool;
static rtosal_threadx_pool_word_t s_blocks[RTOSAL_THREADX_POOL_WORDS(sizeof(msg_t), 8U)];

rtosal_threadx_pool_t *p = rtosal_threadx_pool_create_static(
    &s_pool, s_blocks, (uint32_t)(sizeof(s_blocks) / sizeof(s_blocks[0])),
    (uint32_t)sizeof(msg_t), 8U);
msg_t *m = (msg_t *)rtosal_threadx_pool_alloc(p, RTOSAL_NO_WAIT);   /* NULL when none free */
```

Shared rules: [POOLS.md](../POOLS.md).

## Limits

| What | Limit |
|---|---|
| A finite timeout | Rounded up to ticks, at most `0xFFFFFFFE` ticks (`TX_WAIT_FOREVER - 1`): the longest, `0xFFFFFFFE` ms, is about 49.7 days at 1 kHz or slower, and the tick cap makes it about 4.97 days at 10 kHz. |
| `rtosal_threadx_wait` | At least one tick; at most `0xFFFFFFFF` ms, with the same tick cap. |
| Any tick-based wait | Can end up to a tick early: it counts tick interrupts, and the first may come at once. |
| Timer period | 1 to `0xFFFFFFFF` ticks with a 32-bit `ULONG`. |
| Event flags, thread flags | 32 bits each. |
| Semaphore | A maximum up to `UINT32_MAX`. |
| Recursive mutex | No depth limit checked. |
| Queue item | 1 to `TX_QUEUE_MESSAGE_MAX_SIZE * sizeof(ULONG)` bytes (64 by default with a 32-bit `ULONG`). |
| Queue size | `item_size * length` within `uint32_t`, the buffer's bytes within `ULONG` (for `_heap`, with the record). |
| Thread priority | 0 to `TX_MAX_PRIORITIES - 1`. |
| Block pool | `count` within `UINT`; the stride and `count` times the stride within `UINT`, `ULONG` and `uint32_t`. |
| `time_ms` | Wraps modulo 2^32 ms (about 49.7 days). |

## Tests

`tests/threadx_linux` runs the adapter on ThreadX's Linux port (64-bit, Linux or WSL), with
the sources from [eclipse-threadx/threadx](https://github.com/eclipse-threadx/threadx). Two
programs:

- `rtosal_threadx_linux`: X01-X07 and X09-X13. X09-X13 run time (across a real 32-bit clock
  wrap through `tx_time_set()`), event flags, timers (whose callbacks find their records
  through ThreadX's `_tx_timer_expired_timer_ptr`), thread flags and block pools, also in
  `tx_application_define()`.
- `rtosal_threadx_linux_nocheck`: X08, the adapter built with `TX_DISABLE_ERROR_CHECKING`,
  where only its own checks refuse a thread join, delete or priority change in
  `tx_application_define()`.

Each program exits 0 only with no failure.

```sh
cmake -S tests/threadx_linux -B build/threadx_linux -DTHREADX_PATH=<threadx>
cmake --build build/threadx_linux
./build/threadx_linux/rtosal_threadx_linux
./build/threadx_linux/rtosal_threadx_linux_nocheck
```

## Not tested here

The tests (`tests/threadx_linux`) run on ThreadX 6.5.2's Linux port only (x86_64: 8-byte
pointers, a 32-bit `ULONG`, an 8-byte `ALIGN_TYPE`), with error checking, plus the thread
refusals in a build without it. No MCU port and no ThreadX SMP build runs here. These paths
are only compiled:

- **`TX_NO_TIMER`** (with `TX_TIMER_PROCESS_IN_ISR`): a check of the object file shows the
  adapter references no clock or timer symbol, but the waits that never expire haven't run.
- **`TX_TIMER_PROCESS_IN_ISR`**: callbacks in the timer interrupt haven't run.
- **`TX_ENABLE_CONST_NAMES`**, and the whole adapter under `TX_DISABLE_ERROR_CHECKING`.
- **The block pools' alignment pad:** on the Linux port both pads are 0, so neither a non-zero
  `RTOSAL_THREADX_POOL_PAD` (32-bit ports with 8-byte alignment) nor the heap pool's pad
  from a byte-pool address aligned to 4 has run.
- **`time_ms`** has run at 100 Hz only (across the clock's wrap too); the arithmetic for
  other rates is checked on the host (`tests/time_math_cases.h`), not on ThreadX.
