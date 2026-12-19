/**
 * @file cxx_headers.cpp
 * @brief Compiled as C++, never linked or run: the host adapter's helpers pass their objects
 *        to its wait and to the two hook types without a cast.
 *
 * SPDX-License-Identifier: MIT
 */

#if defined(_WIN32)
#include "rtosal_win32.h"
#else
#include "rtosal_pthread.h"
#endif

void rtosal_cxx_headers_check(void);

void rtosal_cxx_headers_check(void)
{
#if defined(_WIN32)
  static rtosal_win32_mutex_t storage;
  const rtosal_lock_fn_t lock_hook = rtosal_win32_lock;
  const rtosal_wake_fn_t wake_hook = rtosal_win32_wake;
  rtosal_win32_mutex_t *lock = rtosal_win32_mutex_init(&storage);
  HANDLE wake = rtosal_win32_wake_create();

  (void)lock_hook(lock, true); /* the object converts to the hook's void * */
  wake_hook(wake);
  (void)rtosal_win32_wait(wake, 1U); /* and goes to the typed wait as it is */
  (void)rtosal_win32_wake_delete(wake);
  (void)rtosal_win32_mutex_deinit(lock);
#else
  static rtosal_pthread_mutex_t storage;
  static rtosal_pthread_wake_t wake_storage;
  const rtosal_lock_fn_t lock_hook = rtosal_pthread_lock;
  const rtosal_wake_fn_t wake_hook = rtosal_pthread_wake;
  rtosal_pthread_mutex_t *lock = rtosal_pthread_mutex_init(&storage);
  rtosal_pthread_wake_t *wake = rtosal_pthread_wake_init(&wake_storage);
  rtosal_pthread_wake_t *heap_wake = rtosal_pthread_wake_create();

  (void)lock_hook(lock, true);
  wake_hook(wake);
  (void)rtosal_pthread_wait(wake, 1U);
  (void)rtosal_pthread_wait(heap_wake, 1U);
  (void)rtosal_pthread_wake_delete(heap_wake);
  (void)rtosal_pthread_wake_deinit(wake);
  (void)rtosal_pthread_mutex_deinit(lock);
#endif
}
