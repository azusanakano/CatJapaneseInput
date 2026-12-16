#include "catj_commit_tracker.h"

#include <array>
#include <cstddef>
#include <span>
#include <utility>
#include <variant>

#include "catj_rust.h"

namespace mozc::catj {
namespace rust {

// Plain state shared with tracker.rs. Only Rust mutates the queue. There
// are no pointers into the C++ slots, even when a session is copied.
struct Tracker {
  uint64_t generation, last_id, previous_id;
  int32_t revision;
  uint8_t len, confirmed, starts_new;
};
struct Delivery {
  uint8_t slot, skipped;
  bool starts_new_run, available;
};
enum class Ack : uint8_t { kRejected, kConfirmed, kCheckRetype };
static_assert(sizeof(Tracker) == 32 && offsetof(Tracker, len) == 28);
static_assert(sizeof(Delivery) == 4);

extern "C" {
uint64_t catj_tracker_prepare(Tracker*, uint64_t generation, int32_t revision,
                              bool* reset);
Ack catj_tracker_confirm(Tracker*, uint64_t id, uint64_t generation,
                         int32_t revision, Bytes expected, Bytes supplied,
                         bool starts_new_run, uint64_t replaced_id);
Delivery catj_tracker_take(Tracker*, bool skip_gaps);
void catj_tracker_reset(Tracker*);
}

}  // namespace rust

struct CommitTracker::Storage {
  // The low bits of each ID select one of the eight TSF queue slots.
  static constexpr std::size_t kSlots = 8;
  using Parts = std::variant<std::vector<CommittedSegment>, CommittedSegment>;
  struct Slot {
    Confirmed record;
    Parts parts;
  };
  rust::Tracker tracker{};
  std::array<Slot, kSlots> slots{};
  Parts previous;

  static std::span<const CommittedSegment> View(const Parts& parts) {
    if (const auto* one = std::get_if<CommittedSegment>(&parts)) {
      return {one, 1};
    }
    return std::get<0>(parts);
  }

  Slot& Get(uint64_t id) { return slots[id % kSlots]; }
  void Clear() {
    for (auto& slot : slots) slot = Slot{};
    previous.emplace<0>();
  }

  uint64_t Prepare(uint64_t generation, int32_t revision) {
    bool reset = false;
    const auto id = rust::catj_tracker_prepare(&tracker, generation, revision, &reset);
    if (reset) Clear();
    return id;
  }
};

CommitTracker::CommitTracker() = default;
CommitTracker::~CommitTracker() = default;
CommitTracker::CommitTracker(CommitTracker&&) noexcept = default;
CommitTracker::CommitTracker(const CommitTracker& other)
    : storage_(other.storage_ ? std::make_unique<Storage>(*other.storage_) : nullptr) {}

CommitTracker& CommitTracker::operator=(CommitTracker other) noexcept {
  storage_.swap(other.storage_);
  return *this;
}

CommitTracker::Confirmed& CommitTracker::Reserve(
    uint64_t generation, int32_t revision,
    std::vector<CommittedSegment>& segments, uint64_t& id) {
  if (!storage_) storage_ = std::make_unique<Storage>();
  id = storage_->Prepare(generation, revision);
  auto& slot = storage_->Get(id);
  slot.record.generation = generation;
  slot.parts = std::move(segments);
  return slot.record;
}

uint64_t CommitTracker::Prepare(
    uint64_t generation, int32_t revision, std::string_view text,
    std::vector<Correction> corrections,
    std::initializer_list<CommittedSegment> segments) {
  if (!storage_) storage_ = std::make_unique<Storage>();
  const auto id = storage_->Prepare(generation, revision);
  auto& slot = storage_->Get(id);
  slot.record.generation = generation;
  slot.record.text.assign(text);
  slot.record.corrections = std::move(corrections);
  if (segments.size() == 1) {
    slot.parts.emplace<1>(*segments.begin());
  } else {
    slot.parts.emplace<0>(segments);
  }
  return id;
}

bool CommitTracker::Confirm(uint64_t id, uint64_t generation, int32_t revision,
                            std::string_view text, bool starts_new_run,
                            uint64_t replaced_id, uint32_t offset_utf16) {
  if (!storage_) return false;
  auto& slot = storage_->Get(id);
  const auto ack = rust::catj_tracker_confirm(
      &storage_->tracker, id, generation, revision, rust::Bytes(slot.record.text),
      rust::Bytes(text), starts_new_run, replaced_id);
  if (ack == rust::Ack::kCheckRetype) {
    if (auto change = FindRetypedCorrection(Storage::View(storage_->previous),
                                            Storage::View(slot.parts), offset_utf16)) {
      slot.record.corrections.push_back(std::move(*change));
    }
  }
  return ack != rust::Ack::kRejected;
}

std::optional<CommitTracker::Confirmed> CommitTracker::TakeReady(bool skip_gaps) {
  if (!storage_) return std::nullopt;
  const auto next = rust::catj_tracker_take(&storage_->tracker, skip_gaps);
  if (!next.available) return std::nullopt;
  for (unsigned i = 1; i <= next.skipped; ++i) {
    storage_->Get(next.slot + Storage::kSlots - i) = Storage::Slot{};
  }
  auto& slot = storage_->Get(next.slot);
  slot.record.starts_new_run = next.starts_new_run;
  storage_->previous = std::move(slot.parts);
  return std::move(slot.record);
}

void CommitTracker::Reset() {
  if (storage_) {
    rust::catj_tracker_reset(&storage_->tracker);
    storage_->Clear();
  }
}

}  // namespace mozc::catj
