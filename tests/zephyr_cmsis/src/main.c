/* OpenRTOSAL's CMSIS-RTOS2 adapter on Zephyr's CMSIS layer (native_sim). Every adapter
 * function is referenced once, in code that never runs (a link check). What runs: the
 * queue-size check (sizes the layers' 32-bit products would wrap give NULL before any CMSIS
 * call), time, event flags, timers, thread flags (in a thread OpenRTOSAL creates), and static
 * and heap memory pools; the other side of each wait is the system workqueue (a thread) or a
 * k_timer handler (an interrupt). Then threads nobody joins (also with
 * RTOSAL_CMSIS_NO_THREADS), calloc and free (8-byte aligned, from the system heap), sleep and
 * the kernel's state. Built four ways (tests/zephyr_cmsis/CMakeLists.txt): as is, with
 * RTOSAL_CMSIS_NO_THREADS, with timeout32.conf, where the 32-bit-timeout checks run too, and
 * without a system heap. Prints "N checks, 0 failures". */
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/portability/cmsis_types.h>
#include "rtosal_cmsis.h"

/* The hook types take the adapter's functions without a cast; a wake is a timer callback. */
static const rtosal_lock_fn_t s_lock_fn = rtosal_cmsis_lock;
static const rtosal_lock_fn_t s_recursive_lock_fn = rtosal_cmsis_recursive_lock;
static const rtosal_wake_fn_t s_wake_fn = rtosal_cmsis_wake;
static const rtosal_wake_fn_t s_queue_wake_fn = rtosal_cmsis_queue_wake;
static const rtosal_timer_fn_t s_timer_wake_fn = rtosal_cmsis_wake;

/* Never true: the calls under it are linked, never run. */
static volatile bool s_link_only;

static int s_checks, s_failures;

static void check(bool ok, const char *what, int line)
{
  s_checks++;
  if (!ok) { s_failures++; printk("  FAIL line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

/* Milliseconds since @p t0 on the adapter's clock. */
static uint32_t since(uint32_t t0)
{
  return rtosal_cmsis_time_ms() - t0;
}

/* Something to do later, in the system workqueue (a thread) or a k_timer handler (an
 * interrupt). */
typedef void (*action_fn)(void);
static struct k_work_delayable s_work[2];
static action_fn s_work_action[2];
static struct k_timer s_isr_timer;
static action_fn s_isr_action;

static void work0(struct k_work *w) { (void)w; s_work_action[0](); }
static void work1(struct k_work *w) { (void)w; s_work_action[1](); }
static void isr_expiry(struct k_timer *t) { (void)t; s_isr_action(); }

static void later_in_thread(int i, uint32_t ms, action_fn fn)
{
  s_work_action[i] = fn;
  (void)k_work_schedule(&s_work[i], K_MSEC(ms));
}

static void later_in_isr(uint32_t ms, action_fn fn)
{
  s_isr_action = fn;
  k_timer_start(&s_isr_timer, K_MSEC(ms), K_NO_WAIT);
}

static struct cmsis_rtos_msgq_cb s_msgq_cb;
static uint32_t s_msgq_items[16]; /* 64 bytes */

static struct cmsis_rtos_mutex_cb s_mutex_cb;
static struct cmsis_rtos_mutex_cb s_recursive_cb;
static struct cmsis_rtos_semaphore_cb s_sem_cb;
static struct cmsis_rtos_event_cb s_event_cb;
#if RTOSAL_CMSIS_HAS_TIMER
static rtosal_cmsis_timer_storage_t s_timer_storage;
#endif
#if RTOSAL_CMSIS_HAS_POOL
static rtosal_cmsis_pool_storage_t s_pool_storage;
#define POOL_BLOCK 24U
#define POOL_COUNT 4U
static rtosal_cmsis_pool_word_t s_pool_buf[RTOSAL_CMSIS_POOL_WORDS(POOL_BLOCK, POOL_COUNT)];
#endif

#if RTOSAL_CMSIS_HAS_THREAD
#define THREADS 3
static rtosal_cmsis_thread_storage_t s_thread_storage[THREADS];
K_THREAD_STACK_ARRAY_DEFINE(s_thread_stacks, THREADS, 2048);
#endif

#if RTOSAL_CMSIS_HAS_THREAD_FLAGS
static int s_threads_made = 1; /* [0] is the link check's */

/* A static thread at osPriorityNormal (each in fresh storage: Zephyr's layer never takes a
 * thread off its list). */
static rtosal_cmsis_thread_t *make_thread(rtosal_thread_fn_t fn)
{
  /* Through a void * variable: GCC warns on any cast from Zephyr's packed stack element. */
  void *stack = s_thread_stacks[s_threads_made];
  rtosal_cmsis_thread_t *t;

  t = rtosal_cmsis_thread_create_static(&s_thread_storage[s_threads_made], (uint64_t *)stack,
                                        K_THREAD_STACK_SIZEOF(s_thread_stacks[s_threads_made]),
                                        fn, NULL, osPriorityNormal, "test");
  s_threads_made++;
  return t;
}
#endif

#if RTOSAL_CMSIS_HAS_THREAD
static void entry(void *arg)
{
  (void)arg;
}
#endif

static void on_timer(void *arg)
{
  (void)atomic_inc((atomic_t *)arg);
}

/* Every adapter function once; never called at run time. */
static void link_every_function(void)
{
  static const uint32_t item = 1U;
  rtosal_cmsis_queue_wake_t wake_arg;
  uint32_t out = 0U;
  osMutexId_t m;
  osSemaphoreId_t s;
  osMessageQueueId_t q;
  osEventFlagsId_t e;

  (void)s_lock_fn(NULL, true);
  (void)s_recursive_lock_fn(NULL, true);
  s_wake_fn(rtosal_cmsis_wake_self());
  (void)rtosal_cmsis_wait(1U);

  m = rtosal_cmsis_mutex_create_static(&s_mutex_cb, sizeof(s_mutex_cb));
  (void)rtosal_cmsis_mutex_lock(m, RTOSAL_NO_WAIT);
  (void)rtosal_cmsis_mutex_unlock(m);
  (void)rtosal_cmsis_lock(m, false);
  (void)rtosal_cmsis_mutex_delete_static(m);
  (void)rtosal_cmsis_mutex_delete_heap(rtosal_cmsis_mutex_create_heap());

  m = rtosal_cmsis_recursive_mutex_create_static(&s_recursive_cb, sizeof(s_recursive_cb));
  (void)rtosal_cmsis_recursive_mutex_lock(m, RTOSAL_WAIT_FOREVER);
  (void)rtosal_cmsis_recursive_mutex_unlock(m);
  (void)rtosal_cmsis_recursive_lock(m, false);
  (void)rtosal_cmsis_recursive_mutex_delete_static(m);
  (void)rtosal_cmsis_recursive_mutex_delete_heap(rtosal_cmsis_recursive_mutex_create_heap());

  s = rtosal_cmsis_semaphore_create_static(&s_sem_cb, sizeof(s_sem_cb), 2U, 0U);
  (void)rtosal_cmsis_semaphore_give(s);
  (void)rtosal_cmsis_semaphore_give_from_isr(s);
  (void)rtosal_cmsis_semaphore_take(s, 10U);
  (void)rtosal_cmsis_semaphore_count(s);
  (void)rtosal_cmsis_semaphore_delete_static(s);
  (void)rtosal_cmsis_semaphore_delete_heap(rtosal_cmsis_semaphore_create_heap(1U, 1U));

  q = rtosal_cmsis_queue_create_static(&s_msgq_cb, sizeof(s_msgq_cb), s_msgq_items,
                                       sizeof(s_msgq_items), sizeof(uint32_t), 16U);
  (void)rtosal_cmsis_queue_send(q, &item, RTOSAL_NO_WAIT);
  (void)rtosal_cmsis_queue_send_from_isr(q, &item);
  wake_arg.queue = q;
  wake_arg.item = &item;
  s_queue_wake_fn(&wake_arg);
  (void)rtosal_cmsis_queue_receive(q, &out, 10U);
  (void)rtosal_cmsis_queue_count(q);
  (void)rtosal_cmsis_queue_reset(q);
  (void)rtosal_cmsis_queue_delete_static(q);
  (void)rtosal_cmsis_queue_delete_heap(rtosal_cmsis_queue_create_heap(4U, 4U));

#if RTOSAL_CMSIS_HAS_THREAD
  {
    void *stack = s_thread_stacks[0];
    rtosal_cmsis_thread_t *t;

    t = rtosal_cmsis_thread_create_static(&s_thread_storage[0], (uint64_t *)stack,
                                          K_THREAD_STACK_SIZEOF(s_thread_stacks[0]), entry,
                                          NULL, osPriorityNormal, "static");
    (void)rtosal_cmsis_thread_set_priority(t, osPriorityAboveNormal);
    (void)rtosal_cmsis_thread_suspend(t);
    (void)rtosal_cmsis_thread_resume(t);
    (void)rtosal_cmsis_thread_join(t);
    (void)rtosal_cmsis_thread_flags_set(t, 2U);
    (void)rtosal_cmsis_thread_flags_set_from_isr(t, 2U);
    (void)rtosal_cmsis_thread_flags_wait(2U, RTOSAL_FLAGS_ANY, 1U, &out);
    (void)rtosal_cmsis_thread_flags_clear(2U);
    (void)rtosal_cmsis_thread_flags_get();
    (void)rtosal_cmsis_thread_delete_static(t);
    t = rtosal_cmsis_thread_create_heap(0U, entry, NULL, osPriorityNormal, "heap");
    (void)(rtosal_cmsis_thread_self() == t);
    (void)rtosal_cmsis_thread_delete_heap(t);
  }
#endif

  (void)rtosal_cmsis_time_ms();
  (void)rtosal_cmsis_time_ms_from_isr();
  (void)rtosal_cmsis_time_ms64();

  e = rtosal_cmsis_event_flags_create_static(&s_event_cb, sizeof(s_event_cb));
  (void)rtosal_cmsis_event_flags_set(e, 1U);
  (void)rtosal_cmsis_event_flags_set_from_isr(e, 1U);
  (void)rtosal_cmsis_event_flags_clear(e, 1U);
  (void)rtosal_cmsis_event_flags_get(e);
  (void)rtosal_cmsis_event_flags_wait(e, 1U, RTOSAL_FLAGS_ANY, 1U, &out);
  (void)rtosal_cmsis_event_flags_delete_static(e);
  (void)rtosal_cmsis_event_flags_delete_heap(rtosal_cmsis_event_flags_create_heap());

#if RTOSAL_CMSIS_HAS_TIMER
  {
    rtosal_cmsis_timer_t *t;

    t = rtosal_cmsis_timer_create_static(&s_timer_storage, s_timer_wake_fn, NULL, 10U, false);
    (void)rtosal_cmsis_timer_start(t);
    (void)rtosal_cmsis_timer_stop(t);
    (void)rtosal_cmsis_timer_set_period(t, 20U);
    (void)rtosal_cmsis_timer_is_active(t);
    (void)rtosal_cmsis_timer_delete_static(t);
    (void)rtosal_cmsis_timer_delete_heap(rtosal_cmsis_timer_create_heap(on_timer, NULL, 1U,
                                                                        true));
  }
#endif

#if RTOSAL_CMSIS_HAS_POOL
  {
    rtosal_cmsis_pool_t *p;
    void *block;

    p = rtosal_cmsis_pool_create_static(&s_pool_storage, s_pool_buf, ARRAY_SIZE(s_pool_buf),
                                        POOL_BLOCK, POOL_COUNT);
    block = rtosal_cmsis_pool_alloc(p, RTOSAL_NO_WAIT);
    (void)rtosal_cmsis_pool_free(p, block);
    block = rtosal_cmsis_pool_alloc_from_isr(p);
    (void)rtosal_cmsis_pool_free_from_isr(p, block);
    (void)rtosal_cmsis_pool_available(p);
    (void)rtosal_cmsis_pool_delete_static(p);
    (void)rtosal_cmsis_pool_delete_heap(rtosal_cmsis_pool_create_heap(8U, 2U));
  }
#endif

  (void)rtosal_cmsis_thread_create_detached(0U, on_timer, NULL, osPriorityNormal, "detached");
#if RTOSAL_CMSIS_HAS_CALLOC
  rtosal_cmsis_free(rtosal_cmsis_calloc(2U, 8U));
#endif
  rtosal_cmsis_sleep_ms(1U);
  (void)rtosal_cmsis_scheduler_running();
  (void)rtosal_cmsis_scheduler_init();
  (void)rtosal_cmsis_scheduler_start();
}

/* ---- Queue sizes ---- */

static void test_queue_sizes(void)
{
  /* Each gives NULL before any CMSIS call. */
  CHECK(rtosal_cmsis_queue_create_static(&s_msgq_cb, sizeof(s_msgq_cb), s_msgq_items,
                                         sizeof(s_msgq_items), 0x10000U, 0x10000U) == NULL);
  CHECK(rtosal_cmsis_queue_create_static(&s_msgq_cb, sizeof(s_msgq_cb), s_msgq_items,
                                         sizeof(s_msgq_items), 2U, 0x80000001U) == NULL);
  CHECK(rtosal_cmsis_queue_create_static(&s_msgq_cb, sizeof(s_msgq_cb), s_msgq_items,
                                         sizeof(s_msgq_items), 4U, 17U) == NULL);
  CHECK(rtosal_cmsis_queue_create_static(&s_msgq_cb, sizeof(s_msgq_cb), s_msgq_items,
                                         sizeof(s_msgq_items), 0U, 4U) == NULL);
  CHECK(rtosal_cmsis_queue_create_static(&s_msgq_cb, sizeof(s_msgq_cb), s_msgq_items,
                                         sizeof(s_msgq_items), 4U, 0U) == NULL);
  CHECK(rtosal_cmsis_queue_create_static(NULL, sizeof(s_msgq_cb), s_msgq_items,
                                         sizeof(s_msgq_items), 4U, 4U) == NULL);
  CHECK(rtosal_cmsis_queue_create_static(&s_msgq_cb, sizeof(s_msgq_cb), NULL,
                                         sizeof(s_msgq_items), 4U, 4U) == NULL);
  CHECK(rtosal_cmsis_queue_create_heap(0x10000U, 0x10000U) == NULL);
  CHECK(rtosal_cmsis_queue_create_heap(
          1U, (uint32_t)CONFIG_CMSIS_V2_MSGQ_MAX_DYNAMIC_SIZE + 1U) == NULL);
}

/* ---- Time ---- */

static volatile uint32_t s_isr_ms;

static void read_time_in_isr(void)
{
  s_isr_ms = rtosal_cmsis_time_ms_from_isr();
}

static void test_time(void)
{
  uint32_t t0 = rtosal_cmsis_time_ms();
  uint64_t u0 = rtosal_cmsis_time_ms64();
  uint32_t a;
  uint32_t b;

  k_msleep(100);
  CHECK((since(t0) >= 100U) && (since(t0) <= 110U));
  CHECK((rtosal_cmsis_time_ms64() - u0 >= 100U) && (rtosal_cmsis_time_ms64() - u0 <= 110U));
  a = rtosal_cmsis_time_ms();
  b = (uint32_t)rtosal_cmsis_time_ms64(); /* the same clock, modulo 2^32 */
  CHECK((uint32_t)(b - a) <= 10U);
  t0 = rtosal_cmsis_time_ms();
  s_isr_ms = t0 - 1U;
  later_in_isr(30U, read_time_in_isr);
  k_msleep(60);
  CHECK(((uint32_t)(s_isr_ms - t0) >= 30U) && ((uint32_t)(s_isr_ms - t0) <= 40U));
  /* The wrap rule, on synthetic values: unsigned subtraction across 2^32. */
  {
    volatile uint32_t start = 0xFFFFFFF0U;
    volatile uint32_t now = 0x00000010U;

    CHECK((uint32_t)(now - start) == 0x20U);
  }
}

/* ---- Event flags ---- */

static osEventFlagsId_t s_ef;
static volatile bool s_isr_ok;

static void ef_set_8_in_isr(void)
{
  s_isr_ok = rtosal_cmsis_event_flags_set_from_isr(s_ef, 0x8U);
}
static void ef_set_1(void) { (void)rtosal_cmsis_event_flags_set(s_ef, 0x1U); }
static void ef_set_2(void) { (void)rtosal_cmsis_event_flags_set(s_ef, 0x2U); }

static void test_event_flags(void)
{
  uint32_t got = 0U;
  uint32_t t0;
  osEventFlagsId_t h;

  s_ef = rtosal_cmsis_event_flags_create_static(&s_event_cb, sizeof(s_event_cb));
  CHECK(s_ef != NULL);
  CHECK(rtosal_cmsis_event_flags_create_static(NULL, sizeof(s_event_cb)) == NULL);
  CHECK(rtosal_cmsis_event_flags_get(s_ef) == 0U);
  CHECK(rtosal_cmsis_event_flags_set(s_ef, 0x5U));
  CHECK(rtosal_cmsis_event_flags_get(s_ef) == 0x5U);
  CHECK(!rtosal_cmsis_event_flags_set(s_ef, 0U));
  CHECK(!rtosal_cmsis_event_flags_set(s_ef, 0x80000000U));
  CHECK(!rtosal_cmsis_event_flags_set(NULL, 0x1U));
  CHECK(!rtosal_cmsis_event_flags_set_from_isr(s_ef, 0U));
  CHECK(!rtosal_cmsis_event_flags_clear(s_ef, 0U));
  CHECK(!rtosal_cmsis_event_flags_clear(s_ef, 0x80000000U));
  CHECK(!rtosal_cmsis_event_flags_clear(NULL, 0x1U));
  CHECK(rtosal_cmsis_event_flags_get(NULL) == 0U);
  /* any, all, without clearing: got is the value & bits */
  CHECK(rtosal_cmsis_event_flags_wait(s_ef, 0x3U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got) &&
        (got == 0x1U));
  got = 99U;
  CHECK(!rtosal_cmsis_event_flags_wait(s_ef, 0x3U, RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT, &got) &&
        (got == 0U));
  CHECK(rtosal_cmsis_event_flags_wait(s_ef, 0x5U, RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT, &got) &&
        (got == 0x5U));
  CHECK(rtosal_cmsis_event_flags_get(s_ef) == 0x5U);
  /* clearing takes the bits waited for, nothing else */
  CHECK(rtosal_cmsis_event_flags_wait(s_ef, 0x3U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                      RTOSAL_NO_WAIT, &got) && (got == 0x1U));
  CHECK(rtosal_cmsis_event_flags_get(s_ef) == 0x4U);
  CHECK(rtosal_cmsis_event_flags_clear(s_ef, 0x4U));
  CHECK(rtosal_cmsis_event_flags_get(s_ef) == 0U);
  /* bad arguments */
  CHECK(!rtosal_cmsis_event_flags_wait(s_ef, 0U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(!rtosal_cmsis_event_flags_wait(s_ef, 0x80000000U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT,
                                       &got));
  CHECK(!rtosal_cmsis_event_flags_wait(s_ef, 0x1U, 4U, RTOSAL_NO_WAIT, &got));
  CHECK(!rtosal_cmsis_event_flags_wait(NULL, 0x1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  /* a finite wait that times out */
  t0 = rtosal_cmsis_time_ms();
  CHECK(!rtosal_cmsis_event_flags_wait(s_ef, 0x2U, RTOSAL_FLAGS_ANY, 50U, NULL));
  CHECK((since(t0) >= 50U) && (since(t0) <= 70U));
  /* set from an interrupt ends a forever wait */
  s_isr_ok = false;
  t0 = rtosal_cmsis_time_ms();
  later_in_isr(30U, ef_set_8_in_isr);
  CHECK(rtosal_cmsis_event_flags_wait(s_ef, 0x8U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                      RTOSAL_WAIT_FOREVER, &got) && (got == 0x8U));
  CHECK(s_isr_ok);
  CHECK(since(t0) >= 30U);
  CHECK(rtosal_cmsis_event_flags_get(s_ef) == 0U);
  /* set from another thread: all of two bits, set 20 ms apart */
  t0 = rtosal_cmsis_time_ms();
  later_in_thread(0, 20U, ef_set_1);
  later_in_thread(1, 40U, ef_set_2);
  CHECK(rtosal_cmsis_event_flags_wait(s_ef, 0x3U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR, 1000U,
                                      &got) && (got == 0x3U));
  CHECK((since(t0) >= 40U) && (since(t0) < 100U));
  CHECK(rtosal_cmsis_event_flags_get(s_ef) == 0U);
  CHECK(rtosal_cmsis_event_flags_delete_static(s_ef));
  CHECK(!rtosal_cmsis_event_flags_delete_static(NULL));
  /* heap: 31 usable bits on Zephyr's layer */
  h = rtosal_cmsis_event_flags_create_heap();
  CHECK(h != NULL);
  CHECK(rtosal_cmsis_event_flags_set(h, RTOSAL_CMSIS_EVENT_FLAGS_BITS));
  CHECK(rtosal_cmsis_event_flags_get(h) == 0x7FFFFFFFU);
  CHECK(rtosal_cmsis_event_flags_delete_heap(h));
}

/* ---- Timers ---- */

#if RTOSAL_CMSIS_HAS_TIMER
static atomic_t s_fired;
static atomic_t s_ticks;

static void test_timers(void)
{
  rtosal_cmsis_timer_storage_t other;
  rtosal_cmsis_timer_t *t;
  rtosal_cmsis_timer_t *h;
  atomic_val_t n;

  /* a static one-shot, 30 ms */
  t = rtosal_cmsis_timer_create_static(&s_timer_storage, on_timer, &s_fired, 30U, false);
  CHECK(t != NULL);
  CHECK(rtosal_cmsis_timer_create_static(&other, NULL, NULL, 30U, false) == NULL);
  CHECK(rtosal_cmsis_timer_create_static(&other, on_timer, NULL, 0U, false) == NULL);
  CHECK(rtosal_cmsis_timer_create_static(NULL, on_timer, NULL, 30U, false) == NULL);
  CHECK(!rtosal_cmsis_timer_is_active(t)); /* created stopped */
  k_msleep(50);
  CHECK(atomic_get(&s_fired) == 0);
  CHECK(rtosal_cmsis_timer_start(t));
  CHECK(rtosal_cmsis_timer_is_active(t));
  k_msleep(60);
  CHECK(atomic_get(&s_fired) == 1);
  CHECK(!rtosal_cmsis_timer_is_active(t));
  /* a one-shot that has fired, given a longer period, stays stopped */
  CHECK(rtosal_cmsis_timer_set_period(t, 100U));
  CHECK(!rtosal_cmsis_timer_is_active(t));
  k_msleep(150);
  CHECK(atomic_get(&s_fired) == 1);
  /* start uses the new period; a start while running restarts it */
  CHECK(rtosal_cmsis_timer_start(t));
  k_msleep(50);
  CHECK((atomic_get(&s_fired) == 1) && rtosal_cmsis_timer_is_active(t));
  CHECK(rtosal_cmsis_timer_start(t));
  k_msleep(70); /* 120 ms after the first start, 70 after the restart */
  CHECK(atomic_get(&s_fired) == 1);
  k_msleep(50);
  CHECK(atomic_get(&s_fired) == 2);
  /* stop a running one-shot; stopping a stopped one is true */
  CHECK(rtosal_cmsis_timer_start(t));
  k_msleep(20);
  CHECK(rtosal_cmsis_timer_stop(t));
  CHECK(!rtosal_cmsis_timer_is_active(t));
  k_msleep(150);
  CHECK(atomic_get(&s_fired) == 2);
  CHECK(rtosal_cmsis_timer_stop(t));
  /* set_period on a running timer restarts it with the new period */
  CHECK(rtosal_cmsis_timer_start(t));
  k_msleep(50);
  CHECK(rtosal_cmsis_timer_set_period(t, 30U));
  CHECK(rtosal_cmsis_timer_is_active(t));
  k_msleep(20);
  CHECK(atomic_get(&s_fired) == 2);
  k_msleep(20);
  CHECK(atomic_get(&s_fired) == 3);
  CHECK(!rtosal_cmsis_timer_set_period(t, 0U));
  /* delete: then nothing more, not even a second delete */
  CHECK(rtosal_cmsis_timer_start(t));
  CHECK(rtosal_cmsis_timer_delete_static(t));
  CHECK(!rtosal_cmsis_timer_delete_static(t));
  CHECK(!rtosal_cmsis_timer_start(t));
  CHECK(!rtosal_cmsis_timer_stop(t));
  CHECK(!rtosal_cmsis_timer_set_period(t, 30U));
  CHECK(!rtosal_cmsis_timer_is_active(t));
  k_msleep(60);
  CHECK(atomic_get(&s_fired) == 3);

  /* a heap periodic timer, 20 ms */
  h = rtosal_cmsis_timer_create_heap(on_timer, &s_ticks, 20U, true);
  CHECK(h != NULL);
  CHECK(rtosal_cmsis_timer_create_heap(NULL, NULL, 20U, true) == NULL);
  CHECK(rtosal_cmsis_timer_create_heap(on_timer, NULL, 0U, true) == NULL);
  CHECK(rtosal_cmsis_timer_start(h));
  k_msleep(210);
  n = atomic_get(&s_ticks);
  CHECK((n >= 9) && (n <= 11));
  CHECK(rtosal_cmsis_timer_is_active(h));
  /* stop: the count stops rising one period after it */
  CHECK(rtosal_cmsis_timer_stop(h));
  CHECK(!rtosal_cmsis_timer_is_active(h));
  k_msleep(20);
  n = atomic_get(&s_ticks);
  k_msleep(100);
  CHECK(atomic_get(&s_ticks) == n);
  /* a stopped timer keeps a new period for its next start */
  CHECK(rtosal_cmsis_timer_set_period(h, 50U));
  CHECK(!rtosal_cmsis_timer_is_active(h));
  k_msleep(100);
  CHECK(atomic_get(&s_ticks) == n);
  CHECK(rtosal_cmsis_timer_start(h));
  k_msleep(210);
  CHECK((atomic_get(&s_ticks) - n >= 4) && (atomic_get(&s_ticks) - n <= 5));
  /* delete while running: then no more calls */
  CHECK(rtosal_cmsis_timer_delete_heap(h));
  n = atomic_get(&s_ticks);
  k_msleep(100);
  CHECK(atomic_get(&s_ticks) == n);
  /* a wake as the callback */
  h = rtosal_cmsis_timer_create_heap(s_timer_wake_fn, NULL, 10U, false);
  CHECK(h != NULL);
  CHECK(rtosal_cmsis_timer_delete_heap(h));
  /* NULL */
  CHECK(!rtosal_cmsis_timer_start(NULL));
  CHECK(!rtosal_cmsis_timer_stop(NULL));
  CHECK(!rtosal_cmsis_timer_set_period(NULL, 10U));
  CHECK(!rtosal_cmsis_timer_is_active(NULL));
  CHECK(!rtosal_cmsis_timer_delete_static(NULL));
  CHECK(!rtosal_cmsis_timer_delete_heap(NULL));
}
#endif

/* ---- Memory pools ---- */

#if RTOSAL_CMSIS_HAS_POOL
static rtosal_cmsis_pool_t *s_pool;
static void *s_block;
static volatile bool s_isr_free_ok;
static void *volatile s_isr_block;

static void pool_free_later(void) { (void)rtosal_cmsis_pool_free(s_pool, s_block); }

static void pool_in_isr(void)
{
  s_isr_block = rtosal_cmsis_pool_alloc_from_isr(s_pool);
  s_isr_free_ok = rtosal_cmsis_pool_free_from_isr(s_pool, s_block);
}

/* Takes every block of @p p: distinct, aligned and inside [@p lo, @p hi). */
static void pool_fill(rtosal_cmsis_pool_t *p, void **blocks, const char *lo, const char *hi)
{
  uint32_t i;
  uint32_t j;

  for (i = 0U; i < POOL_COUNT; i++)
  {
    blocks[i] = rtosal_cmsis_pool_alloc(p, RTOSAL_NO_WAIT);
    CHECK(blocks[i] != NULL);
    CHECK(((uintptr_t)blocks[i] % RTOSAL_CMSIS_POOL_ALIGN) == 0U);
    CHECK(((const char *)blocks[i] >= lo) && ((const char *)blocks[i] < hi));
    for (j = 0U; j < i; j++)
    {
      CHECK(blocks[i] != blocks[j]);
    }
  }
  CHECK(rtosal_cmsis_pool_alloc(p, RTOSAL_NO_WAIT) == NULL);
  CHECK(rtosal_cmsis_pool_available(p) == 0U);
}

static void test_pools(void)
{
  rtosal_cmsis_pool_storage_t other;
  void *blocks[POOL_COUNT];
  uint32_t local = 0U;
  uint32_t t0;
  uint32_t i;
  const char *lo = (const char *)s_pool_buf;
  const char *hi = lo + sizeof(s_pool_buf);

  CHECK((RTOSAL_CMSIS_POOL_ALIGN == 8U) || (RTOSAL_CMSIS_POOL_ALIGN == 4U));
  CHECK(RTOSAL_CMSIS_POOL_BLOCK_SIZE(POOL_BLOCK) % RTOSAL_CMSIS_POOL_ALIGN == 0U);
  CHECK(RTOSAL_CMSIS_POOL_BLOCK_SIZE(1U) == sizeof(void *));
  /* argument checks before any CMSIS call */
  CHECK(rtosal_cmsis_pool_create_static(&other, s_pool_buf, ARRAY_SIZE(s_pool_buf) - 1U,
                                        POOL_BLOCK, POOL_COUNT) == NULL);
  CHECK(rtosal_cmsis_pool_create_static(&other, (rtosal_cmsis_pool_word_t *)(void *)(lo + 4),
                                        ARRAY_SIZE(s_pool_buf) - 1U, POOL_BLOCK, 2U) == NULL);
  CHECK(rtosal_cmsis_pool_create_static(&other, s_pool_buf, ARRAY_SIZE(s_pool_buf), 0U,
                                        POOL_COUNT) == NULL);
  CHECK(rtosal_cmsis_pool_create_static(&other, s_pool_buf, ARRAY_SIZE(s_pool_buf),
                                        POOL_BLOCK, 0U) == NULL);
  CHECK(rtosal_cmsis_pool_create_static(NULL, s_pool_buf, ARRAY_SIZE(s_pool_buf),
                                        POOL_BLOCK, POOL_COUNT) == NULL);
  CHECK(rtosal_cmsis_pool_create_static(&other, NULL, ARRAY_SIZE(s_pool_buf), POOL_BLOCK,
                                        POOL_COUNT) == NULL);
  CHECK(rtosal_cmsis_pool_create_heap(0x10000U, 0x10000U) == NULL); /* above 32 bits */
  CHECK(rtosal_cmsis_pool_create_heap(0U, 4U) == NULL);

  /* static: alloc to empty, then NULL */
  s_pool = rtosal_cmsis_pool_create_static(&s_pool_storage, s_pool_buf, ARRAY_SIZE(s_pool_buf),
                                           POOL_BLOCK, POOL_COUNT);
  CHECK(s_pool != NULL);
  CHECK(rtosal_cmsis_pool_available(s_pool) == POOL_COUNT);
  pool_fill(s_pool, blocks, lo, hi);
  t0 = rtosal_cmsis_time_ms();
  CHECK(rtosal_cmsis_pool_alloc(s_pool, 30U) == NULL);
  CHECK(since(t0) >= 30U);
  /* foreign, misaligned and out-of-range pointers are refused */
  CHECK(!rtosal_cmsis_pool_free(s_pool, NULL));
  CHECK(!rtosal_cmsis_pool_free(s_pool, &local));
  CHECK(!rtosal_cmsis_pool_free(s_pool, (char *)blocks[0] + 1));
  CHECK(!rtosal_cmsis_pool_free(s_pool, (char *)blocks[0] + RTOSAL_CMSIS_POOL_ALIGN));
  CHECK(!rtosal_cmsis_pool_free(s_pool, (char *)s_pool->base +
                                          (RTOSAL_CMSIS_POOL_BLOCK_SIZE(POOL_BLOCK) * POOL_COUNT)));
  CHECK(!rtosal_cmsis_pool_free(NULL, blocks[0]));
  CHECK(rtosal_cmsis_pool_available(s_pool) == 0U);
  /* a free really returns the block (Zephyr's own free would skip a static pool) */
  CHECK(rtosal_cmsis_pool_free(s_pool, blocks[0]));
  CHECK(rtosal_cmsis_pool_available(s_pool) == 1U);
  CHECK(rtosal_cmsis_pool_alloc(s_pool, RTOSAL_NO_WAIT) == blocks[0]);
  /* a waiting alloc is woken by a free from another thread */
  s_block = blocks[1];
  t0 = rtosal_cmsis_time_ms();
  later_in_thread(0, 20U, pool_free_later);
  CHECK(rtosal_cmsis_pool_alloc(s_pool, RTOSAL_WAIT_FOREVER) == blocks[1]);
  CHECK(since(t0) >= 20U);
  /* from an interrupt: alloc (empty: NULL) and free */
  s_block = blocks[2];
  s_isr_block = blocks[3];
  s_isr_free_ok = false;
  later_in_isr(10U, pool_in_isr);
  k_msleep(30);
  CHECK(s_isr_block == NULL);
  CHECK(s_isr_free_ok);
  CHECK(rtosal_cmsis_pool_available(s_pool) == 1U);
  CHECK(rtosal_cmsis_pool_alloc(s_pool, RTOSAL_NO_WAIT) == blocks[2]);
  for (i = 0U; i < POOL_COUNT; i++)
  {
    CHECK(rtosal_cmsis_pool_free(s_pool, blocks[i]));
  }
  CHECK(rtosal_cmsis_pool_available(s_pool) == POOL_COUNT);
  CHECK(rtosal_cmsis_pool_delete_static(s_pool));
  CHECK(!rtosal_cmsis_pool_delete_static(s_pool));
  CHECK(rtosal_cmsis_pool_available(s_pool) == 0U);
  CHECK(rtosal_cmsis_pool_alloc(s_pool, RTOSAL_NO_WAIT) == NULL);

  /* heap */
  s_pool = rtosal_cmsis_pool_create_heap(POOL_BLOCK, POOL_COUNT);
  CHECK(s_pool != NULL);
  CHECK(rtosal_cmsis_pool_available(s_pool) == POOL_COUNT);
  lo = (const char *)s_pool->base;
  hi = lo + (RTOSAL_CMSIS_POOL_BLOCK_SIZE(POOL_BLOCK) * POOL_COUNT);
  CHECK(((uintptr_t)lo % RTOSAL_CMSIS_POOL_ALIGN) == 0U);
  pool_fill(s_pool, blocks, lo, hi);
  CHECK(!rtosal_cmsis_pool_free(s_pool, (char *)s_pool_buf));
  CHECK(!rtosal_cmsis_pool_free(s_pool, (char *)blocks[1] + 4));
  for (i = 0U; i < POOL_COUNT; i++)
  {
    CHECK(rtosal_cmsis_pool_free(s_pool, blocks[i]));
  }
  CHECK(rtosal_cmsis_pool_available(s_pool) == POOL_COUNT);
  CHECK(rtosal_cmsis_pool_delete_heap(s_pool));
  CHECK(!rtosal_cmsis_pool_delete_heap(NULL));
  CHECK(rtosal_cmsis_pool_available(NULL) == 0U);
  CHECK(rtosal_cmsis_pool_alloc(NULL, RTOSAL_NO_WAIT) == NULL);
}
#endif

/* ---- Thread flags ---- */

#if RTOSAL_CMSIS_HAS_THREAD_FLAGS
static rtosal_cmsis_thread_t *volatile s_tf_me;

static void tf_set_in_isr(void)
{
  s_isr_ok = rtosal_cmsis_thread_flags_set_from_isr(s_tf_me, 0x100U);
}
static void tf_set_200(void) { (void)rtosal_cmsis_thread_flags_set(s_tf_me, 0x200U); }
static void tf_set_400(void) { (void)rtosal_cmsis_thread_flags_set(s_tf_me, 0x400U); }
static void tf_set_1000(void) { (void)rtosal_cmsis_thread_flags_set(s_tf_me, 0x1000U); }

static void flags_tester(void *arg)
{
  rtosal_cmsis_thread_t *me = rtosal_cmsis_thread_self();
  uint32_t got = 0U;
  uint32_t t0;

  (void)arg;
  s_tf_me = me;
  CHECK(me != NULL);
  CHECK(rtosal_cmsis_thread_flags_get() == 0U);
  CHECK(rtosal_cmsis_thread_flags_set(me, 0x6U));
  CHECK(rtosal_cmsis_thread_flags_get() == 0x6U);
  /* a wait without clearing, then a second one for the same bits: true at once */
  CHECK(rtosal_cmsis_thread_flags_wait(0x2U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got) &&
        (got == 0x2U));
  t0 = rtosal_cmsis_time_ms();
  CHECK(rtosal_cmsis_thread_flags_wait(0x2U, RTOSAL_FLAGS_ANY, 1000U, &got) && (got == 0x2U));
  CHECK(since(t0) == 0U);
  /* an ALL | CLEAR poll with half the bits set leaves them set */
  got = 99U;
  CHECK(!rtosal_cmsis_thread_flags_wait(0x3U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                        RTOSAL_NO_WAIT, &got) && (got == 0U));
  CHECK(rtosal_cmsis_thread_flags_get() == 0x6U);
  /* clearing takes the bits waited for, nothing else */
  CHECK(rtosal_cmsis_thread_flags_set(me, 0x8U));
  CHECK(rtosal_cmsis_thread_flags_wait(0x6U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                       RTOSAL_NO_WAIT, &got) && (got == 0x6U));
  CHECK(rtosal_cmsis_thread_flags_get() == 0x8U);
  CHECK(rtosal_cmsis_thread_flags_set(me, 0x10U));
  CHECK(rtosal_cmsis_thread_flags_wait(0x30U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                       RTOSAL_NO_WAIT, &got) && (got == 0x10U));
  CHECK(rtosal_cmsis_thread_flags_get() == 0x8U);
  CHECK(rtosal_cmsis_thread_flags_clear(0x8U));
  CHECK(rtosal_cmsis_thread_flags_get() == 0U);
  /* bad arguments; the wake's flag is not a thread flag */
  CHECK(!rtosal_cmsis_thread_flags_set(me, 0U));
  CHECK(!rtosal_cmsis_thread_flags_set(me, RTOSAL_CMSIS_WAKE_FLAG));
  CHECK(!rtosal_cmsis_thread_flags_set(me, 0x80000000U));
  CHECK(!rtosal_cmsis_thread_flags_set(NULL, 0x2U));
  CHECK(!rtosal_cmsis_thread_flags_set_from_isr(NULL, 0x2U));
  CHECK(!rtosal_cmsis_thread_flags_set_from_isr(me, RTOSAL_CMSIS_WAKE_FLAG));
  CHECK(!rtosal_cmsis_thread_flags_clear(0U));
  CHECK(!rtosal_cmsis_thread_flags_clear(RTOSAL_CMSIS_WAKE_FLAG));
  CHECK(!rtosal_cmsis_thread_flags_wait(0U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(!rtosal_cmsis_thread_flags_wait(RTOSAL_CMSIS_WAKE_FLAG, RTOSAL_FLAGS_ANY,
                                        RTOSAL_NO_WAIT, &got));
  CHECK(!rtosal_cmsis_thread_flags_wait(0x2U, 4U, RTOSAL_NO_WAIT, &got));
  rtosal_cmsis_wake(rtosal_cmsis_wake_self());
  CHECK(rtosal_cmsis_thread_flags_get() == 0U);
  CHECK(rtosal_cmsis_wait(10U));
  /* a finite wait that times out */
  got = 99U;
  t0 = rtosal_cmsis_time_ms();
  CHECK(!rtosal_cmsis_thread_flags_wait(0x40U, RTOSAL_FLAGS_ANY, 50U, &got) && (got == 0U));
  CHECK((since(t0) >= 50U) && (since(t0) <= 70U));
  /* set from an interrupt ends a forever wait */
  s_isr_ok = false;
  t0 = rtosal_cmsis_time_ms();
  later_in_isr(30U, tf_set_in_isr);
  CHECK(rtosal_cmsis_thread_flags_wait(0x100U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                       RTOSAL_WAIT_FOREVER, &got) && (got == 0x100U));
  CHECK(s_isr_ok);
  CHECK(since(t0) >= 30U);
  CHECK(rtosal_cmsis_thread_flags_get() == 0U);
  /* set from another thread: all of two bits, set 20 ms apart */
  t0 = rtosal_cmsis_time_ms();
  later_in_thread(0, 20U, tf_set_200);
  later_in_thread(1, 40U, tf_set_400);
  CHECK(rtosal_cmsis_thread_flags_wait(0x600U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR, 1000U,
                                       &got) && (got == 0x600U));
  CHECK((since(t0) >= 40U) && (since(t0) < 100U));
  /* a finite ALL | CLEAR wait that gets only half: false, and that half stays */
  later_in_thread(0, 20U, tf_set_1000);
  CHECK(!rtosal_cmsis_thread_flags_wait(0x3000U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR, 60U,
                                        &got));
  CHECK(rtosal_cmsis_thread_flags_get() == 0x1000U);
  CHECK(rtosal_cmsis_thread_flags_clear(0x1000U));
}

static void test_thread_flags(void)
{
  uint32_t got = 99U;
  rtosal_cmsis_thread_t *t;

  /* main is no OpenRTOSAL thread */
  CHECK(rtosal_cmsis_thread_flags_get() == 0U);
  CHECK(!rtosal_cmsis_thread_flags_clear(0x2U));
  CHECK(!rtosal_cmsis_thread_flags_wait(0x2U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got) &&
        (got == 0U));
  t = make_thread(flags_tester);
  CHECK(t != NULL);
  CHECK(rtosal_cmsis_thread_join(t));
  CHECK(rtosal_cmsis_thread_delete_static(t));
}
#endif

/* ---- Zephyr's 32-bit timeouts (timeout32.conf: CONFIG_TIMEOUT_64BIT=n, 10 kHz ticks) ---- */

#if !defined(CONFIG_TIMEOUT_64BIT)
#define LONG_MS 0xFFFFFFF0U /* above INT32_MAX / 2 ticks at 10 kHz */
static osSemaphoreId_t s_sem;
static void give_later(void) { (void)rtosal_cmsis_semaphore_give(s_sem); }
static void set_1_later(void) { (void)rtosal_cmsis_event_flags_set(s_ef, 0x1U); }

#if RTOSAL_CMSIS_HAS_THREAD_FLAGS
static void tf_set_2(void) { (void)rtosal_cmsis_thread_flags_set(s_tf_me, 0x2U); }
static osThreadId_t s_wake_id;
static void wake_later(void) { rtosal_cmsis_wake(s_wake_id); }

static void long_tester(void *arg)
{
  uint32_t t0;
  int64_t k0;

  (void)arg;
  s_tf_me = rtosal_cmsis_thread_self();
  s_wake_id = rtosal_cmsis_wake_self();
  t0 = rtosal_cmsis_time_ms();
  later_in_thread(0, 30U, tf_set_2);
  CHECK(rtosal_cmsis_thread_flags_wait(0x2U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR, LONG_MS,
                                       NULL));
  CHECK(since(t0) >= 30U);
  t0 = rtosal_cmsis_time_ms();
  later_in_thread(0, 30U, wake_later);
  CHECK(rtosal_cmsis_wait(LONG_MS));
  CHECK(since(t0) >= 30U);
  /* the layer floors a thread-flag wait to whole ms: even 0 still sleeps */
  k0 = k_uptime_ticks();
  CHECK(!rtosal_cmsis_wait(0U));
  CHECK(k_uptime_ticks() - k0 >= 1);
}
#endif

static void test_timeout32(void)
{
  static struct cmsis_rtos_semaphore_cb sem_cb;
  const uint64_t max_ticks = (uint64_t)INT32_MAX / 2U;
  const uint32_t bad_ms = (uint32_t)((max_ticks * 1000U) / CONFIG_SYS_CLOCK_TICKS_PER_SEC) + 1U;
  uint32_t t0;

  CHECK(CONFIG_SYS_CLOCK_TICKS_PER_SEC == 10000);
  CHECK(((uint64_t)LONG_MS * CONFIG_SYS_CLOCK_TICKS_PER_SEC / 1000U) > max_ticks);
  /* long waits still wait (uncapped, they would end at the next tick) */
  s_ef = rtosal_cmsis_event_flags_create_static(&s_event_cb, sizeof(s_event_cb));
  CHECK(s_ef != NULL);
  t0 = rtosal_cmsis_time_ms();
  later_in_thread(0, 50U, set_1_later);
  CHECK(rtosal_cmsis_event_flags_wait(s_ef, 0x1U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                      LONG_MS, NULL));
  CHECK(since(t0) >= 50U);
  CHECK(rtosal_cmsis_event_flags_delete_static(s_ef));
  s_sem = rtosal_cmsis_semaphore_create_static(&sem_cb, sizeof(sem_cb), 1U, 0U);
  CHECK(s_sem != NULL);
  t0 = rtosal_cmsis_time_ms();
  later_in_thread(0, 30U, give_later);
  CHECK(rtosal_cmsis_semaphore_take(s_sem, LONG_MS));
  CHECK(since(t0) >= 30U);
  CHECK(rtosal_cmsis_semaphore_delete_static(s_sem));
#if RTOSAL_CMSIS_HAS_POOL
  {
    void *block;

    s_pool = rtosal_cmsis_pool_create_heap(8U, 1U);
    CHECK(s_pool != NULL);
    s_block = rtosal_cmsis_pool_alloc(s_pool, RTOSAL_NO_WAIT);
    CHECK(s_block != NULL);
    t0 = rtosal_cmsis_time_ms();
    later_in_thread(0, 30U, pool_free_later);
    block = rtosal_cmsis_pool_alloc(s_pool, LONG_MS);
    CHECK(block == s_block);
    CHECK(since(t0) >= 30U);
    CHECK(rtosal_cmsis_pool_free(s_pool, block));
    CHECK(rtosal_cmsis_pool_delete_heap(s_pool));
  }
#endif
#if RTOSAL_CMSIS_HAS_THREAD_FLAGS
  {
    rtosal_cmsis_thread_t *t = make_thread(long_tester);

    CHECK(t != NULL);
    CHECK(rtosal_cmsis_thread_join(t));
    CHECK(rtosal_cmsis_thread_delete_static(t));
  }
#endif
#if RTOSAL_CMSIS_HAS_TIMER
  /* timer periods above INT32_MAX / 2 ticks are refused */
  {
    rtosal_cmsis_timer_t *h = rtosal_cmsis_timer_create_heap(on_timer, NULL, bad_ms, false);

    CHECK(h == NULL);
    h = rtosal_cmsis_timer_create_heap(on_timer, NULL, bad_ms - 1U, false);
    CHECK(h != NULL);
    CHECK(!rtosal_cmsis_timer_set_period(h, bad_ms));
    CHECK(rtosal_cmsis_timer_set_period(h, bad_ms - 1U));
    CHECK(rtosal_cmsis_timer_delete_heap(h));
  }
#endif
  (void)bad_ms;
}
#endif

/* ---- Threads nobody joins, calloc and free, sleep, the kernel's state ---- */

static atomic_t s_detached_runs;
static atomic_t s_detached_bad;
static struct k_sem s_detached_done;

/* Returns: on Zephyr's layer that ends the thread. */
static void detached_entry(void *arg)
{
  bool ok = (arg == (void *)&s_detached_runs);

#if RTOSAL_CMSIS_HAS_THREAD
  ok = ok && (rtosal_cmsis_thread_self() == NULL);
#endif
  if (!ok)
  {
    (void)atomic_inc(&s_detached_bad);
  }
  (void)atomic_inc(&s_detached_runs);
  k_sem_give(&s_detached_done);
}

static void test_detached_calloc_sleep(void)
{
  uint32_t t0;
  uint32_t took;
  int i;

  printk("Threads nobody joins, calloc and free, sleep, the kernel's state\n");
  k_sem_init(&s_detached_done, 0U, 4U);
  /* Two only: the layer's dynamic stacks and control blocks never come back (prj.conf). */
  for (i = 0; i < 2; i++)
  {
    CHECK(rtosal_cmsis_thread_create_detached(0U, detached_entry, (void *)&s_detached_runs,
                                              osPriorityNormal, "detached"));
    CHECK(k_sem_take(&s_detached_done, K_MSEC(5000)) == 0);
  }
  CHECK(atomic_get(&s_detached_runs) == 2);
  CHECK(atomic_get(&s_detached_bad) == 0);
  CHECK(!rtosal_cmsis_thread_create_detached(0U, NULL, NULL, osPriorityNormal, "z"));
  CHECK(!rtosal_cmsis_thread_create_detached(0U, detached_entry, NULL, osPriorityIdle, "z"));
  CHECK(!rtosal_cmsis_thread_create_detached(0U, detached_entry, NULL, osPriorityISR, "z"));
  CHECK(!rtosal_cmsis_thread_create_detached(
      (uint32_t)CONFIG_CMSIS_V2_THREAD_DYNAMIC_STACK_SIZE + 1U, detached_entry, NULL,
      osPriorityNormal, "z"));

#if RTOSAL_CMSIS_HAS_CALLOC
  {
    uint8_t *p;
    uint32_t round;
    uint32_t j;
    bool zero;

    for (round = 0U; round < 3U; round++)
    {
      p = (uint8_t *)rtosal_cmsis_calloc(10U + round, 30U);
      CHECK(p != NULL);
      if (p != NULL)
      {
        CHECK(((uintptr_t)p & 7U) == 0U);
        zero = true;
        for (j = 0U; j < ((10U + round) * 30U); j++)
        {
          zero = zero && (p[j] == 0U);
        }
        CHECK(zero);
        (void)memset(p, 0xA5, (10U + round) * 30U);
        rtosal_cmsis_free(p);
      }
    }
    CHECK(rtosal_cmsis_calloc(0U, 8U) == NULL);
    CHECK(rtosal_cmsis_calloc(8U, 0U) == NULL);
    CHECK(rtosal_cmsis_calloc(0x10000U, 0x10000U) == NULL);
    rtosal_cmsis_free(NULL);
  }
#endif

  t0 = rtosal_cmsis_time_ms();
  rtosal_cmsis_sleep_ms(0U);
  CHECK(since(t0) < 2U);
  t0 = rtosal_cmsis_time_ms();
  rtosal_cmsis_sleep_ms(50U);
  took = since(t0);
  CHECK(took >= 50U);
  CHECK(took < 1000U);
  printk("  sleep_ms(50) took %u ms\n", took);

  CHECK(rtosal_cmsis_scheduler_running());
  CHECK(rtosal_cmsis_scheduler_init());
  CHECK(!rtosal_cmsis_scheduler_start());
}

int main(void)
{
  printk("OpenRTOSAL Zephyr CMSIS-RTOS2 test (%s)\n", RTOSAL_VERSION);

  k_work_init_delayable(&s_work[0], work0);
  k_work_init_delayable(&s_work[1], work1);
  k_timer_init(&s_isr_timer, isr_expiry, NULL);
  if (s_link_only)
  {
    link_every_function();
  }

  test_queue_sizes();
  test_time();
  test_event_flags();
#if RTOSAL_CMSIS_HAS_TIMER
  test_timers();
#endif
#if RTOSAL_CMSIS_HAS_POOL
  test_pools();
#endif
#if RTOSAL_CMSIS_HAS_THREAD_FLAGS
  test_thread_flags();
#endif
#if !defined(CONFIG_TIMEOUT_64BIT)
  test_timeout32();
#endif
  test_detached_calloc_sleep();

  printk("OPENRTOSAL ZEPHYR CMSIS: %d checks, %d failures\n", s_checks, s_failures);
  return 0;
}
