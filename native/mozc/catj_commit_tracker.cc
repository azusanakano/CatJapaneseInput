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
    uint32_t document_revision = 0;
    bool replacement = false;
  };
  rust::Tracker tracker{};
  std::array<Slot, kSlots> slots{};
  Parts previous;
  uint32_t previous_document_revision = 0;
  bool contiguous = false;

  static std::span<const CommittedSegment> View(const Parts& parts) {
    if (const auto* one = std::get_if<CommittedSegment>(&parts)) {
      return {one, 1};
    }
    return std::get<0>(parts);
  }

  // Borrow from the tracker's storage, valid until the next delivery or reset.
  std::string_view PreviousWord() const {
    if (const auto* one = std::get_if<CommittedSegment>(&previous)) {
      return one->value;
    }
    const auto& parts = std::get<0>(previous);
    if (parts.empty()) return {};
    return parts.back().value;
  }

  Slot& Get(uint64_t id) { return slots[id % kSlots]; }
  void Clear() {
    for (auto& slot : slots) slot = Slot{};
    previous.emplace<0>();
    contiguous = false;
  }

  Slot& Prepare(uint64_t generation, int32_t revision,
                uint32_t document_revision, uint64_t& id) {
    bool reset = false;
    id = rust::catj_tracker_prepare(&tracker, generation, revision, &reset);
    if (reset) Clear();
    auto& slot = Get(id);
    slot.document_revision = document_revision;
    slot.replacement = false;
    slot.record.previous_word.clear();
    slot.record.efficiency = {};
    slot.record.generation = generation;
    return slot;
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

CommitTracker::Storage& CommitTracker::EnsureStorage() {
  if (!storage_) storage_ = std::make_unique<Storage>();
  return *storage_;
}

CommitTracker::Confirmed& CommitTracker::Reserve(
    uint64_t generation, int32_t revision, uint32_t document_revision,
    std::vector<CommittedSegment>& segments, uint64_t& id) {
  auto& slot = EnsureStorage().Prepare(generation, revision, document_revision, id);
  slot.parts = std::move(segments);
  return slot.record;
}

uint64_t CommitTracker::Prepare(
    uint64_t generation, int32_t revision, std::string_view text,
    std::vector<Correction> corrections,
    std::initializer_list<CommittedSegment> segments, uint32_t document_revision) {
  uint64_t id;
  auto& slot = EnsureStorage().Prepare(generation, revision, document_revision, id);
  slot.record.text.assign(text);
  slot.record.corrections = std::move(corrections);
  if (segments.size() == 1) {
    slot.parts.emplace<1>(*segments.begin());
  } else {
    slot.parts.emplace<0>(segments);
  }
  return id;
}

void CommitTracker::SetEfficiency(uint64_t id, EfficiencySample sample) {
  if (storage_ && id && id == storage_->tracker.last_id) {
    storage_->Get(id).record.efficiency = sample;
  }
}

bool CommitTracker::Confirm(uint64_t id, uint64_t generation, int32_t revision,
                            std::string_view text, bool starts_new_run,
                            uint64_t replaced_id, uint32_t offset_utf16) {
  if (!storage_) return false;
  auto& slot = storage_->Get(id);
  const auto ack = rust::catj_tracker_confirm(
      &storage_->tracker, id, generation, revision, rust::Bytes(slot.record.text),
      rust::Bytes(text), starts_new_run, replaced_id);
  if (ack == rust::Ack::kRejected) return false;
  slot.replacement = replaced_id != 0;
  if (ack == rust::Ack::kCheckRetype) {
    if (auto change = FindRetypedCorrection(Storage::View(storage_->previous),
                                            Storage::View(slot.parts), offset_utf16)) {
      slot.record.corrections.push_back(std::move(*change));
    }
  }
  return true;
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
  // An external edit breaks adjacency, but the previous segments may still
  // be the explicit replacement target for retyping in the same field.
  if (storage_->contiguous && !next.starts_new_run && !slot.replacement &&
      storage_->previous_document_revision == slot.document_revision) {
    slot.record.previous_word = storage_->PreviousWord();
  }
  storage_->previous = std::move(slot.parts);
  storage_->previous_document_revision = slot.document_revision;
  storage_->contiguous = true;
  return std::move(slot.record);
}

std::span<const CommittedSegment> CommitTracker::LastSegments() const {
  return storage_ ? Storage::View(storage_->previous)
                  : std::span<const CommittedSegment>();
}

std::string_view CommitTracker::LastWord(uint64_t generation,
                                         int32_t revision,
                                         uint32_t document_revision) const {
  if (!storage_ || !storage_->contiguous || storage_->tracker.len != 0 ||
      storage_->previous_document_revision != document_revision ||
      storage_->tracker.generation != generation ||
      storage_->tracker.revision != revision) {
    return {};
  }
  return storage_->PreviousWord();
}

void CommitTracker::BreakWordRun() {
  if (storage_) storage_->contiguous = false;
}

void CommitTracker::Reset() {
  if (storage_) {
    rust::catj_tracker_reset(&storage_->tracker);
    storage_->Clear();
  }
}

}  // namespace mozc::catj
