#ifndef MOZC_CATJ_CATJ_EFFICIENCY_H_
#define MOZC_CATJ_CATJ_EFFICIENCY_H_

#include <array>
#include <cstdint>
#include <string_view>

namespace mozc::catj {

// Only this numeric sample travels with a pending commit. An odd epoch
// identifies a single recording interval. Disabling or clearing revokes it.
struct EfficiencySample {
  uint64_t epoch = 0;
  uint32_t keys = 0;
  uint32_t characters = 0;
  bool converted = false;
  bool initial = false;
  bool offered = false;
  bool top1 = false;
  bool top3 = false;
  bool word = false;
  bool pair = false;
};

struct EfficiencyEvent {
  uint64_t epoch = 0;
  int32_t revision = 0;
  bool key = false;
  bool composing = false;
  bool selecting = false;
  std::array<std::string_view, 3> suggestions{};
  std::string_view conversion;
  std::string_view result;
};

namespace rust {
struct Measurement;
}

// The session owns one Rust tracker. Only plain numeric samples are copied
// into the queue of pending insertions.
class EfficiencyTracker {
 public:
  EfficiencyTracker();
  ~EfficiencyTracker();
  EfficiencyTracker(const EfficiencyTracker&) = delete;
  EfficiencyTracker& operator=(const EfficiencyTracker&) = delete;

  void Reset();
  void Offer(uint64_t epoch, std::string_view word, bool pair);
  EfficiencySample Observe(const EfficiencyEvent& event);

 private:
  rust::Measurement* const tracker_;
};

}  // namespace mozc::catj
#endif  // MOZC_CATJ_CATJ_EFFICIENCY_H_
