/**
 * @file rtosal_win32.c
 * @brief OpenRTOSAL with Win32 threads (see rtosal_win32.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include <process.h> /* _beginthreadex() */
#include <stdlib.h>
#include <string.h>
#include "rtosal_win32.h"

/* The first 4 bytes of each live object: non-zero multiples of 4, so never an SRWLOCK's
 * state, whose low bits are flags. */
#define RTOSAL_WIN32_MAGIC_MUTEX 0x52544C58U
#define RTOSAL_WIN32_MAGIC_SEMAPHORE 0x52544C54U
#define RTOSAL_WIN32_MAGIC_QUEUE 0x52544C50U

/** Whether the waited-for state holds, read under the object's lock. */
typedef bool (*rtosal_win32_ready_fn)(const void *object);

/* ------------------------------------------------------------------------------------- */
/*  Shared parts                                                                          */
/* ------------------------------------------------------------------------------------- */

/* True if @p object starts with @p magic. Read with memcpy(): it may be a raw SRWLOCK. */
static bool has_magic(const void *object, uint32_t magic)
{
  uint32_t value = 0U;
  bool match = false;

  if (object != NULL)
  {
    (void)memcpy(&value, object, sizeof(value));
    match = (value == magic);
  }

  return match;
}

/* With @p lock held: true once ready(object) holds, waiting on @p cond up to @p ms for it
 * (RTOSAL_NO_WAIT: not at all; RTOSAL_WAIT_FOREVER: no deadline). A wake-up that finds it
 * still not ready (spurious, or taken by another thread) waits for the rest of the time,
 * against GetTickCount64(). Once the deadline has passed it is checked once more, since a
 * waiter that timed out may have taken the wake meant for it; any other error gives false.
 * *waiters counts the threads in here, for the delete checks. */
static bool wait_until(PCONDITION_VARIABLE cond, PSRWLOCK lock, uint32_t *waiters,
                       uint32_t ms, rtosal_win32_ready_fn ready, const void *object)
{
  bool ok = ready(object);

  if (!ok && (ms != RTOSAL_NO_WAIT))
  {
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)ms;
    bool waiting = true;

    *waiters += 1U;
    while (!ok && waiting)
    {
      DWORD wait_ms = INFINITE;

      if (ms != RTOSAL_WAIT_FOREVER)
      {
        ULONGLONG now = GetTickCount64();

        wait_ms = (now < deadline) ? (DWORD)(deadline - now) : 0U; /* below INFINITE */
      }
      if (wait_ms == 0U)
      {
        waiting = false; /* the deadline has passed: the one more check below */
        ok = ready(object);
      }
      else if (SleepConditionVariableSRW(cond, lock, wait_ms, 0UL) != FALSE)
      {
        ok = ready(object); /* woken, perhaps spuriously */
      }
      else if (GetLastError() == ERROR_TIMEOUT)
      {
        ok = ready(object); /* the next turn checks the deadline */
      }
      else
      {
        waiting = false; /* an error */
      }
    }
    *waiters -= 1U;
  }

  return ok;
}

/* ------------------------------------------------------------------------------------- */
/*  Mutexes                                                                               */
/* ------------------------------------------------------------------------------------- */

static bool mutex_is_free(const void *object)
{
  return ((const rtosal_win32_mutex_t *)object)->depth == 0U;
}

static bool mutex_take(rtosal_win32_mutex_t *mutex, uint32_t ms)
{
  bool locked = false;

  if (has_magic(mutex, RTOSAL_WIN32_MAGIC_MUTEX))
  {
    DWORD self = GetCurrentThreadId();

    AcquireSRWLockExclusive(&mutex->lock);
    if ((mutex->depth > 0U) && (mutex->owner == self))
    {
      /* Its owner again: counted if recursive, else refused (no deadlock). */
      if (mutex->recursive && (mutex->depth < UINT32_MAX))
      {
        mutex->depth++;
        locked = true;
      }
    }
    else if (wait_until(&mutex->cond, &mutex->lock, &mutex->waiters, ms, mutex_is_free, mutex))
    {
      mutex->owner = self;
      mutex->depth = 1U;
      locked = true;
    }
    else
    {
      /* Not in time, or an error. */
    }
    ReleaseSRWLockExclusive(&mutex->lock);
  }

  return locked;
}

static bool mutex_give(rtosal_win32_mutex_t *mutex)
{
  bool unlocked = false;

  if (has_magic(mutex, RTOSAL_WIN32_MAGIC_MUTEX))
  {
    AcquireSRWLockExclusive(&mutex->lock);
    if ((mutex->depth > 0U) && (mutex->owner == GetCurrentThreadId()))
    {
      mutex->depth--;
      if ((mutex->depth == 0U) && (mutex->waiters > 0U))
      {
        WakeConditionVariable(&mutex->cond); /* before the lock is released */
      }
      unlocked = true;
    }
    ReleaseSRWLockExclusive(&mutex->lock);
  }

  return unlocked;
}

static rtosal_win32_mutex_t *mutex_init(rtosal_win32_mutex_t *storage, bool recursive)
{
  if (storage != NULL)
  {
    (void)memset(storage, 0, sizeof(*storage));
    InitializeSRWLock(&storage->lock);
    InitializeConditionVariable(&storage->cond);
    storage->recursive = recursive;
    storage->magic = RTOSAL_WIN32_MAGIC_MUTEX;
  }

  return storage;
}

bool rtosal_win32_lock(void *mutex, bool take)
{
  bool done;

  if (take)
  {
    done = mutex_take((rtosal_win32_mutex_t *)mutex, RTOSAL_WAIT_FOREVER);
  }
  else
  {
    done = mutex_give((rtosal_win32_mutex_t *)mutex);
  }

  return done;
}

bool rtosal_win32_mutex_lock(rtosal_win32_mutex_t *mutex, uint32_t ms)
{
  return mutex_take(mutex, ms);
}

bool rtosal_win32_mutex_unlock(rtosal_win32_mutex_t *mutex)
{
  return mutex_give(mutex);
}

rtosal_win32_mutex_t *rtosal_win32_mutex_create_static(rtosal_win32_mutex_t *storage)
{
  return mutex_init(storage, false);
}

bool rtosal_win32_mutex_delete_static(rtosal_win32_mutex_t *mutex)
{
  bool done = false;

  if (has_magic(mutex, RTOSAL_WIN32_MAGIC_MUTEX))
  {
    AcquireSRWLockExclusive(&mutex->lock);
    if ((mutex->depth == 0U) && (mutex->waiters == 0U))
    {
      mutex->magic = 0U; /* later calls fail the check; an SRW lock needs nothing to end */
      done = true;
    }
    ReleaseSRWLockExclusive(&mutex->lock);
  }

  return done;
}

rtosal_win32_mutex_t *rtosal_win32_mutex_create_heap(void)
{
  return mutex_init((rtosal_win32_mutex_t *)malloc(sizeof(rtosal_win32_mutex_t)), false);
}

bool rtosal_win32_mutex_delete_heap(rtosal_win32_mutex_t *mutex)
{
  bool done = rtosal_win32_mutex_delete_static(mutex);

  if (done)
  {
    free(mutex);
  }

  return done;
}

bool rtosal_win32_recursive_lock(void *mutex, bool take)
{
  return rtosal_win32_lock(mutex, take);
}

bool rtosal_win32_recursive_mutex_lock(rtosal_win32_recursive_mutex_t *mutex, uint32_t ms)
{
  return mutex_take(mutex, ms);
}

bool rtosal_win32_recursive_mutex_unlock(rtosal_win32_recursive_mutex_t *mutex)
{
  return mutex_give(mutex);
}

rtosal_win32_recursive_mutex_t *rtosal_win32_recursive_mutex_create_static(
    rtosal_win32_recursive_mutex_t *storage)
{
  return mutex_init(storage, true);
}

bool rtosal_win32_recursive_mutex_delete_static(rtosal_win32_recursive_mutex_t *mutex)
{
  return rtosal_win32_mutex_delete_static(mutex);
}

rtosal_win32_recursive_mutex_t *rtosal_win32_recursive_mutex_create_heap(void)
{
  return mutex_init((rtosal_win32_mutex_t *)malloc(sizeof(rtosal_win32_mutex_t)), true);
}

bool rtosal_win32_recursive_mutex_delete_heap(rtosal_win32_recursive_mutex_t *mutex)
{
  return rtosal_win32_mutex_delete_heap(mutex);
}

/* ------------------------------------------------------------------------------------- */
/*  The wake and the wait                                                                 */
/* ------------------------------------------------------------------------------------- */

void rtosal_win32_wake(void *event)
{
  if (event != NULL)
  {
    (void)SetEvent((HANDLE)event);
  }
}

bool rtosal_win32_wait(HANDLE event, uint32_t ms)
{
  DWORD wait_ms = (DWORD)ms;
  bool woken = false;

  if (event != NULL)
  {
    if (wait_ms == 0U)
    {
      wait_ms = 1U;
    }
    if (wait_ms >= INFINITE)
    {
      wait_ms = INFINITE - 1U;
    }
    woken = (WaitForSingleObject(event, wait_ms) == WAIT_OBJECT_0);
  }

  return woken;
}

HANDLE rtosal_win32_wake_create_heap(void)
{
  return CreateEventW(NULL, FALSE, FALSE, NULL); /* auto-reset, not signalled */
}

bool rtosal_win32_wake_delete_heap(HANDLE event)
{
  bool done = false;

  if (event != NULL)
  {
    done = (CloseHandle(event) != 0);
  }

  return done;
}

/* ------------------------------------------------------------------------------------- */
/*  Semaphores                                                                            */
/* ------------------------------------------------------------------------------------- */

static bool semaphore_has_count(const void *object)
{
  return ((const rtosal_win32_semaphore_t *)object)->count > 0U;
}

rtosal_win32_semaphore_t *rtosal_win32_semaphore_create_static(rtosal_win32_semaphore_t *storage,
                                                               uint32_t max, uint32_t initial)
{
  rtosal_win32_semaphore_t *semaphore = NULL;

  if ((storage != NULL) && (max > 0U) && (initial <= max))
  {
    (void)memset(storage, 0, sizeof(*storage));
    InitializeSRWLock(&storage->lock);
    InitializeConditionVariable(&storage->cond);
    storage->count = initial;
    storage->max = max;
    storage->magic = RTOSAL_WIN32_MAGIC_SEMAPHORE;
    semaphore = storage;
  }

  return semaphore;
}

bool rtosal_win32_semaphore_delete_static(rtosal_win32_semaphore_t *semaphore)
{
  bool done = false;

  if (has_magic(semaphore, RTOSAL_WIN32_MAGIC_SEMAPHORE))
  {
    AcquireSRWLockExclusive(&semaphore->lock);
    if (semaphore->waiters == 0U)
    {
      semaphore->magic = 0U;
      done = true;
    }
    ReleaseSRWLockExclusive(&semaphore->lock);
  }

  return done;
}

rtosal_win32_semaphore_t *rtosal_win32_semaphore_create_heap(uint32_t max, uint32_t initial)
{
  rtosal_win32_semaphore_t *semaphore = NULL;

  if ((max > 0U) && (initial <= max))
  {
    semaphore = rtosal_win32_semaphore_create_static(
        (rtosal_win32_semaphore_t *)malloc(sizeof(rtosal_win32_semaphore_t)), max, initial);
  }

  return semaphore;
}

bool rtosal_win32_semaphore_delete_heap(rtosal_win32_semaphore_t *semaphore)
{
  bool done = rtosal_win32_semaphore_delete_static(semaphore);

  if (done)
  {
    free(semaphore);
  }

  return done;
}

bool rtosal_win32_semaphore_give(rtosal_win32_semaphore_t *semaphore)
{
  bool given = false;

  if (has_magic(semaphore, RTOSAL_WIN32_MAGIC_SEMAPHORE))
  {
    AcquireSRWLockExclusive(&semaphore->lock);
    if (semaphore->count < semaphore->max)
    {
      semaphore->count++;
      if (semaphore->waiters > 0U)
      {
        WakeConditionVariable(&semaphore->cond); /* before the lock is released */
      }
      given = true;
    }
    ReleaseSRWLockExclusive(&semaphore->lock);
  }

  return given;
}

bool rtosal_win32_semaphore_take(rtosal_win32_semaphore_t *semaphore, uint32_t ms)
{
  bool taken = false;

  if (has_magic(semaphore, RTOSAL_WIN32_MAGIC_SEMAPHORE))
  {
    AcquireSRWLockExclusive(&semaphore->lock);
    if (wait_until(&semaphore->cond, &semaphore->lock, &semaphore->waiters, ms,
                   semaphore_has_count, semaphore))
    {
      semaphore->count--;
      taken = true;
    }
    ReleaseSRWLockExclusive(&semaphore->lock);
  }

  return taken;
}

uint32_t rtosal_win32_semaphore_count(rtosal_win32_semaphore_t *semaphore)
{
  uint32_t count = 0U;

  if (has_magic(semaphore, RTOSAL_WIN32_MAGIC_SEMAPHORE))
  {
    AcquireSRWLockExclusive(&semaphore->lock);
    count = semaphore->count;
    ReleaseSRWLockExclusive(&semaphore->lock);
  }

  return count;
}

/* ------------------------------------------------------------------------------------- */
/*  Queues                                                                                */
/* ------------------------------------------------------------------------------------- */

static bool queue_has_room(const void *object)
{
  const rtosal_win32_queue_t *queue = (const rtosal_win32_queue_t *)object;

  return queue->count < queue->length;
}

static bool queue_has_item(const void *object)
{
  return ((const rtosal_win32_queue_t *)object)->count > 0U;
}

/* Copy @p item behind the newest one; the caller made sure there is room. */
static void queue_put(rtosal_win32_queue_t *queue, const void *item)
{
  uint32_t room = queue->length - queue->count;
  /* (head + count) mod length, without head + count overflowing */
  uint32_t tail = (queue->head < room) ? (queue->head + queue->count) : (queue->head - room);

  (void)memcpy(&queue->buffer[(size_t)tail * queue->item_size], item, queue->item_size);
  queue->count++;
}

/* Copy the oldest item into @p item; the caller made sure there is one. */
static void queue_copy_oldest(const rtosal_win32_queue_t *queue, void *item)
{
  (void)memcpy(item, &queue->buffer[(size_t)queue->head * queue->item_size], queue->item_size);
}

/* The sizes' rule: both non-zero, and the items plus @p extra bytes fit in uint32_t. */
static bool queue_sizes_fit(uint32_t item_size, uint32_t length, uint64_t extra)
{
  return (item_size > 0U) && (length > 0U) &&
         ((((uint64_t)item_size * length) + extra) <= (uint64_t)UINT32_MAX);
}

rtosal_win32_queue_t *rtosal_win32_queue_create_static(rtosal_win32_queue_t *storage,
                                                       void *buffer, uint32_t item_size,
                                                       uint32_t length)
{
  rtosal_win32_queue_t *queue = NULL;

  if ((storage != NULL) && (buffer != NULL) && queue_sizes_fit(item_size, length, 0U))
  {
    (void)memset(storage, 0, sizeof(*storage));
    InitializeSRWLock(&storage->lock);
    InitializeConditionVariable(&storage->not_empty);
    InitializeConditionVariable(&storage->not_full);
    storage->buffer = (unsigned char *)buffer;
    storage->item_size = item_size;
    storage->length = length;
    storage->magic = RTOSAL_WIN32_MAGIC_QUEUE;
    queue = storage;
  }

  return queue;
}

bool rtosal_win32_queue_delete_static(rtosal_win32_queue_t *queue)
{
  bool done = false;

  if (has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    if (queue->waiters == 0U)
    {
      queue->magic = 0U;
      done = true;
    }
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return done;
}

rtosal_win32_queue_t *rtosal_win32_queue_create_heap(uint32_t item_size, uint32_t length)
{
  rtosal_win32_queue_t *queue = NULL;

  if (queue_sizes_fit(item_size, length, (uint64_t)sizeof(rtosal_win32_queue_t)))
  {
    /* One block: the control block, then the items. */
    size_t bytes = sizeof(rtosal_win32_queue_t) + ((size_t)item_size * length);
    unsigned char *memory = (unsigned char *)malloc(bytes);

    if (memory != NULL)
    {
      queue = rtosal_win32_queue_create_static((rtosal_win32_queue_t *)(void *)memory,
                                               &memory[sizeof(rtosal_win32_queue_t)],
                                               item_size, length);
      if (queue == NULL)
      {
        free(memory);
      }
    }
  }

  return queue;
}

bool rtosal_win32_queue_delete_heap(rtosal_win32_queue_t *queue)
{
  bool done = rtosal_win32_queue_delete_static(queue);

  if (done)
  {
    free(queue);
  }

  return done;
}

bool rtosal_win32_queue_send(rtosal_win32_queue_t *queue, const void *item, uint32_t ms)
{
  bool sent = false;

  if ((item != NULL) && has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    if (wait_until(&queue->not_full, &queue->lock, &queue->waiters, ms, queue_has_room, queue))
    {
      queue_put(queue, item);
      if (queue->waiters > 0U)
      {
        WakeConditionVariable(&queue->not_empty); /* before the lock is released */
      }
      sent = true;
    }
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return sent;
}

bool rtosal_win32_queue_receive(rtosal_win32_queue_t *queue, void *item, uint32_t ms)
{
  bool received = false;

  if ((item != NULL) && has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    if (wait_until(&queue->not_empty, &queue->lock, &queue->waiters, ms, queue_has_item, queue))
    {
      queue_copy_oldest(queue, item);
      queue->head = ((queue->head + 1U) == queue->length) ? 0U : (queue->head + 1U);
      queue->count--;
      if (queue->waiters > 0U)
      {
        WakeConditionVariable(&queue->not_full); /* before the lock is released */
      }
      received = true;
    }
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return received;
}

bool rtosal_win32_queue_peek(rtosal_win32_queue_t *queue, void *item)
{
  bool peeked = false;

  if ((item != NULL) && has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    if (queue->count > 0U)
    {
      queue_copy_oldest(queue, item);
      peeked = true;
    }
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return peeked;
}

uint32_t rtosal_win32_queue_count(rtosal_win32_queue_t *queue)
{
  uint32_t count = 0U;

  if (has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    count = queue->count;
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return count;
}

bool rtosal_win32_queue_reset(rtosal_win32_queue_t *queue)
{
  bool done = false;

  if (has_magic(queue, RTOSAL_WIN32_MAGIC_QUEUE))
  {
    AcquireSRWLockExclusive(&queue->lock);
    queue->head = 0U;
    queue->count = 0U;
    if (queue->waiters > 0U)
    {
      WakeAllConditionVariable(&queue->not_full); /* before the lock is released */
    }
    done = true;
    ReleaseSRWLockExclusive(&queue->lock);
  }

  return done;
}

/* Not const, though it only reads *arg: the wake hook's signature (rtosal_wake_fn_t). */
/* cppcheck-suppress constParameterPointer */
void rtosal_win32_queue_wake(void *arg)
{
  const rtosal_win32_queue_wake_t *wake = (const rtosal_win32_queue_wake_t *)arg;

  if ((wake != NULL) && (wake->queue != NULL) && (wake->item != NULL))
  {
    (void)rtosal_win32_queue_send(wake->queue, wake->item, RTOSAL_NO_WAIT); /* full: dropped */
  }
}

/* ------------------------------------------------------------------------------------- */
/*  Threads                                                                               */
/* ------------------------------------------------------------------------------------- */

/* The TLS index that holds each OpenRTOSAL thread's record, allocated once by the first
 * create or self(). */
static INIT_ONCE s_tls_once = INIT_ONCE_STATIC_INIT;
static DWORD s_tls = TLS_OUT_OF_INDEXES;

static BOOL CALLBACK tls_alloc(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
  (void)once;
  (void)parameter;
  (void)context;
  s_tls = TlsAlloc(); /* TLS_OUT_OF_INDEXES on failure */

  return TRUE;
}

static bool tls_ready(void)
{
  return (InitOnceExecuteOnce(&s_tls_once, tls_alloc, NULL, NULL) != FALSE) &&
         (s_tls != TLS_OUT_OF_INDEXES);
}

/* The documented THREAD_PRIORITY_ values only. */
static bool priority_valid(int priority)
{
  return (priority == THREAD_PRIORITY_IDLE) || (priority == THREAD_PRIORITY_LOWEST) ||
         (priority == THREAD_PRIORITY_BELOW_NORMAL) || (priority == THREAD_PRIORITY_NORMAL) ||
         (priority == THREAD_PRIORITY_ABOVE_NORMAL) || (priority == THREAD_PRIORITY_HIGHEST) ||
         (priority == THREAD_PRIORITY_TIME_CRITICAL);
}

/* Every OpenRTOSAL thread starts here: its record in the TLS slot, then the entry; nothing
 * at all when its creation failed. */
static unsigned __stdcall thread_start(void *arg)
{
  rtosal_win32_thread_t *thread = (rtosal_win32_thread_t *)arg;

  if (InterlockedCompareExchange(&thread->cancel, 0, 0) == 0)
  {
    (void)TlsSetValue(s_tls, thread); /* on failure self() is NULL in this thread */
    thread->entry(thread->arg);
  }

  return 0U;
}

/* A thread created suspended: priority set, then resumed. NULL, with the thread gone, if
 * either fails. */
static bool thread_begin(rtosal_win32_thread_t *thread, uint32_t stack_bytes, int priority)
{
  bool started = false;
  uintptr_t handle = _beginthreadex(NULL, (unsigned)stack_bytes, thread_start, thread,
                                    CREATE_SUSPENDED, NULL);

  if (handle != 0U)
  {
    thread->thread = (HANDLE)handle;
    if ((SetThreadPriority(thread->thread, priority) != FALSE) &&
        (ResumeThread(thread->thread) != (DWORD)-1))
    {
      started = true;
    }
    else
    {
      /* Let it run only to return at once, then end it. */
      (void)InterlockedExchange(&thread->cancel, 1);
      if (ResumeThread(thread->thread) != (DWORD)-1)
      {
        (void)WaitForSingleObject(thread->thread, INFINITE);
      }
      (void)CloseHandle(thread->thread);
    }
  }

  return started;
}

rtosal_win32_thread_t *rtosal_win32_thread_create_heap(uint32_t stack_bytes,
                                                       rtosal_thread_fn_t entry, void *arg,
                                                       int priority, const char *name)
{
  rtosal_win32_thread_t *thread = NULL;

  (void)name; /* Win32 keeps no name here */
  if ((entry != NULL) && priority_valid(priority) && tls_ready())
  {
    rtosal_win32_thread_t *memory =
        (rtosal_win32_thread_t *)malloc(sizeof(rtosal_win32_thread_t));

    if (memory != NULL)
    {
      memory->thread = NULL;
      memory->entry = entry;
      memory->arg = arg;
      memory->cancel = 0;
      if (thread_begin(memory, stack_bytes, priority))
      {
        thread = memory;
      }
      else
      {
        free(memory);
      }
    }
  }

  return thread;
}

bool rtosal_win32_thread_delete_heap(rtosal_win32_thread_t *thread)
{
  bool done = false;

  /* Only once it has ended: a thread can't be stopped safely. */
  if ((thread != NULL) && (thread != rtosal_win32_thread_self()) &&
      (WaitForSingleObject(thread->thread, 0U) == WAIT_OBJECT_0))
  {
    done = (CloseHandle(thread->thread) != FALSE);
    if (done)
    {
      free(thread);
    }
  }

  return done;
}

bool rtosal_win32_thread_join(rtosal_win32_thread_t *thread)
{
  return (thread != NULL) && (thread != rtosal_win32_thread_self()) &&
         (WaitForSingleObject(thread->thread, INFINITE) == WAIT_OBJECT_0);
}

rtosal_win32_thread_t *rtosal_win32_thread_self(void)
{
  rtosal_win32_thread_t *thread = NULL;

  if (tls_ready())
  {
    thread = (rtosal_win32_thread_t *)TlsGetValue(s_tls);
  }

  return thread;
}

bool rtosal_win32_thread_set_priority(rtosal_win32_thread_t *thread, int priority)
{
  return (thread != NULL) && priority_valid(priority) &&
         (SetThreadPriority(thread->thread, priority) != FALSE);
}

bool rtosal_win32_thread_suspend(rtosal_win32_thread_t *thread)
{
  bool done = false;

  if ((thread != NULL) && (SuspendThread(thread->thread) != (DWORD)-1))
  {
    CONTEXT context;

    /* SuspendThread() only asks; reading the context waits until the thread has stopped. */
    (void)memset(&context, 0, sizeof(context));
    context.ContextFlags = CONTEXT_CONTROL;
    done = (GetThreadContext(thread->thread, &context) != FALSE);
    if (!done)
    {
      (void)ResumeThread(thread->thread); /* undo the suspend */
    }
  }

  return done;
}

bool rtosal_win32_thread_resume(rtosal_win32_thread_t *thread)
{
  return (thread != NULL) && (ResumeThread(thread->thread) != (DWORD)-1);
}
