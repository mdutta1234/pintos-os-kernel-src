#ifndef THREADS_FIXED_POINT_H
#define THREADS_FIXED_POINT_H

#include <stdint.h>

/* 17.14 fixed-point arithmetic, used by the MLFQS scheduler. */
typedef int fixed_t;

#define FP_F (1 << 14)

static inline fixed_t fp_from_int (int n) { return n * FP_F; }
static inline int fp_to_int_trunc (fixed_t x) { return x / FP_F; }
static inline int fp_to_int_round (fixed_t x)
{
  return x >= 0 ? (x + FP_F / 2) / FP_F : (x - FP_F / 2) / FP_F;
}
static inline fixed_t fp_add (fixed_t x, fixed_t y) { return x + y; }
static inline fixed_t fp_sub (fixed_t x, fixed_t y) { return x - y; }
static inline fixed_t fp_add_int (fixed_t x, int n) { return x + n * FP_F; }
static inline fixed_t fp_mul (fixed_t x, fixed_t y)
{
  return (fixed_t) (((int64_t) x) * y / FP_F);
}
static inline fixed_t fp_mul_int (fixed_t x, int n) { return x * n; }
static inline fixed_t fp_div (fixed_t x, fixed_t y)
{
  return (fixed_t) (((int64_t) x) * FP_F / y);
}
static inline fixed_t fp_div_int (fixed_t x, int n) { return x / n; }

#endif /* threads/fixed-point.h */
