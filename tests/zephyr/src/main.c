/* OpenRTOSAL's Zephyr adapter with real Zephyr threads on native_sim (simulated time):
 * R01 the lock excludes (four threads add under it: the total is exact, every call true);
 * R02 a wake before the wait; R03 no wake: false after its time; R04 a wait of 0 blocks for
 * a tick; R05 wakes don't pile up; R06 a wake from another thread; R07 NULL handles. */
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include "rtosal_zephyr.h"

#define THREADS 4
#define ADDS 20000

K_MUTEX_DEFINE(s_mutex);
K_SEM_DEFINE(s_wake, 0, 1);

static const rtosal_lock_fn_t s_lock_fn = rtosal_zephyr_lock; /* the hook types, no cast */
static const rtosal_wake_fn_t s_wake_fn = rtosal_zephyr_wake;

static int s_checks, s_failures;
static long s_counter;
static int s_lock_false;

static void check(bool ok, const char *what, int line)
{
  s_checks++;
  if (!ok) { s_failures++; printk("  FAIL line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

static void adder(void *a, void *b, void *c)
{
  (void)a; (void)b; (void)c;
  for (int i = 0; i < ADDS; i++) {
    if (s_lock_fn(&s_mutex, true)) {
      s_counter++;
      if ((i % 1000) == 0) { k_yield(); } /* let the others contend while it is held */
      if (!s_lock_fn(&s_mutex, false)) { s_lock_false++; }
    }
  }
}

static void late_waker(void *a, void *b, void *c)
{
  (void)a; (void)b; (void)c;
  k_msleep(50);
  s_wake_fn(&s_wake);
}

K_THREAD_STACK_ARRAY_DEFINE(s_stacks, THREADS, 4096);
static struct k_thread s_threads[THREADS];

int main(void)
{
  int64_t t0, elapsed;

  printk("OpenRTOSAL Zephyr tests (%s)\n", RTOSAL_VERSION);

  for (int i = 0; i < THREADS; i++) {
    k_thread_create(&s_threads[i], s_stacks[i], K_THREAD_STACK_SIZEOF(s_stacks[i]), adder,
                    NULL, NULL, NULL, 5, 0, K_NO_WAIT);
  }
  for (int i = 0; i < THREADS; i++) { (void)k_thread_join(&s_threads[i], K_FOREVER); }
  CHECK(s_counter == (long)THREADS * ADDS);
  CHECK(s_lock_false == 0);
  printk("R01 %ld adds\n", s_counter);

  s_wake_fn(&s_wake);
  t0 = k_uptime_get();
  CHECK(rtosal_zephyr_wait(&s_wake, 2000U));
  CHECK((k_uptime_get() - t0) < 100);
  printk("R02 done\n");

  t0 = k_uptime_get();
  CHECK(!rtosal_zephyr_wait(&s_wake, 200U));
  elapsed = k_uptime_get() - t0;
  CHECK((elapsed >= 200) && (elapsed < 1200));
  printk("R03 %lld ms\n", (long long)elapsed);

  t0 = k_uptime_ticks();
  CHECK(!rtosal_zephyr_wait(&s_wake, 0U));
  CHECK((k_uptime_ticks() - t0) >= 1);
  printk("R04 done\n");

  for (int i = 0; i < 5; i++) { s_wake_fn(&s_wake); }
  CHECK(rtosal_zephyr_wait(&s_wake, 100U));
  CHECK(!rtosal_zephyr_wait(&s_wake, 50U));
  printk("R05 done\n");

  t0 = k_uptime_get();
  k_thread_create(&s_threads[0], s_stacks[0], K_THREAD_STACK_SIZEOF(s_stacks[0]), late_waker,
                  NULL, NULL, NULL, 5, 0, K_NO_WAIT);
  CHECK(rtosal_zephyr_wait(&s_wake, 5000U));
  elapsed = k_uptime_get() - t0;
  (void)k_thread_join(&s_threads[0], K_FOREVER);
  CHECK(elapsed < 1000);
  printk("R06 woken after %lld ms\n", (long long)elapsed);

  CHECK(!s_lock_fn(NULL, true));
  CHECK(!s_lock_fn(NULL, false));
  s_wake_fn(NULL);
  CHECK(!rtosal_zephyr_wait(NULL, 10U));
  printk("R07 done\n");

  printk("OPENRTOSAL ZEPHYR: %d checks, %d failures\n", s_checks, s_failures);
  return 0;
}
