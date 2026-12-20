// K5: the kernel glue (src/threads/kglue.cpp) compiled for the host against
// small shims for the few kernel functions it calls.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <set>
#include <string>
#include <vector>

#include "testlib.hpp"
#include "threads/kglue.h"

// ---- shims for the kernel functions kglue.cpp calls ----
namespace {
int g_intr_depth = 0;  // must be 0 whenever kglue returns
bool g_palloc_fails = false;
int64_t g_ticks = 0;
}  // namespace

enum intr_level { INTR_OFF, INTR_ON };
extern "C" {
enum intr_level intr_disable(void) {
  g_intr_depth++;
  return INTR_ON;
}
enum intr_level intr_set_level(enum intr_level) {
  g_intr_depth--;
  return INTR_OFF;
}
void* palloc_get_multiple(int, size_t pages) {
  if (g_palloc_fails) return nullptr;
  return aligned_alloc(4096, pages * 4096);
}
int64_t timer_ticks(void) { return g_ticks++; }
}

namespace {
struct Obj {
  int a, b, c;
  void* d;
};

std::string capture_report() {
  fflush(stdout);
  int saved = dup(1);
  FILE* tmp = tmpfile();
  dup2(fileno(tmp), 1);
  tele_report();
  fflush(stdout);
  dup2(saved, 1);
  close(saved);
  rewind(tmp);
  std::string out;
  char buf[256];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, tmp)) > 0) out.append(buf, n);
  fclose(tmp);
  return out;
}

int overflow_count(const std::string& s) {
  size_t p = s.find(" ring overflows");
  if (p == std::string::npos) return -1;
  size_t q = s.rfind(' ', p - 1);
  return atoi(s.substr(q + 1, p - q - 1).c_str());
}
}  // namespace

TEST(pool_serves_from_slab_then_falls_back_to_malloc) {
  kpool_init(KPOOL_FD, sizeof(Obj), 2);
  std::vector<void*> got;
  std::set<void*> distinct;
  // Far more than 2 pages hold: the rest must come from malloc.
  for (int i = 0; i < 1000; i++) {
    void* p = kpool_alloc(KPOOL_FD);
    CHECK(p != nullptr);
    memset(p, 0xAB, sizeof(Obj));  // ASan checks the memory is really ours
    got.push_back(p);
    distinct.insert(p);
  }
  CHECK_EQ(distinct.size(), got.size());
  CHECK_EQ(g_intr_depth, 0);
  for (void* p : got) kpool_free(KPOOL_FD, p);  // mix of pool and malloc
  CHECK_EQ(g_intr_depth, 0);
}

TEST(pool_reuses_freed_objects) {
  void* a = kpool_alloc(KPOOL_FD);
  kpool_free(KPOOL_FD, a);
  void* b = kpool_alloc(KPOOL_FD);
  CHECK(a == b);
  kpool_free(KPOOL_FD, b);
}

TEST(double_free_of_a_pool_object_is_ignored) {
  void* a = kpool_alloc(KPOOL_FD);
  kpool_free(KPOOL_FD, a);
  kpool_free(KPOOL_FD, a);  // must not reach free(): ASan would abort
  kpool_free(KPOOL_FD, nullptr);
  CHECK_EQ(g_intr_depth, 0);
}

TEST(uninitialised_pool_is_plain_malloc) {
  g_palloc_fails = true;
  kpool_init(KPOOL_PAGE, sizeof(Obj), 4);
  g_palloc_fails = false;
  void* p = kpool_alloc(KPOOL_PAGE);
  CHECK(p != nullptr);
  memset(p, 1, sizeof(Obj));
  kpool_free(KPOOL_PAGE, p);
}

TEST(telemetry_is_silent_and_free_when_off) {
  tele_enabled = 0;
  tele_event(EV_SYSCALL, 3);
  CHECK_EQ(g_intr_depth, 0);
  CHECK(capture_report().empty());
}

TEST(telemetry_counts_events_exactly_even_when_the_ring_overflows) {
  tele_enabled = 1;
  const int n = 3000;  // ring holds 1024
  for (int i = 0; i < n; i++) tele_event(EV_SYSCALL, i % 2 ? 9 : 4);
  tele_event(EV_PAGE_FAULT, 1);
  tele_event(EV_PAGE_FAULT, 0);
  tele_event(EV_EVICT, 1);
  tele_event(EV_EXEC, 0);
  tele_event(EV_EXIT, 0);
  tele_event(EV_SYSCALL, 500);  // out-of-range number lands in the last slot
  CHECK_EQ(g_intr_depth, 0);
  std::string r = capture_report();
  CHECK(r.find("3001 syscalls") != std::string::npos);
  CHECK(r.find("2 page faults (1 in user mode)") != std::string::npos);
  CHECK(r.find("1 evictions (1 dirty)") != std::string::npos);
  CHECK(r.find("1 exec, 1 exit") != std::string::npos);
  CHECK(r.find("syscall 4 x 1500") != std::string::npos);
  CHECK(r.find("syscall 9 x 1500") != std::string::npos);
  CHECK(r.find("syscall 31 x 1") != std::string::npos);
  CHECK(overflow_count(r) > 0);
  CHECK(r.find("Pool fd_entry:") != std::string::npos);
  tele_enabled = 0;
}

TEST(draining_between_batches_prevents_new_overflows) {
  tele_enabled = 1;
  int before = overflow_count(capture_report());
  for (int round = 0; round < 10; round++) {
    for (int i = 0; i < 500; i++) tele_event(EV_EXIT, 0);
    tele_drain();
  }
  CHECK_EQ(overflow_count(capture_report()), before);
  tele_enabled = 0;
}
