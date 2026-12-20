/* OpenRTOSAL's Zephyr adapter with real Zephyr threads on native_sim (simulated time):
 * R01 the lock excludes (four threads add under it: the total is exact, every call true), on
 * a mutex in our memory and, with a heap, again on one from it; R02 a wake before the wait;
 * R03 no wake: false after its time; R04 a wait of 0 blocks for a tick; R05 wakes don't pile
 * up; R06 a wake from another thread; R07 NULL handles; R08 the creation helpers.
 * Queues, static and (with a heap) heap: R09 FIFO, peek, count, reset, full and empty with
 * each timeout kind, NULL handles and items, zero and too-large sizes, a delete refused while
 * a thread waits; R10 a receive woken by another thread's send, and four producers to one
 * consumer with an exact sum; R11 the queue wake (posts, drops when full, NULL does nothing);
 * R12 from an interrupt (a k_timer expiry, k_is_in_isr() checked there): send_from_isr, the
 * queue wake, and the semaphore give to a waiting taker, to the limit, and at the limit
 * (false). Threads, static and (with the dynamic-thread options) heap: R13 the entry and its
 * argument, join twice, self, the name, the storage reused; R14 a higher-priority thread runs
 * inside create and finds itself, two joiners at once; R15 set_priority, suspend and resume;
 * R16 delete of a running thread, delete and join from inside, NULL handles, stack 0 and bad
 * priorities, self NULL in main and in a thread made by k_thread_create. Part 4: R17 the timed
 * lock (held elsewhere: no wait, 200 ms, forever; non-owner unlock false; the owner's second
 * lock true, unlocked twice); R18 the recursive mutex (static and heap, every recursive name,
 * recursive_lock as an rtosal_lock_fn_t); R19 semaphores (binary and counting, static and
 * heap, each timeout kind, a taker woken by a give, a higher-priority taker run before give
 * returns, invalid sizes, NULL). The mutex and the wake object are made by the helpers. Built
 * without a heap (heap_off.conf, no_mem_pool.conf) the heap parts drop out with the helpers;
 * without custom data (no_custom_data.conf) the self checks drop out with self(). */
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include "rtosal_zephyr.h"

#define THREADS 4
#define ADDS 20000
#define QLEN 4U
#define PRODUCED 200U
#define STACK_BYTES 4096

static rtosal_zephyr_mutex_t s_mutex_storage;
static rtosal_zephyr_wake_t s_wake_storage;
static rtosal_zephyr_mutex_t *s_mutex; /* R01's lock */
static rtosal_zephyr_wake_t *s_wake;

static const rtosal_lock_fn_t s_lock_fn = rtosal_zephyr_lock; /* the hook types, no cast */
static const rtosal_wake_fn_t s_wake_fn = rtosal_zephyr_wake;
static const rtosal_lock_fn_t s_rlock_fn = rtosal_zephyr_recursive_lock;
static const rtosal_wake_fn_t s_qwake_fn = rtosal_zephyr_queue_wake;

static int s_checks, s_failures;
static long s_counter;
static int s_lock_false;

static void check(bool ok, const char *what, int line)
{
  s_checks++;
  if (!ok) { s_failures++; printk("  FAIL line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

static void run_adders(void);

static void adder(void *a, void *b, void *c)
{
  (void)a; (void)b; (void)c;
  for (int i = 0; i < ADDS; i++) {
    if (s_lock_fn(s_mutex, true)) {
      s_counter++;
      if ((i % 1000) == 0) { k_yield(); } /* let the others contend while it is held */
      if (!s_lock_fn(s_mutex, false)) { s_lock_false++; }
    }
  }
}

static void late_waker(void *a, void *b, void *c)
{
  (void)a; (void)b; (void)c;
  k_msleep(50);
  s_wake_fn(s_wake);
}

K_THREAD_STACK_ARRAY_DEFINE(s_stacks, THREADS, STACK_BYTES);
static struct k_thread s_threads[THREADS];

/* Starts helper thread i (made with k_thread_create directly) at priority prio. */
static void start_helper(int i, k_thread_entry_t fn, int prio)
{
  k_thread_create(&s_threads[i], s_stacks[i], K_THREAD_STACK_SIZEOF(s_stacks[i]), fn, NULL,
                  NULL, NULL, prio, 0, K_NO_WAIT);
}

static void join_helper(int i)
{
  (void)k_thread_join(&s_threads[i], K_FOREVER);
}

/* R01: four threads add under s_mutex; the total is exact and every call true. */
static void run_adders(void)
{
  s_counter = 0;
  s_lock_false = 0;
  for (int i = 0; i < THREADS; i++) { start_helper(i, adder, 5); }
  for (int i = 0; i < THREADS; i++) { join_helper(i); }
  CHECK(s_counter == (long)THREADS * ADDS);
  CHECK(s_lock_false == 0);
}

/* ---- Queues (R09-R12) ---- */

static rtosal_zephyr_queue_t *s_q;          /* the queue the helpers below use */
static volatile bool s_waiter_got;
static volatile uint32_t s_waiter_item;
static volatile uint32_t s_prod_fail[THREADS];

static void queue_waiter(void *a, void *b, void *c)
{
  uint32_t item = 0U;

  (void)a; (void)b; (void)c;
  s_waiter_got = rtosal_zephyr_queue_receive(s_q, &item, RTOSAL_WAIT_FOREVER);
  s_waiter_item = item;
}

static void late_sender(void *a, void *b, void *c)
{
  const uint32_t item = 42U;

  (void)a; (void)b; (void)c;
  k_msleep(50);
  (void)rtosal_zephyr_queue_send(s_q, &item, RTOSAL_WAIT_FOREVER);
}

static void producer(void *a, void *b, void *c)
{
  int me = -1;

  (void)a; (void)b; (void)c;
  for (int i = 0; i < THREADS; i++) {
    if (k_current_get() == &s_threads[i]) { me = i; }
  }
  for (uint32_t k = 1U; k <= PRODUCED; k++) {
    uint32_t item = ((uint32_t)me * 1000U) + k;

    if (!rtosal_zephyr_queue_send(s_q, &item, RTOSAL_WAIT_FOREVER)) { s_prod_fail[me]++; }
  }
}

/* R09-R11 on q (empty, QLEN items of uint32_t), then its delete (refused while a thread
 * waits, then done). */
static void queue_checks(rtosal_zephyr_queue_t *q, bool (*del)(rtosal_zephyr_queue_t *),
                         const char *kind)
{
  uint32_t v, out = 0U;
  int64_t t0, elapsed;
  uint64_t sum = 0U, expected = 0U;
  rtosal_zephyr_queue_wake_t qw;

  s_q = q;
  CHECK(q != NULL);
  CHECK(rtosal_zephyr_queue_count(q) == 0U);

  /* R09: FIFO, full, peek, empty, reset */
  for (v = 1U; v <= QLEN; v++) { CHECK(rtosal_zephyr_queue_send(q, &v, RTOSAL_NO_WAIT)); }
  CHECK(rtosal_zephyr_queue_count(q) == QLEN);
  v = 99U;
  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_queue_send(q, &v, RTOSAL_NO_WAIT));
  CHECK((k_uptime_get() - t0) < 10);
  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_queue_send(q, &v, 200U));
  elapsed = k_uptime_get() - t0;
  CHECK((elapsed >= 200) && (elapsed < 1200));
  CHECK(!rtosal_zephyr_queue_send_from_isr(q, &v)); /* full, from a thread too */
  CHECK(rtosal_zephyr_queue_peek(q, &out) && (out == 1U));
  CHECK(rtosal_zephyr_queue_count(q) == QLEN);
  for (v = 1U; v <= QLEN; v++) {
    out = 0U;
    CHECK(rtosal_zephyr_queue_receive(q, &out, RTOSAL_NO_WAIT) && (out == v));
  }
  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_queue_receive(q, &out, RTOSAL_NO_WAIT));
  CHECK((k_uptime_get() - t0) < 10);
  CHECK(!rtosal_zephyr_queue_peek(q, &out));
  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_queue_receive(q, &out, 200U));
  elapsed = k_uptime_get() - t0;
  CHECK((elapsed >= 200) && (elapsed < 1200));
  v = 5U;
  CHECK(rtosal_zephyr_queue_send_from_isr(q, &v)); /* never waits: fine in a thread */
  CHECK(rtosal_zephyr_queue_send(q, &v, 100U));
  CHECK(rtosal_zephyr_queue_count(q) == 2U);
  CHECK(rtosal_zephyr_queue_reset(q));
  CHECK(rtosal_zephyr_queue_count(q) == 0U);
  CHECK(!rtosal_zephyr_queue_receive(q, &out, RTOSAL_NO_WAIT));
  /* NULL items and handles */
  CHECK(!rtosal_zephyr_queue_send(q, NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_zephyr_queue_send_from_isr(q, NULL));
  CHECK(!rtosal_zephyr_queue_receive(q, NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_zephyr_queue_peek(q, NULL));
  CHECK(rtosal_zephyr_queue_count(q) == 0U);
  CHECK(!rtosal_zephyr_queue_send(NULL, &v, RTOSAL_NO_WAIT));
  CHECK(!rtosal_zephyr_queue_send_from_isr(NULL, &v));
  CHECK(!rtosal_zephyr_queue_receive(NULL, &out, RTOSAL_NO_WAIT));
  CHECK(!rtosal_zephyr_queue_peek(NULL, &out));
  CHECK(rtosal_zephyr_queue_count(NULL) == 0U);
  CHECK(!rtosal_zephyr_queue_reset(NULL));
  printk("R09 done (%s)\n", kind);

  /* R10: a receive woken by another thread's send; four producers, one consumer */
  start_helper(0, late_sender, 5);
  t0 = k_uptime_get();
  out = 0U;
  CHECK(rtosal_zephyr_queue_receive(q, &out, RTOSAL_WAIT_FOREVER) && (out == 42U));
  elapsed = k_uptime_get() - t0;
  CHECK((elapsed >= 50) && (elapsed < 1000));
  join_helper(0);
  for (int i = 0; i < THREADS; i++) {
    s_prod_fail[i] = 0U;
    for (uint32_t k = 1U; k <= PRODUCED; k++) { expected += ((uint32_t)i * 1000U) + k; }
  }
  for (int i = 0; i < THREADS; i++) { start_helper(i, producer, 5); }
  for (uint32_t n = 0U; n < (THREADS * PRODUCED); n++) {
    if (rtosal_zephyr_queue_receive(q, &out, RTOSAL_WAIT_FOREVER)) { sum += out; }
  }
  for (int i = 0; i < THREADS; i++) { join_helper(i); }
  for (int i = 0; i < THREADS; i++) { CHECK(s_prod_fail[i] == 0U); }
  CHECK(sum == expected);
  CHECK(rtosal_zephyr_queue_count(q) == 0U);
  printk("R10 %llu summed (%s)\n", (unsigned long long)sum, kind);

  /* R11: the queue wake, through the hook type */
  v = 7U;
  qw.queue = q;
  qw.item = &v;
  s_qwake_fn(&qw);
  CHECK(rtosal_zephyr_queue_count(q) == 1U);
  out = 0U;
  CHECK(rtosal_zephyr_queue_receive(q, &out, RTOSAL_NO_WAIT) && (out == 7U));
  for (uint32_t n = 0U; n < (QLEN + 2U); n++) { s_qwake_fn(&qw); } /* piles up, then drops */
  CHECK(rtosal_zephyr_queue_count(q) == QLEN);
  CHECK(rtosal_zephyr_queue_reset(q));
  s_qwake_fn(NULL);
  qw.queue = NULL;
  s_qwake_fn(&qw);
  qw.queue = q;
  qw.item = NULL;
  s_qwake_fn(&qw);
  CHECK(rtosal_zephyr_queue_count(q) == 0U);
  printk("R11 done (%s)\n", kind);

  /* The delete: refused while a thread waits on the queue (k_msgq_cleanup(), which needs the
   * kernel memory pool), then done */
  s_waiter_got = false;
  start_helper(0, queue_waiter, 5);
  k_msleep(20); /* the waiter blocks in receive */
#if defined(CONFIG_KERNEL_MEM_POOL)
  CHECK(!del(q));
#endif
  v = 11U;
  CHECK(rtosal_zephyr_queue_send(q, &v, RTOSAL_NO_WAIT));
  join_helper(0);
  CHECK(s_waiter_got && (s_waiter_item == 11U));
  CHECK(del(q));
  CHECK(!del(NULL));
}

/* R12: the timer's expiry function runs in an interrupt. */
static volatile int s_isr_phase;
static volatile bool s_isr_in_isr, s_isr_sent, s_isr_give1, s_isr_give2, s_isr_give3;
static rtosal_zephyr_queue_wake_t s_isr_qw;
static rtosal_zephyr_semaphore_t *s_isr_sem;
static const uint32_t s_isr_item = 0xA5A5U;
static const uint32_t s_isr_wake_item = 0x5A5AU;

static void timer_expiry(struct k_timer *timer)
{
  (void)timer;
  s_isr_in_isr = k_is_in_isr();
  if (s_isr_phase == 1) {
    s_isr_sent = rtosal_zephyr_queue_send_from_isr(s_q, &s_isr_item);
    rtosal_zephyr_queue_wake(&s_isr_qw);
  } else {
    s_isr_give1 = rtosal_zephyr_semaphore_give_from_isr(s_isr_sem); /* to the waiting taker */
    s_isr_give2 = rtosal_zephyr_semaphore_give(s_isr_sem);          /* count 0 -> 1 */
    s_isr_give3 = rtosal_zephyr_semaphore_give_from_isr(s_isr_sem); /* at the limit: false */
  }
}

K_TIMER_DEFINE(s_timer, timer_expiry, NULL);

static void isr_checks(void)
{
  static rtosal_zephyr_queue_t q_storage;
  static char q_buf[sizeof(uint32_t) * QLEN];
  static rtosal_zephyr_semaphore_t sem_storage;
  uint32_t out = 0U;

  s_q = rtosal_zephyr_queue_create_static(&q_storage, q_buf, sizeof(uint32_t), QLEN);
  s_isr_sem = rtosal_zephyr_semaphore_create_static(&sem_storage, 1U, 0U);
  CHECK((s_q != NULL) && (s_isr_sem != NULL));
  s_isr_qw.queue = s_q;
  s_isr_qw.item = &s_isr_wake_item;

  s_isr_phase = 1;
  s_isr_in_isr = false;
  k_timer_start(&s_timer, K_MSEC(20), K_NO_WAIT);
  CHECK(rtosal_zephyr_queue_receive(s_q, &out, RTOSAL_WAIT_FOREVER) && (out == s_isr_item));
  CHECK(rtosal_zephyr_queue_receive(s_q, &out, RTOSAL_NO_WAIT) && (out == s_isr_wake_item));
  CHECK(s_isr_in_isr && s_isr_sent);

  s_isr_phase = 2;
  s_isr_in_isr = false;
  k_timer_start(&s_timer, K_MSEC(20), K_NO_WAIT);
  CHECK(rtosal_zephyr_semaphore_take(s_isr_sem, RTOSAL_WAIT_FOREVER));
  CHECK(s_isr_in_isr && s_isr_give1 && s_isr_give2 && !s_isr_give3);
  CHECK(rtosal_zephyr_semaphore_count(s_isr_sem) == 1U);
  CHECK(rtosal_zephyr_queue_delete_static(s_q) && rtosal_zephyr_semaphore_delete_static(s_isr_sem));
  printk("R12 done (in an interrupt: %d)\n", (int)s_isr_in_isr);
}

/* ---- Threads (R13-R16) ---- */

K_THREAD_STACK_DEFINE(s_rt_stack, STACK_BYTES);
static rtosal_zephyr_thread_t s_rt_storage;
static int s_token;
static void *volatile s_entry_arg;
static volatile bool s_entry_done;
static rtosal_zephyr_thread_t *volatile s_entry_self;
static rtosal_zephyr_semaphore_t s_block_storage;
static rtosal_zephyr_semaphore_t *s_block; /* threads that must block take this */

static rtosal_zephyr_thread_t *self_or_null(void)
{
#if RTOSAL_ZEPHYR_HAS_THREAD_SELF
  return rtosal_zephyr_thread_self();
#else
  return NULL;
#endif
}

static void entry_simple(void *arg)
{
  s_entry_arg = arg;
  s_entry_self = self_or_null();
  k_msleep(20); /* so join really waits */
  s_entry_done = true;
}

/* R13 on one thread: the entry ran with its argument, join twice, self. */
static void simple_thread_checks(rtosal_zephyr_thread_t *t, const char *name)
{
  CHECK(t != NULL);
#if defined(CONFIG_THREAD_NAME)
  CHECK((t != NULL) && (strcmp(k_thread_name_get(&t->thread), name) == 0));
#else
  (void)name;
#endif
  CHECK(rtosal_zephyr_thread_join(t));
  CHECK(s_entry_done);
  CHECK(rtosal_zephyr_thread_join(t)); /* again */
  CHECK(s_entry_arg == (void *)&s_token);
#if RTOSAL_ZEPHYR_HAS_THREAD_SELF
  CHECK(s_entry_self == t);
#endif
}

static void reset_entry(void)
{
  s_entry_arg = NULL;
  s_entry_done = false;
  s_entry_self = NULL;
}

static volatile bool s_urgent_ran;
static rtosal_zephyr_thread_t *volatile s_urgent_self;

static void entry_urgent(void *arg)
{
  (void)arg;
  s_urgent_self = self_or_null();
  s_urgent_ran = true;
}

static volatile bool s_blocked_took, s_blocked_after;

static void entry_blocked(void *arg)
{
  (void)arg;
  s_blocked_took = rtosal_zephyr_semaphore_take(s_block, RTOSAL_WAIT_FOREVER);
  s_blocked_after = true;
}

static rtosal_zephyr_thread_t *volatile s_join_target;
static volatile bool s_join_result[2];

static void joiner(void *a, void *b, void *c)
{
  (void)b; (void)c;
  (void)a;
  s_join_result[(k_current_get() == &s_threads[0]) ? 0 : 1] =
      rtosal_zephyr_thread_join(s_join_target);
}

static volatile uint32_t s_ticks_counted;
static volatile bool s_stop;

static void entry_counter(void *arg)
{
  (void)arg;
  while (!s_stop) {
    s_ticks_counted++;
    k_msleep(10);
  }
}

static volatile bool s_inside_delete, s_inside_join, s_inside_ran;

static void entry_inside(void *arg)
{
  rtosal_zephyr_thread_t *me = (rtosal_zephyr_thread_t *)arg;

  s_inside_delete = rtosal_zephyr_thread_delete_static(me);
  s_inside_join = rtosal_zephyr_thread_join(me);
  s_inside_ran = true;
}

static volatile bool s_plain_ran;
static rtosal_zephyr_thread_t *volatile s_plain_self;

static void plain_thread(void *a, void *b, void *c)
{
  (void)a; (void)b; (void)c;
  s_plain_self = self_or_null();
  s_plain_ran = true;
}

static void thread_checks(void)
{
  rtosal_zephyr_thread_t *t;
  const uint32_t rt_bytes = (uint32_t)K_THREAD_STACK_SIZEOF(s_rt_stack);
  uint32_t snapshot;

  s_block = rtosal_zephyr_semaphore_create_static(&s_block_storage, 1U, 0U);
  CHECK(s_block != NULL);

  /* R13: static, then the same storage and stack again; heap */
  for (int round = 0; round < 2; round++) {
    reset_entry();
    t = rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, entry_simple,
                                           &s_token, 5, "rtosal_static");
    CHECK(t == &s_rt_storage);
    simple_thread_checks(t, "rtosal_static");
    CHECK(rtosal_zephyr_thread_delete_static(t));
  }
#if RTOSAL_ZEPHYR_HAS_THREAD_SELF
  CHECK(rtosal_zephyr_thread_self() == NULL); /* main() isn't OpenRTOSAL's */
#endif
#if RTOSAL_ZEPHYR_HAS_THREAD_HEAP
  reset_entry();
  t = rtosal_zephyr_thread_create_heap(STACK_BYTES, entry_simple, &s_token, 5, "rtosal_heap");
  CHECK((t != NULL) && (((uintptr_t)t % __alignof__(rtosal_zephyr_thread_t)) == 0U));
  simple_thread_checks(t, "rtosal_heap");
  CHECK(rtosal_zephyr_thread_delete_heap(t));
  CHECK(rtosal_zephyr_thread_create_heap(0x00F00000U, entry_simple, NULL, 5, NULL) == NULL);
  printk("R13 done (static and heap)\n");
#else
  printk("R13 done (static; no heap thread in this build)\n");
#endif

  /* R14: a more urgent thread runs inside create and finds itself */
  s_urgent_ran = false;
  s_urgent_self = NULL;
  t = rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, entry_urgent,
                                         NULL, k_thread_priority_get(k_current_get()) - 1,
                                         NULL);
  CHECK(s_urgent_ran); /* already, when create returns */
#if RTOSAL_ZEPHYR_HAS_THREAD_SELF
  CHECK((t != NULL) && (s_urgent_self == t));
#endif
  CHECK(rtosal_zephyr_thread_join(t) && rtosal_zephyr_thread_delete_static(t));
  /* two joiners at once */
  s_blocked_took = false;
  s_join_result[0] = false;
  s_join_result[1] = false;
  t = rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, entry_blocked,
                                         NULL, 5, NULL);
  s_join_target = t;
  start_helper(0, joiner, 5);
  start_helper(1, joiner, 5);
  k_msleep(20); /* both join while the thread blocks */
  CHECK(rtosal_zephyr_semaphore_give(s_block));
  join_helper(0);
  join_helper(1);
  CHECK(s_blocked_took && s_join_result[0] && s_join_result[1]);
  CHECK(rtosal_zephyr_thread_join(t) && rtosal_zephyr_thread_delete_static(t));
  printk("R14 done\n");

  /* R15: set_priority; suspend and resume */
  t = rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, entry_blocked,
                                         NULL, 5, NULL);
  CHECK(rtosal_zephyr_thread_set_priority(t, 7));
  CHECK(k_thread_priority_get(&t->thread) == 7);
  CHECK(!rtosal_zephyr_thread_set_priority(t, K_LOWEST_APPLICATION_THREAD_PRIO + 1));
  CHECK(!rtosal_zephyr_thread_set_priority(t, K_HIGHEST_APPLICATION_THREAD_PRIO - 1));
  CHECK(k_thread_priority_get(&t->thread) == 7);
  CHECK(rtosal_zephyr_semaphore_give(s_block));
  CHECK(rtosal_zephyr_thread_join(t) && rtosal_zephyr_thread_delete_static(t));
  s_stop = false;
  s_ticks_counted = 0U;
  t = rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, entry_counter,
                                         NULL, 5, NULL);
  k_msleep(55);
  CHECK(s_ticks_counted > 0U);
  CHECK(rtosal_zephyr_thread_suspend(t));
  snapshot = s_ticks_counted;
  k_msleep(100);
  CHECK(s_ticks_counted == snapshot);
  CHECK(rtosal_zephyr_thread_resume(t));
  k_msleep(100);
  CHECK(s_ticks_counted > snapshot);
  CHECK(rtosal_zephyr_thread_resume(t)); /* not suspended: nothing to do */
  s_stop = true;
  CHECK(rtosal_zephyr_thread_join(t) && rtosal_zephyr_thread_delete_static(t));
  printk("R15 done (%u counts)\n", (unsigned int)s_ticks_counted);

  /* R16: delete of a running thread stops it */
  s_blocked_after = false;
  t = rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, entry_blocked,
                                         NULL, 5, NULL);
  k_msleep(20);
  CHECK(rtosal_zephyr_thread_delete_static(t));
  CHECK(rtosal_zephyr_semaphore_give(s_block));
  k_msleep(20);
  CHECK(!s_blocked_after && (rtosal_zephyr_semaphore_count(s_block) == 1U));
  CHECK(rtosal_zephyr_semaphore_take(s_block, RTOSAL_NO_WAIT));
#if RTOSAL_ZEPHYR_HAS_THREAD_HEAP
  t = rtosal_zephyr_thread_create_heap(STACK_BYTES, entry_blocked, NULL, 5, NULL);
  k_msleep(20);
  CHECK((t != NULL) && rtosal_zephyr_thread_delete_heap(t));
  CHECK(rtosal_zephyr_semaphore_give(s_block));
  k_msleep(20);
  CHECK(!s_blocked_after && (rtosal_zephyr_semaphore_count(s_block) == 1U));
  CHECK(rtosal_zephyr_semaphore_take(s_block, RTOSAL_NO_WAIT));
#endif
  /* delete and join from inside the thread */
  s_inside_ran = false;
  s_inside_delete = true;
  s_inside_join = true;
  t = rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, entry_inside,
                                         &s_rt_storage, 5, NULL);
  CHECK(rtosal_zephyr_thread_join(t));
  CHECK(s_inside_ran && !s_inside_delete && !s_inside_join);
  CHECK(rtosal_zephyr_thread_delete_static(t));
  /* NULL handles, stack 0, NULL arguments, priorities out of range */
  CHECK(!rtosal_zephyr_thread_join(NULL));
  CHECK(!rtosal_zephyr_thread_delete_static(NULL));
  CHECK(!rtosal_zephyr_thread_set_priority(NULL, 5));
  CHECK(!rtosal_zephyr_thread_suspend(NULL));
  CHECK(!rtosal_zephyr_thread_resume(NULL));
  CHECK(rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, 0U, entry_simple, NULL,
                                           5, NULL) == NULL);
  CHECK(rtosal_zephyr_thread_create_static(NULL, s_rt_stack, rt_bytes, entry_simple, NULL, 5,
                                           NULL) == NULL);
  CHECK(rtosal_zephyr_thread_create_static(&s_rt_storage, NULL, rt_bytes, entry_simple, NULL,
                                           5, NULL) == NULL);
  CHECK(rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, NULL, NULL, 5,
                                           NULL) == NULL);
  CHECK(rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, entry_simple,
                                           NULL, K_LOWEST_APPLICATION_THREAD_PRIO + 1,
                                           NULL) == NULL);
  CHECK(rtosal_zephyr_thread_create_static(&s_rt_storage, s_rt_stack, rt_bytes, entry_simple,
                                           NULL, K_HIGHEST_APPLICATION_THREAD_PRIO - 1,
                                           NULL) == NULL);
#if RTOSAL_ZEPHYR_HAS_THREAD_HEAP
  CHECK(!rtosal_zephyr_thread_delete_heap(NULL));
  CHECK(rtosal_zephyr_thread_create_heap(0U, entry_simple, NULL, 5, NULL) == NULL);
  CHECK(rtosal_zephyr_thread_create_heap(STACK_BYTES, NULL, NULL, 5, NULL) == NULL);
  CHECK(rtosal_zephyr_thread_create_heap(STACK_BYTES, entry_simple, NULL,
                                         K_LOWEST_APPLICATION_THREAD_PRIO + 1, NULL) == NULL);
#endif
  /* self is NULL in a thread made by k_thread_create directly */
  s_plain_ran = false;
  s_plain_self = (rtosal_zephyr_thread_t *)&s_rt_storage; /* anything but NULL */
  start_helper(0, plain_thread, 5);
  join_helper(0);
  CHECK(s_plain_ran && (s_plain_self == NULL));
  CHECK(rtosal_zephyr_semaphore_delete_static(s_block));
  printk("R16 done\n");
}

/* ---- Part 4 (R17-R19) ---- */

static rtosal_zephyr_mutex_t *s_tm;
static rtosal_zephyr_semaphore_t *s_held, *s_release;
static volatile bool s_holder_locked, s_holder_unlocked;

static void holder(void *a, void *b, void *c)
{
  (void)a; (void)b; (void)c;
  s_holder_locked = rtosal_zephyr_mutex_lock(s_tm, RTOSAL_WAIT_FOREVER);
  (void)rtosal_zephyr_semaphore_give(s_held);
  (void)rtosal_zephyr_semaphore_take(s_release, RTOSAL_WAIT_FOREVER);
  k_msleep(50);
  s_holder_unlocked = rtosal_zephyr_mutex_unlock(s_tm);
}

static void timed_lock_checks(void)
{
  static rtosal_zephyr_mutex_t m_storage;
  static rtosal_zephyr_semaphore_t held_storage, release_storage;
  int64_t t0, elapsed;

  s_tm = rtosal_zephyr_mutex_create_static(&m_storage);
  s_held = rtosal_zephyr_semaphore_create_static(&held_storage, 1U, 0U);
  s_release = rtosal_zephyr_semaphore_create_static(&release_storage, 1U, 0U);
  CHECK((s_tm != NULL) && (s_held != NULL) && (s_release != NULL));
  s_holder_locked = false;
  s_holder_unlocked = false;
  start_helper(0, holder, 5);
  CHECK(rtosal_zephyr_semaphore_take(s_held, RTOSAL_WAIT_FOREVER));
  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_mutex_lock(s_tm, RTOSAL_NO_WAIT));
  CHECK((k_uptime_get() - t0) < 10);
  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_mutex_lock(s_tm, 200U));
  elapsed = k_uptime_get() - t0;
  CHECK((elapsed >= 200) && (elapsed < 1200));
  CHECK(!rtosal_zephyr_mutex_unlock(s_tm)); /* not the owner: -EPERM */
  CHECK(rtosal_zephyr_semaphore_give(s_release));
  t0 = k_uptime_get();
  CHECK(rtosal_zephyr_mutex_lock(s_tm, RTOSAL_WAIT_FOREVER));
  CHECK((k_uptime_get() - t0) >= 50);
  CHECK(rtosal_zephyr_mutex_unlock(s_tm));
  join_helper(0);
  CHECK(s_holder_locked && s_holder_unlocked);
  /* the owner locks again: true (a k_mutex is recursive), unlocked twice */
  CHECK(rtosal_zephyr_mutex_lock(s_tm, RTOSAL_NO_WAIT));
  CHECK(rtosal_zephyr_mutex_lock(s_tm, RTOSAL_NO_WAIT));
  CHECK(rtosal_zephyr_mutex_unlock(s_tm));
  CHECK(rtosal_zephyr_mutex_unlock(s_tm));
  CHECK(!rtosal_zephyr_mutex_unlock(s_tm)); /* nobody holds it: -EINVAL */
  CHECK(rtosal_zephyr_mutex_lock(s_tm, 100U) && s_lock_fn(s_tm, false));
  CHECK(!rtosal_zephyr_mutex_lock(NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_zephyr_mutex_lock(NULL, RTOSAL_WAIT_FOREVER));
  CHECK(!rtosal_zephyr_mutex_unlock(NULL));
  CHECK(rtosal_zephyr_mutex_delete_static(s_tm));
  CHECK(rtosal_zephyr_semaphore_delete_static(s_held));
  CHECK(rtosal_zephyr_semaphore_delete_static(s_release));
  printk("R17 done\n");
}

static rtosal_zephyr_recursive_mutex_t *s_rm;
static volatile bool s_try_result;

static void try_lock(void *a, void *b, void *c)
{
  (void)a; (void)b; (void)c;
  s_try_result = rtosal_zephyr_recursive_mutex_lock(s_rm, RTOSAL_NO_WAIT);
  if (s_try_result) { (void)rtosal_zephyr_recursive_mutex_unlock(s_rm); }
}

/* Another thread's RTOSAL_NO_WAIT lock of s_rm (joined before returning). */
static bool try_from_other_thread(void)
{
  s_try_result = false;
  start_helper(0, try_lock, 5);
  join_helper(0);
  return s_try_result;
}

static void recursive_checks(rtosal_zephyr_recursive_mutex_t *m)
{
  s_rm = m;
  CHECK(m != NULL);
  CHECK(s_rlock_fn(m, true));
  CHECK(rtosal_zephyr_recursive_mutex_lock(m, RTOSAL_NO_WAIT));
  CHECK(rtosal_zephyr_recursive_mutex_lock(m, 100U));
  CHECK(rtosal_zephyr_recursive_mutex_unlock(m));
  CHECK(!try_from_other_thread());
  CHECK(rtosal_zephyr_recursive_mutex_unlock(m));
  CHECK(!try_from_other_thread());
  CHECK(s_rlock_fn(m, false));
  CHECK(try_from_other_thread());
  CHECK(!rtosal_zephyr_recursive_mutex_unlock(m));
}

static volatile bool s_taker_done;
static rtosal_zephyr_semaphore_t *s_ts;

static void late_giver(void *a, void *b, void *c)
{
  (void)a; (void)b; (void)c;
  k_msleep(50);
  (void)rtosal_zephyr_semaphore_give(s_ts);
}

static void urgent_taker(void *a, void *b, void *c)
{
  (void)a; (void)b; (void)c;
  s_taker_done = rtosal_zephyr_semaphore_take(s_ts, RTOSAL_WAIT_FOREVER);
}

/* R19 on s (count initial, limit max). */
static void semaphore_checks(rtosal_zephyr_semaphore_t *s, uint32_t max, uint32_t initial)
{
  int64_t t0, elapsed;

  s_ts = s;
  CHECK(s != NULL);
  CHECK(rtosal_zephyr_semaphore_count(s) == initial);
  for (uint32_t n = initial; n < max; n++) { CHECK(rtosal_zephyr_semaphore_give(s)); }
  CHECK(rtosal_zephyr_semaphore_count(s) == max);
  CHECK(!rtosal_zephyr_semaphore_give(s));
  CHECK(!rtosal_zephyr_semaphore_give_from_isr(s));
  CHECK(rtosal_zephyr_semaphore_count(s) == max);
  for (uint32_t n = 0U; n < max; n++) {
    CHECK(rtosal_zephyr_semaphore_take(s, (n == 0U) ? RTOSAL_NO_WAIT : 100U));
  }
  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_semaphore_take(s, RTOSAL_NO_WAIT));
  CHECK((k_uptime_get() - t0) < 10);
  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_semaphore_take(s, 200U));
  elapsed = k_uptime_get() - t0;
  CHECK((elapsed >= 200) && (elapsed < 1200));
  /* a taker woken by another thread's give */
  start_helper(0, late_giver, 5);
  t0 = k_uptime_get();
  CHECK(rtosal_zephyr_semaphore_take(s, RTOSAL_WAIT_FOREVER));
  CHECK((k_uptime_get() - t0) >= 50);
  join_helper(0);
  /* a more urgent taker runs before give returns (k_sched_unlock() reschedules) */
  s_taker_done = false;
  start_helper(0, urgent_taker, k_thread_priority_get(k_current_get()) - 1);
  CHECK(!s_taker_done); /* it ran and now blocks in take */
  CHECK(rtosal_zephyr_semaphore_give(s));
  CHECK(s_taker_done);
  join_helper(0);
  CHECK(rtosal_zephyr_semaphore_count(s) == 0U);
}

static void semaphore_tests(void)
{
  rtosal_zephyr_semaphore_t st;

  {
    static rtosal_zephyr_semaphore_t binary, counting;

    semaphore_checks(rtosal_zephyr_semaphore_create_static(&binary, 1U, 0U), 1U, 0U);
    CHECK(rtosal_zephyr_semaphore_delete_static(&binary));
    semaphore_checks(rtosal_zephyr_semaphore_create_static(&counting, 3U, 1U), 3U, 1U);
    CHECK(rtosal_zephyr_semaphore_delete_static(&counting));
  }
#if RTOSAL_ZEPHYR_HAS_HEAP
  {
    rtosal_zephyr_semaphore_t *s = rtosal_zephyr_semaphore_create_heap(3U, 2U);

    semaphore_checks(s, 3U, 2U);
    CHECK(rtosal_zephyr_semaphore_delete_heap(s));
    s = rtosal_zephyr_semaphore_create_heap(1U, 1U);
    semaphore_checks(s, 1U, 1U);
    CHECK(rtosal_zephyr_semaphore_delete_heap(s));
    CHECK(rtosal_zephyr_semaphore_create_heap(0U, 0U) == NULL);
    CHECK(rtosal_zephyr_semaphore_create_heap(2U, 3U) == NULL);
    CHECK(!rtosal_zephyr_semaphore_delete_heap(NULL));
  }
#endif
  CHECK(rtosal_zephyr_semaphore_create_static(&st, 0U, 0U) == NULL);
  CHECK(rtosal_zephyr_semaphore_create_static(&st, 1U, 2U) == NULL);
  CHECK(rtosal_zephyr_semaphore_create_static(NULL, 1U, 0U) == NULL);
  CHECK(!rtosal_zephyr_semaphore_give(NULL));
  CHECK(!rtosal_zephyr_semaphore_give_from_isr(NULL));
  CHECK(!rtosal_zephyr_semaphore_take(NULL, RTOSAL_NO_WAIT));
  CHECK(rtosal_zephyr_semaphore_count(NULL) == 0U);
  CHECK(!rtosal_zephyr_semaphore_delete_static(NULL));
  printk("R19 done\n");
}

int main(void)
{
  int64_t t0, elapsed;

  printk("OpenRTOSAL Zephyr tests (%s)\n", RTOSAL_VERSION);
  printk("BUILD heap %d, thread heap %d, thread self %d\n", RTOSAL_ZEPHYR_HAS_HEAP,
         RTOSAL_ZEPHYR_HAS_THREAD_HEAP, RTOSAL_ZEPHYR_HAS_THREAD_SELF);

  s_mutex = rtosal_zephyr_mutex_create_static(&s_mutex_storage);
  s_wake = rtosal_zephyr_wake_create_static(&s_wake_storage);
  CHECK((s_mutex != NULL) && (s_wake != NULL));
  run_adders();
  printk("R01 %ld adds (a mutex in our memory)\n", s_counter);
#if RTOSAL_ZEPHYR_HAS_HEAP
  s_mutex = rtosal_zephyr_mutex_create_heap();
  CHECK(s_mutex != NULL);
  run_adders();
  printk("R01 %ld adds (a mutex from the heap)\n", s_counter);
  CHECK(rtosal_zephyr_mutex_delete_heap(s_mutex));
#endif

  s_wake_fn(s_wake);
  t0 = k_uptime_get();
  CHECK(rtosal_zephyr_wait(s_wake, 2000U));
  CHECK((k_uptime_get() - t0) < 100);
  printk("R02 done\n");

  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_wait(s_wake, 200U));
  elapsed = k_uptime_get() - t0;
  CHECK((elapsed >= 200) && (elapsed < 1200));
  printk("R03 %lld ms\n", (long long)elapsed);

  t0 = k_uptime_ticks();
  CHECK(!rtosal_zephyr_wait(s_wake, 0U));
  CHECK((k_uptime_ticks() - t0) >= 1);
  printk("R04 done\n");

  for (int i = 0; i < 5; i++) { s_wake_fn(s_wake); }
  CHECK(rtosal_zephyr_wait(s_wake, 100U));
  CHECK(!rtosal_zephyr_wait(s_wake, 50U));
  printk("R05 done\n");

  t0 = k_uptime_get();
  start_helper(0, late_waker, 5);
  CHECK(rtosal_zephyr_wait(s_wake, 5000U));
  elapsed = k_uptime_get() - t0;
  join_helper(0);
  CHECK(elapsed < 1000);
  printk("R06 woken after %lld ms\n", (long long)elapsed);

  CHECK(!s_lock_fn(NULL, true));
  CHECK(!s_lock_fn(NULL, false));
  s_wake_fn(NULL);
  CHECK(!rtosal_zephyr_wait(NULL, 10U));
  printk("R07 done\n");

  /* R08: the helpers themselves. */
  {
    rtosal_zephyr_mutex_t m_storage;
    rtosal_zephyr_wake_t w_storage;
    rtosal_zephyr_mutex_t *m = rtosal_zephyr_mutex_create_static(&m_storage);
    rtosal_zephyr_wake_t *w = rtosal_zephyr_wake_create_static(&w_storage);

    CHECK((m == &m_storage) && (w == &w_storage));
    CHECK(s_lock_fn(m, true) && s_lock_fn(m, false));
    s_wake_fn(w);
    CHECK(rtosal_zephyr_wait(w, 100U));
    CHECK(rtosal_zephyr_mutex_delete_static(m) && rtosal_zephyr_wake_delete_static(w));
#if RTOSAL_ZEPHYR_HAS_HEAP
    m = rtosal_zephyr_mutex_create_heap();
    w = rtosal_zephyr_wake_create_heap();
    CHECK((m != NULL) && (w != NULL));
    CHECK(s_lock_fn(m, true) && s_lock_fn(m, false));
    s_wake_fn(w);
    CHECK(rtosal_zephyr_wait(w, 100U));
    CHECK(rtosal_zephyr_mutex_delete_heap(m) && rtosal_zephyr_wake_delete_heap(w));
    CHECK(!rtosal_zephyr_mutex_delete_heap(NULL) && !rtosal_zephyr_wake_delete_heap(NULL));
    printk("R08 done (with the heap helpers)\n");
#else
    printk("R08 done (no heap: the heap helpers are not built)\n");
#endif
    CHECK(rtosal_zephyr_mutex_create_static(NULL) == NULL);
    CHECK(rtosal_zephyr_wake_create_static(NULL) == NULL);
    CHECK(!rtosal_zephyr_mutex_delete_static(NULL) && !rtosal_zephyr_wake_delete_static(NULL));
  }

  /* R09-R11: queues, static then heap; sizes */
  {
    static rtosal_zephyr_queue_t q_storage;
    static char q_buf[sizeof(uint32_t) * QLEN];
    char small[8];

    queue_checks(rtosal_zephyr_queue_create_static(&q_storage, q_buf, sizeof(uint32_t), QLEN),
                 rtosal_zephyr_queue_delete_static, "static");
#if RTOSAL_ZEPHYR_HAS_HEAP
    queue_checks(rtosal_zephyr_queue_create_heap(sizeof(uint32_t), QLEN),
                 rtosal_zephyr_queue_delete_heap, "heap");
    CHECK(rtosal_zephyr_queue_create_heap(0U, QLEN) == NULL);
    CHECK(rtosal_zephyr_queue_create_heap(4U, 0U) == NULL);
    CHECK(rtosal_zephyr_queue_create_heap(0x10000U, 0x10000U) == NULL);
    CHECK(rtosal_zephyr_queue_create_heap(0xFFFFFFF0U, 1U) == NULL); /* + the k_msgq */
    CHECK(rtosal_zephyr_queue_create_heap(1024U, 1024U) == NULL);    /* heap too small */
#endif
    CHECK(rtosal_zephyr_queue_create_static(&q_storage, small, 0x10000U, 0x10000U) == NULL);
    CHECK(rtosal_zephyr_queue_create_static(&q_storage, small, 0U, 2U) == NULL);
    CHECK(rtosal_zephyr_queue_create_static(&q_storage, small, 4U, 0U) == NULL);
    CHECK(rtosal_zephyr_queue_create_static(NULL, small, 4U, 2U) == NULL);
    CHECK(rtosal_zephyr_queue_create_static(&q_storage, NULL, 4U, 2U) == NULL);
    CHECK(rtosal_zephyr_queue_create_static(&q_storage, small, 4U, 2U) == &q_storage);
    CHECK(rtosal_zephyr_queue_delete_static(&q_storage));
  }

  isr_checks();      /* R12 */
  thread_checks();   /* R13-R16 */
  timed_lock_checks(); /* R17 */

  /* R18: the recursive mutex, static and heap; every recursive name */
  {
    static rtosal_zephyr_recursive_mutex_t rm_storage;
    rtosal_zephyr_recursive_mutex_t *rm = rtosal_zephyr_recursive_mutex_create_static(&rm_storage);

    CHECK(rm == &rm_storage);
    recursive_checks(rm);
    CHECK(rtosal_zephyr_recursive_mutex_delete_static(rm));
#if RTOSAL_ZEPHYR_HAS_HEAP
    rm = rtosal_zephyr_recursive_mutex_create_heap();
    recursive_checks(rm);
    CHECK(rtosal_zephyr_recursive_mutex_delete_heap(rm));
    CHECK(!rtosal_zephyr_recursive_mutex_delete_heap(NULL));
#endif
    CHECK(rtosal_zephyr_recursive_mutex_create_static(NULL) == NULL);
    CHECK(!rtosal_zephyr_recursive_mutex_delete_static(NULL));
    CHECK(!rtosal_zephyr_recursive_mutex_lock(NULL, RTOSAL_NO_WAIT));
    CHECK(!rtosal_zephyr_recursive_mutex_unlock(NULL));
    CHECK(!s_rlock_fn(NULL, true) && !s_rlock_fn(NULL, false));
    printk("R18 done\n");
  }

  semaphore_tests(); /* R19 */

  printk("OPENRTOSAL ZEPHYR: %d checks, %d failures\n", s_checks, s_failures);
  return 0;
}
