// V1: clock eviction policy and stack-growth rule (src/vm/*.h, pure logic).
#include <set>
#include <vector>

#include "testlib.hpp"
#include "vm/clock.h"
#include "vm/stack-policy.h"

namespace {
struct Model {
  std::vector<bool> in_use, pinned, accessed;
  explicit Model(size_t n) : in_use(n, true), pinned(n, false), accessed(n, false) {}
};
bool cand(size_t i, void* a) {
  auto* m = static_cast<Model*>(a);
  return m->in_use[i] && !m->pinned[i];
}
bool acc(size_t i, void* a) {
  auto* m = static_cast<Model*>(a);
  bool was = m->accessed[i];
  m->accessed[i] = false;
  return was;
}
}  // namespace

TEST(clock_returns_minus_one_with_no_slots) {
  Model m(0);
  size_t hand = 0;
  CHECK_EQ(clock_pick(0, &hand, cand, acc, &m), -1);
}

TEST(clock_picks_first_unaccessed_slot_and_advances) {
  Model m(4);
  size_t hand = 0;
  CHECK_EQ(clock_pick(4, &hand, cand, acc, &m), 0);
  CHECK_EQ(hand, 1u);
  CHECK_EQ(clock_pick(4, &hand, cand, acc, &m), 1);
}

TEST(clock_gives_accessed_slots_a_second_chance) {
  Model m(3);
  m.accessed = {true, true, false};
  size_t hand = 0;
  CHECK_EQ(clock_pick(3, &hand, cand, acc, &m), 2);   // skipped 0 and 1
  CHECK(!m.accessed[0] && !m.accessed[1]);            // and cleared their bits
  CHECK_EQ(clock_pick(3, &hand, cand, acc, &m), 0);   // now eligible
}

TEST(clock_evicts_even_when_every_slot_was_accessed) {
  Model m(5);
  m.accessed.assign(5, true);
  size_t hand = 2;
  long v = clock_pick(5, &hand, cand, acc, &m);
  CHECK_EQ(v, 2);                                     // full sweep clears, then picks the start
}

TEST(clock_never_picks_pinned_or_free_slots) {
  Model m(6);
  m.pinned = {true, true, false, true, true, true};
  m.in_use[2] = false;                                // only slot 2 is unpinned, but it is free
  size_t hand = 0;
  CHECK_EQ(clock_pick(6, &hand, cand, acc, &m), -1);
  m.in_use[2] = true;
  CHECK_EQ(clock_pick(6, &hand, cand, acc, &m), 2);
}

TEST(clock_is_fair_when_nothing_is_touched) {
  Model m(8);
  size_t hand = 0;
  std::set<long> seen;
  for (int i = 0; i < 8; i++) seen.insert(clock_pick(8, &hand, cand, acc, &m));
  CHECK_EQ(seen.size(), 8u);                          // round robin over all slots
}

TEST(stack_growth_accepts_pushes_just_below_esp) {
  const uintptr_t base = 0xc0000000u, max = 8u << 20;
  const uintptr_t esp = base - 4096;
  CHECK(vm_stack_access_ok(esp - 4, esp, base, max));      // push
  CHECK(vm_stack_access_ok(esp - 32, esp, base, max));     // pusha
  CHECK(!vm_stack_access_ok(esp - 33, esp, base, max));    // too far below esp
  CHECK(vm_stack_access_ok(esp + 100, esp, base, max));    // above esp
}

TEST(stack_growth_respects_region_limits) {
  const uintptr_t base = 0xc0000000u, max = 8u << 20;
  CHECK(!vm_stack_access_ok(base, base, base, max));              // kernel space
  CHECK(!vm_stack_access_ok(base + 4, base, base, max));
  CHECK(vm_stack_access_ok(base - max, base - max, base, max));   // lowest legal byte
  CHECK(!vm_stack_access_ok(base - max - 1, base - max, base, max));
  CHECK(!vm_stack_access_ok(0x08048000u, 0x08048000u, base, max)); // code area
}
