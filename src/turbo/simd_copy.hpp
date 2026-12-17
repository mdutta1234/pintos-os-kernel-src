#ifndef TURBO_SIMD_COPY_HPP
#define TURBO_SIMD_COPY_HPP

// Bulk memory copy: a plain scalar reference, and an AVX2 version.
//
// KERNEL USE: not yet allowed.  AVX registers must be enabled (CR4.OSXSAVE,
// XCR0) and saved on context switch (XSAVE) before any kernel code calls
// copy_avx2().  Until then this header is for host tests and benchmarks.
//
// copy_avx2() must only be called when cpu_has_avx2() is true.

#include <stddef.h>
#include <stdint.h>

#include <immintrin.h>

namespace turbo {

// Reference implementation: copies 8 bytes at a time, then the tail.  The
// compiler barrier stops it being turned into a call to memcpy.
inline void copy_scalar(void* dst, const void* src, size_t n) noexcept {
  auto* d = static_cast<uint8_t*>(dst);
  auto* s = static_cast<const uint8_t*>(src);
  while (n >= 8) {
    uint64_t v;
    __builtin_memcpy(&v, s, 8);
    __builtin_memcpy(d, &v, 8);
    asm volatile("" ::: "memory");
    d += 8;
    s += 8;
    n -= 8;
  }
  while (n > 0) {
    *d++ = *s++;
    n--;
  }
}

inline bool cpu_has_avx2() noexcept {
#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
  return __builtin_cpu_supports("avx2");
#else
  return false;
#endif
}

// Regions must not overlap.  With NON_TEMPORAL, large copies use streaming
// stores that bypass the cache (useful when the data will not be read soon).
__attribute__((target("avx2")))
inline void copy_avx2(void* dst, const void* src, size_t n,
                      bool non_temporal = false) noexcept {
  auto* d = static_cast<uint8_t*>(dst);
  auto* s = static_cast<const uint8_t*>(src);

  if (n < 64) {
    copy_scalar(d, s, n);
    return;
  }
  // Bring the destination to a 32-byte boundary.
  size_t head = (32 - (reinterpret_cast<uintptr_t>(d) & 31)) & 31;
  if (head != 0) {
    copy_scalar(d, s, head);
    d += head;
    s += head;
    n -= head;
  }
  if (non_temporal) {
    while (n >= 32) {
      __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(s));
      _mm256_stream_si256(reinterpret_cast<__m256i*>(d), v);
      d += 32;
      s += 32;
      n -= 32;
    }
    _mm_sfence();
  } else {
    while (n >= 32) {
      __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(s));
      _mm256_store_si256(reinterpret_cast<__m256i*>(d), v);
      d += 32;
      s += 32;
      n -= 32;
    }
  }
  copy_scalar(d, s, n);
}

}  // namespace turbo

#endif  // TURBO_SIMD_COPY_HPP
