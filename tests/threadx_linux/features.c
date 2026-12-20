/* OpenRTOSAL's ThreadX adapter on ThreadX's Linux port: 0.4.0's features, run by main.c's
 * controller (priority 15, made with tx_thread_create()) after X01-X07, at 100 ticks a second.
 * X09 time: ms = ticks * 10; monotonic; close to real time over a 500 ms wait; the interrupt
 *     variant; a real 32-bit wrap through tx_time_set(); read in tx_application_define().
 * X10 event flags, in our memory and from the pool: set, clear, get, any / all / clear (only
 *     the bits waited for are cleared), bit 31, timeouts, bad arguments, a waiter woken by
 *     another thread's sets, delete refused while a thread waits; created, set and polled in
 *     tx_application_define(), where a wait that could block and the delete are refused.
 * X11 timers: one-shot fires once, restarts; periodic runs and stops; start restarts a running
 *     timer; set_period restarts a running one and keeps a stopped one stopped; a fired
 *     one-shot stays inactive after set_period; two timers' callbacks find their own records
 *     (ThreadX passes them only a ULONG, so through _tx_timer_expired_timer_ptr) in the timer
 *     thread; the wake and the queue wake as callbacks; a callback that sets event flags;
 *     delete from the callback refused; no callback after delete; from the pool; bad
 *     arguments; started in tx_application_define(), where delete is refused.
 * X12 thread flags: any / all / clear from another thread and from an interrupt, a second
 *     no-clear wait returns at once, an ALL | CLEAR poll with half the bits leaves them set,
 *     timeouts, bad arguments; a timer callback sets them; a thread from the pool; a thread
 *     that isn't ours gets false / 0; set in tx_application_define() before the thread ran.
 * X13 block pools: the layout macros, alloc to empty, NULL without waiting and after 200 ms,
 *     every block aligned, inside the buffer and kept apart; free refuses NULL, foreign,
 *     misaligned and other pools' pointers; a waiting alloc woken by a free; delete refused
 *     while a thread waits, allowed with blocks out; a second create refused; from the pool
 *     (padded from the actual address); size limits; in tx_application_define(). */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include "tx_api.h"
#include "rtosal_threadx.h"
#include "test_features.h"

#define STACK_BYTES 16384U
#define STACK_WORDS (STACK_BYTES / sizeof(ULONG))
#define HEAP_STACK_BYTES 4096U
#define URGENT 10U /* more urgent than the controller (15): runs as soon as it can */

static int s_checks;
static int s_failures;
static TX_BYTE_POOL *s_pool;

static void check(bool ok, const char *what, int line)
{
  s_checks++;
  if (!ok)
  {
    s_failures++;
    printf("  FAIL features.c line %d: %s\n", line, what);
  }
}

#define CHECK(cond) check((cond), #cond, (int)__LINE__)

static ULONG pool_free(void)
{
  ULONG available = 0U;

  (void)tx_byte_pool_info_get(s_pool, TX_NULL, &available, TX_NULL, TX_NULL, TX_NULL, TX_NULL);
  return available;
}

static rtosal_threadx_thread_t s_t_storage[3];
static ULONG s_t_stack[3][STACK_WORDS];

static rtosal_threadx_thread_t *create(int slot, rtosal_thread_fn_t entry, void *arg,
                                       UINT priority)
{
  return rtosal_threadx_thread_create_static(&s_t_storage[slot], s_t_stack[slot],
                                             (uint32_t)sizeof(s_t_stack[slot]), entry, arg,
                                             priority, "feature");
}

static void end_thread(rtosal_threadx_thread_t *t)
{
  CHECK(t != NULL);
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(rtosal_threadx_thread_delete_static(t));
}

/* ---- Made in tx_application_define() ----------------------------------------------------- */

typedef struct
{
  volatile uint32_t count;
  volatile bool self_null;    /* rtosal_threadx_thread_self() in the callback */
  volatile bool in_thread;    /* tx_thread_identify() not NULL: the timer thread */
  volatile bool flags_wait;   /* thread_flags_wait() result there (must be false) */
  rtosal_threadx_timer_t *self;
  volatile bool delete_tried;
  volatile bool delete_result;
} ticks_t;

static uint32_t s_init_time;
static rtosal_threadx_event_flags_t s_init_ef_storage;
static rtosal_threadx_event_flags_t *s_init_ef;
static bool s_init_ef_set;
static bool s_init_ef_poll;
static bool s_init_ef_wait_refused;
static bool s_init_ef_delete_refused;
static rtosal_threadx_timer_t s_init_timer_storage;
static rtosal_threadx_timer_t *s_init_timer;
static rtosal_threadx_timer_t *s_init_timer_heap;
static ticks_t s_init_ticks;
static ticks_t s_init_heap_ticks;
static bool s_init_timer_started;
static bool s_init_timer_delete_refused;
static rtosal_threadx_thread_t s_init_thread_storage;
static ULONG s_init_thread_stack[STACK_WORDS];
static rtosal_threadx_thread_t *s_init_thread;
static bool s_init_thread_flags_set;
static uint32_t s_init_thread_saw;
static rtosal_threadx_pool_t s_init_pool_storage;
static rtosal_threadx_pool_word_t s_init_pool_buf[RTOSAL_THREADX_POOL_WORDS(16U, 2U)];
static rtosal_threadx_pool_t *s_init_pool;
static void *s_init_block;
static bool s_init_alloc_refused;
static bool s_init_pool_delete_refused;

static void count_fn(void *arg)
{
  ticks_t *t = (ticks_t *)arg;

  t->count = t->count + 1U;
  t->self_null = (rtosal_threadx_thread_self() == NULL);
  t->in_thread = (tx_thread_identify() != TX_NULL);
  t->flags_wait = rtosal_threadx_thread_flags_wait(0x1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, NULL);
}

static void init_thread_entry(void *arg)
{
  (void)arg;
  s_init_thread_saw = rtosal_threadx_thread_flags_get();
}

void features_define(TX_BYTE_POOL *pool)
{
  uint32_t got = 0U;

  s_init_time = rtosal_threadx_time_ms();

  /* event flags: create, set and a poll work; a wait that could block and delete don't */
  s_init_ef = rtosal_threadx_event_flags_create_static(&s_init_ef_storage);
  s_init_ef_set = rtosal_threadx_event_flags_set(s_init_ef, 0x3U);
  s_init_ef_poll = rtosal_threadx_event_flags_wait(s_init_ef, 0x1U,
                                                   RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                                   RTOSAL_NO_WAIT, &got) && (got == 0x1U);
  s_init_ef_wait_refused = !rtosal_threadx_event_flags_wait(s_init_ef, 0x2U, RTOSAL_FLAGS_ANY,
                                                            10U, NULL);
  s_init_ef_delete_refused = !rtosal_threadx_event_flags_delete_static(s_init_ef);

  /* timers: create and start work; delete is refused (the timer then only takes delete) */
  s_init_timer = rtosal_threadx_timer_create_static(&s_init_timer_storage, count_fn,
                                                    &s_init_ticks, 30U, false);
  s_init_timer_started = rtosal_threadx_timer_start(s_init_timer);
  s_init_timer_heap = rtosal_threadx_timer_create_heap(pool, count_fn, &s_init_heap_ticks, 30U,
                                                       true);
  s_init_timer_delete_refused = !rtosal_threadx_timer_delete_heap(s_init_timer_heap);

  /* a thread's flags, set before it first runs */
  s_init_thread = rtosal_threadx_thread_create_static(&s_init_thread_storage,
                                                      s_init_thread_stack,
                                                      (uint32_t)sizeof(s_init_thread_stack),
                                                      init_thread_entry, NULL, 25U, "init");
  s_init_thread_flags_set = rtosal_threadx_thread_flags_set(s_init_thread, 0x5U);

  /* a pool: alloc without waiting works; with a timeout it is refused even with a block free */
  s_init_pool = rtosal_threadx_pool_create_static(&s_init_pool_storage, s_init_pool_buf,
                                                  (uint32_t)(sizeof(s_init_pool_buf) /
                                                             sizeof(s_init_pool_buf[0])),
                                                  16U, 2U);
  s_init_block = rtosal_threadx_pool_alloc(s_init_pool, RTOSAL_NO_WAIT);
  s_init_alloc_refused = (rtosal_threadx_pool_alloc(s_init_pool, 10U) == NULL);
  s_init_pool_delete_refused = !rtosal_threadx_pool_delete_static(s_init_pool);
}

/* ---- X09 time ----------------------------------------------------------------------------- */

static rtosal_threadx_wake_t s_x09_wake_storage;

static uint64_t real_ms(void)
{
  struct timespec ts;

  (void)clock_gettime(CLOCK_MONOTONIC, &ts);
  return ((uint64_t)ts.tv_sec * 1000U) + ((uint64_t)ts.tv_nsec / 1000000U);
}

static void x09(void)
{
  rtosal_threadx_wake_t *wake;
  uint32_t prev;
  uint32_t now;
  uint32_t t0;
  uint32_t t1;
  uint32_t elapsed;
  uint64_t r0;
  uint64_t r1;
  ULONG ticks0;
  ULONG ticks1;
  bool monotonic = true;
  int i;

  CHECK(s_init_time <= 100U);

  /* tick-based code compares with unsigned subtraction, also across the wrap */
  CHECK((uint32_t)(5U - 0xFFFFFFFBU) == 10U);
  CHECK((uint32_t)(0x00000004U - 0xFFFFFFF0U) >= 20U);

  /* at 100 ticks a second, ms = ticks * 10 */
  ticks0 = tx_time_get();
  t0 = rtosal_threadx_time_ms();
  ticks1 = tx_time_get();
  CHECK((uint32_t)(t0 - (uint32_t)(ticks0 * 10U)) <= (uint32_t)((ticks1 - ticks0) * 10U));

  /* monotonic */
  prev = rtosal_threadx_time_ms();
  for (i = 0; i < 30; i++)
  {
    (void)tx_thread_sleep(1U);
    now = rtosal_threadx_time_ms();
    if ((now - prev) > 0x7FFFFFFFU)
    {
      monotonic = false;
    }
    prev = now;
  }
  CHECK(monotonic);

  /* close to real time over a known wait: a wait that times out after 500 ms */
  wake = rtosal_threadx_wake_create_static(&s_x09_wake_storage);
  CHECK(wake != NULL);
  r0 = real_ms();
  t0 = rtosal_threadx_time_ms();
  CHECK(!rtosal_threadx_wait(wake, 500U));
  t1 = rtosal_threadx_time_ms();
  r1 = real_ms();
  elapsed = t1 - t0;
  CHECK((elapsed >= 490U) && (elapsed <= 540U));
  CHECK((uint64_t)elapsed <= ((r1 - r0) + 20U)); /* never ahead of real time */
  CHECK(((uint64_t)elapsed * 3U) >= (r1 - r0)); /* nor far behind (the port's ticks drift) */
  CHECK(rtosal_threadx_wake_delete_static(wake));

  /* the interrupt variant reads the same clock */
  t0 = rtosal_threadx_time_ms();
  t1 = rtosal_threadx_time_ms_from_isr();
  CHECK((uint32_t)(t1 - t0) <= 10U);

  /* a real wrap: 16 ticks before 2^32, then 32 ticks */
  tx_time_set(0xFFFFFFF0U);
  t0 = rtosal_threadx_time_ms();
  CHECK((uint32_t)(t0 - 0xFFFFFF60U) <= 20U); /* 0xFFFFFFF0 * 10, modulo 2^32 */
  (void)tx_thread_sleep(32U);
  ticks1 = tx_time_get();
  t1 = rtosal_threadx_time_ms();
  CHECK(ticks1 < 0x100U); /* ThreadX's clock wrapped */
  CHECK(((uint32_t)(t1 - t0) >= 320U) && ((uint32_t)(t1 - t0) <= 350U));
  CHECK((uint32_t)(t1 - (uint32_t)(ticks1 * 10U)) <= 10U);
  printf("X09 time: %u ms for a 500 ms wait (%llu ms real); across the clock's wrap %u ms\n",
         (unsigned)elapsed, (unsigned long long)(r1 - r0), (unsigned)(t1 - t0));
}

/* ---- X10 event flags ---------------------------------------------------------------------- */

typedef struct
{
  rtosal_threadx_event_flags_t *flags;
  uint32_t bits;
  uint32_t mode;
  uint32_t ms;
  volatile bool done;
  uint32_t got;
} ef_waiter_t;

static rtosal_threadx_event_flags_t s_ef_storage;

static void ef_waiter_entry(void *arg)
{
  ef_waiter_t *w = (ef_waiter_t *)arg;

  w->done = rtosal_threadx_event_flags_wait(w->flags, w->bits, w->mode, w->ms, &w->got);
}

static void ef_basics(rtosal_threadx_event_flags_t *e, bool heap)
{
  ef_waiter_t w;
  rtosal_threadx_thread_t *t;
  uint32_t got = 0xDEADU;
  ULONG t0;

  CHECK(e != NULL);
  CHECK(rtosal_threadx_event_flags_get(e) == 0U);
  CHECK(rtosal_threadx_event_flags_set(e, 0x5U));
  CHECK(rtosal_threadx_event_flags_get(e) == 0x5U);
  CHECK(rtosal_threadx_event_flags_clear(e, 0x1U));
  CHECK(rtosal_threadx_event_flags_get(e) == 0x4U);
  CHECK(!rtosal_threadx_event_flags_set(e, 0U));
  CHECK(!rtosal_threadx_event_flags_set_from_isr(e, 0U));
  CHECK(!rtosal_threadx_event_flags_clear(e, 0U));
  CHECK(rtosal_threadx_event_flags_set_from_isr(e, 0x2U));
  CHECK(rtosal_threadx_event_flags_get(e) == 0x6U);

  /* any, no clear: got is value & bits, nothing cleared */
  CHECK(rtosal_threadx_event_flags_wait(e, 0x3U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0x2U);
  CHECK(rtosal_threadx_event_flags_get(e) == 0x6U);
  /* all, not all set: false, got 0, nothing cleared */
  got = 0xDEADU;
  CHECK(!rtosal_threadx_event_flags_wait(e, 0x3U, RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);
  CHECK(rtosal_threadx_event_flags_get(e) == 0x6U);
  /* all | clear: only the bits waited for are cleared */
  CHECK(rtosal_threadx_event_flags_set(e, 0x10U));
  CHECK(rtosal_threadx_event_flags_wait(e, 0x6U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                        RTOSAL_NO_WAIT, &got));
  CHECK(got == 0x6U);
  CHECK(rtosal_threadx_event_flags_get(e) == 0x10U);
  /* any | clear */
  CHECK(rtosal_threadx_event_flags_set(e, 0x3U));
  CHECK(rtosal_threadx_event_flags_wait(e, 0xBU, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                        RTOSAL_NO_WAIT, &got));
  CHECK(got == 0x3U);
  CHECK(rtosal_threadx_event_flags_get(e) == 0x10U);
  /* bit 31 is usable; got may be NULL */
  CHECK(rtosal_threadx_event_flags_set(e, 0x80000000U));
  CHECK(rtosal_threadx_event_flags_wait(e, 0x80000000U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                        100U, NULL));
  CHECK(rtosal_threadx_event_flags_get(e) == 0x10U);
  CHECK(rtosal_threadx_event_flags_clear(e, 0xFFFFFFFFU));
  CHECK(rtosal_threadx_event_flags_get(e) == 0U);

  /* timeouts */
  t0 = tx_time_get();
  got = 0xDEADU;
  CHECK(!rtosal_threadx_event_flags_wait(e, 0x1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);
  CHECK((tx_time_get() - t0) <= 1U);
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_event_flags_wait(e, 0x1U, RTOSAL_FLAGS_ANY, 200U, &got));
  CHECK((tx_time_get() - t0) >= 18U);

  /* bad arguments, also with the bits set */
  CHECK(rtosal_threadx_event_flags_set(e, 0x1U));
  got = 0xDEADU;
  CHECK(!rtosal_threadx_event_flags_wait(e, 0U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);
  CHECK(!rtosal_threadx_event_flags_wait(e, 0x1U, 4U, RTOSAL_NO_WAIT, &got));
  CHECK(!rtosal_threadx_event_flags_wait(e, 0x1U, 0xFFFFFFFFU, RTOSAL_NO_WAIT, &got));
  CHECK(rtosal_threadx_event_flags_get(e) == 0x1U);
  CHECK(rtosal_threadx_event_flags_clear(e, 0x1U));

  /* a waiter (more urgent) woken by another thread's sets: ALL | CLEAR for 0x30, forever */
  w.flags = e;
  w.bits = 0x30U;
  w.mode = RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR;
  w.ms = RTOSAL_WAIT_FOREVER;
  w.done = false;
  w.got = 0U;
  t = create(0, ef_waiter_entry, &w, URGENT);
  CHECK(t != NULL);
  CHECK(!w.done);
  CHECK(rtosal_threadx_event_flags_set(e, 0x10U));
  CHECK(!w.done);
  CHECK(rtosal_threadx_event_flags_set(e, 0x60U));
  CHECK(w.done);
  CHECK(w.got == 0x30U);
  CHECK(rtosal_threadx_event_flags_get(e) == 0x40U);
  end_thread(t);
  CHECK(rtosal_threadx_event_flags_clear(e, 0x40U));

  /* delete refused while a thread waits */
  w.bits = 0x100U;
  w.mode = RTOSAL_FLAGS_ANY;
  w.ms = 2000U;
  w.done = false;
  t = create(0, ef_waiter_entry, &w, URGENT);
  CHECK(heap ? !rtosal_threadx_event_flags_delete_heap(e) :
               !rtosal_threadx_event_flags_delete_static(e));
  CHECK(rtosal_threadx_event_flags_set_from_isr(e, 0x100U));
  CHECK(w.done && (w.got == 0x100U));
  end_thread(t);
}

static void x10(void)
{
  rtosal_threadx_event_flags_t *e;
  uint32_t got = 0xDEADU;
  ULONG before;

  /* made in tx_application_define() */
  CHECK(s_init_ef != NULL);
  CHECK(s_init_ef_set);
  CHECK(s_init_ef_poll);
  CHECK(s_init_ef_wait_refused);
  CHECK(s_init_ef_delete_refused);
  CHECK(rtosal_threadx_event_flags_get(s_init_ef) == 0x2U);
  CHECK(rtosal_threadx_event_flags_delete_static(s_init_ef));

  e = rtosal_threadx_event_flags_create_static(&s_ef_storage);
  ef_basics(e, false);
  CHECK(rtosal_threadx_event_flags_delete_static(e));

  before = pool_free();
  e = rtosal_threadx_event_flags_create_heap(s_pool);
  CHECK(pool_free() < before);
  ef_basics(e, true);
  CHECK(rtosal_threadx_event_flags_delete_heap(e));
  CHECK(pool_free() == before);

  CHECK(rtosal_threadx_event_flags_create_static(NULL) == NULL);
  CHECK(rtosal_threadx_event_flags_create_heap(NULL) == NULL);
  CHECK(!rtosal_threadx_event_flags_delete_static(NULL));
  CHECK(!rtosal_threadx_event_flags_delete_heap(NULL));
  CHECK(!rtosal_threadx_event_flags_set(NULL, 1U));
  CHECK(!rtosal_threadx_event_flags_set_from_isr(NULL, 1U));
  CHECK(!rtosal_threadx_event_flags_clear(NULL, 1U));
  CHECK(rtosal_threadx_event_flags_get(NULL) == 0U);
  CHECK(!rtosal_threadx_event_flags_wait(NULL, 1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);
  printf("X10 event flags: any, all, clear, timeouts, a woken waiter, in our memory and from "
         "the pool\n");
}

/* ---- X11 timers --------------------------------------------------------------------------- */

static rtosal_threadx_timer_t s_tm_storage[3];
static ticks_t s_ticks[3];
static rtosal_threadx_wake_t s_tm_wake_storage;
static rtosal_threadx_queue_t s_tm_queue_storage;
static ULONG s_tm_queue_buf[RTOSAL_THREADX_QUEUE_WORDS(sizeof(uint32_t), 2U)];
static rtosal_threadx_event_flags_t s_tm_ef_storage;
static rtosal_threadx_event_flags_t *s_tm_ef;

static void reset_ticks(ticks_t *t)
{
  (void)memset(t, 0, sizeof(*t));
}

static void deleting_fn(void *arg)
{
  ticks_t *t = (ticks_t *)arg;

  t->count = t->count + 1U;
  if ((t->count == 2U) && !t->delete_tried)
  {
    t->delete_tried = true;
    t->delete_result = rtosal_threadx_timer_delete_static(t->self);
  }
}

static void set_flags_fn(void *arg)
{
  (void)arg;
  (void)rtosal_threadx_event_flags_set(s_tm_ef, 0x1U);
}

static void x11_oneshot(void)
{
  rtosal_threadx_timer_t *t;
  ticks_t *k = &s_ticks[0];

  reset_ticks(k);
  t = rtosal_threadx_timer_create_static(&s_tm_storage[0], count_fn, k, 30U, false);
  CHECK(t != NULL);
  CHECK(!rtosal_threadx_timer_is_active(t)); /* created stopped */
  (void)tx_thread_sleep(6U);
  CHECK(k->count == 0U);

  /* fires once, 3 ticks after the start, in the timer thread */
  CHECK(rtosal_threadx_timer_start(t));
  CHECK(rtosal_threadx_timer_is_active(t));
  (void)tx_thread_sleep(6U);
  CHECK(k->count == 1U);
  CHECK(!rtosal_threadx_timer_is_active(t));
  CHECK(k->self_null && k->in_thread && !k->flags_wait);
  (void)tx_thread_sleep(6U);
  CHECK(k->count == 1U);

  /* started again after it fired */
  CHECK(rtosal_threadx_timer_start(t));
  (void)tx_thread_sleep(6U);
  CHECK(k->count == 2U);

  /* a fired one-shot given a longer period stays inactive */
  CHECK(rtosal_threadx_timer_set_period(t, 100U));
  CHECK(!rtosal_threadx_timer_is_active(t));
  (void)tx_thread_sleep(15U);
  CHECK(k->count == 2U);

  /* start restarts a running timer: due at +10, restarted at +5, fires at +15 */
  CHECK(rtosal_threadx_timer_start(t));
  (void)tx_thread_sleep(5U);
  CHECK(rtosal_threadx_timer_start(t));
  (void)tx_thread_sleep(8U);
  CHECK(k->count == 2U);
  CHECK(rtosal_threadx_timer_is_active(t));
  (void)tx_thread_sleep(6U);
  CHECK(k->count == 3U);

  /* set_period restarts a running timer from now: due at +10, set at +5 to 200 ms, fires at
   * +25 (neither at +10 nor at +20) */
  CHECK(rtosal_threadx_timer_start(t));
  (void)tx_thread_sleep(5U);
  CHECK(rtosal_threadx_timer_set_period(t, 200U));
  (void)tx_thread_sleep(17U);
  CHECK(k->count == 3U);
  CHECK(rtosal_threadx_timer_is_active(t));
  (void)tx_thread_sleep(6U);
  CHECK(k->count == 4U);

  /* set_period keeps a stopped timer stopped; the next start uses the new period */
  CHECK(rtosal_threadx_timer_start(t));
  CHECK(rtosal_threadx_timer_stop(t));
  CHECK(!rtosal_threadx_timer_is_active(t));
  CHECK(rtosal_threadx_timer_set_period(t, 50U));
  CHECK(!rtosal_threadx_timer_is_active(t));
  (void)tx_thread_sleep(25U);
  CHECK(k->count == 4U);
  CHECK(rtosal_threadx_timer_start(t));
  (void)tx_thread_sleep(3U);
  CHECK(k->count == 4U);
  (void)tx_thread_sleep(5U);
  CHECK(k->count == 5U);

  /* bad periods change nothing */
  CHECK(!rtosal_threadx_timer_set_period(t, 0U));
  CHECK(!rtosal_threadx_timer_set_period(NULL, 10U));
  CHECK(rtosal_threadx_timer_delete_static(t));
}

static void x11_periodic(void)
{
  rtosal_threadx_timer_t *t;
  ticks_t *k = &s_ticks[0];
  uint32_t c1;
  uint32_t c2;

  reset_ticks(k);
  t = rtosal_threadx_timer_create_static(&s_tm_storage[0], count_fn, k, 20U, true);
  CHECK(t != NULL);
  CHECK(rtosal_threadx_timer_start(t));
  (void)tx_thread_sleep(20U);
  CHECK((k->count >= 8U) && (k->count <= 11U));
  CHECK(rtosal_threadx_timer_is_active(t));

  /* stop: the count stops rising within one period */
  CHECK(rtosal_threadx_timer_stop(t));
  CHECK(!rtosal_threadx_timer_is_active(t));
  c1 = k->count;
  (void)tx_thread_sleep(3U);
  c2 = k->count;
  (void)tx_thread_sleep(10U);
  CHECK(k->count == c2);
  CHECK((c2 - c1) <= 1U);
  CHECK(rtosal_threadx_timer_stop(t)); /* stopped already */

  /* delete, then no callback */
  CHECK(rtosal_threadx_timer_start(t));
  (void)tx_thread_sleep(5U);
  CHECK(rtosal_threadx_timer_delete_static(t));
  c1 = k->count;
  CHECK(c1 >= 1U);
  (void)tx_thread_sleep(10U);
  CHECK(k->count == c1);
  CHECK(!rtosal_threadx_timer_start(t));
  CHECK(!rtosal_threadx_timer_stop(t));
  CHECK(!rtosal_threadx_timer_set_period(t, 10U));
  CHECK(!rtosal_threadx_timer_is_active(t));
  CHECK(!rtosal_threadx_timer_delete_static(t));
  printf("X11 periodic: %u calls in 20 ticks at 2 ticks, none after stop or delete\n",
         (unsigned)c2);
}

static void x11_records(void)
{
  rtosal_threadx_timer_t *a;
  rtosal_threadx_timer_t *b;

  /* two timers at once: each callback gets its own argument, found from its own record */
  reset_ticks(&s_ticks[0]);
  reset_ticks(&s_ticks[1]);
  a = rtosal_threadx_timer_create_static(&s_tm_storage[0], count_fn, &s_ticks[0], 20U, false);
  b = rtosal_threadx_timer_create_static(&s_tm_storage[1], count_fn, &s_ticks[1], 30U, true);
  CHECK((a != NULL) && (b != NULL));
  CHECK(rtosal_threadx_timer_start(a));
  CHECK(rtosal_threadx_timer_start(b));
  (void)tx_thread_sleep(10U);
  CHECK(s_ticks[0].count == 1U);
  CHECK((s_ticks[1].count >= 2U) && (s_ticks[1].count <= 4U));
  CHECK(s_ticks[1].self_null && s_ticks[1].in_thread);
  CHECK(rtosal_threadx_timer_delete_static(a));
  CHECK(rtosal_threadx_timer_delete_static(b));
}

static void x11_callbacks(void)
{
  rtosal_threadx_wake_t *wake;
  rtosal_threadx_queue_t *q;
  rtosal_threadx_queue_wake_t qwake;
  rtosal_threadx_timer_t *t;
  rtosal_timer_fn_t fn;
  static const uint32_t item = 0x77U;
  uint32_t received = 0U;
  ULONG t0;

  /* the wake as a timer callback */
  wake = rtosal_threadx_wake_create_static(&s_tm_wake_storage);
  CHECK(wake != NULL);
  fn = rtosal_threadx_wake;
  t = rtosal_threadx_timer_create_static(&s_tm_storage[0], fn, wake, 30U, false);
  CHECK(t != NULL);
  t0 = tx_time_get();
  CHECK(rtosal_threadx_timer_start(t));
  CHECK(rtosal_threadx_wait(wake, 1000U));
  CHECK(((tx_time_get() - t0) >= 2U) && ((tx_time_get() - t0) <= 6U));
  CHECK(rtosal_threadx_timer_delete_static(t));
  CHECK(rtosal_threadx_wake_delete_static(wake));

  /* the queue wake as a timer callback */
  q = rtosal_threadx_queue_create_static(&s_tm_queue_storage, s_tm_queue_buf,
                                         (uint32_t)sizeof(uint32_t), 2U);
  CHECK(q != NULL);
  qwake.queue = q;
  qwake.item = &item;
  fn = rtosal_threadx_queue_wake;
  t = rtosal_threadx_timer_create_static(&s_tm_storage[0], fn, &qwake, 20U, false);
  CHECK(rtosal_threadx_timer_start(t));
  CHECK(rtosal_threadx_queue_receive(q, &received, 1000U));
  CHECK(received == 0x77U);
  CHECK(rtosal_threadx_timer_delete_static(t));
  CHECK(rtosal_threadx_queue_delete_static(q));

  /* a callback that sets event flags a thread waits on */
  s_tm_ef = rtosal_threadx_event_flags_create_static(&s_tm_ef_storage);
  CHECK(s_tm_ef != NULL);
  t = rtosal_threadx_timer_create_static(&s_tm_storage[0], set_flags_fn, NULL, 20U, false);
  CHECK(rtosal_threadx_timer_start(t));
  CHECK(rtosal_threadx_event_flags_wait(s_tm_ef, 0x1U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                        1000U, NULL));
  CHECK(rtosal_threadx_timer_delete_static(t));
  CHECK(rtosal_threadx_event_flags_delete_static(s_tm_ef));
}

static void x11_delete_and_pool(void)
{
  rtosal_threadx_timer_t *t;
  ticks_t *k = &s_ticks[2];
  ULONG before;
  uint32_t c;

  /* delete from its own callback is refused; from then on only delete may follow */
  reset_ticks(k);
  t = rtosal_threadx_timer_create_static(&s_tm_storage[2], deleting_fn, k, 20U, true);
  CHECK(t != NULL);
  k->self = t;
  CHECK(rtosal_threadx_timer_start(t));
  (void)tx_thread_sleep(10U);
  CHECK(k->delete_tried);
  CHECK(!k->delete_result);
  c = k->count;
  CHECK(c == 2U); /* the refused delete still stopped it */
  CHECK(!rtosal_threadx_timer_start(t));
  CHECK(!rtosal_threadx_timer_stop(t));
  CHECK(!rtosal_threadx_timer_set_period(t, 30U));
  CHECK(!rtosal_threadx_timer_is_active(t));
  CHECK(rtosal_threadx_timer_delete_static(t));
  (void)tx_thread_sleep(5U);
  CHECK(k->count == c);

  /* from the pool */
  reset_ticks(k);
  before = pool_free();
  t = rtosal_threadx_timer_create_heap(s_pool, count_fn, k, 10U, true);
  CHECK(t != NULL);
  CHECK(pool_free() < before);
  CHECK(rtosal_threadx_timer_start(t));
  (void)tx_thread_sleep(5U);
  CHECK(k->count >= 3U);
  CHECK(rtosal_threadx_timer_delete_heap(t));
  CHECK(pool_free() == before);

  /* bad arguments: NULL, nothing allocated */
  CHECK(rtosal_threadx_timer_create_static(NULL, count_fn, k, 10U, true) == NULL);
  CHECK(rtosal_threadx_timer_create_static(&s_tm_storage[2], NULL, k, 10U, true) == NULL);
  CHECK(rtosal_threadx_timer_create_static(&s_tm_storage[2], count_fn, k, 0U, true) == NULL);
  CHECK(rtosal_threadx_timer_create_heap(NULL, count_fn, k, 10U, true) == NULL);
  CHECK(rtosal_threadx_timer_create_heap(s_pool, NULL, k, 10U, true) == NULL);
  CHECK(rtosal_threadx_timer_create_heap(s_pool, count_fn, k, 0U, true) == NULL);
  CHECK(pool_free() == before);
  CHECK(!rtosal_threadx_timer_start(NULL));
  CHECK(!rtosal_threadx_timer_stop(NULL));
  CHECK(!rtosal_threadx_timer_is_active(NULL));
  CHECK(!rtosal_threadx_timer_delete_static(NULL));
  CHECK(!rtosal_threadx_timer_delete_heap(NULL));
}

static void x11(void)
{
  ULONG before;

  /* made in tx_application_define(): the started one-shot fired once; delete was refused */
  CHECK(s_init_timer != NULL);
  CHECK(s_init_timer_started);
  CHECK(s_init_ticks.count == 1U);
  CHECK(rtosal_threadx_timer_delete_static(s_init_timer));
  CHECK(s_init_timer_heap != NULL);
  CHECK(s_init_timer_delete_refused);
  CHECK(!rtosal_threadx_timer_start(s_init_timer_heap));
  CHECK(s_init_heap_ticks.count == 0U);
  before = pool_free();
  CHECK(rtosal_threadx_timer_delete_heap(s_init_timer_heap));
  CHECK(pool_free() > before);

  x11_oneshot();
  x11_periodic();
  x11_records();
  x11_callbacks();
  x11_delete_and_pool();
  printf("X11 timers: one-shot, periodic, restart, set_period, records, callbacks, delete\n");
}

/* ---- X12 thread flags --------------------------------------------------------------------- */

typedef struct
{
  uint32_t bits;
  uint32_t mode;
  volatile bool done;
  uint32_t got;
} tf_waiter_t;

static void tf_waiter_entry(void *arg)
{
  tf_waiter_t *w = (tf_waiter_t *)arg;

  w->done = rtosal_threadx_thread_flags_wait(w->bits, w->mode, RTOSAL_WAIT_FOREVER, &w->got);
}

/* The thread under test (more urgent than the controller): each blocking step below waits
 * for the controller's next set. */
static void tf_tester_entry(void *arg)
{
  uint32_t got = 0xDEADU;
  ULONG t0;

  (void)arg;
  CHECK(rtosal_threadx_thread_flags_get() == 0U);
  CHECK(!rtosal_threadx_thread_flags_wait(0x1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);

  /* 1: any of 0x3; the controller sets 0x2 */
  CHECK(rtosal_threadx_thread_flags_wait(0x3U, RTOSAL_FLAGS_ANY, RTOSAL_WAIT_FOREVER, &got));
  CHECK(got == 0x2U);
  /* no clear: the bits stay, and a second wait for them returns at once */
  CHECK(rtosal_threadx_thread_flags_get() == 0x2U);
  t0 = tx_time_get();
  CHECK(rtosal_threadx_thread_flags_wait(0x2U, RTOSAL_FLAGS_ANY, 1000U, &got));
  CHECK(got == 0x2U);
  CHECK((tx_time_get() - t0) <= 1U);
  /* an ALL | CLEAR poll with half the bits set leaves them set */
  CHECK(!rtosal_threadx_thread_flags_wait(0x6U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                          RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);
  CHECK(rtosal_threadx_thread_flags_get() == 0x2U);
  CHECK(!rtosal_threadx_thread_flags_clear(0U));
  CHECK(rtosal_threadx_thread_flags_clear(0x2U));
  CHECK(rtosal_threadx_thread_flags_get() == 0U);

  /* 2: all of 0x18, cleared; the controller sets 0x8, then 0x30 */
  CHECK(rtosal_threadx_thread_flags_wait(0x18U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR, 2000U,
                                         &got));
  CHECK(got == 0x18U);
  CHECK(rtosal_threadx_thread_flags_get() == 0x20U);
  CHECK(rtosal_threadx_thread_flags_clear(0x20U));

  /* 3: a timeout (the controller sleeps 30 ticks) and bad arguments */
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_thread_flags_wait(0x1U, RTOSAL_FLAGS_ANY, 200U, &got));
  CHECK((tx_time_get() - t0) >= 18U);
  CHECK(!rtosal_threadx_thread_flags_wait(0U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(!rtosal_threadx_thread_flags_wait(0x1U, 4U, RTOSAL_NO_WAIT, &got));

  /* 4: bit 31, set from an interrupt */
  CHECK(rtosal_threadx_thread_flags_wait(0x80000000U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                         RTOSAL_WAIT_FOREVER, &got));
  CHECK(got == 0x80000000U);
  CHECK(rtosal_threadx_thread_flags_get() == 0U);
}

static void tf_set_fn(void *arg)
{
  (void)rtosal_threadx_thread_flags_set((rtosal_threadx_thread_t *)arg, 0x4U);
}

static void x12(void)
{
  tf_waiter_t w = { 0x4U, RTOSAL_FLAGS_ANY, false, 0U };
  rtosal_threadx_thread_t *t;
  rtosal_threadx_timer_t *timer;
  uint32_t got = 0xDEADU;
  ULONG before;

  /* set in tx_application_define() before the thread ran */
  CHECK(s_init_thread != NULL);
  CHECK(s_init_thread_flags_set);
  CHECK(rtosal_threadx_thread_join(s_init_thread));
  CHECK(s_init_thread_saw == 0x5U);
  CHECK(rtosal_threadx_thread_delete_static(s_init_thread));

  /* the controller isn't one of our threads */
  CHECK(!rtosal_threadx_thread_flags_wait(0x1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);
  CHECK(!rtosal_threadx_thread_flags_clear(0x1U));
  CHECK(rtosal_threadx_thread_flags_get() == 0U);

  /* the tester: from another thread, then from an interrupt */
  t = create(0, tf_tester_entry, NULL, URGENT); /* runs at once: waits in step 1 */
  CHECK(t != NULL);
  CHECK(rtosal_threadx_thread_flags_set(t, 0x2U));
  CHECK(rtosal_threadx_thread_flags_set(t, 0x8U));
  CHECK(rtosal_threadx_thread_flags_set(t, 0x30U));
  (void)tx_thread_sleep(30U); /* step 3 times out; the tester waits in step 4 */
  CHECK(rtosal_threadx_thread_flags_set_from_isr(t, 0x80000000U));
  end_thread(t);

  /* a timer callback sets them */
  t = create(1, tf_waiter_entry, &w, URGENT);
  CHECK(t != NULL);
  timer = rtosal_threadx_timer_create_static(&s_tm_storage[0], tf_set_fn, t, 20U, false);
  CHECK(rtosal_threadx_timer_start(timer));
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(w.done && (w.got == 0x4U));
  CHECK(rtosal_threadx_thread_delete_static(t));
  CHECK(rtosal_threadx_timer_delete_static(timer));

  /* a thread from the pool: its flags are in the one block */
  before = pool_free();
  w.done = false;
  w.bits = 0x40U;
  w.mode = RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR;
  t = rtosal_threadx_thread_create_heap(s_pool, HEAP_STACK_BYTES, tf_waiter_entry, &w, URGENT,
                                        NULL);
  CHECK(t != NULL);
  CHECK(!w.done);
  CHECK(rtosal_threadx_thread_flags_set(t, 0x40U));
  CHECK(w.done && (w.got == 0x40U));
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(rtosal_threadx_thread_delete_heap(t));
  CHECK(pool_free() == before);

  /* bad arguments */
  CHECK(!rtosal_threadx_thread_flags_set(NULL, 0x1U));
  CHECK(!rtosal_threadx_thread_flags_set_from_isr(NULL, 0x1U));
  t = create(1, tf_waiter_entry, &w, 20U); /* less urgent: hasn't run yet */
  CHECK(!rtosal_threadx_thread_flags_set(t, 0U));
  CHECK(!rtosal_threadx_thread_flags_set_from_isr(t, 0U));
  CHECK(rtosal_threadx_thread_delete_static(t));
  printf("X12 thread flags: any, all, clear, a second wait, a half poll, from an interrupt and "
         "a timer\n");
}

/* ---- X13 block pools ---------------------------------------------------------------------- */

#define BS 13U
#define NB 4U

typedef struct
{
  rtosal_threadx_pool_t *pool;
  void *volatile block;
} allocer_t;

static rtosal_threadx_pool_t s_p_storage;
static rtosal_threadx_pool_word_t s_p_buf[RTOSAL_THREADX_POOL_WORDS(BS, NB)];
static rtosal_threadx_pool_word_t s_big_buf[64];

static void allocer_entry(void *arg)
{
  allocer_t *a = (allocer_t *)arg;

  a->block = rtosal_threadx_pool_alloc(a->pool, RTOSAL_WAIT_FOREVER);
}

static bool aligned(const void *p)
{
  return ((uintptr_t)p % RTOSAL_THREADX_POOL_ALIGN) == 0U;
}

static void x13_static(rtosal_threadx_pool_t *other)
{
  const uint32_t words = (uint32_t)(sizeof(s_p_buf) / sizeof(s_p_buf[0]));
  const uintptr_t lo = (uintptr_t)s_p_buf;
  const uintptr_t hi = (uintptr_t)s_p_buf + sizeof(s_p_buf);
  allocer_t a;
  rtosal_threadx_pool_t *p;
  rtosal_threadx_thread_t *t;
  unsigned char *b[NB];
  unsigned char local[16];
  bool apart = true;
  uint32_t i;
  uint32_t j;
  ULONG t0;

  /* too small, misaligned, zero and NULL: refused before ThreadX */
  CHECK(rtosal_threadx_pool_create_static(&s_p_storage, s_p_buf, words - 1U, BS, NB) == NULL);
  CHECK(rtosal_threadx_pool_create_static(
          &s_p_storage, (rtosal_threadx_pool_word_t *)(void *)((unsigned char *)s_big_buf + 4),
          32U, BS, NB) == NULL);
  CHECK(rtosal_threadx_pool_create_static(&s_p_storage, s_p_buf, words, 0U, NB) == NULL);
  CHECK(rtosal_threadx_pool_create_static(&s_p_storage, s_p_buf, words, BS, 0U) == NULL);
  CHECK(rtosal_threadx_pool_create_static(NULL, s_p_buf, words, BS, NB) == NULL);
  CHECK(rtosal_threadx_pool_create_static(&s_p_storage, NULL, words, BS, NB) == NULL);

  p = rtosal_threadx_pool_create_static(&s_p_storage, s_p_buf, words, BS, NB);
  CHECK(p == &s_p_storage);
  CHECK(rtosal_threadx_pool_available(p) == NB);
  /* a second create on the live pool is refused and leaves it alone */
  CHECK(rtosal_threadx_pool_create_static(&s_p_storage, s_p_buf, words, BS, NB) == NULL);
  CHECK(rtosal_threadx_pool_available(p) == NB);

  /* alloc to empty: aligned, inside the buffer, and apart */
  for (i = 0U; i < NB; i++)
  {
    b[i] = (unsigned char *)rtosal_threadx_pool_alloc(p, RTOSAL_NO_WAIT);
    CHECK(b[i] != NULL);
    CHECK(aligned(b[i]));
    CHECK(((uintptr_t)b[i] >= lo) && (((uintptr_t)b[i] + BS) <= hi));
    (void)memset(b[i], (int)(0xA0U + i), BS);
  }
  for (i = 0U; i < NB; i++)
  {
    for (j = 0U; j < BS; j++)
    {
      if (b[i][j] != (unsigned char)(0xA0U + i))
      {
        apart = false;
      }
    }
  }
  CHECK(apart);
  CHECK(rtosal_threadx_pool_available(p) == 0U);
  CHECK(rtosal_threadx_pool_alloc(p, RTOSAL_NO_WAIT) == NULL);
  CHECK(rtosal_threadx_pool_alloc_from_isr(p) == NULL);
  t0 = tx_time_get();
  CHECK(rtosal_threadx_pool_alloc(p, 200U) == NULL);
  CHECK((tx_time_get() - t0) >= 18U);

  /* free refuses what isn't a block of this pool */
  CHECK(!rtosal_threadx_pool_free(p, NULL));
  CHECK(!rtosal_threadx_pool_free(p, local));
  CHECK(!rtosal_threadx_pool_free(p, b[0] + 1));
  CHECK(b[0] == (unsigned char *)s_p_buf + sizeof(UCHAR *)); /* the first block */
  CHECK(!rtosal_threadx_pool_free(p, (void *)((uintptr_t)b[0] +
                                              (RTOSAL_THREADX_POOL_STRIDE(BS) * NB))));
  CHECK(!rtosal_threadx_pool_free(p, (void *)((uintptr_t)b[0] -
                                              RTOSAL_THREADX_POOL_STRIDE(BS))));
  CHECK(!rtosal_threadx_pool_free(NULL, b[0]));
  CHECK(!rtosal_threadx_pool_free(other, b[0]));
  CHECK(!rtosal_threadx_pool_free_from_isr(p, b[1] + 8));
  CHECK(rtosal_threadx_pool_available(p) == 0U);

  CHECK(rtosal_threadx_pool_free(p, b[0]));
  CHECK(rtosal_threadx_pool_available(p) == 1U);
  CHECK(rtosal_threadx_pool_free_from_isr(p, b[1]));
  CHECK(rtosal_threadx_pool_available(p) == 2U);
  b[1] = (unsigned char *)rtosal_threadx_pool_alloc_from_isr(p);
  b[0] = (unsigned char *)rtosal_threadx_pool_alloc(p, 100U);
  CHECK((b[0] != NULL) && (b[1] != NULL) && aligned(b[0]) && aligned(b[1]));
  CHECK(rtosal_threadx_pool_available(p) == 0U);

  /* a waiting alloc woken by a free; delete refused while it waits */
  a.pool = p;
  a.block = NULL;
  t = create(0, allocer_entry, &a, URGENT); /* waits at once */
  CHECK(t != NULL);
  CHECK(a.block == NULL);
  CHECK(!rtosal_threadx_pool_delete_static(p));
  CHECK(rtosal_threadx_pool_free(p, b[2]));
  CHECK(a.block == b[2]);
  end_thread(t);

  /* delete with blocks out; then everything is refused */
  CHECK(rtosal_threadx_pool_delete_static(p));
  CHECK(rtosal_threadx_pool_alloc(p, RTOSAL_NO_WAIT) == NULL);
  CHECK(!rtosal_threadx_pool_free(p, b[0]));
  CHECK(rtosal_threadx_pool_available(p) == 0U);
  CHECK(!rtosal_threadx_pool_delete_static(p));
}

static void x13_heap(uint32_t block_size, uint32_t count)
{
  const uintptr_t stride = (uintptr_t)RTOSAL_THREADX_POOL_STRIDE(block_size);
  rtosal_threadx_pool_t *p;
  unsigned char *b[8];
  uintptr_t first = UINTPTR_MAX;
  bool ok = true;
  uint32_t i;
  ULONG before;

  before = pool_free();
  p = rtosal_threadx_pool_create_heap(s_pool, block_size, count);
  CHECK(p != NULL);
  CHECK(pool_free() < before);
  CHECK(rtosal_threadx_pool_available(p) == count);
  for (i = 0U; i < count; i++)
  {
    b[i] = (unsigned char *)rtosal_threadx_pool_alloc(p, RTOSAL_NO_WAIT);
    if ((b[i] == NULL) || !aligned(b[i]))
    {
      ok = false;
    }
    else
    {
      (void)memset(b[i], 0x5A, block_size);
      first = ((uintptr_t)b[i] < first) ? (uintptr_t)b[i] : first;
    }
  }
  CHECK(ok);
  for (i = 0U; i < count; i++)
  {
    /* every block is a whole number of strides from the lowest */
    CHECK((((uintptr_t)b[i] - first) % stride) == 0U);
    CHECK(rtosal_threadx_pool_free(p, b[i]));
  }
  CHECK(rtosal_threadx_pool_available(p) == count);
  CHECK(rtosal_threadx_pool_delete_heap(p));
  CHECK(pool_free() == before);
}

static void x13(void)
{
  rtosal_threadx_pool_t *other;
  ULONG before;

  /* the layout on x86_64: 8-byte alignment, ThreadX's 8-byte pointer before each block */
  CHECK(RTOSAL_THREADX_POOL_ALIGN == 8U);
  CHECK(RTOSAL_THREADX_POOL_PAD == 0U);
  CHECK(RTOSAL_THREADX_POOL_STRIDE(13U) == 24U);
  CHECK(RTOSAL_THREADX_POOL_STRIDE(1U) == 16U);
  CHECK(RTOSAL_THREADX_POOL_STRIDE(8U) == 16U);
  CHECK(RTOSAL_THREADX_POOL_WORDS(13U, 4U) == 12U);

  /* made in tx_application_define() */
  CHECK(s_init_pool != NULL);
  CHECK(s_init_block != NULL);
  CHECK(s_init_alloc_refused);
  CHECK(s_init_pool_delete_refused);
  CHECK(rtosal_threadx_pool_available(s_init_pool) == 1U);
  CHECK(rtosal_threadx_pool_free(s_init_pool, s_init_block));
  CHECK(rtosal_threadx_pool_delete_static(s_init_pool));

  other = rtosal_threadx_pool_create_heap(s_pool, BS, NB);
  CHECK(other != NULL);
  x13_static(other);
  CHECK(rtosal_threadx_pool_delete_heap(other));

  x13_heap(1U, 5U);
  x13_heap(8U, 3U);
  x13_heap(64U, 8U);
  x13_heap(13U, 1U);

  /* sizes out of the limits, and NULL: nothing allocated */
  before = pool_free();
  CHECK(rtosal_threadx_pool_create_heap(NULL, 8U, 2U) == NULL);
  CHECK(rtosal_threadx_pool_create_heap(s_pool, 0U, 2U) == NULL);
  CHECK(rtosal_threadx_pool_create_heap(s_pool, 8U, 0U) == NULL);
  CHECK(rtosal_threadx_pool_create_heap(s_pool, 0xFFFFFFF8U, 2U) == NULL);
  CHECK(rtosal_threadx_pool_create_heap(s_pool, 64U, 0x10000000U) == NULL);
  CHECK(rtosal_threadx_pool_create_heap(s_pool, 64U, 100000U) == NULL); /* the pool is smaller */
  CHECK(pool_free() == before);
  CHECK(!rtosal_threadx_pool_delete_static(NULL));
  CHECK(!rtosal_threadx_pool_delete_heap(NULL));
  CHECK(rtosal_threadx_pool_alloc(NULL, RTOSAL_NO_WAIT) == NULL);
  CHECK(rtosal_threadx_pool_alloc_from_isr(NULL) == NULL);
  CHECK(rtosal_threadx_pool_available(NULL) == 0U);
  printf("X13 block pools: %u-byte alignment, alloc, free checks, a woken alloc, delete, "
         "from the pool\n", (unsigned)RTOSAL_THREADX_POOL_ALIGN);
}

void features_run(TX_BYTE_POOL *pool, int *checks, int *failures)
{
  s_pool = pool;
  x10();
  x11();
  x12();
  x13();
  x09(); /* last: it moves ThreadX's clock to just before its wrap */
  *checks += s_checks;
  *failures += s_failures;
}
