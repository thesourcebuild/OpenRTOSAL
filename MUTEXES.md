# Mutexes

A mutex lets one task at a time into a piece of code: the task that locks it owns it until
it unlocks it, and another task that locks it meanwhile waits. OpenRTOSAL has three ways to
use one: the lock hook a library takes, a lock with a timeout for your own code, and a
recursive mutex, which its owner may lock again. Back to the [README](README.md).

Creating the plain mutex, `rtosal_<rtos>_mutex_create_static()` and
`rtosal_<rtos>_mutex_create_heap()`, is in [CREATING_OBJECTS.md](CREATING_OBJECTS.md).

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`; `m` is the mutex
a create helper returned.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_lock(m, take)` | the lock hook a library takes (`rtosal_lock_fn_t`): `take` true locks, waiting as long as needed; `false` unlocks | `true` when done |
| `rtosal_<rtos>_mutex_lock(m, ms)` | locks `m`, waiting up to `ms` | `true` if locked; `false` if not in time, for NULL, or an RTOS error |
| `rtosal_<rtos>_mutex_unlock(m)` | unlocks `m` | `true` when done; `false` if the caller doesn't hold it (where the RTOS can tell, below), for NULL, or an RTOS error |
| `rtosal_<rtos>_recursive_mutex_lock(m, ms)` | locks a recursive mutex, also when the caller holds it already | as `mutex_lock` |
| `rtosal_<rtos>_recursive_mutex_unlock(m)` | undoes one lock of a recursive mutex | as `mutex_unlock` |
| `rtosal_<rtos>_recursive_lock(m, take)` | the lock hook on a recursive mutex (`rtosal_lock_fn_t`) | as `lock` |

The lock hook is the timed lock without a time limit: `rtosal_<rtos>_lock(m, true)` is
`rtosal_<rtos>_mutex_lock(m, RTOSAL_WAIT_FOREVER)`, and `rtosal_<rtos>_lock(m, false)` is
`rtosal_<rtos>_mutex_unlock(m)`. So a library can use a mutex through the hook while your
own code locks the same mutex with a timeout:

```c
static rtosal_zephyr_mutex_t s_m;
rtosal_zephyr_mutex_t *m = rtosal_zephyr_mutex_create_static(&s_m);

if (rtosal_zephyr_mutex_lock(m, 50U))                  /* waits up to 50 ms */
{
  /* ... */
  (void)rtosal_zephyr_mutex_unlock(m);
}
```

**Never call a mutex function from an interrupt.** A library that tests the lock when it is
given one must be handed it from a running task, once the scheduler or kernel runs
([CREATING_OBJECTS.md](CREATING_OBJECTS.md)).

## Timeouts

`ms` follows the rules for every call that waits: `RTOSAL_NO_WAIT` (0) tries once,
`RTOSAL_WAIT_FOREVER` waits until the mutex is held, and any other value is rounded up to
ticks, at least one. What "forever" is on each RTOS, and how long finite waits behave, is in
[QUEUES.md](QUEUES.md#timeouts); it is the same for mutexes. Two points matter most here:

- **CMSIS-RTOS2:** on RTX and CMSIS-FreeRTOS, suspending or resuming a thread that waits for
  a mutex ends its wait early. A forever wait (the lock hook too) then waits again while the
  kernel runs; a finite wait returns `false` early. On CMSIS-FreeRTOS no lock may wait while
  the kernel is locked: FreeRTOS asserts.
- **ThreadX:** in `tx_application_define()` a lock that would wait is refused (`false`,
  `TX_WAIT_ERROR`), as long as ThreadX's error checking is on. A build that defines
  `TX_DISABLE_ERROR_CHECKING` loses that check, and such a lock is then undefined there:
  lock only with `RTOSAL_NO_WAIT` in `tx_application_define()`, or not at all.

## What each RTOS does

| RTOS | Handle (`m`) | The owner locks a plain mutex again | An unlock by a task that doesn't hold it | Priority inheritance |
|---|---|---|---|---|
| FreeRTOS | `SemaphoreHandle_t` | it waits: `false` after the timeout (`RTOSAL_WAIT_FOREVER` deadlocks) | an assert, or `false` with `INCLUDE_xSemaphoreGetMutexHolder 1` (below) | yes |
| CMSIS-RTOS2 | `osMutexId_t` | RTX and CMSIS-FreeRTOS: it waits, as on FreeRTOS; Zephyr's layer: `true` | `false` | yes |
| ThreadX | `rtosal_threadx_mutex_t *` | `true` (its mutexes are always recursive) | `false` | yes |
| Zephyr | `rtosal_zephyr_mutex_t *` | `true` (its mutexes are always recursive) | `false` | yes |
| POSIX threads | `rtosal_pthread_mutex_t *` | `false` at once | `false` | no |
| Win32 | `rtosal_win32_mutex_t *` | `false` at once | `false` | no |

An unlock of a mutex nobody holds returns `false` on every RTOS.

- **FreeRTOS:** `xSemaphoreTake()` / `xSemaphoreGive()`. An unlock by a task that doesn't
  hold the mutex trips FreeRTOS's assert (in `xTaskPriorityDisinherit()`), unless the build
  has `INCLUDE_xSemaphoreGetMutexHolder 1` and `configUSE_MUTEXES 1`. Then the unlock (the
  hook's too) first asks for the holder and returns `false` when another task holds the
  mutex, at the cost of a critical section per unlock. That switch is 0 by default upstream
  and 1 in ESP-IDF. A binary semaphore used as the lock has no holder and still unlocks.
- **CMSIS-RTOS2:** `osMutexAcquire()` / `osMutexRelease()`; both create helpers ask for
  priority inheritance (`osMutexPrioInherit`). RTX (`osErrorResource`) and Zephyr's layer
  (`-EPERM`) refuse an unlock by a thread that doesn't hold the mutex themselves.
  CMSIS-FreeRTOS would assert, so elsewhere the adapter first asks `osMutexGetOwner()` and
  returns `false` when another thread owns the mutex: that costs two calls per unlock.
  Defining `RTOSAL_CMSIS_RTX` on RTX drops this check (RTX doesn't need it), and it is never
  compiled under `__ZEPHYR__`. On Zephyr's layer `-EPERM` is one of Zephyr's runtime checks
  (`CHECKIF`): with `CONFIG_ASSERT_ON_ERRORS` it asserts instead, and with
  `CONFIG_NO_RUNTIME_CHECKS` it is skipped. Heap mutexes there (recursive ones too) come
  from a pool of `CONFIG_CMSIS_V2_MUTEX_MAX_COUNT` (5 by default); when it is used up, a
  create waits up to 100 ms and then gives NULL. CMSIS-FreeRTOS built with `heap_1` can't
  delete a mutex: both deletes return `false`.
- **ThreadX:** `tx_mutex_get()` / `tx_mutex_put()`, with priority inheritance
  (`TX_INHERIT`). The owner may lock again, with no limit checked, and each lock needs its
  own unlock; a library that never nests its lock doesn't notice. An unlock by a thread that
  doesn't own the mutex gives `false` (`TX_NOT_OWNED`). When a thread ends or is deleted
  holding a mutex, ThreadX releases it.
- **Zephyr:** `k_mutex_lock()` / `k_mutex_unlock()`; a `k_mutex` has priority inheritance.
  The owner may lock again (the depth isn't checked for overflow), and each lock needs its
  own unlock. An unlock by a thread that doesn't hold it (`-EPERM`) or of a mutex nobody
  holds (`-EINVAL`) returns `false`. Both are Zephyr's runtime checks (`CHECKIF`): with
  `CONFIG_ASSERT_ON_ERRORS` they assert instead, and with `CONFIG_NO_RUNTIME_CHECKS` they are
  skipped and the unlock goes ahead. `rtosal_zephyr_mutex_delete_static` has nothing to end
  and returns `true`.
- **POSIX threads and Win32:** OpenRTOSAL's own mutex: see
  [The host mutex](#the-host-mutex-posix-threads-and-win32).

## The recursive mutex

A recursive mutex may be locked again by the task that holds it. Each lock needs its own
unlock; the mutex is free again after the last one. Use a mutex only with the calls of its
kind: mixing the plain and the recursive calls on one mutex is wrong.

| RTOS | In your memory | Allocated by the helper |
|---|---|---|
| FreeRTOS | `rtosal_freertos_recursive_mutex_create_static(&storage)` | `rtosal_freertos_recursive_mutex_create_heap()` |
| CMSIS-RTOS2 | `rtosal_cmsis_recursive_mutex_create_static(cb_mem, cb_size)` | `rtosal_cmsis_recursive_mutex_create_heap()` |
| ThreadX | `rtosal_threadx_recursive_mutex_create_static(&storage)` | `rtosal_threadx_recursive_mutex_create_heap(pool)` |
| Zephyr | `rtosal_zephyr_recursive_mutex_create_static(&storage)` | `rtosal_zephyr_recursive_mutex_create_heap()` |
| POSIX threads | `rtosal_pthread_recursive_mutex_create_static(&storage)` | `rtosal_pthread_recursive_mutex_create_heap()` |
| Win32 | `rtosal_win32_recursive_mutex_create_static(&storage)` | `rtosal_win32_recursive_mutex_create_heap()` |

`storage` is of the type `rtosal_<rtos>_recursive_mutex_t`; CMSIS-RTOS2's `cb_size` is a
mutex's ([CREATING_OBJECTS.md](CREATING_OBJECTS.md)). End it with
`rtosal_<rtos>_recursive_mutex_delete_static(m)` or
`rtosal_<rtos>_recursive_mutex_delete_heap(m)`, as it was made.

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
the same shape as the plain hook, so a library's set-lock call takes it the same way:
`lib_set_lock(rtosal_freertos_recursive_lock, rm)`.

Per RTOS:

- **FreeRTOS:** `xSemaphoreCreateRecursiveMutexStatic()` /
  `xSemaphoreCreateRecursiveMutex()`, `xSemaphoreTakeRecursive()` /
  `xSemaphoreGiveRecursive()`. Its functions need `configUSE_RECURSIVE_MUTEXES 1`
  (`RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX`: the lock, the unlock and the hook);
  `rtosal_freertos_recursive_mutex_create_static` and its delete also need
  `configSUPPORT_STATIC_ALLOCATION 1` (`RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_STATIC`), and
  `rtosal_freertos_recursive_mutex_create_heap` and its delete
  `configSUPPORT_DYNAMIC_ALLOCATION 1` (`RTOSAL_FREERTOS_HAS_RECURSIVE_MUTEX_HEAP`).
  FreeRTOS counts the depth in `UBaseType_t`, unchecked. An unlock by a task that doesn't
  hold it returns `false`.
- **CMSIS-RTOS2:** `osMutexNew()` with `osMutexRecursive | osMutexPrioInherit`. On
  CMSIS-FreeRTOS it needs `configUSE_RECURSIVE_MUTEXES 1` (otherwise the create gives NULL).
  RTX allows a depth of `osRtxMutexLockLimit` (255).
- **ThreadX and Zephyr:** their mutexes are always recursive, so a recursive mutex is the
  same object as a mutex: `rtosal_threadx_recursive_mutex_t` and
  `rtosal_zephyr_recursive_mutex_t` are the mutex types, and each `recursive_` function is a
  real function that calls the plain one (so `rtosal_threadx_recursive_lock` and
  `rtosal_zephyr_recursive_lock` have addresses to hand to a library). The depth isn't
  checked. On Zephyr, `rtosal_zephyr_recursive_mutex_create_heap` and its delete need the
  heap (`RTOSAL_ZEPHYR_HAS_HEAP`).
- **POSIX threads and Win32:** the host mutex below, made with its recursive flag on. The
  depth goes up to `UINT32_MAX`; a lock beyond that returns `false`.

## The host mutex (POSIX threads and Win32)

POSIX threads and Win32 use OpenRTOSAL's own mutex, because Win32's `SRWLOCK` has neither a
timed nor a recursive lock, and macOS has no `pthread_mutex_timedlock()`. It is a native lock
(`pthread_mutex_t` or `SRWLOCK`) with a condition variable, an owner, a depth and a count of
waiting threads. `rtosal_pthread_mutex_t` and `rtosal_win32_mutex_t` are this structure, and
the recursive types are the same structure.

- **Only a mutex made by the helpers works**: `rtosal_pthread_mutex_create_static()` /
  `rtosal_pthread_mutex_create_heap()`, `rtosal_win32_mutex_create_static()` /
  `rtosal_win32_mutex_create_heap()`, or the recursive helpers. Since 0.3.0 the lock no
  longer takes a raw `pthread_mutex_t` or `SRWLOCK`, and the compiler can't catch it,
  because the hook takes `void *`. Even `rtosal_win32_mutex_t m = SRWLOCK_INIT;` still
  compiles, but it isn't a working lock.
- **A safety net, not a guarantee:** each call first reads the object's first 4 bytes and
  returns `false` unless they hold the mutex's own value, which the helpers set and the
  deletes clear. So a raw `pthread_mutex_t` or `SRWLOCK`, or a mutex already ended by
  `_delete_static`, is refused in practice, instead of being read past its end. Not by
  guarantee: those bytes could hold any value. And only while the memory still exists:
  using a mutex after `_delete_heap` is a use-after-free. The semaphore and the queue have
  values of their own, so neither passes as a mutex.
- **A second lock by the owner of a plain mutex returns `false` at once** (no deadlock). A
  recursive mutex counts it instead, up to `UINT32_MAX` locks, each needing its own unlock.
- **An unlock by a thread that doesn't hold the mutex returns `false`.**
- **Deleting returns `false` while the mutex is held or a thread waits on it.**
- **No priority inheritance.**
- **Win32 keeps the owner by thread id,** and Windows reuses the id of a thread that has
  exited: a mutex left locked by a thread that exited may look owned by a newer thread with
  that id.
- **Timed waits:** on POSIX threads against `CLOCK_MONOTONIC` (macOS: `CLOCK_REALTIME`), on
  Win32 against `GetTickCount64()`, whose ticks are about 15.6 ms
  ([QUEUES.md](QUEUES.md#timeouts)).
- **Changed in 0.3.0 on Win32:** a second lock by the owner used to deadlock, an unlock by
  another thread used to be undefined, and a delete of a held mutex used to return `true`.
