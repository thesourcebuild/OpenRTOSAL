# Memory pools

A memory pool hands out blocks of one fixed size. It splits a buffer into `count` blocks of
`block_size` bytes each.

- Alloc takes a free block. If none is free, it can wait for one.
- Free gives a block back.

Both take a bounded time, and the buffer never fragments. So a pool suits messages, buffers and
other objects that tasks and interrupts pass to each other.

The [README](README.md) lists the other topics.

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`. `p` is the pool you
got from a create helper.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_pool_create_static(storage, buffer, buffer_words, block_size, count)` | a pool in your memory: its record in `storage`, its blocks in `buffer` | the pool; NULL for a NULL `storage` or `buffer`, `block_size` or `count` 0, a buffer too small or misaligned, sizes beyond the RTOS's limits, or a failure |
| `rtosal_<rtos>_pool_create_heap(block_size, count)` | the same, in memory the helper allocates (record and blocks) | the pool, or NULL |
| `rtosal_<rtos>_pool_delete_static(p)` | ends a pool made by `_create_static` | `true` when done ([below](#ending-a-pool)) |
| `rtosal_<rtos>_pool_delete_heap(p)` | ends a pool made by `_create_heap`, then frees its memory | `true` when done |
| `rtosal_<rtos>_pool_alloc(p, ms)` | takes a free block, waiting up to `ms` for one | the block, or NULL if none came in time, or for NULL |
| `rtosal_<rtos>_pool_alloc_from_isr(p)` | the same without waiting, from an interrupt (not on the hosts) | as `pool_alloc` |
| `rtosal_<rtos>_pool_free(p, block)` | gives `block` back | `true` when done; `false` for NULL, or a pointer that isn't a block of this pool ([below](#allocating-and-freeing)) |
| `rtosal_<rtos>_pool_free_from_isr(p, block)` | the same from an interrupt (not on the hosts) | as `pool_free` |
| `rtosal_<rtos>_pool_available(p)` | counts the free blocks | the count now; 0 for NULL |

`buffer` is an array of `rtosal_<rtos>_pool_word_t`, and `buffer_words` is its length in those
words. `buffer_words`, `block_size`, `count`, `ms` and the count are `uint32_t`.

ThreadX's `_create_heap` takes the byte pool first:
`rtosal_threadx_pool_create_heap(byte_pool, block_size, count)`.

`pool_alloc_from_isr` and `pool_free_from_isr` exist only on FreeRTOS, CMSIS-RTOS2, ThreadX and
Zephyr. POSIX threads and Win32 have no interrupts. On FreeRTOS, CMSIS-RTOS2 and Zephyr, which
pool functions exist depends on your configuration. The macro `RTOSAL_<RTOS>_HAS_POOL` is 1
when they do. Each `docs/<rtos>.md` page lists the other macros and what they need.

## Handles and memory

| RTOS | Handle (`p`) | `storage` for `_create_static` |
|---|---|---|
| FreeRTOS | `rtosal_freertos_pool_t *` | `rtosal_freertos_pool_t` |
| CMSIS-RTOS2 | `rtosal_cmsis_pool_t *` | `rtosal_cmsis_pool_storage_t` (it holds the layer's control block, so there is no `cb_mem` argument) |
| ThreadX | `rtosal_threadx_pool_t *` | `rtosal_threadx_pool_t` |
| Zephyr | `rtosal_zephyr_pool_t *` | `rtosal_zephyr_pool_t` |
| POSIX threads | `rtosal_pthread_pool_t *` | `rtosal_pthread_pool_t` |
| Win32 | `rtosal_win32_pool_t *` | `rtosal_win32_pool_t` |

A pool must come from a create helper, on every RTOS. Its record holds where its blocks are,
and `pool_free` checks that.

## Sizing the buffer

`RTOSAL_<RTOS>_POOL_WORDS(block_size, count)` is the length a static buffer needs, in
`rtosal_<rtos>_pool_word_t`. It includes any space the RTOS needs for each block. With constant
arguments it is a constant, so you can use it as an array size:

```c
/* 8 blocks of 48 bytes: */
static rtosal_zephyr_pool_word_t s_buf[RTOSAL_ZEPHYR_POOL_WORDS(48U, 8U)];
```

Use the macro, not `block_size * count`. Each block is rounded up ([Alignment](#alignment)),
and ThreadX also keeps a pointer before each block.

If the sizes are too big for the RTOS, the create returns NULL. It checks them before it
creates anything, so a size that would overflow is refused, not wrapped. On every RTOS but
Zephyr, all the blocks together must fit in `uint32_t` bytes. Each `docs/<rtos>.md` page has
the other limits.

## Alignment

Every block is aligned to `RTOSAL_<RTOS>_POOL_ALIGN`. That is the alignment of
`rtosal_<rtos>_pool_word_t`, a union of `uint64_t` and `void *`. It is 8 on most targets, such
as x86-64, arm64, Cortex-M, Xtensa and Windows. It is 4 on a few, such as i386 and 32-bit
`native_sim`. C99 has no way to ask for more.

- `block_size` is rounded up to that alignment. It is also at least `sizeof(void *)`, because a
  free block holds a link to the next one.
- Declare a static buffer as an array of `rtosal_<rtos>_pool_word_t`, and it is aligned. A
  buffer that isn't aligned (cast from some other type) makes the create return NULL.
- The heap helpers align their blocks themselves.

## Allocating and freeing

- `pool_alloc(p, ms)` waits up to `ms` for a free block. `RTOSAL_NO_WAIT` (0) doesn't wait, and
  `RTOSAL_WAIT_FOREVER` waits until a block is free. [TIME.md](TIME.md#timeouts) has the rules
  for every call that waits.
- `pool_alloc_from_isr` never waits.
- If a task is waiting in `pool_alloc`, a free hands the block straight to it.
- `pool_free` checks the pointer first. It returns `false` for NULL, for a pointer outside the
  pool's blocks, and for one that isn't at the start of a block.
- Never free a block twice. That is undefined, and the checks don't always catch it.
- `pool_available` counts the free blocks at that moment. Another thread may change the count
  right after.

From an interrupt, use `pool_alloc_from_isr` and `pool_free_from_isr`. The other pool calls are
for tasks. On ThreadX and Zephyr, plain `pool_free` and `pool_available` also work in an
interrupt.

## Example

Frames filled in an interrupt and handled in a task, passed as pointers through a queue
([QUEUES.md](QUEUES.md)) whose items are `frame_t *`:

```c
typedef struct { uint16_t len; uint8_t data[46]; } frame_t;

static rtosal_zephyr_pool_t s_pool_storage;
static rtosal_zephyr_pool_word_t s_frames[RTOSAL_ZEPHYR_POOL_WORDS(sizeof(frame_t), 8U)];
static rtosal_zephyr_pool_t *s_pool;

/* at start-up: */
s_pool = rtosal_zephyr_pool_create_static(&s_pool_storage, s_frames,
                                          (uint32_t)(sizeof(s_frames) / sizeof(s_frames[0])),
                                          (uint32_t)sizeof(frame_t), 8U);

/* in the interrupt: */
frame_t *f = rtosal_zephyr_pool_alloc_from_isr(s_pool);    /* NULL if none is free */

if (f != NULL)
{
  /* ... fill it ... */
  if (!rtosal_zephyr_queue_send_from_isr(q, &f))
  {
    (void)rtosal_zephyr_pool_free_from_isr(s_pool, f);     /* queue full: give it back */
  }
}

/* in the task: */
frame_t *rx;

if (rtosal_zephyr_queue_receive(q, &rx, RTOSAL_WAIT_FOREVER))
{
  /* ... handle rx ... */
  (void)rtosal_zephyr_pool_free(s_pool, rx);
}
```

## Ending a pool

You may delete a pool while blocks are still allocated. Those blocks become invalid, so don't
use them or free them afterwards.

Delete a pool only when no task is waiting in `pool_alloc`. Use the delete that matches the
create: `_delete_static` for `_create_static`, `_delete_heap` for `_create_heap`.

ThreadX, POSIX threads and Win32 refuse to delete a pool while a thread waits in `pool_alloc`:
the delete returns `false`. FreeRTOS, CMSIS-RTOS2 and Zephyr can't tell, and delete the pool
anyway.

## Per RTOS

How each RTOS does memory pools, with its settings and limits:

- FreeRTOS: [docs/freertos.md](docs/freertos.md#memory-pools)
- CMSIS-RTOS2: [docs/cmsis.md](docs/cmsis.md#memory-pools). Here even a `pool_alloc` with
  `RTOSAL_WAIT_FOREVER` can return NULL, so always check the result.
- ThreadX: [docs/threadx.md](docs/threadx.md#memory-pools)
- Zephyr: [docs/zephyr.md](docs/zephyr.md#memory-pools)
- POSIX threads: [docs/posix.md](docs/posix.md#memory-pools)
- Win32: [docs/win32.md](docs/win32.md#memory-pools)
