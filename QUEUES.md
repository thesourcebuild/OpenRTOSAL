# Queues

A queue passes items from one task to another. It holds up to `length` items of `item_size`
bytes each. Send copies an item in at the back. Receive copies the oldest item out and takes
it off the queue. So items come out in the order they went in.

A receiver can wait for an item, and a sender can wait for room. An interrupt can send too.

The [README](README.md) lists the other topics.

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`. `q` is the queue
you got from a create helper.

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

A NULL `q` or `item` makes send, receive and peek return `false`, and `queue_count` return 0.

Two adapters take different arguments:

- CMSIS-RTOS2: `rtosal_cmsis_queue_create_static(cb_mem, cb_size, mq_mem, mq_size, item_size,
  length)`. The control block and the items are two buffers, each with its size.
- ThreadX: `rtosal_threadx_queue_create_heap(pool, item_size, length)`. The first argument is
  the byte pool.

`item_size` and `length` are `uint32_t`. A create returns NULL if either is 0, or if `storage`
or `buffer` is NULL. `item_size * length` must also fit in `uint32_t`. The create checks this
before it allocates anything. So a size that is too big gives NULL, never a queue that is too
small for its items. Each RTOS adds its own limits, which its `docs/<rtos>.md` page lists.

Not every adapter has every function:

- `queue_send_from_isr` exists only on FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr. POSIX
  threads and Win32 have no interrupts.
- `queue_peek` exists only on FreeRTOS, Zephyr, POSIX threads and Win32. CMSIS-RTOS2 and
  ThreadX have no peek.
- `rtosal_freertos_queue_wake_from_isr` exists only on FreeRTOS. On CMSIS-RTOS2, ThreadX and
  Zephyr, plain `queue_wake` also works in an interrupt.

On FreeRTOS and Zephyr, some create helpers depend on your configuration. Each `docs/<rtos>.md`
page lists which.

## Examples

A queue in your memory, on FreeRTOS:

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

A queue with its memory from the helper, on Zephyr:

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

## Handles and memory

| RTOS | Handle (`q`) | Control block | Items | `_create_heap` allocates from |
|---|---|---|---|---|
| FreeRTOS | `QueueHandle_t` | `rtosal_freertos_queue_t` | `uint8_t` array of `item_size * length` bytes | FreeRTOS's heap |
| CMSIS-RTOS2 | `osMessageQueueId_t` | `cb_mem`, `cb_size` bytes | `mq_mem`, `mq_size` bytes | the layer |
| ThreadX | `rtosal_threadx_queue_t *` | `rtosal_threadx_queue_t` | `ULONG` array of `RTOSAL_THREADX_QUEUE_WORDS(item_size, length)` words | the byte pool you pass |
| Zephyr | `rtosal_zephyr_queue_t *` | `rtosal_zephyr_queue_t` | `item_size * length` bytes, any alignment | Zephyr's system heap |
| POSIX threads | `rtosal_pthread_queue_t *` | `rtosal_pthread_queue_t` | `item_size * length` bytes | `malloc()` |
| Win32 | `rtosal_win32_queue_t *` | `rtosal_win32_queue_t` | `item_size * length` bytes | `malloc()` |

On CMSIS-RTOS2, `mq_size` must be at least `item_size * length`, and RTX needs more.
[docs/cmsis.md](docs/cmsis.md#queues) shows how much. The `cb_size` each layer needs is in
[CREATING_OBJECTS.md](CREATING_OBJECTS.md).

## Timeouts

`queue_send` and `queue_receive` wait up to `ms`:

- `RTOSAL_NO_WAIT` (0) tries once and doesn't wait.
- `RTOSAL_WAIT_FOREVER` waits until it can send or receive.
- Any other value waits up to that many milliseconds, rounded up to whole ticks.

[TIME.md](TIME.md#timeouts) has what "forever" means on each RTOS, and the longest wait. On
Zephyr, a reset of the queue ends a wait on it with `false`, even a forever one
([Resetting a queue](#resetting-a-queue)).

The wait of the three functions, `rtosal_<rtos>_wait()`, is different. There 0 still sleeps
one tick (a millisecond on the hosts), so a poll loop never spins. So when a library's poll
returns 0 ("poll me again now"):

```c
(void)rtosal_freertos_wait(lib_poll());                  /* sleeps one tick */
(void)rtosal_freertos_queue_receive(q, &m, lib_poll());  /* returns at once */
```

## Interrupts

From an interrupt, use only these:

- `queue_send_from_isr`, on FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr.
- The queue wake: `rtosal_freertos_queue_wake_from_isr` on FreeRTOS, and plain `queue_wake` on
  CMSIS-RTOS2, ThreadX and Zephyr.

Everything else is for tasks only. On FreeRTOS, that includes plain
`rtosal_freertos_queue_wake`.

## The queue wake

Sometimes a task waits in `queue_receive` for its own messages, and a library must also be
able to wake it. The queue wake does both. It is a wake hook (`rtosal_wake_fn_t`), so you give
it to the library's set-wake call. When the library wakes it, it sends an item of your choice
to the queue. The receive then returns, and the task polls the library.

The queue wake takes an `rtosal_<rtos>_queue_wake_t`. It holds the queue and the item to send:

```c
typedef struct { QueueHandle_t queue; const void *item; } rtosal_freertos_queue_wake_t;
```

On the other adapters, `queue` has that adapter's handle type, from the table in
[Handles and memory](#handles-and-memory).

An example with a library `lib`. `lib_set_wake(fn, arg)` takes a wake hook. `lib_poll()` does
the library's work and returns the milliseconds until it needs polling again.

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

Other tasks send `MSG_DATA` items to the same queue with `rtosal_freertos_queue_send()`. If the
library's hook runs in an interrupt, give it `rtosal_freertos_queue_wake_from_isr` instead. On
CMSIS-RTOS2, ThreadX and Zephyr, `queue_wake` works in both.

The rules:

- Keep the `rtosal_<rtos>_queue_wake_t` and its item alive while a library holds the hook. The
  item has the queue's `item_size`.
- The wake sends without waiting. When the queue is full, the wake's item is dropped. Nothing
  is lost if the task polls the library after every item it receives, as the loop above does.
  A full queue means items are already waiting, and the task polls after each one.
- Queue wakes pile up, up to `length`. Each wake sends one item. The wake of the three
  functions is different: several wakes before a wait end only that one wait, and the next
  wait sleeps.
- A NULL `arg`, `arg->queue` or `arg->item` makes the queue wake do nothing.
- Before you end the queue, make the library let go of the hook.

## Resetting a queue

`queue_reset` empties the queue. **Reset only when no task is blocked sending to it.** If one
is, each RTOS treats it differently. On ThreadX, for example, its send returns `true`, but its
item is thrown away.

On Zephyr, reset only when no thread waits on the queue at all. A reset there wakes every
thread that waits on the queue, senders and receivers. Their calls return `false`, even with
`RTOSAL_WAIT_FOREVER`.

## Ending a queue

End a queue only when no task is blocked on it, sending or receiving. Every library that holds
a queue wake on it must also have let go. Use the delete that matches the create:
`_delete_static` for `_create_static`, `_delete_heap` for `_create_heap`.

## Per RTOS

How each RTOS does queues, with its limits and special cases:

- FreeRTOS: [docs/freertos.md](docs/freertos.md#queues)
- CMSIS-RTOS2: [docs/cmsis.md](docs/cmsis.md#queues)
- ThreadX: [docs/threadx.md](docs/threadx.md#queues)
- Zephyr: [docs/zephyr.md](docs/zephyr.md#queues)
- POSIX threads: [docs/posix.md](docs/posix.md#queues)
- Win32: [docs/win32.md](docs/win32.md#queues)
