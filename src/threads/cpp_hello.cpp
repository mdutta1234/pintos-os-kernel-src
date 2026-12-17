#include "threads/cpp_hello.h"

extern "C" {
#include <stdio.h>
}

namespace {

template <typename T>
constexpr T square (T x) { return x * x; }

class Greeter {
 public:
  explicit Greeter (int value) : value_ (value) {}
  void greet () const { printf ("Hello from C++: %d\n", square (value_)); }

 private:
  int value_;
};

}  // namespace

extern "C" void cpp_hello (void) {
  Greeter greeter (7);
  greeter.greet ();
}
