#pragma once

#include <cstdint>

namespace vecdb {

// SplitMix64: a stateless 64-bit mixer. Same input -> same output, on every run and machine.
inline uint64_t splitmix64(uint64_t x) {
  x += 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

}  // namespace vecdb
