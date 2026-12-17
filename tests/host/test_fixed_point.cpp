// U1: 17.14 fixed-point arithmetic (src/threads/fixed-point.h).
#include <math.h>

#include "testlib.hpp"
#include "threads/fixed-point.h"

static double to_double(fixed_t x) { return static_cast<double>(x) / FP_F; }

TEST(int_round_trip) {
  for (int n = -5000; n <= 5000; n += 7) {
    CHECK_EQ(fp_to_int_trunc(fp_from_int(n)), n);
    CHECK_EQ(fp_to_int_round(fp_from_int(n)), n);
  }
}

TEST(rounding_at_half) {
  fixed_t half = fp_div_int(fp_from_int(1), 2);
  CHECK_EQ(fp_to_int_round(half), 1);
  CHECK_EQ(fp_to_int_round(-half), -1);
  CHECK_EQ(fp_to_int_trunc(half), 0);
  CHECK_EQ(fp_to_int_round(fp_div_int(fp_from_int(1), 3)), 0);
  CHECK_EQ(fp_to_int_round(fp_div_int(fp_from_int(-1), 3)), 0);
  CHECK_EQ(fp_to_int_round(fp_div_int(fp_from_int(2), 3)), 1);
}

TEST(mul_div_match_reference) {
  srand(1);
  for (int i = 0; i < 20000; i++) {
    double a = (rand() % 200000 - 100000) / 100.0;  // within +-1000
    double b = (rand() % 20000 - 10000) / 100.0;    // within +-100
    fixed_t fa = static_cast<fixed_t>(lrint(a * FP_F));
    fixed_t fb = static_cast<fixed_t>(lrint(b * FP_F));
    double ulp = 1.0 / FP_F;
    CHECK(fabs(to_double(fp_mul(fa, fb)) - to_double(fa) * to_double(fb)) <= ulp);
    if (fb != 0 && fabs(to_double(fb)) > 0.5) {
      CHECK(fabs(to_double(fp_div(fa, fb)) - to_double(fa) / to_double(fb)) <= 2 * ulp);
    }
  }
}

TEST(no_overflow_in_intermediate_product) {
  // 1000.0 * 1000.0 would overflow a 32-bit intermediate.
  fixed_t x = fp_from_int(1000);
  CHECK_EQ(fp_to_int_trunc(fp_mul(x, fp_from_int(100))), 100000);
  CHECK_EQ(fp_to_int_trunc(fp_div(fp_from_int(100000), x)), 100);
}

TEST(add_sub_int_helpers) {
  fixed_t x = fp_from_int(10);
  CHECK_EQ(fp_to_int_trunc(fp_add_int(x, 5)), 15);
  CHECK_EQ(fp_to_int_trunc(fp_sub(x, fp_from_int(3))), 7);
  CHECK_EQ(fp_to_int_trunc(fp_mul_int(x, 3)), 30);
  CHECK_EQ(fp_to_int_trunc(fp_div_int(x, 4)), 2);
}

// load_avg = 59/60 * load_avg + 1/60 * ready.  With one ready thread the
// exact value after t seconds is 1 - (59/60)^t.  The 17.14 constants 59/60
// and 1/60 are truncated, so the fixed-point value settles slightly below
// the ideal one: the error measured over 600 s peaks at about 0.0072, i.e.
// under one unit of 100 * load_avg.  The test pins that bound.
TEST(load_avg_follows_formula) {
  fixed_t load = 0;
  double expected = 0.0;
  for (int t = 1; t <= 600; t++) {
    load = fp_add(fp_mul(fp_div_int(fp_from_int(59), 60), load),
                  fp_mul_int(fp_div_int(fp_from_int(1), 60), 1));
    expected = expected * 59.0 / 60.0 + 1.0 / 60.0;
    CHECK(fabs(to_double(load) - expected) < 0.01);
    CHECK(to_double(load) <= expected + 1e-9);   // truncation only errs low
  }
  // 100 * load_avg after 600 s: ideal 100, fixed point 99.
  int r = fp_to_int_round(fp_mul_int(load, 100));
  CHECK(r >= 99 && r <= 100);
}

// recent_cpu = (2*load)/(2*load+1) * recent_cpu + nice
TEST(recent_cpu_decay) {
  fixed_t load = fp_from_int(1);
  fixed_t cpu = fp_from_int(100);
  fixed_t twice = fp_mul_int(load, 2);
  cpu = fp_add_int(fp_mul(fp_div(twice, fp_add_int(twice, 1)), cpu), 3);
  CHECK(fabs(to_double(cpu) - (2.0 / 3.0 * 100 + 3)) < 0.01);
}
