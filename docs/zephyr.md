# Zephyr

The Zephyr adapter (`rtosal_zephyr.h`, `rtosal_zephyr.c`) is built on Zephyr's own kernel
objects: the lock is a `k_mutex`, the wake a `k_sem` with limit 1, semaphores are `k_sem`,
queues `k_msgq`, threads `k_thread`, event flags and thread flags `k_event`, timers `k_timer`
and memory pools `k_mem_slab`; time comes from the kernel's uptime. Each object is created in
memory you give (`_create_static`) or in Zephyr's system heap (`_create_heap`). This page has
what is particular to Zephyr; the rules every adapter shares are in the topic docs. Back to the
[README](../README.md).

## Setup

In the application's `CMakeLists.txt`:

```cmake
target_sources(app PRIVATE <OpenRTOSAL>/src/rtosal_zephyr.c)
target_include_directories(app PRIVATE <OpenRTOSAL>/src)
```

The header includes `<stddef.h>`, `<zephyr/kernel.h>`, `<zephyr/version.h>` and then
`rtosal.h`.

The lock, the wake and its wait, mutexes, semaphores, queues, static threads, time and static
memory pools need no Kconfig option. The rest:

| Kconfig | What it gives |
|---|---|
| The system heap: `CONFIG_KERNEL_MEM_POOL` and a heap size above 0 (below) | every `_create_heap` helper and its `_delete_heap` |
| `CONFIG_DYNAMIC_THREAD` (Zephyr marks it experimental; it needs `CONFIG_THREAD_STACK_INFO`), a source of stacks (`CONFIG_DYNAMIC_THREAD_ALLOC`, or `CONFIG_DYNAMIC_THREAD_POOL_SIZE` above 0), and the system heap | the heap thread |
| `CONFIG_THREAD_CUSTOM_DATA` | `rtosal_zephyr_thread_self`, and the thread-flag calls on the calling thread |
| `CONFIG_THREAD_NAME` | thread names are kept |
| `CONFIG_EVENTS` (not on by default), on Zephyr 4.3 or later | event flags and thread flags |
| `CONFIG_SYS_CLOCK_EXISTS` (on by default where there is a system timer) | timers |
| `CONFIG_KERNEL_MEM_POOL` | a queue's `_delete_static` can see a waiting thread ([Queues](#queues)) |
| `CONFIG_TIMEOUT_64BIT` (on by default) | off: waits and timer periods are capped ([Limits](#limits)) |

The heap's size is Zephyr's `K_HEAP_MEM_POOL_SIZE`: the larger of `CONFIG_HEAP_MEM_POOL_SIZE`
and the sizes subsystems ask for (`CONFIG_HEAP_MEM_POOL_ADD_SIZE_*`), so a subsystem can bring
the heap with `CONFIG_HEAP_MEM_POOL_SIZE` 0. The heap helpers exist when it is above 0.

**Versions:** event flags and thread flags need Zephyr 4.3 or later (`k_event_wait_safe()`).
Timers on SMP (`CONFIG_SMP`) need Zephyr 4.5.1 or later: before it, `k_timer_stop()` can lose
a race with an expiry on another CPU, so the timers aren't declared there. On one CPU timers
work on earlier versions too.

## What's available

Every gate is defined, as 0 or 1. A function whose gate is 0 isn't declared (README,
"Adapters"). The lock, the wake, mutexes, semaphores and queues have no gate: their functions
and static helpers are always declared.

| Gate | 1 when | Declares |
|---|---|---|
| `RTOSAL_ZEPHYR_HAS_HEAP` | `K_HEAP_MEM_POOL_SIZE` above 0 | the `_create_heap` and `_delete_heap` of mutexes, recursive mutexes, the wake, semaphores, queues and pools |
| `RTOSAL_ZEPHYR_HAS_THREAD`, `RTOSAL_ZEPHYR_HAS_THREAD_STATIC`, `RTOSAL_ZEPHYR_HAS_THREAD_PRIORITY` | always | `thread_create_static`, `thread_delete_static`, `thread_join`, `thread_set_priority`, `thread_suspend`, `thread_resume` |
| `RTOSAL_ZEPHYR_HAS_THREAD_HEAP` | the heap, `CONFIG_DYNAMIC_THREAD`, and `CONFIG_DYNAMIC_THREAD_ALLOC` or `CONFIG_DYNAMIC_THREAD_POOL_SIZE` above 0 | `thread_create_heap`, `thread_delete_heap` |
| `RTOSAL_ZEPHYR_HAS_THREAD_SELF` | `CONFIG_THREAD_CUSTOM_DATA` | `thread_self` |
| `RTOSAL_ZEPHYR_HAS_TIME_MS`, `RTOSAL_ZEPHYR_HAS_TIME_MS64`, `RTOSAL_ZEPHYR_HAS_TIME_MS_FROM_ISR` | always | `time_ms`, `time_ms64`, `time_ms_from_isr` |
| `RTOSAL_ZEPHYR_HAS_EVENT_FLAGS`, `RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_STATIC`, `RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_FROM_ISR` | `CONFIG_EVENTS` and Zephyr 4.3.0 or later | `event_flags_create_static`, `_delete_static`, `_set`, `_set_from_isr`, `_clear`, `_get`, `_wait` |
| `RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_HEAP` | event flags and the heap | `event_flags_create_heap`, `_delete_heap` |
| `RTOSAL_ZEPHYR_HAS_THREAD_FLAGS`, `RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_FROM_ISR` | `CONFIG_EVENTS` and Zephyr 4.3.0 or later | `thread_flags_set`, `thread_flags_set_from_isr` |
| `RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_SELF` | thread flags and `CONFIG_THREAD_CUSTOM_DATA` | `thread_flags_wait`, `_clear`, `_get` |
| `RTOSAL_ZEPHYR_HAS_TIMER`, `RTOSAL_ZEPHYR_HAS_TIMER_STATIC` | `CONFIG_SYS_CLOCK_EXISTS`, and not `CONFIG_SMP` before Zephyr 4.5.1 | `timer_create_static`, `_delete_static`, `_start`, `_stop`, `_set_period`, `_is_active` |
| `RTOSAL_ZEPHYR_HAS_TIMER_HEAP` | timers and the heap | `timer_create_heap`, `_delete_heap` |
| `RTOSAL_ZEPHYR_HAS_POOL`, `RTOSAL_ZEPHYR_HAS_POOL_STATIC`, `RTOSAL_ZEPHYR_HAS_POOL_FROM_ISR` | always | `pool_create_static`, `_delete_static`, `_alloc`, `_alloc_from_isr`, `_free`, `_free_from_isr`, `_available` |
| `RTOSAL_ZEPHYR_HAS_POOL_HEAP` | the heap | `pool_create_heap`, `_delete_heap` |

The usable flag bits: `RTOSAL_ZEPHYR_EVENT_FLAGS_BITS` and `RTOSAL_ZEPHYR_THREAD_FLAGS_BITS`
are both `0xFFFFFFFF` (all 32 bits).

## Where each function may be called

A timer's callback runs in an interrupt on Zephyr ([Timers](#timers)), so the interrupt column
is also what a callback may call. Start-up code is code that runs before the kernel does
(`k_is_pre_kernel()`: the `PRE_KERNEL_1` and `PRE_KERNEL_2` init levels).

| Functions (`rtosal_zephyr_` left out) | Thread | Interrupt | Start-up code |
|---|---|---|---|
| `wake`, `queue_wake`, `queue_send_from_isr`, `semaphore_give`, `semaphore_give_from_isr` | yes | yes | no |
| `time_ms`, `time_ms64`, `time_ms_from_isr` | yes | yes | yes |
| `event_flags_set`, `_set_from_isr`, `_clear`, `_get`; `thread_flags_set`, `_set_from_isr` | yes | yes | no |
| `pool_alloc_from_isr`, `pool_free`, `pool_free_from_isr`, `pool_available` | yes | yes | no |
| `mutex_create_static`, `thread_create_static`, `event_flags_create_static` | yes | no | yes |
| `thread_flags_wait`, `_clear`, `_get` | an OpenRTOSAL thread, for itself | no: `false` / 0 | no |
| every timer function | yes | no: a delete there returns `false` | no |
| everything else: `lock`, `wait`, the mutex, semaphore and queue calls not named above, the other creates and deletes, the thread calls, `event_flags_wait`, `pool_alloc` | yes | no | no |

Before the kernel runs, `thread_join`, the thread deletes and `thread_set_priority` return
`false`, and `thread_self` returns NULL. A thread created in start-up code starts when the
kernel does.

## The lock, the wake and the wait

- **The lock**, `rtosal_zephyr_lock(mutex, take)`, takes an `rtosal_zephyr_mutex_t *` (a
  `k_mutex`). It is `rtosal_zephyr_mutex_lock(mutex, RTOSAL_WAIT_FOREVER)` or
  `rtosal_zephyr_mutex_unlock(mutex)`: `false` for NULL or when `k_mutex_lock()` /
  `k_mutex_unlock()` doesn't return 0. Threads only. A library that tests the lock when it is
  given one must get it from a thread, with the kernel running.
- **The wake**, `rtosal_zephyr_wake(wake)`, gives the wake object, a `k_sem` with count 0 and
  limit 1. `k_sem_give()` is allowed in an interrupt, so the same wake serves threads and
  interrupts. Wakes don't pile up: several before a wait end one wait.
- **The wait**, `rtosal_zephyr_wait(wake, ms)`, takes the `k_sem` with a finite timeout: `ms`
  rounded up to ticks, at least one tick, so `wait(wake, 0)` sleeps a tick. It has no
  "forever": `0xFFFFFFFF` is its longest finite wait. `true` when woken; `false` when the
  time ran out, and at once for NULL. Threads only.

Other calls that wait don't wait at 0: `rtosal_zephyr_queue_receive(q, &m, lib_poll())`
returns at once when the poll returns 0, where `rtosal_zephyr_wait(wake, 0)` sleeps a tick.

A NULL wake makes the wait return at once, so a wait loop on it would spin: check the
create's result before handing the wake over.

```c
static rtosal_zephyr_mutex_t s_mutex;
static rtosal_zephyr_wake_t s_wake;
rtosal_zephyr_wake_t *wake;

/* in the thread that waits */
lib_set_lock(rtosal_zephyr_lock, rtosal_zephyr_mutex_create_static(&s_mutex));
wake = rtosal_zephyr_wake_create_static(&s_wake);
if (wake != NULL)                                     /* a NULL wake would make the wait spin */
{
  lib_set_wake(rtosal_zephyr_wake, wake);
  for (;;)
  {
    (void)rtosal_zephyr_wait(wake, lib_poll());       /* until woken or the poll's time is up */
  }
}
```

Shared rules: [README](../README.md) ("The three functions") and
[CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

## Creating objects

- **Static** (`_create_static(&storage)`): Zephyr's own init call on your storage:
  `k_mutex_init()`, `k_sem_init()`, `k_msgq_init()`, `k_thread_create()`, `k_event_init()`,
  `k_timer_init()`, `k_mem_slab_init()`.
- **Heap** (`_create_heap()`): Zephyr's system heap, with `k_malloc()`, or `k_aligned_alloc()`
  for a record that needs more than a pointer's alignment (a thread, event flags, a timer, a
  pool); a heap thread's stack comes from `k_thread_stack_alloc()` ([Threads](#threads)). The
  heap helpers exist only with `RTOSAL_ZEPHYR_HAS_HEAP`. Each checks its arguments before it
  allocates, and gives back what it allocated when the create fails. `_delete_heap` frees with
  `k_free()`.
- **With `CONFIG_USERSPACE`** an object from `k_malloc()` isn't a kernel object, so the heap
  helpers are for kernel-mode threads only.
- **Nothing to end:** Zephyr keeps no list of mutexes, semaphores, event flags or memory
  slabs, and can't say whether a thread waits on them. So the `_delete_static` of the mutex,
  the wake, the semaphore, the event flags and the pool returns `true` (`false` only for NULL)
  without asking: end such an object only when no thread holds it or waits on it. The queue,
  the timer and the thread do end something ([Queues](#queues), [Timers](#timers),
  [Threads](#threads)).

Shared rules: [CREATING_OBJECTS.md](../CREATING_OBJECTS.md).

## Mutexes

- A `k_mutex` has priority inheritance and is always recursive: its owner may lock it again
  (`true`), and each lock needs its own unlock. The depth isn't checked for overflow.
- So a recursive mutex is the same object: `rtosal_zephyr_recursive_mutex_t` is the mutex type,
  and each `rtosal_zephyr_recursive_*` name is a real function that calls the plain one (each
  has an address, and `rtosal_zephyr_recursive_lock` is an `rtosal_lock_fn_t`).
- An unlock by a thread that doesn't hold the mutex (`-EPERM`), or of a mutex nobody holds
  (`-EINVAL`), returns `false`. Both are Zephyr's runtime checks (`CHECKIF`): with
  `CONFIG_ASSERT_ON_ERRORS` they assert instead, and with `CONFIG_NO_RUNTIME_CHECKS` they are
  skipped and the unlock goes ahead.
- `rtosal_zephyr_mutex_delete_static` has nothing to end, and returns `true`.
- Threads only; `rtosal_zephyr_mutex_create_static` also in start-up code.

Shared rules: [MUTEXES.md](../MUTEXES.md).

## Semaphores

- A `k_sem`, made with `k_sem_init(s, initial, max)`: `max` from 1 to `K_SEM_MAX_LIMIT`, and
  `initial` at most `max`; otherwise the create gives NULL.
- **Give at the limit:** Zephyr's `k_sem_give()` at the limit silently does nothing. So
  `rtosal_zephyr_semaphore_give` holds a lock of OpenRTOSAL's, one `k_spinlock` for all
  semaphores, around "count below the limit, then `k_sem_give()`", and returns `false` at the
  limit. The spinlock is a real lock across CPUs on SMP, and masks interrupts on one core. The
  check is atomic only against gives through OpenRTOSAL, and reads the `k_sem`'s `limit`
  field.
- **In a thread** the give is also wrapped in `k_sched_lock()` / `k_sched_unlock()`, so a more
  urgent taker it woke runs as soon as the give returns. A cooperative giver (negative
  priority) is the exception: Zephyr doesn't preempt it, and the taker runs when the giver
  next waits or yields. **In an interrupt** (`k_is_in_isr()`) there is no scheduler lock; the
  interrupt's exit reschedules.
- The give checks the context itself, so `rtosal_zephyr_semaphore_give` and
  `rtosal_zephyr_semaphore_give_from_isr` are the same code. With `CONFIG_USERSPACE` the give
  is for kernel-mode threads.
- Take is `k_sem_take()`, and waits in threads only. The count is `k_sem_count_get()`.
- `rtosal_zephyr_semaphore_delete_static` has nothing to end, and returns `true`.

```c
static rtosal_zephyr_semaphore_t s_s;
rtosal_zephyr_semaphore_t *s = rtosal_zephyr_semaphore_create_static(&s_s, 1U, 0U);

(void)rtosal_zephyr_semaphore_give_from_isr(s);              /* in an interrupt */
if (rtosal_zephyr_semaphore_take(s, RTOSAL_WAIT_FOREVER))     /* in a thread */
{
  /* ... */
}
```

Shared rules: [SEMAPHORES.md](../SEMAPHORES.md).

## Queues

- A `k_msgq`. The static buffer holds `item_size * length` bytes and needs no alignment.
  The heap queue is one `k_malloc()` for the `k_msgq` and its buffer, then `k_msgq_init()`
  (not `k_msgq_alloc_init()`, which takes from the calling thread's resource pool).
- Send is `k_msgq_put()`, receive `k_msgq_get()`, peek `k_msgq_peek()`, and the count
  `k_msgq_num_used_get()`. The functions work on any `k_msgq`, however it was made.
- `item_size` and `length` must be 1 or more, and `item_size * length` (for the heap queue,
  plus `sizeof(struct k_msgq)`) must fit in `uint32_t`; otherwise NULL, with nothing
  allocated.
- **Interrupts:** `rtosal_zephyr_queue_send_from_isr` (with `K_NO_WAIT`) and
  `rtosal_zephyr_queue_wake` may run in an interrupt. A send that would wait, made from an
  interrupt, hits a kernel assert. Everything else is for threads.
- **Reset** (`k_msgq_purge()`) empties the queue and wakes every thread blocked on it: a
  `k_msgq` has one wait queue, so blocked senders and blocked receivers are both woken, and
  their calls return `false` (`-ENOMSG`). That holds for a wait with `RTOSAL_WAIT_FOREVER` too.
  Reset only when no thread waits on the queue.
- **Delete** (`k_msgq_cleanup()`) returns `false` while a thread waits on the queue
  (`-EBUSY`; a heap queue isn't freed then). That is one of Zephyr's runtime checks
  (`CHECKIF`), which asserts with `CONFIG_ASSERT_ON_ERRORS` and is skipped with
  `CONFIG_NO_RUNTIME_CHECKS`. Without `CONFIG_KERNEL_MEM_POOL`, `k_msgq_cleanup()` doesn't
  link (it calls `k_free()`), so `rtosal_zephyr_queue_delete_static` can't ask and returns
  `true`. End a queue only when no thread waits on it and every library holding a queue wake
  on it has let go.
- **The queue wake** (`rtosal_zephyr_queue_wake`) sends its item with `K_NO_WAIT`, from a
  thread or an interrupt, and drops it when the queue is full.

```c
static rtosal_zephyr_queue_t s_q;
static char s_q_buf[8U * sizeof(struct msg)];                 /* any alignment */
static rtosal_zephyr_queue_wake_t s_qw;
static const struct msg s_poll = { MSG_POLL };
rtosal_zephyr_queue_t *q =
    rtosal_zephyr_queue_create_static(&s_q, s_q_buf, sizeof(struct msg), 8U);
struct msg m;

s_qw.queue = q;
s_qw.item = &s_poll;
lib_set_wake(rtosal_zephyr_queue_wake, &s_qw);                /* wakes from a thread or an interrupt */
for (;;)
{
  if (rtosal_zephyr_queue_receive(q, &m, lib_poll()))
  {
    /* handle m unless it is the poll's; after any item, lib_poll() runs next */
  }
}
```

Shared rules: [QUEUES.md](../QUEUES.md).

## Threads

- **The record is the handle:** `rtosal_zephyr_thread_t` starts with its `k_thread`, so the
  record's address is the thread's. The other fields are OpenRTOSAL's: the entry, its argument,
  the heap thread's stack (NULL for a static thread) and, with
  `RTOSAL_ZEPHYR_HAS_THREAD_FLAGS`, the thread flags' `k_event`. OpenRTOSAL's start function
  gets the record as `p1`.
- The thread is created suspended (`K_FOREVER` delay), named, and then started, so a more
  urgent thread runs only once the record is complete.
- **Priorities** are Zephyr's own, from `K_HIGHEST_APPLICATION_THREAD_PRIO`
  (`-CONFIG_NUM_COOP_PRIORITIES`) to `K_LOWEST_APPLICATION_THREAD_PRIO`
  (`CONFIG_NUM_PREEMPT_PRIORITIES - 1`). Lower is more urgent, and negative is cooperative.
  Any other priority gives NULL or `false` before Zephyr sees it.
- The threads run in kernel mode, with no options (no `K_FP_REGS`, `K_USER` or
  `K_ESSENTIAL`).
- **A static stack** must come from `K_THREAD_STACK_DEFINE()`, and its size from
  `K_THREAD_STACK_SIZEOF()`: the macros add the guard area and the MPU/MMU alignment a plain
  array lacks. `stack_bytes` is in bytes; 0 gives NULL.
- **Names** may be NULL. With `CONFIG_THREAD_NAME` Zephyr copies the name
  (`k_thread_name_set()`); otherwise it is ignored.
- **`rtosal_zephyr_thread_self`:** the start function stores the record as the thread's custom
  data before the entry runs, and `self()` accepts it only if it equals `k_current_get()`, so
  it is NULL in a thread OpenRTOSAL didn't create. It needs `CONFIG_THREAD_CUSTOM_DATA`. Don't
  call `k_thread_custom_data_set()` in OpenRTOSAL's threads.
- **Join** is `k_thread_join(K_FOREVER)`. **Delete** stops a thread that hasn't ended with
  `k_thread_abort()`, then waits with `k_thread_join(K_FOREVER)` until it is dead (on SMP,
  until its CPU has left it).
- **Suspend** is `k_thread_suspend()` (a thread may suspend itself); **resume** is
  `k_thread_resume()`, and resuming a thread that isn't suspended does nothing and returns
  `true`.
- **The heap thread** (`RTOSAL_ZEPHYR_HAS_THREAD_HEAP`):
  - Its record comes from the system heap with `k_aligned_alloc()`, aligned for the
    `k_thread`: 16 bytes on x86-64, on ia32 with SSE and on Xtensa HiFi, where `k_malloc()`
    gives only a pointer's alignment.
  - Its stack comes from `k_thread_stack_alloc()`. With `CONFIG_DYNAMIC_THREAD_POOL_SIZE`
    above 0 and the default `CONFIG_DYNAMIC_THREAD_PREFER_POOL`, it comes first from Zephyr's
    static pool of `CONFIG_DYNAMIC_THREAD_STACK_SIZE` stacks (a larger request skips it);
    otherwise, with `CONFIG_DYNAMIC_THREAD_ALLOC`, from the calling thread's resource pool.
    `CONFIG_DYNAMIC_THREAD_PREFER_ALLOC` reverses the order.
  - Threads inherit the system heap as their resource pool from the thread that creates them,
    back to `main()`. A thread given another pool (`k_thread_heap_assign()`), or none, gets its
    stack from there, or NULL.
  - `rtosal_zephyr_thread_delete_heap` returns `false`, and frees nothing, when Zephyr refuses
    to free the stack (`k_thread_stack_free()`).

```c
K_THREAD_STACK_DEFINE(s_stack, 2048);
static rtosal_zephyr_thread_t s_t;
rtosal_zephyr_thread_t *t = rtosal_zephyr_thread_create_static(
    &s_t, s_stack, K_THREAD_STACK_SIZEOF(s_stack), worker, &ctx, 5, "worker");

if ((t != NULL) && rtosal_zephyr_thread_join(t))
{
  (void)rtosal_zephyr_thread_delete_static(t);
}
```

Shared rules: [THREADS.md](../THREADS.md).

## Time

- `rtosal_zephyr_time_ms()` is `k_uptime_get_32()`: the 64-bit millisecond uptime truncated to
  32 bits, so it wraps cleanly modulo 2^32 at any tick rate.
- `rtosal_zephyr_time_ms64()` is `k_uptime_get()`: milliseconds since the kernel started.
- `rtosal_zephyr_time_ms_from_isr()` is `rtosal_zephyr_time_ms()`, under the name every adapter
  has for interrupts.
- All three may be called anywhere: threads, interrupts, start-up code. They step with the
  system tick (`CONFIG_SYS_CLOCK_TICKS_PER_SEC`).

Shared rules: [TIME.md](../TIME.md).

## Event flags

- `rtosal_zephyr_event_flags_t` is a `struct k_event`. The static create is `k_event_init()`
  (all bits clear); the heap create takes it from `k_aligned_alloc()`.
- The functions need `CONFIG_EVENTS=y` and Zephyr 4.3 or later, for `k_event_wait_safe()`
  ([Setup](#setup)). The heap helpers also need the heap (`RTOSAL_ZEPHYR_HAS_HEAP`).
- `rtosal_zephyr_event_flags_set` is `k_event_post()`, which ORs the bits in;
  `rtosal_zephyr_event_flags_clear` is `k_event_clear()`; `rtosal_zephyr_event_flags_get` is
  `k_event_test()` on all bits. All three may run in an interrupt;
  `rtosal_zephyr_event_flags_set_from_isr` is the same code as `set`.
- **The wait** (threads only) is `k_event_wait()` / `k_event_wait_all()`, or with
  `RTOSAL_FLAGS_CLEAR` `k_event_wait_safe()` / `k_event_wait_all_safe()`, which clear the
  matched bits atomically as the waiter is released. Only the bits waited for are cleared.
- **Several waiters with `RTOSAL_FLAGS_CLEAR` on the same bits:** one set releases every
  waiter whose condition it meets, and then clears the bits they matched. Each of those
  waiters returns `true` with the bits; none is left waiting.
- `*got` is the bits among `bits` that were set when the condition held, and 0 on `false`;
  `got` may be NULL. `RTOSAL_WAIT_FOREVER` is `K_FOREVER`, which Zephyr never ends early.
- `false` for NULL, `bits` 0, a `mode` with any bit other than `RTOSAL_FLAGS_ALL` and
  `RTOSAL_FLAGS_CLEAR`, or when the time ran out.
- `rtosal_zephyr_event_flags_delete_static` has nothing to end and can't see a waiting thread
  ([Creating objects](#creating-objects)); `rtosal_zephyr_event_flags_delete_heap` frees the
  group.

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Timers

- **The record is the handle:** `rtosal_zephyr_timer_t` starts with its `k_timer`, and holds
  the callback, its argument, the period in ticks and a `k_spinlock` that guards the record's
  state. The heap create takes it from `k_aligned_alloc()`.
- **The callback runs in an interrupt:** it is called from the `k_timer`'s expiry function, in
  the system clock's interrupt. It may call only what the interrupt column of
  [Where each function may be called](#where-each-function-may-be-called) allows, and must not
  wait. It must not call the timer functions (a delete there returns `false` and does
  nothing). A wake hook such as `rtosal_zephyr_wake` has the callback's type and may be the
  callback itself.
- **Start** is `k_timer_start()` with the period (and, for a periodic timer, the period again):
  it starts a stopped timer or restarts a running one, with the next call a period from now.
- **Stop** is `k_timer_stop()`; stopping a stopped timer returns `true`. On one CPU no callback
  runs after stop returns: the callback runs in the timer interrupt, and an expiry not yet
  delivered is dropped. On SMP a callback already running on another CPU may still finish.
- **`rtosal_zephyr_timer_is_active`:** a periodic timer is active from start to stop. A
  one-shot is active until its timeout fires: from then on it reads inactive, also inside its
  own callback. It may read inactive slightly early, while its expiry is due but the tick that
  delivers it hasn't been handled yet; the call still comes.
- **Set period:** a running timer restarts from now with the new period; a stopped one, or a
  one-shot that has fired, stays stopped and uses it at its next start. A set period that races
  a one-shot's expiry may let that expiry's call still run.
- **Periods** are milliseconds rounded up to ticks (`k_ms_to_ticks_ceil64()`), at least one
  tick; 0 gives NULL or `false`. With `CONFIG_TIMEOUT_64BIT` off, a period above
  `INT32_MAX / 2` ticks gives NULL or `false` too ([Limits](#limits)).
- **Late calls:** with `CONFIG_TIMEOUT_64BIT` (the default) Zephyr schedules each next expiry
  of a periodic timer one period after the previous one was due, so a late call doesn't move
  the ones after it.
- Start, stop, set period and is-active take the record's spinlock, so on Zephyr calls on one
  timer don't overlap. Don't rely on that: the shared rule still says they mustn't.
- **Delete** marks the record as being deleted, then ends the `k_timer`. From Zephyr 4.5.1 it
  calls `k_timer_cleanup()`, which also waits for a callback running on another CPU; it fails
  (`-EAGAIN`) while a thread waits in `k_timer_status_sync()` on the timer, and delete then
  returns `false` and may be called again. Before 4.5.1 (one CPU only) it calls
  `k_timer_stop()`. After delete returns `true` no callback runs any more: the storage may be
  used again, and a heap timer is freed.
- **Once delete has started**, start, stop, set period and is-active return `false`, and after
  a delete has returned `true` another `rtosal_zephyr_timer_delete_static` returns `false`.
  Call nothing on a heap timer after `rtosal_zephyr_timer_delete_heap` returned `true`.
- **In an interrupt** delete returns `false` and does nothing (`k_timer_cleanup()` asserts
  there).

Shared rules: [TIMERS.md](../TIMERS.md).

## Thread flags

- Each thread OpenRTOSAL creates holds its flags in its record, a `k_event` that the create
  clears before the thread starts. A thread created again on the same storage starts with all
  flags clear.
- `rtosal_zephyr_thread_flags_set` and `rtosal_zephyr_thread_flags_set_from_isr` (the same code)
  are `k_event_post()` on the record: from a thread or an interrupt, `false` for NULL or `bits`
  0. They need `CONFIG_EVENTS`, not `CONFIG_THREAD_CUSTOM_DATA`. A set on a thread that has
  ended but isn't deleted yet still works. The handle must be a record OpenRTOSAL made.
- `rtosal_zephyr_thread_flags_wait`, `_clear` and `_get` act on the calling thread, found with
  `rtosal_zephyr_thread_self()` (so they need `CONFIG_THREAD_CUSTOM_DATA`). They return `false`
  or 0 in a thread OpenRTOSAL didn't create (such as `main()`'s) and in an interrupt.
- The wait works as the event-flags wait above, on the record's `k_event`: the same
  `RTOSAL_FLAGS_CLEAR`, `got` and timeout rules.

Shared rules: [EVENT_FLAGS.md](../EVENT_FLAGS.md).

## Memory pools

- **The record is the handle:** `rtosal_zephyr_pool_t` holds a `k_mem_slab` and its blocks'
  bounds (the first block, the stride, the count).
- **Alignment:** a static pool's buffer is an array of `rtosal_zephyr_pool_word_t` (a union of
  `uint64_t` and `void *`). `RTOSAL_ZEPHYR_POOL_ALIGN` is that union's alignment: 8, or 4 on
  ABIs such as i386 (32-bit `native_sim`). Every block is aligned to it.
  `RTOSAL_ZEPHYR_POOL_ALIGN` is a `uint32_t`.
- **Block size:** each block takes `block_size` raised to at least `sizeof(void *)` (the slab's
  free list lives in free blocks) and rounded up to `RTOSAL_ZEPHYR_POOL_ALIGN`, because
  `k_mem_slab_init()` refuses a block size or buffer that isn't a multiple of a pointer.
  Zephyr adds nothing per block. `RTOSAL_ZEPHYR_POOL_WORDS(block_size, count)` is the buffer's
  length in words, a `uint32_t` constant expression usable as an array length.
  Zephyr has no stride macro: only `RTOSAL_ZEPHYR_POOL_WORDS()` sizes the buffer.
- **Static create** gives NULL for NULL storage or buffer, `block_size` or `count` 0, a block
  above `UINT32_MAX` bytes once rounded, a total above `SIZE_MAX`, `buffer_words` short of
  `RTOSAL_ZEPHYR_POOL_WORDS()`, or a buffer not aligned to `RTOSAL_ZEPHYR_POOL_ALIGN`.
- **Heap create** is one `k_aligned_alloc()` holding the record and then the blocks, which
  start at the next `RTOSAL_ZEPHYR_POOL_ALIGN` boundary.
- **Alloc** is `k_mem_slab_alloc()` with the timeout, in threads only;
  `rtosal_zephyr_pool_alloc_from_isr` is the same with `K_NO_WAIT`, anywhere. A free while an
  alloc waits hands the block straight to the waiter.
- **Free** (and `rtosal_zephyr_pool_free_from_isr`, the same code; thread or interrupt) returns
  `false` for NULL, or for a pointer outside the pool's blocks or not on a block's start, all
  checked before `k_mem_slab_free()`, which would panic on a foreign pointer under
  `CONFIG_MEM_SLAB_POINTER_VALIDATE`. A double free is undefined.
- **Available** is `k_mem_slab_num_free_get()`, from a thread or an interrupt.
- **Delete:** `rtosal_zephyr_pool_delete_static` has nothing to end and can't see a thread
  waiting in alloc ([Creating objects](#creating-objects)); blocks still out become invalid.
  `rtosal_zephyr_pool_delete_heap` frees the record and the blocks (one `k_free()`).

```c
#define MSG_BLOCKS 8U

static rtosal_zephyr_pool_t s_pool;
static rtosal_zephyr_pool_word_t s_blocks[RTOSAL_ZEPHYR_POOL_WORDS(sizeof(struct msg), MSG_BLOCKS)];
rtosal_zephyr_pool_t *p = rtosal_zephyr_pool_create_static(
    &s_pool, s_blocks, RTOSAL_ZEPHYR_POOL_WORDS(sizeof(struct msg), MSG_BLOCKS),
    sizeof(struct msg), MSG_BLOCKS);
```

Shared rules: [POOLS.md](../POOLS.md).

## Limits

| What | Limit |
|---|---|
| A call that waits (`ms`) | `RTOSAL_NO_WAIT` is `K_NO_WAIT`, `RTOSAL_WAIT_FOREVER` is `K_FOREVER`; any other value is rounded up to ticks, at least one, up to `0xFFFFFFFE` ms |
| `rtosal_zephyr_wait` | at least one tick, at most `0xFFFFFFFF` ms (about 49.7 days); never forever |
| With `CONFIG_TIMEOUT_64BIT` off | every finite wait capped at `INT32_MAX / 2` ticks; a timer period above it refused |
| Timer period | 1 to `0xFFFFFFFF` ms, rounded up to ticks (at least one) |
| Event-flag and thread-flag bits | all 32 |
| Semaphore `max` | `K_SEM_MAX_LIMIT` |
| Queue | `item_size * length` within `UINT32_MAX` (heap: plus `sizeof(struct k_msgq)`) |
| Pool | a block within `UINT32_MAX` bytes once rounded; all blocks within `SIZE_MAX` (heap: plus the record) |
| Recursive mutex depth | not checked |

**32-bit timeouts.** With `CONFIG_TIMEOUT_64BIT` off, Zephyr's tick count `k_ticks_t` is a
`uint32_t`. To queue a timeout Zephyr adds the ticks elapsed since the last tick it handled,
plus one, and keeps the sum in a signed 32-bit delta, so a count near `INT32_MAX` wraps
negative. On Zephyr 4.5.1 such a timeout sits at the head of the timeout list and never expires,
and every timeout queued after it (other threads' waits and sleeps, timers) stalls with it; on
some other versions such a timeout ends at once instead. So the adapter caps each finite wait,
`rtosal_zephyr_wait` included, at `INT32_MAX / 2` ticks, which leaves room for that sum. A
capped wait is still long and finite: it ends after the cap, never at once, and never turns into
`K_FOREVER`. At 10 kHz the cap is 107374182 ms (about 29.8 hours); at 1 kHz about 12.4 days; at
100 Hz no `uint32_t` of milliseconds reaches it. With 64-bit timeouts (Zephyr's default) nothing
is capped.

## Tests

`tests/zephyr` runs the adapter on `native_sim`, in a Zephyr workspace (`west`). Six builds:

- `prj.conf` has a heap, heap threads, `rtosal_zephyr_thread_self` and `CONFIG_EVENTS`.
- `heap_off.conf` and `no_mem_pool.conf` build without a heap: no `_create_heap` helper is
  declared, the heap thread's included.
- `no_custom_data.conf` builds without `CONFIG_THREAD_CUSTOM_DATA`:
  `rtosal_zephyr_thread_self`, and the thread-flag calls on the calling thread, aren't
  declared.
- `no_events.conf` builds without `CONFIG_EVENTS`: the event-flag and thread-flag functions
  aren't declared.
- `timeout32.conf` builds with 32-bit timeouts (`CONFIG_TIMEOUT_64BIT=n`) at 10 kHz.

R20-R26 run time, event flags, thread flags, timers, memory pools, the `_from_isr` functions
in a `k_timer`'s expiry (an interrupt), and long waits: with `timeout32.conf`, a wait far above
`INT32_MAX / 2` ticks still waits, and a timer period above it is refused. The run's `BUILD`
line shows which functions the build has, and it ends with
`OPENRTOSAL ZEPHYR: <n> checks, 0 failures`.

```sh
west build -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr -d build/rtosal
./build/rtosal/zephyr/zephyr.exe -stop_at=60
west build -p always -b native_sim/native/64 <OpenRTOSAL>/tests/zephyr -d build/rtosal_heap_off -- -DEXTRA_CONF_FILE=heap_off.conf
./build/rtosal_heap_off/zephyr/zephyr.exe -stop_at=60
```

`no_mem_pool.conf`, `no_custom_data.conf`, `no_events.conf` and `timeout32.conf` build and run
the same way. Without the Zephyr SDK, `native_sim` builds with the host's GCC:
`export ZEPHYR_TOOLCHAIN_VARIANT=host` first.

## Not tested here

The adapter runs in `tests/zephyr` on `native_sim/native/64` (one CPU, 64-bit) with Zephyr
4.5.1, in the test project's configuration variants (no heap, no kernel memory pool, no
custom data, no events, and 32-bit timeouts at 10 kHz). Not run:

- **SMP:** the semaphore spinlock across CPUs, a timer delete waiting for a callback on another
  CPU, and the timer gate's SMP rule.
- **Zephyr before 4.5.1:** the delete with `k_timer_stop()`, and the missing event flags and
  thread flags before 4.3, were only compiled, with a forced version number.
- **32-bit targets** (`RTOSAL_ZEPHYR_POOL_ALIGN` 4), real boards, and `CONFIG_USERSPACE`.
