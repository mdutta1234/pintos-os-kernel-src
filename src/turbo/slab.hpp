#ifndef TURBO_SLAB_HPP
#define TURBO_SLAB_HPP

// Fixed-size object pool over a caller-supplied memory region.
//
// - O(1) allocate and release, no heap, no system calls.
// - Release detects a pointer outside the pool, a misaligned pointer and
//   a double release, and reports them by returning false.
// - init() writes to every object, so every page of the region is touched
//   (pre-faulted) before the first allocate().
// - Not thread-safe: use one pool per thread, or guard it externally.

#include <stddef.h>
#include <stdint.h>

namespace turbo {

class SlabPool {
 public:
  // Sets up a pool of objects of at least OBJ_SIZE bytes in
  // [MEM, MEM + BYTES).  ALIGN must be a power of two.  Returns false if
  // not even one object fits.
  bool init(void* mem, size_t bytes, size_t obj_size, size_t align = 8) noexcept {
    if (mem == nullptr || align == 0 || (align & (align - 1)) != 0) return false;
    if (obj_size < sizeof(uint32_t)) obj_size = sizeof(uint32_t);
    obj_size_ = (obj_size + align - 1) & ~(align - 1);

    uintptr_t start = (reinterpret_cast<uintptr_t>(mem) + align - 1) & ~(align - 1);
    uintptr_t end = reinterpret_cast<uintptr_t>(mem) + bytes;
    if (start >= end) return false;

    // Find the largest count whose bitmap header plus objects fit.
    size_t n = (end - start) / obj_size_;
    while (n > 0) {
      size_t header = ((n + 31) / 32) * sizeof(uint32_t);
      header = (header + align - 1) & ~(align - 1);
      if (header + n * obj_size_ <= end - start) {
        bitmap_ = reinterpret_cast<uint32_t*>(start);
        base_ = reinterpret_cast<uint8_t*>(start + header);
        break;
      }
      n--;
    }
    if (n == 0 || n >= kNone) return false;

    count_ = static_cast<uint32_t>(n);
    in_use_ = 0;
    for (size_t w = 0; w < (n + 31) / 32; w++) bitmap_[w] = 0;
    // Chain every object into the free list, touching each one.
    for (uint32_t i = 0; i < count_; i++) {
      *next_slot(i) = (i + 1 < count_) ? i + 1 : kNone;
    }
    free_head_ = 0;
    return true;
  }

  // Returns an object, or nullptr if the pool is exhausted.
  void* allocate() noexcept {
    if (free_head_ == kNone) return nullptr;
    uint32_t i = free_head_;
    free_head_ = *next_slot(i);
    bitmap_[i / 32] |= (1u << (i % 32));
    in_use_++;
    return base_ + static_cast<size_t>(i) * obj_size_;
  }

  // Returns false (and changes nothing) if P is not a currently allocated
  // object of this pool.
  bool release(void* p) noexcept {
    uint8_t* b = static_cast<uint8_t*>(p);
    if (b < base_ || b >= base_ + static_cast<size_t>(count_) * obj_size_) return false;
    size_t off = static_cast<size_t>(b - base_);
    if (off % obj_size_ != 0) return false;
    uint32_t i = static_cast<uint32_t>(off / obj_size_);
    if ((bitmap_[i / 32] & (1u << (i % 32))) == 0) return false;  // double release
    bitmap_[i / 32] &= ~(1u << (i % 32));
    *next_slot(i) = free_head_;
    free_head_ = i;
    in_use_--;
    return true;
  }

  size_t capacity() const noexcept { return count_; }
  size_t in_use() const noexcept { return in_use_; }
  size_t object_size() const noexcept { return obj_size_; }

 private:
  static constexpr uint32_t kNone = 0xFFFFFFFFu;

  uint32_t* next_slot(uint32_t i) noexcept {
    return reinterpret_cast<uint32_t*>(base_ + static_cast<size_t>(i) * obj_size_);
  }

  uint32_t* bitmap_ = nullptr;
  uint8_t* base_ = nullptr;
  size_t obj_size_ = 0;
  uint32_t count_ = 0;
  uint32_t free_head_ = kNone;
  size_t in_use_ = 0;
};

}  // namespace turbo

#endif  // TURBO_SLAB_HPP
