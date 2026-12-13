#include <common.h>
#include <util.h>

static __uint128_t udivmodti4(__uint128_t num, __uint128_t den, __uint128_t *rem)
{
  if (den == 0) {
    /* Trigger hardware #DE (Divide-by-Zero) to match standard CPU behavior */
    volatile uint64_t zero = 0;
    return 1 / zero;
  }

  if (num < den) {
    if (rem) {
      *rem = num;
    }
    return 0;
  }

  if (num == den) {
    if (rem) {
      *rem = 0;
    }
    return 1;
  }

  __uint128_t quot = 0;
  __uint128_t cur = 0;

  for (int bit = 127; bit >= 0; bit--) {
    cur = (cur << 1) | ((num >> bit) & 1);
    if (cur >= den) {
      cur -= den;
      quot |= ((__uint128_t)1 << bit);
    }
  }

  if (rem) {
    *rem = cur;
  }
  return quot;
}

__uint128_t __udivti3(__uint128_t a, __uint128_t b)
{
  return udivmodti4(a, b, 0);
}

__uint128_t __umodti3(__uint128_t a, __uint128_t b)
{
  __uint128_t rem = 0;
  udivmodti4(a, b, &rem);
  return rem;
}