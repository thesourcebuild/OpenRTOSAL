# Semaphores

A semaphore is a counter. Give adds 1. Take removes 1, and waits while the count is 0.

There are two kinds, and they use the same functions:

- A **binary** semaphore has a maximum of 1. Use it as a signal: an interrupt gives, a task
  takes.
- A **counting** semaphore has a maximum above 1. Use it to count events or free resources.

The [README](README.md) lists the other topics.

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`. `s` is the
semaphore you got from a create helper.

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

Two adapters take different arguments:

- CMSIS-RTOS2: `rtosal_cmsis_semaphore_create_static(cb_mem, cb_size, max, initial)`. The
  sizes are in [CREATING_OBJECTS.md](CREATING_OBJECTS.md).
- ThreadX: `rtosal_threadx_semaphore_create_heap(pool, max, initial)`. The first argument is
  the byte pool.

`max` and `initial` are `uint32_t`. A create returns NULL if `max` is 0, if `initial` is bigger
than `max`, or if `storage` is NULL.

`semaphore_give_from_isr` exists only on FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr. POSIX
threads and Win32 have no interrupts. On FreeRTOS and Zephyr, some create helpers depend on
your configuration. Each `docs/<rtos>.md` page lists which.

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

A counting semaphore for 4 buffers, with its memory from the helper:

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

`semaphore_take(s, ms)` waits up to `ms`:

- `RTOSAL_NO_WAIT` (0) tries once and doesn't wait.
- `RTOSAL_WAIT_FOREVER` waits until it gets the semaphore.
- Any other value waits up to that many milliseconds, rounded up to whole ticks.

[TIME.md](TIME.md#timeouts) has what "forever" means on each RTOS.

## Giving at the maximum

If the count is already at `max`, give returns `false` and nothing changes. So with a binary
semaphore, a second give before the take is lost. That is on purpose: one take, one signal.

This works the same on every RTOS. Zephyr needs extra handling to get it right, which
[docs/zephyr.md](docs/zephyr.md#semaphores) explains.

## Interrupts

From an interrupt, use `semaphore_give_from_isr`. Take, count, create and delete are for tasks
only. On ThreadX and Zephyr, plain `semaphore_give` also works in an interrupt.

## Ending a semaphore

Delete a semaphore only when no task is waiting on it. Use the delete that matches the create:
`_delete_static` for `_create_static`, `_delete_heap` for `_create_heap`.

## Per RTOS

How each RTOS does semaphores, with its limits and special cases:

- FreeRTOS: [docs/freertos.md](docs/freertos.md#semaphores)
- CMSIS-RTOS2: [docs/cmsis.md](docs/cmsis.md#semaphores)
- ThreadX: [docs/threadx.md](docs/threadx.md#semaphores)
- Zephyr: [docs/zephyr.md](docs/zephyr.md#semaphores)
- POSIX threads: [docs/posix.md](docs/posix.md#semaphores)
- Win32: [docs/win32.md](docs/win32.md#semaphores)
