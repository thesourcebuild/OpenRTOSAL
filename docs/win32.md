# Win32

The Win32 adapter (`rtosal_win32.h`, `rtosal_win32.c`) runs OpenRTOSAL on Windows with Win32
threads. The lock is OpenRTOSAL's own mutex (with a timed lock, and a recursive variant), and
the wake is an auto-reset event with its wait. The semaphores, queues, event flags, timers and
memory pools are OpenRTOSAL's own too, built on SRW locks and condition variables. Threads
are Windows threads with a record of OpenRTOSAL's, which also holds the thread's flags. Most
objects are created in memory you give (`_create_static`) or with `malloc()`
(`_create_heap`); the wake event and the threads come from Windows itself. This page has what
is particular to Win32; the rules every adapter shares are in the topic docs. Back to the
[README](../README.md).

## Setup

With CMake, link `rtosal_win32` (alias `OpenRTOSAL::win32`) from one compiled target:

```cmake
add_subdirectory(<OpenRTOSAL>)
target_link_libraries(app PRIVATE rtosal_win32)
```

The target exists in a Windows build, for the host itself or a cross build for Windows
(MinGW from Linux, say), with MSVC or MinGW. Without CMake, add `src/rtosal_win32.c` and
`src/` to the build. Nothing more is linked: threads come from the C runtime's
`_beginthreadex()`.

**Windows Vista or later.** The adapter uses Vista's API: SRW locks, condition variables,
`InitOnceExecuteOnce()` and `GetThreadId()`. A build that defines `_WIN32_WINNT` must give it
`0x0600` or above.

The header includes `<stddef.h>`, `<windows.h>` and `rtosal.h`. There is nothing to
configure: no build-wide `RTOSAL_*` definition. Every feature is declared on every Win32
build.

## What's available

Every gate is defined, as 0 or 1. A function whose gate is 0 isn't declared (README,
"Adapters"). The lock, the wake, mutexes, semaphores, queues and threads have no gate: their
functions are always declared.

| Gate | Value | Declares |
|---|---|---|
| `RTOSAL_WIN32_HAS_TIME_MS`, `RTOSAL_WIN32_HAS_TIME_MS64` | 1 | `time_ms`, `time_ms64` |
| `RTOSAL_WIN32_HAS_EVENT_FLAGS`, `RTOSAL_WIN32_HAS_EVENT_FLAGS_STATIC`, `RTOSAL_WIN32_HAS_EVENT_FLAGS_HEAP` | 1 | the event-flag calls, `_create_static` / `_delete_static` and `_create_heap` / `_delete_heap` |
| `RTOSAL_WIN32_HAS_TIMER`, `RTOSAL_WIN32_HAS_TIMER_STATIC`, `RTOSAL_WIN32_HAS_TIMER_HEAP` | 1 | the timer calls and both kinds of helper |
| `RTOSAL_WIN32_HAS_THREAD_FLAGS` | 1 | `thread_flags_set` |
| `RTOSAL_WIN32_HAS_THREAD_FLAGS_SELF` | 1 | `thread_flags_wait`, `_clear`, `_get` |
| `RTOSAL_WIN32_HAS_POOL`, `RTOSAL_WIN32_HAS_POOL_STATIC`, `RTOSAL_WIN32_HAS_POOL_HEAP` | 1 | the pool calls and both kinds of helper |
| `RTOSAL_WIN32_HAS_THREAD_DETACHED` | 1 | `thread_create_detached` |
| `RTOSAL_WIN32_HAS_CALLOC` | 1 | `calloc`, `free` |
| `RTOSAL_WIN32_HAS_SLEEP` | 1 | `sleep_ms` |
| `RTOSAL_WIN32_HAS_TIME_MS_FROM_ISR`, `RTOSAL_WIN32_HAS_EVENT_FLAGS_FROM_ISR`, `RTOSAL_WIN32_HAS_THREAD_FLAGS_FROM_ISR`, `RTOSAL_WIN32_HAS_POOL_FROM_ISR` | 0 | nothing |
| `RTOSAL_WIN32_HAS_SCHEDULER` | 0 | nothing: there is no scheduler to start |

A host has no interrupts, so no `_from_isr` function is declared, not even the semaphore's
give or the queue's send. Two helper pairs don't exist on Win32, because Windows makes the
object itself: the wake has only `rtosal_win32_wake_create_heap` /
`rtosal_win32_wake_delete_heap`, and threads only `rtosal_win32_thread_create_heap` /
`rtosal_win32_thread_delete_heap`.

The usable flag bits: `RTOSAL_WIN32_EVENT_FLAGS_BITS` and `RTOSAL_WIN32_THREAD_FLAGS_BITS`
are both `0xFFFFFFFF` (all 32 bits).

## Where each function may be called

Every function may be called from any thread, `main()`'s included, and none from an APC or a
signal handler (a host's nearest things to an interrupt).

| Functions (`rtosal_win32_` left out) | Any thread | A timer's callback |
|---|---|---|
| `thread_flags_wait`, `thread_flags_clear`, `thread_flags_get` | a thread OpenRTOSAL created, for itself; elsewhere `false` / 0 | no: `false` / 0 (the timer's thread isn't one OpenRTOSAL created) |
| the timer calls | yes | not by the shared rule; [Timers](#timers) says what they do there anyway |
| everything else | yes | yes |

`main()`'s thread and a timer's thread aren't threads OpenRTOSAL created:
`rtosal_win32_thread_self()` is NULL there.

## The lock, the wake and the wait

- **The lock**, `rtosal_win32_lock(mutex, take)`, takes an `rtosal_win32_mutex_t *` made by a
  helper ([Mutexes](#mutexes)). `take` true is
  `rtosal_win32_mutex_lock(mutex, RTOSAL_WAIT_FOREVER)`, false is
  `rtosal_win32_mutex_unlock(mutex)`. It returns `false` for NULL, an object that isn't a
  live mutex, a plain mutex its owner locks again, an unlock by a thread that doesn't hold it,
  or an error. `rtosal_win32_recursive_lock` is the same for a recursive mutex.
- **The wake**, `rtosal_win32_wake(event)`, is `SetEvent()` on the auto-reset event `HANDLE`
  the waiting thread waits on. It never waits. Wakes don't pile up: several before a wait end
  one wait. NULL does nothing. The event may come from `rtosal_win32_wake_create_heap()`
  (`CreateEventW()`, auto-reset, not signalled) or be any auto-reset event of yours; a
  manual-reset event would stay signalled, and every wait would return at once.
- **The wait**, `rtosal_win32_wait(event, ms)`, is `WaitForSingleObject()` with `ms` held to
  at least 1 and below `INFINITE`: `ms` 0 sleeps 1 ms, and there is no "forever":
  `0xFFFFFFFF` waits `0xFFFFFFFE` ms (about 49.7 days). It returns `true` when woken (the
  event resets itself); `false` for NULL, when the time ran out, or on an error.

A NULL wake makes the wait return at once, so a wait loop on it would spin: check the
create's result before handing the wake over.

```c
static rtosal_win32_mutex_t s_mutex;
HANDLE wake;

lib_set_lock(rtosal_win32_lock, rtosal_win32_mutex_create_static(&s_mutex));
wake = rtosal_win32_wake_create_heap();               /* an auto-reset event */
if (wake != NULL)                                     /* a NULL wake would make the wait spin */
{
  lib_set_wake(rtosal_win32_wake, wake);
  for (;;)                                            /* in the thread that waits */
  {
    (void)rtosal_win32_wait(wake, lib_poll());        /* until woken or the poll's time is up */
  }
}
```

Shared rules: [README](../README.md) ("The three functions") and
[CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

### Timeouts and the clocks

- **The other calls that wait** take `ms` too: `RTOSAL_NO_WAIT` (0) doesn't wait,
  `RTOSAL_WAIT_FOREVER` waits with no deadline (and never ends early), and any other value
  waits up to that many milliseconds, so up to `0xFFFFFFFE` ms (about 49.7 days). Unlike the
  wake's wait, they don't wait at 0: `rtosal_win32_queue_receive(q, &m, lib_poll())` returns at
  once when the poll returns 0.
- **Their clock is the performance counter**, the clock of `time_ms` ([Time](#time)), read in
  microseconds: each wait keeps its deadline there, and a wait that Windows ends before it
  (its timer ticks about every 15.6 ms, and a timed `SleepConditionVariableSRW()` can end a
  little early) waits again for the rest. So such a wait never ends before its time, and may
  end up to a timer tick late. This holds for the mutex, semaphore, queue, event-flag,
  thread-flag and pool waits, and for `rtosal_win32_sleep_ms`. The clock doesn't follow the
  wall clock. (Before 0.6.0 these waits measured against `GetTickCount64()`, and could end up
  to a tick early.)
- **Ends:** a wait whose deadline has passed checks once more whether what it waited for has
  come (a waiter that timed out may have taken the wake meant for it). A wait that ends in an
  error other than its timeout returns `false`.

## Creating objects

- **Static** (`_create_static(&storage)`): OpenRTOSAL's object set up in your storage, with
  `InitializeSRWLock()` and `InitializeConditionVariable()`, which can't fail. So the static
  creates of the mutex, the recursive mutex, the semaphore, the queue, the event flags and the
  pool give NULL only for bad arguments; the timer's also when its thread can't be made.
- **Heap** (`_create_heap()`): the same object in memory from `malloc()`. A queue and a pool
  take one `malloc()` for the control block and the items or blocks together. `_delete_heap`
  frees with `free()`.
- **From Windows:** the wake event (`CreateEventW()`, ended by `CloseHandle()`) and every
  thread (Windows makes its stack), so these have only the `_heap` pair.
- **Failure:** each create gives NULL and leaves nothing set up: what it allocated is freed.
- **The object check:** a mutex, a semaphore, a queue, event flags, a timer and a pool each
  start with a 4-byte value of their own, which every call reads (with `memcpy()`) before it
  uses the object, and which the delete clears. The values are never an SRW lock's state. A
  call on anything else returns `false`, NULL or 0: a raw `SRWLOCK`, another kind of
  OpenRTOSAL object, or an object after its `_delete_static`. So
  `rtosal_win32_mutex_t m = SRWLOCK_INIT;` compiles but isn't a working lock. This holds in
  practice, not by guarantee (those bytes could hold any value), and only while the memory
  exists: a call after `_delete_heap` is a use-after-free. The wake and the thread record have
  no such value.
- **Delete** returns `false` while a thread waits on the object (a mutex: also while it is
  held), and then changes nothing. An SRW lock and a condition variable need nothing ended,
  so otherwise `_delete_static` only clears the check value.
- **What must come from the helpers:** the mutex, the semaphore, the queue, the event flags,
  the timer and the pool, and the thread records from the thread helper. The wake may be any
  auto-reset event.

Shared rules: [CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

## Mutexes

- **An SRW lock inside:** `rtosal_win32_mutex_t` holds an SRW lock, which does the locking,
  the owner's thread id and its count of locks. A lock nobody else holds is one interlocked
  operation; a contended one waits in Windows' own queue. `rtosal_win32_recursive_mutex_t` is
  the same type, made by the recursive helpers. (Up to 0.6.0 the SRW lock only guarded the
  owner and the count, and every unlock woke a waiter through a condition variable: 8 threads
  sharing one mutex took about 7 times as long.)
- **Locked again by its owner:** a plain mutex returns `false` at once, with no deadlock. A
  recursive one counts the owner's locks, up to `UINT32_MAX` (one more returns `false`), and
  each lock needs its own unlock.
- An unlock by a thread that doesn't hold the mutex returns `false`.
- **The owner is kept by thread id,** and Windows reuses the id of a thread that has exited.
  So a mutex left locked by a thread that exited may look owned by a newer thread with its id.
- **No priority inheritance.**
- **The timed lock:** an SRW lock has no timed acquire, so a timed lock that has to wait
  sleeps on a condition variable in the mutex, and an unlock that frees the mutex wakes one
  such waiter, which tries again. A refused delete holds the SRW lock for a moment, so it
  wakes one too. Its deadline is on the performance counter
  ([Timeouts and the clocks](#timeouts-and-the-clocks)). A lock with `RTOSAL_WAIT_FOREVER`
  waits in `AcquireSRWLockExclusive()`.
- Delete returns `false` while the mutex is held or a thread waits on it.
  The mutex counts its waiting threads for that.
- **Deleting right after an unlock is safe:** a thread may lock, unlock and delete the mutex,
  and free its memory, while the unlock of the thread before it is still returning. For that,
  the unlock that frees the mutex releases the SRW lock while it holds a second SRW lock in
  the mutex, in shared mode, and delete takes that one too. It costs about 15 ns per unlock.
  (0.6.1 and 0.6.2 read the mutex after releasing it, and could crash there.)

```c
static rtosal_win32_mutex_t s_m;
rtosal_win32_mutex_t *m = rtosal_win32_mutex_create_static(&s_m);

if (rtosal_win32_mutex_lock(m, 100U))                       /* up to 100 ms */
{
  /* ... */
  (void)rtosal_win32_mutex_unlock(m);
}
```

Shared rules: [MUTEXES.md](../MUTEXES.md) ("The host mutex").

## Semaphores

- **OpenRTOSAL's own** (a Win32 semaphore can't report its count): a count and a maximum under
  an SRW lock, and a condition variable that is woken when the count goes up.
- `max` may be 1 to `UINT32_MAX`. A NULL storage, `max` 0 or `initial` above `max` gives NULL.
- A give at the maximum returns `false` and changes nothing.
- Delete returns `false` while a thread waits on the semaphore.
- Every call first checks a marker in the semaphore's first 4 bytes. So a semaphore ended with
  `_delete_static` is refused (`false`, count 0). After `_delete_heap` the memory is gone.

Shared rules: [SEMAPHORES.md](../SEMAPHORES.md).

## Queues

- **OpenRTOSAL's own ring:** the control block (`rtosal_win32_queue_t`) and a buffer of
  `length` items of `item_size` bytes, copied in and out with `memcpy()`, first in first out.
  An SRW lock guards the ring, with one condition variable for "not empty" and one for "not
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

**The queue wake**, `rtosal_win32_queue_wake(arg)`, sends `arg->item` to `arg->queue` with
`RTOSAL_NO_WAIT`, and does nothing for a NULL `arg`, queue or item. It drops the item when the
queue is full, so queue wakes pile up only to the queue's length. Keep the
`rtosal_win32_queue_wake_t` and its item alive while a library holds the hook, and treat any
item received as a reason to poll:

```c
static rtosal_win32_queue_wake_t s_qwake;

s_qwake.queue = q;
s_qwake.item = &s_poll_msg;
lib_set_wake(rtosal_win32_queue_wake, &s_qwake);
for (;;)                                              /* in the thread that polls */
{
  if (rtosal_win32_queue_receive(q, &msg, lib_poll()))
  {
    /* ... handle msg, unless it is the poll's ... */
  }
}
```

Shared rules: [QUEUES.md](../QUEUES.md).

## Threads

- **Heap only:** `rtosal_win32_thread_create_heap` takes the record (`rtosal_win32_thread_t`,
  the handle) from `malloc()`, and the thread from the C runtime's `_beginthreadex()`, so the
  thread may use the C library. Windows makes the stack, as a reservation
  (`STACK_SIZE_PARAM_IS_A_RESERVATION`): Windows commits its pages only as the stack grows
  into them, so a large `stack_bytes` costs address space, not memory. The reservation is
  `stack_bytes`, but never less than the program's default reserve (its executable's
  `SizeOfStackReserve`: 1 MiB with MSVC's linker, 2 MiB with MinGW's), so a small
  `stack_bytes` still leaves the stack the room it had before 0.6.0, when `stack_bytes` was
  the initial commit; it is rounded up to 64 KiB. 0 takes the program's default.
- **The record** holds the thread's `HANDLE`, the entry and its argument, a cancel mark, and
  the thread's flags with an SRW lock and a condition variable of their own
  ([Thread flags](#thread-flags)).
- **Start:** the thread is created suspended, its priority set, then resumed. If the priority
  or the resume fails, the thread is let run only to return at once (the cancel mark), and
  create gives NULL.
- **Priorities** are the seven documented `THREAD_PRIORITY_` values, from
  `THREAD_PRIORITY_IDLE` to `THREAD_PRIORITY_TIME_CRITICAL`, relative to the process's
  priority class. Any other value gives NULL, or `false` from
  `rtosal_win32_thread_set_priority` (`SetThreadPriority()`).
- **The name is ignored.**
- **`rtosal_win32_thread_self()`** reads a TLS slot that the thread's start sets. It is NULL
  in a thread OpenRTOSAL didn't create (`main()`'s, a timer's), and in the rare thread whose
  slot couldn't be set (`TlsSetValue()` failed). If no TLS index can be allocated at all,
  creates give NULL and `self()` NULL.
- **Join** waits on the thread's handle (`WaitForSingleObject()`). Joining yourself returns
  `false`: the call compares the caller's id with the id of the record's handle
  (`GetThreadId()`), so this holds even where `self()` is NULL.
- **Delete** works once the thread has ended: it closes the handle and frees the record. A
  Windows thread can't be stopped safely, so delete returns `false`, and releases nothing,
  while the thread runs and when called from the thread itself.
- **Suspend** returns once the thread has really stopped: `SuspendThread()` only asks, so it
  then reads the thread's context (`GetThreadContext()`), which waits; if that fails, the
  suspend is undone and the call returns `false`. Suspends nest: each needs its own resume. A
  thread suspended while it holds a lock, even the C runtime's heap lock, deadlocks whoever
  needs that lock next.
- **Resume** (`ResumeThread()`) undoes one suspend. Resuming a thread that isn't suspended
  returns `true` and does nothing.
- **A thread nobody joins**, `rtosal_win32_thread_create_detached(stack_bytes, entry, arg,
  priority, name)`, starts as a heap thread does (suspended, its priority set, then resumed;
  its stack reserved as above), then closes its handle at once. It has no record: its entry
  and argument travel in a small block from `malloc()`, with the cancel mark, which the new
  thread frees before it runs the entry (and the creator frees if the priority or the resume
  failed, once the thread has returned). `true` if it started. When the entry returns the
  thread ends and Windows frees it. `rtosal_win32_thread_self()` is NULL in it, and it has no
  thread flags. It needs no TLS index.

```c
rtosal_win32_thread_t *t = rtosal_win32_thread_create_heap(0U, worker, &ctx,
                                                           THREAD_PRIORITY_NORMAL, NULL);

if ((t != NULL) && rtosal_win32_thread_join(t))       /* waits until worker() returned */
{
  (void)rtosal_win32_thread_delete_heap(t);
}
```

Shared rules: [THREADS.md](../THREADS.md).

## Time

- `rtosal_win32_time_ms64()` reads `QueryPerformanceCounter()` and
  `QueryPerformanceFrequency()` as microseconds, `c / f * 10^6 + (c % f) * 10^6 / f` (which
  can't overflow, where `c * 10^6 / f` could), divided by 1000: the same count as
  `c / f * 1000 + (c % f) * 1000 / f`. Its resolution is 1 ms (the counter is far finer); its
  origin is arbitrary (about the boot); it never goes back and isn't a calendar time. It is 0
  if the counter can't be read, which doesn't happen on Windows XP or later.
- `rtosal_win32_time_ms()` is the low 32 bits of the same count, so it wraps every 2^32 ms
  (about 49.7 days); compare with `(uint32_t)(now - start) >= period`.
- The waits use the same counter, in microseconds
  ([Timeouts and the clocks](#timeouts-and-the-clocks)).
- Any thread.
- **Sleep:** `rtosal_win32_sleep_ms(ms)` calls `Sleep()` until the performance counter has
  passed `ms` (a `Sleep()` may end a little early), so it sleeps at least `ms`, and up to a
  timer tick more. 0 calls nothing; `0xFFFFFFFF` is `Sleep(INFINITE)`: forever. Any thread.

Shared rules: [TIME.md](../TIME.md).

## calloc and free

`rtosal_win32_calloc(count, size)` is the C runtime's `calloc()`, and `rtosal_win32_free(p)`
its `free()` (NULL does nothing). It gives NULL for a count or size of 0, and for a product
above `0xFFFFFFFF` (or `SIZE_MAX`), checked before `calloc()` is called; else NULL when there
is no memory. Any thread.

## Event flags

- **OpenRTOSAL's own:** `rtosal_win32_event_flags_t` holds 32 bits under an SRW lock, and a
  condition variable. The static create gives NULL only for a NULL storage; the heap create
  when `malloc()` fails.
- **Set** ORs the bits in and wakes every waiter (`WakeAllConditionVariable()`); each waiter
  checks its own bits. **Clear** clears them. Both return `false` for `bits` 0. **Get** gives
  the bits set now.
- **The wait** returns `true` when any (`RTOSAL_FLAGS_ANY`) or all (`RTOSAL_FLAGS_ALL`) of
  `bits` are set, with `*got` = the bits among `bits` that were set at that moment; `*got` is
  0 on `false`, and `got` may be NULL. `false` for NULL, flags that aren't live, `bits` 0, or a
  `mode` with any bit other than `RTOSAL_FLAGS_ALL` and `RTOSAL_FLAGS_CLEAR`.
- **`RTOSAL_FLAGS_CLEAR`:** the waiter clears the bits it waited for as it takes them,
  atomically. With several waiters on the same bits, only the first through takes them; the
  others wait on. A wait that fails (its time ran out, or a `RTOSAL_NO_WAIT` poll) clears
  nothing: an `RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR` poll that finds half the bits set leaves
  them set.
- Timeouts on the performance counter
  ([Timeouts and the clocks](#timeouts-and-the-clocks)). Delete returns `false` while a thread
  waits.

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Timers

- **One thread per timer:** `_create_static` and `_create_heap` start a thread of the timer's
  own (`_beginthreadex()`, the default stack size), and delete waits for it to end and closes
  its handle. So each timer costs a thread, from create to delete; the static create puts only
  the record in your storage. Create gives NULL, with nothing left set up, if the thread can't
  be made.
- **Where the callback runs:** in the timer's thread, so one timer's calls never overlap.
  That thread isn't one OpenRTOSAL created: `rtosal_win32_thread_self()` is NULL there, and
  the thread-flag calls on the calling thread return `false` / 0. The callback may call
  anything that doesn't wait long; a long call delays the timer's next ones.
- **Deadlines:** the thread sleeps on the timer's condition variable for the time left to an
  absolute deadline on `rtosal_win32_time_ms64()`'s clock (the performance counter); it
  doesn't poll. Windows' timer resolution (about 15.6 ms, unless an application raises it
  with `timeBeginPeriod()`) can make a call late by up to a tick. A call is never early.
- **Periodic:** the next deadline is the last one plus the period, so after a late call the
  missed calls follow back to back, and the average rate stays exact. **One-shot:** it is
  marked stopped just before its call, so `rtosal_win32_timer_is_active` reads `false` already
  during the call.
- **Start** starts a stopped timer or restarts a running one: the next call is a period from
  now. **Set period:** a running timer restarts from now with the new period; a stopped one
  (also a one-shot that has run) stays stopped and uses it at its next start. Periods are 1
  to `UINT32_MAX` ms; 0 gives NULL or `false`.
- **`is_active` is exact:** it reads the state under the timer's lock.
- **Stop waits for a call in flight**, even when the state already reads stopped (a
  one-shot's, during its call), so once stop returns no call runs. Stopping a stopped timer
  returns `true`. From the timer's own callback, stop stops it without waiting (it can't wait
  for itself).
- **Delete** marks the timer deleted, wakes its thread, waits for it
  (`WaitForSingleObject()`) and closes its handle: it waits for a call in flight, and after
  `true` nothing uses the storage. It returns `false`, changing nothing, when called from the
  timer's own callback and while another thread waits in stop. Once delete has started,
  start, stop, set period and is-active return `false`.
- **Deadlock:** stop and delete wait for the callback, so calling them while holding a lock
  the callback takes deadlocks.
- Start, stop, set period and is-active take the timer's lock, so here calls on one timer
  don't overlap. Don't rely on that: the shared rule still says they mustn't.

Shared rules: [TIMERS.md](../TIMERS.md).

## Thread flags

- Only threads OpenRTOSAL created have thread flags: they live in the thread's record, with an
  SRW lock and a condition variable of their own (join waits on the thread's handle instead).
- `rtosal_win32_thread_flags_set(t, bits)` may be called from any thread, a timer's callback
  included, and a thread may set its own. It returns `false` for NULL or `bits` 0, and works
  on a thread that has ended but isn't deleted yet. The handle must be a live record: there is
  no object check.
- `rtosal_win32_thread_flags_wait`, `_clear` and `_get` act on the calling thread, found with
  `rtosal_win32_thread_self()`. They return `false` or 0 in a thread OpenRTOSAL didn't create
  (`main()`'s, a timer's).
- The wait works as the event-flags wait above: `*got`, `RTOSAL_FLAGS_CLEAR`, and a failed
  wait clears nothing. A wait without `RTOSAL_FLAGS_CLEAR` leaves the bits set, so a second
  wait for them is `true` at once.

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Memory pools

- **OpenRTOSAL's own:** `rtosal_win32_pool_t` keeps a free list in the free blocks' first
  bytes (read and written with `memcpy()`), so there is no overhead per block.
- **Alignment:** a static pool's buffer is an array of `rtosal_win32_pool_word_t` (a union of
  `uint64_t` and `void *`). `RTOSAL_WIN32_POOL_ALIGN` is that union's alignment: 8 on Windows,
  x86 and x64. Every block is aligned to it.
  `RTOSAL_WIN32_POOL_ALIGN` is a `uint32_t`.
- **Sizes:** `RTOSAL_WIN32_POOL_STRIDE(block_size)` is a block's place in the pool:
  `block_size` raised to at least `sizeof(void *)` (a free block holds the next) and rounded
  up to `RTOSAL_WIN32_POOL_ALIGN`. `RTOSAL_WIN32_POOL_WORDS(block_size, count)` is the
  buffer's length in words, a `uint32_t` constant expression usable as an array length.
- **Static create** gives NULL for a NULL storage or buffer, `block_size` or `count` 0, a
  buffer not aligned to `RTOSAL_WIN32_POOL_ALIGN`, `buffer_words` short of
  `RTOSAL_WIN32_POOL_WORDS()`, or a stride times `count` above `UINT32_MAX` bytes.
- **Heap create** is one `malloc()`: the control block, rounded up to the alignment, then the
  blocks (`malloc()` aligns for any type). NULL as the static create, or when the total is
  above `UINT32_MAX` bytes.
- **Alloc** waits up to `ms`, on the performance counter
  ([Timeouts and the clocks](#timeouts-and-the-clocks)). Blocks are handed out most recently
  freed first.
- **Free** is checked before use: `false` for NULL, a pointer outside the pool's buffer or not
  on a block's start (compared as integers), and also when every block is already free. That
  catches some double frees; a double free is still undefined. A free wakes one waiting alloc.
- **Available** is the number of free blocks now.
- **Delete** is allowed with blocks still out (they become invalid), and returns `false` while
  a thread waits in alloc.

```c
#define MSG_BLOCKS 8U

static rtosal_win32_pool_t s_pool;
static rtosal_win32_pool_word_t s_blocks[RTOSAL_WIN32_POOL_WORDS(sizeof(struct msg), MSG_BLOCKS)];
rtosal_win32_pool_t *p = rtosal_win32_pool_create_static(
    &s_pool, s_blocks, RTOSAL_WIN32_POOL_WORDS(sizeof(struct msg), MSG_BLOCKS),
    sizeof(struct msg), MSG_BLOCKS);
```

Shared rules: [POOLS.md](../POOLS.md).

## Limits

| What | Limit |
|---|---|
| A call that waits (`ms`) | `RTOSAL_NO_WAIT`: no wait; `RTOSAL_WAIT_FOREVER`: no deadline; otherwise 1 to `0xFFFFFFFE` ms (about 49.7 days), on the performance counter: never early, up to a timer tick (about 15.6 ms) late |
| `rtosal_win32_wait` | 1 to `0xFFFFFFFE` ms (`0xFFFFFFFF` waits `0xFFFFFFFE`); never forever |
| Time | 1 ms resolution; `time_ms` wraps every 2^32 ms |
| Event-flag and thread-flag bits | all 32 |
| Recursive mutex depth | `UINT32_MAX` |
| Semaphore `max` | `UINT32_MAX` |
| Queue | `item_size * length` within `UINT32_MAX` (heap: plus the control block) |
| Pool | stride times `count` within `UINT32_MAX` bytes (heap: plus the control block) |
| Timer period | 1 to `UINT32_MAX` ms; a call may be late by up to Windows' timer tick |
| Thread priority | the seven documented `THREAD_PRIORITY_` values |
| Thread stack | reserved: at least the program's default reserve, at most `UINT_MAX` bytes |
| `calloc` | `count * size` up to `0xFFFFFFFF` (and `SIZE_MAX`) |
| `sleep_ms` | never early; `0xFFFFFFFF` sleeps forever |

## Not tested here

The adapter runs in `tests/test_rtosal_threads.c` on 64-bit Windows, built with MSVC (the
`desktop` preset, `/W4 /WX`) and with MinGW-w64 GCC (x86_64).
[POSIX threads: Tests](posix.md#tests) lists what it checks; R32 is Win32's own. Not run:

- **32-bit (x86) builds.**
- **Older Windows:** the adapter needs Vista's API, but runs only on current Windows here.
- **A raised timer resolution** (`timeBeginPeriod()`).
