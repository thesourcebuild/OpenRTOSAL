/**
 * @file cxx_headers.cpp
 * @brief Compiled as C++, never linked or run: the host adapter's helpers give objects that
 *        go to its calls, to the lock and wake hook types and to the thread entry type
 *        without a cast; the wake is a timer callback, and the event flags, timer and pool
 *        handles go to their calls as they are; a detached thread takes the C++ entry, and
 *        calloc, free and sleep compile.
 *
 * SPDX-License-Identifier: MIT
 */

#if defined(_WIN32)
#include "rtosal_win32.h"
#else
#include "rtosal_pthread.h"
#endif

void rtosal_cxx_headers_check(void);

/* A thread entry: a plain C++ function passes as rtosal_thread_fn_t. */
static void cxx_entry(void *arg)
{
  (void)arg;
}

#if defined(_WIN32)
void rtosal_cxx_headers_check(void)
{
  static rtosal_win32_mutex_t storage;
  static rtosal_win32_recursive_mutex_t recursive_storage;
  static rtosal_win32_semaphore_t semaphore_storage;
  static rtosal_win32_queue_t queue_storage;
  static unsigned char items[4U * sizeof(uint32_t)];
  static const uint32_t poll_item = 1U;
  const rtosal_lock_fn_t lock_hook = rtosal_win32_lock;
  const rtosal_lock_fn_t recursive_hook = rtosal_win32_recursive_lock;
  const rtosal_wake_fn_t wake_hook = rtosal_win32_wake;
  const rtosal_wake_fn_t queue_wake_hook = rtosal_win32_queue_wake;
  const rtosal_thread_fn_t entry = cxx_entry;
  rtosal_win32_mutex_t *lock = rtosal_win32_mutex_create_static(&storage);
  rtosal_win32_mutex_t *heap_lock = rtosal_win32_mutex_create_heap();
  rtosal_win32_recursive_mutex_t *recursive =
      rtosal_win32_recursive_mutex_create_static(&recursive_storage);
  rtosal_win32_recursive_mutex_t *heap_recursive = rtosal_win32_recursive_mutex_create_heap();
  rtosal_win32_semaphore_t *semaphore =
      rtosal_win32_semaphore_create_static(&semaphore_storage, 1U, 0U);
  rtosal_win32_semaphore_t *heap_semaphore = rtosal_win32_semaphore_create_heap(2U, 1U);
  rtosal_win32_queue_t *queue = rtosal_win32_queue_create_static(&queue_storage, items, 4U, 4U);
  rtosal_win32_queue_t *heap_queue = rtosal_win32_queue_create_heap(4U, 4U);
  rtosal_win32_queue_wake_t queue_wake_arg = {queue, &poll_item};
  rtosal_win32_thread_t *thread =
      rtosal_win32_thread_create_heap(0U, cxx_entry, NULL, THREAD_PRIORITY_NORMAL, "cxx");
  rtosal_win32_thread_t *other = rtosal_win32_thread_create_heap(0U, entry, &storage, 0, NULL);
  HANDLE wake = rtosal_win32_wake_create_heap();
  uint32_t item = 0U;
  static rtosal_win32_event_flags_t flags_storage;
  static rtosal_win32_timer_t timer_storage;
  static rtosal_win32_pool_t pool_storage;
  static rtosal_win32_pool_word_t pool_buffer[RTOSAL_WIN32_POOL_WORDS(16U, 4U)];
  const rtosal_timer_fn_t timer_wake = rtosal_win32_wake; /* a wake is a timer callback */
  rtosal_win32_event_flags_t *flags = rtosal_win32_event_flags_create_static(&flags_storage);
  rtosal_win32_event_flags_t *heap_flags = rtosal_win32_event_flags_create_heap();
  rtosal_win32_timer_t *timer =
      rtosal_win32_timer_create_static(&timer_storage, timer_wake, wake, 10U, true);
  rtosal_win32_timer_t *heap_timer = rtosal_win32_timer_create_heap(cxx_entry, NULL, 10U, false);
  rtosal_win32_pool_t *pool = rtosal_win32_pool_create_static(
      &pool_storage, pool_buffer, RTOSAL_WIN32_POOL_WORDS(16U, 4U), 16U, 4U);
  rtosal_win32_pool_t *heap_pool = rtosal_win32_pool_create_heap(16U, 4U);
  void *block = rtosal_win32_pool_alloc(pool, RTOSAL_NO_WAIT);
  uint32_t got = 0U;
  uint64_t ms64 = rtosal_win32_time_ms64();
  uint32_t ms = rtosal_win32_time_ms();

  (void)lock_hook(lock, true); /* the objects convert to the hooks' void * */
  (void)lock_hook(heap_lock, true);
  (void)recursive_hook(recursive, true);
  wake_hook(wake);
  queue_wake_hook(&queue_wake_arg);
  (void)rtosal_win32_wait(wake, 1U); /* and go to the typed calls as they are */
  (void)rtosal_win32_mutex_lock(lock, RTOSAL_NO_WAIT);
  (void)rtosal_win32_mutex_unlock(lock);
  (void)rtosal_win32_recursive_mutex_lock(heap_recursive, RTOSAL_WAIT_FOREVER);
  (void)rtosal_win32_recursive_mutex_unlock(heap_recursive);
  (void)rtosal_win32_semaphore_give(semaphore);
  (void)rtosal_win32_semaphore_take(heap_semaphore, 10U);
  (void)rtosal_win32_semaphore_count(semaphore);
  (void)rtosal_win32_queue_send(heap_queue, &item, RTOSAL_NO_WAIT);
  (void)rtosal_win32_queue_receive(queue, &item, RTOSAL_NO_WAIT);
  (void)rtosal_win32_queue_peek(queue, &item);
  (void)rtosal_win32_queue_count(queue);
  (void)rtosal_win32_queue_reset(queue);
  (void)rtosal_win32_thread_set_priority(thread, THREAD_PRIORITY_NORMAL);
  (void)rtosal_win32_thread_flags_set(thread, 1U);
  (void)rtosal_win32_thread_flags_wait(1U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR, 10U, &got);
  (void)rtosal_win32_thread_flags_clear(1U);
  (void)rtosal_win32_thread_flags_get();
  (void)rtosal_win32_event_flags_set(flags, 1U);
  (void)rtosal_win32_event_flags_wait(heap_flags, 3U, RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT, &got);
  (void)rtosal_win32_event_flags_clear(flags, 1U);
  (void)rtosal_win32_event_flags_get(flags);
  (void)rtosal_win32_timer_start(timer);
  (void)rtosal_win32_timer_set_period(heap_timer, 20U);
  (void)rtosal_win32_timer_is_active(timer);
  (void)rtosal_win32_timer_stop(timer);
  (void)rtosal_win32_pool_free(pool, block);
  (void)rtosal_win32_pool_available(heap_pool);
  (void)(ms64 + ms);
  (void)rtosal_win32_pool_delete_heap(heap_pool);
  (void)rtosal_win32_pool_delete_static(pool);
  (void)rtosal_win32_timer_delete_heap(heap_timer);
  (void)rtosal_win32_timer_delete_static(timer);
  (void)rtosal_win32_event_flags_delete_heap(heap_flags);
  (void)rtosal_win32_event_flags_delete_static(flags);
  (void)rtosal_win32_thread_suspend(thread);
  (void)rtosal_win32_thread_resume(thread);
  (void)rtosal_win32_thread_join(thread);
  (void)(rtosal_win32_thread_self() == other);
  (void)rtosal_win32_thread_delete_heap(thread);
  (void)rtosal_win32_thread_delete_heap(other);
  (void)rtosal_win32_thread_create_detached(0U, cxx_entry, NULL, THREAD_PRIORITY_NORMAL, "cxx");
  (void)rtosal_win32_thread_create_detached(0U, entry, NULL, THREAD_PRIORITY_NORMAL, NULL);
  rtosal_win32_free(rtosal_win32_calloc(4U, 4U));
  rtosal_win32_sleep_ms(1U);
  (void)rtosal_win32_wake_delete_heap(wake);
  (void)rtosal_win32_queue_delete_heap(heap_queue);
  (void)rtosal_win32_queue_delete_static(queue);
  (void)rtosal_win32_semaphore_delete_heap(heap_semaphore);
  (void)rtosal_win32_semaphore_delete_static(semaphore);
  (void)rtosal_win32_recursive_mutex_delete_heap(heap_recursive);
  (void)rtosal_win32_recursive_mutex_delete_static(recursive);
  (void)rtosal_win32_mutex_delete_heap(heap_lock);
  (void)rtosal_win32_mutex_delete_static(lock);
}
#else
void rtosal_cxx_headers_check(void)
{
  static rtosal_pthread_mutex_t storage;
  static rtosal_pthread_recursive_mutex_t recursive_storage;
  static rtosal_pthread_wake_t wake_storage;
  static rtosal_pthread_semaphore_t semaphore_storage;
  static rtosal_pthread_queue_t queue_storage;
  static rtosal_pthread_thread_t thread_storage;
  static unsigned char items[4U * sizeof(uint32_t)];
  static unsigned char stack[65536];
  static const uint32_t poll_item = 1U;
  const rtosal_lock_fn_t lock_hook = rtosal_pthread_lock;
  const rtosal_lock_fn_t recursive_hook = rtosal_pthread_recursive_lock;
  const rtosal_wake_fn_t wake_hook = rtosal_pthread_wake;
  const rtosal_wake_fn_t queue_wake_hook = rtosal_pthread_queue_wake;
  const rtosal_thread_fn_t entry = cxx_entry;
  rtosal_pthread_mutex_t *lock = rtosal_pthread_mutex_create_static(&storage);
  rtosal_pthread_mutex_t *heap_lock = rtosal_pthread_mutex_create_heap();
  rtosal_pthread_recursive_mutex_t *recursive =
      rtosal_pthread_recursive_mutex_create_static(&recursive_storage);
  rtosal_pthread_recursive_mutex_t *heap_recursive =
      rtosal_pthread_recursive_mutex_create_heap();
  rtosal_pthread_wake_t *wake = rtosal_pthread_wake_create_static(&wake_storage);
  rtosal_pthread_wake_t *heap_wake = rtosal_pthread_wake_create_heap();
  rtosal_pthread_semaphore_t *semaphore =
      rtosal_pthread_semaphore_create_static(&semaphore_storage, 1U, 0U);
  rtosal_pthread_semaphore_t *heap_semaphore = rtosal_pthread_semaphore_create_heap(2U, 1U);
  rtosal_pthread_queue_t *queue =
      rtosal_pthread_queue_create_static(&queue_storage, items, 4U, 4U);
  rtosal_pthread_queue_t *heap_queue = rtosal_pthread_queue_create_heap(4U, 4U);
  rtosal_pthread_queue_wake_t queue_wake_arg = {queue, &poll_item};
  rtosal_pthread_thread_t *thread =
      rtosal_pthread_thread_create_heap(0U, cxx_entry, NULL, 0, "cxx");
  rtosal_pthread_thread_t *other = rtosal_pthread_thread_create_static(
      &thread_storage, stack, sizeof(stack), entry, &storage, 0, NULL);
  uint32_t item = 0U;
  static rtosal_pthread_event_flags_t flags_storage;
  static rtosal_pthread_timer_t timer_storage;
  static rtosal_pthread_pool_t pool_storage;
  static rtosal_pthread_pool_word_t pool_buffer[RTOSAL_PTHREAD_POOL_WORDS(16U, 4U)];
  const rtosal_timer_fn_t timer_wake = rtosal_pthread_wake; /* a wake is a timer callback */
  rtosal_pthread_event_flags_t *flags = rtosal_pthread_event_flags_create_static(&flags_storage);
  rtosal_pthread_event_flags_t *heap_flags = rtosal_pthread_event_flags_create_heap();
  rtosal_pthread_timer_t *timer =
      rtosal_pthread_timer_create_static(&timer_storage, timer_wake, wake, 10U, true);
  rtosal_pthread_timer_t *heap_timer =
      rtosal_pthread_timer_create_heap(cxx_entry, NULL, 10U, false);
  rtosal_pthread_pool_t *pool = rtosal_pthread_pool_create_static(
      &pool_storage, pool_buffer, RTOSAL_PTHREAD_POOL_WORDS(16U, 4U), 16U, 4U);
  rtosal_pthread_pool_t *heap_pool = rtosal_pthread_pool_create_heap(16U, 4U);
  void *block = rtosal_pthread_pool_alloc(pool, RTOSAL_NO_WAIT);
  uint32_t got = 0U;
  uint64_t ms64 = rtosal_pthread_time_ms64();
  uint32_t ms = rtosal_pthread_time_ms();

  (void)lock_hook(lock, true); /* the objects convert to the hooks' void * */
  (void)lock_hook(heap_lock, true);
  (void)recursive_hook(recursive, true);
  wake_hook(wake);
  queue_wake_hook(&queue_wake_arg);
  (void)rtosal_pthread_wait(wake, 1U); /* and go to the typed calls as they are */
  (void)rtosal_pthread_wait(heap_wake, 1U);
  (void)rtosal_pthread_mutex_lock(lock, RTOSAL_NO_WAIT);
  (void)rtosal_pthread_mutex_unlock(lock);
  (void)rtosal_pthread_recursive_mutex_lock(heap_recursive, RTOSAL_WAIT_FOREVER);
  (void)rtosal_pthread_recursive_mutex_unlock(heap_recursive);
  (void)rtosal_pthread_semaphore_give(semaphore);
  (void)rtosal_pthread_semaphore_take(heap_semaphore, 10U);
  (void)rtosal_pthread_semaphore_count(semaphore);
  (void)rtosal_pthread_queue_send(heap_queue, &item, RTOSAL_NO_WAIT);
  (void)rtosal_pthread_queue_receive(queue, &item, RTOSAL_NO_WAIT);
  (void)rtosal_pthread_queue_peek(queue, &item);
  (void)rtosal_pthread_queue_count(queue);
  (void)rtosal_pthread_queue_reset(queue);
  (void)rtosal_pthread_thread_set_priority(thread, 0);
  (void)rtosal_pthread_thread_flags_set(thread, 1U);
  (void)rtosal_pthread_thread_flags_wait(1U, RTOSAL_FLAGS_ANY | RTOSAL_FLAGS_CLEAR, 10U, &got);
  (void)rtosal_pthread_thread_flags_clear(1U);
  (void)rtosal_pthread_thread_flags_get();
  (void)rtosal_pthread_event_flags_set(flags, 1U);
  (void)rtosal_pthread_event_flags_wait(heap_flags, 3U, RTOSAL_FLAGS_ALL, RTOSAL_NO_WAIT, &got);
  (void)rtosal_pthread_event_flags_clear(flags, 1U);
  (void)rtosal_pthread_event_flags_get(flags);
  (void)rtosal_pthread_timer_start(timer);
  (void)rtosal_pthread_timer_set_period(heap_timer, 20U);
  (void)rtosal_pthread_timer_is_active(timer);
  (void)rtosal_pthread_timer_stop(timer);
  (void)rtosal_pthread_pool_free(pool, block);
  (void)rtosal_pthread_pool_available(heap_pool);
  (void)(ms64 + ms);
  (void)rtosal_pthread_pool_delete_heap(heap_pool);
  (void)rtosal_pthread_pool_delete_static(pool);
  (void)rtosal_pthread_timer_delete_heap(heap_timer);
  (void)rtosal_pthread_timer_delete_static(timer);
  (void)rtosal_pthread_event_flags_delete_heap(heap_flags);
  (void)rtosal_pthread_event_flags_delete_static(flags);
  (void)rtosal_pthread_thread_join(thread);
  (void)(rtosal_pthread_thread_self() == other);
  (void)rtosal_pthread_thread_delete_heap(thread);
  (void)rtosal_pthread_thread_delete_static(other);
  (void)rtosal_pthread_thread_create_detached(0U, cxx_entry, NULL, 0, "cxx");
  (void)rtosal_pthread_thread_create_detached(0U, entry, NULL, 0, NULL);
  rtosal_pthread_free(rtosal_pthread_calloc(4U, 4U));
  rtosal_pthread_sleep_ms(1U);
  (void)rtosal_pthread_wake_delete_heap(heap_wake);
  (void)rtosal_pthread_wake_delete_static(wake);
  (void)rtosal_pthread_queue_delete_heap(heap_queue);
  (void)rtosal_pthread_queue_delete_static(queue);
  (void)rtosal_pthread_semaphore_delete_heap(heap_semaphore);
  (void)rtosal_pthread_semaphore_delete_static(semaphore);
  (void)rtosal_pthread_recursive_mutex_delete_heap(heap_recursive);
  (void)rtosal_pthread_recursive_mutex_delete_static(recursive);
  (void)rtosal_pthread_mutex_delete_heap(heap_lock);
  (void)rtosal_pthread_mutex_delete_static(lock);
}
#endif
