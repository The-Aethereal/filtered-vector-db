// 64-byte-aligned allocator so vector rows start on a cache line (and suit AVX loads later).
#pragma once

#include <cstddef>
#include <new>

namespace vecdb {

template <class T, std::size_t Align = 64>
struct AlignedAllocator {
  using value_type = T;
  AlignedAllocator() = default;
  template <class U>
  AlignedAllocator(const AlignedAllocator<U, Align>&) {}
  template <class U>
  struct rebind {
    using other = AlignedAllocator<U, Align>;
  };
  T* allocate(std::size_t n) {
    return static_cast<T*>(::operator new(n * sizeof(T), std::align_val_t{Align}));
  }
  void deallocate(T* p, std::size_t) { ::operator delete(p, std::align_val_t{Align}); }
  bool operator==(const AlignedAllocator&) const { return true; }
};

}  // namespace vecdb
