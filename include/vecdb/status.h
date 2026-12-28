// Status / Result<T>: how every fallible function reports errors (no exceptions for expected
// errors).
#pragma once

#include <string>
#include <utility>
#include <variant>

namespace vecdb {

class Status {
 public:
  enum class Code {
    kOk,
    kNotFound,
    kAlreadyExists,
    kCorruption,
    kIOError,
    kInvalidArgument,
    kNotImplemented
  };

  Status() = default;
  static Status OK() { return Status(); }
  static Status NotFound(std::string m) { return Status(Code::kNotFound, std::move(m)); }
  static Status AlreadyExists(std::string m) { return Status(Code::kAlreadyExists, std::move(m)); }
  static Status Corruption(std::string m) { return Status(Code::kCorruption, std::move(m)); }
  static Status IOError(std::string m) { return Status(Code::kIOError, std::move(m)); }
  static Status InvalidArgument(std::string m) {
    return Status(Code::kInvalidArgument, std::move(m));
  }
  static Status NotImplemented(std::string m) {
    return Status(Code::kNotImplemented, std::move(m));
  }

  bool ok() const { return code_ == Code::kOk; }
  Code code() const { return code_; }
  const std::string& message() const { return msg_; }
  // The same error with `where` in front of the message.
  Status WithContext(const std::string& where) const { return Status(code_, where + ": " + msg_); }
  std::string ToString() const;  // e.g. "Corruption: bad CRC at offset 120"

 private:
  Status(Code c, std::string m) : code_(c), msg_(std::move(m)) {}
  Code code_ = Code::kOk;
  std::string msg_;
};

// Either a value or an error. Check with is_error(r) before std::get<T>(std::move(r)).
template <class T>
using Result = std::variant<T, Status>;

template <class T>
bool is_error(const Result<T>& r) {
  return std::holds_alternative<Status>(r);
}

}  // namespace vecdb
