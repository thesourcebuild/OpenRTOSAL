# Queues

A queue holds up to `length` items of `item_size` bytes each. Items are copied in and out by
value, first in first out. One task (or an interrupt) sends, another receives; a receiver
can wait for an item, and a sender can wait for room. Back to the [README](README.md).

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`; `q` is the queue
a create helper returned.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_queue_create_static(storage, buffer, item_size, length)` | a queue in your memory: its control block in `storage`, its items in `buffer` | the queue, or NULL |
| `rtosal_<rtos>_queue_create_heap(item_size, length)` | a queue in memory the helper allocates | the queue, or NULL |
| `rtosal_<rtos>_queue_delete_static(q)` | ends a queue made by `_create_static` | `true` when done |
| `rtosal_<rtos>_queue_delete_heap(q)` | ends a queue made by `_create_heap`, then frees its memory | `true` when done |
| `rtosal_<rtos>_queue_send(q, item, ms)` | copies `*item` to the back, waiting up to `ms` for room | `true` if sent; `false` if still full, for a NULL `q` or `item`, or an RTOS error |
| `rtosal_<rtos>_queue_send_from_isr(q, item)` | the same from an interrupt, never waiting | as `queue_send` |
| `rtosal_<rtos>_queue_receive(q, item, ms)` | moves the oldest item into `*item`, waiting up to `ms` for one | `true` if received; `false` if still empty, for a NULL `q` or `item`, or an RTOS error |
| `rtosal_<rtos>_queue_peek(q, item)` | copies the oldest item into `*item` without taking it; never waits | `true` if there was one |
| `rtosal_<rtos>_queue_count(q)` | how many items are in the queue now | the count; 0 for NULL |
| `rtosal_<rtos>_queue_reset(q)` | empties the queue | `true` when done |
| `rtosal_<rtos>_queue_wake(arg)` | the queue wake, a wake hook: sends `arg->item` to `arg->queue` without waiting ([below](#the-queue-wake)) | nothing |
| `rtosal_freertos_queue_wake_from_isr(arg)` | the queue wake from an interrupt, FreeRTOS only | nothing |

A NULL `q` or `item` makes send, send from an interrupt, receive and peek return `false`
(and `queue_count` return 0), checked before the RTOS sees it.

Two arguments differ from this table:

- **CMSIS-RTOS2's `_create_static` takes its control block and its items as buffers with
  sizes:** `rtosal_cmsis_queue_create_static(cb_mem, cb_size, mq_mem, mq_size, item_size,
  length)`.
- **ThreadX's `_create_heap` takes the byte pool first:**
  `rtosal_threadx_queue_create_heap(pool, item_size, length)`.

Not every adapter has every function:

- **`queue_send_from_isr`:** FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr. POSIX threads and
  Win32 have no interrupts.
- **`queue_peek`:** FreeRTOS, Zephyr, POSIX threads and Win32. CMSIS-RTOS2 and ThreadX have
  no peek, so `rtosal_cmsis_queue_peek` and `rtosal_threadx_queue_peek` don't exist.
- **`rtosal_freertos_queue_wake_from_isr`:** FreeRTOS only. On CMSIS-RTOS2, ThreadX and
  Zephyr, `queue_wake` itself may run in an interrupt.
- **The create helpers, where the configuration allows:** on FreeRTOS,
  `rtosal_freertos_queue_create_static` and its delete need
  `configSUPPORT_STATIC_ALLOCATION 1` (`RTOSAL_FREERTOS_HAS_QUEUE_STATIC`), and
  `rtosal_freertos_queue_create_heap` and its delete need
  `configSUPPORT_DYNAMIC_ALLOCATION 1` (`RTOSAL_FREERTOS_HAS_QUEUE_HEAP`). On Zephyr,
  `rtosal_zephyr_queue_create_heap` and its delete need the heap (`RTOSAL_ZEPHYR_HAS_HEAP`,
  [CREATING_OBJECTS.md](CREATING_OBJECTS.md)). On the other adapters they always exist.

A function that doesn't exist isn't declared: calling it is an error with GCC 14+, Clang 16+
and C++; elsewhere (older GCC or Clang, MSVC compiling C) a warning ("implicit
declaration") and then a link error.

## A queue in your memory

```c
typedef struct { uint8_t kind; uint32_t value; } msg_t;

static rtosal_freertos_queue_t s_queue;              /* the control block */
static uint8_t s_items[8U * sizeof(msg_t)];          /* item_size * length bytes */
QueueHandle_t q;

q = rtosal_freertos_queue_create_static(&s_queue, s_items, sizeof(msg_t), 8U);
```

A producer task:

```c
msg_t m = { 1U, 42U };

if (!rtosal_freertos_queue_send(q, &m, 10U))         /* waits up to 10 ms for room */
{
  /* still full */
}
```

A consumer task:

```c
msg_t m;

if (rtosal_freertos_queue_receive(q, &m, RTOSAL_WAIT_FOREVER))
{
  /* m is the oldest item */
}
```

When nothing uses the queue any more: `(void)rtosal_freertos_queue_delete_static(q);`.

## A queue the helper allocates

```c
rtosal_zephyr_queue_t *q = rtosal_zephyr_queue_create_heap(sizeof(msg_t), 8U);

if (q != NULL)
{
  /* ... send and receive as above, with rtosal_zephyr_queue_send() and
   *     rtosal_zephyr_queue_receive() ... */
  if (rtosal_zephyr_queue_delete_heap(q))              /* false while a thread waits on it */
  {
    q = NULL;
  }
}
```

## The memory each RTOS needs

| RTOS | Handle (`q`) | Control block | Items |
|---|---|---|---|
| FreeRTOS | `QueueHandle_t` | `rtosal_freertos_queue_t` | `uint8_t` array of `item_size * length` bytes |
| CMSIS-RTOS2 | `osMessageQueueId_t` | `cb_mem`, `cb_size` bytes | `mq_mem`, `mq_size` bytes (below) |
| ThreadX | `rtosal_threadx_queue_t *` | `rtosal_threadx_queue_t` | `ULONG` array of `RTOSAL_THREADX_QUEUE_WORDS(item_size, length)` words |
| Zephyr | `rtosal_zephyr_queue_t *` | `rtosal_zephyr_queue_t` | `item_size * length` bytes, any alignment |
| POSIX threads | `rtosal_pthread_queue_t *` | `rtosal_pthread_queue_t` | `item_size * length` bytes |
| Win32 | `rtosal_win32_queue_t *` | `rtosal_win32_queue_t` | `item_size * length` bytes |

The `_create_heap` helpers allocate both parts: FreeRTOS from its heap (`xQueueCreate()`),
CMSIS-RTOS2 from the layer (`osMessageQueueNew()`), ThreadX from the pool you pass (one
block), Zephyr from its system heap (one `k_malloc()`), POSIX threads and Win32 with one
`malloc()`.

## Sizes and their limits

On every RTOS:

- `item_size` and `length` are `uint32_t`. 0 for either, or a NULL `storage` or `buffer`,
  gives NULL.
- `item_size * length` must fit in `uint32_t` (for `_create_heap`, together with the control
  block, except on CMSIS-RTOS2, where the layer allocates that). This is checked in 64-bit
  arithmetic before anything is allocated, so a size that would wrap gives NULL instead of a
  queue too small for its items.

Each RTOS adds its own limits; anything outside them gives NULL:

- **FreeRTOS:** `item_size` and `length` must each fit `UBaseType_t` (8 or 16 bits on some
  ports), and the sizes must also fit `size_t`.
- **CMSIS-RTOS2, `_create_static`:** `mq_size` must be at least `item_size * length`. Under
  `RTOSAL_CMSIS_RTX` it must also be at least `osRtxMessageQueueMemSize(length, item_size)`,
  RTX's own layout, which is larger: give RTX that much. (The layers do check `mq_size`, but
  with a 32-bit product that can wrap, so the adapter checks first.) `cb_size` is in the
  table in [CREATING_OBJECTS.md](CREATING_OBJECTS.md). RTX 5.9.1 refuses an `mq_mem` that
  isn't 4-byte aligned; CMSIS-FreeRTOS needs `configSUPPORT_STATIC_ALLOCATION 1`.

  ```c
  /* 8 items of 4 bytes on RTX, with RTOSAL_CMSIS_RTX defined. On Zephyr's layer:
   * struct cmsis_rtos_msgq_cb, and mq_mem of 8 * 4 bytes. */
  static osRtxMessageQueue_t s_q_cb;
  static uint32_t s_q_mem[osRtxMessageQueueMemSize(8U, 4U) / 4U];
  osMessageQueueId_t q = rtosal_cmsis_queue_create_static(&s_q_cb, sizeof(s_q_cb), s_q_mem,
                                                          sizeof(s_q_mem), 4U, 8U);
  ```

- **CMSIS-RTOS2, `_create_heap`:** it calls `osMessageQueueNew(length, item_size, NULL)`.
  Under `RTOSAL_CMSIS_RTX`, RTX's rounded-up size must also fit in `uint32_t`. On Zephyr's
  layer the items come from Zephyr's heap and must fit
  `CONFIG_CMSIS_V2_MSGQ_MAX_DYNAMIC_SIZE`, which is 0 by default: heap queues give NULL
  until you raise it (the adapter checks first; the layer would assert). The queues
  themselves come from a pool of `CONFIG_CMSIS_V2_MSGQ_MAX_COUNT` (5 by default); when it is
  used up, a create waits up to 100 ms and then gives NULL.
- **ThreadX:** ThreadX moves whole `ULONG` words, 1 to `TX_QUEUE_MESSAGE_MAX_SIZE` of them
  per item (16 unless the build defines it). The adapter rounds `item_size` up to words, so
  any `item_size` from 1 to `TX_QUEUE_MESSAGE_MAX_SIZE * sizeof(ULONG)` bytes works (64 with
  a 32-bit `ULONG`). The buffer's words times `sizeof(ULONG)` (for `_create_heap`, plus the
  control block) must fit in `ULONG`. Each send and receive copies the item through a buffer
  of `TX_QUEUE_MESSAGE_MAX_SIZE` `ULONG`s on the caller's stack (64 bytes by default, with a
  32-bit `ULONG`): count it in the stack's size.
- **Zephyr:** nothing more. The static buffer needs no alignment.
- **POSIX threads and Win32:** nothing more.

## Timeouts

`queue_send` and `queue_receive` take a timeout `ms` in milliseconds, as every call that
waits for a mutex, a semaphore or a queue does:

- **`RTOSAL_NO_WAIT` (0):** don't wait: try once and return.
- **`RTOSAL_WAIT_FOREVER` (`0xFFFFFFFF`):** wait until done.
- **Any other value:** rounded up to the RTOS's ticks, at least one, and kept below its
  "forever".

"Forever" on each RTOS:

- **FreeRTOS:** waits on `portMAX_DELAY` again and again, so it holds even with
  `INCLUDE_vTaskSuspend 0`.
- **CMSIS-RTOS2:** waits with `osWaitForever`, and again while the call ends with
  `osErrorTimeout` and the kernel is running. On RTX and CMSIS-FreeRTOS, suspending or
  resuming a thread that waits ends its wait early with that result; each new wait blocks,
  so nothing spins. RTX can't block at all while its kernel isn't running (before
  `osKernelStart()`, or with the kernel locked): a forever wait then returns `false`.
- **ThreadX:** `TX_WAIT_FOREVER`.
- **Zephyr:** `K_FOREVER`.
- **POSIX threads and Win32:** no deadline.

Other points per RTOS:

- **FreeRTOS:** a call waits only in a task, with the scheduler running and not suspended.
  With a 16-bit `TickType_t` a wait is capped at `0xFFFE` ticks, so a longer one ends early.
- **CMSIS-RTOS2:** on RTX and CMSIS-FreeRTOS a finite wait may end early (`false`) when its
  thread is suspended or resumed. On CMSIS-FreeRTOS no call with a timeout may run while the
  kernel is locked: FreeRTOS asserts.
- **ThreadX:** milliseconds become ticks with `TX_TIMER_TICKS_PER_SECOND` (100 unless the
  build defines it), which must match the rate the port really ticks at.
- **Zephyr:** without `CONFIG_TIMEOUT_64BIT` a wait is kept below `INT32_MAX` ticks, so a
  longer one ends early (it never becomes `K_FOREVER`).
- **POSIX threads:** deadlines are on `CLOCK_MONOTONIC`. macOS can't do that for a condition
  variable, so there they are on `CLOCK_REALTIME`, and a step of the wall clock can lengthen
  or shorten a wait.
- **Win32:** deadlines are against `GetTickCount64()`, whose ticks are about 15.6 ms, so a
  wait can end up to a tick early or late.

**`rtosal_<rtos>_wait()` keeps its own rules.** The wait of the three functions in the
README is not one of these calls: there 0 still sleeps one tick (a millisecond on the
hosts), so a poll loop never spins, and there is no "forever" (`0xFFFFFFFF` is its longest
wait, about 49.7 days). So, when a library's poll returns 0 ("poll me again now"):

```c
(void)rtosal_freertos_wait(lib_poll());                  /* sleeps one tick */
(void)rtosal_freertos_queue_receive(q, &m, lib_poll());  /* returns at once */
```

## Interrupts

Only these may run in an interrupt:

- `queue_send_from_isr`, on FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr;
- `rtosal_freertos_queue_wake_from_isr`;
- `queue_wake` on CMSIS-RTOS2, ThreadX and Zephyr.

Everything else is for tasks: `queue_send`, `queue_receive`, `queue_peek`, `queue_count`,
`queue_reset`, the create helpers and the deletes, and on FreeRTOS
`rtosal_freertos_queue_wake`. On Zephyr a send that would wait, made from an interrupt, hits
a kernel assert. On FreeRTOS the `_from_isr` calls request a context switch with
`portYIELD_FROM_ISR()` before the interrupt returns: right on the Cortex-M, Xtensa and
RISC-V ports; check the port's documentation on others.

## The queue wake

A task that waits for its own messages in `queue_receive` may also need to be woken by a
library that sees events. The queue wake does both: it has the shape of a wake hook
(`rtosal_wake_fn_t`), so you hand it to the library's set-wake call, and when the library
wakes it, it sends an item of your choice to the queue. The receive then returns, and the
task polls the library.

It takes an `rtosal_<rtos>_queue_wake_t`, which holds the queue and the item to send:

```c
typedef struct { QueueHandle_t queue; const void *item; } rtosal_freertos_queue_wake_t;
```

(On the other adapters `queue` has that adapter's queue handle type.) An example with a
library `lib` whose `lib_set_wake(fn, arg)` takes a wake hook and whose `lib_poll()` does its
work and returns the milliseconds until it needs polling again:

```c
enum { MSG_POLL, MSG_DATA };
typedef struct { uint8_t kind; uint32_t value; } msg_t;

static rtosal_freertos_queue_t s_queue;
static uint8_t s_items[8U * sizeof(msg_t)];
static const msg_t s_poll_msg = { MSG_POLL, 0U };   /* what the wake sends */
static rtosal_freertos_queue_wake_t s_wake;         /* lives as long as the hook */

static void worker_task(void *arg)
{
  QueueHandle_t q = rtosal_freertos_queue_create_static(&s_queue, s_items, sizeof(msg_t), 8U);
  msg_t m;

  (void)arg;
  if (q != NULL)
  {
    s_wake.queue = q;
    s_wake.item = &s_poll_msg;
    lib_set_wake(rtosal_freertos_queue_wake, &s_wake);
    for (;;)
    {
      /* lib_poll() runs before every receive, so any item received, the wake's or one
       * of the task's own messages, leads to a poll of the library. */
      if (rtosal_freertos_queue_receive(q, &m, lib_poll()))
      {
        if (m.kind == MSG_DATA)
        {
          /* handle the task's own message */
        }
      }
    }
  }
}
```

Other tasks send `MSG_DATA` items to the same queue with `rtosal_freertos_queue_send()`.
Where the library's hook runs in an interrupt, give it `rtosal_freertos_queue_wake_from_isr`
instead (FreeRTOS only; on CMSIS-RTOS2, ThreadX and Zephyr `queue_wake` serves both).

The rules:

- **Keep the `rtosal_<rtos>_queue_wake_t` and its item alive** while a library holds the
  hook. The item has the queue's `item_size`.
- **When the queue is full, the wake's item is dropped**: the wake sends without waiting.
  Nothing is lost if the receiver treats any received item as a reason to poll the library,
  as the loop above does. If the queue carries only wakes, one is then already waiting; if
  it is shared with the task's own messages, the task is busy with them and polls after
  each.
- **Queue wakes pile up**, up to `length`: each wake sends one item. (The wake of the three
  functions doesn't pile up: five wakes before a wait end that one wait, and the next wait
  sleeps.)
- **A NULL `arg`, `arg->queue` or `arg->item` makes the queue wake do nothing.**
- **Before ending the queue,** have the library let go of the hook.

## Resetting a queue

`queue_reset` empties the queue. **Reset only when no task is blocked sending to it.**
Otherwise the RTOSes differ:

- **FreeRTOS** wakes one blocked sender, which then sends into the emptied queue.
- **CMSIS-RTOS2:** RTX may put the blocked senders' items into the emptied queue; Zephyr's
  layer wakes them with an error.
- **ThreadX** (`tx_queue_flush()`) resumes the blocked senders with success and throws their
  items away: their send returns `true`, and the item is lost.
- **Zephyr** (`k_msgq_purge()`) wakes every blocked sender, and their sends return `false`.
- **POSIX threads and Win32** wake the blocked senders, which then send into the emptied
  queue, and their sends return `true`.

## Ending a queue

**End a queue only when no task is blocked on it** (sending or receiving), **and every
library holding a queue wake on it has let go.** End it with its own pair: `_delete_static`
for `_create_static`, `_delete_heap` for `_create_heap`. What each RTOS does otherwise:

- **FreeRTOS:** deleting a queue a task waits on is undefined.
- **CMSIS-RTOS2:** CMSIS-FreeRTOS built with `heap_1` can't delete a queue: both deletes
  return `false` there.
- **ThreadX:** in `tx_application_define()` the delete is refused (`false`, nothing freed),
  as long as ThreadX's error checking is on. After `_delete_static`, a call on that queue
  returns `false` (`queue_count` 0).
- **Zephyr:** the delete returns `false` while a thread waits on the queue (nothing is
  freed). That is one of Zephyr's runtime checks (`CHECKIF`): with
  `CONFIG_ASSERT_ON_ERRORS` it asserts instead, and with `CONFIG_NO_RUNTIME_CHECKS` it is
  skipped. Without `CONFIG_KERNEL_MEM_POOL`, `rtosal_zephyr_queue_delete_static` can't check
  and returns `true`.
- **POSIX threads and Win32:** the delete returns `false` while a thread waits on the queue.
  After a delete, a call on a queue in your memory returns `false` (`queue_count` 0), in
  practice: it checks a value in the queue's first 4 bytes, which a deleted queue no longer
  holds. After `_delete_heap` the memory is gone: using the queue then is a use-after-free.

## Per RTOS

- **FreeRTOS:** `xQueueCreateStatic()`, `xQueueCreate()`, `xQueueSend()`,
  `xQueueSendFromISR()`, `xQueueReceive()`, `xQueuePeek()`, `uxQueueMessagesWaiting()`,
  `xQueueReset()`, `vQueueDelete()`. Any `QueueHandle_t` works, however it was made.
- **CMSIS-RTOS2:** `osMessageQueueNew()`, `osMessageQueuePut()` (priority 0),
  `osMessageQueueGet()`, `osMessageQueueGetCount()`, `osMessageQueueReset()`,
  `osMessageQueueDelete()`. No peek. With RTX's `OS_OBJ_PTR_CHECK`, control blocks must lie
  in RTX's own memory sections, so `rtosal_cmsis_queue_create_static` gives NULL there.
- **ThreadX:** `tx_queue_create()`, `tx_queue_send()`, `tx_queue_receive()`,
  `tx_queue_info_get()` (the count), `tx_queue_flush()`, `tx_queue_delete()`. No peek. The
  queue must come from the helpers: its record also holds the item size. In
  `tx_application_define()` a send or receive that would wait is refused (`false`), as long
  as ThreadX's error checking is on; a build that defines `TX_DISABLE_ERROR_CHECKING` loses
  that check, and such a call is then undefined there and in an interrupt: don't make it.
- **Zephyr:** a `k_msgq`: `k_msgq_init()`, `k_msgq_put()`, `k_msgq_get()`, `k_msgq_peek()`,
  `k_msgq_num_used_get()`, `k_msgq_purge()`, `k_msgq_cleanup()`. The heap queue is one
  `k_malloc()` for the `k_msgq` and its items, then `k_msgq_init()`. With `CONFIG_USERSPACE`
  it is for kernel-mode threads only. Any `k_msgq` works, however it was made.
- **POSIX threads and Win32:** OpenRTOSAL's own queue (a ring of items, guarded by a mutex,
  with a condition variable for "not empty" and one for "not full"). It must come from the
  helpers.
