/**
 * @file cxx_headers.cpp
 * @brief Compiled as C++, never linked or run: the host adapter's helpers give objects that
 *        go to its calls, to the lock and wake hook types and to the thread entry type
 *        without a cast.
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
  (void)rtosal_win32_thread_suspend(thread);
  (void)rtosal_win32_thread_resume(thread);
  (void)rtosal_win32_thread_join(thread);
  (void)(rtosal_win32_thread_self() == other);
  (void)rtosal_win32_thread_delete_heap(thread);
  (void)rtosal_win32_thread_delete_heap(other);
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
  (void)rtosal_pthread_thread_join(thread);
  (void)(rtosal_pthread_thread_self() == other);
  (void)rtosal_pthread_thread_delete_heap(thread);
  (void)rtosal_pthread_thread_delete_static(other);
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
