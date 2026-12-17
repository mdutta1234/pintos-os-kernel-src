#ifndef TURBO_SPSC_RING_HPP
#define TURBO_SPSC_RING_HPP

// Lock-free single-producer single-consumer ring buffer.
//
// Exactly one thread may call push() and exactly one (other) thread may
// call pop().  Capacity is N elements.  Head and tail sit on separate
// cache lines so the two sides do not invalidate each other's line.
// Does not allocate and needs no standard library: ordering comes from the
// compiler's __atomic builtins, so it also builds in the freestanding kernel.

#include <stddef.h>

namespace turbo {

template <typename T, size_t N>
class SpscRing {
  static_assert(N >= 2 && (N & (N - 1)) == 0, "N must be a power of two");
  static_assert(__is_trivially_copyable(T), "T must be trivially copyable");

 public:
  // Producer side.  Returns false if the ring is full.
  bool push(const T& v) noexcept {
    const size_t tail = __atomic_load_n(&tail_, __ATOMIC_RELAXED);
    const size_t head = __atomic_load_n(&head_, __ATOMIC_ACQUIRE);
    if (tail - head == N) return false;
    buf_[tail & (N - 1)] = v;
    __atomic_store_n(&tail_, tail + 1, __ATOMIC_RELEASE);
    return true;
  }

  // Consumer side.  Returns false if the ring is empty.
  bool pop(T& out) noexcept {
    const size_t head = __atomic_load_n(&head_, __ATOMIC_RELAXED);
    const size_t tail = __atomic_load_n(&tail_, __ATOMIC_ACQUIRE);
    if (head == tail) return false;
    out = buf_[head & (N - 1)];
    __atomic_store_n(&head_, head + 1, __ATOMIC_RELEASE);
    return true;
  }

  // Approximate when called from a third thread.
  size_t size() const noexcept {
    return __atomic_load_n(&tail_, __ATOMIC_ACQUIRE) -
           __atomic_load_n(&head_, __ATOMIC_ACQUIRE);
  }

  static constexpr size_t capacity() noexcept { return N; }

 private:
  alignas(64) size_t head_ = 0;  // advanced by the consumer
  alignas(64) size_t tail_ = 0;  // advanced by the producer
  alignas(64) T buf_[N] = {};
};

}  // namespace turbo

#endif  // TURBO_SPSC_RING_HPP
