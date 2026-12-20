// Untrusted Roaring bytes (snapshots): deserialize without throwing or aborting, then validate
// the bitmap's internal invariants, so a corrupt but CRC-valid section is rejected instead of
// crashing (readSafe throws on failure, and a structurally sized but invalid bitmap can make
// iteration read out of bounds).
#pragma once

#include <cstddef>
#include <optional>

#include "roaring/roaring.hh"

namespace vecdb {

inline std::optional<roaring::Roaring> read_bitmap_untrusted(const char* p, size_t n) {
  if (roaring::Roaring::serializedSizeInBytesSafe(p, n) != n) return std::nullopt;
  roaring::api::roaring_bitmap_t* r = roaring::api::roaring_bitmap_portable_deserialize_safe(p, n);
  if (r == nullptr) return std::nullopt;
  const char* reason = nullptr;
  if (!roaring::api::roaring_bitmap_internal_validate(r, &reason)) {
    roaring::api::roaring_bitmap_free(r);
    return std::nullopt;
  }
  return roaring::Roaring(r);  // takes over r's contents and frees the shell
}

}  // namespace vecdb
