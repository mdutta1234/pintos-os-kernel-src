#ifndef TURBO_STATS_HPP
#define TURBO_STATS_HPP

// Latency statistics for benchmark samples.  Freestanding: no heap, no
// standard library beyond <stdint.h> and <stddef.h>.

#include <stddef.h>
#include <stdint.h>

namespace turbo {

struct Summary {
  uint32_t min, p50, p90, p99, p999, max;
  uint32_t iqr;  // p75 - p25
};

// Sorts SAMPLES ascending in place (shell sort: no recursion, no heap).
inline void sort_samples(uint32_t* samples, size_t n) noexcept {
  for (size_t gap = n / 2; gap > 0; gap /= 2) {
    for (size_t i = gap; i < n; i++) {
      uint32_t v = samples[i];
      size_t j = i;
      while (j >= gap && samples[j - gap] > v) {
        samples[j] = samples[j - gap];
        j -= gap;
      }
      samples[j] = v;
    }
  }
}

// Value at PER_MILLE/1000 of a sorted array: index = n * per_mille / 1000,
// clamped to the last element.  Same rule as examples/bench-syscall.c.
inline uint32_t percentile_sorted(const uint32_t* sorted, size_t n,
                                  unsigned per_mille) noexcept {
  size_t i = static_cast<size_t>((static_cast<uint64_t>(n) * per_mille) / 1000);
  return sorted[i >= n ? n - 1 : i];
}

// Sorts SAMPLES in place and summarizes them.  N must be at least 1.
inline Summary summarize(uint32_t* samples, size_t n) noexcept {
  sort_samples(samples, n);
  Summary s{};
  s.min = samples[0];
  s.max = samples[n - 1];
  s.p50 = percentile_sorted(samples, n, 500);
  s.p90 = percentile_sorted(samples, n, 900);
  s.p99 = percentile_sorted(samples, n, 990);
  s.p999 = percentile_sorted(samples, n, 999);
  s.iqr = percentile_sorted(samples, n, 750) - percentile_sorted(samples, n, 250);
  return s;
}

}  // namespace turbo

#endif  // TURBO_STATS_HPP
