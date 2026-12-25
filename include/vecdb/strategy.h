// The filter strategies a search can request, and the name of the one that ran (SearchStats).
#pragma once

namespace vecdb {

enum class Strategy { Pre, Post, TraverseStrict, TraversePermissive, Auto };

constexpr const char* strategy_name(Strategy s) {
  switch (s) {
    case Strategy::Pre:
      return "pre";
    case Strategy::Post:
      return "post";
    case Strategy::TraverseStrict:
      return "strict";
    case Strategy::TraversePermissive:
      return "permissive";
    case Strategy::Auto:
      return "auto";
  }
  return "?";
}

}  // namespace vecdb
