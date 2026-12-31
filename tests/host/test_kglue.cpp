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

// ---- JSON telemetry ----

namespace {
std::string capture_json_line() {
  std::string all = capture_report();
  size_t p = all.find("TELEMETRY_JSON ");
  if (p == std::string::npos) return "";
  size_t e = all.find('\n', p);
  return all.substr(p + 15, e - p - 15);
}

bool is_valid_json(const std::string& text, std::string* dump = nullptr) {
  FILE* f = fopen("/tmp/kglue_test.json", "w");
  fputs(text.c_str(), f);
  fclose(f);
  std::string cmd =
      "python3 -c \"import json;d=json.load(open('/tmp/kglue_test.json'));"
      "print(json.dumps(d,sort_keys=True))\" > /tmp/kglue_test.out 2>/dev/null";
  if (system(cmd.c_str()) != 0) return false;
  if (dump) {
    FILE* o = fopen("/tmp/kglue_test.out", "r");
    char buf[8192];
    size_t n = fread(buf, 1, sizeof buf - 1, o);
    buf[n] = 0;
    fclose(o);
    *dump = buf;
  }
  return true;
}
}  // namespace

TEST(json_mode_prints_one_valid_json_line_with_the_totals) {
  tele_enabled = 2;
  for (int i = 0; i < 5; i++) tele_event(EV_SYSCALL, 9);
  tele_event(EV_SYSCALL, 1);
  tele_event(EV_PAGE_FAULT, 1);
  tele_event(EV_EVICT, 0);
  g_ticks = 1000000;  // second 10000: later than anything the earlier tests reached
  tele_drain();
  std::string line = capture_json_line();
  CHECK(!line.empty());
  std::string dump;
  CHECK(is_valid_json(line, &dump));
  // Totals include the events of the earlier tests in this process.
  CHECK(dump.find("\"schema\": 1") != std::string::npos);
  CHECK(dump.find("\"pools\"") != std::string::npos);
  CHECK(dump.find("\"fd_entry\"") != std::string::npos);
  CHECK(dump.find("[10000,") != std::string::npos);
  CHECK(capture_report().find("Telemetry:") == std::string::npos);  // no prose in JSON mode
  tele_enabled = 0;
}

TEST(series_keeps_one_sample_per_second_and_stops_when_full) {
  tele_enabled = 2;
  for (int s = 20000; s < 20000 + 400; s++) {  // more seconds than the table holds
    g_ticks = s * 100;
    tele_drain();
    g_ticks = s * 100;
    tele_drain();  // same second again: must not add a second sample
  }
  std::string line = capture_json_line();
  std::string dump;
  CHECK(is_valid_json(line, &dump));
  size_t entries = 0;
  for (size_t p = dump.find("], ["); p != std::string::npos; p = dump.find("], [", p + 1)) entries++;
  CHECK(entries + 1 <= 256);
  CHECK_EQ(entries + 1, 256u);  // the table filled up and sampling stopped
  tele_enabled = 0;
}

// ---- kernel self-benchmark ----

extern "C" void kbench_run(void);

TEST(kbench_prints_every_row_in_the_documented_format) {
  fflush(stdout);
  int saved = dup(1);
  FILE* tmp = tmpfile();
  dup2(fileno(tmp), 1);
  kbench_run();
  fflush(stdout);
  dup2(saved, 1);
  close(saved);
  rewind(tmp);
  std::string out;
  char buf[256];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, tmp)) > 0) out.append(buf, n);
  fclose(tmp);
  CHECK(out.find("kbench: 201 batches of 64 ops") != std::string::npos);
  for (const char* row : {"empty", "pool_cycle", "pool_burst", "malloc_cycle", "malloc_burst",
                          "malloc_cycle_cold", "malloc_burst_cold"}) {
    size_t p = out.find(std::string("kbench ") + row);
    CHECK(p != std::string::npos);
    if (p == std::string::npos) continue;
    unsigned p50, p90, p99, mn, mx;
    char name[32];
    int got = sscanf(out.c_str() + p, "kbench %31s p50 %u p90 %u p99 %u min %u max %u", name,
                     &p50, &p90, &p99, &mn, &mx);
    CHECK_EQ(got, 6);
    CHECK(mn <= p50 && p50 <= p90 && p90 <= p99 && p99 <= mx);
  }
  CHECK_EQ(g_intr_depth, 0);
}
