# Threads

A thread runs a function of yours, called its **entry**, beside your other tasks. The thread
ends when the entry returns.

You create a thread in your own memory, or in memory the helper allocates. You wait until it
has ended, which is called a **join**. Then you delete it. Priorities are each RTOS's own
numbers.

Each thread that OpenRTOSAL creates also has thread flags. These are bits that other threads
and interrupts send to it ([EVENT_FLAGS.md](EVENT_FLAGS.md#thread-flags)).

The [README](README.md) lists the other topics.

## The life of a thread

1. **Create it.** The thread starts at once and runs `entry(arg)`. The entry has the same type
   on every RTOS, `rtosal_thread_fn_t` in `rtosal.h`:

   ```c
   typedef void (*rtosal_thread_fn_t)(void *arg);
   ```

2. **It ends when the entry returns.** This is the clean way to end a thread, on every RTOS.
   There is one exception: a thread nobody joins, on FreeRTOS and CMSIS-FreeRTOS
   ([below](#threads-nobody-joins)).
3. **Join it.** `rtosal_<rtos>_thread_join(t)` waits until the thread has ended. It has no
   timeout. Joining again returns `true` again, and several threads may join the same thread
   at once.
4. **Delete it.** Use `rtosal_<rtos>_thread_delete_static(t)` or
   `rtosal_<rtos>_thread_delete_heap(t)`, to match the create. You delete every thread
   yourself, also after it has ended. After `true`, you may use a static thread's storage and
   stack again, and a heap thread's memory is freed. Zephyr's CMSIS layer is the exception
   ([Per RTOS](#per-rtos)).

A thread in your own memory, on ThreadX:

```c
static void worker(void *arg)
{
  /* ... the thread's work ... */
}                                                       /* returning ends the thread */

static rtosal_threadx_thread_t s_worker;                /* the thread's record */
static ULONG s_worker_stack[1024];
rtosal_threadx_thread_t *t;

t = rtosal_threadx_thread_create_static(&s_worker, s_worker_stack,
                                        (uint32_t)sizeof(s_worker_stack), worker, &ctx,
                                        10U, "worker");
/* ... */
if ((t != NULL) && rtosal_threadx_thread_join(t))       /* waits until worker() returned */
{
  (void)rtosal_threadx_thread_delete_static(t);
}
```

The same with memory the helper allocates, on POSIX threads. `stack_bytes` 0 takes the
system's default stack. Under Linux's default policy, 0 is the only valid priority. macOS's
default policy has another range, so on macOS take a priority from `sched_get_priority_min()`.

```c
rtosal_pthread_thread_t *t = rtosal_pthread_thread_create_heap(0U, worker, &ctx, 0, NULL);

if ((t != NULL) && rtosal_pthread_thread_join(t))
{
  (void)rtosal_pthread_thread_delete_heap(t);           /* frees the record */
}
```

## Joining and deleting

- **Delete a thread only after every join has returned.** Never delete it while a thread waits
  in a join. Several RTOSes can't delete an object that a thread waits on.
- A thread can't join itself or delete itself. Both calls return `false`.
- Deleting a thread twice is undefined.
- **If the thread hasn't ended, delete stops it.** FreeRTOS, CMSIS-RTOS2, ThreadX and Zephyr
  can do this. A thread stopped this way may hold a lock, or leave data half-written. It is
  better to tell the thread to return, and then join it.
- POSIX threads and Win32 can't stop a thread safely. There, delete returns `false` and
  releases nothing until the thread has ended.
- **On FreeRTOS with more than one core,** delete may return `false` while another core still
  runs the thread, even right after a join. Then call it again later.
  [docs/freertos.md](docs/freertos.md#smp) explains.

## The functions

`<rtos>` is `freertos`, `cmsis`, `threadx`, `zephyr`, `pthread` or `win32`. `t` is the thread
you got from a create helper.

| Function | What it does | Returns |
|---|---|---|
| `rtosal_<rtos>_thread_create_static(storage, stack, stack_bytes, entry, arg, priority, name)` | a thread in your memory (its record and its stack), started at once | the thread, or NULL |
| `rtosal_<rtos>_thread_create_heap(stack_bytes, entry, arg, priority, name)` | the same, the helper allocating the record and the stack | the thread, or NULL |
| `rtosal_<rtos>_thread_join(t)` | waits until the thread has ended | `true` once it has; `false` for NULL, the calling thread itself, before the scheduler runs, or an RTOS error |
| `rtosal_<rtos>_thread_delete_static(t)` | releases a thread made by `_create_static`, stopping it first where the RTOS can | `true` when done; `false` for NULL, from the thread itself, before the scheduler runs, while it still runs (POSIX threads, Win32, another core), or an RTOS error |
| `rtosal_<rtos>_thread_delete_heap(t)` | the same for a thread made by `_create_heap`, then frees its memory | as `thread_delete_static` |
| `rtosal_<rtos>_thread_self()` | the calling thread's handle | the thread; NULL in a thread OpenRTOSAL didn't create, and before the scheduler runs |
| `rtosal_<rtos>_thread_set_priority(t, priority)` | changes the thread's priority | `true` when done; `false` for NULL, a priority out of range, before the scheduler runs, or an RTOS error |
| `rtosal_<rtos>_thread_suspend(t)` | stops the thread until it is resumed | `true` when done; `false` for NULL or an RTOS error |
| `rtosal_<rtos>_thread_resume(t)` | lets a suspended thread run again | `true` when done; `false` for NULL or an RTOS error ([below](#suspend-and-resume)) |
| `rtosal_<rtos>_thread_create_detached(stack_bytes, entry, arg, priority, name)` | a thread nobody joins, with no record: FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32 ([below](#threads-nobody-joins)) | `true` if it started, `false` if not |

ThreadX's heap create takes the byte pool as its first argument:
`rtosal_threadx_thread_create_heap(pool, stack_bytes, entry, arg, priority, name)`.

`entry` is required. A create with a NULL `entry` returns NULL. `name` may be NULL.
`stack_bytes` is a `uint32_t`, in bytes on every RTOS. `stack` and `priority` have each RTOS's
own type, which the tables below list.

Not every adapter has every function:

- Win32 has no `rtosal_win32_thread_create_static` or `rtosal_win32_thread_delete_static`.
  Windows always allocates a thread's stack itself.
- POSIX threads have no `rtosal_pthread_thread_suspend` or `rtosal_pthread_thread_resume`.
  POSIX has no such calls.
- On FreeRTOS, CMSIS-RTOS2 and Zephyr, some thread functions depend on your configuration. The
  "What's available" section of [docs/freertos.md](docs/freertos.md#whats-available),
  [docs/cmsis.md](docs/cmsis.md#whats-available) and
  [docs/zephyr.md](docs/zephyr.md#whats-available) lists which.

## Interrupts

No thread function may be called from an interrupt, or from a timer callback
([TIMERS.md](TIMERS.md)). The one exception is `thread_flags_set_from_isr`
([EVENT_FLAGS.md](EVENT_FLAGS.md#thread-flags)).

## Records, stacks and memory

The handle `t` points to the thread's **record**, which holds OpenRTOSAL's data about the
thread.

| RTOS | Handle (`t`) | `_create_static`: `storage` and `stack` | What `_create_heap` allocates |
|---|---|---|---|
| FreeRTOS | `rtosal_freertos_thread_t *` | `rtosal_freertos_thread_t`; a `StackType_t` array | one `pvPortMalloc()` for the record and the stack |
| CMSIS-RTOS2 | `rtosal_cmsis_thread_t *` | `rtosal_cmsis_thread_storage_t`; a `uint64_t` array | the record with `malloc()`; the rest from the layer |
| ThreadX | `rtosal_threadx_thread_t *` | `rtosal_threadx_thread_t`; a `ULONG` array | one block from the byte pool you pass, for the record and the stack |
| Zephyr | `rtosal_zephyr_thread_t *` | `rtosal_zephyr_thread_t`; a stack from `K_THREAD_STACK_DEFINE()` | the record with `k_aligned_alloc()`, the stack with `k_thread_stack_alloc()` |
| POSIX threads | `rtosal_pthread_thread_t *` | `rtosal_pthread_thread_t`; page-aligned memory | the record with `malloc()`; the system allocates the stack |
| Win32 | `rtosal_win32_thread_t *` | none: Windows always allocates the stack | the record with `malloc()`; Windows allocates the stack |

On ThreadX, Zephyr, POSIX threads and Win32, the record also holds the thread's flags. So the
size of the record depends on the headers and the build. Compile your static storage
(`rtosal_<rtos>_thread_t`) with the same headers as the adapter.

The rules for the stack:

- `stack_bytes` 0 gives NULL for every `_create_static`, and for `_create_heap` on FreeRTOS,
  ThreadX and Zephyr.
- `stack_bytes` 0 means the default size for `_create_heap` on CMSIS-RTOS2, POSIX threads and
  Win32.
- A stack that is too small for the port is your error, as with the RTOS's own call.
- On Zephyr, and on Zephyr's CMSIS layer, make a static stack with `K_THREAD_STACK_DEFINE()`.
  Pass `K_THREAD_STACK_SIZEOF()` as `stack_bytes`. A plain array lacks the guard area and the
  alignment that Zephyr needs.
- On POSIX threads, a static stack must be at least `PTHREAD_STACK_MIN` bytes, and
  page-aligned. glibc checks neither.
- Each RTOS has more rules for the stack's size and alignment. Each `docs/<rtos>.md` page lists
  them under "Threads".

## Threads nobody joins

`rtosal_<rtos>_thread_create_detached(stack_bytes, entry, arg, priority, name)` starts a
thread that nobody joins or deletes. OpenRTOSAL keeps no record of it, so there is no handle.
The call returns `true` if the thread started, and `false` if not. When the thread ends, the
RTOS frees what it used.

Use it for a thread that runs as long as the program, or one that ends on its own. You then
have no record to keep and free.

It exists on FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32. ThreadX and Zephyr don't have it.

- **On FreeRTOS and CMSIS-FreeRTOS, the entry must not return.** On FreeRTOS, end the thread
  with `vTaskDelete(NULL)`. On CMSIS-FreeRTOS, end it with `osThreadExit()`. On RTX, Zephyr's
  CMSIS layer, POSIX threads and Win32, the entry may return, and that ends the thread.
- The arguments are checked as `_create_heap` checks them. `entry` is required, and the
  priority must be one a create would take. `stack_bytes` 0 means the default size on
  CMSIS-RTOS2, POSIX threads and Win32. On FreeRTOS it gives `false`.
- `thread_self()` returns NULL in such a thread, so OpenRTOSAL's thread flags don't work in it.

## Priorities

Each RTOS keeps its own priority numbers. A priority out of range gives NULL from a create, and
`false` from `thread_set_priority`. OpenRTOSAL checks this before the RTOS sees the value, so a
bad priority never causes a kernel assert.

| RTOS | Type | Valid priorities | More urgent |
|---|---|---|---|
| FreeRTOS | `UBaseType_t` | 0 to `configMAX_PRIORITIES - 1` | a higher number |
| CMSIS-RTOS2 | `osPriority_t` | `osPriorityIdle + 1` to `osPriorityISR - 1` | a higher number |
| ThreadX | `UINT` | 0 to `TX_MAX_PRIORITIES - 1` | a lower number |
| Zephyr | `int` | `K_HIGHEST_APPLICATION_THREAD_PRIO` to `K_LOWEST_APPLICATION_THREAD_PRIO` | a lower number (negative: cooperative) |
| POSIX threads | `int` | `sched_get_priority_min()` to `sched_get_priority_max()` of the creating thread's policy | a higher number (Linux's default policy, `SCHED_OTHER`, allows only 0) |
| Win32 | `int` | the documented `THREAD_PRIORITY_` values, `THREAD_PRIORITY_IDLE` to `THREAD_PRIORITY_TIME_CRITICAL` | a higher number |

## Where threads may be created

- FreeRTOS: in a task, or in `main()` before the scheduler starts.
- CMSIS-RTOS2: in a running thread, or after `osKernelInitialize()` and before
  `osKernelStart()`, while nothing else runs. Before `osKernelInitialize()`, a create gives
  NULL.
- ThreadX: in a thread, or in `tx_application_define()`. A thread created there starts when
  the scheduler starts.
- Zephyr: in a thread. Zephyr's kernel already runs when `main()` starts.
  `rtosal_zephyr_thread_create_static` may also run in start-up code, at the `PRE_KERNEL_1` and
  `PRE_KERNEL_2` init levels. A thread created there starts when the kernel does.
- POSIX threads and Win32: in any thread.
- **Never in an interrupt.**

Before the scheduler runs, `thread_join`, the deletes and `thread_set_priority` return
`false`, and `thread_self` returns NULL.

A new thread with a higher priority than its creator may start to run inside the create call,
before the create returns. It may already call `thread_self()` and
`thread_set_priority(thread_self(), ...)`.

## The calling thread: thread_self

`rtosal_<rtos>_thread_self()` returns the handle of the calling thread, if OpenRTOSAL created
it. Otherwise it returns NULL. That is the case in a thread made with the RTOS's own call, in a
thread nobody joins, in `main()` on the hosts, and before the scheduler runs.

On Zephyr, `rtosal_zephyr_thread_self` needs `CONFIG_THREAD_CUSTOM_DATA`. Don't set the custom
data of OpenRTOSAL's threads yourself (`k_thread_custom_data_set()`).

## Suspend and resume

`rtosal_<rtos>_thread_suspend(t)` stops a thread until `rtosal_<rtos>_thread_resume(t)` lets
it run again. POSIX threads have neither.

Resuming a thread that isn't suspended works differently on each RTOS:

- FreeRTOS, Zephyr and Win32 return `true` and do nothing.
- ThreadX returns `false`.
- On CMSIS-RTOS2, RTX and CMSIS-FreeRTOS return `false` for a thread that is ready or running.
  They wake a thread that is waiting, and return `true`. A wait with a timeout then ends early.
  Zephyr's CMSIS layer returns `true` and does nothing.

On Win32, suspends nest: each suspend needs its own resume. **A Win32 thread suspended while it
holds a lock deadlocks the next thread that needs that lock.** This includes the C runtime's
heap lock.

## Names

Each RTOS treats `name` differently:

- FreeRTOS copies the name, up to `configMAX_TASK_NAME_LEN`.
- Zephyr copies it with `CONFIG_THREAD_NAME`, and ignores it without.
- **CMSIS-RTOS2 and ThreadX keep the pointer, not a copy.** The string must stay valid as long
  as the thread exists.
- POSIX threads and Win32 ignore it.

## Sleep

`rtosal_<rtos>_sleep_ms(ms)` sleeps for at least `ms`, and nothing wakes it early
([TIME.md](TIME.md#sleep)). It exists on FreeRTOS, CMSIS-RTOS2, POSIX threads and Win32.

A poll loop that a library may wake early should use `rtosal_<rtos>_wait()` instead. It sleeps
for a time, and returns as soon as it is woken. OpenRTOSAL has no sleep function on ThreadX and
Zephyr. There, call the wait with a wake object that nothing wakes.

## Per RTOS

How each RTOS does threads, with its stacks, limits and special cases:

- FreeRTOS: [docs/freertos.md](docs/freertos.md#threads)
- CMSIS-RTOS2: [docs/cmsis.md](docs/cmsis.md#threads). CMSIS threads are for one core only, so
  on multi-core FreeRTOS use the FreeRTOS adapter. On Zephyr's CMSIS layer, never use a static
  thread's storage for another thread, even after a delete.
- ThreadX: [docs/threadx.md](docs/threadx.md#threads)
- Zephyr: [docs/zephyr.md](docs/zephyr.md#threads)
- POSIX threads: [docs/posix.md](docs/posix.md#threads)
- Win32: [docs/win32.md](docs/win32.md#threads)
