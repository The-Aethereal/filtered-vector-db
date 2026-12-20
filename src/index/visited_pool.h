// Visited set for graph search: an epoch-stamped array that is never cleared (bump the epoch per
// search instead). 3-5x faster than std::unordered_set. A small pool hands one list to each search,
// so concurrent readers (Day 13) never share one.
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace vecdb {

class VisitedList {
 public:
  // Starts a new search over `n` nodes.
  void reset(size_t n) {
    if (marks_.size() < n) marks_.resize(n, 0);
    if (++epoch_ == 0) {  // wrapped around: clear once, restart at 1
      std::fill(marks_.begin(), marks_.end(), 0);
      epoch_ = 1;
    }
  }
  bool visited(uint32_t id) const { return marks_[id] == epoch_; }
  void mark(uint32_t id) { marks_[id] = epoch_; }

 private:
  std::vector<uint32_t> marks_;
  uint32_t epoch_ = 0;
};

class VisitedPool {
 public:
  std::unique_ptr<VisitedList> acquire() {
    std::lock_guard<std::mutex> g(mu_);
    if (free_.empty()) return std::make_unique<VisitedList>();
    auto v = std::move(free_.back());
    free_.pop_back();
    return v;
  }
  void release(std::unique_ptr<VisitedList> v) {
    std::lock_guard<std::mutex> g(mu_);
    free_.push_back(std::move(v));
  }

 private:
  std::mutex mu_;
  std::vector<std::unique_ptr<VisitedList>> free_;
};

}  // namespace vecdb
