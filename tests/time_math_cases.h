/**
 * @file time_math_cases.h
 * @brief The internal time-math helpers on synthetic inputs, shared by the host test and the
 *        FreeRTOS POSIX test: rtosal_time_math_cases() returns the number of failures.
 *
 * Inputs pass through volatile so constant folding can't hide a runtime shift (UBSan sees it).
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RTOSAL_TIME_MATH_CASES_H
#define RTOSAL_TIME_MATH_CASES_H

#include <stdio.h>

#include "rtosal_time_math.h"

static int rtosal_time_math_case(bool ok, const char *what, int line)
{
  if (!ok)
  {
    printf("FAIL time math line %d: %s\n", line, what);
  }
  return ok ? 0 : 1;
}

#define RTOSAL_TM_CHECK(cond) \
  failures += rtosal_time_math_case((cond), #cond, (int)__LINE__)

/* Pass a value through a volatile, so the compiler can't fold the call. */
static uint64_t rtosal_tm_u64(uint64_t v)
{
  volatile uint64_t copy = v;
  return copy;
}

static uint32_t rtosal_tm_u32(uint32_t v)
{
  volatile uint32_t copy = v;
  return copy;
}

static int rtosal_time_math_cases(void)
{
  int failures = 0;
  static const uint32_t overflow_widths[4] = {8U, 16U, 32U, 64U};
  static const uint32_t tick_widths[3] = {16U, 32U, 64U};
  static const uint32_t rates[4] = {100U, 250U, 1000U, 1024U};
  uint32_t i;
  uint32_t j;

  /* ticks_combine: every (tick width, overflow width) pair. */
  for (i = 0U; i < 3U; i++)
  {
    for (j = 0U; j < 4U; j++)
    {
      const uint32_t tb = rtosal_tm_u32(tick_widths[i]);
      const uint32_t ob = rtosal_tm_u32(overflow_widths[j]);
      const uint64_t total = (uint64_t)tb + (uint64_t)ob;
      const uint64_t tick_max = (tb >= 64U) ? UINT64_MAX : ((((uint64_t)1U) << tb) - 1U);
      uint64_t r;

      /* No overflow yet: the ticks alone. */
      r = rtosal_ticks_combine(rtosal_tm_u64(0U), rtosal_tm_u64(12345U), tb, ob);
      RTOSAL_TM_CHECK(r == 12345U);

      if (tb < 64U)
      {
        /* One overflow: exactly 2^tb above the ticks. */
        r = rtosal_ticks_combine(rtosal_tm_u64(1U), rtosal_tm_u64(5U), tb, ob);
        RTOSAL_TM_CHECK(r == ((((uint64_t)1U) << tb) + 5U));

        /* The last tick before an overflow and the first after: consecutive. */
        {
          const uint64_t before = rtosal_ticks_combine(rtosal_tm_u64(2U),
                                                       rtosal_tm_u64(tick_max), tb, ob);
          const uint64_t after = rtosal_ticks_combine(rtosal_tm_u64(3U), rtosal_tm_u64(0U),
                                                      tb, ob);
          RTOSAL_TM_CHECK((uint64_t)(after - before) == 1U);
        }

        /* The overflow count wraps: the combined count wraps modulo 2^(tb + ob). */
        if ((total < 64U) && (ob < 64U))
        {
          const uint64_t ov_max = (((uint64_t)1U) << ob) - 1U;
          const uint64_t last = rtosal_ticks_combine(rtosal_tm_u64(ov_max),
                                                     rtosal_tm_u64(tick_max), tb, ob);
          const uint64_t first = rtosal_ticks_combine(rtosal_tm_u64(ov_max + 1U),
                                                      rtosal_tm_u64(0U), tb, ob);
          RTOSAL_TM_CHECK(last == ((((uint64_t)1U) << total) - 1U));
          RTOSAL_TM_CHECK(first == 0U);
        }
        else
        {
          /* A sum of 64 or more: no mask; the count wraps modulo 2^64. */
          const uint64_t r2 = rtosal_ticks_combine(rtosal_tm_u64(UINT64_MAX),
                                                   rtosal_tm_u64(tick_max), tb, ob);
          RTOSAL_TM_CHECK(r2 == (uint64_t)((UINT64_MAX << tb) + tick_max));
        }
      }
      else
      {
        /* 64-bit ticks: the overflow count is ignored. */
        r = rtosal_ticks_combine(rtosal_tm_u64(7U), rtosal_tm_u64(UINT64_MAX), tb, ob);
        RTOSAL_TM_CHECK(r == UINT64_MAX);
      }
    }
  }

  /* The Cortex-M / RP2040 case: 32-bit ticks and a 32-bit overflow count, a sum of 64. */
  RTOSAL_TM_CHECK(rtosal_ticks_combine(rtosal_tm_u64(0xFFFFFFFFU), rtosal_tm_u64(0xFFFFFFFFU),
                                       rtosal_tm_u32(32U), rtosal_tm_u32(32U)) == UINT64_MAX);

  /* ticks_to_ms64 at several rates. */
  for (i = 0U; i < 4U; i++)
  {
    const uint32_t rate = rtosal_tm_u32(rates[i]);
    const uint64_t one_second = rtosal_tm_u64(rate);

    RTOSAL_TM_CHECK(rtosal_ticks_to_ms64(one_second, rate) == 1000U);
    RTOSAL_TM_CHECK(rtosal_ticks_to_ms64(one_second * 3600U, rate) == 3600000U);
    RTOSAL_TM_CHECK(rtosal_ticks_to_ms64(rtosal_tm_u64(0U), rate) == 0U);
    /* Never runs backwards from one tick to the next. */
    RTOSAL_TM_CHECK(rtosal_ticks_to_ms64(rtosal_tm_u64(rate + 1U), rate) >=
                    rtosal_ticks_to_ms64(rtosal_tm_u64(rate), rate));
  }
  RTOSAL_TM_CHECK(rtosal_ticks_to_ms64(rtosal_tm_u64(1U), rtosal_tm_u32(1024U)) == 0U);
  RTOSAL_TM_CHECK(rtosal_ticks_to_ms64(rtosal_tm_u64(1023U), rtosal_tm_u32(1024U)) == 999U);
  RTOSAL_TM_CHECK(rtosal_ticks_to_ms64(rtosal_tm_u64(5U), rtosal_tm_u32(0U)) == 0U);
  /* A large count: no overflow in the multiply (ticks64 * 1000 would). */
  RTOSAL_TM_CHECK(rtosal_ticks_to_ms64(rtosal_tm_u64(UINT64_MAX / 100U), rtosal_tm_u32(1000U)) ==
                  (UINT64_MAX / 100U));

  /* time_ms wraps cleanly modulo 2^32 at a rate that divides 1000. */
  {
    const uint64_t t0 = rtosal_tm_u64(0xFFFFFFF0ULL);
    const uint32_t a = (uint32_t)rtosal_ticks_to_ms64(t0, rtosal_tm_u32(1000U));
    const uint32_t b = (uint32_t)rtosal_ticks_to_ms64(t0 + 32U, rtosal_tm_u32(1000U));
    RTOSAL_TM_CHECK((uint32_t)(b - a) == 32U);
  }

  /* oneshot_expired with 24, 32 and 64 bits, across a 2^count_bits wrap. */
  {
    static const uint32_t widths[3] = {24U, 32U, 64U};
    for (i = 0U; i < 3U; i++)
    {
      const uint32_t w = rtosal_tm_u32(widths[i]);
      const uint64_t mask = (w >= 64U) ? UINT64_MAX : ((((uint64_t)1U) << w) - 1U);
      const uint64_t start = rtosal_tm_u64(mask - 10U); /* 11 ticks before the wrap */

      RTOSAL_TM_CHECK(!rtosal_oneshot_expired(start, start, 100U, w));
      RTOSAL_TM_CHECK(!rtosal_oneshot_expired((start + 99U) & mask, start, 100U, w));
      RTOSAL_TM_CHECK(rtosal_oneshot_expired((start + 100U) & mask, start, 100U, w));
      RTOSAL_TM_CHECK(rtosal_oneshot_expired((start + 150U) & mask, start, 100U, w));
      RTOSAL_TM_CHECK(rtosal_oneshot_expired(start, start, 0U, w));
    }
  }

  return failures;
}

#undef RTOSAL_TM_CHECK

#endif /* RTOSAL_TIME_MATH_CASES_H */
