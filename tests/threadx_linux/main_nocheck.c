/* OpenRTOSAL's ThreadX adapter built with TX_DISABLE_ERROR_CHECKING (this file and
 * rtosal_threadx.c call ThreadX's entry points without error checking; the library stays as
 * built).
 * X08 in tx_application_define(): one thread in our memory and one from a byte pool are
 *     created; join, delete_static, delete_heap and set_priority are refused and
 *     thread_self() is NULL. Without error checking ThreadX itself would not refuse them
 *     (priority change and terminate succeed there), so only the adapter's own
 *     tx_thread_identify() check gives false. The thread in our memory then reports: it is
 *     still ready with its priority unchanged, the heap thread ran and is joined and deleted
 *     from a thread, and the process exits 0 with no failure. */
#include <stdio.h>
#include <stdlib.h>
#include "tx_api.h"
#include "rtosal_threadx.h"

#ifndef TX_DISABLE_ERROR_CHECKING
#error "main_nocheck.c tests the adapter without ThreadX's error checking"
#endif

#define STACK_WORDS 4096U
#define HEAP_STACK_BYTES 4096U
#define REPORTER_PRIORITY 10U
#define WORKER_PRIORITY 12U

static int s_checks;
static int s_failures;

static UCHAR s_pool_memory[32768];
static TX_BYTE_POOL s_pool;
static CHAR s_name_pool[] = "pool";
static rtosal_threadx_thread_t s_reporter_storage;
static ULONG s_reporter_stack[STACK_WORDS];
static rtosal_threadx_thread_t *s_reporter;
static rtosal_threadx_thread_t *s_worker;
static int s_worker_runs;
static bool s_join_refused;
static bool s_delete_static_refused;
static bool s_delete_heap_refused;
static bool s_set_priority_refused;
static bool s_self_null;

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

static void worker_entry(void *arg)
{
  int *runs = (int *)arg;

  *runs = *runs + 1;
}

static void reporter_entry(void *arg)
{
  UINT state = TX_COMPLETED;
  UINT priority = 0U;

  (void)arg;
  CHECK(s_worker != NULL);
  CHECK(s_join_refused);
  CHECK(s_delete_static_refused);
  CHECK(s_delete_heap_refused);
  CHECK(s_set_priority_refused);
  CHECK(s_self_null);

  /* the refused delete_static left this thread alone, and its priority is unchanged */
  CHECK(tx_thread_info_get(&s_reporter->thread, TX_NULL, &state, TX_NULL, &priority, TX_NULL,
                           TX_NULL, TX_NULL, TX_NULL) == TX_SUCCESS);
  CHECK(state == TX_READY);
  CHECK(priority == REPORTER_PRIORITY);
  CHECK(rtosal_threadx_thread_self() == s_reporter);

  /* the refused delete_heap left the heap thread alone: it runs and ends; from a thread,
   * join and delete work */
  CHECK(rtosal_threadx_thread_join(s_worker));
  CHECK(s_worker_runs == 1);
  CHECK(rtosal_threadx_thread_delete_heap(s_worker));

  printf("X08 without error checking: join, delete and set_priority refused in "
         "tx_application_define()\n");
  printf("%d checks, %d failures\n", s_checks, s_failures);
  exit((s_failures == 0) ? 0 : 1);
}

void tx_application_define(void *first_unused_memory)
{
  (void)first_unused_memory;
  (void)tx_byte_pool_create(&s_pool, s_name_pool, s_pool_memory, (ULONG)sizeof(s_pool_memory));

  s_reporter = rtosal_threadx_thread_create_static(&s_reporter_storage, s_reporter_stack,
                                                   (uint32_t)sizeof(s_reporter_stack),
                                                   reporter_entry, NULL, REPORTER_PRIORITY,
                                                   "reporter");
  if (s_reporter == NULL)
  {
    printf("X08: the reporting thread wasn't created\n");
    exit(1);
  }
  s_worker = rtosal_threadx_thread_create_heap(&s_pool, HEAP_STACK_BYTES, worker_entry,
                                               &s_worker_runs, WORKER_PRIORITY, "worker");

  s_join_refused = !rtosal_threadx_thread_join(s_reporter);
  s_delete_static_refused = !rtosal_threadx_thread_delete_static(s_reporter);
  s_delete_heap_refused = !rtosal_threadx_thread_delete_heap(s_worker);
  s_set_priority_refused = !rtosal_threadx_thread_set_priority(s_reporter, 5U);
  s_self_null = (rtosal_threadx_thread_self() == NULL);
}

int main(void)
{
  printf("OpenRTOSAL ThreadX tests without error checking (%s, Linux port)\n", RTOSAL_VERSION);
  tx_kernel_enter();
  return 1; /* tx_kernel_enter() doesn't return: the reporting thread exits */
}
