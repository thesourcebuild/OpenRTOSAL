/* OpenRTOSAL's ThreadX adapter on ThreadX's Linux port: the helpers and the adapter under
 * real ThreadX threads.
 * X01 in tx_application_define(): creating (in memory and from a byte pool) works; deinit
 *     and delete are refused (TX_CALLER_ERROR), and delete frees nothing then.
 * X02 the lock excludes: two threads add under a mutex in our memory, then under one from
 *     the pool; the totals are exact, every call true.
 * X03 a wake from another thread ends a long wait early; with no wake the wait times out;
 *     the wake object in our memory and from the pool.
 * X04 from a thread: deinit and delete succeed (also X01's objects); NULL handles. */
#include <stdio.h>
#include <stdlib.h>
#include "tx_api.h"
#include "rtosal_threadx.h"

#define ADDS 20000L
#define STACK_BYTES 16384U

static int s_checks;
static int s_failures;

static UCHAR s_pool_memory[16384];
static TX_BYTE_POOL s_pool;
static rtosal_threadx_mutex_t s_mutex_storage;
static rtosal_threadx_mutex_t s_init_storage;
static rtosal_threadx_wake_t s_wake_storage;
static rtosal_threadx_mutex_t *s_init_static; /* made in tx_application_define() */
static rtosal_threadx_mutex_t *s_init_pool;
static bool s_init_deinit_refused;
static bool s_init_delete_refused;

static rtosal_threadx_mutex_t *s_mutex;
static rtosal_threadx_wake_t *s_wake;
static volatile long s_counter;
static volatile int s_lock_false;
static volatile int s_adders_done;

static TX_THREAD s_ctrl;
static TX_THREAD s_add[2];
static TX_THREAD s_waker;
static UCHAR s_stack_ctrl[STACK_BYTES];
static UCHAR s_stack_add[2][STACK_BYTES];
static UCHAR s_stack_waker[STACK_BYTES];
static CHAR s_name_pool[] = "pool";
static CHAR s_name_ctrl[] = "ctrl";
static CHAR s_name_add[] = "add";
static CHAR s_name_waker[] = "waker";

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
    (void)tx_thread_create(&s_add[k], s_name_add, adder, k, s_stack_add[k], STACK_BYTES, 10U,
                           10U, TX_NO_TIME_SLICE, TX_AUTO_START);
  }
  while (s_adders_done < 2)
  {
    (void)tx_thread_sleep(1U); /* test code: waits for the adders */
  }
  for (k = 0U; k < 2U; k++)
  {
    (void)tx_thread_terminate(&s_add[k]);
    (void)tx_thread_delete(&s_add[k]);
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
  (void)tx_thread_create(&s_waker, s_name_waker, waker, 0U, s_stack_waker, STACK_BYTES, 5U, 5U,
                         TX_NO_TIME_SLICE, TX_AUTO_START);
  t0 = tx_time_get();
  CHECK(rtosal_threadx_wait(wake, 5000U));
  took = tx_time_get() - t0;
  CHECK(took < 100U);
  CHECK(!rtosal_threadx_wait(wake, 100U));
  (void)tx_thread_terminate(&s_waker);
  (void)tx_thread_delete(&s_waker);
  printf("X03 woken after %lu ticks, then timed out (%s)\n", (unsigned long)took, which);
}

static VOID controller(ULONG input)
{
  rtosal_threadx_mutex_t *pool_mutex;
  rtosal_threadx_wake_t *pool_wake;

  (void)input;
  /* X01, made and refused in tx_application_define() */
  CHECK(s_init_static != NULL);
  CHECK(s_init_pool != NULL);
  CHECK(s_init_deinit_refused);
  CHECK(s_init_delete_refused);

  /* X02 */
  run_adders(rtosal_threadx_mutex_init(&s_mutex_storage), "a mutex in our memory");
  pool_mutex = rtosal_threadx_mutex_create(&s_pool);
  run_adders(pool_mutex, "a mutex from the pool");

  /* X03 */
  wake_and_wait(rtosal_threadx_wake_init(&s_wake_storage), "in our memory");
  pool_wake = rtosal_threadx_wake_create(&s_pool);
  wake_and_wait(pool_wake, "from the pool");

  /* X04 */
  CHECK(rtosal_threadx_mutex_deinit(&s_mutex_storage));
  CHECK(rtosal_threadx_mutex_delete(pool_mutex));
  CHECK(rtosal_threadx_wake_deinit(&s_wake_storage));
  CHECK(rtosal_threadx_wake_delete(pool_wake));
  CHECK(rtosal_threadx_mutex_deinit(s_init_static)); /* refused in init, fine from a thread */
  CHECK(rtosal_threadx_mutex_delete(s_init_pool));
  CHECK(rtosal_threadx_mutex_init(NULL) == NULL);
  CHECK(rtosal_threadx_mutex_create(NULL) == NULL);
  CHECK(rtosal_threadx_wake_init(NULL) == NULL);
  CHECK(!rtosal_threadx_mutex_deinit(NULL));
  CHECK(!rtosal_threadx_mutex_delete(NULL));
  CHECK(!rtosal_threadx_lock(NULL, true));
  CHECK(!rtosal_threadx_wait(NULL, 1U));
  rtosal_threadx_wake(NULL);

  printf("%d checks, %d failures\n", s_checks, s_failures);
  exit((s_failures == 0) ? 0 : 1);
}

void tx_application_define(void *first_unused_memory)
{
  (void)first_unused_memory;
  (void)tx_byte_pool_create(&s_pool, s_name_pool, s_pool_memory, (ULONG)sizeof(s_pool_memory));

  /* X01: creating is allowed here; deinit and delete are not. */
  s_init_static = rtosal_threadx_mutex_init(&s_init_storage);
  s_init_pool = rtosal_threadx_mutex_create(&s_pool);
  s_init_deinit_refused = !rtosal_threadx_mutex_deinit(s_init_static);
  s_init_delete_refused = !rtosal_threadx_mutex_delete(s_init_pool);

  (void)tx_thread_create(&s_ctrl, s_name_ctrl, controller, 0U, s_stack_ctrl, STACK_BYTES, 15U,
                         15U, TX_NO_TIME_SLICE, TX_AUTO_START);
}

int main(void)
{
  printf("OpenRTOSAL ThreadX tests (%s, Linux port)\n", RTOSAL_VERSION);
  tx_kernel_enter();
  return 1; /* tx_kernel_enter() doesn't return: the controller exits */
}
