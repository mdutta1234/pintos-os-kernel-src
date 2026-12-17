// Host micro-benchmarks for the Turbo components, following the method in
// the specification: warm-up, repeated runs, median and spread.
//
// These run on the development machine (not in Pintos), so they show how
// the algorithms compare, not what Pintos will achieve.  Results from a
// shared or virtual machine are noisy: do not quote them without the
// environment and spread.

#include <string.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "turbo/simd_copy.hpp"
#include "turbo/slab.hpp"
#include "turbo/spsc_ring.hpp"

using Clock = std::chrono::steady_clock;
static double seconds(Clock::time_point a, Clock::time_point b) {
  return std::chrono::duration<double>(b - a).count();
}

struct Result { double median, lo, hi; };
template <typename F>
static Result repeat(int runs, F&& f) {
  std::vector<double> v;
  f();  // warm-up
  for (int i = 0; i < runs; i++) v.push_back(f());
  std::sort(v.begin(), v.end());
  return {v[v.size() / 2], v.front(), v.back()};
}

static void print(const char* name, const char* unit, Result r) {
  printf("  %-28s %10.2f %s   (min %.2f, max %.2f)\n", name, r.median, unit, r.lo, r.hi);
}

// ---- allocation: ns per alloc+free pair, mixed pattern ----------------
static double bench_slab() {
  alignas(64) static uint8_t arena[1 << 20];
  turbo::SlabPool p;
  p.init(arena, sizeof arena, 64);
  constexpr int kOps = 5'000'000;
  std::vector<void*> live(256);
  auto t0 = Clock::now();
  for (int i = 0; i < kOps; i++) {
    int k = i & 255;
    if (live[k]) p.release(live[k]);
    live[k] = p.allocate();
  }
  auto t1 = Clock::now();
  for (void* x : live) if (x) p.release(x);
  return seconds(t0, t1) / kOps * 1e9;
}
static double bench_malloc() {
  constexpr int kOps = 5'000'000;
  std::vector<void*> live(256, nullptr);
  auto t0 = Clock::now();
  for (int i = 0; i < kOps; i++) {
    int k = i & 255;
    free(live[k]);
    live[k] = malloc(64);
    asm volatile("" ::: "memory");
  }
  auto t1 = Clock::now();
  for (void* x : live) free(x);
  return seconds(t0, t1) / kOps * 1e9;
}

// ---- queue: million messages per second ------------------------------
static double bench_ring() {
  constexpr uint64_t kMsgs = 5'000'000;
  static turbo::SpscRing<uint64_t, 1024> r;
  auto t0 = Clock::now();
  std::thread prod([&] { for (uint64_t i = 0; i < kMsgs; i++) while (!r.push(i)) {} });
  uint64_t v = 0, got = 0;
  while (got < kMsgs) if (r.pop(v)) got++;
  prod.join();
  return kMsgs / seconds(t0, Clock::now()) / 1e6;
}
static double bench_mutex_queue() {
  constexpr uint64_t kMsgs = 1'000'000;  // far slower; fewer messages
  std::mutex m;
  std::condition_variable cv;
  std::deque<uint64_t> q;
  auto t0 = Clock::now();
  std::thread prod([&] {
    for (uint64_t i = 0; i < kMsgs; i++) {
      { std::lock_guard<std::mutex> g(m); q.push_back(i); }
      cv.notify_one();
    }
  });
  uint64_t got = 0;
  while (got < kMsgs) {
    std::unique_lock<std::mutex> g(m);
    cv.wait(g, [&] { return !q.empty(); });
    while (!q.empty()) { q.pop_front(); got++; }
  }
  prod.join();
  return kMsgs / seconds(t0, Clock::now()) / 1e6;
}

// ---- copy: GB/s on a 16 MB buffer -------------------------------------
template <typename F>
static double bench_copy(F&& copy) {
  const size_t n = 16u << 20;
  static std::vector<uint8_t> src(n, 1), dst(n, 0);
  constexpr int kReps = 20;
  auto t0 = Clock::now();
  for (int i = 0; i < kReps; i++) copy(dst.data(), src.data(), n);
  double s = seconds(t0, Clock::now());
  return (double)n * kReps / s / 1e9;
}

int main() {
  printf("Host micro-benchmarks (median of runs; shared machine, noisy)\n\n");
  printf("Allocation, ns per release+allocate (lower is better)\n");
  print("slab pool (64 B)", "ns", repeat(10, bench_slab));
  print("malloc/free (64 B)", "ns", repeat(10, bench_malloc));

  printf("\nQueue, million messages per second (higher is better)\n");
  print("SpscRing", "Mmsg/s", repeat(10, bench_ring));
  print("mutex + condvar + deque", "Mmsg/s", repeat(5, bench_mutex_queue));

  printf("\nCopy, GB/s on 16 MB (higher is better)\n");
  print("scalar 8-byte loop", "GB/s", repeat(10, [] { return bench_copy(turbo::copy_scalar); }));
  print("libc memcpy", "GB/s", repeat(10, [] { return bench_copy([](void* d, const void* s, size_t n) { memcpy(d, s, n); }); }));
  if (turbo::cpu_has_avx2()) {
    print("AVX2 store", "GB/s", repeat(10, [] { return bench_copy([](void* d, const void* s, size_t n) { turbo::copy_avx2(d, s, n, false); }); }));
    print("AVX2 non-temporal", "GB/s", repeat(10, [] { return bench_copy([](void* d, const void* s, size_t n) { turbo::copy_avx2(d, s, n, true); }); }));
  } else {
    printf("  (no AVX2 on this CPU)\n");
  }
  return 0;
}
