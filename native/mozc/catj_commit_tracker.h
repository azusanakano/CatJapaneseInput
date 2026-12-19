#ifndef MOZC_CATJ_CATJ_COMMIT_TRACKER_H_
#define MOZC_CATJ_CATJ_COMMIT_TRACKER_H_

#include <concepts>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "catj_correction_history.h"
#include "catj_efficiency.h"
#include "catj_rust.h"

namespace mozc::catj {

// The protobuf message owns every byte until both callbacks return.
struct CommitToken {
  rust::Bytes reading, value;
  bool left, right;
};

extern "C" bool catj_single_segment(rust::SegmentView, const CommitToken*);
extern "C" void catj_segments(
    rust::SegmentView, std::size_t, const void*,
    CommitToken (*)(const void*, std::size_t) noexcept,
    void*, void (*)(void*, const rust::SegmentView*, std::size_t) noexcept);

template <class Token>
CommitToken ViewCommitToken(const Token& token) {
  return {rust::Bytes(token.key()), rust::Bytes(token.value()),
          token.has_lid(), token.has_rid()};
}

template <class Result>
bool IsSingleCommit(const Result& result) {
  if (result.tokens_size() > 1) return false;
  const rust::SegmentView view{rust::Bytes(result.key()), rust::Bytes(result.value())};
  if (!result.tokens_size()) return catj_single_segment(view, nullptr);
  const auto first = ViewCommitToken(result.tokens(0));
  return catj_single_segment(view, &first);
}

template <class Result>
std::vector<CommittedSegment> CommitSegments(const Result& result) {
  std::vector<CommittedSegment> parts;
  catj_segments(
      {rust::Bytes(result.key()), rust::Bytes(result.value())},
      result.tokens_size(), &result,
      [](const void* source, std::size_t i) noexcept {
        return ViewCommitToken(static_cast<const Result*>(source)->tokens(static_cast<int>(i)));
      },
      &parts, [](void* out, const rust::SegmentView* items, std::size_t count) noexcept {
        auto& segments = *static_cast<std::vector<CommittedSegment>*>(out);
        segments.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
          segments.push_back({items[i].reading.str(), items[i].value.str()});
        }
      });
  return parts;
}

// One tracker per Mozc session. TSF can confirm results asynchronously.
class CommitTracker {
 public:
  CommitTracker();
  ~CommitTracker();
  CommitTracker(const CommitTracker& other);
  CommitTracker(CommitTracker&&) noexcept;
  CommitTracker& operator=(CommitTracker other) noexcept;

  struct Confirmed {
    uint64_t generation;
    std::string text;
    std::vector<Correction> corrections;
    bool starts_new_run = false;
    std::string previous_word;
    EfficiencySample efficiency;
  };
  void SetEfficiency(uint64_t id, EfficiencySample sample);

  // Copy borrowed fields directly to their slot. Mozc passes its own text
  // and transfers both vectors, so no intermediate record is needed.
  template <class Text, class Parts>
    requires std::same_as<Parts, std::vector<CommittedSegment>>
  uint64_t Prepare(uint64_t generation, int32_t revision, Text&& text,
                   std::vector<Correction> corrections,
                   Parts&& segments, uint32_t document_revision = 0) {
    uint64_t id;
    auto& record = Reserve(generation, revision, document_revision, segments, id);
    record.text = std::forward<Text>(text);
    record.corrections = std::move(corrections);
    return id;
  }
  uint64_t Prepare(uint64_t generation, int32_t revision, std::string_view text,
                   std::vector<Correction> corrections,
                   const std::vector<CommittedSegment>& segments,
                   uint32_t document_revision = 0) {
    return Prepare(generation, revision, text, std::move(corrections),
                   std::vector<CommittedSegment>(segments), document_revision);
  }
  // A complete single token can be submitted directly from Mozc.
  uint64_t Prepare(uint64_t generation, int32_t revision, std::string_view text,
                   std::vector<Correction> corrections,
                   std::initializer_list<CommittedSegment> segments,
                   uint32_t document_revision = 0);
  bool Confirm(uint64_t id, uint64_t generation, int32_t revision,
               std::string_view text, bool starts_new_run,
               uint64_t replaced_id = 0, uint32_t offset_utf16 = 0);

  // Drain the confirmed prefix in issue order. At the next commit or session
  // end, skip missing acknowledgements only as far as the last confirmed item.
  std::optional<Confirmed> TakeReady(bool skip_gaps = false);
  // Borrowed until the next tracker mutation. An explicit replacement can
  // still refer to these segments after the document has changed.
  std::span<const CommittedSegment> LastSegments() const;
  // Implicit word adjacency requires the same session, focus and document.
  std::string_view LastWord(uint64_t generation, int32_t revision,
                            uint32_t document_revision = 0) const;
  void BreakWordRun();
  void Reset();

 private:
  struct Storage;
  Storage& EnsureStorage();
  Confirmed& Reserve(uint64_t generation, int32_t revision, uint32_t document_revision,
                     std::vector<CommittedSegment>& segments, uint64_t& id);
  std::unique_ptr<Storage> storage_;
};

}  // namespace mozc::catj

#endif  // MOZC_CATJ_CATJ_COMMIT_TRACKER_H_
