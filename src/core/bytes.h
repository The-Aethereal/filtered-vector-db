// Tiny little-endian encoder / decoder for on-disk formats (field by field, never a struct dump).
#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace vecdb {

// Bulk-copying u32/u64/f32 arrays to or from disk is only correct on a little-endian host. All
// code that does so includes this header, so the check lives here.
static_assert(std::endian::native == std::endian::little,
              "snapshot code bulk-copies arrays and assumes a little-endian host");

class ByteWriter {
 public:
  void u8(uint8_t v) { buf_.push_back(static_cast<std::byte>(v)); }
  void u32(uint32_t v) {
    for (int i = 0; i < 4; ++i) u8(static_cast<uint8_t>(v >> (8 * i)));
  }
  void u64(uint64_t v) {
    for (int i = 0; i < 8; ++i) u8(static_cast<uint8_t>(v >> (8 * i)));
  }
  void bytes(std::span<const std::byte> b) { buf_.insert(buf_.end(), b.begin(), b.end()); }
  void str(const std::string& s) {
    u32(static_cast<uint32_t>(s.size()));
    bytes({reinterpret_cast<const std::byte*>(s.data()), s.size()});
  }
  std::span<const std::byte> view() const { return buf_; }
  std::vector<std::byte>& buffer() { return buf_; }

 private:
  std::vector<std::byte> buf_;
};

// Reads from a span; any read past the end sets ok() = false and returns 0 / empty.
class ByteReader {
 public:
  explicit ByteReader(std::span<const std::byte> b) : b_(b) {}
  uint8_t u8() { return take(1) ? static_cast<uint8_t>(b_[pos_ - 1]) : 0; }
  uint32_t u32() { return static_cast<uint32_t>(le(4)); }
  uint64_t u64() { return le(8); }
  std::span<const std::byte> bytes(size_t n) {
    if (!take(n)) return {};
    return b_.subspan(pos_ - n, n);
  }
  std::string str() {
    const uint32_t n = u32();
    auto s = bytes(n);
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
  }
  bool ok() const { return ok_; }
  bool done() const { return ok_ && pos_ == b_.size(); }

 private:
  bool take(size_t n) {
    if (!ok_ || n > b_.size() - pos_) return ok_ = false;
    pos_ += n;
    return true;
  }
  uint64_t le(int n) {
    if (!take(static_cast<size_t>(n))) return 0;
    uint64_t v = 0;
    for (int i = 0; i < n; ++i)
      v |= static_cast<uint64_t>(static_cast<uint8_t>(b_[pos_ - n + i])) << (8 * i);
    return v;
  }
  std::span<const std::byte> b_;
  size_t pos_ = 0;
  bool ok_ = true;
};

}  // namespace vecdb
