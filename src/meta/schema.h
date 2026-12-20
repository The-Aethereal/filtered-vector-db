#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vecdb {

using AttrId = uint16_t;  // index into Schema::attrs

struct AttrValue {  // one (attribute, value) pair of a vector; WAL: u16 attr_id + u32 value
  AttrId attr;
  uint32_t value;
};

struct Schema {
  std::vector<std::string> attrs;  // e.g. {"sel", "category", "day", "cluster_id"}
};

}  // namespace vecdb
