#ifndef MOZC_WIN32_CATJ_FIELD_CONTEXT_H_
#define MOZC_WIN32_CATJ_FIELD_CONTEXT_H_

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>

namespace mozc::win32 {

// One instance per TSF thread. The next synchronous read uses this budget.
class CatjPrecedingReadWindow {
 public:
  int limit() const { return kLimits[level_]; }

  void Record(std::chrono::microseconds elapsed) {
    using namespace std::chrono_literals;
    average_ = (2 * average_ + elapsed) / 3;
    if (average_ > 12ms && level_ > 0) {
      --level_;
      average_ = 0us;
    } else if (average_ < 2ms && level_ + 1 < kLimits.size()) {
      ++level_;
    }
  }

 private:
  static constexpr std::array kLimits = {20, 64, 256};
  std::size_t level_ = kLimits.size() - 1;
  std::chrono::microseconds average_{0};
};

// A suffix of Mozc results actually inserted into one verified edit field.
// Positions are TSF application character positions (UTF-16 on Windows).
class CatjCommittedText {
 public:
  std::string_view At(const void* document, const void* field, long start) const {
    if (document != document_ || field != field_ || start != end_) return {};
    return text_;
  }
  bool clipped() const { return clipped_; }
  bool empty() const { return text_.empty(); }
  void Clear() { *this = {}; }

  void Append(const void* document, const void* field, long start, long end,
              std::string_view text) {
    if (!document || !field || start < 0 || end <= start || text.empty()) {
      Clear();
      return;
    }
    if (At(document, field, start).empty()) {
      text_.clear();
      clipped_ = start != 0;
    }
    document_ = document;
    field_ = field;
    end_ = end;

    constexpr std::size_t kMaxBytes = 768;
    const std::size_t take = std::min(text.size(), kMaxBytes);
    const std::size_t keep = std::min(text_.size(), kMaxBytes - take);
    if (take != text.size() || keep != text_.size()) clipped_ = true;
    text_.erase(0, text_.size() - keep);
    text_.append(text.substr(text.size() - take));
    std::size_t first = 0;
    while (first < text_.size() &&
           (static_cast<unsigned char>(text_[first]) & 0xc0) == 0x80) ++first;
    text_.erase(0, first);
  }

 private:
  const void* document_ = nullptr;
  const void* field_ = nullptr;
  long end_ = -1;
  std::string text_;
  bool clipped_ = false;
};

}  // namespace mozc::win32
#endif  // MOZC_WIN32_CATJ_FIELD_CONTEXT_H_
