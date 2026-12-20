/**
 * @file rtosal_time_math.h
 * @brief Internal to OpenRTOSAL, not part of its API: tick arithmetic shared by the FreeRTOS,
 *        CMSIS-RTOS2 and ThreadX adapters (time in ms, a one-shot timer's expiry).
 *
 * It is on the include path only because the adapters include it; it may change in any
 * version.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_TIME_MATH_H
#define RTOSAL_TIME_MATH_H

#include <stdbool.h>
#include <stdint.h>

/** (overflow << tick_bits) + ticks, modulo 2^(tick_bits + overflow_bits); tick_bits >= 64
 *  gives ticks alone, a sum >= 64 no mask. Never shifts by 64. */
static inline uint64_t rtosal_ticks_combine(uint64_t overflow, uint64_t ticks,
                                            uint32_t tick_bits, uint32_t overflow_bits)
{
  uint64_t result = ticks;

  if (tick_bits < 64U)
  {
    const uint64_t total_bits = (uint64_t)tick_bits + (uint64_t)overflow_bits;

    result = (overflow << tick_bits) + (ticks & ((((uint64_t)1U) << tick_bits) - 1U));
    if (total_bits < 64U)
    {
      result &= (((uint64_t)1U) << total_bits) - 1U;
    }
  }

  return result;
}

/** @p ticks64 at @p rate ticks per second, as milliseconds (modulo 2^64); no overflow in the
 *  multiply. Rate 0 gives 0. */
static inline uint64_t rtosal_ticks_to_ms64(uint64_t ticks64, uint32_t rate)
{
  uint64_t ms = 0U;

  if (rate != 0U)
  {
    ms = ((ticks64 / rate) * 1000U) + (((ticks64 % rate) * 1000U) / rate);
  }

  return ms;
}

/** True when @p period ticks have passed from @p start to @p now, the difference taken modulo
 *  2^count_bits (count_bits >= 64: no mask). */
static inline bool rtosal_oneshot_expired(uint64_t now, uint64_t start, uint64_t period,
                                          uint32_t count_bits)
{
  uint64_t diff = now - start;

  if (count_bits < 64U)
  {
    diff &= (((uint64_t)1U) << count_bits) - 1U;
  }

  return (diff >= period);
}

#endif /* RTOSAL_TIME_MATH_H */
