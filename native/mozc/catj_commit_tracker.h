#ifndef MOZC_CATJ_CATJ_COMMIT_TRACKER_H_
#define MOZC_CATJ_CATJ_COMMIT_TRACKER_H_

#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "catj_correction_history.h"

namespace mozc::catj {

namespace rust {
struct Tracker;
}

// One tracker per Mozc session. TSF can confirm results asynchronously.
class CommitTracker {
 public:
  CommitTracker() = default;
  CommitTracker(const CommitTracker& other);
  CommitTracker(CommitTracker&&) noexcept = default;
  CommitTracker& operator=(CommitTracker other) noexcept;

  struct Confirmed {
    uint64_t generation;
    std::string text;
    std::vector<Correction> corrections;
    bool starts_new_run = false;
  };

  uint64_t Prepare(uint64_t generation, int32_t revision, std::string_view text,
                   std::vector<Correction> corrections,
                   std::vector<CommittedSegment> segments) {
    return PrepareViews(generation, revision, text, corrections, segments);
  }
  // A complete single token can be submitted directly from Mozc. Rust
  // copies all bytes before the initializer list expires.
  uint64_t Prepare(uint64_t generation, int32_t revision, std::string_view text,
                   std::vector<Correction> corrections,
                   std::initializer_list<CommittedSegment> segments) {
    return PrepareViews(generation, revision, text, corrections, segments);
  }
  bool Confirm(uint64_t id, uint64_t generation, int32_t revision,
               std::string_view text, bool starts_new_run,
               uint64_t replaced_id = 0, uint32_t offset_utf16 = 0);

  // Drain the confirmed prefix in issue order. At the next commit or session
  // end, skip missing acknowledgements only as far as the last confirmed item.
  std::optional<Confirmed> TakeReady(bool skip_gaps = false);
  void Reset();

 private:
  uint64_t PrepareViews(uint64_t generation, int32_t revision,
                        std::string_view text,
                        std::span<const Correction> corrections,
                        std::span<const CommittedSegment> segments);
  struct DropTracker {
    void operator()(rust::Tracker* tracker) const noexcept;
  };
  std::unique_ptr<rust::Tracker, DropTracker> tracker_;
};

}  // namespace mozc::catj

#endif  // MOZC_CATJ_CATJ_COMMIT_TRACKER_H_
