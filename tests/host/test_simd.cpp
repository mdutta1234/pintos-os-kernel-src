// SIMD copy correctness (src/turbo/simd_copy.hpp).  Skipped without AVX2.
#include <string.h>

#include <algorithm>
#include <random>
#include <vector>

#include "testlib.hpp"
#include "turbo/simd_copy.hpp"

TEST(scalar_copy_matches_memcmp) {
  std::mt19937 rng(5);
  for (size_t n = 0; n < 300; n++) {
    std::vector<uint8_t> src(n + 16), dst(n + 16, 0xEE);
    for (auto& x : src) x = static_cast<uint8_t>(rng());
    for (size_t off = 0; off < 8; off++) {
      turbo::copy_scalar(dst.data() + off, src.data() + off, n);
      CHECK(memcmp(dst.data() + off, src.data() + off, n) == 0);
    }
  }
}

TEST(avx2_copy_all_small_sizes_and_alignments) {
  if (!turbo::cpu_has_avx2()) { printf("    SKIP: no AVX2 on this CPU\n"); return; }
  std::mt19937 rng(9);
  for (bool nt : {false, true}) {
    for (size_t n = 0; n < 400; n++) {
      for (size_t doff = 0; doff < 64; doff += 3) {
        for (size_t soff = 0; soff < 64; soff += 5) {
          std::vector<uint8_t> src(n + 64), dst(n + 64 + 64, 0xEE);
          for (auto& x : src) x = static_cast<uint8_t>(rng());
          turbo::copy_avx2(dst.data() + doff, src.data() + soff, n, nt);
          CHECK(memcmp(dst.data() + doff, src.data() + soff, n) == 0);
          // Guard bytes around the destination must be untouched.
          if (doff > 0) CHECK_EQ(dst[doff - 1], 0xEE);
          CHECK_EQ(dst[doff + n], 0xEE);
        }
      }
    }
  }
}

TEST(avx2_copy_large_buffers) {
  if (!turbo::cpu_has_avx2()) { printf("    SKIP: no AVX2 on this CPU\n"); return; }
  std::mt19937 rng(13);
  const size_t n = 16u << 20;
  std::vector<uint8_t> src(n + 64), dst(n + 64, 0);
  for (auto& x : src) x = static_cast<uint8_t>(rng());
  for (bool nt : {false, true}) {
    std::fill(dst.begin(), dst.end(), 0);
    turbo::copy_avx2(dst.data() + 1, src.data() + 3, n, nt);
    CHECK(memcmp(dst.data() + 1, src.data() + 3, n) == 0);
    CHECK_EQ(dst[0], 0);
    CHECK_EQ(dst[n + 1], 0);
  }
}
