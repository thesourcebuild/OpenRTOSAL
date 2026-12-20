/* OpenRTOSAL's CMSIS-RTOS2 adapter on Zephyr's CMSIS layer (native_sim). A link check:
 * every adapter function is referenced once, in code that never runs, so the build proves
 * rtosal_cmsis.c compiles and links against the layer (rtosal_cmsis_thread_storage_t from
 * <zephyr/portability/cmsis_types.h> included). What runs is only the queue-size check:
 * queue sizes the layers' 32-bit products would wrap or let through give NULL before any
 * CMSIS call (Zephyr's layer would accept 0x10000 x 0x10000 items in a small buffer), and
 * nothing here calls a thread function, so the layer's thread limits don't matter. */
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/portability/cmsis_types.h>
#include "rtosal_cmsis.h"

/* The hook types take the adapter's functions without a cast. */
static const rtosal_lock_fn_t s_lock_fn = rtosal_cmsis_lock;
static const rtosal_lock_fn_t s_recursive_lock_fn = rtosal_cmsis_recursive_lock;
static const rtosal_wake_fn_t s_wake_fn = rtosal_cmsis_wake;
static const rtosal_wake_fn_t s_queue_wake_fn = rtosal_cmsis_queue_wake;

/* Never true: the calls under it are linked, never run. */
static volatile bool s_link_only;

static int s_checks, s_failures;

static void check(bool ok, const char *what, int line)
{
  s_checks++;
  if (!ok) { s_failures++; printk("  FAIL line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

static struct cmsis_rtos_msgq_cb s_msgq_cb;
static uint32_t s_msgq_items[16]; /* 64 bytes */

static struct cmsis_rtos_mutex_cb s_mutex_cb;
static struct cmsis_rtos_mutex_cb s_recursive_cb;
static struct cmsis_rtos_semaphore_cb s_sem_cb;
static rtosal_cmsis_thread_storage_t s_thread_storage;
K_THREAD_STACK_DEFINE(s_thread_stack, 512);

static void entry(void *arg)
{
  (void)arg;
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
  rtosal_cmsis_thread_t *t;
  /* Through a void * variable: GCC warns on any cast from Zephyr's packed stack element. */
  void *stack = s_thread_stack;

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

  t = rtosal_cmsis_thread_create_static(&s_thread_storage, (uint64_t *)stack,
                                        K_THREAD_STACK_SIZEOF(s_thread_stack), entry, NULL,
                                        osPriorityNormal, "static");
  (void)rtosal_cmsis_thread_set_priority(t, osPriorityAboveNormal);
  (void)rtosal_cmsis_thread_suspend(t);
  (void)rtosal_cmsis_thread_resume(t);
  (void)rtosal_cmsis_thread_join(t);
  (void)rtosal_cmsis_thread_delete_static(t);
  t = rtosal_cmsis_thread_create_heap(0U, entry, NULL, osPriorityNormal, "heap");
  (void)(rtosal_cmsis_thread_self() == t);
  (void)rtosal_cmsis_thread_delete_heap(t);
}

int main(void)
{
  printk("OpenRTOSAL Zephyr CMSIS-RTOS2 link check (%s)\n", RTOSAL_VERSION);

  if (s_link_only)
  {
    link_every_function();
  }

  /* The queue-size check: each gives NULL before any CMSIS call. */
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

  printk("OPENRTOSAL ZEPHYR CMSIS: %d checks, %d failures\n", s_checks, s_failures);
  return 0;
}
