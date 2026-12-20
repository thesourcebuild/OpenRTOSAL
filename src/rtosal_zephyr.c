/**
 * @file rtosal_zephyr.c
 * @brief OpenRTOSAL on Zephyr (rtosal_zephyr.h; details in docs/zephyr.md).
 *
 * SPDX-License-Identifier: MIT
 */

#include "rtosal_zephyr.h"

#include <string.h>

/* Zephyr's k_msgq_cleanup() calls k_free(), which only the kernel memory pool provides:
 * without it the call doesn't link. */
#if defined(CONFIG_KERNEL_MEM_POOL)
#define RTOSAL_ZEPHYR_HAS_MSGQ_CLEANUP 1
#else
#define RTOSAL_ZEPHYR_HAS_MSGQ_CLEANUP 0
#endif

/* The longest finite wait or timer period, in ticks, with 32-bit timeouts: Zephyr adds the
 * ticks elapsed since the last announce (and one) in 32 bits and keeps the sum in an int32_t
 * delta, so a count near INT32_MAX wraps negative: on 4.5.1 that timeout then never expires
 * and holds back every later one. Half leaves room for that sum. */
#define RTOSAL_ZEPHYR_MAX_TICKS ((uint64_t)INT32_MAX / 2U)

/* Semaphore give: "count below the limit, then k_sem_give()" under one lock (docs/zephyr.md,
 * Semaphores). */
static struct k_spinlock s_give_lock;

/* @p ms (at least 1) as ticks, rounded up; with 32-bit timeouts at most
 * RTOSAL_ZEPHYR_MAX_TICKS. */
static uint64_t rtosal_zephyr_ms_to_ticks(uint64_t ms)
{
  uint64_t ticks = k_ms_to_ticks_ceil64(ms);

#if !defined(CONFIG_TIMEOUT_64BIT)
  if (ticks > RTOSAL_ZEPHYR_MAX_TICKS)
  {
    ticks = RTOSAL_ZEPHYR_MAX_TICKS;
  }
#endif

  return ticks;
}

/* A finite wait of @p ms (at least 1) as a Zephyr timeout: rounded up to ticks, capped as
 * above, so a long wait never turns into K_FOREVER or fires early. */
static k_timeout_t rtosal_zephyr_finite_timeout(uint64_t ms)
{
  return K_TICKS((k_ticks_t)rtosal_zephyr_ms_to_ticks(ms));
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

#if RTOSAL_ZEPHYR_HAS_HEAP
/* @p bytes from the system heap, aligned for an object of alignment @p align (k_malloc()
 * aligns only to its chunk, 4 mod 8 on small 32-bit heaps). */
static void *rtosal_zephyr_alloc(size_t bytes, size_t align)
{
  return k_aligned_alloc((align > sizeof(void *)) ? align : sizeof(void *), bytes);
}
#endif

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
    done = true; /* no k_msgq_cleanup() to ask: no thread may wait (docs/zephyr.md) */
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
 * sleeping, named, then started, so a higher-priority thread runs only once it is complete
 * (its thread flags, all clear, included). */
static void rtosal_zephyr_thread_start(rtosal_zephyr_thread_t *record, k_thread_stack_t *stack,
                                       uint32_t stack_bytes, rtosal_thread_fn_t entry,
                                       void *arg, int priority, const char *name)
{
  k_tid_t tid;

  record->entry = entry;
  record->arg = arg;
#if RTOSAL_ZEPHYR_HAS_THREAD_FLAGS
  k_event_init(&record->flags);
#endif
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

/* ---- Time ---- */

uint32_t rtosal_zephyr_time_ms(void)
{
  return k_uptime_get_32(); /* the 64-bit count truncated: wraps cleanly modulo 2^32 */
}

uint64_t rtosal_zephyr_time_ms64(void)
{
  return (uint64_t)k_uptime_get();
}

uint32_t rtosal_zephyr_time_ms_from_isr(void)
{
  return rtosal_zephyr_time_ms();
}

/* ---- Event flags and thread flags: a k_event each ---- */

#if RTOSAL_ZEPHYR_HAS_EVENT_FLAGS || RTOSAL_ZEPHYR_HAS_THREAD_FLAGS
/* @p bits not 0 and inside @p mask. */
static bool rtosal_zephyr_bits_ok(uint32_t bits, uint32_t mask)
{
  return (bits != 0U) && ((bits & ~mask) == 0U);
}

/* A flag wait's arguments: the bits as above, and @p mode only RTOSAL_FLAGS_ANY or _ALL, with
 * or without RTOSAL_FLAGS_CLEAR. */
static bool rtosal_zephyr_wait_args_ok(uint32_t bits, uint32_t mask, uint32_t mode)
{
  return rtosal_zephyr_bits_ok(bits, mask) &&
         ((mode & ~(RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR)) == 0U);
}

/* Waits on @p event (arguments checked) as @p mode says: the bits among @p bits that were set
 * when the condition held, 0 if it didn't in time. With RTOSAL_FLAGS_CLEAR the _safe waits
 * clear them atomically (a wait, then k_event_clear(), would lose bits posted in between). */
static uint32_t rtosal_zephyr_flags_wait(struct k_event *event, uint32_t bits, uint32_t mode,
                                         uint32_t ms)
{
  const k_timeout_t timeout = rtosal_zephyr_timeout(ms);
  const bool all = (mode & RTOSAL_FLAGS_ALL) != 0U;
  uint32_t value;

  if ((mode & RTOSAL_FLAGS_CLEAR) != 0U)
  {
    value = all ? k_event_wait_all_safe(event, bits, false, timeout)
                : k_event_wait_safe(event, bits, false, timeout);
  }
  else
  {
    value = all ? k_event_wait_all(event, bits, false, timeout)
                : k_event_wait(event, bits, false, timeout);
  }

  return value & bits;
}

/* Stores @p value in *@p got, unless @p got is NULL. */
static void rtosal_zephyr_put_got(uint32_t *got, uint32_t value)
{
  if (got != NULL)
  {
    *got = value;
  }
}
#endif

#if RTOSAL_ZEPHYR_HAS_EVENT_FLAGS
rtosal_zephyr_event_flags_t *rtosal_zephyr_event_flags_create_static(
    rtosal_zephyr_event_flags_t *storage)
{
  rtosal_zephyr_event_flags_t *flags = NULL;

  if (storage != NULL)
  {
    k_event_init(storage);
    flags = storage;
  }

  return flags;
}

bool rtosal_zephyr_event_flags_delete_static(rtosal_zephyr_event_flags_t *flags)
{
  return flags != NULL; /* Zephyr keeps no list of them, nor says whether a thread waits */
}

bool rtosal_zephyr_event_flags_set(rtosal_zephyr_event_flags_t *flags, uint32_t bits)
{
  bool done = false;

  if ((flags != NULL) && rtosal_zephyr_bits_ok(bits, RTOSAL_ZEPHYR_EVENT_FLAGS_BITS))
  {
    (void)k_event_post(flags, bits); /* ORs in; k_event_set() would replace */
    done = true;
  }

  return done;
}

bool rtosal_zephyr_event_flags_set_from_isr(rtosal_zephyr_event_flags_t *flags, uint32_t bits)
{
  return rtosal_zephyr_event_flags_set(flags, bits);
}

bool rtosal_zephyr_event_flags_clear(rtosal_zephyr_event_flags_t *flags, uint32_t bits)
{
  bool done = false;

  if ((flags != NULL) && rtosal_zephyr_bits_ok(bits, RTOSAL_ZEPHYR_EVENT_FLAGS_BITS))
  {
    (void)k_event_clear(flags, bits);
    done = true;
  }

  return done;
}

uint32_t rtosal_zephyr_event_flags_get(rtosal_zephyr_event_flags_t *flags)
{
  uint32_t value = 0U;

  if (flags != NULL)
  {
    value = k_event_test(flags, RTOSAL_ZEPHYR_EVENT_FLAGS_BITS);
  }

  return value;
}

bool rtosal_zephyr_event_flags_wait(rtosal_zephyr_event_flags_t *flags, uint32_t bits,
                                    uint32_t mode, uint32_t ms, uint32_t *got)
{
  uint32_t value = 0U;

  if ((flags != NULL) && rtosal_zephyr_wait_args_ok(bits, RTOSAL_ZEPHYR_EVENT_FLAGS_BITS, mode))
  {
    value = rtosal_zephyr_flags_wait(flags, bits, mode, ms);
  }
  rtosal_zephyr_put_got(got, value);

  return value != 0U;
}
#endif /* RTOSAL_ZEPHYR_HAS_EVENT_FLAGS */

#if RTOSAL_ZEPHYR_HAS_THREAD_FLAGS
bool rtosal_zephyr_thread_flags_set(rtosal_zephyr_thread_t *thread, uint32_t bits)
{
  bool done = false;

  if ((thread != NULL) && rtosal_zephyr_bits_ok(bits, RTOSAL_ZEPHYR_THREAD_FLAGS_BITS))
  {
    (void)k_event_post(&thread->flags, bits);
    done = true;
  }

  return done;
}

bool rtosal_zephyr_thread_flags_set_from_isr(rtosal_zephyr_thread_t *thread, uint32_t bits)
{
  return rtosal_zephyr_thread_flags_set(thread, bits);
}
#endif

#if RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_SELF
/* The calling thread's record: NULL in an interrupt, or in a thread OpenRTOSAL didn't create. */
static rtosal_zephyr_thread_t *rtosal_zephyr_flags_owner(void)
{
  rtosal_zephyr_thread_t *self = NULL;

  if (!k_is_in_isr())
  {
    self = rtosal_zephyr_thread_self();
  }

  return self;
}

bool rtosal_zephyr_thread_flags_wait(uint32_t bits, uint32_t mode, uint32_t ms, uint32_t *got)
{
  uint32_t value = 0U;

  if (rtosal_zephyr_wait_args_ok(bits, RTOSAL_ZEPHYR_THREAD_FLAGS_BITS, mode))
  {
    rtosal_zephyr_thread_t *self = rtosal_zephyr_flags_owner();

    if (self != NULL)
    {
      value = rtosal_zephyr_flags_wait(&self->flags, bits, mode, ms);
    }
  }
  rtosal_zephyr_put_got(got, value);

  return value != 0U;
}

bool rtosal_zephyr_thread_flags_clear(uint32_t bits)
{
  bool done = false;

  if (rtosal_zephyr_bits_ok(bits, RTOSAL_ZEPHYR_THREAD_FLAGS_BITS))
  {
    rtosal_zephyr_thread_t *self = rtosal_zephyr_flags_owner();

    if (self != NULL)
    {
      (void)k_event_clear(&self->flags, bits);
      done = true;
    }
  }

  return done;
}

uint32_t rtosal_zephyr_thread_flags_get(void)
{
  uint32_t value = 0U;
  rtosal_zephyr_thread_t *self = rtosal_zephyr_flags_owner();

  if (self != NULL)
  {
    value = k_event_test(&self->flags, RTOSAL_ZEPHYR_THREAD_FLAGS_BITS);
  }

  return value;
}
#endif /* RTOSAL_ZEPHYR_HAS_THREAD_FLAGS_SELF */

/* ---- Timers ---- */

#if RTOSAL_ZEPHYR_HAS_TIMER
/* The record's state, under its spinlock. RUNNING is what start set and stop cleared: a
 * periodic timer's whole answer; a one-shot also needs its timeout still queued. */
#define RTOSAL_ZEPHYR_TIMER_STOPPED 0U
#define RTOSAL_ZEPHYR_TIMER_RUNNING 1U
#define RTOSAL_ZEPHYR_TIMER_DELETING 2U /* delete started: only delete may follow */
#define RTOSAL_ZEPHYR_TIMER_DELETED 3U  /* delete done: nothing returns true */

/* A period of @p ms as ticks (rounded up, at least one); 0 for 0 ms, or with 32-bit timeouts
 * above RTOSAL_ZEPHYR_MAX_TICKS. */
static uint64_t rtosal_zephyr_period_ticks(uint32_t ms)
{
  uint64_t ticks = 0U;

  if (ms != 0U)
  {
    ticks = k_ms_to_ticks_ceil64((uint64_t)ms);
#if !defined(CONFIG_TIMEOUT_64BIT)
    if (ticks > RTOSAL_ZEPHYR_MAX_TICKS)
    {
      ticks = 0U;
    }
#endif
  }

  return ticks;
}

/* Every OpenRTOSAL timer's expiry function, in an interrupt: the record is the k_timer's user
 * data. It calls fn(arg) and writes nothing. */
static void rtosal_zephyr_timer_expiry(struct k_timer *ktimer)
{
  const rtosal_zephyr_timer_t *timer = (const rtosal_zephyr_timer_t *)k_timer_user_data_get(ktimer);

  if (timer != NULL)
  {
    timer->fn(timer->arg);
  }
}

/* Not being deleted (lock held). */
static bool rtosal_zephyr_timer_usable(const rtosal_zephyr_timer_t *timer)
{
  return (timer->state == RTOSAL_ZEPHYR_TIMER_STOPPED) ||
         (timer->state == RTOSAL_ZEPHYR_TIMER_RUNNING);
}

/* Starts, or restarts, the k_timer with the record's period, and marks it running (lock held;
 * the lock order is the record's, then Zephyr's timer and timeout locks, and k_timer_start()
 * never waits). */
static void rtosal_zephyr_timer_arm(rtosal_zephyr_timer_t *timer)
{
  const k_timeout_t period = K_TICKS((k_ticks_t)timer->period);

  k_timer_start(&timer->timer, period, timer->periodic ? period : K_NO_WAIT);
  timer->state = RTOSAL_ZEPHYR_TIMER_RUNNING;
}

/* Whether the timer runs (lock held): a periodic timer by the record's flag, since
 * k_timer_remaining_ticks() reads 0 while its expiry is due or being re-armed; a one-shot also
 * until its timeout is popped (it then reads 0, also inside its own expiry function). */
static bool rtosal_zephyr_timer_running(const rtosal_zephyr_timer_t *timer)
{
  bool running = (timer->state == RTOSAL_ZEPHYR_TIMER_RUNNING);

  if (running && !timer->periodic)
  {
    running = (k_timer_remaining_ticks(&timer->timer) != 0);
  }

  return running;
}

/* Ends the timer (not in an interrupt): marks it being deleted, then, without the lock,
 * k_timer_cleanup() (from Zephyr 4.5.1: it also waits for an expiry function running on
 * another CPU), else k_timer_stop() (one CPU only: the timer gate). True once done. */
static bool rtosal_zephyr_timer_end(rtosal_zephyr_timer_t *timer)
{
  bool go = false;
  bool done = false;

  if (!k_is_in_isr())
  {
    k_spinlock_key_t key = k_spin_lock(&timer->lock);

    if (timer->state != RTOSAL_ZEPHYR_TIMER_DELETED)
    {
      timer->state = RTOSAL_ZEPHYR_TIMER_DELETING;
      go = true;
    }
    k_spin_unlock(&timer->lock, key);
  }

  if (go)
  {
#if ZEPHYR_VERSION_CODE >= ZEPHYR_VERSION(4, 5, 1)
    done = (k_timer_cleanup(&timer->timer) == 0); /* -EAGAIN: a thread syncs on it */
#else
    k_timer_stop(&timer->timer);
    done = true;
#endif
    if (done)
    {
      k_spinlock_key_t key = k_spin_lock(&timer->lock);

      timer->state = RTOSAL_ZEPHYR_TIMER_DELETED;
      k_spin_unlock(&timer->lock, key);
    }
  }

  return done;
}

rtosal_zephyr_timer_t *rtosal_zephyr_timer_create_static(rtosal_zephyr_timer_t *storage,
                                                         rtosal_timer_fn_t fn, void *arg,
                                                         uint32_t period_ms, bool periodic)
{
  rtosal_zephyr_timer_t *timer = NULL;
  const uint64_t ticks = rtosal_zephyr_period_ticks(period_ms);

  if ((storage != NULL) && (fn != NULL) && (ticks != 0U))
  {
    (void)memset(&storage->lock, 0, sizeof(storage->lock));
    storage->fn = fn;
    storage->arg = arg;
    storage->period = ticks;
    storage->periodic = periodic;
    storage->state = RTOSAL_ZEPHYR_TIMER_STOPPED;
    k_timer_init(&storage->timer, rtosal_zephyr_timer_expiry, NULL);
    k_timer_user_data_set(&storage->timer, storage);
    timer = storage;
  }

  return timer;
}

bool rtosal_zephyr_timer_delete_static(rtosal_zephyr_timer_t *timer)
{
  bool done = false;

  if (timer != NULL)
  {
    done = rtosal_zephyr_timer_end(timer);
  }

  return done;
}

bool rtosal_zephyr_timer_start(rtosal_zephyr_timer_t *timer)
{
  bool done = false;

  if (timer != NULL)
  {
    k_spinlock_key_t key = k_spin_lock(&timer->lock);

    if (rtosal_zephyr_timer_usable(timer))
    {
      rtosal_zephyr_timer_arm(timer);
      done = true;
    }
    k_spin_unlock(&timer->lock, key);
  }

  return done;
}

bool rtosal_zephyr_timer_stop(rtosal_zephyr_timer_t *timer)
{
  bool done = false;

  if (timer != NULL)
  {
    k_spinlock_key_t key = k_spin_lock(&timer->lock);

    if (rtosal_zephyr_timer_usable(timer))
    {
      k_timer_stop(&timer->timer); /* no stop function: it never waits */
      timer->state = RTOSAL_ZEPHYR_TIMER_STOPPED;
      done = true;
    }
    k_spin_unlock(&timer->lock, key);
  }

  return done;
}

bool rtosal_zephyr_timer_set_period(rtosal_zephyr_timer_t *timer, uint32_t period_ms)
{
  bool done = false;
  const uint64_t ticks = rtosal_zephyr_period_ticks(period_ms);

  if ((timer != NULL) && (ticks != 0U))
  {
    k_spinlock_key_t key = k_spin_lock(&timer->lock);

    if (rtosal_zephyr_timer_usable(timer))
    {
      const bool running = rtosal_zephyr_timer_running(timer);

      timer->period = ticks;
      if (running)
      {
        rtosal_zephyr_timer_arm(timer); /* restarts from now with the new period */
      }
      done = true;
    }
    k_spin_unlock(&timer->lock, key);
  }

  return done;
}

bool rtosal_zephyr_timer_is_active(rtosal_zephyr_timer_t *timer)
{
  bool active = false;

  if (timer != NULL)
  {
    k_spinlock_key_t key = k_spin_lock(&timer->lock);

    active = rtosal_zephyr_timer_running(timer); /* false once delete has started */
    k_spin_unlock(&timer->lock, key);
  }

  return active;
}
#endif /* RTOSAL_ZEPHYR_HAS_TIMER */

/* ---- Memory pools: a k_mem_slab ---- */

/* One block's bytes for @p block_size: at least a pointer (the slab's free list), rounded up
 * to RTOSAL_ZEPHYR_POOL_ALIGN; 0 for @p block_size 0, or when it doesn't fit 32 bits. */
static uint32_t rtosal_zephyr_pool_stride(uint32_t block_size)
{
  uint64_t bytes = (block_size < sizeof(void *)) ? (uint64_t)sizeof(void *) : block_size;
  uint32_t stride = 0U;

  bytes = ((bytes + RTOSAL_ZEPHYR_POOL_ALIGN - 1U) / RTOSAL_ZEPHYR_POOL_ALIGN) *
          RTOSAL_ZEPHYR_POOL_ALIGN;
  if ((block_size != 0U) && (bytes <= (uint64_t)UINT32_MAX))
  {
    stride = (uint32_t)bytes;
  }

  return stride;
}

/* The bytes of @p count blocks of @p stride bytes; 0 for either 0, or above SIZE_MAX. */
static uint64_t rtosal_zephyr_pool_bytes(uint32_t stride, uint32_t count)
{
  uint64_t bytes = (uint64_t)stride * (uint64_t)count; /* below 2^64: no overflow */

#if SIZE_MAX < UINT64_MAX
  if (bytes > (uint64_t)SIZE_MAX)
  {
    bytes = 0U;
  }
#endif

  return bytes;
}

/* Fills @p pool and makes its slab on @p buffer (arguments checked): NULL if Zephyr refuses. */
static rtosal_zephyr_pool_t *rtosal_zephyr_pool_init(rtosal_zephyr_pool_t *pool, void *buffer,
                                                     uint32_t stride, uint32_t count)
{
  rtosal_zephyr_pool_t *result = NULL;

  if (k_mem_slab_init(&pool->slab, buffer, (size_t)stride, count) == 0)
  {
    pool->base = (uintptr_t)buffer;
    pool->stride = stride;
    pool->count = count;
    result = pool;
  }

  return result;
}

/* Whether @p block is one of @p pool's blocks: inside its buffer, on a block boundary
 * (checked before k_mem_slab_free(), which panics on a foreign pointer). */
static bool rtosal_zephyr_pool_owns(const rtosal_zephyr_pool_t *pool, const void *block)
{
  const uintptr_t address = (uintptr_t)block;
  bool owns = false;

  if (address >= pool->base)
  {
    const uint64_t offset = (uint64_t)(address - pool->base);

    owns = (offset < ((uint64_t)pool->stride * (uint64_t)pool->count)) &&
           ((offset % pool->stride) == 0U);
  }

  return owns;
}

rtosal_zephyr_pool_t *rtosal_zephyr_pool_create_static(rtosal_zephyr_pool_t *storage,
                                                       rtosal_zephyr_pool_word_t *buffer,
                                                       uint32_t buffer_words,
                                                       uint32_t block_size, uint32_t count)
{
  rtosal_zephyr_pool_t *pool = NULL;
  const uint32_t stride = rtosal_zephyr_pool_stride(block_size);
  const uint64_t bytes = rtosal_zephyr_pool_bytes(stride, count);
  const uint64_t words = (bytes + sizeof(rtosal_zephyr_pool_word_t) - 1U) /
                         sizeof(rtosal_zephyr_pool_word_t);

  if ((storage != NULL) && (buffer != NULL) && (bytes != 0U) &&
      (words <= (uint64_t)buffer_words) &&
      (((uintptr_t)buffer % RTOSAL_ZEPHYR_POOL_ALIGN) == 0U))
  {
    pool = rtosal_zephyr_pool_init(storage, buffer, stride, count);
  }

  return pool;
}

bool rtosal_zephyr_pool_delete_static(rtosal_zephyr_pool_t *pool)
{
  return pool != NULL; /* Zephyr keeps no list of them, nor says whether a thread waits */
}

void *rtosal_zephyr_pool_alloc(rtosal_zephyr_pool_t *pool, uint32_t ms)
{
  void *block = NULL;

  if (pool != NULL)
  {
    if (k_mem_slab_alloc(&pool->slab, &block, rtosal_zephyr_timeout(ms)) != 0)
    {
      block = NULL;
    }
  }

  return block;
}

void *rtosal_zephyr_pool_alloc_from_isr(rtosal_zephyr_pool_t *pool)
{
  void *block = NULL;

  if (pool != NULL)
  {
    if (k_mem_slab_alloc(&pool->slab, &block, K_NO_WAIT) != 0)
    {
      block = NULL;
    }
  }

  return block;
}

bool rtosal_zephyr_pool_free(rtosal_zephyr_pool_t *pool, void *block)
{
  bool done = false;

  if ((pool != NULL) && (block != NULL))
  {
    if (rtosal_zephyr_pool_owns(pool, block))
    {
      k_mem_slab_free(&pool->slab, block);
      done = true;
    }
  }

  return done;
}

bool rtosal_zephyr_pool_free_from_isr(rtosal_zephyr_pool_t *pool, void *block)
{
  return rtosal_zephyr_pool_free(pool, block);
}

uint32_t rtosal_zephyr_pool_available(rtosal_zephyr_pool_t *pool)
{
  uint32_t available = 0U;

  if (pool != NULL)
  {
    available = k_mem_slab_num_free_get(&pool->slab);
  }

  return available;
}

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

rtosal_zephyr_pool_t *rtosal_zephyr_pool_create_heap(uint32_t block_size, uint32_t count)
{
  /* One allocation: the record, then the blocks from the next RTOSAL_ZEPHYR_POOL_ALIGN
   * boundary; k_aligned_alloc() aligns the start for both. */
  const size_t offset =
      ((sizeof(rtosal_zephyr_pool_t) + RTOSAL_ZEPHYR_POOL_ALIGN - 1U) / RTOSAL_ZEPHYR_POOL_ALIGN) *
      RTOSAL_ZEPHYR_POOL_ALIGN;
  const size_t align = (__alignof__(rtosal_zephyr_pool_t) > (size_t)RTOSAL_ZEPHYR_POOL_ALIGN)
                           ? __alignof__(rtosal_zephyr_pool_t)
                           : (size_t)RTOSAL_ZEPHYR_POOL_ALIGN;
  const uint32_t stride = rtosal_zephyr_pool_stride(block_size);
  const uint64_t bytes = rtosal_zephyr_pool_bytes(stride, count);
  rtosal_zephyr_pool_t *pool = NULL;

  if ((bytes != 0U) && (bytes <= (uint64_t)(SIZE_MAX - offset))) /* before allocating */
  {
    char *memory = (char *)rtosal_zephyr_alloc(offset + (size_t)bytes, align);

    if (memory != NULL)
    {
      pool = rtosal_zephyr_pool_init((rtosal_zephyr_pool_t *)(void *)memory, memory + offset,
                                     stride, count);
      if (pool == NULL)
      {
        k_free(memory);
      }
    }
  }

  return pool;
}

bool rtosal_zephyr_pool_delete_heap(rtosal_zephyr_pool_t *pool)
{
  bool done = false;

  if (pool != NULL)
  {
    k_free(pool); /* the record and its blocks */
    done = true;
  }

  return done;
}
#endif /* RTOSAL_ZEPHYR_HAS_HEAP */

#if RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_HEAP
rtosal_zephyr_event_flags_t *rtosal_zephyr_event_flags_create_heap(void)
{
  rtosal_zephyr_event_flags_t *memory = (rtosal_zephyr_event_flags_t *)rtosal_zephyr_alloc(
      sizeof(rtosal_zephyr_event_flags_t), __alignof__(rtosal_zephyr_event_flags_t));

  return rtosal_zephyr_event_flags_create_static(memory); /* NULL stays NULL */
}

bool rtosal_zephyr_event_flags_delete_heap(rtosal_zephyr_event_flags_t *flags)
{
  bool done = false;

  if (flags != NULL)
  {
    k_free(flags);
    done = true;
  }

  return done;
}
#endif /* RTOSAL_ZEPHYR_HAS_EVENT_FLAGS_HEAP */

#if RTOSAL_ZEPHYR_HAS_TIMER_HEAP
rtosal_zephyr_timer_t *rtosal_zephyr_timer_create_heap(rtosal_timer_fn_t fn, void *arg,
                                                       uint32_t period_ms, bool periodic)
{
  rtosal_zephyr_timer_t *timer = NULL;

  if ((fn != NULL) && (rtosal_zephyr_period_ticks(period_ms) != 0U)) /* before allocating */
  {
    rtosal_zephyr_timer_t *memory = (rtosal_zephyr_timer_t *)rtosal_zephyr_alloc(
        sizeof(rtosal_zephyr_timer_t), __alignof__(rtosal_zephyr_timer_t));

    timer = rtosal_zephyr_timer_create_static(memory, fn, arg, period_ms, periodic);
    if ((timer == NULL) && (memory != NULL))
    {
      k_free(memory);
    }
  }

  return timer;
}

bool rtosal_zephyr_timer_delete_heap(rtosal_zephyr_timer_t *timer)
{
  bool done = false;

  if (timer != NULL)
  {
    if (rtosal_zephyr_timer_end(timer)) /* no expiry function runs any more: it may go */
    {
      k_free(timer);
      done = true;
    }
  }

  return done;
}
#endif /* RTOSAL_ZEPHYR_HAS_TIMER_HEAP */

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
