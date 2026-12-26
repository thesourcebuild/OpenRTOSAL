/**
 * @file rtosal.h
 * @brief OpenRTOSAL: what every adapter shares: the hook types, the timeout constants, the
 *        thread entry and timer callback types, and the flag-wait modes.
 *
 * Every adapter (rtosal_<rtos>.h) gives a library's lock, wake and wait hooks with one shape
 * (README.md) and, where its RTOS allows, mutexes, semaphores, queues, threads, time, sleep,
 * event and thread flags, timers, memory pools, calloc, free and the scheduler's start; one its
 * configuration can't support isn't declared. Rules: topic docs; details: docs/<rtos>.md.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_H
#define RTOSAL_H

#include <stdbool.h>
#include <stdint.h>

#define RTOSAL_VERSION_MAJOR 0
#define RTOSAL_VERSION_MINOR 6
#define RTOSAL_VERSION_PATCH 2
#define RTOSAL_VERSION "0.6.2"

/** Timeout for calls that wait (not rtosal_<rtos>_wait()): return at once. */
#define RTOSAL_NO_WAIT 0U

/** Timeout for calls that wait: until done; a wait the RTOS ends early is waited again where
 *  the adapter can tell (docs/<rtos>.md). */
#define RTOSAL_WAIT_FOREVER 0xFFFFFFFFU

/** Flag-wait mode (event flags, thread flags): wait until any of the bits is set. */
#define RTOSAL_FLAGS_ANY 0U

/** Flag-wait mode: wait until all of the bits are set. */
#define RTOSAL_FLAGS_ALL 1U

/** Flag-wait mode, ORed with ANY or ALL: on success, clear the bits waited for, atomically. */
#define RTOSAL_FLAGS_CLEAR 2U

#ifdef __cplusplus
extern "C" {
#endif

/** A lock hook: @p take true locks (waiting as long as needed), false unlocks; true when
 *  done. Never from an interrupt. */
typedef bool (*rtosal_lock_fn_t)(void *arg, bool take);

/** A wake hook: wakes the task that waits; returns at once and never waits. */
typedef void (*rtosal_wake_fn_t)(void *arg);

/** A thread's entry: runs with the @p arg given at creation; returning ends the thread (not in
 *  a detached thread on FreeRTOS or CMSIS-FreeRTOS, which must not return: THREADS.md). */
typedef void (*rtosal_thread_fn_t)(void *arg);

/** A timer's callback, with the @p arg given at creation; where it runs: TIMERS.md. A wake
 *  adapter has this shape. */
typedef void (*rtosal_timer_fn_t)(void *arg);

#ifdef __cplusplus
}
#endif

#endif /* RTOSAL_H */
