// U5: percentile and statistics code (src/turbo/stats.hpp).
#include <algorithm>
#include <random>
#include <vector>

#include "testlib.hpp"
#include "turbo/stats.hpp"

TEST(sorts_like_std_sort) {
  std::mt19937 rng(7);
  for (size_t n : {1u, 2u, 3u, 10u, 100u, 1000u, 4097u}) {
    std::vector<uint32_t> a(n);
    for (auto& x : a) x = rng() % 1000;
    auto b = a;
    turbo::sort_samples(a.data(), a.size());
    std::sort(b.begin(), b.end());
    CHECK(a == b);
  }
}

TEST(known_percentiles_1_to_1000) {
  std::vector<uint32_t> a(1000);
  for (uint32_t i = 0; i < 1000; i++) a[i] = 1000 - i;  // reversed 1..1000
  turbo::Summary s = turbo::summarize(a.data(), a.size());
  CHECK_EQ(s.min, 1u);
  CHECK_EQ(s.max, 1000u);
  CHECK_EQ(s.p50, 501u);   // index 500 of sorted 1..1000
  CHECK_EQ(s.p90, 901u);
  CHECK_EQ(s.p99, 991u);
  CHECK_EQ(s.p999, 1000u); // index 999
  CHECK_EQ(s.iqr, 500u);   // 751 - 251
}

TEST(single_sample) {
  uint32_t one[1] = {42};
  turbo::Summary s = turbo::summarize(one, 1);
  CHECK_EQ(s.min, 42u);
  CHECK_EQ(s.p50, 42u);
  CHECK_EQ(s.p999, 42u);
  CHECK_EQ(s.max, 42u);
  CHECK_EQ(s.iqr, 0u);
}

TEST(constant_samples_have_zero_spread) {
  std::vector<uint32_t> a(500, 77);
  turbo::Summary s = turbo::summarize(a.data(), a.size());
  CHECK_EQ(s.min, s.max);
  CHECK_EQ(s.iqr, 0u);
}

TEST(tail_outlier_shows_only_in_high_percentiles) {
  std::vector<uint32_t> a(10000, 100);
  a[0] = 1000000;  // one huge outlier
  turbo::Summary s = turbo::summarize(a.data(), a.size());
  CHECK_EQ(s.p50, 100u);
  CHECK_EQ(s.p99, 100u);
  CHECK_EQ(s.p999, 100u);
  CHECK_EQ(s.max, 1000000u);
}

TEST(percentiles_are_monotonic) {
  std::mt19937 rng(3);
  std::vector<uint32_t> a(5000);
  for (auto& x : a) x = rng();
  turbo::Summary s = turbo::summarize(a.data(), a.size());
  CHECK(s.min <= s.p50 && s.p50 <= s.p90 && s.p90 <= s.p99 && s.p99 <= s.p999 && s.p999 <= s.max);
}
