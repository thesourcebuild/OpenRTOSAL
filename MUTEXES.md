# Mutexes

A mutex lets only one task at a time into a piece of code. The task that locks the mutex owns
it until it unlocks it. If another task tries to lock it meanwhile, that task waits.

You can use a mutex in three ways:

- The **lock hook**, which you hand to a library.
- The **timed lock**, a lock with a timeout, for your own code.
- A **recursive mutex**, which its owner may lock again.

How to create the plain mutex, with `rtosal_<rtos>_mutex_create_static()` and
`rtosal_<rtos>_mutex_create_heap()`, is in [CREATING_OBJECTS.md](CREATING_OBJECTS.md). The
[README](README.md) lists the other topics.

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`. `m` is the mutex
you got from a create helper.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_lock(m, take)` | the lock hook a library takes (`rtosal_lock_fn_t`): `take` true locks, waiting as long as needed; `false` unlocks | `true` when done |
| `rtosal_<rtos>_mutex_lock(m, ms)` | locks `m`, waiting up to `ms` | `true` if locked; `false` if not in time, for NULL, or an RTOS error |
| `rtosal_<rtos>_mutex_unlock(m)` | unlocks `m` | `true` when done; `false` if the caller doesn't hold it (where the RTOS can tell, below), for NULL, or an RTOS error |
| `rtosal_<rtos>_recursive_mutex_lock(m, ms)` | locks a recursive mutex, also when the caller holds it already | as `mutex_lock` |
| `rtosal_<rtos>_recursive_mutex_unlock(m)` | undoes one lock of a recursive mutex | as `mutex_unlock` |
| `rtosal_<rtos>_recursive_lock(m, take)` | the lock hook on a recursive mutex (`rtosal_lock_fn_t`) | as `lock` |

**Never call a mutex function from an interrupt.**

## The timed lock

The lock hook is the timed lock with no time limit. `rtosal_<rtos>_lock(m, true)` is
`rtosal_<rtos>_mutex_lock(m, RTOSAL_WAIT_FOREVER)`, and `rtosal_<rtos>_lock(m, false)` is
`rtosal_<rtos>_mutex_unlock(m)`. So a library can use a mutex through the hook while your own
code locks the same mutex with a timeout:

```c
static rtosal_zephyr_mutex_t s_m;
rtosal_zephyr_mutex_t *m = rtosal_zephyr_mutex_create_static(&s_m);

if (rtosal_zephyr_mutex_lock(m, 50U))                  /* waits up to 50 ms */
{
  /* ... */
  (void)rtosal_zephyr_mutex_unlock(m);
}
```

Hand the lock to a library from a running task, once the scheduler or kernel runs. A library
may test the lock when you hand it over, and only a running task can wait on a mutex.
[CREATING_OBJECTS.md](CREATING_OBJECTS.md) shows how to hand it over.

## Timeouts

`mutex_lock(m, ms)` and `recursive_mutex_lock(m, ms)` wait up to `ms`:

- `RTOSAL_NO_WAIT` (0) tries once and doesn't wait.
- `RTOSAL_WAIT_FOREVER` waits until it gets the mutex.
- Any other value waits up to that many milliseconds, rounded up to whole ticks.

[TIME.md](TIME.md#timeouts) has what "forever" means on each RTOS.

## What each RTOS does

The RTOSes differ in two cases: when the owner locks a plain mutex again, and when a task
unlocks a mutex it doesn't hold. Only some have priority inheritance.

| RTOS | Handle (`m`) | The owner locks a plain mutex again | An unlock by a task that doesn't hold it | Priority inheritance |
|---|---|---|---|---|
| FreeRTOS | `SemaphoreHandle_t` | it waits: `false` after the timeout (`RTOSAL_WAIT_FOREVER` deadlocks) | an assert, or `false` with `INCLUDE_xSemaphoreGetMutexHolder 1` | yes |
| CMSIS-RTOS2 | `osMutexId_t` | RTX and CMSIS-FreeRTOS: it waits, as on FreeRTOS; Zephyr's layer: `true` | `false` | yes |
| ThreadX | `rtosal_threadx_mutex_t *` | `true` (its mutexes are always recursive) | `false` | yes |
| Zephyr | `rtosal_zephyr_mutex_t *` | `true` (its mutexes are always recursive) | `false` | yes |
| POSIX threads | `rtosal_pthread_mutex_t *` | `false` at once | `false` | no |
| Win32 | `rtosal_win32_mutex_t *` | `false` at once | `false` | no |

An unlock of a mutex that nobody holds returns `false` on every RTOS.

## Recursive mutexes

The task that holds a recursive mutex may lock it again. Each lock needs its own unlock. The
mutex is free again after the last unlock.

Use each mutex only with the calls of its kind. Don't mix the plain and the recursive calls on
one mutex.

| RTOS | In your memory | Allocated by the helper |
|---|---|---|
| FreeRTOS | `rtosal_freertos_recursive_mutex_create_static(&storage)` | `rtosal_freertos_recursive_mutex_create_heap()` |
| CMSIS-RTOS2 | `rtosal_cmsis_recursive_mutex_create_static(cb_mem, cb_size)` | `rtosal_cmsis_recursive_mutex_create_heap()` |
| ThreadX | `rtosal_threadx_recursive_mutex_create_static(&storage)` | `rtosal_threadx_recursive_mutex_create_heap(pool)` |
| Zephyr | `rtosal_zephyr_recursive_mutex_create_static(&storage)` | `rtosal_zephyr_recursive_mutex_create_heap()` |
| POSIX threads | `rtosal_pthread_recursive_mutex_create_static(&storage)` | `rtosal_pthread_recursive_mutex_create_heap()` |
| Win32 | `rtosal_win32_recursive_mutex_create_static(&storage)` | `rtosal_win32_recursive_mutex_create_heap()` |

`storage` is of the type `rtosal_<rtos>_recursive_mutex_t`. On CMSIS-RTOS2, `cb_size` is the
same as for a plain mutex ([CREATING_OBJECTS.md](CREATING_OBJECTS.md)).

```c
static rtosal_freertos_recursive_mutex_t s_rm;
SemaphoreHandle_t rm = rtosal_freertos_recursive_mutex_create_static(&s_rm);

if (rtosal_freertos_recursive_mutex_lock(rm, RTOSAL_WAIT_FOREVER))
{
  if (rtosal_freertos_recursive_mutex_lock(rm, RTOSAL_NO_WAIT))   /* again: true */
  {
    (void)rtosal_freertos_recursive_mutex_unlock(rm);
  }
  (void)rtosal_freertos_recursive_mutex_unlock(rm);                /* free again */
}
```

For a library, `rtosal_<rtos>_recursive_lock` is the lock hook on a recursive mutex. It has
the same shape as the plain hook, so you hand it over the same way:
`lib_set_lock(rtosal_freertos_recursive_lock, rm)`.

On ThreadX and Zephyr every mutex is recursive, so a recursive mutex there is the same object
as a plain one. How many times the owner may lock a recursive mutex depends on the RTOS.

On FreeRTOS and CMSIS-FreeRTOS, recursive mutexes need `configUSE_RECURSIVE_MUTEXES 1`. On
FreeRTOS and Zephyr, some create helpers also depend on your configuration. Each
`docs/<rtos>.md` page lists which.

## The host mutex (POSIX threads and Win32)

On POSIX threads and Win32, the mutex is OpenRTOSAL's own, built around the system's own
lock: a recursive `pthread_mutex_t` on POSIX threads, an SRW lock on Win32. So it is as fast
as the system's lock, and every host still gets a timed lock, a recursive mutex and the checks
below. `rtosal_pthread_mutex_t` and `rtosal_win32_mutex_t` are this mutex, and the recursive
types are the same structure.

- **Only a mutex made by the helpers works.** That means `rtosal_pthread_mutex_create_static()`
  or `rtosal_pthread_mutex_create_heap()`, `rtosal_win32_mutex_create_static()` or
  `rtosal_win32_mutex_create_heap()`, or the recursive helpers. A raw `pthread_mutex_t` or
  `SRWLOCK` doesn't work. The compiler can't catch this, because the hook takes `void *`. Even
  `rtosal_win32_mutex_t m = SRWLOCK_INIT;` compiles, but it isn't a working lock.
- Each call first checks a value in the first 4 bytes of the mutex. The helpers set it, and
  the deletes clear it. So a raw lock, another kind of OpenRTOSAL object, or a mutex ended by
  `_delete_static` is refused with `false`. This is a safety net, not a guarantee: those bytes
  could hold any value. After `_delete_heap` the memory is gone, and using the mutex is a
  use-after-free.
- When the owner locks a plain mutex again, the lock returns `false` at once. It doesn't
  deadlock. A recursive mutex counts the locks instead, up to `UINT32_MAX` (on macOS 65,535,
  the system's own limit), and each lock needs its own unlock.
- An unlock by a thread that doesn't hold the mutex returns `false`.
- The delete returns `false` while the mutex is held or a thread waits on it.
- A thread may delete the mutex, and free its memory, as soon as it has locked and unlocked
  it, even while the unlock of the thread before it is still returning. POSIX allows the same
  with its own mutexes.
- There is no priority inheritance.

## Ending a mutex

End a mutex only when no task holds it or waits on it, and after every library has let go of
it. Use the delete that matches the create: `_delete_static` for `_create_static`,
`_delete_heap` for `_create_heap`. For a recursive mutex these are
`rtosal_<rtos>_recursive_mutex_delete_static(m)` and
`rtosal_<rtos>_recursive_mutex_delete_heap(m)`.

## Per RTOS

How each RTOS does mutexes, with its limits and special cases:

- FreeRTOS: [docs/freertos.md](docs/freertos.md#mutexes)
- CMSIS-RTOS2: [docs/cmsis.md](docs/cmsis.md#mutexes)
- ThreadX: [docs/threadx.md](docs/threadx.md#mutexes)
- Zephyr: [docs/zephyr.md](docs/zephyr.md#mutexes)
- POSIX threads: [docs/posix.md](docs/posix.md#mutexes)
- Win32: [docs/win32.md](docs/win32.md#mutexes)
