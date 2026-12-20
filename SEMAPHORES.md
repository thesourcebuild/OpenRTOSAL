# Semaphores

A semaphore is a counter that tasks take from and give to. A take waits while the count is
0; a give adds one, or hands it straight to a task waiting to take. OpenRTOSAL has one set
of functions for both kinds: a **binary** semaphore is one whose maximum is 1 (a signal: an
interrupt gives, a task takes), a **counting** semaphore one whose maximum is above 1 (it
counts events or free resources). Back to the [README](README.md).

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`; `s` is the
semaphore a create helper returned.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_semaphore_create_static(storage, max, initial)` | a semaphore in your memory, counting up to `max`, starting at `initial` | the semaphore, or NULL |
| `rtosal_<rtos>_semaphore_create_heap(max, initial)` | the same, in memory the helper allocates | the semaphore, or NULL |
| `rtosal_<rtos>_semaphore_delete_static(s)` | ends a semaphore made by `_create_static` | `true` when done |
| `rtosal_<rtos>_semaphore_delete_heap(s)` | ends a semaphore made by `_create_heap`, then frees its memory | `true` when done |
| `rtosal_<rtos>_semaphore_give(s)` | adds one to the count, or hands it to a waiting task | `true` if given; `false` when the count is already `max`, for NULL, or an RTOS error |
| `rtosal_<rtos>_semaphore_give_from_isr(s)` | the same from an interrupt | as `semaphore_give` |
| `rtosal_<rtos>_semaphore_take(s, ms)` | takes one, waiting up to `ms` while the count is 0 | `true` if taken; `false` if not in time, for NULL, or an RTOS error |
| `rtosal_<rtos>_semaphore_count(s)` | the count now | the count; 0 for NULL |

Two arguments differ from this table:

- **CMSIS-RTOS2's `_create_static` takes a control block and its size:**
  `rtosal_cmsis_semaphore_create_static(cb_mem, cb_size, max, initial)` (the size is in
  [CREATING_OBJECTS.md](CREATING_OBJECTS.md)).
- **ThreadX's `_create_heap` takes the byte pool first:**
  `rtosal_threadx_semaphore_create_heap(pool, max, initial)`.

`max` and `initial` are `uint32_t`. `max` 0, `initial` above `max`, or a NULL storage gives
NULL.

Not every adapter has every function:

- **`semaphore_give_from_isr`:** FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr. POSIX threads and
  Win32 have no interrupts.
- **The create helpers, where the configuration allows:** on FreeRTOS,
  `rtosal_freertos_semaphore_create_static` and its delete need
  `configSUPPORT_STATIC_ALLOCATION 1` (`RTOSAL_FREERTOS_HAS_SEMAPHORE_STATIC`), and
  `rtosal_freertos_semaphore_create_heap` and its delete need
  `configSUPPORT_DYNAMIC_ALLOCATION 1` (`RTOSAL_FREERTOS_HAS_SEMAPHORE_HEAP`). On Zephyr,
  `rtosal_zephyr_semaphore_create_heap` and its delete need the heap
  (`RTOSAL_ZEPHYR_HAS_HEAP`). On the other adapters they always exist.

A function that doesn't exist isn't declared: calling it is an error with GCC 14+, Clang 16+
and C++; elsewhere (older GCC or Clang, MSVC compiling C) a warning ("implicit
declaration") and then a link error.

## Examples

A binary semaphore that an interrupt gives and a task takes:

```c
static rtosal_freertos_semaphore_t s_sem;
SemaphoreHandle_t sem = rtosal_freertos_semaphore_create_static(&s_sem, 1U, 0U); /* empty */

void uart_isr(void)
{
  (void)rtosal_freertos_semaphore_give_from_isr(sem);  /* false if already given */
}

/* in the task: */
if (rtosal_freertos_semaphore_take(sem, 100U))         /* waits up to 100 ms */
{
  /* the interrupt happened */
}
```

A counting semaphore for 4 buffers, allocated by the helper:

```c
rtosal_pthread_semaphore_t *free_bufs = rtosal_pthread_semaphore_create_heap(4U, 4U);

if (rtosal_pthread_semaphore_take(free_bufs, RTOSAL_WAIT_FOREVER))   /* one buffer less */
{
  /* ... use a buffer ... */
  (void)rtosal_pthread_semaphore_give(free_bufs);                    /* and back */
}
```

## Handles and memory

| RTOS | Handle (`s`) | `storage` for `_create_static` | `_create_heap` allocates from |
|---|---|---|---|
| FreeRTOS | `SemaphoreHandle_t` | `rtosal_freertos_semaphore_t` | FreeRTOS's heap |
| CMSIS-RTOS2 | `osSemaphoreId_t` | `cb_mem` of `cb_size` bytes | the layer |
| ThreadX | `rtosal_threadx_semaphore_t *` | `rtosal_threadx_semaphore_t` | the byte pool you pass |
| Zephyr | `rtosal_zephyr_semaphore_t *` | `rtosal_zephyr_semaphore_t` | Zephyr's system heap |
| POSIX threads | `rtosal_pthread_semaphore_t *` | `rtosal_pthread_semaphore_t` | `malloc()` |
| Win32 | `rtosal_win32_semaphore_t *` | `rtosal_win32_semaphore_t` | `malloc()` |

## Timeouts

`semaphore_take` takes a timeout `ms` by the rules for every call that waits:
`RTOSAL_NO_WAIT` (0) tries once, `RTOSAL_WAIT_FOREVER` waits until taken, and any other
value is rounded up to ticks, at least one. What "forever" is on each RTOS, and how long
finite waits behave, is in [TIME.md](TIME.md#timeouts); it is the same for semaphores.
On ThreadX, in `tx_application_define()`, take only with `RTOSAL_NO_WAIT`: a take that would
wait is refused there (`false`) as long as ThreadX's error checking is on, and is undefined
in a build that defines `TX_DISABLE_ERROR_CHECKING`.

## Giving at the maximum

A give when the count is already `max` returns `false` and changes nothing, on every RTOS.
For a binary semaphore, that means a second give before the take is lost, by design: one
take sees one signal.

Zephyr needs care here: Zephyr's `k_sem_give()` at the limit silently does nothing and
reports nothing. So `rtosal_zephyr_semaphore_give` holds a lock of OpenRTOSAL's (a
`k_spinlock`: a real lock across CPUs on SMP, interrupts masked on one core) around "is the
count below the limit? then `k_sem_give()`", and returns `false` at the limit. That is exact
only against other gives through OpenRTOSAL: a `k_sem_give()` called directly on the same
semaphore isn't under that lock. It reads the `k_sem`'s `limit` field. In a thread, the whole
is also wrapped in `k_sched_lock()` / `k_sched_unlock()`, so a woken taker of higher priority
runs as soon as the give returns. A cooperative giver (negative priority) is the exception:
Zephyr doesn't preempt it, so the taker runs when the giver next waits or yields. In an
interrupt there is no scheduler lock, and the interrupt's exit reschedules.

The CMSIS-RTOS2 adapter on Zephyr's CMSIS layer doesn't have that lock: the layer itself
checks "at the maximum" and then gives, in two steps, so two gives at the same moment near
the maximum aren't exact.

## Interrupts

Only `semaphore_give_from_isr` may run in an interrupt (and, on ThreadX and Zephyr,
`semaphore_give` too). Everything else is for tasks: `semaphore_take`, `semaphore_count`,
the create helpers and the deletes. On FreeRTOS `semaphore_give` is for tasks, and the
`_from_isr` call requests a context switch with `portYIELD_FROM_ISR()` before the interrupt
returns: right on the Cortex-M, Xtensa and RISC-V ports; check the port's documentation on
others.

## Ending a semaphore

End a semaphore only when no task waits on it, with its own pair: `_delete_static` for
`_create_static`, `_delete_heap` for `_create_heap`. What each RTOS does otherwise is in
"Per RTOS" below.

## Per RTOS

- **FreeRTOS:** `max` 1 makes a binary semaphore (`xSemaphoreCreateBinaryStatic()` /
  `xSemaphoreCreateBinary()`, given once at creation when `initial` is 1). `max` above 1
  makes a counting one (`xSemaphoreCreateCountingStatic()` /
  `xSemaphoreCreateCounting()`), which needs `configUSE_COUNTING_SEMAPHORES 1`
  (`RTOSAL_FREERTOS_HAS_COUNTING_SEMAPHORE`); without it, a create with `max` above 1 gives
  NULL. `max` and `initial` must fit `UBaseType_t`. Give is `xSemaphoreGive()`, from an
  interrupt `xSemaphoreGiveFromISR()`; take is `xSemaphoreTake()`; count is
  `uxSemaphoreGetCount()`. Deleting a semaphore a task waits on is undefined. Any
  `SemaphoreHandle_t` works, however it was made.
- **CMSIS-RTOS2:** `osSemaphoreNew(max, initial, attr)`, `osSemaphoreRelease()` (it returns
  `osErrorResource` at the maximum, and is allowed from an interrupt), `osSemaphoreAcquire()`
  and `osSemaphoreGetCount()`. On RTX `max` is at most `osRtxSemaphoreTokenLimit` (65535). On
  Zephyr's layer heap semaphores come from a pool of `CONFIG_CMSIS_V2_SEMAPHORE_MAX_COUNT`
  (5 by default), which each CMSIS heap thread also uses one of ([THREADS.md](THREADS.md));
  when it is used up, a create waits up to 100 ms and then gives NULL. CMSIS-FreeRTOS built
  with `heap_1` can't delete a semaphore: both deletes return `false`.
- **ThreadX:** a `TX_SEMAPHORE` and its maximum. Give is
  `tx_semaphore_ceiling_put()` with the maximum as the ceiling (`TX_CEILING_EXCEEDED`:
  `false`), allowed from an interrupt; take is `tx_semaphore_get()`; count comes from
  `tx_semaphore_info_get()`. The semaphore must come from the helpers, because its record
  holds the maximum. After `_delete_static`, a call on it returns `false` (count 0). In
  `tx_application_define()` the deletes are refused (`false`, nothing freed) as long as
  ThreadX's error checking is on.
- **Zephyr:** a `k_sem`: `k_sem_init(s, initial, max)`, with `max` from 1 to
  `K_SEM_MAX_LIMIT`; take is `k_sem_take()`, count `k_sem_count_get()`. Give checks whether
  it runs in an interrupt itself (`k_is_in_isr()`), so `rtosal_zephyr_semaphore_give` and
  `rtosal_zephyr_semaphore_give_from_isr` are the same code; the second is the name every
  adapter has for interrupts. Under `CONFIG_USERSPACE` give is for kernel-mode threads.
  `rtosal_zephyr_semaphore_delete_static` has nothing to end and returns `true`.
- **POSIX threads and Win32:** OpenRTOSAL's own semaphore (a count and a maximum under a
  native lock, with a condition variable), because macOS has no unnamed `sem_t` and a Win32
  semaphore can't report its count. It must come from the helpers. Delete returns `false`
  while a thread waits on it. Like the host mutex, each call first checks a value in its
  first 4 bytes, so a semaphore ended by `_delete_static` is refused in practice (`false`,
  count 0); after `_delete_heap` the memory is gone.
