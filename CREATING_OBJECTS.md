# Creating the lock and the wake

How to create the objects OpenRTOSAL's adapters take: the mutex for the lock, and the wake
object on the RTOSes that need one. Back to the [README](README.md).

The lock needs a mutex. The wake needs an object too on ThreadX, Zephyr, POSIX and Win32,
but not on FreeRTOS or CMSIS-RTOS2. OpenRTOSAL creates them for you, in one of two ways:

- **Static, in memory you own:** `_init(&storage)`. `storage` is a variable you declare,
  usually `static`, of the adapter's type (`rtosal_zephyr_mutex_t`, `rtosal_zephyr_wake_t`,
  ...). End it with `_deinit()`.
- **Dynamic, from the heap:** `_create()`. End it with `_delete()`, which frees the memory.

Both return the object to hand to the library, or NULL if they failed. Static:

```c
static rtosal_zephyr_mutex_t s_mutex;
rtosal_zephyr_mutex_t *mutex = rtosal_zephyr_mutex_init(&s_mutex);
```

Dynamic:

```c
rtosal_zephyr_mutex_t *mutex = rtosal_zephyr_mutex_create();
```

Either way, you hand it on the same way:

```c
owlink_set_lock(&wifi, rtosal_zephyr_lock, mutex);
```

## The lock

| RTOS | Static | Dynamic |
|---|---|---|
| FreeRTOS | `rtosal_freertos_mutex_init(&storage)` | `rtosal_freertos_mutex_create()` |
| CMSIS-RTOS2 | `rtosal_cmsis_mutex_init(cb_mem, cb_size)` | `rtosal_cmsis_mutex_create()` |
| ThreadX | `rtosal_threadx_mutex_init(&storage)` | `rtosal_threadx_mutex_create(pool)` |
| Zephyr | `rtosal_zephyr_mutex_init(&storage)` | `rtosal_zephyr_mutex_create()` |
| POSIX threads | `rtosal_pthread_mutex_init(&storage)` | `rtosal_pthread_mutex_create()` |
| Win32 | `rtosal_win32_mutex_init(&storage)` | `rtosal_win32_mutex_create()` |

## The wake

**FreeRTOS and CMSIS-RTOS2: nothing to create.** The wake goes straight to the waiting task.
In that task, call `rtosal_freertos_wake_self()` (or `rtosal_cmsis_wake_self()`) and hand
the result to the library. Call it only there: it returns whichever task calls it, and the
hook would wake that one.

**ThreadX, Zephyr, POSIX and Win32: create a wake object.**

| RTOS | Static | Dynamic |
|---|---|---|
| ThreadX | `rtosal_threadx_wake_init(&storage)` | `rtosal_threadx_wake_create(pool)` |
| Zephyr | `rtosal_zephyr_wake_init(&storage)` | `rtosal_zephyr_wake_create()` |
| POSIX threads | `rtosal_pthread_wake_init(&storage)` | `rtosal_pthread_wake_create()` |
| Win32 | none (an event is always a kernel object) | `rtosal_win32_wake_create()` |

## Per RTOS

A helper your RTOS's configuration can't support isn't declared, so calling it is a compile
error that names it, not a link error.

- **FreeRTOS:** the mutex helpers need `configUSE_MUTEXES 1`. `_mutex_init()` also needs
  `configSUPPORT_STATIC_ALLOCATION 1`, and `_mutex_create()` needs
  `configSUPPORT_DYNAMIC_ALLOCATION 1`. `_wake_self()` needs
  `INCLUDE_xTaskGetCurrentTaskHandle 1` or `configUSE_MUTEXES 1`. It returns NULL before the
  scheduler has started, if FreeRTOS can tell (`INCLUDE_xTaskGetSchedulerState 1` or
  `configUSE_TIMERS 1`). `RTOSAL_FREERTOS_HAS_MUTEX_INIT`, `RTOSAL_FREERTOS_HAS_MUTEX_CREATE`
  and `RTOSAL_FREERTOS_HAS_WAKE_SELF` are 1 for the helpers that exist.
- **CMSIS-RTOS2:** there is no storage type, because the control block's size depends on the
  RTOS underneath. Give a buffer (`cb_mem`) and its size (`cb_size`): exactly
  `osRtxMutexCbSize` on CMSIS-RTX (it refuses any other size), at least
  `sizeof(StaticSemaphore_t)` on CMSIS-FreeRTOS, at least `sizeof(struct cmsis_rtos_mutex_cb)`
  on Zephyr's layer. A NULL buffer gives NULL.
- **ThreadX:** the dynamic helpers take a byte pool you create (`tx_byte_pool_create()`).
  Creating works in `tx_application_define()` and in threads; `_deinit()` and `_delete()`
  work only in threads (in `tx_application_define()` they return false and free nothing,
  as long as ThreadX's error checking is on, which it is unless the build defines
  `TX_DISABLE_ERROR_CHECKING`). **About `tx_`:** it is ThreadX's own prefix ("tx" for
  ThreadX), not OpenRTOSAL's. With the helpers and the `rtosal_threadx_*` types, your code
  creates the lock and the wake without any `tx_` call; only the byte pool and your threads
  still use ThreadX's own calls.
- **Zephyr:** the dynamic helpers need Zephyr's heap: `K_HEAP_MEM_POOL_SIZE` above 0 (set by
  `CONFIG_HEAP_MEM_POOL_SIZE`, plus what subsystems add). `RTOSAL_ZEPHYR_HAS_HEAP` is 1 when
  they exist. With `CONFIG_USERSPACE` they are for kernel-mode threads only.
- **POSIX threads and Win32:** the dynamic helpers use `malloc()`.

## The RTOS's own calls still work

The helpers only wrap these. The adapters take any object of the right type, however it was
made, so existing code that creates its own mutex keeps working:

- **FreeRTOS:** `xSemaphoreCreateMutexStatic()`, `xSemaphoreCreateMutex()`,
  `xTaskGetCurrentTaskHandle()`
- **CMSIS-RTOS2:** `osMutexNew()`, `osThreadGetId()`
- **ThreadX:** `tx_mutex_create()`, `tx_semaphore_create()` (ceiling 1), `tx_byte_allocate()`
- **Zephyr:** `k_mutex_init()`, `k_sem_init(sem, 0, 1)`, `k_malloc()`
- **POSIX threads:** `pthread_mutex_init()`; the wake is OpenRTOSAL's own (a mutex, a
  condition variable and a flag)
- **Win32:** `InitializeSRWLock()`, `CreateEventW()` (auto-reset)

## Three rules for every object

1. **Create it once.** Creating it again while it's in use silently resets it on FreeRTOS;
   ThreadX refuses, and the helper returns NULL.
2. **End it only when nothing uses it:** no task holds or waits on it, and the library has
   let go of it first (OpenWiFiLink: `owlink_set_lock(&wifi, NULL, NULL)` and the port's
   `set_wake(NULL, NULL)`).
3. **End it with its own pair:** `_deinit()` for what `_init()` made, `_delete()` for what
   `_create()` returned.

The mutexes have priority inheritance on FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr; POSIX and
Win32 don't. ThreadX and Zephyr mutexes are always recursive (their owner may take them
again), which a library that never nests its lock doesn't notice. The POSIX mutex checks
errors (`PTHREAD_MUTEX_ERRORCHECK`): a second lock by its owner, or an unlock by another
thread, returns false instead of being undefined.
