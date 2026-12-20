# Memory pools

A memory pool hands out blocks of one fixed size from a buffer made for them: `count` blocks of
`block_size` bytes. An alloc takes a free block, waiting for one if you let it; a free gives it
back. Both take a bounded time and the buffer never fragments, so a pool suits messages,
buffers and other objects passed between tasks and interrupts. Back to the
[README](README.md).

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`; `p` is the pool a
create helper returned.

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

`buffer` is an array of `rtosal_<rtos>_pool_word_t`, and `buffer_words` its length in those
words; `buffer_words`, `block_size`, `count`, `ms` and the count are `uint32_t`. **ThreadX's
`_create_heap` takes the byte pool first:** `rtosal_threadx_pool_create_heap(byte_pool,
block_size, count)`.

| RTOS | Handle (`p`) | `storage` for `_create_static` |
|---|---|---|
| FreeRTOS | `rtosal_freertos_pool_t *` | `rtosal_freertos_pool_t` |
| CMSIS-RTOS2 | `rtosal_cmsis_pool_t *` | `rtosal_cmsis_pool_storage_t` (the record and the layer's control block: no `cb_mem` argument) |
| ThreadX | `rtosal_threadx_pool_t *` | `rtosal_threadx_pool_t` |
| Zephyr | `rtosal_zephyr_pool_t *` | `rtosal_zephyr_pool_t` |
| POSIX threads | `rtosal_pthread_pool_t *` | `rtosal_pthread_pool_t` |
| Win32 | `rtosal_win32_pool_t *` | `rtosal_win32_pool_t` |

Each record holds the bounds of the pool's blocks, which `pool_free` checks, so a pool must come
from the helpers on every RTOS.

Not every adapter has every function. The macros `RTOSAL_<RTOS>_HAS_POOL` (alloc, free,
available), `..._POOL_STATIC`, `..._POOL_HEAP` and `..._POOL_FROM_ISR` are 1 where their
functions exist ([Per RTOS](#per-rtos)); a function that doesn't exist isn't declared.

## Alignment

**Every block is aligned to `RTOSAL_<RTOS>_POOL_ALIGN`**, the alignment of
`rtosal_<rtos>_pool_word_t`, a union of `uint64_t` and `void *`. It is 8 where the ABI aligns
`uint64_t` to 8 (x86-64, arm64, 32-bit Arm such as Cortex-M, Xtensa, Windows) and 4 on ABIs such
as i386 System V and 32-bit `native_sim`. C99 can't ask for more. (The macro is a `size_t` on
FreeRTOS and ThreadX, a `uint32_t` elsewhere.)

- `block_size` is rounded up to that alignment, and to at least `sizeof(void *)`, because a free
  block holds the link to the next.
- A static buffer declared as an array of `rtosal_<rtos>_pool_word_t` is always aligned. A
  buffer that isn't (cast from something else) gives NULL.
- The heap helpers align their blocks themselves, whatever the RTOS's allocator gives.

## Sizing the buffer

**`RTOSAL_<RTOS>_POOL_WORDS(block_size, count)`** is the length a static buffer needs, in
`rtosal_<rtos>_pool_word_t`, with the RTOS's per-block overhead included. For constant arguments
it is a constant expression, so it sizes an array:

```c
/* 8 blocks of 48 bytes: */
static rtosal_zephyr_pool_word_t s_buf[RTOSAL_ZEPHYR_POOL_WORDS(48U, 8U)];
```

Each adapter also has a macro for the stride, the bytes from one block to the next:

| RTOS | Stride | Overhead per block | Implementation |
|---|---|---|---|
| FreeRTOS | `RTOSAL_FREERTOS_POOL_BLOCK(block_size)` | none | OpenRTOSAL's own: a free list, and a counting semaphore that counts the free blocks |
| CMSIS-RTOS2 | `RTOSAL_CMSIS_POOL_BLOCK_SIZE(block_size)` | none | the layer's memory pool (`osMemoryPoolNew()`), on a buffer OpenRTOSAL gives it |
| ThreadX | `RTOSAL_THREADX_POOL_STRIDE(block_size)`, after `RTOSAL_THREADX_POOL_PAD` bytes at the start | a pointer before each block, rounded up to the alignment (on x86-64 a 13-byte block takes 24 bytes) | ThreadX's block pool (`tx_block_pool_create()`) |
| Zephyr | (`RTOSAL_ZEPHYR_POOL_WORDS` only) | none | a `k_mem_slab` |
| POSIX threads, Win32 | `RTOSAL_PTHREAD_POOL_STRIDE(block_size)`, `RTOSAL_WIN32_POOL_STRIDE(block_size)` | none | OpenRTOSAL's own: a free list under a lock, with a condition variable |

The sizes must fit the RTOS's limits, checked in 64 bits before anything is created; otherwise
NULL. Everywhere but on Zephyr, the blocks together must fit in `uint32_t` bytes, and:

- **FreeRTOS:** `count` must fit `UBaseType_t` (the semaphore's count), the sizes `size_t`.
- **CMSIS-RTOS2:** RTX refuses some large combinations of `count` and `block_size` on its own.
- **ThreadX:** `count` must fit `UINT`, the stride and the total `ULONG`.
- **Zephyr:** one block, once rounded, must fit in `uint32_t` bytes, and the total in `size_t`
  (for the heap pool, with its record).

## Allocating and freeing

- **`pool_alloc` waits up to `ms`** by the rules of every call that waits
  ([TIME.md](TIME.md#timeouts)). On CMSIS-RTOS2 a forever alloc is one call to the layer, which
  reports no reason for a NULL, so it may end early (NULL), on a suspend or resume for one. On
  ThreadX, in `tx_application_define()` and in a timer callback, alloc only with
  `RTOSAL_NO_WAIT`.
- **`pool_alloc_from_isr` never waits.**
- **`pool_free` checks the pointer before the RTOS sees it:** `false` for NULL, a pointer outside
  the pool's blocks, or one not at a block's start. Zephyr would panic on a foreign pointer, and
  ThreadX would read a pool's address from the bytes before it.
- **A double free is undefined.** The block passes those checks and is linked twice. (The hosts
  and CMSIS-FreeRTOS refuse a free when every block is already free, which catches some.)
- **A free while an alloc waits** hands the block to the waiting thread.
- **`pool_available`** counts the free blocks at that moment; another thread may change it at
  once.

Where they may run:

- **In an interrupt:** `pool_alloc_from_isr` and `pool_free_from_isr` on FreeRTOS, CMSIS-RTOS2,
  ThreadX and Zephyr. On ThreadX and Zephyr `pool_free` and `pool_available` may run there too
  (and on ThreadX in a timer callback).
- **Everything else is for tasks:** the creates (FreeRTOS, CMSIS-RTOS2 and ThreadX also allow
  start-up code), the deletes, `pool_alloc`, and on FreeRTOS and CMSIS-RTOS2 `pool_free` and
  `pool_available`. POSIX threads and Win32 allow any thread.

## Ending a pool

**A pool may be deleted while blocks are still allocated:** they become invalid, so don't use
or free them afterwards. **End a pool only when no thread waits in `pool_alloc`**, with its own
pair: `_delete_static` for `_create_static`, `_delete_heap` for `_create_heap`.

- **ThreadX, POSIX threads and Win32** return `false` while a thread waits in `pool_alloc`, and
  end nothing. ThreadX also refuses a delete in `tx_application_define()`, in an interrupt and in
  a timer callback.
- **FreeRTOS, CMSIS-RTOS2 and Zephyr** can't tell, and end the pool anyway: deleting a pool a
  task waits on is your error there. Zephyr's `_delete_static` has nothing to end and returns
  `true`.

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

## Per RTOS

- **FreeRTOS:** OpenRTOSAL's own pool (FreeRTOS has none). The pools need
  `configUSE_COUNTING_SEMAPHORES 1` and aren't declared under the MPU wrappers (their critical
  sections would fault in unprivileged tasks). The static helpers also need
  `configSUPPORT_STATIC_ALLOCATION 1`; a heap pool is one `pvPortMalloc()` with a static
  semaphore inside, so the heap helpers need both allocation switches.
- **CMSIS-RTOS2:** the layer's memory pool, on a buffer the adapter gives it, so `pool_free` can
  check the pointer first. Static pools need RTX (`RTOSAL_CMSIS_RTX`), Zephyr's layer or a
  build-wide `RTOSAL_CMSIS_POOL_CB_SIZE`
  ([CREATING_OBJECTS.md](CREATING_OBJECTS.md#settings-per-rtos)).
  A heap pool takes its record and its blocks from `malloc()`, and the control block from the
  layer. **On Zephyr's layer the pools need Zephyr's system heap** (`K_HEAP_MEM_POOL_SIZE` above
  0), static ones too, because the layer's `osMemoryPoolNew()` calls `k_calloc()`: without it
  no pool function is declared.
- **ThreadX:** a `TX_BLOCK_POOL` in the record. A heap pool is one block from the byte pool you
  pass, with room to align the blocks from the address it gets. After the create the adapter
  checks that ThreadX made exactly `count` blocks. Always declared.
- **Zephyr:** a `k_mem_slab` in the record. A heap pool is one `k_aligned_alloc()` for the
  record and the blocks, and needs Zephyr's heap (`RTOSAL_ZEPHYR_HAS_HEAP`).
- **POSIX threads and Win32:** OpenRTOSAL's own pool, from one `malloc()` for a heap pool.
  `pool_alloc` hands out the most recently freed block first.

More in [docs/freertos.md](docs/freertos.md#memory-pools),
[docs/cmsis.md](docs/cmsis.md#memory-pools), [docs/threadx.md](docs/threadx.md#memory-pools),
[docs/zephyr.md](docs/zephyr.md#memory-pools), [docs/posix.md](docs/posix.md#memory-pools) and
[docs/win32.md](docs/win32.md#memory-pools).