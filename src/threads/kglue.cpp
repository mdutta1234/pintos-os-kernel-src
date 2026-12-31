#include "threads/kglue.h"

#include "turbo/slab.hpp"
#include "turbo/spsc_ring.hpp"

// The kernel's own headers are C; declare what this file needs.
extern "C" {
enum intr_level { INTR_OFF, INTR_ON };
enum intr_level intr_disable (void);
enum intr_level intr_set_level (enum intr_level);
void *palloc_get_multiple (int flags, size_t page_cnt);
void *malloc (size_t);
void free (void *);
int printf (const char *, ...);
int64_t timer_ticks (void);
}

namespace {

constexpr size_t kPageSize = 4096;

// Pool operations are O(1), so disabling interrupts for them is cheap.
// That also makes the (not thread-safe) slab safe to use from any thread.
class IntrGuard {
 public:
  IntrGuard () : old_ (intr_disable ()) {}
  ~IntrGuard () { intr_set_level (old_); }

 private:
  enum intr_level old_;
};

struct Pool {
  turbo::SlabPool slab;
  bool ready = false;
  size_t obj_size = 0;
  uint8_t *lo = nullptr;
  uint8_t *hi = nullptr;
  uint32_t from_slab = 0;
  uint32_t from_malloc = 0;
};

Pool g_pools[KPOOL_CNT];

struct Event {
  uint32_t tick;
  uint16_t kind;
  uint16_t arg;
};

constexpr size_t kRingSize = 1024;
constexpr size_t kSyscallSlots = 32;

turbo::SpscRing<Event, kRingSize> g_ring;
uint32_t g_counts[EV_KIND_CNT];
uint32_t g_syscalls[kSyscallSlots];
uint32_t g_dropped;
uint32_t g_dirty_evictions;
uint32_t g_user_faults;

// Cumulative totals sampled once per second (TIMER_FREQ is 100 ticks), so a
// dashboard can draw a time series.  Fixed size: sampling stops when full.
struct Sample {
  uint32_t second;
  uint32_t syscalls;
  uint32_t faults;
  uint32_t evictions;
};
constexpr size_t kMaxSamples = 256;
constexpr int64_t kTicksPerSecond = 100;
Sample g_series[kMaxSamples];
size_t g_series_len = 0;
int64_t g_last_second = 0;

void account (const Event &e) {
  if (e.kind < EV_KIND_CNT) g_counts[e.kind]++;
  switch (e.kind) {
    case EV_SYSCALL:
      g_syscalls[e.arg < kSyscallSlots ? e.arg : kSyscallSlots - 1]++;
      break;
    case EV_PAGE_FAULT:
      if (e.arg) g_user_faults++;
      break;
    case EV_EVICT:
      if (e.arg) g_dirty_evictions++;
      break;
    default:
      break;
  }
}

}  // namespace

extern "C" {

int tele_enabled = 0;

void kpool_init (enum kpool_id id, size_t obj_size, size_t pages) {
  Pool &p = g_pools[id];
  p.obj_size = obj_size;
  void *mem = palloc_get_multiple (0, pages);
  if (mem == nullptr) return;
  p.ready = p.slab.init (mem, pages * kPageSize, obj_size, 8);
  p.lo = static_cast<uint8_t *> (mem);
  p.hi = p.lo + pages * kPageSize;
}

void *kpool_alloc (enum kpool_id id) {
  Pool &p = g_pools[id];
  if (p.ready) {
    IntrGuard guard;
    void *obj = p.slab.allocate ();
    if (obj != nullptr) {
      p.from_slab++;
      return obj;
    }
  }
  p.from_malloc++;
  return malloc (p.obj_size);
}

void kpool_free (enum kpool_id id, void *obj) {
  if (obj == nullptr) return;
  Pool &p = g_pools[id];
  if (p.ready) {
    IntrGuard guard;
    if (p.slab.release (obj)) return;
    // Inside the pool but not releasable: a double free.  Ignore it rather
    // than hand pool memory to free().
    if (static_cast<uint8_t *> (obj) >= p.lo
        && static_cast<uint8_t *> (obj) < p.hi)
      return;
  }
  free (obj);
}

// Any context may produce: with interrupts off, producers are serialised on
// this single processor, which is what the ring's single-producer rule needs.
void tele_push (enum tele_kind kind, unsigned arg) {
  IntrGuard guard;
  Event e = {static_cast<uint32_t> (timer_ticks ()),
             static_cast<uint16_t> (kind), static_cast<uint16_t> (arg)};
  if (!g_ring.push (e)) {
    // Ring full: still count the event so totals stay exact.
    g_dropped++;
    account (e);
  }
}

// The consumer side.  Called from the timer tick and at shutdown; both
// run with interrupts off, so there is only ever one consumer at a time.
void tele_drain (void) {
  IntrGuard guard;
  Event e;
  while (g_ring.pop (e)) account (e);

  int64_t second = timer_ticks () / kTicksPerSecond;
  if (second > g_last_second && g_series_len < kMaxSamples) {
    g_last_second = second;
    g_series[g_series_len++] = {static_cast<uint32_t> (second),
                                g_counts[EV_SYSCALL], g_counts[EV_PAGE_FAULT],
                                g_counts[EV_EVICT]};
  }
}

static void report_json (const char *const *names) {
  printf ("TELEMETRY_JSON {\"schema\":1,\"ticks\":%u,", static_cast<unsigned> (timer_ticks ()));
  printf ("\"events\":{\"syscall\":%u,\"page_fault\":%u,\"user_page_fault\":%u,"
          "\"evict\":%u,\"dirty_evict\":%u,\"exec\":%u,\"exit\":%u},",
          g_counts[EV_SYSCALL], g_counts[EV_PAGE_FAULT], g_user_faults,
          g_counts[EV_EVICT], g_dirty_evictions, g_counts[EV_EXEC],
          g_counts[EV_EXIT]);
  printf ("\"ring_overflows\":%u,\"syscalls\":{", g_dropped);
  bool first = true;
  for (size_t i = 0; i < kSyscallSlots; i++)
    if (g_syscalls[i] != 0) {
      printf ("%s\"%u\":%u", first ? "" : ",", static_cast<unsigned> (i), g_syscalls[i]);
      first = false;
    }
  printf ("},\"pools\":{");
  first = true;
  for (int i = 0; i < KPOOL_CNT; i++) {
    const Pool &p = g_pools[i];
    if (p.ready && (p.from_slab != 0 || p.from_malloc != 0)) {
      printf ("%s\"%s\":{\"slab\":%u,\"malloc\":%u,\"capacity\":%u}",
              first ? "" : ",", names[i], p.from_slab, p.from_malloc,
              static_cast<unsigned> (p.slab.capacity ()));
      first = false;
    }
  }
  printf ("},\"series\":[");
  for (size_t i = 0; i < g_series_len; i++)
    printf ("%s[%u,%u,%u,%u]", i ? "," : "", g_series[i].second,
            g_series[i].syscalls, g_series[i].faults, g_series[i].evictions);
  printf ("]}\n");
}

void tele_report (void) {
  static const char *const kNames[KPOOL_CNT] = {"fd_entry", "page", "bench"};
  if (tele_enabled == 2) {
    tele_drain ();
    report_json (kNames);
    return;
  }
  if (tele_enabled) {
    tele_drain ();
    printf ("Telemetry: %u syscalls, %u page faults (%u in user mode), "
            "%u evictions (%u dirty), %u exec, %u exit, %u ring overflows\n",
            g_counts[EV_SYSCALL], g_counts[EV_PAGE_FAULT], g_user_faults,
            g_counts[EV_EVICT], g_dirty_evictions, g_counts[EV_EXEC],
            g_counts[EV_EXIT], g_dropped);
    for (size_t i = 0; i < kSyscallSlots; i++)
      if (g_syscalls[i] != 0)
        printf ("Telemetry: syscall %u x %u\n", static_cast<unsigned> (i),
                g_syscalls[i]);
    for (int i = 0; i < KPOOL_CNT; i++) {
      const Pool &p = g_pools[i];
      if (p.ready && (p.from_slab != 0 || p.from_malloc != 0))
        printf ("Pool %s: %u from slab, %u from malloc (capacity %u)\n",
                kNames[i], p.from_slab, p.from_malloc,
                static_cast<unsigned> (p.slab.capacity ()));
    }
  }
}

}  // extern "C"
