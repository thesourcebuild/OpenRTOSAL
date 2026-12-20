/* OpenRTOSAL's FreeRTOS threads on both cores of a Pico W (FreeRTOS SMP). Delete never waits:
 * while another core still runs the thread it returns false, and the caller calls it again.
 *   S01 ROUNDS threads, static and heap in turn, with no core affinity, each created, joined
 *       and deleted. A delete that returns false (the ended thread still on its way off the
 *       other core) is counted and called again on the next pass of the controller's loop,
 *       one tick later, as a poll loop would.
 *   S02 a thread spinning on core 1 (affinity), deleted from core 0: false while core 1 still
 *       runs it, called again until true; then core 1 runs another task and the spinning has
 *       stopped.
 * The controller runs on core 0 (affinity). Over USB serial (and UART0) it prints, every 5 s
 * so that a terminal opened late still sees them:
 *   S01 <n> threads: <n> joined, <n> deleted, <c> ran on core 1; delete returned false <f>
 *       time(s), at most <m> in a row
 *   S02 a thread spinning on core 1: delete returned false <f> time(s), then true; stopped
 *   <checks> checks, <failures> failures
 *   PASS (or FAIL)
 * A board passes with "0 failures" and "PASS". The false counts show the retry at work; they
 * depend on timing (S02's is normally at least 1). */
#include <stdio.h>
#include "pico/stdlib.h"
#if defined(LIB_PICO_STDIO_USB) && LIB_PICO_STDIO_USB
#include "pico/stdio_usb.h"
#endif
#include "FreeRTOS.h"
#include "task.h"
#include "rtosal_freertos.h"

#if !RTOSAL_FREERTOS_HAS_THREAD_HEAP || !RTOSAL_FREERTOS_HAS_THREAD_STATIC
#error "This test needs OpenRTOSAL's FreeRTOS threads: see FreeRTOSConfig.h"
#endif
#if !defined(configNUMBER_OF_CORES) || (configNUMBER_OF_CORES < 2)
#error "This test needs FreeRTOS SMP on two cores: see FreeRTOSConfig.h"
#endif

#define ROUNDS 1000U
#define RETRIES 1000U /* a delete still false after this many ticks fails */
#define STACK_WORDS 512U
#define PRIORITY (tskIDLE_PRIORITY + 2U)

/* What a worker thread did; read by the controller after joining it. */
typedef struct
{
  uint32_t round;          /* which round: how long it works */
  volatile uint32_t ran;   /* the entry ran */
  volatile uint32_t core;  /* the core it ran on */
} work_t;

static int s_checks;
static int s_failures;
static rtosal_freertos_thread_t s_rec;
static StackType_t s_stack[STACK_WORDS];
static rtosal_freertos_thread_t s_spin_rec;
static StackType_t s_spin_stack[STACK_WORDS];
static volatile uint32_t s_spins;
static volatile uint32_t s_sink;

/* The counts, printed again and again. */
static uint32_t s_joined;
static uint32_t s_deleted;
static uint32_t s_on_core1;
static uint32_t s_falses;
static uint32_t s_most;
static uint32_t s_spin_falses;
static bool s_spin_done;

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

static void entry_work(void *arg)
{
  work_t *w = (work_t *)arg;
  uint32_t i;

  w->core = get_core_num();
  for (i = 0U; i < ((w->round % 64U) * 16U); i++) /* a little work, longer or shorter */
  {
    s_sink = s_sink + 1U;
  }
  w->ran = 1U;
}

static void entry_spin(void *arg)
{
  (void)arg;
  for (;;)
  {
    s_spins = s_spins + 1U;
  }
}

/* Delete t, calling again one tick later while it returns false: the false returns, RETRIES
 * when it never succeeded. */
static uint32_t delete_until_done(rtosal_freertos_thread_t *t, bool heap)
{
  uint32_t falses = 0U;
  bool done = false;

  while (!done && (falses < RETRIES))
  {
    done = heap ? rtosal_freertos_thread_delete_heap(t) : rtosal_freertos_thread_delete_static(t);
    if (!done)
    {
      falses++;
      (void)rtosal_freertos_wait(1U); /* the next pass of the poll loop */
    }
  }

  return falses;
}

static void test_create_join_delete(void) /* S01 */
{
  rtosal_freertos_thread_t *t;
  work_t w;
  uint32_t round;
  uint32_t falses;
  bool heap;

  for (round = 0U; round < ROUNDS; round++)
  {
    heap = ((round % 2U) == 1U);
    w.round = round;
    w.ran = 0U;
    w.core = 0U;
    if (heap)
    {
      t = rtosal_freertos_thread_create_heap(STACK_WORDS * sizeof(StackType_t), entry_work, &w,
                                             PRIORITY, "work");
    }
    else
    {
      t = rtosal_freertos_thread_create_static(&s_rec, s_stack, sizeof(s_stack), entry_work, &w,
                                               PRIORITY, "work");
    }
    if (t != NULL)
    {
      if (rtosal_freertos_thread_join(t) && (w.ran == 1U))
      {
        s_joined++;
      }
      if (w.core == 1U)
      {
        s_on_core1++;
      }
      falses = delete_until_done(t, heap);
      if (falses < RETRIES)
      {
        s_deleted++;
      }
      s_falses += falses;
      if (falses > s_most)
      {
        s_most = falses;
      }
    }
  }
  CHECK(s_joined == ROUNDS);
  CHECK(s_deleted == ROUNDS);
}

static void test_spinner(void) /* S02 */
{
  rtosal_freertos_thread_t *t;
  TaskHandle_t task;
  uint32_t tries = 0U;
  uint32_t before;
  uint32_t after;

  s_spins = 0U;
  t = rtosal_freertos_thread_create_static(&s_spin_rec, s_spin_stack, sizeof(s_spin_stack),
                                           entry_spin, NULL, PRIORITY, "spin");
  CHECK(t != NULL);
  if (t != NULL)
  {
    task = (TaskHandle_t)(void *)&t->tcb; /* the FreeRTOS task, for its affinity */
    vTaskCoreAffinitySet(task, (UBaseType_t)1U << 1); /* core 1 only */
    while (((s_spins == 0U) || (xTaskGetCurrentTaskHandleForCore(1) != task)) &&
           (tries < RETRIES))
    {
      tries++;
      (void)rtosal_freertos_wait(1U);
    }
    CHECK(xTaskGetCurrentTaskHandleForCore(1) == task); /* it spins on core 1 */
    s_spin_falses = delete_until_done(t, false);
    CHECK(s_spin_falses < RETRIES);
    CHECK(xTaskGetCurrentTaskHandleForCore(1) != task); /* core 1 runs another task */
    before = s_spins;
    (void)rtosal_freertos_wait(10U);
    after = s_spins;
    CHECK(before == after); /* and the spinning has stopped */
    s_spin_done = (s_spin_falses < RETRIES) && (before == after);
  }
}

static void controller(void *arg)
{
  uint32_t waited = 0U;

  (void)arg;
#if defined(LIB_PICO_STDIO_USB) && LIB_PICO_STDIO_USB
  while (!stdio_usb_connected() && (waited < 50U)) /* up to 5 s for a terminal */
  {
    waited++;
    (void)rtosal_freertos_wait(100U);
  }
#endif
  (void)waited;
  printf("OpenRTOSAL %s: FreeRTOS threads on %d cores\n", RTOSAL_VERSION,
         (int)configNUMBER_OF_CORES);
  test_create_join_delete();
  test_spinner();
  for (;;)
  {
    printf("S01 %lu threads: %lu joined, %lu deleted, %lu ran on core 1; delete returned false "
           "%lu time(s), at most %lu in a row\n",
           (unsigned long)ROUNDS, (unsigned long)s_joined, (unsigned long)s_deleted,
           (unsigned long)s_on_core1, (unsigned long)s_falses, (unsigned long)s_most);
    printf("S02 a thread spinning on core 1: delete returned false %lu time(s), then %s\n",
           (unsigned long)s_spin_falses, s_spin_done ? "true; stopped" : "never true (FAIL)");
    printf("%d checks, %d failures\n%s\n", s_checks, s_failures,
           (s_failures == 0) ? "PASS" : "FAIL");
    (void)rtosal_freertos_wait(5000U);
  }
}

int main(void)
{
  TaskHandle_t task = NULL;

  stdio_init_all();
  if (xTaskCreate(controller, "ctrl", 1024U, NULL, PRIORITY, &task) == pdPASS)
  {
    vTaskCoreAffinitySet(task, (UBaseType_t)1U << 0); /* core 0 only */
    vTaskStartScheduler();
  }
  printf("FAIL: the scheduler didn't start\n");
  return 1;
}
