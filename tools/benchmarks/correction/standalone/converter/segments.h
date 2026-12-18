#pragma once
#include <cstddef>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include "converter/candidate.h"

// Minimal in-memory storage for fixed candidates, private to this build.
// All learning, matching, eligibility and swap decisions live in native/mozc.
namespace mozc {
class Segment {
 public:
  enum SegmentType { FREE, FIXED_VALUE };
  SegmentType segment_type() const { return type_; }
  void set_segment_type(SegmentType type) { type_ = type; }
  const std::string& key() const { return key_; }
  void set_key(std::string key) { key_ = std::move(key); }
  int candidates_size() const { return static_cast<int>(candidates_.size()); }
  const converter::Candidate& candidate(int i) const { return candidates_.at(i); }
  converter::Candidate* mutable_candidate(int i) { return &candidates_.at(i); }
  converter::Candidate* add_candidate() { return &candidates_.emplace_back(); }
  void pop_back_candidate() { candidates_.pop_back(); }
  void swap_candidates(int i, int j) {
    std::swap(candidates_.at(i), candidates_.at(j));
  }

 private:
  SegmentType type_ = FREE;
  std::string key_;
  std::vector<converter::Candidate> candidates_;
};

class Segments {
 public:
  size_t conversion_segments_size() const { return segments_.size(); }
  const Segment& conversion_segment(size_t i) const { return segments_.at(i); }
  Segment* mutable_conversion_segment(size_t i) { return &segments_.at(i); }
  Segment* add_segment() { return &segments_.emplace_back(); }

 private:
  // Mozc preserves references to earlier segments when another is appended.
  std::deque<Segment> segments_;
};
}  // namespace mozc
