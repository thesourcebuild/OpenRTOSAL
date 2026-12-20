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
 *     lock still unlocks. */
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "rtosal_freertos.h"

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
} tstate_t;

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
  vTaskStartScheduler();
  printf("%d checks, %d failures\n", s_checks, s_failures);
  return (s_failures == 0) ? 0 : 1;
}
