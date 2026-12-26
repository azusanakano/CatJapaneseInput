#include "catj_efficiency.h"

#include <cstddef>
#include <type_traits>

#include "catj_rust.h"

namespace mozc::catj {
namespace rust {

// The views borrow from a Mozc event for one call. See rust/src/efficiency.rs.
struct EventView {
  uint64_t epoch;
  int32_t revision;
  bool key, composing, selecting;
  Bytes suggestions[3], conversion, result;
};

static_assert(std::is_trivially_copyable_v<EfficiencySample>);
static_assert(sizeof(EfficiencySample) == 24 && offsetof(EfficiencySample, pair) == 22);
static_assert(offsetof(EventView, suggestions) == 16);

extern "C" {
Measurement* catj_measure_new();
void catj_measure_drop(Measurement*);
void catj_measure_reset(Measurement*);
void catj_measure_offer(Measurement*, uint64_t, Bytes, bool);
void catj_measure_observe(Measurement*, const EventView*, EfficiencySample*);
}

}  // namespace rust

EfficiencyTracker::EfficiencyTracker() : tracker_(rust::catj_measure_new()) {}
EfficiencyTracker::~EfficiencyTracker() { rust::catj_measure_drop(tracker_); }

void EfficiencyTracker::Reset() {
  if (tracker_) rust::catj_measure_reset(tracker_);
}

void EfficiencyTracker::Offer(uint64_t epoch, std::string_view word, bool pair) {
  if (tracker_) rust::catj_measure_offer(tracker_, epoch, rust::Bytes(word), pair);
}

EfficiencySample EfficiencyTracker::Observe(const EfficiencyEvent& event) {
  if (!tracker_) return {};
  const rust::EventView view{
      event.epoch, event.revision, event.key, event.composing, event.selecting,
      {event.suggestions[0], event.suggestions[1], event.suggestions[2]},
      event.conversion, event.result};
  EfficiencySample sample;
  rust::catj_measure_observe(tracker_, &view, &sample);
  return sample;
}

}  // namespace mozc::catj
