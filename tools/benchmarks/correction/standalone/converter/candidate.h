#pragma once
#include <cstdint>
#include <string>

namespace mozc::converter {
struct Candidate {
  std::string key, value;
  uint32_t attributes = 0;
  uint32_t converted_segment_count = 0;
  int cost = 0;
  std::string content_key, content_value;
  uint32_t effective_converted_segment_count() const {
    return converted_segment_count ? converted_segment_count : 1;
  }
};
}  // namespace mozc::converter
