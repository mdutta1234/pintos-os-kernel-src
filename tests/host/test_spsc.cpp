// U3: lock-free SPSC ring (src/turbo/spsc_ring.hpp).  Build with
// ThreadSanitizer (make tsan) to check the two-thread tests for data races.
#include <thread>

#include "testlib.hpp"
#include "turbo/spsc_ring.hpp"

TEST(empty_and_full) {
  turbo::SpscRing<int, 4> r;
  int x = 0;
  CHECK(!r.pop(x));
  for (int i = 0; i < 4; i++) CHECK(r.push(i));
  CHECK(!r.push(99));
  CHECK_EQ(r.size(), 4u);
  for (int i = 0; i < 4; i++) {
    CHECK(r.pop(x));
    CHECK_EQ(x, i);
  }
  CHECK(!r.pop(x));
}

TEST(wraps_around_many_times) {
  turbo::SpscRing<uint32_t, 8> r;
  uint32_t next_in = 0, next_out = 0, x = 0;
  for (int round = 0; round < 10000; round++) {
    for (int i = 0; i < 5; i++) CHECK(r.push(next_in++));
    for (int i = 0; i < 5; i++) {
      CHECK(r.pop(x));
      CHECK_EQ(x, next_out++);
    }
  }
}

TEST(two_threads_deliver_everything_in_order) {
  constexpr uint64_t kCount = 2'000'000;
  static turbo::SpscRing<uint64_t, 1024> r;
  uint64_t sum_in = 0, sum_out = 0, bad_order = 0;

  std::thread producer([&] {
    for (uint64_t i = 1; i <= kCount; i++) {
      while (!r.push(i)) {}
      sum_in += i;
    }
  });
  std::thread consumer([&] {
    uint64_t expect = 1, v = 0;
    while (expect <= kCount) {
      if (r.pop(v)) {
        if (v != expect) bad_order++;
        expect++;
        sum_out += v;
      }
    }
  });
  producer.join();
  consumer.join();
  CHECK_EQ(bad_order, 0u);
  CHECK_EQ(sum_in, sum_out);
  CHECK_EQ(r.size(), 0u);
}

TEST(struct_payload_is_not_torn) {
  struct Msg { uint64_t a, b, c, d; };
  constexpr uint64_t kCount = 300'000;
  static turbo::SpscRing<Msg, 64> r;
  uint64_t torn = 0;

  std::thread producer([&] {
    for (uint64_t i = 0; i < kCount; i++) {
      Msg m{i, i ^ 0xFFFF, i * 3, ~i};
      while (!r.push(m)) {}
    }
  });
  std::thread consumer([&] {
    Msg m{};
    for (uint64_t i = 0; i < kCount;) {
      if (r.pop(m)) {
        if (m.b != (m.a ^ 0xFFFF) || m.c != m.a * 3 || m.d != ~m.a || m.a != i) torn++;
        i++;
      }
    }
  });
  producer.join();
  consumer.join();
  CHECK_EQ(torn, 0u);
}
