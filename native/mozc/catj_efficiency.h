#ifndef MOZC_CATJ_CATJ_EFFICIENCY_H_
#define MOZC_CATJ_CATJ_EFFICIENCY_H_

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace mozc::catj {

// Only this numeric sample travels with a pending TSF commit. An odd epoch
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

class EfficiencyTracker {
 public:
  void Reset() {
    if (epoch_ || pending_.epoch) *this = {};
  }

  // The trie is only one source of suggestions. Test overlap with the
  // displayed list, without attributing the final ranking to that source.
  void Offer(uint64_t epoch, std::string_view word, bool pair) {
    if (epoch) pending_ = {epoch, std::string(word), pair};
  }

  EfficiencySample Observe(const EfficiencyEvent& event) {
    if (!event.epoch) {
      Reset();
      return {};
    }
    if (epoch_ != event.epoch || revision_ != event.revision) {
      ClearComposition();
      epoch_ = event.epoch;
      revision_ = event.revision;
    }
    // A letter that submits a conversion and starts the next preedit
    // belongs to the new text. A mouse submission adds no keystroke.
    const bool starts_next = event.key && event.composing && !event.result.empty();
    if (event.key && !starts_next) ++keys_;
    EfficiencySample sample;
    if (!event.result.empty()) {
      sample = Measure(event.result);
      ClearComposition();
      if (starts_next) keys_ = 1;
    }
    if (event.composing) {
      // Escape can return to reading without ending the composition.
      // Preserve effort, but never compare against a cancelled conversion.
      initial_.clear();
      for (size_t i = 0; i < suggestions_.size(); ++i) {
        suggestions_[i] = event.suggestions[i];
      }
      word_ = pending_.epoch == epoch_ ? std::move(pending_) : OfferInfo{};
    } else if (!event.conversion.empty()) {
      if (initial_.empty()) initial_ = event.conversion;
    } else if (!event.selecting && event.result.empty()) {
      ClearComposition();
    }
    pending_ = {};
    return sample;
  }

 private:
  struct OfferInfo {
    uint64_t epoch = 0;
    std::string value;
    bool pair = false;
  };

  EfficiencySample Measure(std::string_view result) const {
    EfficiencySample sample{.epoch = epoch_, .keys = keys_};
    // Mozc supplies valid UTF-8. Count code points, not bytes or UTF-16 units.
    for (unsigned char c : result) sample.characters += (c & 0xc0) != 0x80;
    sample.converted = !initial_.empty();
    sample.initial = initial_ == result;
    sample.offered = !suggestions_[0].empty();
    sample.top1 = suggestions_[0] == result;
    sample.top3 = sample.offered &&
                  std::find(suggestions_.begin(), suggestions_.end(), result) !=
                      suggestions_.end();
    sample.word = sample.top3 && word_.value == result;
    sample.pair = sample.word && word_.pair;
    return sample;
  }

  void ClearComposition() {
    keys_ = 0;
    initial_.clear();
    suggestions_ = {};
    word_ = {};
  }
  uint64_t epoch_ = 0;
  int32_t revision_ = 0;
  uint32_t keys_ = 0;
  std::string initial_;
  std::array<std::string, 3> suggestions_;
  OfferInfo word_, pending_;
};

}  // namespace mozc::catj
#endif  // MOZC_CATJ_CATJ_EFFICIENCY_H_
