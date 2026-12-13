#ifndef MOZC_CATJ_CATJ_COMMIT_TRACKER_H_
#define MOZC_CATJ_CATJ_COMMIT_TRACKER_H_

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "catj_correction_history.h"

namespace mozc::catj {

// One tracker per Mozc session. TSF can confirm results asynchronously.
class CommitTracker {
 public:
  struct Confirmed {
    uint64_t generation;
    std::string text;
    std::vector<Correction> corrections;
    bool starts_new_run = false;
  };

  uint64_t Prepare(uint64_t generation, int32_t revision, std::string text,
                   std::vector<Correction> corrections,
                   std::vector<CommittedSegment> segments);
  bool Confirm(uint64_t id, uint64_t generation, int32_t revision,
               std::string_view text, bool starts_new_run,
               uint64_t replaced_id = 0, uint32_t offset_utf16 = 0);

  // Drain the confirmed prefix in issue order. At the next commit or session
  // end, skip missing acknowledgements only as far as the last confirmed item.
  std::optional<Confirmed> TakeReady(bool skip_gaps = false);
  void Reset();

 private:
  struct Pending {
    uint64_t id;
    Confirmed record;
    std::vector<CommittedSegment> segments;
    bool confirmed = false;
  };
  uint64_t next_id_ = 0;
  uint64_t generation_ = 0;
  int32_t revision_ = 0;
  std::deque<Pending> pending_;
  uint64_t previous_id_ = 0;
  std::vector<CommittedSegment> previous_segments_;
};

}  // namespace mozc::catj

#endif  // MOZC_CATJ_CATJ_COMMIT_TRACKER_H_
