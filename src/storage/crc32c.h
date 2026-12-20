// CRC32C (Castagnoli): reflected poly 0x82F63B78, init/final xor 0xFFFFFFFF.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace vecdb {

uint32_t crc32c(std::span<const std::byte> data);

// Continues a finished CRC: crc32c_extend(crc32c(a), b) == crc32c(a ‖ b).
// crc32c_extend(0, b) == crc32c(b).
uint32_t crc32c_extend(uint32_t crc, std::span<const std::byte> data);

}  // namespace vecdb
