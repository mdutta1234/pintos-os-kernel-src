// Kernel self-benchmark (boot option -kbench): the slab pool against malloc.
//
// Each pattern is timed in batches of kOps operations with the TSC and
// reported as ticks per operation (p50, p90, p99, min, max over the
// batches).  "empty" is the same loop with no allocation, so the cost of the
// timing loop itself can be read off.  Under QEMU's software emulation the
// absolute numbers say little; compare the rows with each other.

#include "threads/kglue.h"

#include "turbo/stats.hpp"

extern "C" {
void *malloc (size_t);
void free (void *);
int printf (const char *, ...);
}

extern "C" {
int kbench_enabled = 0;
}

namespace {

constexpr unsigned kBatches = 201;
constexpr unsigned kWarmup = 20;
constexpr unsigned kOps = 64;      // also the number of live objects in "burst"
constexpr size_t kObjSize = 48;    // about the size of struct page

uint32_t g_samples[kBatches];
void *g_slots[kOps];

inline uint32_t tsc () {
  uint32_t lo, hi;
  asm volatile ("lfence\n\trdtsc" : "=a"(lo), "=d"(hi) : : "memory");
  return lo;
}

inline void touch (void *p, unsigned i) {
  *static_cast<volatile unsigned *> (p) = i;  // keep the allocation observable
}

void empty_body () {
  for (unsigned i = 0; i < kOps; i++) asm volatile ("" : : "r"(i) : "memory");
}

void pool_cycle () {
  for (unsigned i = 0; i < kOps; i++) {
    void *p = kpool_alloc (KPOOL_BENCH);
    touch (p, i);
    kpool_free (KPOOL_BENCH, p);
  }
}

void malloc_cycle () {
  for (unsigned i = 0; i < kOps; i++) {
    void *p = malloc (kObjSize);
    touch (p, i);
    free (p);
  }
}

void pool_burst () {
  for (unsigned i = 0; i < kOps; i++) {
    g_slots[i] = kpool_alloc (KPOOL_BENCH);
    touch (g_slots[i], i);
  }
  for (unsigned i = kOps; i > 0; i--) kpool_free (KPOOL_BENCH, g_slots[i - 1]);
}

void malloc_burst () {
  for (unsigned i = 0; i < kOps; i++) {
    g_slots[i] = malloc (kObjSize);
    touch (g_slots[i], i);
  }
  for (unsigned i = kOps; i > 0; i--) free (g_slots[i - 1]);
}

void measure (const char *name, void (*body) ()) {
  for (unsigned i = 0; i < kWarmup; i++) body ();
  for (unsigned b = 0; b < kBatches; b++) {
    uint32_t t0 = tsc ();
    body ();
    uint32_t t1 = tsc ();
    g_samples[b] = (t1 - t0) / kOps;
  }
  turbo::Summary s = turbo::summarize (g_samples, kBatches);
  printf ("kbench %-13s p50 %u p90 %u p99 %u min %u max %u\n", name, s.p50,
          s.p90, s.p99, s.min, s.max);
}

}  // namespace

extern "C" void kbench_run (void) {
  kpool_init (KPOOL_BENCH, kObjSize, 2);
  printf ("kbench: %u batches of %u ops, TSC ticks per op, object size %u\n",
          kBatches, kOps, static_cast<unsigned> (kObjSize));
  measure ("empty", empty_body);
  measure ("pool_cycle", pool_cycle);
  measure ("malloc_cycle", malloc_cycle);
  measure ("pool_burst", pool_burst);
  measure ("malloc_burst", malloc_burst);
}
