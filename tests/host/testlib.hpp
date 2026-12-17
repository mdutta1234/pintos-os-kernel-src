#ifndef TESTLIB_HPP
#define TESTLIB_HPP

// Minimal test harness (no external dependencies).  Each test file defines
// TEST(name) cases and includes this header; main() runs them all.

#include <stdio.h>
#include <stdlib.h>

#include <functional>
#include <string>
#include <vector>

namespace testlib {

struct Case {
  const char* name;
  std::function<void()> fn;
};

inline std::vector<Case>& cases() {
  static std::vector<Case> c;
  return c;
}

inline int& failures() {
  static int f = 0;
  return f;
}

struct Registrar {
  Registrar(const char* name, std::function<void()> fn) {
    cases().push_back({name, std::move(fn)});
  }
};

}  // namespace testlib

#define TEST(NAME)                                                     \
  static void test_##NAME();                                           \
  static testlib::Registrar registrar_##NAME(#NAME, test_##NAME);      \
  static void test_##NAME()

#define CHECK(COND)                                                    \
  do {                                                                 \
    if (!(COND)) {                                                     \
      printf("    CHECK failed: %s  (%s:%d)\n", #COND, __FILE__, __LINE__); \
      testlib::failures()++;                                           \
    }                                                                  \
  } while (0)

#define CHECK_EQ(A, B)                                                 \
  do {                                                                 \
    auto a_ = (A);                                                     \
    auto b_ = (B);                                                     \
    if (!(a_ == b_)) {                                                 \
      printf("    CHECK_EQ failed: %s == %s  (%lld vs %lld)  (%s:%d)\n", \
             #A, #B, (long long)a_, (long long)b_, __FILE__, __LINE__); \
      testlib::failures()++;                                           \
    }                                                                  \
  } while (0)

int main() {
  int bad_cases = 0;
  for (auto& c : testlib::cases()) {
    int before = testlib::failures();
    c.fn();
    bool ok = testlib::failures() == before;
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", c.name);
    if (!ok) bad_cases++;
  }
  printf("%zu cases, %d failed\n", testlib::cases().size(), bad_cases);
  return bad_cases == 0 ? 0 : 1;
}

#endif  // TESTLIB_HPP
