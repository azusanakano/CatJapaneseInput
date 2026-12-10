#ifndef MOZC_WIN32_CATJ_FIELD_CONTEXT_H_
#define MOZC_WIN32_CATJ_FIELD_CONTEXT_H_

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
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

struct CatjAcpSpan {
  long start;
  long end;

  bool Contains(CatjAcpSpan other) const {
    return start <= other.start && other.start <= other.end && other.end <= end;
  }
};

// Only geometry and an opaque server-issued ID survive the edit session.
// The document tail length proves that the old range was actually removed.
class CatjRetypeTracker {
 public:
  struct Replacement {
    uint64_t commit_id = 0;
    uint32_t offset_utf16 = 0;
  };
  void Clear() { *this = {}; }
  bool Active() const { return id_ != 0; }
  bool Matches(const void* document, const void* field) const {
    return Active() && document == document_ && field == field_;
  }

  Replacement Commit(const void* document, const void* field, CatjAcpSpan span,
                     long document_end, uint64_t id) {
    Replacement replaced;
    if (document && field && id && span.start >= 0 && span.start < span.end &&
        span.end <= document_end) {
      if (Matches(document, field) && phase_ != Phase::kOriginal &&
          span.start == replacement_start_ && document_end - span.end == tail_) {
        replaced = {id_, static_cast<uint32_t>(span.start - remaining_.start)};
      }
      document_ = document;
      field_ = field;
      id_ = id;
      remaining_ = span;
      original_end_ = span.end;
      suffix_only_ = true;
      tail_ = document_end - span.end;
      phase_ = Phase::kOriginal;
      pending_own_notification_ = true;
    } else {
      Clear();
    }
    return replaced;
  }

  // change is empty for selection-only notifications. The caller rejects
  // ambiguous (multiple or unreadable) changed ranges before calling this.
  void Observe(bool own, long document_end, CatjAcpSpan selection,
               std::optional<CatjAcpSpan> change,
               std::optional<CatjAcpSpan> composition) {
    if (!Active()) return;
    const bool own_commit = pending_own_notification_ && own;
    pending_own_notification_ = false;
    if (document_end < tail_ ||
        !CatjAcpSpan{0, document_end}.Contains(selection)) return Clear();
    const long end = document_end - tail_;
    if (own_commit && end == remaining_.end && selection.start == end &&
        selection.end == end && (!change || remaining_.Contains(*change))) return;
    if (own && composition) {
      if (phase_ == Phase::kOriginal || composition->start != replacement_start_ ||
          composition->end != end || !composition->Contains(selection) ||
          (change && !composition->Contains(*change))) return Clear();
      phase_ = Phase::kComposing;
      return;
    }
    if (phase_ == Phase::kComposing) return Clear();
    if (change) {
      // A deletion has a collapsed changed range and a correspondingly
      // shorter document. Any insert, paste, or unrelated deletion cancels.
      if (own || end < remaining_.start || end >= remaining_.end ||
          change->start != change->end || selection.start != change->start ||
          selection.end != change->end || change->start < remaining_.start ||
          change->start > end) return Clear();
      suffix_only_ = suffix_only_ && change->start == end;
      remaining_.end = end;
    } else if (end != remaining_.end || !remaining_.Contains(selection) ||
               (phase_ == Phase::kDeleted && selection.end != end)) {
      return Clear();
    }
    if (end == remaining_.start ||
        (suffix_only_ && end < original_end_ && selection.start == end && selection.end == end)) {
      phase_ = Phase::kDeleted;
      replacement_start_ = end;
    } else if (selection.end == end && selection.start < end &&
               (selection.start == remaining_.start || suffix_only_)) {
      phase_ = Phase::kSelected;
      replacement_start_ = selection.start;
    } else {
      phase_ = Phase::kOriginal;
    }
  }

 private:
  enum class Phase { kOriginal, kSelected, kDeleted, kComposing };
  const void* document_ = nullptr;
  const void* field_ = nullptr;
  uint64_t id_ = 0;
  CatjAcpSpan remaining_{};
  long original_end_ = 0;
  long replacement_start_ = 0;
  long tail_ = 0;
  Phase phase_ = Phase::kOriginal;
  bool pending_own_notification_ = false;
  bool suffix_only_ = true;
};

}  // namespace mozc::win32
#endif  // MOZC_WIN32_CATJ_FIELD_CONTEXT_H_
