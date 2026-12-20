/* OpenRTOSAL's ThreadX adapter on ThreadX's Linux port: the helpers and the adapter under
 * real ThreadX threads.
 * X01 in tx_application_define(): creating (a mutex, a queue, threads; in memory and from a
 *     byte pool) works; the mutex's delete_static and delete_heap and the queue's delete are
 *     refused (TX_CALLER_ERROR), and delete_heap frees nothing then; a send that would wait
 *     is refused (TX_WAIT_ERROR); thread join, delete_static, delete_heap and set_priority
 *     are refused and thread_self() is NULL.
 * X02 the lock excludes: two threads add under a mutex in our memory, then under one from
 *     the pool; the totals are exact, every call true.
 * X03 a wake from another thread ends a long wait early; with no wake the wait times out;
 *     the wake object in our memory and from the pool.
 * X04 from a thread: delete_static and delete_heap succeed (also X01's objects, and X01's
 *     threads are joined and deleted); NULL handles.
 * X05 queues, in our memory and from the pool: FIFO, full and empty with each timeout kind,
 *     send_from_isr, count, reset, the queue wake, a receive woken by another thread's send,
 *     four producers and one consumer, items of 5 bytes (2 words) and of the largest size,
 *     the size limits, NULL handles and items.
 * X06 threads, in our memory and from the pool: a more urgent thread runs inside create and
 *     finds itself with self(); join twice, two joiners; self() NULL in a thread made with
 *     tx_thread_create(); set_priority; suspend and resume; delete of a running thread;
 *     suspended while it waits, with and without a resume before the wait ends (the resume
 *     cancels the pending suspension: true); delete and join from inside; invalid arguments;
 *     NULL handles.
 * X07 the timed lock (held by another thread: no wait, 200 ms, forever), the owner's second
 *     lock, the recursive mutex (also through rtosal_lock_fn_t), binary and counting
 *     semaphores.
 * X08 (main_nocheck.c, its own target) the thread refusals without ThreadX's error checking.
 * X09-X13 (features.c) time, event flags, timers, thread flags and block pools. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tx_api.h"
#include "rtosal_threadx.h"
#include "test_features.h"

#define ADDS 20000L
#define STACK_BYTES 16384U
#define STACK_WORDS (STACK_BYTES / sizeof(ULONG))
#define HEAP_STACK_BYTES 4096U
#define CTRL_PRIORITY 15U
#define PRODUCERS 4U
#define PRODUCE 200U

static int s_checks;
static int s_failures;

static UCHAR s_pool_memory[65536];
static TX_BYTE_POOL s_pool;
static rtosal_threadx_mutex_t s_mutex_storage;
static rtosal_threadx_mutex_t s_init_storage;
static rtosal_threadx_wake_t s_wake_storage;
static rtosal_threadx_mutex_t *s_init_static; /* made in tx_application_define() */
static rtosal_threadx_mutex_t *s_init_pool;
static bool s_init_delete_static_refused;
static bool s_init_delete_heap_refused;

/* X01's queue and threads, made in tx_application_define() */
static rtosal_threadx_queue_t s_init_queue_storage;
static ULONG s_init_queue_buf[RTOSAL_THREADX_QUEUE_WORDS(sizeof(uint32_t), 2U)];
static rtosal_threadx_queue_t *s_init_queue;
static bool s_init_queue_sent;
static bool s_init_queue_wait_refused;
static bool s_init_queue_delete_refused;
static rtosal_threadx_thread_t s_init_thread_storage;
static ULONG s_init_thread_stack[STACK_WORDS];
static rtosal_threadx_thread_t *s_init_thread;
static rtosal_threadx_thread_t *s_init_thread_heap;
static int s_init_thread_runs;
static bool s_init_join_refused;
static bool s_init_thread_delete_static_refused;
static bool s_init_thread_delete_heap_refused;
static bool s_init_set_priority_refused;
static bool s_init_self_null;

static rtosal_threadx_mutex_t *s_mutex;
static rtosal_threadx_wake_t *s_wake;
static volatile long s_counter;
static volatile int s_lock_false;
static volatile int s_adders_done;

static TX_THREAD s_ctrl;
static TX_THREAD s_raw[PRODUCERS];
static UCHAR s_stack_ctrl[STACK_BYTES];
static UCHAR s_stack_raw[PRODUCERS][STACK_BYTES];
static CHAR s_name_pool[] = "pool";
static CHAR s_name_ctrl[] = "ctrl";
static CHAR s_name_raw[] = "raw";

static void check(bool ok, const char *what, int line)
{
  s_checks++;
  if (!ok)
  {
    s_failures++;
    printf("  FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(cond) check((cond), #cond, (int)__LINE__)

static ULONG pool_free(void)
{
  ULONG available = 0U;

  (void)tx_byte_pool_info_get(&s_pool, TX_NULL, &available, TX_NULL, TX_NULL, TX_NULL,
                              TX_NULL);
  return available;
}

/* A thread made with tx_thread_create() itself, for the helpers around the tests. */
static void raw_start(ULONG k, VOID (*entry)(ULONG), UINT priority)
{
  CHECK(tx_thread_create(&s_raw[k], s_name_raw, entry, k, s_stack_raw[k], STACK_BYTES, priority,
                         priority, TX_NO_TIME_SLICE, TX_AUTO_START) == TX_SUCCESS);
}

static void raw_end(ULONG k)
{
  (void)tx_thread_terminate(&s_raw[k]);
  CHECK(tx_thread_delete(&s_raw[k]) == TX_SUCCESS);
}

/* ---- X02, X03 ----------------------------------------------------------------------------- */

static VOID adder(ULONG input)
{
  long i;

  (void)input;
  for (i = 0; i < ADDS; i++)
  {
    if (rtosal_threadx_lock(s_mutex, true))
    {
      s_counter = s_counter + 1;
      if ((i % 1000L) == 0L)
      {
        tx_thread_relinquish(); /* let the other one contend while it is held */
      }
      if (!rtosal_threadx_lock(s_mutex, false))
      {
        s_lock_false = s_lock_false + 1;
      }
    }
    else
    {
      s_lock_false = s_lock_false + 1;
    }
  }
  s_adders_done = s_adders_done + 1;
}

static void run_adders(rtosal_threadx_mutex_t *mutex, const char *which)
{
  ULONG k;

  s_mutex = mutex;
  s_counter = 0;
  s_lock_false = 0;
  s_adders_done = 0;
  CHECK(mutex != NULL);
  for (k = 0U; k < 2U; k++)
  {
    raw_start(k, adder, 10U);
  }
  while (s_adders_done < 2)
  {
    (void)tx_thread_sleep(1U); /* test code: waits for the adders */
  }
  for (k = 0U; k < 2U; k++)
  {
    raw_end(k);
  }
  CHECK(s_counter == 2L * ADDS);
  CHECK(s_lock_false == 0);
  printf("X02 %ld adds (%s)\n", (long)s_counter, which);
}

static VOID waker(ULONG input)
{
  (void)input;
  (void)tx_thread_sleep(5U); /* 50 ms at 100 ticks a second */
  rtosal_threadx_wake(s_wake);
}

static void wake_and_wait(rtosal_threadx_wake_t *wake, const char *which)
{
  ULONG t0;
  ULONG took;

  s_wake = wake;
  CHECK(wake != NULL);
  raw_start(0U, waker, 5U);
  t0 = tx_time_get();
  CHECK(rtosal_threadx_wait(wake, 5000U));
  took = tx_time_get() - t0;
  CHECK(took < 100U);
  CHECK(!rtosal_threadx_wait(wake, 100U));
  raw_end(0U);
  printf("X03 woken after %lu ticks, then timed out (%s)\n", (unsigned long)took, which);
}

/* ---- X04 ---------------------------------------------------------------------------------- */

static void x04(rtosal_threadx_mutex_t *pool_mutex, rtosal_threadx_wake_t *pool_wake)
{
  uint32_t item = 0U;

  CHECK(rtosal_threadx_mutex_delete_static(&s_mutex_storage));
  CHECK(rtosal_threadx_mutex_delete_heap(pool_mutex));
  CHECK(rtosal_threadx_wake_delete_static(&s_wake_storage));
  CHECK(rtosal_threadx_wake_delete_heap(pool_wake));
  CHECK(rtosal_threadx_mutex_delete_static(s_init_static)); /* refused in init, not here */
  CHECK(rtosal_threadx_mutex_delete_heap(s_init_pool));
  CHECK(rtosal_threadx_queue_receive(s_init_queue, &item, RTOSAL_NO_WAIT));
  CHECK(item == 0x1234U);
  CHECK(rtosal_threadx_queue_delete_static(s_init_queue));
  CHECK(rtosal_threadx_thread_join(s_init_thread));
  CHECK(rtosal_threadx_thread_join(s_init_thread_heap));
  CHECK(s_init_thread_runs == 2);
  CHECK(rtosal_threadx_thread_delete_static(s_init_thread));
  CHECK(rtosal_threadx_thread_delete_heap(s_init_thread_heap));
  CHECK(rtosal_threadx_mutex_create_static(NULL) == NULL);
  CHECK(rtosal_threadx_mutex_create_heap(NULL) == NULL);
  CHECK(rtosal_threadx_wake_create_static(NULL) == NULL);
  CHECK(rtosal_threadx_wake_create_heap(NULL) == NULL);
  CHECK(!rtosal_threadx_mutex_delete_static(NULL));
  CHECK(!rtosal_threadx_mutex_delete_heap(NULL));
  CHECK(!rtosal_threadx_wake_delete_static(NULL));
  CHECK(!rtosal_threadx_wake_delete_heap(NULL));
  CHECK(!rtosal_threadx_lock(NULL, true));
  CHECK(!rtosal_threadx_lock(NULL, false));
  CHECK(!rtosal_threadx_wait(NULL, 1U));
  rtosal_threadx_wake(NULL);
  printf("X04 deleted from a thread, X01's objects too; NULL handles refused\n");
}

/* ---- X05 queues --------------------------------------------------------------------------- */

static rtosal_threadx_queue_t s_q_storage;
static ULONG s_q_buf[RTOSAL_THREADX_QUEUE_WORDS(sizeof(uint32_t), 4U)];
static rtosal_threadx_queue_t s_q5_storage;
static ULONG s_q5_buf[RTOSAL_THREADX_QUEUE_WORDS(5U, 3U)];
static rtosal_threadx_queue_t *s_q;
static uint32_t s_produce_failures[PRODUCERS];

static VOID late_sender(ULONG input)
{
  uint32_t item = 77U;

  (void)input;
  (void)tx_thread_sleep(5U);
  (void)rtosal_threadx_queue_send(s_q, &item, RTOSAL_NO_WAIT);
}

static VOID producer(ULONG input)
{
  uint32_t i;
  uint32_t item;

  for (i = 1U; i <= PRODUCE; i++)
  {
    item = ((uint32_t)input * 1000U) + i;
    if (!rtosal_threadx_queue_send(s_q, &item, RTOSAL_WAIT_FOREVER))
    {
      s_produce_failures[input]++;
    }
  }
}

static void queue_basics(rtosal_threadx_queue_t *q, const char *which)
{
  rtosal_threadx_queue_wake_t wake_arg;
  uint32_t wake_item = 9U;
  uint32_t item;
  uint32_t i;
  uint64_t sum = 0U;
  uint64_t expected = 0U;
  ULONG t0;
  ULONG took;
  ULONG k;

  s_q = q;
  CHECK(q != NULL);
  CHECK(rtosal_threadx_queue_count(q) == 0U);

  /* empty: no wait, then 200 ms */
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_queue_receive(q, &item, RTOSAL_NO_WAIT));
  CHECK((tx_time_get() - t0) <= 1U);
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_queue_receive(q, &item, 200U));
  took = tx_time_get() - t0;
  CHECK(took >= 18U);

  /* full: FIFO, no wait, 200 ms, send_from_isr */
  for (i = 1U; i <= 4U; i++)
  {
    CHECK(rtosal_threadx_queue_send(q, &i, RTOSAL_NO_WAIT));
  }
  CHECK(rtosal_threadx_queue_count(q) == 4U);
  item = 99U;
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_queue_send(q, &item, RTOSAL_NO_WAIT));
  CHECK((tx_time_get() - t0) <= 1U);
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_queue_send(q, &item, 200U));
  CHECK((tx_time_get() - t0) >= 18U);
  CHECK(!rtosal_threadx_queue_send_from_isr(q, &item));
  for (i = 1U; i <= 4U; i++)
  {
    item = 0U;
    CHECK(rtosal_threadx_queue_receive(q, &item, RTOSAL_NO_WAIT));
    CHECK(item == i);
  }
  item = 5U;
  CHECK(rtosal_threadx_queue_send_from_isr(q, &item));
  CHECK(rtosal_threadx_queue_count(q) == 1U);
  item = 0U;
  CHECK(rtosal_threadx_queue_receive(q, &item, RTOSAL_WAIT_FOREVER));
  CHECK(item == 5U);

  /* reset */
  item = 6U;
  CHECK(rtosal_threadx_queue_send(q, &item, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_queue_send(q, &item, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_queue_count(q) == 2U);
  CHECK(rtosal_threadx_queue_reset(q));
  CHECK(rtosal_threadx_queue_count(q) == 0U);
  CHECK(!rtosal_threadx_queue_receive(q, &item, RTOSAL_NO_WAIT));

  /* the queue wake: posts its item, drops it when full, nothing for NULLs */
  wake_arg.queue = q;
  wake_arg.item = &wake_item;
  rtosal_threadx_queue_wake(&wake_arg);
  CHECK(rtosal_threadx_queue_count(q) == 1U);
  item = 0U;
  CHECK(rtosal_threadx_queue_receive(q, &item, RTOSAL_NO_WAIT));
  CHECK(item == 9U);
  for (i = 1U; i <= 4U; i++)
  {
    CHECK(rtosal_threadx_queue_send(q, &i, RTOSAL_NO_WAIT));
  }
  rtosal_threadx_queue_wake(&wake_arg);
  CHECK(rtosal_threadx_queue_count(q) == 4U);
  CHECK(rtosal_threadx_queue_reset(q));
  rtosal_threadx_queue_wake(NULL);
  wake_arg.queue = NULL;
  rtosal_threadx_queue_wake(&wake_arg);
  wake_arg.queue = q;
  wake_arg.item = NULL;
  rtosal_threadx_queue_wake(&wake_arg);
  CHECK(rtosal_threadx_queue_count(q) == 0U);

  /* NULL handles and items */
  CHECK(!rtosal_threadx_queue_send(NULL, &item, RTOSAL_NO_WAIT));
  CHECK(!rtosal_threadx_queue_send(q, NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_threadx_queue_send_from_isr(NULL, &item));
  CHECK(!rtosal_threadx_queue_send_from_isr(q, NULL));
  CHECK(!rtosal_threadx_queue_receive(NULL, &item, RTOSAL_NO_WAIT));
  CHECK(!rtosal_threadx_queue_receive(q, NULL, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_queue_count(q) == 0U);

  /* a receive that waits forever, woken by another thread's send */
  raw_start(0U, late_sender, 20U);
  item = 0U;
  t0 = tx_time_get();
  CHECK(rtosal_threadx_queue_receive(q, &item, RTOSAL_WAIT_FOREVER));
  CHECK((tx_time_get() - t0) >= 4U);
  CHECK(item == 77U);
  raw_end(0U);

  /* four producers, one consumer: the exact sum */
  for (k = 0U; k < PRODUCERS; k++)
  {
    s_produce_failures[k] = 0U;
    raw_start(k, producer, CTRL_PRIORITY + 1U);
    for (i = 1U; i <= PRODUCE; i++)
    {
      expected += ((uint64_t)k * 1000U) + i;
    }
  }
  for (i = 0U; i < (PRODUCERS * PRODUCE); i++)
  {
    item = 0U;
    CHECK(rtosal_threadx_queue_receive(q, &item, RTOSAL_WAIT_FOREVER));
    sum += item;
  }
  for (k = 0U; k < PRODUCERS; k++)
  {
    raw_end(k);
    CHECK(s_produce_failures[k] == 0U);
  }
  CHECK(sum == expected);
  CHECK(rtosal_threadx_queue_count(q) == 0U);
  printf("X05 queue %s: %lu ticks empty, %u items from %u producers, sum %llu\n", which,
         (unsigned long)took, PRODUCERS * PRODUCE, PRODUCERS, (unsigned long long)sum);
}

static void queue_sizes(void)
{
  static const unsigned char in[2][5] = { { 1U, 2U, 3U, 4U, 5U }, { 6U, 7U, 8U, 9U, 10U } };
  unsigned char out[8];
  unsigned char big_in[TX_QUEUE_MESSAGE_MAX_SIZE * sizeof(ULONG)];
  unsigned char big_out[TX_QUEUE_MESSAGE_MAX_SIZE * sizeof(ULONG)];
  const uint32_t big = (uint32_t)(TX_QUEUE_MESSAGE_MAX_SIZE * sizeof(ULONG));
  rtosal_threadx_queue_t *q;
  ULONG before;
  size_t i;

  /* 5 bytes: 2 words; the receive writes 5 bytes, not the words' 8 */
  q = rtosal_threadx_queue_create_static(&s_q5_storage, s_q5_buf, 5U, 3U);
  CHECK(q != NULL);
  CHECK(rtosal_threadx_queue_send(q, in[0], RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_queue_send(q, in[1], RTOSAL_NO_WAIT));
  for (i = 0U; i < 2U; i++)
  {
    (void)memset(out, 0xAA, sizeof(out));
    CHECK(rtosal_threadx_queue_receive(q, out, RTOSAL_NO_WAIT));
    CHECK(memcmp(out, in[i], 5U) == 0);
    CHECK((out[5] == 0xAAU) && (out[6] == 0xAAU) && (out[7] == 0xAAU));
  }
  CHECK(rtosal_threadx_queue_delete_static(q));
  CHECK(!rtosal_threadx_queue_delete_static(q)); /* deleted: refused before ThreadX */
  CHECK(!rtosal_threadx_queue_send(q, in[0], RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_queue_count(q) == 0U);

  /* the largest item: TX_QUEUE_MESSAGE_MAX_SIZE words, from the pool */
  before = pool_free();
  q = rtosal_threadx_queue_create_heap(&s_pool, big, 2U);
  CHECK(q != NULL);
  for (i = 0U; i < sizeof(big_in); i++)
  {
    big_in[i] = (unsigned char)(i * 7U);
  }
  CHECK(rtosal_threadx_queue_send(q, big_in, RTOSAL_NO_WAIT));
  (void)memset(big_out, 0, sizeof(big_out));
  CHECK(rtosal_threadx_queue_receive(q, big_out, RTOSAL_NO_WAIT));
  CHECK(memcmp(big_in, big_out, sizeof(big_in)) == 0);
  CHECK(rtosal_threadx_queue_delete_heap(q));
  CHECK(pool_free() == before);

  /* one byte more, zero sizes, NULLs, and sizes past the limits: NULL, nothing allocated */
  CHECK(rtosal_threadx_queue_create_static(&s_q5_storage, s_q5_buf, big + 1U, 1U) == NULL);
  CHECK(rtosal_threadx_queue_create_heap(&s_pool, big + 1U, 1U) == NULL);
  CHECK(rtosal_threadx_queue_create_static(&s_q5_storage, s_q5_buf, 0U, 3U) == NULL);
  CHECK(rtosal_threadx_queue_create_static(&s_q5_storage, s_q5_buf, 5U, 0U) == NULL);
  CHECK(rtosal_threadx_queue_create_heap(&s_pool, 0U, 3U) == NULL);
  CHECK(rtosal_threadx_queue_create_heap(&s_pool, 5U, 0U) == NULL);
  CHECK(rtosal_threadx_queue_create_static(NULL, s_q5_buf, 5U, 3U) == NULL);
  CHECK(rtosal_threadx_queue_create_static(&s_q5_storage, NULL, 5U, 3U) == NULL);
  CHECK(rtosal_threadx_queue_create_heap(NULL, 5U, 3U) == NULL);
  CHECK(rtosal_threadx_queue_create_static(&s_q5_storage, s_q5_buf, 0x10000U, 0x10000U) == NULL);
  CHECK(rtosal_threadx_queue_create_heap(&s_pool, 0x10000U, 0x10000U) == NULL);
  CHECK(rtosal_threadx_queue_create_static(&s_q5_storage, s_q5_buf, big, 0x4000000U) == NULL);
  CHECK(rtosal_threadx_queue_create_heap(&s_pool, big, 0x4000000U) == NULL);
  CHECK(rtosal_threadx_queue_create_heap(&s_pool, 4U, 0x3FFFFFFFU) == NULL); /* + the record */
  if (sizeof(ULONG) == 4U)
  {
    /* 2^30 bytes of items, but 2^32 bytes of words: past a 32-bit ULONG */
    CHECK(rtosal_threadx_queue_create_static(&s_q5_storage, s_q5_buf, 1U, 0x40000000U) == NULL);
    CHECK(rtosal_threadx_queue_create_heap(&s_pool, 1U, 0x40000000U) == NULL);
  }
  CHECK(pool_free() == before);
  CHECK(!rtosal_threadx_queue_delete_static(NULL));
  CHECK(!rtosal_threadx_queue_delete_heap(NULL));
  CHECK(!rtosal_threadx_queue_reset(NULL));
  CHECK(rtosal_threadx_queue_count(NULL) == 0U);
  printf("X05 items of 5 and %lu bytes; the size limits\n", (unsigned long)big);
}

static void x05(void)
{
  rtosal_threadx_queue_t *q;
  ULONG before;

  q = rtosal_threadx_queue_create_static(&s_q_storage, s_q_buf, (uint32_t)sizeof(uint32_t), 4U);
  queue_basics(q, "in our memory");
  CHECK(rtosal_threadx_queue_delete_static(q));

  before = pool_free();
  q = rtosal_threadx_queue_create_heap(&s_pool, (uint32_t)sizeof(uint32_t), 4U);
  CHECK(pool_free() < before);
  queue_basics(q, "from the pool");
  CHECK(rtosal_threadx_queue_delete_heap(q));
  CHECK(pool_free() == before);

  queue_sizes();
}

/* ---- X06 threads -------------------------------------------------------------------------- */

typedef struct
{
  rtosal_threadx_thread_t *self;
  int runs;
} probe_t;

typedef struct
{
  rtosal_threadx_thread_t *target;
  bool joined;
} joiner_t;

typedef struct
{
  rtosal_threadx_thread_t *self;
  bool delete_static;
  bool delete_heap;
  bool join;
} inside_t;

typedef struct
{
  volatile bool woken;
  volatile bool after;
} sleeper_t;

static rtosal_threadx_thread_t s_t_storage[4];
static ULONG s_t_stack[4][STACK_WORDS];
static rtosal_threadx_wake_t s_gate_storage;
static rtosal_threadx_wake_t *s_gate;
static volatile uint32_t s_ticker;

static rtosal_threadx_thread_t *create(int slot, rtosal_thread_fn_t entry, void *arg,
                                       UINT priority, const char *name)
{
  return rtosal_threadx_thread_create_static(&s_t_storage[slot], s_t_stack[slot],
                                             (uint32_t)sizeof(s_t_stack[slot]), entry, arg,
                                             priority, name);
}

static void probe_entry(void *arg)
{
  probe_t *probe = (probe_t *)arg;

  probe->self = rtosal_threadx_thread_self();
  probe->runs++;
}

static void gate_entry(void *arg)
{
  (void)arg;
  (void)rtosal_threadx_wait(s_gate, 10000U);
}

static void sleeper_entry(void *arg)
{
  sleeper_t *sleeper = (sleeper_t *)arg;

  sleeper->woken = rtosal_threadx_wait(s_gate, 10000U);
  sleeper->after = true;
}

static void joiner_entry(void *arg)
{
  joiner_t *joiner = (joiner_t *)arg;

  joiner->joined = rtosal_threadx_thread_join(joiner->target);
}

static void ticker_entry(void *arg)
{
  (void)arg;
  for (;;)
  {
    s_ticker = s_ticker + 1U;
    (void)tx_thread_sleep(1U); /* test code: a thread that never ends */
  }
}

static void inside_entry(void *arg)
{
  inside_t *inside = (inside_t *)arg;

  inside->self = rtosal_threadx_thread_self();
  inside->delete_static = rtosal_threadx_thread_delete_static(inside->self);
  inside->delete_heap = rtosal_threadx_thread_delete_heap(inside->self);
  inside->join = rtosal_threadx_thread_join(inside->self);
}

static UINT priority_of(rtosal_threadx_thread_t *thread)
{
  UINT priority = 0U;

  CHECK(tx_thread_info_get(&thread->thread, TX_NULL, TX_NULL, TX_NULL, &priority, TX_NULL,
                           TX_NULL, TX_NULL, TX_NULL) == TX_SUCCESS);
  return priority;
}

static void x06(void)
{
  probe_t urgent = { NULL, 0 };
  probe_t lazy = { NULL, 0 };
  joiner_t joiners[2];
  inside_t inside = { NULL, true, true, true };
  sleeper_t sleeper = { false, false };
  rtosal_threadx_thread_t *t;
  rtosal_threadx_thread_t *slow;
  rtosal_threadx_thread_t *j1;
  rtosal_threadx_thread_t *j2;
  ULONG before;
  uint32_t count;

  /* the controller was made with tx_thread_create() */
  CHECK(rtosal_threadx_thread_self() == NULL);

  /* more urgent than its creator: runs inside create and finds itself at once */
  t = create(0, probe_entry, &urgent, 10U, "urgent");
  CHECK(t != NULL);
  CHECK(urgent.runs == 1);
  CHECK(urgent.self == t);
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(rtosal_threadx_thread_join(t)); /* again */
  CHECK(rtosal_threadx_thread_delete_static(t));

  /* from the pool, less urgent, no name: runs once the controller waits in join */
  before = pool_free();
  t = rtosal_threadx_thread_create_heap(&s_pool, HEAP_STACK_BYTES, probe_entry, &lazy, 20U, NULL);
  CHECK(t != NULL);
  CHECK(lazy.runs == 0);
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(lazy.runs == 1);
  CHECK(lazy.self == t);
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(rtosal_threadx_thread_delete_heap(t));
  CHECK(pool_free() == before);

  /* two joiners at once */
  s_gate = rtosal_threadx_wake_create_static(&s_gate_storage);
  CHECK(s_gate != NULL);
  slow = create(0, gate_entry, NULL, 20U, "slow");
  joiners[0].target = slow;
  joiners[0].joined = false;
  joiners[1] = joiners[0];
  j1 = create(1, joiner_entry, &joiners[0], 12U, "joiner 1");
  j2 = create(2, joiner_entry, &joiners[1], 12U, "joiner 2");
  CHECK((slow != NULL) && (j1 != NULL) && (j2 != NULL));
  (void)tx_thread_sleep(2U); /* slow now waits on the gate, the joiners in join */
  CHECK(!joiners[0].joined && !joiners[1].joined);
  rtosal_threadx_wake(s_gate);
  CHECK(rtosal_threadx_thread_join(j1));
  CHECK(rtosal_threadx_thread_join(j2));
  CHECK(joiners[0].joined && joiners[1].joined);
  CHECK(rtosal_threadx_thread_join(slow));
  CHECK(rtosal_threadx_thread_delete_static(j1));
  CHECK(rtosal_threadx_thread_delete_static(j2));
  CHECK(rtosal_threadx_thread_delete_static(slow));
  CHECK(rtosal_threadx_wake_delete_static(s_gate));

  /* set_priority, suspend and resume, delete of a running thread */
  s_ticker = 0U;
  t = create(3, ticker_entry, NULL, 20U, "ticker");
  CHECK(t != NULL);
  (void)tx_thread_sleep(3U);
  CHECK(s_ticker > 0U);
  CHECK(rtosal_threadx_thread_set_priority(t, 18U));
  CHECK(priority_of(t) == 18U);
  CHECK(!rtosal_threadx_thread_set_priority(t, (UINT)TX_MAX_PRIORITIES));
  CHECK(priority_of(t) == 18U);
  CHECK(rtosal_threadx_thread_suspend(t));
  count = s_ticker;
  (void)tx_thread_sleep(5U);
  CHECK(s_ticker == count);
  CHECK(rtosal_threadx_thread_resume(t));
  (void)tx_thread_sleep(5U);
  CHECK(s_ticker > count);
  CHECK(!rtosal_threadx_thread_resume(t)); /* not suspended: TX_RESUME_ERROR */
  CHECK(rtosal_threadx_thread_delete_static(t)); /* still running: stopped */
  count = s_ticker;
  (void)tx_thread_sleep(3U);
  CHECK(s_ticker == count);

  /* suspended while it waits, resumed before the wait ends: the resume cancels the pending
   * suspension (true: ThreadX's TX_SUSPEND_LIFTED) and the thread runs on once woken */
  s_gate = rtosal_threadx_wake_create_static(&s_gate_storage);
  CHECK(s_gate != NULL);
  sleeper.woken = false;
  sleeper.after = false;
  t = create(0, sleeper_entry, &sleeper, 10U, "sleeper"); /* more urgent: waits at once */
  CHECK(t != NULL);
  CHECK(rtosal_threadx_thread_suspend(t));
  CHECK(rtosal_threadx_thread_resume(t));
  rtosal_threadx_wake(s_gate);
  CHECK(sleeper.woken && sleeper.after);
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(rtosal_threadx_thread_delete_static(t));
  /* not resumed: it is suspended when its wait ends, and runs on after a resume */
  sleeper.woken = false;
  sleeper.after = false;
  t = create(0, sleeper_entry, &sleeper, 10U, "sleeper");
  CHECK(t != NULL);
  CHECK(rtosal_threadx_thread_suspend(t));
  rtosal_threadx_wake(s_gate);
  CHECK(!sleeper.after);
  CHECK(rtosal_threadx_thread_resume(t));
  CHECK(sleeper.woken && sleeper.after);
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(rtosal_threadx_thread_delete_static(t));
  CHECK(rtosal_threadx_wake_delete_static(s_gate));

  /* from inside: delete and join of itself are refused (storage reused after its delete) */
  t = create(0, inside_entry, &inside, 10U, "inside");
  CHECK(t != NULL);
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(inside.self == t);
  CHECK(!inside.delete_static);
  CHECK(!inside.delete_heap);
  CHECK(!inside.join);
  CHECK(rtosal_threadx_thread_delete_static(t));

  /* invalid arguments: NULL, nothing allocated */
  before = pool_free();
  CHECK(rtosal_threadx_thread_create_static(&s_t_storage[0], s_t_stack[0], 0U, probe_entry,
                                            &urgent, 10U, "zero") == NULL);
  CHECK(rtosal_threadx_thread_create_heap(&s_pool, 0U, probe_entry, &urgent, 10U, "zero") ==
        NULL);
  CHECK(rtosal_threadx_thread_create_static(&s_t_storage[0], NULL, STACK_BYTES, probe_entry,
                                            &urgent, 10U, "no stack") == NULL);
  CHECK(rtosal_threadx_thread_create_static(NULL, s_t_stack[0], STACK_BYTES, probe_entry,
                                            &urgent, 10U, "no storage") == NULL);
  CHECK(create(0, NULL, &urgent, 10U, "no entry") == NULL);
  CHECK(rtosal_threadx_thread_create_heap(&s_pool, HEAP_STACK_BYTES, NULL, &urgent, 10U,
                                          "no entry") == NULL);
  CHECK(create(0, probe_entry, &urgent, (UINT)TX_MAX_PRIORITIES, "priority") == NULL);
  CHECK(rtosal_threadx_thread_create_heap(&s_pool, HEAP_STACK_BYTES, probe_entry, &urgent,
                                          (UINT)TX_MAX_PRIORITIES, "priority") == NULL);
  CHECK(rtosal_threadx_thread_create_heap(NULL, HEAP_STACK_BYTES, probe_entry, &urgent, 10U,
                                          "no pool") == NULL);
  CHECK(pool_free() == before);
  CHECK(urgent.runs == 1);

  /* NULL handles */
  CHECK(!rtosal_threadx_thread_join(NULL));
  CHECK(!rtosal_threadx_thread_delete_static(NULL));
  CHECK(!rtosal_threadx_thread_delete_heap(NULL));
  CHECK(!rtosal_threadx_thread_set_priority(NULL, 10U));
  CHECK(!rtosal_threadx_thread_suspend(NULL));
  CHECK(!rtosal_threadx_thread_resume(NULL));
  printf("X06 threads: self, join, two joiners, priority, suspend and resume, delete\n");
}

/* ---- X07 the timed lock, the recursive mutex, semaphores ---------------------------------- */

typedef struct
{
  rtosal_threadx_mutex_t *mutex;
  bool locked;
  bool unlocked;
} holder_t;

typedef struct
{
  rtosal_threadx_recursive_mutex_t *mutex;
  bool got;
} trier_t;

typedef struct
{
  rtosal_threadx_semaphore_t *sem;
  bool given;
} giver_t;

static rtosal_threadx_mutex_t s_m_storage;
static rtosal_threadx_recursive_mutex_t s_r_storage;
static rtosal_threadx_semaphore_t s_b_storage;
static rtosal_threadx_semaphore_t s_b2_storage;

static void holder_entry(void *arg)
{
  holder_t *holder = (holder_t *)arg;

  holder->locked = rtosal_threadx_mutex_lock(holder->mutex, RTOSAL_WAIT_FOREVER);
  (void)rtosal_threadx_wait(s_gate, 10000U);
  holder->unlocked = rtosal_threadx_mutex_unlock(holder->mutex);
}

static void trier_entry(void *arg)
{
  trier_t *trier = (trier_t *)arg;

  trier->got = rtosal_threadx_recursive_mutex_lock(trier->mutex, RTOSAL_NO_WAIT);
  if (trier->got)
  {
    (void)rtosal_threadx_recursive_mutex_unlock(trier->mutex);
  }
}

static void giver_entry(void *arg)
{
  giver_t *giver = (giver_t *)arg;

  (void)tx_thread_sleep(5U);
  giver->given = rtosal_threadx_semaphore_give(giver->sem);
}

/* Another thread's lock without waiting, joined before going on. */
static bool other_gets(rtosal_threadx_recursive_mutex_t *mutex)
{
  trier_t trier = { NULL, false };
  rtosal_threadx_thread_t *t;

  trier.mutex = mutex;
  t = create(1, trier_entry, &trier, 10U, "trier");
  CHECK(t != NULL);
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(rtosal_threadx_thread_delete_static(t));
  return trier.got;
}

static void x07_mutex(void)
{
  holder_t holder = { NULL, false, false };
  rtosal_threadx_mutex_t *m;
  rtosal_threadx_thread_t *t;
  ULONG t0;
  ULONG took;

  m = rtosal_threadx_mutex_create_static(&s_m_storage);
  CHECK(m != NULL);
  s_gate = rtosal_threadx_wake_create_static(&s_gate_storage);
  CHECK(s_gate != NULL);
  holder.mutex = m;
  t = create(0, holder_entry, &holder, 20U, "holder");
  CHECK(t != NULL);
  (void)tx_thread_sleep(2U); /* the holder locks, then waits on the gate */
  CHECK(holder.locked);
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_mutex_lock(m, RTOSAL_NO_WAIT));
  CHECK((tx_time_get() - t0) <= 1U);
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_mutex_lock(m, 200U));
  took = tx_time_get() - t0;
  CHECK(took >= 18U);
  CHECK(!rtosal_threadx_mutex_unlock(m)); /* not the owner: TX_NOT_OWNED */
  rtosal_threadx_wake(s_gate);            /* the holder is less urgent: it runs once we wait */
  CHECK(rtosal_threadx_mutex_lock(m, RTOSAL_WAIT_FOREVER));
  CHECK(rtosal_threadx_mutex_unlock(m));
  CHECK(rtosal_threadx_thread_join(t)); /* its unlock handed us the mutex, then returned */
  CHECK(holder.unlocked);
  CHECK(rtosal_threadx_thread_delete_static(t));
  CHECK(rtosal_threadx_wake_delete_static(s_gate));

  /* the owner's second lock: a ThreadX mutex is recursive anyway */
  CHECK(rtosal_threadx_mutex_lock(m, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_mutex_lock(m, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_mutex_unlock(m));
  CHECK(rtosal_threadx_mutex_unlock(m));
  CHECK(!rtosal_threadx_mutex_unlock(m));
  CHECK(rtosal_threadx_lock(m, true));
  CHECK(rtosal_threadx_lock(m, false));
  CHECK(rtosal_threadx_mutex_delete_static(m));
  CHECK(!rtosal_threadx_mutex_lock(NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_threadx_mutex_unlock(NULL));
  printf("X07 timed lock: no wait, %lu ticks for 200 ms, forever until released\n",
         (unsigned long)took);
}

static void x07_recursive(void)
{
  rtosal_lock_fn_t hook = rtosal_threadx_recursive_lock;
  rtosal_threadx_recursive_mutex_t *r;
  ULONG before;

  r = rtosal_threadx_recursive_mutex_create_static(&s_r_storage);
  CHECK(r != NULL);
  CHECK(rtosal_threadx_recursive_mutex_lock(r, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_recursive_mutex_lock(r, 100U));
  CHECK(hook(r, true));
  CHECK(rtosal_threadx_recursive_mutex_unlock(r));
  CHECK(!other_gets(r));
  CHECK(hook(r, false));
  CHECK(!other_gets(r));
  CHECK(rtosal_threadx_recursive_mutex_unlock(r));
  CHECK(other_gets(r));
  CHECK(!rtosal_threadx_recursive_mutex_unlock(r)); /* nobody holds it now */
  CHECK(rtosal_threadx_recursive_mutex_delete_static(r));

  before = pool_free();
  r = rtosal_threadx_recursive_mutex_create_heap(&s_pool);
  CHECK(r != NULL);
  CHECK(hook(r, true));
  CHECK(hook(r, true));
  CHECK(hook(r, false));
  CHECK(hook(r, false));
  CHECK(rtosal_threadx_recursive_mutex_delete_heap(r));
  CHECK(pool_free() == before);

  CHECK(rtosal_threadx_recursive_mutex_create_static(NULL) == NULL);
  CHECK(rtosal_threadx_recursive_mutex_create_heap(NULL) == NULL);
  CHECK(!rtosal_threadx_recursive_mutex_delete_static(NULL));
  CHECK(!rtosal_threadx_recursive_mutex_delete_heap(NULL));
  CHECK(!rtosal_threadx_recursive_mutex_lock(NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_threadx_recursive_mutex_unlock(NULL));
  CHECK(!hook(NULL, true));
  printf("X07 recursive mutex: three deep, held until the third unlock\n");
}

static void x07_semaphores(void)
{
  giver_t giver = { NULL, false };
  rtosal_threadx_semaphore_t *b;
  rtosal_threadx_semaphore_t *c;
  rtosal_threadx_thread_t *t;
  ULONG before;
  ULONG t0;

  /* binary, in our memory */
  b = rtosal_threadx_semaphore_create_static(&s_b_storage, 1U, 0U);
  CHECK(b != NULL);
  CHECK(rtosal_threadx_semaphore_count(b) == 0U);
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_semaphore_take(b, RTOSAL_NO_WAIT));
  CHECK((tx_time_get() - t0) <= 1U);
  t0 = tx_time_get();
  CHECK(!rtosal_threadx_semaphore_take(b, 200U));
  CHECK((tx_time_get() - t0) >= 18U);
  CHECK(rtosal_threadx_semaphore_give(b));
  CHECK(rtosal_threadx_semaphore_count(b) == 1U);
  CHECK(!rtosal_threadx_semaphore_give(b)); /* at the max */
  CHECK(!rtosal_threadx_semaphore_give_from_isr(b));
  CHECK(rtosal_threadx_semaphore_take(b, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_semaphore_count(b) == 0U);
  CHECK(rtosal_threadx_semaphore_give_from_isr(b));
  CHECK(rtosal_threadx_semaphore_take(b, RTOSAL_WAIT_FOREVER));

  /* a taker woken by another thread's give */
  giver.sem = b;
  t = create(0, giver_entry, &giver, 20U, "giver");
  CHECK(t != NULL);
  t0 = tx_time_get();
  CHECK(rtosal_threadx_semaphore_take(b, RTOSAL_WAIT_FOREVER));
  CHECK((tx_time_get() - t0) >= 4U);
  CHECK(rtosal_threadx_thread_join(t));
  CHECK(giver.given);
  CHECK(rtosal_threadx_thread_delete_static(t));

  /* binary starting at 1; the largest max */
  CHECK(rtosal_threadx_semaphore_create_static(&s_b2_storage, 1U, 1U) == &s_b2_storage);
  CHECK(rtosal_threadx_semaphore_count(&s_b2_storage) == 1U);
  CHECK(rtosal_threadx_semaphore_delete_static(&s_b2_storage));
  CHECK(rtosal_threadx_semaphore_create_static(&s_b2_storage, 0xFFFFFFFFU, 0xFFFFFFFFU) ==
        &s_b2_storage);
  CHECK(rtosal_threadx_semaphore_count(&s_b2_storage) == 0xFFFFFFFFU);
  CHECK(!rtosal_threadx_semaphore_give(&s_b2_storage));
  CHECK(rtosal_threadx_semaphore_delete_static(&s_b2_storage));

  /* counting, from the pool */
  before = pool_free();
  c = rtosal_threadx_semaphore_create_heap(&s_pool, 3U, 2U);
  CHECK(c != NULL);
  CHECK(rtosal_threadx_semaphore_count(c) == 2U);
  CHECK(rtosal_threadx_semaphore_give(c));
  CHECK(rtosal_threadx_semaphore_count(c) == 3U);
  CHECK(!rtosal_threadx_semaphore_give(c));
  CHECK(rtosal_threadx_semaphore_take(c, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_semaphore_take(c, 100U));
  CHECK(rtosal_threadx_semaphore_take(c, RTOSAL_WAIT_FOREVER));
  CHECK(!rtosal_threadx_semaphore_take(c, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_semaphore_count(c) == 0U);
  CHECK(rtosal_threadx_semaphore_delete_heap(c));
  CHECK(pool_free() == before);

  /* invalid max and initial, NULLs: nothing allocated */
  CHECK(rtosal_threadx_semaphore_create_static(&s_b2_storage, 0U, 0U) == NULL);
  CHECK(rtosal_threadx_semaphore_create_static(&s_b2_storage, 2U, 3U) == NULL);
  CHECK(rtosal_threadx_semaphore_create_static(NULL, 1U, 0U) == NULL);
  CHECK(rtosal_threadx_semaphore_create_heap(&s_pool, 0U, 0U) == NULL);
  CHECK(rtosal_threadx_semaphore_create_heap(&s_pool, 1U, 2U) == NULL);
  CHECK(rtosal_threadx_semaphore_create_heap(NULL, 1U, 0U) == NULL);
  CHECK(pool_free() == before);
  CHECK(!rtosal_threadx_semaphore_give(NULL));
  CHECK(!rtosal_threadx_semaphore_give_from_isr(NULL));
  CHECK(!rtosal_threadx_semaphore_take(NULL, RTOSAL_NO_WAIT));
  CHECK(rtosal_threadx_semaphore_count(NULL) == 0U);
  CHECK(!rtosal_threadx_semaphore_delete_static(NULL));
  CHECK(!rtosal_threadx_semaphore_delete_heap(NULL));

  /* deleted: refused before ThreadX */
  CHECK(rtosal_threadx_semaphore_delete_static(b));
  CHECK(!rtosal_threadx_semaphore_give(b));
  CHECK(rtosal_threadx_semaphore_count(b) == 0U);
  CHECK(!rtosal_threadx_semaphore_delete_static(b));
  printf("X07 semaphores: binary and counting, in our memory and from the pool\n");
}

/* ---- The controller ----------------------------------------------------------------------- */

static VOID controller(ULONG input)
{
  rtosal_threadx_mutex_t *pool_mutex;
  rtosal_threadx_wake_t *pool_wake;

  (void)input;
  /* X01, made and refused in tx_application_define() */
  CHECK(s_init_static != NULL);
  CHECK(s_init_pool != NULL);
  CHECK(s_init_delete_static_refused);
  CHECK(s_init_delete_heap_refused);
  CHECK(s_init_queue != NULL);
  CHECK(s_init_queue_sent);
  CHECK(s_init_queue_wait_refused);
  CHECK(s_init_queue_delete_refused);
  CHECK(rtosal_threadx_queue_count(s_init_queue) == 1U);
  CHECK(s_init_thread != NULL);
  CHECK(s_init_thread_heap != NULL);
  CHECK(s_init_join_refused);
  CHECK(s_init_thread_delete_static_refused);
  CHECK(s_init_thread_delete_heap_refused);
  CHECK(s_init_set_priority_refused);
  CHECK(s_init_self_null);
  printf("X01 created in tx_application_define(); deletes, waits, join and priority refused\n");

  /* X02 */
  run_adders(rtosal_threadx_mutex_create_static(&s_mutex_storage), "a mutex in our memory");
  pool_mutex = rtosal_threadx_mutex_create_heap(&s_pool);
  run_adders(pool_mutex, "a mutex from the pool");

  /* X03 */
  wake_and_wait(rtosal_threadx_wake_create_static(&s_wake_storage), "in our memory");
  pool_wake = rtosal_threadx_wake_create_heap(&s_pool);
  wake_and_wait(pool_wake, "from the pool");

  x04(pool_mutex, pool_wake);
  x05();
  x06();
  x07_mutex();
  x07_recursive();
  x07_semaphores();
  features_run(&s_pool, &s_checks, &s_failures); /* X09-X13 */

  printf("%d checks, %d failures\n", s_checks, s_failures);
  exit((s_failures == 0) ? 0 : 1);
}

static void count_entry(void *arg)
{
  int *runs = (int *)arg;

  *runs = *runs + 1;
}

void tx_application_define(void *first_unused_memory)
{
  uint32_t item = 0x1234U;

  (void)first_unused_memory;
  (void)tx_byte_pool_create(&s_pool, s_name_pool, s_pool_memory, (ULONG)sizeof(s_pool_memory));

  /* X01: creating is allowed here; deleting is not. */
  s_init_static = rtosal_threadx_mutex_create_static(&s_init_storage);
  s_init_pool = rtosal_threadx_mutex_create_heap(&s_pool);
  s_init_delete_static_refused = !rtosal_threadx_mutex_delete_static(s_init_static);
  s_init_delete_heap_refused = !rtosal_threadx_mutex_delete_heap(s_init_pool);

  /* a queue: a send without waiting works, one that would wait and the delete don't */
  s_init_queue = rtosal_threadx_queue_create_static(&s_init_queue_storage, s_init_queue_buf,
                                                    (uint32_t)sizeof(uint32_t), 2U);
  s_init_queue_sent = rtosal_threadx_queue_send(s_init_queue, &item, RTOSAL_NO_WAIT);
  s_init_queue_wait_refused = !rtosal_threadx_queue_send(s_init_queue, &item, 10U);
  s_init_queue_delete_refused = !rtosal_threadx_queue_delete_static(s_init_queue);

  /* threads: created here, run once the scheduler starts; join, delete, set_priority refused */
  s_init_thread = rtosal_threadx_thread_create_static(
    &s_init_thread_storage, s_init_thread_stack, (uint32_t)sizeof(s_init_thread_stack),
    count_entry, &s_init_thread_runs, 25U, "init static");
  s_init_thread_heap = rtosal_threadx_thread_create_heap(&s_pool, HEAP_STACK_BYTES, count_entry,
                                                         &s_init_thread_runs, 25U, "init heap");
  s_init_join_refused = !rtosal_threadx_thread_join(s_init_thread);
  s_init_thread_delete_static_refused = !rtosal_threadx_thread_delete_static(s_init_thread);
  s_init_thread_delete_heap_refused = !rtosal_threadx_thread_delete_heap(s_init_thread_heap);
  s_init_set_priority_refused = !rtosal_threadx_thread_set_priority(s_init_thread, 20U);
  s_init_self_null = (rtosal_threadx_thread_self() == NULL);

  features_define(&s_pool); /* X09-X13's objects made here */

  (void)tx_thread_create(&s_ctrl, s_name_ctrl, controller, 0U, s_stack_ctrl, STACK_BYTES,
                         CTRL_PRIORITY, CTRL_PRIORITY, TX_NO_TIME_SLICE, TX_AUTO_START);
}

int main(void)
{
  printf("OpenRTOSAL ThreadX tests (%s, Linux port)\n", RTOSAL_VERSION);
  tx_kernel_enter();
  return 1; /* tx_kernel_enter() doesn't return: the controller exits */
}
