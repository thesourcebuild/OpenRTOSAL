/* OpenRTOSAL's FreeRTOS adapter on FreeRTOS's POSIX port: the helpers and the adapter under
 * real FreeRTOS tasks. Only the controller task prints.
 * F01 rtosal_freertos_wake_self() is NULL before the scheduler starts.
 * F02 the lock excludes: two tasks add under a mutex from
 *     rtosal_freertos_mutex_create_static(), then under one from
 *     rtosal_freertos_mutex_create_heap(); the totals are exact, every call true.
 * F03 a wake from another task ends a long wait early; with no wake the wait times out.
 * F04 delete_static and delete_heap; NULL storage and handles.
 * F05 queues, static and heap: sizes, FIFO order, full and empty with each kind of timeout,
 *     a receive woken by another task's send, a producer task, peek, count, reset, the queue
 *     wake (and its full-queue drop), NULL handles and items; the _from_isr calls inside a
 *     critical section with no task blocked on the queue (this port's "from ISR" mask does
 *     nothing, the critical section keeps the tick away: it checks the copy and the
 *     bookkeeping; the yield and real interrupts are board checks).
 * F06 threads: in main() before the scheduler self() is NULL and join, delete and
 *     set_priority refuse; then static and heap threads, the entry's argument, join twice,
 *     two joiners, self() (inside, and NULL in a task OpenRTOSAL didn't create), a thread of
 *     higher priority that runs inside the create call, set_priority, suspend and resume,
 *     delete of a thread that hasn't ended (its record then serves a new thread; a record in
 *     use is refused), delete and join from inside, the stack and priority checks, NULL
 *     handles.
 * F07 the timed lock (held by another thread), the owner's second lock, an unlock nobody
 *     holds; recursive mutexes (depth, a non-owner's lock and unlock, the hook, a timed lock);
 *     semaphores, binary and counting, static and heap. Built with
 *     INCLUDE_xSemaphoreGetMutexHolder=1 (the second build) it also checks that an unlock of
 *     a plain mutex another task holds returns false, and that a binary semaphore used as the
 *     lock still unlocks.
 * F08 time: the internal time-math helpers on synthetic inputs (16/32/64-bit ticks, overflow
 *     counts, rates; this port's 64-bit ticks never wrap: the Pico app has the real 32-bit
 *     wrap), time_ms, time_ms64 and the _from_isr one against the tick count and a delay.
 * F09 event flags, static and heap: set, clear, get, any/all/clear waits, a timeout, a waiter
 *     woken by another thread (and not by other bits), the set from an interrupt (deferred to
 *     the timer task), argument checks.
 * F10 timers, static and heap: created stopped, a one-shot fires once with its argument, a
 *     periodic one repeats, stop (the count stops one period after it), restart, set_period
 *     (running restarts, stopped stays; a one-shot that has fired stays inactive), delete
 *     from below the timer task (true at once) and from above it: false until the timer task
 *     has run the DELETE and the marker, with a full timer queue and a queue with one slot.
 * F11 thread flags: in an OpenRTOSAL thread (no-wait cases, the same bits waited twice, an
 *     ALL | CLEAR poll with half the bits leaving them set, clear, a timeout, separate from
 *     the wake), waits woken by another task and from an interrupt, a task OpenRTOSAL didn't
 *     create refused.
 * F12 memory pools, static and heap: alloc to empty, NULL with no wait and after a timeout,
 *     every block aligned and in place, foreign and misaligned pointers refused, an alloc
 *     woken by a free, the _from_isr calls, the creation checks.
 * F13 threads nobody joins: they run with their argument, see self() NULL, and end with
 *     vTaskDelete(NULL); a NULL entry, configMAX_PRIORITIES, a stack of 0 or of part of a
 *     StackType_t refused; built with a 16-bit configSTACK_DEPTH_TYPE (the third build), a
 *     stack of 65536 words is refused rather than cut short.
 * F14 calloc and free: zeroed, 0 counts and sizes, products above 32 bits, free(NULL).
 * F15 sleep: 0 calls nothing (run with the scheduler suspended, where vTaskDelay() would
 *     assert); 50 ms takes at least 50 ticks.
 * F16 the scheduler: not running in main() before the start, running in a task and while
 *     suspended; a start from a task returns false at once; main() starts the scheduler
 *     with rtosal_freertos_scheduler_start(), which returns false after
 *     vTaskEndScheduler(). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "rtosal_freertos.h"
#include "time_math_cases.h"

#if !RTOSAL_FREERTOS_HAS_TIMER_HEAP || !RTOSAL_FREERTOS_HAS_THREAD_FLAGS ||                       \
    !RTOSAL_FREERTOS_HAS_EVENT_FLAGS_FROM_ISR || !RTOSAL_FREERTOS_HAS_POOL_HEAP ||                \
    !RTOSAL_FREERTOS_HAS_TIME_MS64
#error "This test needs timers, thread flags, event flags and pools: see FreeRTOSConfig.h"
#endif
#if !RTOSAL_FREERTOS_HAS_THREAD_DETACHED || !RTOSAL_FREERTOS_HAS_CALLOC ||                        \
    !RTOSAL_FREERTOS_HAS_SLEEP || !RTOSAL_FREERTOS_HAS_SCHEDULER
#error "This test needs detached threads, calloc, sleep and the scheduler: see FreeRTOSConfig.h"
#endif

#define ADDS 20000L
#define QLEN 4U
#define PRODUCED 200U
#define STACK_WORDS ((uint32_t)configMINIMAL_STACK_SIZE)
#define STACK_BYTES ((uint32_t)sizeof(StackType_t) * STACK_WORDS)
#define RECORDS 4

/* What a test thread saw and did; the controller reads it after joining the thread. */
typedef struct
{
  volatile int ran;               /* the entry's progress */
  bool heap;                      /* made by create_heap: it deletes itself with delete_heap */
  void *arg_seen;                 /* the argument the entry got */
  rtosal_freertos_thread_t *self; /* rtosal_freertos_thread_self() inside */
  bool join_self;                 /* join of itself inside (must be false) */
  bool delete_self;               /* delete of itself inside (must be false) */
  bool set_own;                   /* set_priority(self()) inside */
  bool result;                    /* a helper's first result */
  bool result2;                   /* its second */
  uint32_t wait_ms;               /* a helper's timeout or delay */
  TickType_t took;                /* how long its timed call took */
  uint32_t bits;                  /* the bits a flag wait waits for */
  uint32_t mode;                  /* its mode */
  uint32_t got;                   /* what it got */
  uint32_t after;                 /* the flags after it */
  void *ptr;                      /* a block it allocated */
  int fails;                      /* checks failed inside the thread */
  int fail_line;                  /* the first one's line */
} tstate_t;

/* A check inside a test thread (only the controller prints): counted in st. */
#define TCHECK(st, cond)                                                                          \
  do                                                                                              \
  {                                                                                               \
    if (!(cond))                                                                                  \
    {                                                                                             \
      if ((st)->fails == 0)                                                                       \
      {                                                                                           \
        (st)->fail_line = (int)__LINE__;                                                          \
      }                                                                                           \
      (st)->fails++;                                                                              \
    }                                                                                             \
  } while (0)

static int s_checks;
static int s_failures;
static rtosal_freertos_mutex_t s_storage;
static SemaphoreHandle_t s_mutex;
static volatile long s_counter;
static volatile int s_lock_false;
static volatile int s_adders_done;
static TaskHandle_t s_waiter;

static StaticSemaphore_t s_gate_buf;
static SemaphoreHandle_t s_gate;     /* a raw binary semaphore the test threads wait on */
static StaticSemaphore_t s_finished_buf;
static SemaphoreHandle_t s_finished; /* given by the F05 tasks when they are done */
static QueueHandle_t s_queue;
static volatile int s_flag;
static volatile int s_count;

static rtosal_freertos_queue_t s_qcb;
static uint8_t s_qbuf[QLEN * sizeof(uint32_t)];

static rtosal_freertos_thread_t s_rec[RECORDS];
static StackType_t s_stack[RECORDS][STACK_WORDS];
static rtosal_freertos_thread_t *s_target;
static rtosal_freertos_thread_t *s_pre;
static tstate_t s_pre_state;

static rtosal_freertos_mutex_t s_mstore;
static rtosal_freertos_recursive_mutex_t s_rstore;
static rtosal_freertos_semaphore_t s_sstore[2];
static SemaphoreHandle_t s_sem;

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

/* ---- F02, F03 ----------------------------------------------------------------------------- */

static void adder(void *arg)
{
  long i;

  (void)arg;
  for (i = 0; i < ADDS; i++)
  {
    if (rtosal_freertos_lock(s_mutex, true))
    {
      s_counter = s_counter + 1;
      if ((i % 1000L) == 0L)
      {
        taskYIELD(); /* let the other one contend while it is held */
      }
      if (!rtosal_freertos_lock(s_mutex, false))
      {
        s_lock_false = s_lock_false + 1;
      }
    }
    else
    {
      s_lock_false = s_lock_false + 1;
    }
  }
  taskENTER_CRITICAL();
  s_adders_done = s_adders_done + 1;
  taskEXIT_CRITICAL();
  vTaskDelete(NULL);
}

static void run_adders(SemaphoreHandle_t mutex, const char *which)
{
  s_mutex = mutex;
  s_counter = 0;
  s_lock_false = 0;
  s_adders_done = 0;
  CHECK(mutex != NULL);
  (void)xTaskCreate(adder, "add1", configMINIMAL_STACK_SIZE, NULL, 1, NULL);
  (void)xTaskCreate(adder, "add2", configMINIMAL_STACK_SIZE, NULL, 1, NULL);
  while (s_adders_done < 2)
  {
    vTaskDelay(1); /* test code: waits for the adders */
  }
  CHECK(s_counter == 2L * ADDS);
  CHECK(s_lock_false == 0);
  printf("F02 %ld adds (%s)\n", (long)s_counter, which);
}

static void waker(void *arg)
{
  (void)arg;
  vTaskDelay(pdMS_TO_TICKS(50));
  rtosal_freertos_wake(s_waiter);
  vTaskDelete(NULL);
}

/* ---- F05 queues --------------------------------------------------------------------------- */

static void sender_task(void *arg) /* sends 42 after 50 ms */
{
  uint32_t v = 42U;

  (void)arg;
  vTaskDelay(pdMS_TO_TICKS(50));
  s_flag = rtosal_freertos_queue_send(s_queue, &v, RTOSAL_NO_WAIT) ? 1 : 0;
  (void)xSemaphoreGive(s_finished);
  vTaskDelete(NULL);
}

static void producer_task(void *arg) /* sends 1..PRODUCED, waiting for room as long as needed */
{
  uint32_t i;
  int failed = 0;

  (void)arg;
  for (i = 1U; i <= PRODUCED; i++)
  {
    if (!rtosal_freertos_queue_send(s_queue, &i, RTOSAL_WAIT_FOREVER))
    {
      failed++;
    }
  }
  s_flag = failed;
  (void)xSemaphoreGive(s_finished);
  vTaskDelete(NULL);
}

static void run_queue(QueueHandle_t q, const char *which)
{
  rtosal_freertos_queue_wake_t wake;
  uint32_t wake_item = 0xA5A5U;
  uint32_t v;
  uint32_t i;
  uint32_t sum;
  bool in_order;
  bool isr_ok;
  bool isr_full;
  bool isr_null;
  TickType_t t0;
  TickType_t took;

  CHECK(q != NULL);
  s_queue = q;

  /* empty */
  CHECK(rtosal_freertos_queue_count(q) == 0U);
  CHECK(!rtosal_freertos_queue_receive(q, &v, RTOSAL_NO_WAIT));
  CHECK(!rtosal_freertos_queue_peek(q, &v));

  /* full: FIFO, each kind of timeout */
  for (i = 1U; i <= QLEN; i++)
  {
    CHECK(rtosal_freertos_queue_send(q, &i, RTOSAL_NO_WAIT));
  }
  CHECK(rtosal_freertos_queue_count(q) == QLEN);
  v = 99U;
  t0 = xTaskGetTickCount();
  CHECK(!rtosal_freertos_queue_send(q, &v, RTOSAL_NO_WAIT));
  took = xTaskGetTickCount() - t0;
  CHECK(took <= 1U);
  t0 = xTaskGetTickCount();
  CHECK(!rtosal_freertos_queue_send(q, &v, 200U));
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(199));
  v = 0U;
  CHECK(rtosal_freertos_queue_peek(q, &v));
  CHECK(v == 1U);
  CHECK(rtosal_freertos_queue_count(q) == QLEN); /* peek leaves it */
  for (i = 1U; i <= QLEN; i++)
  {
    v = 0U;
    CHECK(rtosal_freertos_queue_receive(q, &v, RTOSAL_NO_WAIT));
    CHECK(v == i);
  }
  t0 = xTaskGetTickCount();
  CHECK(!rtosal_freertos_queue_receive(q, &v, 200U));
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(199));

  /* reset */
  CHECK(rtosal_freertos_queue_send(q, &i, RTOSAL_NO_WAIT));
  CHECK(rtosal_freertos_queue_send(q, &i, RTOSAL_NO_WAIT));
  CHECK(rtosal_freertos_queue_reset(q));
  CHECK(rtosal_freertos_queue_count(q) == 0U);

  /* NULL items */
  CHECK(!rtosal_freertos_queue_send(q, NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_freertos_queue_send(q, NULL, RTOSAL_WAIT_FOREVER));
  CHECK(!rtosal_freertos_queue_send_from_isr(q, NULL));
  CHECK(!rtosal_freertos_queue_receive(q, NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_freertos_queue_receive(q, NULL, RTOSAL_WAIT_FOREVER));
  CHECK(!rtosal_freertos_queue_peek(q, NULL));
  CHECK(rtosal_freertos_queue_count(q) == 0U);

  /* the queue wake: posts its item, drops it when full, nothing for NULLs */
  wake.queue = q;
  wake.item = &wake_item;
  rtosal_freertos_queue_wake(&wake);
  CHECK(rtosal_freertos_queue_count(q) == 1U);
  v = 0U;
  CHECK(rtosal_freertos_queue_receive(q, &v, RTOSAL_NO_WAIT));
  CHECK(v == wake_item);
  for (i = 0U; i <= QLEN; i++)
  {
    rtosal_freertos_queue_wake(&wake); /* the last one finds it full */
  }
  CHECK(rtosal_freertos_queue_count(q) == QLEN);
  CHECK(rtosal_freertos_queue_reset(q));
  rtosal_freertos_queue_wake(NULL);
  wake.item = NULL;
  rtosal_freertos_queue_wake(&wake);
  wake.item = &wake_item;
  wake.queue = NULL;
  rtosal_freertos_queue_wake(&wake);
  CHECK(rtosal_freertos_queue_count(q) == 0U);

  /* from an interrupt: in a critical section, with no task blocked on the queue */
  wake.queue = q;
  v = 7U;
  taskENTER_CRITICAL();
  isr_ok = rtosal_freertos_queue_send_from_isr(q, &v);
  rtosal_freertos_queue_wake_from_isr(&wake);
  for (i = 2U; i < QLEN; i++)
  {
    isr_ok = isr_ok && rtosal_freertos_queue_send_from_isr(q, &v);
  }
  isr_full = !rtosal_freertos_queue_send_from_isr(q, &v);
  rtosal_freertos_queue_wake_from_isr(&wake); /* full: dropped */
  rtosal_freertos_queue_wake_from_isr(NULL);
  isr_null = !rtosal_freertos_queue_send_from_isr(NULL, &v);
  taskEXIT_CRITICAL();
  CHECK(isr_ok);
  CHECK(isr_full);
  CHECK(isr_null);
  CHECK(rtosal_freertos_queue_count(q) == QLEN);
  CHECK(rtosal_freertos_queue_receive(q, &v, RTOSAL_NO_WAIT) && (v == 7U));
  CHECK(rtosal_freertos_queue_receive(q, &v, RTOSAL_NO_WAIT) && (v == wake_item));
  CHECK(rtosal_freertos_queue_reset(q));

  /* a receive waiting forever, woken by another task's send */
  s_flag = 0;
  (void)xTaskCreate(sender_task, "sender", configMINIMAL_STACK_SIZE, NULL, 2, NULL);
  t0 = xTaskGetTickCount();
  v = 0U;
  CHECK(rtosal_freertos_queue_receive(q, &v, RTOSAL_WAIT_FOREVER));
  took = xTaskGetTickCount() - t0;
  CHECK(v == 42U);
  CHECK(took >= pdMS_TO_TICKS(45));
  CHECK(xSemaphoreTake(s_finished, portMAX_DELAY) == pdTRUE);
  CHECK(s_flag == 1);

  /* a producer task against this one: every item, in order */
  s_flag = -1;
  sum = 0U;
  in_order = true;
  (void)xTaskCreate(producer_task, "producer", configMINIMAL_STACK_SIZE, NULL, 1, NULL);
  for (i = 1U; i <= PRODUCED; i++)
  {
    v = 0U;
    if (!rtosal_freertos_queue_receive(q, &v, RTOSAL_WAIT_FOREVER) || (v != i))
    {
      in_order = false;
    }
    sum += v;
  }
  CHECK(xSemaphoreTake(s_finished, portMAX_DELAY) == pdTRUE);
  CHECK(s_flag == 0);
  CHECK(in_order);
  CHECK(sum == (PRODUCED * (PRODUCED + 1U)) / 2U);
  CHECK(rtosal_freertos_queue_count(q) == 0U);
  printf("F05 queue (%s): %u items from a producer task, sum %u\n", which, (unsigned)PRODUCED,
         (unsigned)sum);
}

static void test_queues(void)
{
  QueueHandle_t q;
  QueueHandle_t h;
  uint32_t v = 1U;

  /* sizes and NULL memory: NULL, nothing allocated */
  CHECK(rtosal_freertos_queue_create_static(NULL, s_qbuf, sizeof(uint32_t), QLEN) == NULL);
  CHECK(rtosal_freertos_queue_create_static(&s_qcb, NULL, sizeof(uint32_t), QLEN) == NULL);
  CHECK(rtosal_freertos_queue_create_static(&s_qcb, s_qbuf, 0U, QLEN) == NULL);
  CHECK(rtosal_freertos_queue_create_static(&s_qcb, s_qbuf, sizeof(uint32_t), 0U) == NULL);
  CHECK(rtosal_freertos_queue_create_static(&s_qcb, s_qbuf, 0x10000U, 0x10000U) == NULL);
  CHECK(rtosal_freertos_queue_create_heap(0U, QLEN) == NULL);
  CHECK(rtosal_freertos_queue_create_heap(sizeof(uint32_t), 0U) == NULL);
  CHECK(rtosal_freertos_queue_create_heap(0x10000U, 0x10000U) == NULL);

  q = rtosal_freertos_queue_create_static(&s_qcb, s_qbuf, sizeof(uint32_t), QLEN);
  run_queue(q, "static");
  h = rtosal_freertos_queue_create_heap(sizeof(uint32_t), QLEN);
  run_queue(h, "heap");
  CHECK(rtosal_freertos_queue_delete_static(q));
  CHECK(rtosal_freertos_queue_delete_heap(h));

  /* NULL handles */
  CHECK(!rtosal_freertos_queue_send(NULL, &v, RTOSAL_NO_WAIT));
  CHECK(!rtosal_freertos_queue_receive(NULL, &v, RTOSAL_NO_WAIT));
  CHECK(!rtosal_freertos_queue_peek(NULL, &v));
  CHECK(rtosal_freertos_queue_count(NULL) == 0U);
  CHECK(!rtosal_freertos_queue_reset(NULL));
  CHECK(!rtosal_freertos_queue_delete_static(NULL));
  CHECK(!rtosal_freertos_queue_delete_heap(NULL));
}

/* ---- F06 threads -------------------------------------------------------------------------- */

static void entry_record(void *arg) /* records what it sees, then ends */
{
  tstate_t *st = (tstate_t *)arg;

  st->arg_seen = arg;
  st->self = rtosal_freertos_thread_self();
  st->join_self = rtosal_freertos_thread_join(st->self);
  st->delete_self = st->heap ? rtosal_freertos_thread_delete_heap(st->self)
                             : rtosal_freertos_thread_delete_static(st->self);
  st->ran = st->ran + 1;
}

static void entry_high(void *arg) /* created above its creator: runs inside the create call */
{
  tstate_t *st = (tstate_t *)arg;

  st->self = rtosal_freertos_thread_self();
  st->set_own = rtosal_freertos_thread_set_priority(st->self, 3U);
  st->ran = 1;
}

static void entry_gate(void *arg) /* ends once the gate is given */
{
  tstate_t *st = (tstate_t *)arg;

  st->result = (xSemaphoreTake(s_gate, portMAX_DELAY) == pdTRUE);
  st->ran = st->ran + 1;
}

static void entry_joiner(void *arg) /* joins s_target */
{
  tstate_t *st = (tstate_t *)arg;

  st->ran = 1;
  st->result = rtosal_freertos_thread_join(s_target);
  st->ran = 2;
}

static void entry_counter(void *arg) /* never ends: counts the gates it takes */
{
  (void)arg;
  for (;;)
  {
    if (xSemaphoreTake(s_gate, portMAX_DELAY) == pdTRUE)
    {
      s_count = s_count + 1;
    }
  }
}

/* Creates a thread in record r for entry(st), at priority, then joins and deletes it. */
static void run_thread(int r, rtosal_thread_fn_t entry, tstate_t *st, UBaseType_t priority)
{
  rtosal_freertos_thread_t *t;

  t = rtosal_freertos_thread_create_static(&s_rec[r], s_stack[r], STACK_BYTES, entry, st,
                                           priority, "helper");
  CHECK(t != NULL);
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));
}

static void test_threads(void)
{
  rtosal_freertos_thread_t *t;
  rtosal_freertos_thread_t *j1;
  rtosal_freertos_thread_t *j2;
  tstate_t st;
  tstate_t sj1;
  tstate_t sj2;
  int counted;

  /* the thread made in main() before the scheduler */
  CHECK(rtosal_freertos_thread_join(s_pre));
  CHECK(rtosal_freertos_thread_join(s_pre)); /* again: true again */
  CHECK(s_pre_state.ran == 1);
  CHECK(s_pre_state.self == s_pre);
  CHECK(!s_pre_state.join_self);
  CHECK(!s_pre_state.delete_self);
  CHECK(rtosal_freertos_thread_delete_static(s_pre));
  CHECK(rtosal_freertos_thread_self() == NULL); /* a task OpenRTOSAL didn't create */

  /* the checks before anything is created */
  memset(&st, 0, sizeof(st));
  CHECK(rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], 0U, entry_record, &st, 1U,
                                             "z") == NULL);
  CHECK(rtosal_freertos_thread_create_heap(0U, entry_record, &st, 1U, "z") == NULL);
  CHECK(rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], STACK_BYTES - 1U,
                                             entry_record, &st, 1U, "z") == NULL);
  CHECK(rtosal_freertos_thread_create_heap(STACK_BYTES + 1U, entry_record, &st, 1U, "z") ==
        NULL);
  CHECK(rtosal_freertos_thread_create_static(NULL, s_stack[1], STACK_BYTES, entry_record, &st,
                                             1U, "z") == NULL);
  CHECK(rtosal_freertos_thread_create_static(&s_rec[1], NULL, STACK_BYTES, entry_record, &st,
                                             1U, "z") == NULL);
  CHECK(rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], STACK_BYTES, NULL, &st, 1U,
                                             "z") == NULL);
  CHECK(rtosal_freertos_thread_create_heap(STACK_BYTES, NULL, &st, 1U, "z") == NULL);
  CHECK(rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], STACK_BYTES, entry_record,
                                             &st, configMAX_PRIORITIES, "z") == NULL);
  CHECK(rtosal_freertos_thread_create_heap(STACK_BYTES, entry_record, &st,
                                           configMAX_PRIORITIES, "z") == NULL);
  CHECK(st.ran == 0);

  /* static: the entry gets its argument and sees itself; join twice; join and delete of
   * itself refused */
  memset(&st, 0, sizeof(st));
  t = rtosal_freertos_thread_create_static(&s_rec[0], s_stack[0], STACK_BYTES, entry_record,
                                           &st, 1U, "static");
  CHECK(t != NULL);
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(st.ran == 1);
  CHECK(st.arg_seen == &st);
  CHECK(st.self == t);
  CHECK(!st.join_self);
  CHECK(!st.delete_self);
  CHECK(rtosal_freertos_thread_delete_static(t));

  /* heap, no name */
  memset(&st, 0, sizeof(st));
  st.heap = true;
  t = rtosal_freertos_thread_create_heap(STACK_BYTES, entry_record, &st, 1U, NULL);
  CHECK(t != NULL);
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(st.ran == 1);
  CHECK(st.self == t);
  CHECK(!st.join_self);
  CHECK(!st.delete_self);
  CHECK(rtosal_freertos_thread_delete_heap(t));

  /* above its creator: it runs inside the create call, finds itself, sets its priority */
  memset(&st, 0, sizeof(st));
  t = rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], STACK_BYTES, entry_high, &st,
                                           3U, "high");
  CHECK(st.ran == 1); /* already set when the create call returned */
  CHECK(st.self == t);
  CHECK(st.set_own);
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));

  /* two joiners, one static and one heap, wait for a thread that waits for the gate */
  memset(&st, 0, sizeof(st));
  memset(&sj1, 0, sizeof(sj1));
  memset(&sj2, 0, sizeof(sj2));
  s_target = rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], STACK_BYTES, entry_gate,
                                                  &st, 1U, "target");
  CHECK(s_target != NULL);
  j1 = rtosal_freertos_thread_create_static(&s_rec[2], s_stack[2], STACK_BYTES, entry_joiner,
                                            &sj1, 2U, "joiner1");
  j2 = rtosal_freertos_thread_create_heap(STACK_BYTES, entry_joiner, &sj2, 2U, "joiner2");
  CHECK((j1 != NULL) && (j2 != NULL));
  CHECK((sj1.ran == 1) && (sj2.ran == 1)); /* both waiting in join */
  CHECK(st.ran == 0);
  (void)xSemaphoreGive(s_gate);
  CHECK(rtosal_freertos_thread_join(j1));
  CHECK(rtosal_freertos_thread_join(j2));
  CHECK((sj1.ran == 2) && (sj2.ran == 2));
  CHECK(sj1.result && sj2.result);
  CHECK(st.result && (st.ran == 1));
  CHECK(rtosal_freertos_thread_join(s_target)); /* later joins return too */
  CHECK(rtosal_freertos_thread_delete_static(j1));
  CHECK(rtosal_freertos_thread_delete_heap(j2));
  CHECK(rtosal_freertos_thread_delete_static(s_target));

  /* set_priority: a thread below this one doesn't run until raised above it */
  memset(&st, 0, sizeof(st));
  t = rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], STACK_BYTES, entry_record,
                                           &st, 0U, "low");
  CHECK(t != NULL);
  CHECK(st.ran == 0);
  CHECK(!rtosal_freertos_thread_set_priority(t, configMAX_PRIORITIES));
  CHECK(st.ran == 0);
  CHECK(rtosal_freertos_thread_set_priority(t, 2U)); /* it runs inside this call */
  CHECK(st.ran == 1);
  CHECK(!rtosal_freertos_thread_set_priority(NULL, 1U));
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));

  /* suspend and resume a thread that waits for the gate */
  s_count = 0;
  t = rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], STACK_BYTES, entry_counter,
                                           NULL, 2U, "counter");
  CHECK(t != NULL);
  CHECK(rtosal_freertos_thread_suspend(t));
  (void)xSemaphoreGive(s_gate);
  counted = s_count;
  CHECK(counted == 0); /* suspended: it didn't run though it is above this one */
  CHECK(rtosal_freertos_thread_resume(t));
  counted = s_count;
  CHECK(counted == 1); /* it ran inside the resume */
  CHECK(rtosal_freertos_thread_resume(t)); /* not suspended: true, nothing done */
  counted = s_count;
  CHECK(counted == 1);
  CHECK(!rtosal_freertos_thread_suspend(NULL));
  CHECK(!rtosal_freertos_thread_resume(NULL));
  memset(&st, 0, sizeof(st));
  CHECK(rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], STACK_BYTES, entry_record,
                                             &st, 1U, "again") == NULL); /* its record in use */
  CHECK(st.ran == 0);

  /* delete of a thread that hasn't ended stops it; its memory serves a new thread at once */
  CHECK(rtosal_freertos_thread_delete_static(t));
  memset(&st, 0, sizeof(st));
  t = rtosal_freertos_thread_create_static(&s_rec[1], s_stack[1], STACK_BYTES, entry_record,
                                           &st, 1U, "reused");
  CHECK(t != NULL);
  CHECK(rtosal_freertos_thread_join(t));
  CHECK((st.ran == 1) && (st.self == t));
  CHECK(rtosal_freertos_thread_delete_static(t));

  /* NULL handles */
  CHECK(!rtosal_freertos_thread_join(NULL));
  CHECK(!rtosal_freertos_thread_delete_static(NULL));
  CHECK(!rtosal_freertos_thread_delete_heap(NULL));
  printf("F06 threads: static, heap, two joiners, priorities, suspend, resume, delete\n");
}

/* ---- F07 mutexes, recursive mutexes, semaphores ------------------------------------------- */

static void entry_holder(void *arg) /* locks s_mutex, waits for the gate, then unlocks */
{
  tstate_t *st = (tstate_t *)arg;

  st->result = rtosal_freertos_mutex_lock(s_mutex, RTOSAL_WAIT_FOREVER);
  st->ran = 1;
  (void)xSemaphoreTake(s_gate, portMAX_DELAY);
  if (st->wait_ms != 0U)
  {
    vTaskDelay(pdMS_TO_TICKS(st->wait_ms));
  }
  st->result2 = rtosal_freertos_mutex_unlock(s_mutex);
  st->ran = 2;
}

static void entry_probe(void *arg) /* tries the recursive s_mutex another thread holds */
{
  tstate_t *st = (tstate_t *)arg;
  TickType_t t0 = xTaskGetTickCount();

  st->result = rtosal_freertos_recursive_mutex_lock(s_mutex, st->wait_ms);
  st->took = xTaskGetTickCount() - t0;
  st->result2 = rtosal_freertos_recursive_mutex_unlock(s_mutex); /* false unless locked here */
  st->ran = 1;
}

static void entry_giver(void *arg) /* gives s_sem after wait_ms */
{
  tstate_t *st = (tstate_t *)arg;

  vTaskDelay(pdMS_TO_TICKS(st->wait_ms));
  st->result = rtosal_freertos_semaphore_give(s_sem);
  st->ran = 1;
}

#if (configUSE_MUTEXES == 1) && (INCLUDE_xSemaphoreGetMutexHolder == 1)
static void entry_unlock(void *arg) /* unlocks the lock s_mutex through the hook */
{
  tstate_t *st = (tstate_t *)arg;

  st->result = rtosal_freertos_lock(s_mutex, false);
  st->ran = 1;
}
#endif

static void test_timed_lock(void)
{
  rtosal_freertos_thread_t *t;
  tstate_t st;
  TickType_t t0;
  TickType_t took;

  s_mutex = rtosal_freertos_mutex_create_static(&s_mstore);
  CHECK(s_mutex != NULL);
  memset(&st, 0, sizeof(st));
  st.wait_ms = 50U;
  t = rtosal_freertos_thread_create_static(&s_rec[3], s_stack[3], STACK_BYTES, entry_holder,
                                           &st, 2U, "holder");
  CHECK(t != NULL);
  CHECK(st.result && (st.ran == 1)); /* it holds the mutex and waits for the gate */
  t0 = xTaskGetTickCount();
  CHECK(!rtosal_freertos_mutex_lock(s_mutex, RTOSAL_NO_WAIT));
  took = xTaskGetTickCount() - t0;
  CHECK(took <= 1U);
  t0 = xTaskGetTickCount();
  CHECK(!rtosal_freertos_mutex_lock(s_mutex, 200U));
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(199));
  (void)xSemaphoreGive(s_gate); /* it unlocks 50 ms later */
  t0 = xTaskGetTickCount();
  CHECK(rtosal_freertos_mutex_lock(s_mutex, RTOSAL_WAIT_FOREVER));
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(45));
  CHECK(st.result2);
  CHECK(!rtosal_freertos_mutex_lock(s_mutex, RTOSAL_NO_WAIT)); /* the owner again: false */
  CHECK(rtosal_freertos_mutex_unlock(s_mutex));
  CHECK(!rtosal_freertos_mutex_unlock(s_mutex)); /* nobody holds it */
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));
  CHECK(!rtosal_freertos_mutex_lock(NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_freertos_mutex_lock(NULL, RTOSAL_WAIT_FOREVER));
  CHECK(!rtosal_freertos_mutex_unlock(NULL));
  printf("F07 timed lock: refused at once and after %lu ticks, then held\n",
         (unsigned long)pdMS_TO_TICKS(200));

#if (configUSE_MUTEXES == 1) && (INCLUDE_xSemaphoreGetMutexHolder == 1)
  /* another task holds it: false, not FreeRTOS's assert */
  memset(&st, 0, sizeof(st));
  t = rtosal_freertos_thread_create_static(&s_rec[3], s_stack[3], STACK_BYTES, entry_holder,
                                           &st, 2U, "holder");
  CHECK(st.result && (st.ran == 1));
  CHECK(!rtosal_freertos_mutex_unlock(s_mutex));
  CHECK(!rtosal_freertos_lock(s_mutex, false));
  (void)xSemaphoreGive(s_gate);
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(st.result2); /* the holder's own unlock */
  CHECK(rtosal_freertos_thread_delete_static(t));
  CHECK(rtosal_freertos_mutex_delete_static(s_mutex));

  /* a binary semaphore used as the lock has no holder: it still unlocks, from any task */
  s_mutex = rtosal_freertos_semaphore_create_static(&s_sstore[0], 1U, 1U);
  CHECK(s_mutex != NULL);
  CHECK(rtosal_freertos_lock(s_mutex, true));
  CHECK(rtosal_freertos_lock(s_mutex, false));
  CHECK(rtosal_freertos_lock(s_mutex, true));
  memset(&st, 0, sizeof(st));
  run_thread(3, entry_unlock, &st, 2U);
  CHECK(st.result);
  CHECK(rtosal_freertos_semaphore_count(s_mutex) == 1U);
  CHECK(rtosal_freertos_semaphore_delete_static(s_mutex));
  printf("F07 holder check: another task's mutex refused, a binary semaphore unlocks\n");
#else
  CHECK(rtosal_freertos_mutex_delete_static(s_mutex));
#endif
}

static void test_recursive(void)
{
  rtosal_lock_fn_t hook = rtosal_freertos_recursive_lock;
  SemaphoreHandle_t h;
  tstate_t st;

  CHECK(rtosal_freertos_recursive_mutex_create_static(NULL) == NULL);
  s_mutex = rtosal_freertos_recursive_mutex_create_static(&s_rstore);
  CHECK(s_mutex != NULL);
  CHECK(rtosal_freertos_recursive_mutex_lock(s_mutex, RTOSAL_NO_WAIT));
  CHECK(rtosal_freertos_recursive_mutex_lock(s_mutex, 100U));
  CHECK(rtosal_freertos_recursive_mutex_lock(s_mutex, RTOSAL_WAIT_FOREVER));

  /* held three deep: another thread can't lock it, nor unlock it */
  memset(&st, 0, sizeof(st));
  run_thread(3, entry_probe, &st, 2U);
  CHECK((st.ran == 1) && !st.result && !st.result2);
  CHECK(rtosal_freertos_recursive_mutex_unlock(s_mutex));
  memset(&st, 0, sizeof(st));
  run_thread(3, entry_probe, &st, 2U);
  CHECK((st.ran == 1) && !st.result);
  CHECK(rtosal_freertos_recursive_mutex_unlock(s_mutex));
  memset(&st, 0, sizeof(st));
  st.wait_ms = 50U; /* a timed lock: false after 50 ms */
  run_thread(3, entry_probe, &st, 2U);
  CHECK((st.ran == 1) && !st.result);
  CHECK(st.took >= pdMS_TO_TICKS(49));
  CHECK(rtosal_freertos_recursive_mutex_unlock(s_mutex)); /* the last: free */
  memset(&st, 0, sizeof(st));
  run_thread(3, entry_probe, &st, 2U);
  CHECK((st.ran == 1) && st.result && st.result2);
  CHECK(!rtosal_freertos_recursive_mutex_unlock(s_mutex)); /* not held */

  /* the hook */
  CHECK(hook(s_mutex, true));
  CHECK(hook(s_mutex, true));
  CHECK(hook(s_mutex, false));
  CHECK(hook(s_mutex, false));
  CHECK(!hook(s_mutex, false));
  CHECK(!hook(NULL, true));
  CHECK(rtosal_freertos_recursive_mutex_delete_static(s_mutex));

  /* heap */
  h = rtosal_freertos_recursive_mutex_create_heap();
  CHECK(h != NULL);
  CHECK(rtosal_freertos_recursive_mutex_lock(h, RTOSAL_NO_WAIT));
  CHECK(rtosal_freertos_recursive_mutex_lock(h, RTOSAL_NO_WAIT));
  CHECK(rtosal_freertos_recursive_mutex_unlock(h));
  CHECK(rtosal_freertos_recursive_mutex_unlock(h));
  CHECK(rtosal_freertos_recursive_mutex_delete_heap(h));

  CHECK(!rtosal_freertos_recursive_mutex_lock(NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_freertos_recursive_mutex_unlock(NULL));
  CHECK(!rtosal_freertos_recursive_mutex_delete_static(NULL));
  CHECK(!rtosal_freertos_recursive_mutex_delete_heap(NULL));
  printf("F07 recursive mutex: three deep, refused to other threads until the last unlock\n");
}

static void run_semaphore(SemaphoreHandle_t sem, uint32_t max, uint32_t initial,
                          const char *which)
{
  rtosal_freertos_thread_t *t;
  tstate_t st;
  uint32_t i;
  bool isr_ok;
  bool isr_full;
  TickType_t t0;
  TickType_t took;

  CHECK(sem != NULL);
  s_sem = sem;
  CHECK(rtosal_freertos_semaphore_count(sem) == initial);
  for (i = initial; i < max; i++)
  {
    CHECK(rtosal_freertos_semaphore_give(sem));
  }
  CHECK(rtosal_freertos_semaphore_count(sem) == max);
  CHECK(!rtosal_freertos_semaphore_give(sem)); /* at max */
  for (i = 0U; i < max; i++)
  {
    CHECK(rtosal_freertos_semaphore_take(sem, RTOSAL_NO_WAIT));
  }
  CHECK(rtosal_freertos_semaphore_count(sem) == 0U);
  t0 = xTaskGetTickCount();
  CHECK(!rtosal_freertos_semaphore_take(sem, RTOSAL_NO_WAIT));
  took = xTaskGetTickCount() - t0;
  CHECK(took <= 1U);
  t0 = xTaskGetTickCount();
  CHECK(!rtosal_freertos_semaphore_take(sem, 200U));
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(199));

  /* from an interrupt: in a critical section, with no task waiting */
  taskENTER_CRITICAL();
  isr_ok = true;
  for (i = 0U; i < max; i++)
  {
    isr_ok = isr_ok && rtosal_freertos_semaphore_give_from_isr(sem);
  }
  isr_full = !rtosal_freertos_semaphore_give_from_isr(sem);
  taskEXIT_CRITICAL();
  CHECK(isr_ok);
  CHECK(isr_full);
  CHECK(rtosal_freertos_semaphore_count(sem) == max);
  for (i = 0U; i < max; i++)
  {
    CHECK(rtosal_freertos_semaphore_take(sem, 10U));
  }

  /* a take waiting forever, woken by another thread's give */
  memset(&st, 0, sizeof(st));
  st.wait_ms = 50U;
  t0 = xTaskGetTickCount();
  t = rtosal_freertos_thread_create_static(&s_rec[3], s_stack[3], STACK_BYTES, entry_giver, &st,
                                           2U, "giver");
  CHECK(t != NULL);
  CHECK(rtosal_freertos_semaphore_take(sem, RTOSAL_WAIT_FOREVER));
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(45));
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));
  CHECK(st.result);
  CHECK(rtosal_freertos_semaphore_count(sem) == 0U);
  printf("F07 semaphore (%s, max %u): to max and back, timeouts, from an ISR, woken\n", which,
         (unsigned)max);
}

static void test_semaphores(void)
{
  SemaphoreHandle_t sem;

  CHECK(rtosal_freertos_semaphore_create_static(NULL, 1U, 0U) == NULL);
  CHECK(rtosal_freertos_semaphore_create_static(&s_sstore[0], 0U, 0U) == NULL);
  CHECK(rtosal_freertos_semaphore_create_static(&s_sstore[0], 1U, 2U) == NULL);
  CHECK(rtosal_freertos_semaphore_create_static(&s_sstore[0], 3U, 4U) == NULL);
  CHECK(rtosal_freertos_semaphore_create_heap(0U, 0U) == NULL);
  CHECK(rtosal_freertos_semaphore_create_heap(2U, 3U) == NULL);

  sem = rtosal_freertos_semaphore_create_static(&s_sstore[0], 1U, 0U);
  run_semaphore(sem, 1U, 0U, "static binary");
  CHECK(rtosal_freertos_semaphore_delete_static(sem));
  sem = rtosal_freertos_semaphore_create_static(&s_sstore[1], 1U, 1U);
  CHECK(rtosal_freertos_semaphore_count(sem) == 1U);
  CHECK(rtosal_freertos_semaphore_delete_static(sem));
  sem = rtosal_freertos_semaphore_create_static(&s_sstore[1], 3U, 2U);
  run_semaphore(sem, 3U, 2U, "static counting");
  CHECK(rtosal_freertos_semaphore_delete_static(sem));
  sem = rtosal_freertos_semaphore_create_heap(1U, 1U);
  run_semaphore(sem, 1U, 1U, "heap binary");
  CHECK(rtosal_freertos_semaphore_delete_heap(sem));
  sem = rtosal_freertos_semaphore_create_heap(5U, 0U);
  run_semaphore(sem, 5U, 0U, "heap counting");
  CHECK(rtosal_freertos_semaphore_delete_heap(sem));

  CHECK(!rtosal_freertos_semaphore_give(NULL));
  CHECK(!rtosal_freertos_semaphore_give_from_isr(NULL));
  CHECK(!rtosal_freertos_semaphore_take(NULL, RTOSAL_NO_WAIT));
  CHECK(!rtosal_freertos_semaphore_take(NULL, RTOSAL_WAIT_FOREVER));
  CHECK(rtosal_freertos_semaphore_count(NULL) == 0U);
  CHECK(!rtosal_freertos_semaphore_delete_static(NULL));
  CHECK(!rtosal_freertos_semaphore_delete_heap(NULL));
}

/* ---- F08 time ----------------------------------------------------------------------------- */

static void test_time(void)
{
  uint32_t a;
  uint32_t b;
  uint32_t isr;
  uint64_t a64;
  uint64_t b64;
  uint64_t prev;
  uint64_t now;
  TickType_t ticks;
  bool monotonic = true;
  int i;

  CHECK(rtosal_time_math_cases() == 0);

  /* one origin: time_ms is time_ms64 modulo 2^32, and at 1 kHz with 64-bit ticks (no
   * overflow) time_ms64 is the tick count */
  ticks = xTaskGetTickCount();
  a64 = rtosal_freertos_time_ms64();
  a = rtosal_freertos_time_ms();
  CHECK((a64 - (uint64_t)ticks) <= 1U);
  CHECK((uint32_t)(a - (uint32_t)a64) <= 1U);
  taskENTER_CRITICAL();
  isr = rtosal_freertos_time_ms_from_isr();
  taskEXIT_CRITICAL();
  CHECK((uint32_t)(isr - a) <= 1U);

  /* close to real time over a known wait, and never backwards */
  vTaskDelay(pdMS_TO_TICKS(200));
  b = rtosal_freertos_time_ms();
  b64 = rtosal_freertos_time_ms64();
  CHECK(((uint32_t)(b - a) >= 200U) && ((uint32_t)(b - a) <= 300U));
  CHECK(((b64 - a64) >= 200U) && ((b64 - a64) <= 300U));
  prev = rtosal_freertos_time_ms64();
  for (i = 0; i < 100000; i++)
  {
    now = rtosal_freertos_time_ms64();
    if (now < prev)
    {
      monotonic = false;
    }
    prev = now;
  }
  CHECK(monotonic);
  printf("F08 time: helpers 0 failures, %lu ms over a 200 ms delay, monotonic\n",
         (unsigned long)(uint32_t)(b - a));
}

/* ---- F09 event flags ---------------------------------------------------------------------- */

static rtosal_freertos_event_flags_t s_efstore;
static EventGroupHandle_t s_ef;

static void entry_ef_wait(void *arg) /* waits on s_ef as st says */
{
  tstate_t *st = (tstate_t *)arg;
  TickType_t t0 = xTaskGetTickCount();

  st->ran = 1;
  st->result = rtosal_freertos_event_flags_wait(s_ef, st->bits, st->mode, st->wait_ms, &st->got);
  st->took = xTaskGetTickCount() - t0;
  st->after = rtosal_freertos_event_flags_get(s_ef);
  st->ran = 2;
}

static void run_event_flags(EventGroupHandle_t e, const char *which)
{
  rtosal_freertos_thread_t *t;
  tstate_t st;
  uint32_t got;
  bool isr_ok;
  bool isr_null;
  bool isr_zero;
  TickType_t t0;
  TickType_t took;

  CHECK(e != NULL);
  s_ef = e;
  CHECK(rtosal_freertos_event_flags_get(e) == 0U);

  /* set, clear, get; 0 refused (FreeRTOS would assert) */
  CHECK(!rtosal_freertos_event_flags_set(e, 0U));
  CHECK(!rtosal_freertos_event_flags_clear(e, 0U));
#if RTOSAL_FREERTOS_EVENT_FLAGS_BITS != 0xFFFFFFFFU
  CHECK(!rtosal_freertos_event_flags_set(e, ~RTOSAL_FREERTOS_EVENT_FLAGS_BITS));
#endif
  CHECK(rtosal_freertos_event_flags_set(e, 0x80000005U)); /* bit 31: 64-bit ticks here */
  CHECK(rtosal_freertos_event_flags_get(e) == 0x80000005U);
  CHECK(rtosal_freertos_event_flags_clear(e, 0x80000000U));
  CHECK(rtosal_freertos_event_flags_get(e) == 0x5U);

  /* waits that don't wait: any, all, clear only the bits waited for */
  got = 99U;
  CHECK(rtosal_freertos_event_flags_wait(e, 0x6U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0x4U);
  got = 99U;
  CHECK(!rtosal_freertos_event_flags_wait(e, 0x6U, RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);
  CHECK(rtosal_freertos_event_flags_wait(e, 0x5U, RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT, NULL));
  CHECK(rtosal_freertos_event_flags_get(e) == 0x5U);
  CHECK(rtosal_freertos_event_flags_wait(e, 0x4U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                         RTOSAL_NO_WAIT, &got));
  CHECK(got == 0x4U);
  CHECK(rtosal_freertos_event_flags_get(e) == 0x1U);
  CHECK(rtosal_freertos_event_flags_wait(e, 0x3U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                         RTOSAL_NO_WAIT, &got));
  CHECK(got == 0x1U);
  CHECK(rtosal_freertos_event_flags_get(e) == 0U);

  /* argument checks */
  got = 99U;
  CHECK(!rtosal_freertos_event_flags_wait(e, 0U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);
  CHECK(!rtosal_freertos_event_flags_wait(e, 1U, 4U, RTOSAL_NO_WAIT, NULL));
  CHECK(!rtosal_freertos_event_flags_wait(NULL, 1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, NULL));
  CHECK(!rtosal_freertos_event_flags_wait(NULL, 1U, RTOSAL_FLAGS_ANY, RTOSAL_WAIT_FOREVER,
                                          NULL));

  /* a timeout */
  t0 = xTaskGetTickCount();
  got = 99U;
  CHECK(!rtosal_freertos_event_flags_wait(e, 0x8U, RTOSAL_FLAGS_ANY, 200U, &got));
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(199));
  CHECK(got == 0U);

  /* a forever waiter, woken by this task's set of its bits (not by others); no clear */
  memset(&st, 0, sizeof(st));
  st.bits = 0x30U;
  st.mode = RTOSAL_FLAGS_ANY;
  st.wait_ms = RTOSAL_WAIT_FOREVER;
  t = rtosal_freertos_thread_create_static(&s_rec[3], s_stack[3], STACK_BYTES, entry_ef_wait,
                                           &st, 2U, "efwait");
  CHECK((t != NULL) && (st.ran == 1));
  CHECK(rtosal_freertos_event_flags_set(e, 0x40U));
  CHECK(st.ran == 1); /* other bits: still waiting */
  CHECK(rtosal_freertos_event_flags_set(e, 0x10U));
  CHECK(st.ran == 2); /* above this task: it ran inside the set */
  CHECK(st.result && (st.got == 0x10U) && (st.after == 0x50U));
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));
  CHECK(rtosal_freertos_event_flags_clear(e, 0x50U));

  /* all, with clear and a timeout, completed by two sets */
  memset(&st, 0, sizeof(st));
  st.bits = 0x3U;
  st.mode = RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR;
  st.wait_ms = 2000U;
  t = rtosal_freertos_thread_create_static(&s_rec[3], s_stack[3], STACK_BYTES, entry_ef_wait,
                                           &st, 2U, "efall");
  CHECK((t != NULL) && (st.ran == 1));
  CHECK(rtosal_freertos_event_flags_set(e, 0x1U));
  CHECK(st.ran == 1);
  CHECK(rtosal_freertos_event_flags_set(e, 0x6U));
  CHECK(st.ran == 2);
  CHECK(st.result && (st.got == 0x3U) && (st.after == 0x4U)); /* only the bits waited for */
  CHECK(st.took < pdMS_TO_TICKS(1000));
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));
  CHECK(rtosal_freertos_event_flags_clear(e, 0x4U));

  /* from an interrupt: in a critical section, above the timer task (so nothing is switched
   * to there); the set is deferred to the timer task, which runs once this task is lower */
  vTaskPrioritySet(NULL, (UBaseType_t)(configMAX_PRIORITIES - 1));
  taskENTER_CRITICAL();
  isr_ok = rtosal_freertos_event_flags_set_from_isr(e, 0x100U);
  isr_null = !rtosal_freertos_event_flags_set_from_isr(NULL, 0x100U);
  isr_zero = !rtosal_freertos_event_flags_set_from_isr(e, 0U);
  taskEXIT_CRITICAL();
  CHECK(isr_ok && isr_null && isr_zero);
  CHECK(rtosal_freertos_event_flags_get(e) == 0U); /* not yet: the timer task sets it */
  vTaskPrioritySet(NULL, 1U);
  got = 0U;
  CHECK(rtosal_freertos_event_flags_wait(e, 0x100U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR, 500U,
                                         &got));
  CHECK(got == 0x100U);
  CHECK(rtosal_freertos_event_flags_get(e) == 0U);
  printf("F09 event flags (%s): set, clear, any, all, clear, timeout, woken, from an ISR\n",
         which);
}

static void test_event_flags(void)
{
  EventGroupHandle_t e;
  EventGroupHandle_t h;

  CHECK(rtosal_freertos_event_flags_create_static(NULL) == NULL);
  e = rtosal_freertos_event_flags_create_static(&s_efstore);
  run_event_flags(e, "static");
  h = rtosal_freertos_event_flags_create_heap();
  run_event_flags(h, "heap");
  CHECK(rtosal_freertos_event_flags_delete_static(e));
  CHECK(rtosal_freertos_event_flags_delete_heap(h));
  CHECK(!rtosal_freertos_event_flags_delete_static(NULL));
  CHECK(!rtosal_freertos_event_flags_delete_heap(NULL));
  CHECK(!rtosal_freertos_event_flags_set(NULL, 1U));
  CHECK(!rtosal_freertos_event_flags_clear(NULL, 1U));
  CHECK(rtosal_freertos_event_flags_get(NULL) == 0U);
}

/* ---- F10 timers --------------------------------------------------------------------------- */

static rtosal_freertos_timer_t s_tstore[3];
static volatile int s_calls;
static void *volatile s_call_arg;

static void timer_cb(void *arg) /* runs in the timer task */
{
  s_call_arg = arg;
  s_calls = s_calls + 1;
}

/* What the thread above the timer task saw. */
typedef struct
{
  tstate_t st; /* its checks */
  int falses;  /* delete's false returns before true, a running timer */
  int fill;    /* commands that fit an empty timer queue */
  int after;   /* commands that fit after the marker alone was queued */
} tdel_t;

static void entry_timer_delete(void *arg) /* above the timer task */
{
  tdel_t *d = (tdel_t *)arg;
  tstate_t *st = &d->st;
  rtosal_freertos_timer_t *t;
  rtosal_freertos_timer_t *scratch;
  TimerHandle_t sh;
  int i;
  int n;

  /* a running periodic timer: the DELETE and the marker are queued, but the timer task is
   * below, so false until it has run them; meanwhile start, stop and set_period refuse */
  t = rtosal_freertos_timer_create_static(&s_tstore[1], timer_cb, NULL, 10U, true);
  TCHECK(st, t != NULL);
  TCHECK(st, rtosal_freertos_timer_start(t));
  while (!rtosal_freertos_timer_delete_static(t) && (d->falses < 100))
  {
    d->falses++;
    TCHECK(st, !rtosal_freertos_timer_start(t));
    TCHECK(st, !rtosal_freertos_timer_stop(t));
    TCHECK(st, !rtosal_freertos_timer_set_period(t, 10U));
    TCHECK(st, !rtosal_freertos_timer_is_active(t));
    vTaskDelay(1); /* a test may block; a busy retry would starve the timer task */
  }
  TCHECK(st, (d->falses >= 1) && (d->falses < 100));

  /* a full timer queue: delete queues nothing and says false; later calls queue it */
  scratch = rtosal_freertos_timer_create_static(&s_tstore[2], timer_cb, NULL, 1000U, false);
  TCHECK(st, scratch != NULL);
  sh = (TimerHandle_t)(void *)&s_tstore[2].timer; /* raw commands to fill the queue */
  t = rtosal_freertos_timer_create_static(&s_tstore[1], timer_cb, NULL, 10U, false);
  TCHECK(st, t != NULL);
  vTaskDelay(5); /* the timer task empties its queue */
  for (n = 0; (n < 100) && (xTimerStop(sh, 0U) == pdPASS); n++)
  {
  }
  d->fill = n;
  TCHECK(st, n == configTIMER_QUEUE_LENGTH);
  TCHECK(st, !rtosal_freertos_timer_delete_static(t)); /* nothing queued */
  TCHECK(st, !rtosal_freertos_timer_start(t));         /* delete has started */
  TCHECK(st, !rtosal_freertos_timer_stop(t));
  TCHECK(st, !rtosal_freertos_timer_set_period(t, 10U));
  vTaskDelay(5);

  /* one slot left: the DELETE goes in, the marker doesn't; the next call queues the marker
   * alone; then true */
  for (i = 0; i < (configTIMER_QUEUE_LENGTH - 1); i++)
  {
    TCHECK(st, xTimerStop(sh, 0U) == pdPASS);
  }
  TCHECK(st, !rtosal_freertos_timer_delete_static(t));
  TCHECK(st, xTimerStop(sh, 0U) != pdPASS); /* full: the DELETE took the last slot */
  vTaskDelay(5);
  TCHECK(st, !rtosal_freertos_timer_delete_static(t)); /* the marker, queued now */
  TCHECK(st, !rtosal_freertos_timer_delete_static(t)); /* nothing left to queue */
  for (n = 0; (n < 100) && (xTimerStop(sh, 0U) == pdPASS); n++)
  {
  }
  d->after = n;
  TCHECK(st, n == (configTIMER_QUEUE_LENGTH - 1)); /* one command queued, not two */
  vTaskDelay(5);
  TCHECK(st, rtosal_freertos_timer_delete_static(t));

  /* the scratch timer, the same way */
  n = 0;
  while (!rtosal_freertos_timer_delete_static(scratch) && (n < 100))
  {
    n++;
    vTaskDelay(1);
  }
  TCHECK(st, n < 100);
  st->ran = 1;
}

static void test_timers(void)
{
  rtosal_freertos_timer_t *t;
  rtosal_freertos_thread_t *th;
  tdel_t d;
  int c1;
  int c2;

  /* argument checks */
  CHECK(rtosal_freertos_timer_create_static(NULL, timer_cb, NULL, 10U, false) == NULL);
  CHECK(rtosal_freertos_timer_create_static(&s_tstore[0], NULL, NULL, 10U, false) == NULL);
  CHECK(rtosal_freertos_timer_create_static(&s_tstore[0], timer_cb, NULL, 0U, false) == NULL);
  CHECK(rtosal_freertos_timer_create_heap(NULL, NULL, 10U, true) == NULL);
  CHECK(rtosal_freertos_timer_create_heap(timer_cb, NULL, 0U, true) == NULL);
  CHECK(!rtosal_freertos_timer_start(NULL));
  CHECK(!rtosal_freertos_timer_stop(NULL));
  CHECK(!rtosal_freertos_timer_set_period(NULL, 10U));
  CHECK(!rtosal_freertos_timer_is_active(NULL));
  CHECK(!rtosal_freertos_timer_delete_static(NULL));
  CHECK(!rtosal_freertos_timer_delete_heap(NULL));

  /* a one-shot: created stopped; fires once, with its argument */
  s_calls = 0;
  s_call_arg = NULL;
  t = rtosal_freertos_timer_create_static(&s_tstore[0], timer_cb, &s_tstore[0], 50U, false);
  CHECK(t == &s_tstore[0]);
  CHECK(!rtosal_freertos_timer_is_active(t));
  CHECK(!rtosal_freertos_timer_set_period(t, 0U));
  vTaskDelay(pdMS_TO_TICKS(100));
  CHECK(s_calls == 0);
  CHECK(rtosal_freertos_timer_start(t));
  CHECK(rtosal_freertos_timer_is_active(t));
  vTaskDelay(pdMS_TO_TICKS(150));
  CHECK(s_calls == 1);
  CHECK(s_call_arg == (void *)&s_tstore[0]);
  CHECK(!rtosal_freertos_timer_is_active(t));
  vTaskDelay(pdMS_TO_TICKS(100));
  CHECK(s_calls == 1);

  /* a one-shot that has fired, given a longer period: still not active, no call */
  CHECK(rtosal_freertos_timer_set_period(t, 500U));
  CHECK(!rtosal_freertos_timer_is_active(t));
  vTaskDelay(pdMS_TO_TICKS(100));
  CHECK(s_calls == 1);

  /* stopped: set_period keeps the period for the next start */
  CHECK(rtosal_freertos_timer_set_period(t, 30U));
  CHECK(!rtosal_freertos_timer_is_active(t));
  vTaskDelay(pdMS_TO_TICKS(80));
  CHECK(s_calls == 1);
  CHECK(rtosal_freertos_timer_start(t));
  vTaskDelay(pdMS_TO_TICKS(100));
  CHECK(s_calls == 2);

  /* start of a running one-shot restarts it: 300 ms from the second start */
  s_calls = 0;
  CHECK(rtosal_freertos_timer_set_period(t, 300U));
  CHECK(rtosal_freertos_timer_start(t));
  vTaskDelay(pdMS_TO_TICKS(150));
  CHECK(rtosal_freertos_timer_start(t));
  vTaskDelay(pdMS_TO_TICKS(225)); /* 375 ms after the first start */
  CHECK(s_calls == 0);
  CHECK(rtosal_freertos_timer_is_active(t));
  vTaskDelay(pdMS_TO_TICKS(225));
  CHECK(s_calls == 1);

  /* set_period of a running one-shot restarts it from now with the new period */
  s_calls = 0;
  CHECK(rtosal_freertos_timer_set_period(t, 400U));
  CHECK(rtosal_freertos_timer_start(t));
  vTaskDelay(pdMS_TO_TICKS(50));
  CHECK(rtosal_freertos_timer_set_period(t, 100U));
  CHECK(rtosal_freertos_timer_is_active(t));
  vTaskDelay(pdMS_TO_TICKS(200)); /* 250 ms after the start: before the old 400 */
  CHECK(s_calls == 1);
  CHECK(!rtosal_freertos_timer_is_active(t));

  /* stop: a running one-shot stopped never fires; a stopped one stops again */
  s_calls = 0;
  CHECK(rtosal_freertos_timer_start(t));
  vTaskDelay(pdMS_TO_TICKS(30));
  CHECK(rtosal_freertos_timer_stop(t));
  CHECK(!rtosal_freertos_timer_is_active(t));
  vTaskDelay(pdMS_TO_TICKS(150));
  CHECK(s_calls == 0);
  CHECK(rtosal_freertos_timer_stop(t));

  /* below the timer task each command runs inside its send: delete is true at once */
  CHECK(rtosal_freertos_timer_delete_static(t));

  /* periodic: repeats; the count stops rising one period after stop */
  s_calls = 0;
  t = rtosal_freertos_timer_create_static(&s_tstore[0], timer_cb, NULL, 20U, true);
  CHECK(t != NULL);
  CHECK(rtosal_freertos_timer_start(t));
  vTaskDelay(pdMS_TO_TICKS(210));
  c1 = s_calls;
  CHECK((c1 >= 9) && (c1 <= 11));
  CHECK(rtosal_freertos_timer_is_active(t));
  CHECK(rtosal_freertos_timer_stop(t));
  CHECK(!rtosal_freertos_timer_is_active(t));
  vTaskDelay(pdMS_TO_TICKS(20));
  c1 = s_calls;
  vTaskDelay(pdMS_TO_TICKS(100));
  CHECK(s_calls == c1);

  /* set_period of a stopped periodic one, then of a running one */
  CHECK(rtosal_freertos_timer_set_period(t, 50U));
  CHECK(!rtosal_freertos_timer_is_active(t));
  s_calls = 0;
  CHECK(rtosal_freertos_timer_start(t));
  vTaskDelay(pdMS_TO_TICKS(260));
  c1 = s_calls; /* 5 at 50 ms */
  CHECK((c1 >= 4) && (c1 <= 6));
  CHECK(rtosal_freertos_timer_set_period(t, 10U));
  CHECK(rtosal_freertos_timer_is_active(t));
  vTaskDelay(pdMS_TO_TICKS(105));
  c2 = s_calls - c1; /* 10 at 10 ms */
  CHECK((c2 >= 9) && (c2 <= 11));

  /* delete ends a running periodic timer: no call after it */
  CHECK(rtosal_freertos_timer_delete_static(t));
  c1 = s_calls;
  vTaskDelay(pdMS_TO_TICKS(100));
  CHECK(s_calls == c1);

  /* heap */
  s_calls = 0;
  t = rtosal_freertos_timer_create_heap(timer_cb, NULL, 30U, true);
  CHECK(t != NULL);
  CHECK(rtosal_freertos_timer_start(t));
  vTaskDelay(pdMS_TO_TICKS(100));
  CHECK(s_calls >= 2);
  CHECK(rtosal_freertos_timer_delete_heap(t));
  c1 = s_calls;
  vTaskDelay(pdMS_TO_TICKS(100));
  CHECK(s_calls == c1);

  /* delete from a thread above the timer task: false until it has let go */
  memset(&d, 0, sizeof(d));
  th = rtosal_freertos_thread_create_static(&s_rec[3], s_stack[3], STACK_BYTES,
                                            entry_timer_delete, &d,
                                            (UBaseType_t)(configMAX_PRIORITIES - 1), "tdel");
  CHECK(th != NULL);
  CHECK(rtosal_freertos_thread_join(th));
  CHECK(rtosal_freertos_thread_delete_static(th));
  CHECK(d.st.ran == 1);
  CHECK(d.st.fails == 0);
  if (d.st.fails != 0)
  {
    printf("  FAIL in the timer-delete thread, first at line %d\n", d.st.fail_line);
  }
  printf("F10 timers: one-shot, periodic, restart, set_period, stop; delete above the timer "
         "task false %d time(s), queue of %d, %d slot(s) left after the marker\n",
         d.falses, d.fill, d.after);
}

/* ---- F11 thread flags --------------------------------------------------------------------- */

static void entry_tf_local(void *arg) /* the cases one thread checks by itself */
{
  tstate_t *st = (tstate_t *)arg;
  rtosal_freertos_thread_t *me = rtosal_freertos_thread_self();
  uint32_t got;
  TickType_t t0;

  TCHECK(st, me != NULL);
  TCHECK(st, rtosal_freertos_thread_flags_get() == 0U);
  TCHECK(st, !rtosal_freertos_thread_flags_set(NULL, 1U));
  TCHECK(st, !rtosal_freertos_thread_flags_set(me, 0U));
  TCHECK(st, rtosal_freertos_thread_flags_set(me, 0x12U));
  TCHECK(st, rtosal_freertos_thread_flags_get() == 0x12U);

  /* a no-clear wait, then a second wait for the same bits: true at once */
  got = 99U;
  TCHECK(st, rtosal_freertos_thread_flags_wait(0x2U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  TCHECK(st, got == 0x2U);
  t0 = xTaskGetTickCount();
  TCHECK(st, rtosal_freertos_thread_flags_wait(0x2U, RTOSAL_FLAGS_ANY, 1000U, &got));
  TCHECK(st, (got == 0x2U) && ((xTaskGetTickCount() - t0) <= 1U));
  TCHECK(st, rtosal_freertos_thread_flags_get() == 0x12U);

  /* an ALL | CLEAR poll with half the bits set leaves them set */
  got = 99U;
  TCHECK(st, !rtosal_freertos_thread_flags_wait(0x3U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                                RTOSAL_NO_WAIT, &got));
  TCHECK(st, got == 0U);
  TCHECK(st, rtosal_freertos_thread_flags_get() == 0x12U);
  TCHECK(st, rtosal_freertos_thread_flags_wait(0x12U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                               RTOSAL_NO_WAIT, &got));
  TCHECK(st, (got == 0x12U) && (rtosal_freertos_thread_flags_get() == 0U));

  /* clear; bit 31 */
  TCHECK(st, rtosal_freertos_thread_flags_set(me, 0x800000F0U));
  TCHECK(st, rtosal_freertos_thread_flags_clear(0x30U));
  TCHECK(st, rtosal_freertos_thread_flags_get() == 0x800000C0U);
  TCHECK(st, !rtosal_freertos_thread_flags_clear(0U));
  TCHECK(st, rtosal_freertos_thread_flags_wait(0x80000000U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR,
                                               RTOSAL_NO_WAIT, &got));
  TCHECK(st, got == 0x80000000U);
  TCHECK(st, rtosal_freertos_thread_flags_clear(0xFFFFFFFFU));
  TCHECK(st, rtosal_freertos_thread_flags_get() == 0U);

  /* argument checks */
  got = 99U;
  TCHECK(st, !rtosal_freertos_thread_flags_wait(0U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  TCHECK(st, got == 0U);
  TCHECK(st, !rtosal_freertos_thread_flags_wait(1U, 4U, RTOSAL_NO_WAIT, NULL));

  /* a timeout */
  t0 = xTaskGetTickCount();
  got = 99U;
  TCHECK(st, !rtosal_freertos_thread_flags_wait(0x8U, RTOSAL_FLAGS_ANY, 200U, &got));
  TCHECK(st, (xTaskGetTickCount() - t0) >= pdMS_TO_TICKS(199));
  TCHECK(st, got == 0U);

  /* the wake (its own notification) and thread flags don't mix */
  rtosal_freertos_wake(xTaskGetCurrentTaskHandle());
  TCHECK(st, rtosal_freertos_thread_flags_get() == 0U);
  TCHECK(st, rtosal_freertos_wait(10U));
  TCHECK(st, rtosal_freertos_thread_flags_set(me, 0x1U));
  TCHECK(st, !rtosal_freertos_wait(10U));
  TCHECK(st, rtosal_freertos_thread_flags_get() == 0x1U);
  TCHECK(st, rtosal_freertos_thread_flags_clear(0x1U));
  st->ran = 1;
}

static void entry_tf_wait(void *arg) /* waits on its own flags as st says */
{
  tstate_t *st = (tstate_t *)arg;
  TickType_t t0 = xTaskGetTickCount();

  st->ran = 1;
  st->result = rtosal_freertos_thread_flags_wait(st->bits, st->mode, st->wait_ms, &st->got);
  st->took = xTaskGetTickCount() - t0;
  st->after = rtosal_freertos_thread_flags_get();
  st->ran = 2;
}

static void test_thread_flags(void)
{
  rtosal_freertos_thread_t *t;
  tstate_t st;
  uint32_t got = 99U;
  bool isr_ok;
  bool isr_null;
  bool isr_zero;

  /* a task OpenRTOSAL didn't create (this one): refused even with the bit set in its
   * notification (set raw here, cleared after) */
  (void)xTaskNotifyIndexed(xTaskGetCurrentTaskHandle(), RTOSAL_FREERTOS_FLAGS_INDEX, 1U, eSetBits);
  CHECK(!rtosal_freertos_thread_flags_wait(1U, RTOSAL_FLAGS_ANY, RTOSAL_NO_WAIT, &got));
  CHECK(got == 0U);
  CHECK(!rtosal_freertos_thread_flags_clear(1U));
  CHECK(rtosal_freertos_thread_flags_get() == 0U);
  CHECK(ulTaskNotifyValueClearIndexed(NULL, RTOSAL_FREERTOS_FLAGS_INDEX, 0xFFFFFFFFU) == 1U);
  CHECK(xTaskNotifyStateClearIndexed(NULL, RTOSAL_FREERTOS_FLAGS_INDEX) == pdTRUE);
  CHECK(!rtosal_freertos_thread_flags_set(NULL, 1U));

  memset(&st, 0, sizeof(st));
  run_thread(3, entry_tf_local, &st, 2U);
  CHECK((st.ran == 1) && (st.fails == 0));
  if (st.fails != 0)
  {
    printf("  FAIL in the thread-flags thread, first at line %d\n", st.fail_line);
  }

  /* any, forever: other bits don't end it; its bit does, and nothing is cleared */
  memset(&st, 0, sizeof(st));
  st.bits = 0x3U;
  st.mode = RTOSAL_FLAGS_ANY;
  st.wait_ms = RTOSAL_WAIT_FOREVER;
  t = rtosal_freertos_thread_create_static(&s_rec[3], s_stack[3], STACK_BYTES, entry_tf_wait,
                                           &st, 2U, "tfany");
  CHECK((t != NULL) && (st.ran == 1));
  CHECK(!rtosal_freertos_thread_flags_set(t, 0U));
  CHECK(rtosal_freertos_thread_flags_set(t, 0x10U));
  CHECK(st.ran == 1);
  CHECK(rtosal_freertos_thread_flags_set(t, 0x2U));
  CHECK(st.ran == 2);
  CHECK(st.result && (st.got == 0x2U) && (st.after == 0x12U));
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));

  /* all with clear and a timeout, completed by two sets: only the bits waited for cleared */
  memset(&st, 0, sizeof(st));
  st.bits = 0x5U;
  st.mode = RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR;
  st.wait_ms = 2000U;
  t = rtosal_freertos_thread_create_heap(STACK_BYTES, entry_tf_wait, &st, 2U, "tfall");
  CHECK((t != NULL) && (st.ran == 1));
  CHECK(rtosal_freertos_thread_flags_set(t, 0x1U));
  CHECK(st.ran == 1);
  CHECK(rtosal_freertos_thread_flags_set(t, 0xCU));
  CHECK(st.ran == 2);
  CHECK(st.result && (st.got == 0x5U) && (st.after == 0x8U));
  CHECK(st.took < pdMS_TO_TICKS(1000));
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_heap(t));

  /* from an interrupt: in a critical section, above the waiter (nothing is switched to
   * there); it runs once this task is lower again */
  memset(&st, 0, sizeof(st));
  st.bits = 0x100U;
  st.mode = RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR;
  st.wait_ms = RTOSAL_WAIT_FOREVER;
  t = rtosal_freertos_thread_create_static(&s_rec[3], s_stack[3], STACK_BYTES, entry_tf_wait,
                                           &st, 2U, "tfisr");
  CHECK((t != NULL) && (st.ran == 1));
  vTaskPrioritySet(NULL, (UBaseType_t)(configMAX_PRIORITIES - 1));
  taskENTER_CRITICAL();
  isr_ok = rtosal_freertos_thread_flags_set_from_isr(t, 0x100U);
  isr_null = !rtosal_freertos_thread_flags_set_from_isr(NULL, 0x100U);
  isr_zero = !rtosal_freertos_thread_flags_set_from_isr(t, 0U);
  taskEXIT_CRITICAL();
  CHECK(isr_ok && isr_null && isr_zero);
  CHECK(st.ran == 1);
  vTaskPrioritySet(NULL, 1U);
  CHECK(st.ran == 2);
  CHECK(st.result && (st.got == 0x100U) && (st.after == 0U));
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));
  printf("F11 thread flags: no-wait cases, twice the same bits, half an ALL poll, timeout, "
         "woken by a task and from an ISR\n");
}

/* ---- F12 memory pools --------------------------------------------------------------------- */

#define PBLOCK 12U
#define PCOUNT 4U
#define PWORDS ((uint32_t)RTOSAL_FREERTOS_POOL_WORDS(PBLOCK, PCOUNT))

static rtosal_freertos_pool_t s_pstore;
static rtosal_freertos_pool_word_t s_pbuf[RTOSAL_FREERTOS_POOL_WORDS(PBLOCK, PCOUNT)];
static rtosal_freertos_pool_t *s_pool;

static void entry_pool_alloc(void *arg) /* allocates from s_pool, waiting as st says */
{
  tstate_t *st = (tstate_t *)arg;

  st->ran = 1;
  st->ptr = rtosal_freertos_pool_alloc(s_pool, st->wait_ms);
  st->ran = 2;
}

static void run_pool(rtosal_freertos_pool_t *p, uint32_t block_size, uint32_t count,
                     const char *which)
{
  const size_t stride = RTOSAL_FREERTOS_POOL_BLOCK(block_size);
  rtosal_freertos_thread_t *t;
  tstate_t st;
  void *b[8];
  void *x;
  void *y;
  uint8_t local[16];
  uint32_t i;
  uint32_t j;
  bool aligned = true;
  bool in_place = true;
  bool intact = true;
  bool isr_ok;
  bool isr_bad;
  TickType_t t0;
  TickType_t took;

  CHECK((p != NULL) && (count <= 8U));
  s_pool = p;
  CHECK(rtosal_freertos_pool_available(p) == count);
  for (i = 0U; i < count; i++)
  {
    b[i] = rtosal_freertos_pool_alloc(p, RTOSAL_NO_WAIT);
    CHECK(b[i] != NULL);
    aligned = aligned && (((uintptr_t)b[i] % RTOSAL_FREERTOS_POOL_ALIGN) == 0U);
    in_place = in_place && ((uint8_t *)b[i] == ((uint8_t *)b[0] + (i * stride)));
    memset(b[i], (int)i + 1, block_size);
  }
  for (i = 0U; i < count; i++)
  {
    for (j = 0U; j < block_size; j++)
    {
      intact = intact && (((uint8_t *)b[i])[j] == (uint8_t)(i + 1U));
    }
  }
  CHECK(aligned && in_place && intact);
  CHECK(rtosal_freertos_pool_available(p) == 0U);
  CHECK(rtosal_freertos_pool_alloc(p, RTOSAL_NO_WAIT) == NULL);
  t0 = xTaskGetTickCount();
  CHECK(rtosal_freertos_pool_alloc(p, 200U) == NULL);
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(199));

  /* not its blocks: refused before anything is touched */
  CHECK(!rtosal_freertos_pool_free(p, NULL));
  CHECK(!rtosal_freertos_pool_free(p, local));
  CHECK(!rtosal_freertos_pool_free(p, (uint8_t *)b[0] + 1));
  CHECK(!rtosal_freertos_pool_free(p, (uint8_t *)b[count - 1U] + stride));
  CHECK(!rtosal_freertos_pool_free(NULL, b[0]));
  CHECK(rtosal_freertos_pool_available(p) == 0U);

  /* an alloc waiting forever, woken by a free */
  memset(&st, 0, sizeof(st));
  st.wait_ms = RTOSAL_WAIT_FOREVER;
  t = rtosal_freertos_thread_create_static(&s_rec[3], s_stack[3], STACK_BYTES, entry_pool_alloc,
                                           &st, 2U, "palloc");
  CHECK((t != NULL) && (st.ran == 1));
  CHECK(rtosal_freertos_pool_free(p, b[1]));
  CHECK((st.ran == 2) && (st.ptr == b[1]));
  CHECK(rtosal_freertos_thread_join(t));
  CHECK(rtosal_freertos_thread_delete_static(t));
  CHECK(rtosal_freertos_pool_available(p) == 0U);

  /* from an interrupt: in a critical section, with no task waiting */
  taskENTER_CRITICAL();
  isr_ok = rtosal_freertos_pool_free_from_isr(p, b[1]);
  x = rtosal_freertos_pool_alloc_from_isr(p);
  y = rtosal_freertos_pool_alloc_from_isr(p);
  isr_bad = !rtosal_freertos_pool_free_from_isr(p, local) &&
            !rtosal_freertos_pool_free_from_isr(NULL, b[1]) &&
            (rtosal_freertos_pool_alloc_from_isr(NULL) == NULL);
  taskEXIT_CRITICAL();
  CHECK(isr_ok && (x == b[1]) && (y == NULL) && isr_bad);

  /* all back */
  for (i = 0U; i < count; i++)
  {
    CHECK(rtosal_freertos_pool_free(p, b[i]));
  }
  CHECK(rtosal_freertos_pool_available(p) == count);
  x = rtosal_freertos_pool_alloc(p, RTOSAL_WAIT_FOREVER);
  CHECK(x != NULL);
  CHECK(rtosal_freertos_pool_free(p, x));
  printf("F12 pool (%s): %u blocks of %u (stride %u, aligned to %u), empty, woken, from an "
         "ISR\n",
         which, (unsigned)count, (unsigned)block_size, (unsigned)stride,
         (unsigned)RTOSAL_FREERTOS_POOL_ALIGN);
}

static void test_pools(void)
{
  rtosal_freertos_pool_t *p;

  CHECK(RTOSAL_FREERTOS_POOL_ALIGN >= 4U);
  CHECK(rtosal_freertos_pool_create_static(NULL, s_pbuf, PWORDS, PBLOCK, PCOUNT) == NULL);
  CHECK(rtosal_freertos_pool_create_static(&s_pstore, NULL, PWORDS, PBLOCK, PCOUNT) == NULL);
  CHECK(rtosal_freertos_pool_create_static(&s_pstore, s_pbuf, PWORDS - 1U, PBLOCK, PCOUNT) ==
        NULL);
  CHECK(rtosal_freertos_pool_create_static(
            &s_pstore, (rtosal_freertos_pool_word_t *)(void *)((uint8_t *)s_pbuf + 1), PWORDS - 1U,
            PBLOCK, PCOUNT - 1U) == NULL);
  CHECK(rtosal_freertos_pool_create_static(&s_pstore, s_pbuf, PWORDS, 0U, PCOUNT) == NULL);
  CHECK(rtosal_freertos_pool_create_static(&s_pstore, s_pbuf, PWORDS, PBLOCK, 0U) == NULL);
  CHECK(rtosal_freertos_pool_create_heap(0U, 4U) == NULL);
  CHECK(rtosal_freertos_pool_create_heap(12U, 0U) == NULL);
  CHECK(rtosal_freertos_pool_create_heap(0x10000000U, 0x100U) == NULL); /* beyond uint32_t */

  p = rtosal_freertos_pool_create_static(&s_pstore, s_pbuf, PWORDS, PBLOCK, PCOUNT);
  CHECK(p == &s_pstore);
  run_pool(p, PBLOCK, PCOUNT, "static");
  CHECK(rtosal_freertos_pool_delete_static(p));
  p = rtosal_freertos_pool_create_static(&s_pstore, s_pbuf, PWORDS, 1U, PCOUNT); /* a pointer */
  run_pool(p, 1U, PCOUNT, "static, 1-byte blocks");
  CHECK(rtosal_freertos_pool_delete_static(p));
  p = rtosal_freertos_pool_create_heap(24U, 3U);
  run_pool(p, 24U, 3U, "heap");
  CHECK(rtosal_freertos_pool_delete_heap(p));

  CHECK(rtosal_freertos_pool_alloc(NULL, RTOSAL_NO_WAIT) == NULL);
  CHECK(rtosal_freertos_pool_alloc(NULL, RTOSAL_WAIT_FOREVER) == NULL);
  CHECK(rtosal_freertos_pool_available(NULL) == 0U);
  CHECK(!rtosal_freertos_pool_delete_static(NULL));
  CHECK(!rtosal_freertos_pool_delete_heap(NULL));
}

/* ---- F13-F16: threads nobody joins, calloc and free, sleep, the scheduler ----------------- */

static int s_detached_arg;           /* its address is the detached threads' argument */
static volatile int s_detached_runs; /* written by the detached threads, one at a time */
static volatile int s_detached_bad;  /* runs that saw a wrong argument or a self() */

static void entry_detached(void *arg) /* gives s_finished, then deletes itself: never returns */
{
  if ((arg != (void *)&s_detached_arg) || (rtosal_freertos_thread_self() != NULL))
  {
    s_detached_bad = s_detached_bad + 1;
  }
  s_detached_runs = s_detached_runs + 1;
  (void)xSemaphoreGive(s_finished);
  vTaskDelete(NULL);
}

static void test_detached(void)
{
  int i;
  int made = 0;

  /* Below the controller's priority they run once it waits; above it, inside the create. */
  for (i = 0; i < 6; i++)
  {
    if (rtosal_freertos_thread_create_detached(STACK_BYTES, entry_detached, &s_detached_arg,
                                               (UBaseType_t)(1 + (i % 2)), "detached"))
    {
      made++;
      CHECK(xSemaphoreTake(s_finished, pdMS_TO_TICKS(5000)) == pdTRUE);
    }
  }
  CHECK(made == 6);
  CHECK(s_detached_runs == 6);
  CHECK(s_detached_bad == 0);
  CHECK(!rtosal_freertos_thread_create_detached(STACK_BYTES, NULL, NULL, 1U, "z"));
  CHECK(!rtosal_freertos_thread_create_detached(STACK_BYTES, entry_detached, &s_detached_arg,
                                                configMAX_PRIORITIES, "z"));
  CHECK(!rtosal_freertos_thread_create_detached(0U, entry_detached, &s_detached_arg, 1U, "z"));
  CHECK(!rtosal_freertos_thread_create_detached(STACK_BYTES - 1U, entry_detached,
                                                &s_detached_arg, 1U, "z"));
  if (sizeof(configSTACK_DEPTH_TYPE) == 2U)
  {
    /* 65536 words don't fit a 16-bit depth: refused, not cut short to 0. */
    CHECK(!rtosal_freertos_thread_create_detached(65536U * (uint32_t)sizeof(StackType_t),
                                                  entry_detached, &s_detached_arg, 1U, "z"));
    printf("F13 16-bit configSTACK_DEPTH_TYPE: a stack of 65536 words refused\n");
  }
  CHECK(s_detached_runs == 6);
  printf("F13 threads nobody joins: %d ran and deleted themselves\n", s_detached_runs);
}

static void test_calloc(void)
{
  int round;
  uint32_t i;
  bool zero;
  uint8_t *p;

  for (round = 0; round < 3; round++) /* later rounds likely get memory used before */
  {
    p = (uint8_t *)rtosal_freertos_calloc(100U, 40U);
    CHECK(p != NULL);
    if (p != NULL)
    {
      zero = true;
      for (i = 0U; i < 4000U; i++)
      {
        zero = zero && (p[i] == 0U);
      }
      CHECK(zero);
      (void)memset(p, 0xA5, 4000U);
      rtosal_freertos_free(p);
    }
  }
  CHECK(rtosal_freertos_calloc(0U, 8U) == NULL);
  CHECK(rtosal_freertos_calloc(8U, 0U) == NULL);
  CHECK(rtosal_freertos_calloc(0x10000U, 0x10000U) == NULL);       /* 2^32: above 32 bits */
  CHECK(rtosal_freertos_calloc(0xFFFFFFFFU, 0xFFFFFFFFU) == NULL); /* (2^32 - 1)^2 */
  rtosal_freertos_free(NULL);
  printf("F14 calloc and free\n");
}

static void test_sleep(void)
{
  TickType_t t0;
  TickType_t took;

  /* With the scheduler suspended the tick count can't move, and vTaskDelay() would trip
   * configASSERT (assert() here): sleep_ms(0) must call nothing. */
  vTaskSuspendAll();
  t0 = xTaskGetTickCount();
  rtosal_freertos_sleep_ms(0U);
  took = xTaskGetTickCount() - t0;
  (void)xTaskResumeAll();
  CHECK(took == 0U);
  t0 = xTaskGetTickCount();
  rtosal_freertos_sleep_ms(50U);
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(50));
  CHECK(took < pdMS_TO_TICKS(1000));
  printf("F15 sleep: 0 called nothing, 50 ms took %lu ticks\n", (unsigned long)took);
}

static void test_scheduler(void)
{
  bool while_suspended;

  CHECK(rtosal_freertos_scheduler_running());
  vTaskSuspendAll();
  while_suspended = rtosal_freertos_scheduler_running();
  (void)xTaskResumeAll();
  CHECK(while_suspended);
  CHECK(!rtosal_freertos_scheduler_start()); /* running already: false at once */
  printf("F16 the scheduler: running in a task and while suspended; a start refused\n");
}

/* ---- The controller ----------------------------------------------------------------------- */

static void controller(void *arg)
{
  SemaphoreHandle_t static_mutex;
  SemaphoreHandle_t heap_mutex;
  TickType_t t0;
  TickType_t took;

  (void)arg;
  /* F02 */
  static_mutex = rtosal_freertos_mutex_create_static(&s_storage);
  CHECK(static_mutex != NULL);
  run_adders(static_mutex, "a mutex in our memory");
  heap_mutex = rtosal_freertos_mutex_create_heap();
  run_adders(heap_mutex, "a mutex from the heap");

  /* F03 */
  s_waiter = rtosal_freertos_wake_self();
  CHECK(s_waiter == xTaskGetCurrentTaskHandle());
  (void)xTaskCreate(waker, "waker", configMINIMAL_STACK_SIZE, NULL, 2, NULL);
  t0 = xTaskGetTickCount();
  CHECK(rtosal_freertos_wait(5000U));
  took = xTaskGetTickCount() - t0;
  CHECK(took < pdMS_TO_TICKS(1000));
  printf("F03 woken after %lu ticks\n", (unsigned long)took);
  t0 = xTaskGetTickCount();
  CHECK(!rtosal_freertos_wait(100U));
  took = xTaskGetTickCount() - t0;
  CHECK(took >= pdMS_TO_TICKS(99));
  printf("F03 timed out after %lu ticks\n", (unsigned long)took);

  /* F04 */
  CHECK(rtosal_freertos_mutex_delete_static(static_mutex));
  CHECK(rtosal_freertos_mutex_delete_heap(heap_mutex));
  CHECK(rtosal_freertos_mutex_create_static(NULL) == NULL);
  CHECK(!rtosal_freertos_mutex_delete_static(NULL));
  CHECK(!rtosal_freertos_mutex_delete_heap(NULL));
  CHECK(!rtosal_freertos_lock(NULL, true));
  CHECK(!rtosal_freertos_lock(NULL, false));
  rtosal_freertos_wake(NULL);

  test_queues();     /* F05 */
  test_threads();    /* F06 */
  test_timed_lock(); /* F07 */
  test_recursive();
  test_semaphores();
  test_time();         /* F08 */
  test_event_flags();  /* F09 */
  test_timers();       /* F10 */
  test_thread_flags(); /* F11 */
  test_pools();        /* F12 */
  test_detached();     /* F13 */
  test_calloc();       /* F14 */
  test_sleep();        /* F15 */
  test_scheduler();    /* F16 */

  vTaskEndScheduler();
  vTaskDelete(NULL);
}

int main(void)
{
  printf("OpenRTOSAL FreeRTOS tests (%s, POSIX port%s)\n", RTOSAL_VERSION,
         ((configUSE_MUTEXES == 1) && (INCLUDE_xSemaphoreGetMutexHolder == 1))
             ? ", INCLUDE_xSemaphoreGetMutexHolder 1"
             : "");
  CHECK(rtosal_freertos_wake_self() == NULL); /* F01 */
  CHECK(!rtosal_freertos_scheduler_running()); /* F16, before the start */
  s_gate = xSemaphoreCreateBinaryStatic(&s_gate_buf);
  s_finished = xSemaphoreCreateCountingStatic(8U, 0U, &s_finished_buf);
  CHECK((s_gate != NULL) && (s_finished != NULL));

  /* F06 before the scheduler: a thread may be created; join, delete and set_priority refuse;
   * self() is NULL */
  s_pre = rtosal_freertos_thread_create_static(&s_rec[0], s_stack[0], STACK_BYTES, entry_record,
                                               &s_pre_state, 1U, "pre");
  CHECK(s_pre != NULL);
  CHECK(!rtosal_freertos_thread_join(s_pre));
  CHECK(!rtosal_freertos_thread_delete_static(s_pre));
  CHECK(!rtosal_freertos_thread_set_priority(s_pre, 1U));
  CHECK(rtosal_freertos_thread_self() == NULL);
  CHECK(s_pre_state.ran == 0);

  (void)xTaskCreate(controller, "ctrl", configMINIMAL_STACK_SIZE, NULL, 1, NULL);
  /* F16: the start returns only after the controller's vTaskEndScheduler(), with false */
  CHECK(!rtosal_freertos_scheduler_start());
  CHECK(!rtosal_freertos_scheduler_running());
  printf("%d checks, %d failures\n", s_checks, s_failures);
  return (s_failures == 0) ? 0 : 1;
}
