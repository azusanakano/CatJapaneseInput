#include "catj_commit_tracker.h"

#include <array>
#include <cstddef>

#include "catj_rust.h"

namespace mozc::catj {
namespace rust {

extern "C" {
Tracker* catj_tracker_new(const Tracker* source);
void catj_tracker_free(Tracker* tracker);
void catj_tracker_reset(Tracker* tracker);
uint64_t catj_tracker_prepare_one(Tracker* tracker, uint64_t generation,
                                  int32_t revision, Bytes text, Bytes reading,
                                  Bytes value);
uint64_t catj_tracker_prepare(Tracker* tracker, uint64_t generation,
                              int32_t revision, Bytes text,
                              const CorrectionView* corrections,
                              std::size_t correction_count,
                              const SegmentView* segments,
                              std::size_t segment_count);
bool catj_tracker_confirm(Tracker* tracker, uint64_t id, uint64_t generation,
                          int32_t revision, Bytes text, bool starts_new_run,
                          uint64_t replaced_id, uint32_t offset_utf16);
bool catj_tracker_take(Tracker* tracker, bool skip_gaps, void* output,
                       void (*emit)(void*, uint64_t, Bytes, const CorrectionView*,
                                    std::size_t, bool) noexcept);
}

}  // namespace rust

void CommitTracker::DropTracker::operator()(rust::Tracker* tracker) const noexcept {
  rust::catj_tracker_free(tracker);
}

CommitTracker::CommitTracker(const CommitTracker& other)
    : tracker_(rust::catj_tracker_new(other.tracker_.get())) {}

CommitTracker& CommitTracker::operator=(CommitTracker other) noexcept {
  tracker_.swap(other.tracker_);
  return *this;
}

uint64_t CommitTracker::PrepareViews(uint64_t generation, int32_t revision,
                                     std::string_view text,
                                     std::span<const Correction> corrections,
                                     std::span<const CommittedSegment> segments) {
  if (!tracker_) tracker_.reset(rust::catj_tracker_new(nullptr));
  if (segments.size() == 1 && corrections.empty()) {
    const auto& segment = segments.front();
    return rust::catj_tracker_prepare_one(
        tracker_.get(), generation, revision, rust::Bytes(text),
        rust::Bytes(segment.reading), rust::Bytes(segment.value));
  }
  // One explicit correction or two committed segments still fit on the stack.
  if (segments.size() <= 2 && corrections.size() <= 1) {
    std::array<rust::SegmentView, 2> parts;
    for (std::size_t i = 0; i < segments.size(); ++i) {
      parts[i] = rust::View(segments[i]);
    }
    rust::CorrectionView choice;
    if (!corrections.empty()) choice = rust::View(corrections.front());
    return rust::catj_tracker_prepare(tracker_.get(), generation, revision,
                                      rust::Bytes(text), &choice, corrections.size(),
                                      parts.data(), segments.size());
  }
  std::vector<rust::CorrectionView> choices;
  choices.reserve(corrections.size());
  for (const auto& change : corrections) choices.push_back(rust::View(change));
  std::vector<rust::SegmentView> parts;
  parts.reserve(segments.size());
  for (const auto& part : segments) parts.push_back(rust::View(part));
  return rust::catj_tracker_prepare(tracker_.get(), generation, revision,
                                    rust::Bytes(text), choices.data(), choices.size(),
                                    parts.data(), parts.size());
}

bool CommitTracker::Confirm(uint64_t id, uint64_t generation, int32_t revision,
                            std::string_view text, bool starts_new_run,
                            uint64_t replaced_id, uint32_t offset_utf16) {
  return rust::catj_tracker_confirm(tracker_.get(), id, generation, revision,
                                    text, starts_new_run, replaced_id, offset_utf16);
}

std::optional<CommitTracker::Confirmed> CommitTracker::TakeReady(bool skip_gaps) {
  std::optional<Confirmed> result;
  // Rust lends the record only for this synchronous callback.
  const auto copy = [](void* output, uint64_t generation, rust::Bytes text,
                       const rust::CorrectionView* choices, std::size_t count,
                       bool starts_new_run) noexcept {
    auto& record = static_cast<std::optional<Confirmed>*>(output)->emplace();
    record.generation = generation;
    record.text.assign(text.view());
    record.starts_new_run = starts_new_run;
    if (count == 0) return;
    record.corrections.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      record.corrections.push_back(rust::Copy(choices[i]));
    }
  };
  if (!rust::catj_tracker_take(tracker_.get(), skip_gaps, &result, copy)) return std::nullopt;
  return result;
}

void CommitTracker::Reset() { rust::catj_tracker_reset(tracker_.get()); }

}  // namespace mozc::catj
