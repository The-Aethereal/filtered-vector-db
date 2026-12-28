// Snapshot section ids. Each component owns a range; storage/ never interprets them.
#pragma once

#include <cstdint>

namespace vecdb {

// 100-199: HnswIndex
constexpr uint32_t kSecHnswMeta = 100;          // dim, M, M0, efC, seed, n, entry, max_level
constexpr uint32_t kSecHnswLevels = 101;        // n x u8
constexpr uint32_t kSecHnswLevel0 = 102;        // n x (1 + M0) x u32
constexpr uint32_t kSecHnswUpperOffsets = 103;  // (n + 1) x u64, in u32 units
constexpr uint32_t kSecHnswUpper = 104;         // flattened upper lists, u32
constexpr uint32_t kSecHnswVectors = 105;       // n x dim x f32

// 200-299: MetadataStore
constexpr uint32_t kSecMetaSchema = 200;    // attr count + names
constexpr uint32_t kSecMetaColumns = 201;   // per attr: u64 len + len x u32
constexpr uint32_t kSecMetaInverted = 202;  // per attr: bitmaps by value

// 300-399: db/
constexpr uint32_t kSecDbMeta = 300;   // u32 dim, u32 metric, u32 n_attrs, u64 last_lsn, u64 n_nodes
constexpr uint32_t kSecDbIdMap = 301;  // n_nodes x u64: NodeId -> VecId (live or tombstone)
constexpr uint32_t kSecDbLive = 302;   // Roaring portable bytes: live NodeIds

}  // namespace vecdb
