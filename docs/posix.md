# POSIX threads

The POSIX adapter (`rtosal_pthread.h`, `rtosal_pthread.c`) runs OpenRTOSAL on a host with
POSIX threads: Linux, macOS and other POSIX systems. Every object is OpenRTOSAL's own, built
on pthread mutexes and condition variables: the lock is OpenRTOSAL's mutex around a native
recursive pthread mutex (with a timed lock, and a recursive variant), the wake is a condition
variable with a flag, and the semaphores,
queues, event flags, timers and memory pools are made the same way. Threads are pthreads with
a record of OpenRTOSAL's, which also holds the thread's flags. Each object is created in
memory you give (`_create_static`) or with `malloc()` (`_create_heap`). This page has what is
particular to POSIX threads; the rules every adapter shares are in the topic docs. Back to the
[README](../README.md).

## Setup

With CMake, link `rtosal_pthread` (alias `OpenRTOSAL::pthread`) from one compiled target. It
adds the threads library (`Threads::Threads`):

```cmake
add_subdirectory(<OpenRTOSAL>)
target_link_libraries(app PRIVATE rtosal_pthread)
```

The target exists in a build for the host itself, and in a cross build for an operating
system CMake marks `UNIX` (Linux or macOS, say, with `CMAKE_SYSTEM_NAME` set), but not in a
bare-metal one (the Pico SDK's), and only where CMake's `FindThreads` finds POSIX threads.
Without CMake, add `src/rtosal_pthread.c` and `src/` to the build, and link the threads
library (`-pthread`).

In a strict C99 build (`-std=c99`), a file that includes `rtosal_pthread.h` defines
`_POSIX_C_SOURCE` before any include:

```c
#define _POSIX_C_SOURCE 200809L
#include "rtosal_pthread.h"
```

`rtosal_pthread.c` does this itself. The header includes `<pthread.h>`, `<stddef.h>` and
`rtosal.h`.

There is no system setting, and every feature is declared on every POSIX build. One
build-wide definition is optional: `RTOSAL_PTHREAD_MUTEX_CLOCKLOCK 0` makes the mutex's timed
lock use its condition variable also where glibc has `pthread_mutex_clocklock()`
([Mutexes](#mutexes)). It changes the mutex's storage, so every file must see it.

## What's available

Every gate is defined, as 0 or 1. A function whose gate is 0 isn't declared (README,
"Adapters"). The lock, the wake, mutexes, semaphores, queues and threads have no gate: their
functions and both kinds of helper are always declared.

| Gate | Value | Declares |
|---|---|---|
| `RTOSAL_PTHREAD_HAS_TIME_MS`, `RTOSAL_PTHREAD_HAS_TIME_MS64` | 1 | `time_ms`, `time_ms64` |
| `RTOSAL_PTHREAD_HAS_EVENT_FLAGS`, `RTOSAL_PTHREAD_HAS_EVENT_FLAGS_STATIC`, `RTOSAL_PTHREAD_HAS_EVENT_FLAGS_HEAP` | 1 | the event-flag calls, `_create_static` / `_delete_static` and `_create_heap` / `_delete_heap` |
| `RTOSAL_PTHREAD_HAS_TIMER`, `RTOSAL_PTHREAD_HAS_TIMER_STATIC`, `RTOSAL_PTHREAD_HAS_TIMER_HEAP` | 1 | the timer calls and both kinds of helper |
| `RTOSAL_PTHREAD_HAS_THREAD_FLAGS` | 1 | `thread_flags_set` |
| `RTOSAL_PTHREAD_HAS_THREAD_FLAGS_SELF` | 1 | `thread_flags_wait`, `_clear`, `_get` |
| `RTOSAL_PTHREAD_HAS_POOL`, `RTOSAL_PTHREAD_HAS_POOL_STATIC`, `RTOSAL_PTHREAD_HAS_POOL_HEAP` | 1 | the pool calls and both kinds of helper |
| `RTOSAL_PTHREAD_HAS_THREAD_DETACHED` | 1 | `thread_create_detached` |
| `RTOSAL_PTHREAD_HAS_CALLOC` | 1 | `calloc`, `free` |
| `RTOSAL_PTHREAD_HAS_SLEEP` | 1 | `sleep_ms` |
| `RTOSAL_PTHREAD_HAS_TIME_MS_FROM_ISR`, `RTOSAL_PTHREAD_HAS_EVENT_FLAGS_FROM_ISR`, `RTOSAL_PTHREAD_HAS_THREAD_FLAGS_FROM_ISR`, `RTOSAL_PTHREAD_HAS_POOL_FROM_ISR` | 0 | nothing |
| `RTOSAL_PTHREAD_HAS_SCHEDULER` | 0 | nothing: there is no scheduler to start |

A host has no interrupts, so no `_from_isr` function is declared, not even the semaphore's
give or the queue's send.

The usable flag bits: `RTOSAL_PTHREAD_EVENT_FLAGS_BITS` and `RTOSAL_PTHREAD_THREAD_FLAGS_BITS`
are both `0xFFFFFFFF` (all 32 bits).

## Where each function may be called

Every function may be called from any thread, `main()`'s included, and none from a signal
handler (a host's nearest thing to an interrupt).

| Functions (`rtosal_pthread_` left out) | Any thread | A timer's callback |
|---|---|---|
| `thread_flags_wait`, `thread_flags_clear`, `thread_flags_get` | a thread OpenRTOSAL created, for itself; elsewhere `false` / 0 | no: `false` / 0 (the timer's thread isn't one OpenRTOSAL created) |
| the timer calls | yes | not by the shared rule; [Timers](#timers) says what they do there anyway |
| everything else | yes | yes |

`main()`'s thread and a timer's thread aren't threads OpenRTOSAL created:
`rtosal_pthread_thread_self()` is NULL there.

## The lock, the wake and the wait

- **The lock**, `rtosal_pthread_lock(mutex, take)`, takes an `rtosal_pthread_mutex_t *` made
  by a helper ([Mutexes](#mutexes)). `take` true is
  `rtosal_pthread_mutex_lock(mutex, RTOSAL_WAIT_FOREVER)`, false is
  `rtosal_pthread_mutex_unlock(mutex)`. It returns `false` for NULL, an object that isn't a
  live mutex, a plain mutex its owner locks again, an unlock by a thread that doesn't hold
  it, or an error. `rtosal_pthread_recursive_lock` is the same for a recursive mutex.
- **The wake**, `rtosal_pthread_wake(wake)`, takes the `rtosal_pthread_wake_t *` the waiting
  thread waits on: a pthread mutex, a condition variable and a `pending` flag. It sets the
  flag and signals, and never waits (it holds the wake's mutex only for that). Wakes don't
  pile up: several before a wait end one wait. NULL does nothing.
- **The wait**, `rtosal_pthread_wait(wake, ms)`, sleeps until a wake or until `ms`
  milliseconds have passed. There are no ticks here: `ms` 0 sleeps 1 ms, and there is no
  "forever": `0xFFFFFFFF` is a finite wait of about 49.7 days. It returns `true` when woken
  (and clears the flag); `false` for NULL, when the time ran out, or on an error (the flag
  then stays as it was). A spurious wake-up of the condition variable waits again.

A NULL wake makes the wait return at once, so a wait loop on it would spin: check the
create's result before handing the wake over.

```c
static rtosal_pthread_mutex_t s_mutex;
static rtosal_pthread_wake_t s_wake;
rtosal_pthread_wake_t *wake;

lib_set_lock(rtosal_pthread_lock, rtosal_pthread_mutex_create_static(&s_mutex));
wake = rtosal_pthread_wake_create_static(&s_wake);
if (wake != NULL)                                     /* a NULL wake would make the wait spin */
{
  lib_set_wake(rtosal_pthread_wake, wake);
  for (;;)                                            /* in the thread that waits */
  {
    (void)rtosal_pthread_wait(wake, lib_poll());      /* until woken or the poll's time is up */
  }
}
```

Shared rules: [README](../README.md) ("The three functions") and
[CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

### Timeouts and the clock

- **The other calls that wait** take `ms` too: `RTOSAL_NO_WAIT` (0) doesn't wait,
  `RTOSAL_WAIT_FOREVER` waits with no deadline (and never ends early), and any other value
  waits up to that many milliseconds, so up to `0xFFFFFFFE` ms (about 49.7 days). Unlike the
  wake's wait, they don't wait at 0: `rtosal_pthread_queue_receive(q, &m, lib_poll())`
  returns at once when the poll returns 0.
- **The clock:** deadlines are on `CLOCK_MONOTONIC`, so a change of the wall clock doesn't move
  them. macOS has no `pthread_condattr_setclock()`, so there every timed wait of the adapter
  (the wake's, and those of the mutex, the semaphore, the queue, the event flags, the threads,
  the timers and the pools) is a relative one, `pthread_cond_timedwait_relative_np()`, for the
  time left until its deadline on `CLOCK_MONOTONIC`, which the wall clock doesn't move. A
  relative wait that ends before the deadline waits again for the rest, so it never ends
  early. (`rtosal_pthread.c` defines `_DARWIN_C_SOURCE` on macOS, which that call needs beside
  `_POSIX_C_SOURCE`.)
- **Ends:** a wait whose time ran out checks once more whether what it waited for has come
  (a waiter that timed out may have taken the signal meant for it). A wait that ends in an
  error other than its timeout returns `false`, and so does a timed wait when the clock can't
  be read.

## Creating objects

- **Static** (`_create_static(&storage)`): OpenRTOSAL's object set up in your storage, with
  `pthread_mutex_init()` and condition variables on the waits' clock.
- **Heap** (`_create_heap()`): the same object in memory from `malloc()`. A queue and a pool
  take one `malloc()` for the control block and the items or blocks together. `_delete_heap`
  frees with `free()`.
- **Failure:** each create gives NULL and leaves nothing set up: what it set up is undone,
  and what it allocated is freed.
- **The object check:** a mutex, a semaphore, a queue, event flags, a timer and a pool each
  start with a 4-byte value of their own, which every call reads (with `memcpy()`) before it
  uses the object, and which the delete clears. A call on anything else returns `false`, NULL
  or 0: a raw `pthread_mutex_t`, another kind of OpenRTOSAL object, or an object after its
  `_delete_static`. This holds in practice, not by guarantee (those bytes could hold any
  value), and only while the memory exists: a call after `_delete_heap` is a use-after-free.
  The wake and the thread record have no such value.
- **Delete** returns `false` while a thread waits on the object (a mutex: also while it is
  held), and then changes nothing. The wake's delete asks nothing: end it only when no thread
  waits on it. `wake_delete_static` is `true` when both its parts (mutex and condition
  variable) ended.
- **What must come from the helpers:** the mutex, the semaphore, the queue, the event flags,
  the timer, the pool and the wake (the wake's condition variable is set to the waits' clock
  there), and the thread records from the thread helpers.

Shared rules: [CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

## Mutexes

- **A native mutex inside:** `rtosal_pthread_mutex_t` holds a recursive `pthread_mutex_t`,
  which does the locking, and OpenRTOSAL's count of the owner's locks. A lock nobody else holds
  is one atomic operation; a contended one waits in the system, as a plain pthread mutex does.
  A second pthread mutex, held only for a moment, counts the threads waiting, for the delete
  check. `rtosal_pthread_recursive_mutex_t` is the same type, made by the recursive helpers.
  (Up to 0.6.0 the mutex was built on a condition variable. Under contention every unlock
  woke a waiter that mostly found the mutex taken again, so it was many times slower: 8
  threads sharing one mutex took about 200 times as long.)
- **Locked again by its owner:** a plain mutex returns `false` at once, with no deadlock. A
  recursive one counts the owner's locks, up to `UINT32_MAX`, or fewer where the C library's
  recursive mutex allows fewer (macOS: 65,535). One more returns `false`, and each lock needs
  its own unlock.
- An unlock by a thread that doesn't hold the mutex returns `false`.
- **No priority inheritance.**
- **The timed lock** (a timeout other than `RTOSAL_NO_WAIT` and `RTOSAL_WAIT_FOREVER`):
  - With glibc 2.30 or later it is `pthread_mutex_clocklock()` on `CLOCK_MONOTONIC`.
    `rtosal_pthread.c` defines `_GNU_SOURCE` on Linux for that call.
  - Elsewhere (macOS, which has no timed mutex lock at all, older glibc, other C libraries) a
    timed lock that has to wait sleeps on a condition variable in the mutex, on the clock of
    [Timeouts and the clock](#timeouts-and-the-clock). An unlock that frees the mutex wakes
    one such waiter, which tries again.
  - Some calls hold the system's lock for a moment without taking the mutex: an unlock by a
    thread that doesn't hold it, and a delete that is refused. Each then wakes a sleeping
    timed waiter, in case its try came in that moment.
  - `RTOSAL_PTHREAD_MUTEX_CLOCKLOCK` in `rtosal_pthread.h` is 1 for the first and 0 for the
    second; the condition variable is part of the mutex's storage only when it is 0. Define
    it 0 for the whole build to use the second with glibc too.
- Delete returns `false` while the mutex is held or a thread waits on it.
- **Deleting right after an unlock is safe:** a thread may lock, unlock and delete the mutex,
  and free its memory, while the unlock of the thread before it is still returning, as POSIX
  allows for its own mutexes. With `pthread_mutex_clocklock()` the native unlock is the last
  thing an unlock does. Without it, the unlock that frees the mutex unlocks it while it holds
  the second mutex, and delete takes that one too. (0.6.1 and 0.6.2 took the second mutex only
  after the unlock, where timed locks use the condition variable, and could crash there.)

```c
static rtosal_pthread_mutex_t s_m;
rtosal_pthread_mutex_t *m = rtosal_pthread_mutex_create_static(&s_m);

if (rtosal_pthread_mutex_lock(m, 100U))                     /* up to 100 ms */
{
  /* ... */
  (void)rtosal_pthread_mutex_unlock(m);
}
```

Shared rules: [MUTEXES.md](../MUTEXES.md) ("The host mutex").

## Semaphores

- **OpenRTOSAL's own** (macOS has no unnamed `sem_t`): a count and a maximum under a pthread
  mutex, and a condition variable that is signalled when the count goes up.
- `max` may be 1 to `UINT32_MAX`. A NULL storage, `max` 0 or `initial` above `max` gives NULL.
- A give at the maximum returns `false` and changes nothing.
- Delete returns `false` while a thread waits on the semaphore.
- Every call first checks a marker in the semaphore's first 4 bytes. So a semaphore ended with
  `_delete_static` is refused (`false`, count 0). After `_delete_heap` the memory is gone.

Shared rules: [SEMAPHORES.md](../SEMAPHORES.md).

## Queues

- **OpenRTOSAL's own ring:** the control block (`rtosal_pthread_queue_t`) and a buffer of
  `length` items of `item_size` bytes, copied in and out with `memcpy()`, first in first out.
  A pthread mutex guards the ring, with one condition variable for "not empty" and one for "not
  full".
- **Static:** the control block in `storage`, the items in `buffer` (`item_size * length`
  bytes, any alignment). NULL for a NULL storage or buffer, `item_size` or `length` 0, or
  `item_size * length` above `UINT32_MAX`.
- **Heap:** one `malloc()` for the control block and then the items. NULL also when
  `item_size * length` plus the control block is above `UINT32_MAX`; nothing is allocated
  then.
- **Reset** only while no thread is blocked sending: it wakes the blocked senders, which then
  send into the emptied queue.
  Their sends return `true`.
- Delete returns `false` while a thread waits on the queue.
  After `_delete_static` every call on the queue is refused (`false`, `queue_count` 0).

**The queue wake**, `rtosal_pthread_queue_wake(arg)`, sends `arg->item` to `arg->queue` with
`RTOSAL_NO_WAIT`, and does nothing for a NULL `arg`, queue or item. It drops the item when the
queue is full, so queue wakes pile up only to the queue's length. Keep the
`rtosal_pthread_queue_wake_t` and its item alive while a library holds the hook, and treat any
item received as a reason to poll:

```c
static rtosal_pthread_queue_wake_t s_qwake;           /* .queue = q, .item = &s_poll_msg */

s_qwake.queue = q;
s_qwake.item = &s_poll_msg;
lib_set_wake(rtosal_pthread_queue_wake, &s_qwake);
for (;;)                                              /* in the thread that polls */
{
  if (rtosal_pthread_queue_receive(q, &msg, lib_poll()))
  {
    /* ... handle msg, unless it is the poll's ... */
  }
}
```

Shared rules: [QUEUES.md](../QUEUES.md).

## Threads

- **The record** (`rtosal_pthread_thread_t`, the handle) holds the pthread's id, the entry
  and its argument, whether the entry has returned, a pthread mutex and a condition variable
  (join waits on it), and the thread's flags ([Thread flags](#thread-flags)). It lives in
  your storage, or in memory from `malloc()`.
- **Stacks:** a static thread runs on your `stack` of `stack_bytes` bytes, which must be at
  least `PTHREAD_STACK_MIN` (128 KiB on arm64 Linux) and page-aligned; glibc checks neither.
  A NULL stack or `stack_bytes` 0 gives NULL. A heap thread's stack comes from the system:
  `stack_bytes` 0 takes the default size, and another value below `PTHREAD_STACK_MIN` gives
  NULL.
- **Priorities** are the numbers of the creating thread's scheduling policy. The creating
  thread's own priority makes the new thread inherit its scheduling (`PTHREAD_INHERIT_SCHED`),
  so it works under every policy, `SCHED_BATCH` and `SCHED_IDLE` included, which glibc can't
  set explicitly. Any other priority is set explicitly, with the creator's policy, and must
  lie within `sched_get_priority_min()` .. `sched_get_priority_max()` of that policy: under
  Linux's default `SCHED_OTHER` that is only 0, and other systems have other ranges. Out of
  range, create gives NULL and `rtosal_pthread_thread_set_priority` returns `false`.
  `set_priority` keeps the thread's policy. `SCHED_FIFO` and `SCHED_RR` need privileges the
  process may not have; the create then gives NULL.
- **The name is ignored.**
- **`rtosal_pthread_thread_self()`** reads a thread-specific key that the thread's start sets.
  It is NULL in a thread OpenRTOSAL didn't create (`main()`'s, a timer's), and in the rare
  thread whose key couldn't be set (`pthread_setspecific()` failed).
  If the key itself can't be created, `rtosal_pthread_thread_create_static` and
  `rtosal_pthread_thread_create_heap` give NULL, and `rtosal_pthread_thread_self()` NULL.
- **Join** waits on the record's condition variable until the entry has returned. Joining
  yourself returns `false`: the call compares the caller's id with the record's, so this
  holds even where `self()` is NULL.
- **Delete** works once the thread has ended: it joins the pthread (`pthread_join()`) and
  ends the record's mutex and condition variable. A pthread can't be stopped safely, so
  delete returns `false`, and releases nothing, while the thread runs and when called from
  the thread itself.
- **No suspend or resume:** POSIX has neither.
- **A thread nobody joins**, `rtosal_pthread_thread_create_detached(stack_bytes, entry, arg,
  priority, name)`, is a pthread created `PTHREAD_CREATE_DETACHED` with the attributes a heap
  thread gets (its stack from the system, `stack_bytes` 0 the default, the priority as
  above). It has no record: its entry and argument travel in a small block from `malloc()`,
  which the new thread frees before it runs the entry (and the creator frees if no thread
  started). `true` if it started. When the entry returns the thread ends and the system frees
  its stack. `rtosal_pthread_thread_self()` is NULL in it, and it has no thread flags.

The priority that fits any policy is the creating thread's own:

```c
struct sched_param param;
int policy;
rtosal_pthread_thread_t *t = NULL;

if (pthread_getschedparam(pthread_self(), &policy, &param) == 0)
{
  t = rtosal_pthread_thread_create_heap(0U, worker, &ctx, param.sched_priority, NULL);
}
if ((t != NULL) && rtosal_pthread_thread_join(t))
{
  (void)rtosal_pthread_thread_delete_heap(t);
}
```

Shared rules: [THREADS.md](../THREADS.md).

## Time

- `rtosal_pthread_time_ms64()` is `clock_gettime(CLOCK_MONOTONIC)` in whole milliseconds
  (truncated): 1 ms resolution, an arbitrary origin (on Linux, about the boot), never going
  back, not a calendar time. It is 0 if the clock can't be read, which doesn't happen on Linux
  or macOS.
- `rtosal_pthread_time_ms()` is the low 32 bits of the same count, so it wraps every 2^32 ms
  (about 49.7 days); compare with `(uint32_t)(now - start) >= period`.
- Both run on `CLOCK_MONOTONIC` on macOS too, and so do the waits' deadlines there
  ([Timeouts and the clock](#timeouts-and-the-clock)).
- Any thread.
- **Sleep:** `rtosal_pthread_sleep_ms(ms)` is `nanosleep()` for `ms`; a signal that ends it
  early (`EINTR`) makes it sleep again for what is left, so it sleeps at least `ms`. 0 calls
  nothing; `0xFFFFFFFF` sleeps that many milliseconds (about 49.7 days). Any thread.

Shared rules: [TIME.md](../TIME.md).

## calloc and free

`rtosal_pthread_calloc(count, size)` is the C library's `calloc()`, and `rtosal_pthread_free(p)`
its `free()` (NULL does nothing). It gives NULL for a count or size of 0, and for a product
above `0xFFFFFFFF` (or `SIZE_MAX`), checked before `calloc()` is called, so the system's
allocator never sees such a size; else NULL when there is no memory. Any thread.

## Event flags

- **OpenRTOSAL's own:** `rtosal_pthread_event_flags_t` holds 32 bits under a pthread mutex,
  and a condition variable on the waits' clock.
- **Set** ORs the bits in and wakes every waiter (a broadcast); each waiter checks its own
  bits. **Clear** clears them. Both return `false` for `bits` 0. **Get** gives the bits set
  now.
- **The wait** returns `true` when any (`RTOSAL_FLAGS_ANY`) or all (`RTOSAL_FLAGS_ALL`) of
  `bits` are set, with `*got` = the bits among `bits` that were set at that moment; `*got` is
  0 on `false`, and `got` may be NULL. `false` for NULL, flags that aren't live, `bits` 0, or a
  `mode` with any bit other than `RTOSAL_FLAGS_ALL` and `RTOSAL_FLAGS_CLEAR`.
- **`RTOSAL_FLAGS_CLEAR`:** the waiter clears the bits it waited for as it takes them,
  atomically. With several waiters on the same bits, only the first through takes them; the
  others wait on. A wait that fails (its time ran out, or a `RTOSAL_NO_WAIT` poll) clears
  nothing: an `RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR` poll that finds half the bits set leaves
  them set.
- Timeouts as in [Timeouts and the clock](#timeouts-and-the-clock). Delete returns `false`
  while a thread waits.

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Timers

- **One thread per timer:** `_create_static` and `_create_heap` start a thread of the
  timer's own, with the default thread attributes (the system's default stack size; the
  creating thread's signal mask), and delete joins it. So each timer costs a thread, from
  create to delete. Create gives NULL, with nothing left set up, if the thread can't be made.
- **Where the callback runs:** in the timer's thread, so one timer's calls never overlap.
  That thread isn't one OpenRTOSAL created: `rtosal_pthread_thread_self()` is NULL there, and
  the thread-flag calls on the calling thread return `false` / 0. The callback may call
  anything that doesn't wait long; a long call delays the timer's next ones.
- **Deadlines:** the thread waits on the timer's condition variable for an absolute deadline
  on `rtosal_pthread_time_ms64()`'s clock (`CLOCK_MONOTONIC`); it doesn't poll. On macOS it
  waits, relatively, for the time left until that deadline, so a step of the wall clock moves
  no call.
- **Periodic:** the next deadline is the last one plus the period, so after a late call
  (a loaded machine) the missed calls follow back to back. A call is never early.
  **One-shot:** it is marked stopped just before its call, so
  `rtosal_pthread_timer_is_active` reads `false` already during the call.
- **Start** starts a stopped timer or restarts a running one: the next call is a period from
  now. **Set period:** a running timer restarts from now with the new period; a stopped one
  (also a one-shot that has run) stays stopped and uses it at its next start. Periods are 1
  to `UINT32_MAX` ms; 0 gives NULL or `false`.
- **`is_active` is exact:** it reads the state under the timer's lock.
- **Stop waits for a call in flight**, even when the state already reads stopped (a
  one-shot's, during its call), so once stop returns no call runs. Stopping a stopped timer
  returns `true`. From the timer's own callback, stop stops it without waiting (it can't wait
  for itself).
- **Delete** marks the timer deleted, wakes its thread and joins it: it waits for a call in
  flight and for the thread's end, and after `true` nothing uses the storage. It returns
  `false`, changing nothing, when called from the timer's own callback (the thread can't
  join itself) and while another thread waits in stop. Once delete has started, start, stop,
  set period and is-active return `false`.
- **Deadlock:** stop and delete wait for the callback, so calling them while holding a lock
  the callback takes deadlocks.
- Start, stop, set period and is-active take the timer's lock, so here calls on one timer
  don't overlap. Don't rely on that: the shared rule still says they mustn't.

Shared rules: [TIMERS.md](../TIMERS.md).

## Thread flags

- Only threads OpenRTOSAL created have thread flags: they live in the thread's record, under
  the record's lock. A set wakes the thread through the record's condition variable (the one
  join waits on) while the thread waits for its flags.
- `rtosal_pthread_thread_flags_set(t, bits)` may be called from any thread, a timer's callback
  included, and a thread may set its own. It returns `false` for NULL or `bits` 0, and works on
  a thread that has ended but isn't deleted yet. The handle must be a live record: there is no
  object check.
- `rtosal_pthread_thread_flags_wait`, `_clear` and `_get` act on the calling thread, found with
  `rtosal_pthread_thread_self()`. They return `false` or 0 in a thread OpenRTOSAL didn't
  create (`main()`'s, a timer's).
- The wait works as the event-flags wait above: `*got`, `RTOSAL_FLAGS_CLEAR`, and a failed
  wait clears nothing. A wait without `RTOSAL_FLAGS_CLEAR` leaves the bits set, so a second
  wait for them is `true` at once.

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Memory pools

- **OpenRTOSAL's own:** `rtosal_pthread_pool_t` keeps a free list in the free blocks' first
  bytes (read and written with `memcpy()`), so there is no overhead per block.
- **Alignment:** a static pool's buffer is an array of `rtosal_pthread_pool_word_t` (a union
  of `uint64_t` and `void *`). `RTOSAL_PTHREAD_POOL_ALIGN` is that union's alignment: 8 on
  x86_64 and arm64, 4 on ABIs such as i386. Every block is aligned to it.
  `RTOSAL_PTHREAD_POOL_ALIGN` is a `uint32_t`.
- **Sizes:** `RTOSAL_PTHREAD_POOL_STRIDE(block_size)` is a block's place in the pool:
  `block_size` raised to at least `sizeof(void *)` (a free block holds the next) and rounded
  up to `RTOSAL_PTHREAD_POOL_ALIGN`. `RTOSAL_PTHREAD_POOL_WORDS(block_size, count)` is the
  buffer's length in words, a `uint32_t` constant expression usable as an array length.
- **Static create** gives NULL for a NULL storage or buffer, `block_size` or `count` 0, a
  buffer not aligned to `RTOSAL_PTHREAD_POOL_ALIGN`, `buffer_words` short of
  `RTOSAL_PTHREAD_POOL_WORDS()`, or a stride times `count` above `UINT32_MAX` bytes.
- **Heap create** is one `malloc()`: the control block, rounded up to the alignment, then the
  blocks (`malloc()` aligns for any type). NULL as the static create, or when the total is
  above `UINT32_MAX` bytes.
- **Alloc** waits up to `ms` ([Timeouts and the clock](#timeouts-and-the-clock)). Blocks are
  handed out most recently freed first.
- **Free** is checked before use: `false` for NULL, a pointer outside the pool's buffer or not
  on a block's start (compared as integers), and also when every block is already free. That
  catches some double frees; a double free is still undefined. A free wakes one waiting alloc.
- **Available** is the number of free blocks now.
- **Delete** is allowed with blocks still out (they become invalid), and returns `false` while
  a thread waits in alloc.

```c
#define MSG_BLOCKS 8U

static rtosal_pthread_pool_t s_pool;
static rtosal_pthread_pool_word_t s_blocks[RTOSAL_PTHREAD_POOL_WORDS(sizeof(struct msg), MSG_BLOCKS)];
rtosal_pthread_pool_t *p = rtosal_pthread_pool_create_static(
    &s_pool, s_blocks, RTOSAL_PTHREAD_POOL_WORDS(sizeof(struct msg), MSG_BLOCKS),
    sizeof(struct msg), MSG_BLOCKS);
```

Shared rules: [POOLS.md](../POOLS.md).

## Limits

| What | Limit |
|---|---|
| A call that waits (`ms`) | `RTOSAL_NO_WAIT`: no wait; `RTOSAL_WAIT_FOREVER`: no deadline; otherwise 1 to `0xFFFFFFFE` ms (about 49.7 days), on the clock of [Timeouts and the clock](#timeouts-and-the-clock) |
| `rtosal_pthread_wait` | at least 1 ms, at most `0xFFFFFFFF` ms (about 49.7 days); never forever |
| Time | 1 ms resolution; `time_ms` wraps every 2^32 ms |
| Event-flag and thread-flag bits | all 32 |
| Recursive mutex depth | `UINT32_MAX`, or the C library's limit when lower (macOS: 65,535) |
| Semaphore `max` | `UINT32_MAX` |
| Queue | `item_size * length` within `UINT32_MAX` (heap: plus the control block) |
| Pool | stride times `count` within `UINT32_MAX` bytes (heap: plus the control block) |
| Timer period | 1 to `UINT32_MAX` ms |
| Static thread stack | at least `PTHREAD_STACK_MIN`, page-aligned |
| `calloc` | `count * size` up to `0xFFFFFFFF` (and `SIZE_MAX`) |
| `sleep_ms` | `0xFFFFFFFF` ms at most (about 49.7 days); never forever |

## Tests

`tests/test_rtosal_threads.c` runs the host's adapter under real threads: this one on Linux and
macOS, the Win32 one on Windows. It uses objects the helpers made, and ends with
`<n> checks, 0 failures` when it passes. What it checks:

- **R01-R07, the lock, the wake and the wait:** the lock excludes (four threads, an exact
  total, on a mutex in static memory and on one from the heap), a wake before the wait, no
  wake (false after its time), a wait of 0 blocks for a moment, wakes don't pile up, a wake
  from another thread, NULL handles.
- **R08:** every creation helper of the lock and the wake.
- **R09-R12, queues:** first in first out, peek, count, reset, the size limits, each kind
  of timeout, four producers and one consumer with an exact sum, the queue wake.
- **R13-R16, threads:** the entry and its argument, join (twice, and two joiners at once),
  `self()`, priorities, delete of a running thread (`false`, then `true` after join), delete
  and join from inside the thread, NULL handles; suspend and resume on Win32.
- **R17-R20:** the timed lock (a raw `pthread_mutex_t` or `SRWLOCK` is refused), the
  recursive mutex, semaphores, and R01 again on a recursive mutex.
- **R21, time:** `time_ms` and `time_ms64` agree, never go back and follow a 200 ms sleep;
  the wrap rule across 2^32; OpenRTOSAL's internal tick arithmetic on synthetic inputs
  (`tests/time_math_cases.h`).
- **R22-R23, event flags:** set, get, clear; any, all and clear waits and what they report; a
  failed all-and-clear poll clears nothing; timeouts; waiters woken by other threads; delete
  `false` while they wait.
- **R24-R25, timers:** a one-shot runs once (and stays stopped after a longer `set_period`), a
  periodic one repeats and is never early, no call after `stop` (which waits for a call in
  flight), `set_period` on running and stopped timers, delete `false` from the callback, no
  call after delete.
- **R26, thread flags:** waits woken by the main thread, a second wait for bits already set,
  an all-and-clear poll with half the bits that leaves them set, a timeout, `false` and 0 in a
  thread OpenRTOSAL didn't create.
- **R27, memory pools:** every block handed out once, aligned and apart, then NULL; foreign
  and misaligned pointers refused; an alloc woken by a free; delete `false` while it waits.
- **R28:** a wake adapter as a timer callback, and the gate macros (checked when compiled).
- **R29, threads nobody joins:** 100 run with their argument, see `self()` NULL and no
  thread flags, and end leaving nothing behind (the `sanitize` preset's leak check); a set
  stack size; a NULL entry and a bad priority refused; on Linux, with the main thread under
  `SCHED_BATCH`, a detached and a heap thread at its own priority start (inherited).
- **R30, calloc and free:** zeroed, also memory used before; counts and sizes of 0 and
  products above 32 bits give NULL; `free(NULL)`.
- **R31, sleep:** 0 returns at once; 50 ms is never under 50 ms on `time_ms64`.
- **R32, Win32:** the semaphore's, queue's and event flags' timeouts and the sleep are never
  early on the performance counter, in microseconds; a 64 MiB stack (detached and heap
  threads) is reserved, not committed; a thread asked for 16 KiB of stack can still use
  512 KiB.
- **R33, a contended mutex:** 8 threads lock and unlock one recursive mutex 50,000 times
  each. The total must be exact, and it must take under 5 s (0.6.0's POSIX mutex took about
  10 s).
- **R34, timed locks wake:** a 10 s timed lock must return soon after the holder unlocks at
  100 ms, not at its deadline. Then 8 threads share one mutex 5,000 times each, half with
  30 s timed locks and half waiting forever: an exact total, no failed lock, under 20 s.
- **R35, short holds:** in 30 rounds, one thread keeps calling unlock (not the owner) and
  delete (refused) while a 2 s timed lock waits. The timed lock must still get the mutex soon
  after its holder frees it, and no delete may go through. 0.6.1 failed it where timed locks
  use the condition variable: a lock then took its whole 2 s.
- **R36, the last user deletes:** in 1,000 rounds one thread unlocks the mutex while another
  waits for it. That one locks, unlocks and deletes it, then makes its memory page
  inaccessible, so an unlock that still touched the mutex crashes. On Windows and Linux both
  threads run on one processor, and the waiter runs the moment the release wakes it (Linux:
  the unlocking thread is `SCHED_IDLE`; Windows: priorities). Even rounds wait forever, odd
  ones with a timeout. 0.6.2 crashed in it on Win32 and where timed locks use the condition
  variable.

A C++ file compiles the host header's helpers, hooks, queue wake and thread entry with no
casts, a wake as a timer callback, the event-flag, timer and pool handles, a detached thread
with a C++ entry, calloc, free and sleep.

```sh
cmake --preset desktop
cmake --build --preset desktop
ctest --preset desktop
```

On Linux, ctest also runs two more:

- `test_rtosal_threads_condvar`, the host test built with `RTOSAL_PTHREAD_MUTEX_CLOCKLOCK=0`,
  so the timed lock on a condition variable (macOS's, and other C libraries') runs here too.
- `tests/test_rtosal_mutex_cap.c`. It wraps the pthread mutex calls (GNU ld's `--wrap`) to
  give one mutex a limit of 16 recursive locks, as macOS has one of 65,535, and checks the
  lock and the unlock at that limit.

On Linux, macOS or WSL the `sanitize` preset runs the host test under AddressSanitizer and
UndefinedBehaviorSanitizer. ThreadSanitizer (on a WSL kernel with high ASLR entropy, run it
under `setarch $(uname -m) -R` as here):

```sh
gcc -std=c99 -g -O1 -fsanitize=thread -DRTOSAL_PTHREAD_MUTEX_CLOCKLOCK=0 -Isrc tests/test_rtosal_threads.c src/rtosal_pthread.c -lpthread -o tsan
setarch $(uname -m) -R ./tsan
```

Build it with `RTOSAL_PTHREAD_MUTEX_CLOCKLOCK=0`, as here. GCC 13's ThreadSanitizer has no
interceptor for `pthread_mutex_clocklock()`, so without the definition it doesn't see a timed
lock that waited take the mutex, and reports false data races after it (in R34). With that
call sent through `pthread_mutex_timedlock()`, which it does intercept, it reports none.

The macOS code path (relative waits) runs on Linux too, built with `-D__APPLE__` and
`tests/apple_on_linux`, a stand-in for macOS's `pthread_cond_timedwait_relative_np()`
([Not tested here](#not-tested-here) has the command).

A cross build for Linux (on Linux or WSL), configured and built with the host's CMake and
`aarch64-linux-gnu-gcc`, must make the `pthread` target and build the host test. QEMU's user
mode runs the ARM binaries on an x86 host:

```sh
cmake -S . -B build/aarch64 -G Ninja -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++
cmake --build build/aarch64
qemu-aarch64-static -L /usr/aarch64-linux-gnu build/aarch64/test_rtosal_threads
qemu-aarch64-static -L /usr/aarch64-linux-gnu build/aarch64/test_rtosal_mutex_cap
```

## Not tested here

The adapter runs on Linux ([Tests](#tests)): the `desktop` and `sanitize` presets, and
ThreadSanitizer; and a cross build for arm64 Linux, run under QEMU. Not run:

- **macOS itself:** its code path (relative waits on condition variables without a clock
  attribute, for the timers and the mutex's timed lock too) runs on Linux, built
  with `-D__APPLE__` and a stand-in for macOS's `pthread_cond_timedwait_relative_np()`; no
  real macOS:

  ```sh
  gcc -std=c99 -D__APPLE__ -include tests/apple_on_linux/relative_wait.h -Isrc -Itests tests/test_rtosal_threads.c src/rtosal_pthread.c tests/apple_on_linux/relative_wait.c -pthread -o apple
  ./apple
  ```

- **Other POSIX systems** (the BSDs, others), and real-time policies (`SCHED_FIFO`,
  `SCHED_RR`).
