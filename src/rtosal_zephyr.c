/**
 * @file rtosal_zephyr.c
 * @brief OpenRTOSAL on Zephyr (see rtosal_zephyr.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_zephyr.h"

/* Zephyr's k_msgq_cleanup() calls k_free(), which only the kernel memory pool provides:
 * without it the call doesn't link. */
#if defined(CONFIG_KERNEL_MEM_POOL)
#define RTOSAL_ZEPHYR_HAS_MSGQ_CLEANUP 1
#else
#define RTOSAL_ZEPHYR_HAS_MSGQ_CLEANUP 0
#endif

/* Semaphore give: "count below the limit, then k_sem_give()" under one lock (see the header). */
static struct k_spinlock s_give_lock;

/* A finite wait of @p ms (at least 1) as a Zephyr timeout. K_MSEC() rounds up to ticks; with
 * 32-bit timeouts (a signed tick count) the ticks are kept below INT32_MAX, so a long wait
 * never turns into K_FOREVER (-1) or a negative count. */
static k_timeout_t rtosal_zephyr_finite_timeout(uint64_t ms)
{
  uint64_t wait_ms = ms;

#if !defined(CONFIG_TIMEOUT_64BIT)
  const uint64_t max_ms =
      (((uint64_t)INT32_MAX - 1U) * 1000U) / (uint64_t)CONFIG_SYS_CLOCK_TICKS_PER_SEC;

  if (wait_ms > max_ms)
  {
    wait_ms = max_ms;
  }
#endif

  return K_MSEC((int64_t)wait_ms);
}

/* RTOSAL_NO_WAIT, RTOSAL_WAIT_FOREVER or a finite ms as a Zephyr timeout. */
static k_timeout_t rtosal_zephyr_timeout(uint32_t ms)
{
  k_timeout_t timeout;

  if (ms == RTOSAL_NO_WAIT)
  {
    timeout = K_NO_WAIT;
  }
  else if (ms == RTOSAL_WAIT_FOREVER)
  {
    timeout = K_FOREVER;
  }
  else
  {
    timeout = rtosal_zephyr_finite_timeout((uint64_t)ms);
  }

  return timeout;
}

/* ---- The lock, the wake and the wait ---- */

bool rtosal_zephyr_lock(void *mutex, bool take)
{
  rtosal_zephyr_mutex_t *handle = (rtosal_zephyr_mutex_t *)mutex;
  bool done;

  if (take)
  {
    done = rtosal_zephyr_mutex_lock(handle, RTOSAL_WAIT_FOREVER);
  }
  else
  {
    done = rtosal_zephyr_mutex_unlock(handle);
  }

  return done;
}

void rtosal_zephyr_wake(void *wake)
{
  if (wake != NULL)
  {
    k_sem_give((struct k_sem *)wake);
  }
}

bool rtosal_zephyr_wait(rtosal_zephyr_wake_t *wake, uint32_t ms)
{
  uint64_t wait_ms = (ms == 0U) ? 1U : (uint64_t)ms;
  bool woken = false;

  if (wake != NULL)
  {
    woken = (k_sem_take(wake, rtosal_zephyr_finite_timeout(wait_ms)) == 0);
  }

  return woken;
}

/* ---- Mutexes ---- */

rtosal_zephyr_mutex_t *rtosal_zephyr_mutex_create_static(rtosal_zephyr_mutex_t *storage)
{
  rtosal_zephyr_mutex_t *mutex = NULL;

  if (storage != NULL)
  {
    if (k_mutex_init(storage) == 0)
    {
      mutex = storage;
    }
  }

  return mutex;
}

bool rtosal_zephyr_mutex_delete_static(rtosal_zephyr_mutex_t *mutex)
{
  return mutex != NULL; /* Zephyr keeps no list of them: nothing to end */
}

bool rtosal_zephyr_mutex_lock(rtosal_zephyr_mutex_t *mutex, uint32_t ms)
{
  bool locked = false;

  if (mutex != NULL)
  {
    locked = (k_mutex_lock(mutex, rtosal_zephyr_timeout(ms)) == 0);
  }

  return locked;
}

bool rtosal_zephyr_mutex_unlock(rtosal_zephyr_mutex_t *mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    done = (k_mutex_unlock(mutex) == 0); /* -EPERM: not the owner; -EINVAL: not locked */
  }

  return done;
}

/* The recursive mutex: a k_mutex is always recursive, so each calls the plain function. */

rtosal_zephyr_recursive_mutex_t *rtosal_zephyr_recursive_mutex_create_static(
    rtosal_zephyr_recursive_mutex_t *storage)
{
  return rtosal_zephyr_mutex_create_static(storage);
}

bool rtosal_zephyr_recursive_mutex_delete_static(rtosal_zephyr_recursive_mutex_t *mutex)
{
  return rtosal_zephyr_mutex_delete_static(mutex);
}

bool rtosal_zephyr_recursive_mutex_lock(rtosal_zephyr_recursive_mutex_t *mutex, uint32_t ms)
{
  return rtosal_zephyr_mutex_lock(mutex, ms);
}

bool rtosal_zephyr_recursive_mutex_unlock(rtosal_zephyr_recursive_mutex_t *mutex)
{
  return rtosal_zephyr_mutex_unlock(mutex);
}

bool rtosal_zephyr_recursive_lock(void *mutex, bool take)
{
  return rtosal_zephyr_lock(mutex, take);
}

/* ---- The wake object ---- */

rtosal_zephyr_wake_t *rtosal_zephyr_wake_create_static(rtosal_zephyr_wake_t *storage)
{
  rtosal_zephyr_wake_t *wake = NULL;

  if (storage != NULL)
  {
    if (k_sem_init(storage, 0U, 1U) == 0)
    {
      wake = storage;
    }
  }

  return wake;
}

bool rtosal_zephyr_wake_delete_static(rtosal_zephyr_wake_t *wake)
{
  return wake != NULL;
}

/* ---- Semaphores ---- */

rtosal_zephyr_semaphore_t *rtosal_zephyr_semaphore_create_static(
    rtosal_zephyr_semaphore_t *storage, uint32_t max, uint32_t initial)
{
  rtosal_zephyr_semaphore_t *sem = NULL;
  bool valid = (storage != NULL) && (max > 0U) && (initial <= max);

#if (UINT32_MAX > K_SEM_MAX_LIMIT)
  valid = valid && (max <= K_SEM_MAX_LIMIT);
#endif

  if (valid)
  {
    if (k_sem_init(storage, (unsigned int)initial, (unsigned int)max) == 0)
    {
      sem = storage;
    }
  }

  return sem;
}

bool rtosal_zephyr_semaphore_delete_static(rtosal_zephyr_semaphore_t *sem)
{
  return sem != NULL; /* Zephyr keeps no list of them: nothing to end */
}

/* k_sem_give() at the limit does nothing and says nothing: check the count first, under
 * s_give_lock, so two gives through OpenRTOSAL can't both pass the check. */
static bool rtosal_zephyr_give_below_limit(rtosal_zephyr_semaphore_t *sem)
{
  bool given = false;
  k_spinlock_key_t key = k_spin_lock(&s_give_lock);

  if (k_sem_count_get(sem) < sem->limit)
  {
    k_sem_give(sem);
    given = true;
  }

  k_spin_unlock(&s_give_lock, key);

  return given;
}

bool rtosal_zephyr_semaphore_give(rtosal_zephyr_semaphore_t *sem)
{
  bool given = false;

  if (sem != NULL)
  {
    if (k_is_in_isr())
    {
      /* no scheduler lock in an interrupt; its exit reschedules */
      given = rtosal_zephyr_give_below_limit(sem);
    }
    else
    {
      /* With the spinlock held k_sem_give() can't switch threads; k_sched_unlock() then
       * lets a woken higher-priority taker run at once. */
      k_sched_lock();
      given = rtosal_zephyr_give_below_limit(sem);
      k_sched_unlock();
    }
  }

  return given;
}

bool rtosal_zephyr_semaphore_give_from_isr(rtosal_zephyr_semaphore_t *sem)
{
  return rtosal_zephyr_semaphore_give(sem);
}

bool rtosal_zephyr_semaphore_take(rtosal_zephyr_semaphore_t *sem, uint32_t ms)
{
  bool taken = false;

  if (sem != NULL)
  {
    taken = (k_sem_take(sem, rtosal_zephyr_timeout(ms)) == 0);
  }

  return taken;
}

uint32_t rtosal_zephyr_semaphore_count(rtosal_zephyr_semaphore_t *sem)
{
  uint32_t count = 0U;

  if (sem != NULL)
  {
    count = (uint32_t)k_sem_count_get(sem);
  }

  return count;
}

/* ---- Queues ---- */

/* item_size and length 1 or more, and their product plus @p extra within uint32_t. */
static bool rtosal_zephyr_queue_size_ok(uint32_t item_size, uint32_t length, uint64_t extra)
{
  bool ok = false;

  if ((item_size > 0U) && (length > 0U))
  {
    ok = (((uint64_t)item_size * (uint64_t)length) + extra) <= (uint64_t)UINT32_MAX;
  }

  return ok;
}

rtosal_zephyr_queue_t *rtosal_zephyr_queue_create_static(rtosal_zephyr_queue_t *storage,
                                                         void *buffer, uint32_t item_size,
                                                         uint32_t length)
{
  rtosal_zephyr_queue_t *queue = NULL;

  if ((storage != NULL) && (buffer != NULL) &&
      rtosal_zephyr_queue_size_ok(item_size, length, 0U))
  {
    k_msgq_init(storage, (char *)buffer, (size_t)item_size, length);
    queue = storage;
  }

  return queue;
}

bool rtosal_zephyr_queue_delete_static(rtosal_zephyr_queue_t *queue)
{
  bool done = false;

  if (queue != NULL)
  {
#if RTOSAL_ZEPHYR_HAS_MSGQ_CLEANUP
    done = (k_msgq_cleanup(queue) == 0); /* -EBUSY while a thread waits on it */
#else
    done = true; /* no k_msgq_cleanup() to ask: no thread may wait on it (the header) */
#endif
  }

  return done;
}

bool rtosal_zephyr_queue_send(rtosal_zephyr_queue_t *queue, const void *item, uint32_t ms)
{
  bool sent = false;

  if ((queue != NULL) && (item != NULL))
  {
    sent = (k_msgq_put(queue, item, rtosal_zephyr_timeout(ms)) == 0);
  }

  return sent;
}

bool rtosal_zephyr_queue_send_from_isr(rtosal_zephyr_queue_t *queue, const void *item)
{
  bool sent = false;

  if ((queue != NULL) && (item != NULL))
  {
    sent = (k_msgq_put(queue, item, K_NO_WAIT) == 0);
  }

  return sent;
}

bool rtosal_zephyr_queue_receive(rtosal_zephyr_queue_t *queue, void *item, uint32_t ms)
{
  bool received = false;

  if ((queue != NULL) && (item != NULL))
  {
    received = (k_msgq_get(queue, item, rtosal_zephyr_timeout(ms)) == 0);
  }

  return received;
}

bool rtosal_zephyr_queue_peek(rtosal_zephyr_queue_t *queue, void *item)
{
  bool found = false;

  if ((queue != NULL) && (item != NULL))
  {
    found = (k_msgq_peek(queue, item) == 0);
  }

  return found;
}

uint32_t rtosal_zephyr_queue_count(rtosal_zephyr_queue_t *queue)
{
  uint32_t count = 0U;

  if (queue != NULL)
  {
    count = k_msgq_num_used_get(queue);
  }

  return count;
}

bool rtosal_zephyr_queue_reset(rtosal_zephyr_queue_t *queue)
{
  bool done = false;

  if (queue != NULL)
  {
    k_msgq_purge(queue);
    done = true;
  }

  return done;
}

void rtosal_zephyr_queue_wake(void *arg)
{
  const rtosal_zephyr_queue_wake_t *wake = (const rtosal_zephyr_queue_wake_t *)arg;

  if (wake != NULL)
  {
    if ((wake->queue != NULL) && (wake->item != NULL))
    {
      /* A full queue drops the wake item: the receiver polls on any item it gets. */
      (void)k_msgq_put(wake->queue, wake->item, K_NO_WAIT);
    }
  }
}

/* ---- Threads ---- */

/* Zephyr's application priorities: K_HIGHEST_ (most urgent) to K_LOWEST_. */
static bool rtosal_zephyr_priority_ok(int priority)
{
  return (priority >= K_HIGHEST_APPLICATION_THREAD_PRIO) &&
         (priority <= K_LOWEST_APPLICATION_THREAD_PRIO);
}

/* Every OpenRTOSAL thread starts here, with its record as p1: the record becomes the
 * thread's custom data (for self()), then entry runs. Returning ends the thread: Zephyr
 * marks it dead and wakes its joiners. */
static void rtosal_zephyr_trampoline(void *p1, void *p2, void *p3)
{
  rtosal_zephyr_thread_t *record = (rtosal_zephyr_thread_t *)p1;

  (void)p2;
  (void)p3;
#if RTOSAL_ZEPHYR_HAS_THREAD_SELF
  k_thread_custom_data_set(record);
#endif
  record->entry(record->arg);
}

/* Fills @p record and starts its thread on @p stack (arguments already checked). Created
 * sleeping, named, then started, so a higher-priority thread runs only once it is complete. */
static void rtosal_zephyr_thread_start(rtosal_zephyr_thread_t *record, k_thread_stack_t *stack,
                                       uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                       void *arg, int priority, const char *name)
{
  k_tid_t tid;

  record->entry = entry;
  record->arg = arg;
  tid = k_thread_create(&record->thread, stack, (size_t)stack_bytes, rtosal_zephyr_trampoline,
                        record, NULL, NULL, priority, 0U, K_FOREVER);
#if defined(CONFIG_THREAD_NAME)
  if (name != NULL)
  {
    (void)k_thread_name_set(tid, name); /* a name is optional: its failure isn't the thread's */
  }
#else
  (void)name;
#endif
  k_thread_start(tid);
}

/* True when @p thread is the calling thread (the record starts with its k_thread). */
static bool rtosal_zephyr_is_self(const rtosal_zephyr_thread_t *thread)
{
  return (const struct k_thread *)&thread->thread == (const struct k_thread *)k_current_get();
}

/* Stops @p thread if it hasn't ended, and waits until it is dead (on SMP its CPU has left
 * it): true when done; false from the thread itself or before the kernel runs. */
static bool rtosal_zephyr_thread_stop(rtosal_zephyr_thread_t *thread)
{
  bool stopped = false;

  if (!k_is_pre_kernel())
  {
    if (!rtosal_zephyr_is_self(thread))
    {
      k_thread_abort(&thread->thread); /* nothing to do if it has ended */
      stopped = (k_thread_join(&thread->thread, K_FOREVER) == 0);
    }
  }

  return stopped;
}

rtosal_zephyr_thread_t *rtosal_zephyr_thread_create_static(rtosal_zephyr_thread_t *storage,
                                                           k_thread_stack_t *stack,
                                                           uint32_t stack_bytes,
                                                           rtosal_thread_fn_t entry, void *arg,
                                                           int priority, const char *name)
{
  rtosal_zephyr_thread_t *thread = NULL;

  if ((storage != NULL) && (stack != NULL) && (stack_bytes > 0U) && (entry != NULL) &&
      rtosal_zephyr_priority_ok(priority))
  {
    storage->stack = NULL;
    rtosal_zephyr_thread_start(storage, stack, stack_bytes, entry, arg, priority, name);
    thread = storage;
  }

  return thread;
}

bool rtosal_zephyr_thread_delete_static(rtosal_zephyr_thread_t *thread)
{
  bool done = false;

  if (thread != NULL)
  {
    done = rtosal_zephyr_thread_stop(thread);
  }

  return done;
}

bool rtosal_zephyr_thread_join(rtosal_zephyr_thread_t *thread)
{
  bool ended = false;

  if ((thread != NULL) && !k_is_pre_kernel())
  {
    if (!rtosal_zephyr_is_self(thread))
    {
      ended = (k_thread_join(&thread->thread, K_FOREVER) == 0);
    }
  }

  return ended;
}

bool rtosal_zephyr_thread_set_priority(rtosal_zephyr_thread_t *thread, int priority)
{
  bool done = false;

  if ((thread != NULL) && rtosal_zephyr_priority_ok(priority) && !k_is_pre_kernel())
  {
    k_thread_priority_set(&thread->thread, priority);
    done = true;
  }

  return done;
}

bool rtosal_zephyr_thread_suspend(rtosal_zephyr_thread_t *thread)
{
  bool done = false;

  if (thread != NULL)
  {
    k_thread_suspend(&thread->thread);
    done = true;
  }

  return done;
}

bool rtosal_zephyr_thread_resume(rtosal_zephyr_thread_t *thread)
{
  bool done = false;

  if (thread != NULL)
  {
    k_thread_resume(&thread->thread);
    done = true;
  }

  return done;
}

#if RTOSAL_ZEPHYR_HAS_THREAD_SELF
rtosal_zephyr_thread_t *rtosal_zephyr_thread_self(void)
{
  rtosal_zephyr_thread_t *self = NULL;

  if (!k_is_pre_kernel())
  {
    void *data = k_thread_custom_data_get();

    /* Only the trampoline stores a record, whose address is its k_thread's. */
    if ((data != NULL) && (data == (void *)k_current_get()))
    {
      self = (rtosal_zephyr_thread_t *)data;
    }
  }

  return self;
}
#endif

/* ---- The heap helpers ---- */

#if RTOSAL_ZEPHYR_HAS_HEAP
rtosal_zephyr_mutex_t *rtosal_zephyr_mutex_create_heap(void)
{
  rtosal_zephyr_mutex_t *memory = (rtosal_zephyr_mutex_t *)k_malloc(sizeof(rtosal_zephyr_mutex_t));
  rtosal_zephyr_mutex_t *mutex = rtosal_zephyr_mutex_create_static(memory);

  if ((mutex == NULL) && (memory != NULL))
  {
    k_free(memory);
  }

  return mutex;
}

bool rtosal_zephyr_mutex_delete_heap(rtosal_zephyr_mutex_t *mutex)
{
  bool done = false;

  if (mutex != NULL)
  {
    k_free(mutex);
    done = true;
  }

  return done;
}

rtosal_zephyr_recursive_mutex_t *rtosal_zephyr_recursive_mutex_create_heap(void)
{
  return rtosal_zephyr_mutex_create_heap();
}

bool rtosal_zephyr_recursive_mutex_delete_heap(rtosal_zephyr_recursive_mutex_t *mutex)
{
  return rtosal_zephyr_mutex_delete_heap(mutex);
}

rtosal_zephyr_wake_t *rtosal_zephyr_wake_create_heap(void)
{
  rtosal_zephyr_wake_t *memory = (rtosal_zephyr_wake_t *)k_malloc(sizeof(rtosal_zephyr_wake_t));
  rtosal_zephyr_wake_t *wake = rtosal_zephyr_wake_create_static(memory);

  if ((wake == NULL) && (memory != NULL))
  {
    k_free(memory);
  }

  return wake;
}

bool rtosal_zephyr_wake_delete_heap(rtosal_zephyr_wake_t *wake)
{
  bool done = false;

  if (wake != NULL)
  {
    k_free(wake);
    done = true;
  }

  return done;
}

rtosal_zephyr_semaphore_t *rtosal_zephyr_semaphore_create_heap(uint32_t max, uint32_t initial)
{
  rtosal_zephyr_semaphore_t *sem = NULL;

  if ((max > 0U) && (initial <= max)) /* checked before allocating; the rest below */
  {
    rtosal_zephyr_semaphore_t *memory =
        (rtosal_zephyr_semaphore_t *)k_malloc(sizeof(rtosal_zephyr_semaphore_t));

    sem = rtosal_zephyr_semaphore_create_static(memory, max, initial);
    if ((sem == NULL) && (memory != NULL))
    {
      k_free(memory);
    }
  }

  return sem;
}

bool rtosal_zephyr_semaphore_delete_heap(rtosal_zephyr_semaphore_t *sem)
{
  bool done = false;

  if (sem != NULL)
  {
    k_free(sem);
    done = true;
  }

  return done;
}

rtosal_zephyr_queue_t *rtosal_zephyr_queue_create_heap(uint32_t item_size, uint32_t length)
{
  rtosal_zephyr_queue_t *queue = NULL;

  if (rtosal_zephyr_queue_size_ok(item_size, length, (uint64_t)sizeof(rtosal_zephyr_queue_t)))
  {
    /* One block: the k_msgq (k_malloc() aligns it for any pointer, all it holds), then its
     * buffer, which needs no alignment. */
    size_t bytes = sizeof(rtosal_zephyr_queue_t) + ((size_t)item_size * (size_t)length);
    char *memory = (char *)k_malloc(bytes);

    if (memory != NULL)
    {
      queue = rtosal_zephyr_queue_create_static((rtosal_zephyr_queue_t *)(void *)memory,
                                                memory + sizeof(rtosal_zephyr_queue_t),
                                                item_size, length);
    }
  }

  return queue;
}

bool rtosal_zephyr_queue_delete_heap(rtosal_zephyr_queue_t *queue)
{
  bool done = false;

  if (queue != NULL)
  {
    if (k_msgq_cleanup(queue) == 0) /* -EBUSY while a thread waits: keep it */
    {
      k_free(queue);
      done = true;
    }
  }

  return done;
}
#endif /* RTOSAL_ZEPHYR_HAS_HEAP */

#if RTOSAL_ZEPHYR_HAS_THREAD_HEAP
rtosal_zephyr_thread_t *rtosal_zephyr_thread_create_heap(uint32_t stack_bytes,
                                                         rtosal_thread_fn_t entry, void *arg,
                                                         int priority, const char *name)
{
  /* k_malloc() aligns only for a pointer; a k_thread may need 16 bytes (x86-64, ia32 with
   * SSE, Xtensa HiFi). */
  const size_t align = (__alignof__(rtosal_zephyr_thread_t) > sizeof(void *))
                           ? __alignof__(rtosal_zephyr_thread_t)
                           : sizeof(void *);
  rtosal_zephyr_thread_t *thread = NULL;

  if ((stack_bytes > 0U) && (entry != NULL) && rtosal_zephyr_priority_ok(priority))
  {
    rtosal_zephyr_thread_t *record =
        (rtosal_zephyr_thread_t *)k_aligned_alloc(align, sizeof(rtosal_zephyr_thread_t));

    if (record != NULL)
    {
      k_thread_stack_t *stack = k_thread_stack_alloc((size_t)stack_bytes, 0);

      if (stack != NULL)
      {
        record->stack = stack;
        rtosal_zephyr_thread_start(record, stack, stack_bytes, entry, arg, priority, name);
        thread = record;
      }
      else
      {
        k_free(record);
      }
    }
  }

  return thread;
}

bool rtosal_zephyr_thread_delete_heap(rtosal_zephyr_thread_t *thread)
{
  bool done = false;

  if (thread != NULL)
  {
    if (rtosal_zephyr_thread_stop(thread))
    {
      if (k_thread_stack_free(thread->stack) == 0) /* the thread is dead: it may go */
      {
        k_free(thread);
        done = true;
      }
    }
  }

  return done;
}
#endif /* RTOSAL_ZEPHYR_HAS_THREAD_HEAP */
