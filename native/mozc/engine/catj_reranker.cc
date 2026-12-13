#include "engine/catj_reranker.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/functional/function_ref.h"
#include "catj/catj_context_model.h"
#include "converter/attribute.h"
#include "converter/candidate.h"
#include "converter/segments.h"

namespace mozc::engine {
namespace {

using ::mozc::converter::Attribute;
using ::mozc::converter::Candidate;

constexpr int kMaxSegments = 4;
constexpr int kSlots = 8;
constexpr uint32_t kProtected =
    Attribute::USER_DICTIONARY | Attribute::NO_MODIFICATION |
    Attribute::COMMAND_CANDIDATE | Attribute::SPELLING_CORRECTION |
    Attribute::TYPING_CORRECTION;
constexpr double kMinLead = 0.15;
constexpr double kMinGain = 0.15;

bool IsFixed(const Segment& segment) {
  return segment.segment_type() == Segment::FIXED_VALUE;
}

std::pair<std::string_view, std::string_view> NeighborReadings(
    const Segments& segments, size_t index) {
  const auto previous = index > 0
      ? std::string_view(segments.conversion_segment(index - 1).key())
      : std::string_view();
  const auto next = index + 1 < segments.conversion_segments_size()
      ? std::string_view(segments.conversion_segment(index + 1).key())
      : std::string_view();
  return {previous, next};
}

std::string_view HeadValue(const Segment* segment) {
  if (segment == nullptr || segment->candidates_size() == 0) return {};
  return segment->candidate(0).value;
}

std::string_view CompositionValue(const Segment& segment) {
  if (segment.candidates_size() > 0) {
    const Candidate& head = segment.candidate(0);
    if (!head.value.empty() && head.effective_converted_segment_count() == 1 &&
        (head.attributes & (Attribute::COMMAND_CANDIDATE |
                            Attribute::PARTIALLY_KEY_CONSUMED)) == 0) {
      return head.value;
    }
  }
  return segment.key();
}

std::string GetCompositionSide(const Segments& segments, size_t focus,
                               bool before) {
  constexpr size_t kMaxContextSegments = 8;
  constexpr size_t kMaxBytes = 4 * 128;
  const size_t available =
      before ? focus : segments.conversion_segments_size() - focus - 1;
  std::string text;
  for (size_t distance = 1; distance <= std::min(available, kMaxContextSegments);
       ++distance) {
    const auto piece = CompositionValue(segments.conversion_segment(
        before ? focus - distance : focus + distance));
    if (piece.empty() || piece.size() > kMaxBytes - text.size()) break;
    std::string extended = text;
    if (before) {
      extended.insert(0, piece);
    } else {
      extended.append(piece);
    }
    if (!catj::BoundedFeature(extended)) break;
    text = std::move(extended);
  }
  return catj::NormalizeNfc(text).value_or(std::string());
}

}  // namespace

bool IsCatjCorrectionCandidate(const Segment& segment,
                               const Candidate& candidate) {
  return (candidate.attributes &
          (kProtected | Attribute::PARTIALLY_KEY_CONSUMED)) == 0 &&
         candidate.effective_converted_segment_count() == 1 &&
         !segment.key().empty() && candidate.key == segment.key() &&
         segment.key().size() <= catj::CorrectionHistory::kMaxFieldBytes &&
         !candidate.value.empty() &&
         candidate.value.size() <= catj::CorrectionHistory::kMaxFieldBytes;
}

catj::Correction CatjInitialChoice(const Segments& segments, size_t index) {
  const Segment& segment = segments.conversion_segment(index);
  if (IsFixed(segment) || segment.candidates_size() == 0 ||
      !IsCatjCorrectionCandidate(segment, segment.candidate(0))) {
    return {};
  }
  const auto [previous, next] = NeighborReadings(segments, index);
  return {std::string(segment.key()), segment.candidate(0).value, {},
          std::string(previous), std::string(next)};
}

bool TryRerankCatjCorrection(Segments& segments,
                             const catj::CorrectionHistory& history,
                             std::chrono::steady_clock::time_point deadline) {
  const auto entries = history.entries();
  const auto timed_out = [deadline] {
    return std::chrono::steady_clock::now() >= deadline;
  };
  const size_t size =
      std::min(segments.conversion_segments_size(), kMaxCatjCorrectionSegments);
  for (size_t index = 0; index < size; ++index) {
    if (timed_out()) return false;
    const Segment& segment = segments.conversion_segment(index);
    if (IsFixed(segment) || segment.candidates_size() < 2 ||
        !IsCatjCorrectionCandidate(segment, segment.candidate(0))) {
      continue;
    }
    const auto [previous, next] = NeighborReadings(segments, index);
    const auto normalized_head = catj::NormalizeNfc(segment.candidate(0).value);
    if (!normalized_head) continue;
    const std::string_view head = *normalized_head;
    for (auto item = entries.rbegin(); item != entries.rend(); ++item) {
      if (timed_out()) return false;
      const bool affirms_head = item->accepted == head;
      if ((!affirms_head && item->rejected != head) ||
          !catj::MatchesCorrection(*item, segment.key(), previous, next)) {
        continue;
      }

      const std::string_view other =
          affirms_head ? item->rejected : item->accepted;
      bool found_other = false;
      for (int candidate_index = 1; candidate_index < segment.candidates_size();
           ++candidate_index) {
        if (timed_out()) return false;
        const Candidate& candidate = segment.candidate(candidate_index);
        if (!IsCatjCorrectionCandidate(segment, candidate)) continue;
        if (candidate.value != other) {
          const auto normalized = catj::NormalizeNfc(candidate.value);
          if (!normalized || *normalized != other) continue;
        }
        found_other = true;
        if (affirms_head) break;
        segments.mutable_conversion_segment(index)->swap_candidates(
            0, candidate_index);
        return true;
      }
      // A correction affirming the head also supersedes conflicting older ones.
      if (found_other) break;
    }
  }
  return false;
}

CatjCompositionContext GetCatjCompositionContext(const Segments& segments,
                                                 size_t focus) {
  if (focus >= segments.conversion_segments_size()) return {};
  return {GetCompositionSide(segments, focus, true),
          GetCompositionSide(segments, focus, false)};
}

bool TryRerankCatjCandidates(
    Segments& segments, catj::Mode mode,
    absl::FunctionRef<double(const catj::CandidateFeatures&, size_t)> score,
    std::chrono::steady_clock::time_point deadline,
    std::optional<size_t>* compared_segment) {
  if (compared_segment) compared_segment->reset();
  const auto expired = [deadline] {
    return std::chrono::steady_clock::now() >= deadline;
  };
  const size_t size = segments.conversion_segments_size();
  const bool prediction = mode == catj::Mode::kPrediction;
  if (prediction && size != 1) return false;
  int considered_segments = 0;
  for (size_t index = 0; index < size; ++index) {
    if (expired() || considered_segments == kMaxSegments) return false;
    Segment& segment = *segments.mutable_conversion_segment(index);
    if (IsFixed(segment)) continue;

    std::array<int, kSlots> indices;
    int normal_slots = 0;
    for (int candidate_index = 0, end = static_cast<int>(segment.candidates_size());
         candidate_index < end && normal_slots < kSlots; ++candidate_index) {
      if (expired()) return false;
      const Candidate& candidate = segment.candidate(candidate_index);
      if ((candidate.attributes & kProtected) == 0) {
        indices[normal_slots++] = candidate_index;
      }
    }
    if (normal_slots < 2) continue;
    ++considered_segments;
    const auto reading = catj::BoundedFeature(segment.key());
    if (!reading) continue;

    const Segment* previous =
        index > 0 ? &segments.conversion_segment(index - 1) : nullptr;
    const Segment* next =
        index + 1 < size ? &segments.conversion_segment(index + 1) : nullptr;
    const Candidate& base = segment.candidate(indices[0]);
    std::array<int, kSlots> scored_indices;
    std::array<double, kSlots> scores;
    int count = 0;
    for (int slot = 0; slot < normal_slots; ++slot) {
      if (expired()) return false;
      const int candidate_index = indices[slot];
      const Candidate& candidate = segment.candidate(candidate_index);
      const auto candidate_reading = catj::BoundedFeature(candidate.key);
      if (candidate.effective_converted_segment_count() != 1 ||
          (candidate.attributes & Attribute::PARTIALLY_KEY_CONSUMED) != 0 ||
          !candidate_reading ||
          (prediction && !candidate_reading->starts_with(*reading)) ||
          !catj::BoundedFeature(candidate.value)) {
        if (slot == 0) break;
        continue;
      }
      const double value = score(catj::CandidateFeatures{
          .segment_reading = segment.key(),
          .candidate_reading = candidate.key,
          .candidate_value = candidate.value,
          .previous_reading = previous == nullptr ? "" : previous->key(),
          .previous_value = HeadValue(previous),
          .next_reading = next == nullptr ? "" : next->key(),
          .next_value = HeadValue(next),
          .previous_fixed = previous != nullptr && IsFixed(*previous),
          .next_fixed = next != nullptr && IsFixed(*next),
          .candidate_index = static_cast<size_t>(candidate_index),
          .candidate_cost = static_cast<double>(candidate.cost),
          .baseline_cost = static_cast<double>(base.cost),
      }, index);
      if (!std::isfinite(value)) {
        count = 0;
        break;
      }
      scored_indices[count] = candidate_index;
      scores[count++] = value;
    }
    if (expired()) return false;
    if (count < 2) continue;
    if (compared_segment) *compared_segment = index;

    const int best = static_cast<int>(
        std::max_element(scores.begin(), scores.begin() + count) - scores.begin());
    if (best == 0) continue;
    double second = -std::numeric_limits<double>::infinity();
    for (int slot = 0; slot < count; ++slot) {
      if (slot != best) second = std::max(second, scores[slot]);
    }
    if (scores[best] - second <= kMinLead || scores[best] - scores[0] <= kMinGain) {
      continue;
    }
    if (expired()) return false;
    for (int slot = best; slot > 0; --slot) {
      segment.swap_candidates(scored_indices[slot], scored_indices[slot - 1]);
    }
    return true;
  }
  return false;
}

}  // namespace mozc::engine
