/* OpenRTOSAL's FreeRTOS threads on both cores of a Pico W (FreeRTOS SMP). Delete never waits:
 * while another core still runs the thread it returns false, and the caller calls it again.
 *   S03 (first) a real 32-bit tick wrap: the tick count starts 10 s before it
 *       (configINITIAL_TICK_COUNT). Taken 1 s before the wrap and 1.5 s after it, time_ms64
 *       keeps counting past 2^32 ms, time_ms moves by the same amount modulo 2^32, both match
 *       the hardware timer (time_us_64()) within 5 ms, time_ms_from_isr from a real interrupt
 *       (a hardware alarm) agrees; a 2 s one-shot timer started before the wrap is still active
 *       after it and fires once, a period after its start.
 *   S01 ROUNDS threads, static and heap in turn, with no core affinity, each created, joined
 *       and deleted. A delete that returns false (the ended thread still on its way off the
 *       other core) is counted and called again on the next pass of the controller's loop,
 *       one tick later, as a poll loop would.
 *   S02 a thread spinning on core 1 (affinity), deleted from core 0: false while core 1 still
 *       runs it, called again until true; then core 1 runs another task and the spinning has
 *       stopped.
 *   S04 thread flags across cores: a thread on core 1 waits for all of two bits (with clear),
 *       set one at a time from core 0; it gets both, and only those are cleared.
 * The controller runs on core 0 (affinity). Over USB serial (and UART0) it prints, every 5 s
 * so that a terminal opened late still sees them:
 *   S01 <n> threads: <n> joined, <n> deleted, <c> ran on core 1; delete returned false <f>
 *       time(s), at most <m> in a row
 *   S02 a thread spinning on core 1: delete returned false <f> time(s), then true; stopped
 *   S03 tick wrap: <d> ms across it (hardware <h> ms), time_ms64 <m>, one-shot <ok|FAIL>
 *   S04 thread flags across cores: <ok|FAIL>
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
#if !RTOSAL_FREERTOS_HAS_TIMER_STATIC || !RTOSAL_FREERTOS_HAS_THREAD_FLAGS ||                    \
    !RTOSAL_FREERTOS_HAS_TIME_MS64
#error "This test needs OpenRTOSAL's FreeRTOS timers, thread flags and time_ms64"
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

/* S03 and S04. */
static rtosal_freertos_timer_t s_timer;
static volatile uint32_t s_timer_calls;
static volatile uint32_t s_isr_ms;
static volatile uint32_t s_isr_calls;
static uint32_t s_wrap_delta;
static uint32_t s_wrap_hw;
static uint64_t s_wrap_ms64;
static bool s_wrap_done;
static rtosal_freertos_thread_t s_flags_rec;
static StackType_t s_flags_stack[STACK_WORDS];
static volatile uint32_t s_flags_got;
static volatile uint32_t s_flags_after;
static volatile uint32_t s_flags_core;
static volatile bool s_flags_result;
static bool s_flags_done;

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

static void timer_cb(void *arg) /* in the timer task */
{
  (void)arg;
  s_timer_calls = s_timer_calls + 1U;
}

static int64_t alarm_cb(alarm_id_t id, void *user) /* in an interrupt */
{
  (void)id;
  (void)user;
  s_isr_ms = rtosal_freertos_time_ms_from_isr();
  s_isr_calls = s_isr_calls + 1U;
  return 0; /* once */
}

static void test_tick_wrap(void) /* S03 */
{
  rtosal_freertos_timer_t *t;
  uint32_t waited = 0U;
  uint32_t ms0;
  uint32_t ms1;
  uint64_t ms64_0;
  uint64_t ms64_1;
  uint64_t us0;
  uint64_t us1;
  uint32_t tries = 0U;

  /* until 1 s before the wrap (the count starts 10 s before it) */
  while ((xTaskGetTickCount() >= 0x80000000UL) && (xTaskGetTickCount() < 0xFFFFFC18UL) &&
         (waited < 20000U))
  {
    (void)rtosal_freertos_wait(10U);
    waited += 10U;
  }
  CHECK(xTaskGetTickCount() >= 0xFFFFFC18UL); /* not wrapped yet */
  t = rtosal_freertos_timer_create_static(&s_timer, timer_cb, NULL, 2000U, false);
  CHECK(t != NULL);
  us0 = time_us_64();
  ms64_0 = rtosal_freertos_time_ms64();
  ms0 = rtosal_freertos_time_ms();
  CHECK(rtosal_freertos_timer_start(t));
  CHECK(rtosal_freertos_timer_is_active(t));

  (void)rtosal_freertos_wait(1500U); /* across the wrap */
  CHECK(xTaskGetTickCount() < 0x80000000UL); /* wrapped */
  us1 = time_us_64();
  ms64_1 = rtosal_freertos_time_ms64();
  ms1 = rtosal_freertos_time_ms();
  CHECK(rtosal_freertos_timer_is_active(t)); /* 500 ms left */
  CHECK(s_timer_calls == 0U);
  s_wrap_delta = (uint32_t)(ms1 - ms0);
  s_wrap_hw = (uint32_t)((us1 - us0) / 1000U);
  s_wrap_ms64 = ms64_1;
  CHECK(ms64_1 >= 0x100000000ULL); /* the overflow count is in it */
  CHECK((ms64_1 - ms64_0) >= (uint64_t)(s_wrap_delta - 1U));
  CHECK((ms64_1 - ms64_0) <= (uint64_t)(s_wrap_delta + 1U));
  CHECK((s_wrap_delta + 5U >= s_wrap_hw) && (s_wrap_delta <= s_wrap_hw + 5U));

  /* time_ms_from_isr from a real interrupt */
  CHECK(add_alarm_in_ms(5U, alarm_cb, NULL, true) > 0);
  (void)rtosal_freertos_wait(30U);
  CHECK(s_isr_calls == 1U);
  CHECK(((uint32_t)(s_isr_ms - ms1) >= 4U) && ((uint32_t)(s_isr_ms - ms1) <= 35U));

  (void)rtosal_freertos_wait(1000U); /* 2.5 s after the start */
  CHECK(!rtosal_freertos_timer_is_active(t));
  CHECK(s_timer_calls == 1U);
  while (!rtosal_freertos_timer_delete_static(t) && (tries < RETRIES))
  {
    tries++;
    (void)rtosal_freertos_wait(1U);
  }
  CHECK(tries < RETRIES);
  s_wrap_done = (s_timer_calls == 1U) && (tries < RETRIES) && (ms64_1 >= 0x100000000ULL);
}

static void entry_flags(void *arg) /* on core 1: waits for both bits */
{
  uint32_t got = 0U;

  (void)arg;
  s_flags_core = get_core_num();
  s_flags_result = rtosal_freertos_thread_flags_wait(0x3U, RTOSAL_FLAGS_ALL | RTOSAL_FLAGS_CLEAR,
                                                     2000U, &got);
  s_flags_got = got;
  s_flags_after = rtosal_freertos_thread_flags_get();
}

static void test_flags_across_cores(void) /* S04 */
{
  rtosal_freertos_thread_t *t;
  TaskHandle_t task;
  uint32_t falses;

  t = rtosal_freertos_thread_create_static(&s_flags_rec, s_flags_stack, sizeof(s_flags_stack),
                                           entry_flags, NULL, PRIORITY, "flags");
  CHECK(t != NULL);
  if (t != NULL)
  {
    task = (TaskHandle_t)(void *)&t->tcb;
    vTaskCoreAffinitySet(task, (UBaseType_t)1U << 1); /* core 1 only */
    (void)rtosal_freertos_wait(10U);
    CHECK(rtosal_freertos_thread_flags_set(t, 0x1U));
    (void)rtosal_freertos_wait(10U);
    CHECK(rtosal_freertos_thread_flags_set(t, 0x6U));
    CHECK(rtosal_freertos_thread_join(t));
    CHECK(s_flags_result && (s_flags_got == 0x3U) && (s_flags_after == 0x4U));
    CHECK(s_flags_core == 1U);
    falses = delete_until_done(t, false);
    CHECK(falses < RETRIES);
    s_flags_done = s_flags_result && (s_flags_got == 0x3U) && (s_flags_after == 0x4U) &&
                   (s_flags_core == 1U);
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
  test_tick_wrap(); /* first: the wrap comes 10 s after the start */
  test_create_join_delete();
  test_spinner();
  test_flags_across_cores();
  for (;;)
  {
    printf("S01 %lu threads: %lu joined, %lu deleted, %lu ran on core 1; delete returned false "
           "%lu time(s), at most %lu in a row\n",
           (unsigned long)ROUNDS, (unsigned long)s_joined, (unsigned long)s_deleted,
           (unsigned long)s_on_core1, (unsigned long)s_falses, (unsigned long)s_most);
    printf("S02 a thread spinning on core 1: delete returned false %lu time(s), then %s\n",
           (unsigned long)s_spin_falses, s_spin_done ? "true; stopped" : "never true (FAIL)");
    printf("S03 tick wrap: %lu ms across it (hardware %lu ms), time_ms64 %llu, one-shot %s\n",
           (unsigned long)s_wrap_delta, (unsigned long)s_wrap_hw,
           (unsigned long long)s_wrap_ms64, s_wrap_done ? "ok" : "FAIL");
    printf("S04 thread flags across cores: %s\n", s_flags_done ? "ok" : "FAIL");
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
