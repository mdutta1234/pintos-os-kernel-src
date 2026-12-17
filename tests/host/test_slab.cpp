// U4: slab pool (src/turbo/slab.hpp).
#include <random>
#include <set>
#include <vector>

#include "testlib.hpp"
#include "turbo/slab.hpp"

namespace {
alignas(64) uint8_t arena[64 * 1024];
}

TEST(init_rejects_bad_arguments) {
  turbo::SlabPool p;
  CHECK(!p.init(nullptr, 1024, 32));
  CHECK(!p.init(arena, 1024, 32, 3));      // alignment not a power of two
  CHECK(!p.init(arena, 8, 64));            // not even one object fits
}

TEST(allocates_every_object_then_reports_exhaustion) {
  turbo::SlabPool p;
  CHECK(p.init(arena, sizeof arena, 48));
  size_t cap = p.capacity();
  CHECK(cap > 1000);
  std::set<void*> seen;
  for (size_t i = 0; i < cap; i++) {
    void* x = p.allocate();
    CHECK(x != nullptr);
    CHECK(seen.insert(x).second);          // all distinct
  }
  CHECK(p.allocate() == nullptr);
  CHECK_EQ(p.in_use(), cap);
}

TEST(objects_are_aligned_and_inside_the_arena) {
  turbo::SlabPool p;
  CHECK(p.init(arena, sizeof arena, 40, 16));
  for (int i = 0; i < 100; i++) {
    auto a = reinterpret_cast<uintptr_t>(p.allocate());
    CHECK_EQ(a % 16, 0u);
    CHECK(a >= reinterpret_cast<uintptr_t>(arena));
    CHECK(a + 40 <= reinterpret_cast<uintptr_t>(arena) + sizeof arena);
  }
}

TEST(release_detects_double_free_and_bad_pointers) {
  turbo::SlabPool p;
  CHECK(p.init(arena, sizeof arena, 32));
  void* a = p.allocate();
  CHECK(p.release(a));
  CHECK(!p.release(a));                                   // double release
  CHECK(!p.release(nullptr));
  int outside;
  CHECK(!p.release(&outside));
  void* b = p.allocate();
  CHECK(!p.release(static_cast<uint8_t*>(b) + 1));        // misaligned
  CHECK(p.release(b));
  CHECK_EQ(p.in_use(), 0u);
}

TEST(freed_object_is_reused) {
  turbo::SlabPool p;
  CHECK(p.init(arena, sizeof arena, 32));
  void* a = p.allocate();
  p.release(a);
  CHECK(p.allocate() == a);
}

TEST(random_churn_keeps_objects_distinct_and_intact) {
  turbo::SlabPool p;
  CHECK(p.init(arena, sizeof arena, 64));
  std::mt19937 rng(11);
  std::vector<std::pair<uint8_t*, uint8_t>> live;
  for (int step = 0; step < 200000; step++) {
    if (live.empty() || (rng() % 2 == 0 && live.size() < p.capacity())) {
      auto* x = static_cast<uint8_t*>(p.allocate());
      CHECK(x != nullptr);
      uint8_t tag = static_cast<uint8_t>(rng());
      for (int i = 0; i < 64; i++) x[i] = tag;
      live.push_back({x, tag});
    } else {
      size_t k = rng() % live.size();
      auto [x, tag] = live[k];
      for (int i = 0; i < 64; i++) CHECK_EQ(x[i], tag);   // nobody overwrote it
      CHECK(p.release(x));
      live[k] = live.back();
      live.pop_back();
    }
  }
  CHECK_EQ(p.in_use(), live.size());
  for (auto& [x, tag] : live) CHECK(p.release(x));
  CHECK_EQ(p.in_use(), 0u);
  // After full churn the pool can still hand out every object.
  size_t n = 0;
  while (p.allocate()) n++;
  CHECK_EQ(n, p.capacity());
}
