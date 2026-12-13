#include "catj_commit_tracker.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace mozc::catj {

uint64_t CommitTracker::Prepare(uint64_t generation, int32_t revision,
                                std::string text,
                                std::vector<Correction> corrections,
                                std::vector<CommittedSegment> segments) {
  if (generation != generation_ || revision != revision_) {
    Reset();
    generation_ = generation;
    revision_ = revision;
  }
  // Match the bound on the TSF confirmation queue.
  constexpr std::size_t kMaxPending = 8;
  if (pending_.size() == kMaxPending) {
    pending_.pop_front();
    pending_.front().record.starts_new_run = true;
  }
  pending_.push_back({++next_id_, {generation, std::move(text),
                                  std::move(corrections)}, std::move(segments)});
  return next_id_;
}

bool CommitTracker::Confirm(uint64_t id, uint64_t generation, int32_t revision,
                            std::string_view text, bool starts_new_run,
                            uint64_t replaced_id, uint32_t offset_utf16) {
  if (generation != generation_ || revision != revision_) return false;
  const auto it = std::find_if(pending_.begin(), pending_.end(),
                               [id](const Pending& p) { return p.id == id; });
  if (it == pending_.end() || it->confirmed || it->record.text != text) {
    return false;
  }
  it->confirmed = true;
  it->record.starts_new_run |= starts_new_run;
  // A retype needs an already confirmed predecessor at the time of the ACK.
  // Sorting late notifications must not invent a replacement relationship.
  if (replaced_id && replaced_id == previous_id_ && id == previous_id_ + 1) {
    if (auto change = FindRetypedCorrection(previous_segments_, it->segments,
                                             offset_utf16)) {
      it->record.corrections.push_back(std::move(*change));
    }
  }
  return true;
}

std::optional<CommitTracker::Confirmed> CommitTracker::TakeReady(bool skip_gaps) {
  if (pending_.empty()) return std::nullopt;
  if (!pending_.front().confirmed) {
    if (!skip_gaps) return std::nullopt;
    const auto next = std::find_if(pending_.begin(), pending_.end(),
                                   [](const Pending& p) { return p.confirmed; });
    if (next == pending_.end()) return std::nullopt;
    pending_.erase(pending_.begin(), next);
    pending_.front().record.starts_new_run = true;
  }
  auto item = std::move(pending_.front());
  pending_.pop_front();
  previous_id_ = item.id;
  previous_segments_ = std::move(item.segments);
  return std::move(item.record);
}

void CommitTracker::Reset() {
  pending_.clear();
  previous_id_ = 0;
  previous_segments_.clear();
}

}  // namespace mozc::catj
