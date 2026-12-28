#include "meta/filter_parse.h"

#include <cctype>
#include <cstdint>
#include <memory>
#include <utility>

namespace vecdb {
namespace {

enum class Tok { End, Ident, Num, Eq, Compare, LParen, RParen, LBracket, RBracket, Comma, DotDot };

struct Token {
  Tok kind = Tok::End;
  std::string text;
  uint64_t num = 0;
  size_t col = 1;  // 1-based
};

std::string Upper(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

class Parser {
 public:
  Parser(const std::string& s, const Schema& schema) : s_(s), schema_(schema) {}

  Result<FilterExpr> Run() {
    if (Status st = Next(); !st.ok()) return st;
    if (cur_.kind == Tok::End) return FilterExpr{True{}};
    Result<FilterExpr> e = ParseOr();
    if (is_error(e)) return e;
    if (cur_.kind != Tok::End) return Err(cur_, "unexpected " + Describe(cur_));
    return e;
  }

 private:
  static Status Err(const Token& t, const std::string& msg) {
    return Status::InvalidArgument("filter: " + msg + " at column " + std::to_string(t.col));
  }
  static std::string Describe(const Token& t) {
    switch (t.kind) {
      case Tok::End:
        return "end of input";
      case Tok::Num:
        return "number " + t.text;
      case Tok::Ident:
        return "'" + t.text + "'";
      default:
        return "'" + t.text + "'";
    }
  }
  bool IsKw(const char* kw) const { return cur_.kind == Tok::Ident && Upper(cur_.text) == kw; }

  Status Next() {
    while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    cur_ = Token{};
    cur_.col = pos_ + 1;
    if (pos_ >= s_.size()) return Status::OK();
    const char c = s_[pos_];
    auto one = [&](Tok k) {
      cur_.kind = k;
      cur_.text = std::string(1, c);
      ++pos_;
      return Status::OK();
    };
    if (c == '(') return one(Tok::LParen);
    if (c == ')') return one(Tok::RParen);
    if (c == '[') return one(Tok::LBracket);
    if (c == ']') return one(Tok::RBracket);
    if (c == ',') return one(Tok::Comma);
    if (c == '=') {
      cur_.kind = Tok::Eq;
      cur_.text = "=";
      ++pos_;
      if (pos_ < s_.size() && s_[pos_] == '=') {
        cur_.text = "==";
        ++pos_;
      }
      return Status::OK();
    }
    if (c == '<' || c == '>' || c == '!') {
      cur_.text = std::string(1, c);
      ++pos_;
      if (pos_ < s_.size() && s_[pos_] == '=') {
        cur_.text += '=';
        ++pos_;
      }
      if (cur_.text == "!") return Err(cur_, "expected '!='");
      cur_.kind = Tok::Compare;
      return Status::OK();
    }
    if (c == '.' && pos_ + 1 < s_.size() && s_[pos_ + 1] == '.') {
      cur_.kind = Tok::DotDot;
      cur_.text = "..";
      pos_ += 2;
      return Status::OK();
    }
    if (std::isdigit(static_cast<unsigned char>(c))) {
      uint64_t v = 0;
      const size_t start = pos_;
      while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
        v = v * 10 + static_cast<uint64_t>(s_[pos_] - '0');
        if (v > UINT32_MAX) return Err(cur_, "number out of range (max 4294967295)");
        ++pos_;
      }
      cur_.kind = Tok::Num;
      cur_.text = s_.substr(start, pos_ - start);
      cur_.num = v;
      return Status::OK();
    }
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      const size_t start = pos_;
      while (pos_ < s_.size() &&
             (std::isalnum(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '_'))
        ++pos_;
      cur_.kind = Tok::Ident;
      cur_.text = s_.substr(start, pos_ - start);
      return Status::OK();
    }
    size_t n = 1;  // a whole UTF-8 character, so that the message is valid text
    while (pos_ + n < s_.size() && (static_cast<unsigned char>(s_[pos_ + n]) & 0xC0) == 0x80) ++n;
    if (c == '\0') return Err(cur_, "unexpected NUL character");
    return Err(cur_, "unexpected character '" + s_.substr(pos_, n) + "'");
  }

  Result<FilterExpr> ParseOr() {
    Result<FilterExpr> first = ParseAnd();
    if (is_error(first)) return first;
    if (!IsKw("OR")) return first;
    auto node = std::make_shared<Or>();
    node->kids.push_back(std::get<FilterExpr>(std::move(first)));
    while (IsKw("OR")) {
      if (Status st = Next(); !st.ok()) return st;
      Result<FilterExpr> k = ParseAnd();
      if (is_error(k)) return k;
      node->kids.push_back(std::get<FilterExpr>(std::move(k)));
    }
    return FilterExpr{std::shared_ptr<const Or>(std::move(node))};
  }

  Result<FilterExpr> ParseAnd() {
    Result<FilterExpr> first = ParseUnary();
    if (is_error(first)) return first;
    if (!IsKw("AND")) return first;
    auto node = std::make_shared<And>();
    node->kids.push_back(std::get<FilterExpr>(std::move(first)));
    while (IsKw("AND")) {
      if (Status st = Next(); !st.ok()) return st;
      Result<FilterExpr> k = ParseUnary();
      if (is_error(k)) return k;
      node->kids.push_back(std::get<FilterExpr>(std::move(k)));
    }
    return FilterExpr{std::shared_ptr<const And>(std::move(node))};
  }

  Result<FilterExpr> ParseUnary() {
    if (++depth_ > 64) return Err(cur_, "expression nested too deeply");
    struct Guard {
      int& d;
      ~Guard() { --d; }
    } guard{depth_};
    if (IsKw("NOT")) {
      if (Status st = Next(); !st.ok()) return st;
      Result<FilterExpr> k = ParseUnary();
      if (is_error(k)) return k;
      auto node = std::make_shared<Not>();
      node->kid = std::get<FilterExpr>(std::move(k));
      return FilterExpr{std::shared_ptr<const Not>(std::move(node))};
    }
    if (cur_.kind == Tok::LParen) {
      const Token open = cur_;
      if (Status st = Next(); !st.ok()) return st;
      Result<FilterExpr> e = ParseOr();
      if (is_error(e)) return e;
      if (cur_.kind != Tok::RParen) return Err(open, "unclosed '('");
      if (Status st = Next(); !st.ok()) return st;
      return e;
    }
    return ParsePred();
  }

  Result<uint32_t> ExpectNum(const char* what) {
    if (cur_.kind != Tok::Num)
      return Err(cur_, std::string("expected ") + what + ", got " + Describe(cur_));
    const auto v = static_cast<uint32_t>(cur_.num);
    if (Status st = Next(); !st.ok()) return st;
    return v;
  }

  Result<FilterExpr> ParsePred() {
    if (cur_.kind != Tok::Ident) return Err(cur_, "expected attribute name, got " + Describe(cur_));
    const Token name = cur_;
    AttrId attr = 0;
    bool found = false;
    for (size_t i = 0; i < schema_.attrs.size(); ++i)
      if (schema_.attrs[i] == name.text) {
        attr = static_cast<AttrId>(i);
        found = true;
        break;
      }
    if (!found) return Err(name, "unknown attribute '" + name.text + "'");
    if (Status st = Next(); !st.ok()) return st;

    if (cur_.kind == Tok::Eq) {
      if (Status st = Next(); !st.ok()) return st;
      Result<uint32_t> v = ExpectNum("a number after '='");
      if (is_error(v)) return std::get<Status>(v);
      return FilterExpr{Eq{attr, std::get<uint32_t>(v)}};
    }
    if (cur_.kind == Tok::Compare) {
      const std::string op = cur_.text;
      if (Status st = Next(); !st.ok()) return st;
      Result<uint32_t> r = ExpectNum("a number after a comparison");
      if (is_error(r)) return std::get<Status>(r);
      const uint32_t v = std::get<uint32_t>(r);
      const FilterExpr nothing = In{attr, {}};
      if (op == "<") return v == 0 ? nothing : FilterExpr{Range{attr, 0, v - 1}};
      if (op == "<=") return FilterExpr{Range{attr, 0, v}};
      if (op == ">") return v == UINT32_MAX ? nothing : FilterExpr{Range{attr, v + 1, UINT32_MAX}};
      if (op == ">=") return FilterExpr{Range{attr, v, UINT32_MAX}};
      return FilterExpr{std::make_shared<const Not>(Not{Eq{attr, v}})};  // !=
    }
    if (IsKw("BETWEEN")) {
      if (Status st = Next(); !st.ok()) return st;
      Result<uint32_t> lo = ExpectNum("a number after BETWEEN");
      if (is_error(lo)) return std::get<Status>(lo);
      if (!IsKw("AND")) return Err(cur_, "expected AND in BETWEEN, got " + Describe(cur_));
      if (Status st = Next(); !st.ok()) return st;
      const Token hi_tok = cur_;
      Result<uint32_t> hi = ExpectNum("a number after AND");
      if (is_error(hi)) return std::get<Status>(hi);
      if (std::get<uint32_t>(hi) < std::get<uint32_t>(lo))
        return Err(hi_tok, "empty range (hi < lo)");
      return FilterExpr{Range{attr, std::get<uint32_t>(lo), std::get<uint32_t>(hi)}};
    }
    if (IsKw("IN")) {
      if (Status st = Next(); !st.ok()) return st;
      if (cur_.kind != Tok::LBracket)
        return Err(cur_, "expected '[' after IN, got " + Describe(cur_));
      if (Status st = Next(); !st.ok()) return st;
      std::vector<uint32_t> vs;
      bool is_range = false;
      uint32_t lo = 0, hi = 0;
      while (true) {
        const Token item = cur_;
        Result<uint32_t> v = ExpectNum("a number in the IN list");
        if (is_error(v)) return std::get<Status>(v);
        if (cur_.kind == Tok::DotDot) {
          if (!vs.empty()) return Err(cur_, "a range lo..hi cannot be mixed with other list items");
          if (Status st = Next(); !st.ok()) return st;
          const Token hi_tok = cur_;
          Result<uint32_t> h = ExpectNum("a number after '..'");
          if (is_error(h)) return std::get<Status>(h);
          lo = std::get<uint32_t>(v);
          hi = std::get<uint32_t>(h);
          if (hi < lo) return Err(hi_tok, "empty range (hi < lo)");
          is_range = true;
          if (cur_.kind != Tok::RBracket) return Err(cur_, "expected ']' after range");
          break;
        }
        (void)item;
        vs.push_back(std::get<uint32_t>(v));
        if (cur_.kind == Tok::Comma) {
          if (Status st = Next(); !st.ok()) return st;
          continue;
        }
        if (cur_.kind == Tok::RBracket) break;
        return Err(cur_, "expected ',' or ']', got " + Describe(cur_));
      }
      if (Status st = Next(); !st.ok()) return st;  // consume ']'
      if (is_range) return FilterExpr{Range{attr, lo, hi}};
      return FilterExpr{In{attr, std::move(vs)}};
    }
    return Err(cur_, "expected a comparison, IN or BETWEEN after '" + name.text + "', got " +
                         Describe(cur_));
  }

  const std::string& s_;
  const Schema& schema_;
  size_t pos_ = 0;
  int depth_ = 0;
  Token cur_;
};

}  // namespace

Result<FilterExpr> ParseFilter(const std::string& text, const Schema& schema) {
  return Parser(text, schema).Run();
}

}  // namespace vecdb
