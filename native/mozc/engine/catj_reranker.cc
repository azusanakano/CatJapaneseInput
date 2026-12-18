#include "engine/catj_reranker.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "absl/functional/function_ref.h"
#include "catj/catj_context_model.h"
#include "catj/catj_rust.h"
#include "converter/attribute.h"
#include "converter/candidate.h"
#include "converter/segments.h"

namespace mozc::engine {
namespace {

using ::mozc::converter::Attribute;
using ::mozc::converter::Candidate;
using catj::rust::Bytes;
using catj::rust::CorrectionView;
using Clock = std::chrono::steady_clock;
using Scorer = absl::FunctionRef<double(const catj::CandidateFeatures&, size_t)>;

// Mirror rust/src/rerank.rs. The accessors expose borrowed fields on demand.
// No copies of the candidate lists or the correction history are needed.
struct SegmentView {
  Bytes key;
  int32_t count;
  bool fixed;
};
struct CandidateView {
  Bytes key, value;
  bool single, dictionary, immutable, command, spelling, typing, partial;
};
struct Source {
  const Segments* data;
  size_t count;
  SegmentView (*segment)(const Segments*, size_t) noexcept;
  CandidateView (*candidate)(const Segments*, size_t, int32_t) noexcept;
};
struct Budget {
  const Clock::time_point* deadline;
  bool (*expired)(const Clock::time_point*) noexcept;
};
struct Promotion {
  size_t segment;
  int32_t slots[8];
  uint8_t len;
  bool exact;
};
struct Scoring {
  const Segments& segments;
  Scorer score;
};

extern "C" {
bool catj_correction_candidate(Bytes, CandidateView);
void catj_initial_choice(const Source*, size_t, size_t, int32_t, void*,
                         void (*)(void*, CorrectionView) noexcept);
Promotion catj_rank_corrections(
    const Source*, Budget, size_t, const catj::Correction*, size_t,
    CorrectionView (*)(const catj::Correction*, size_t) noexcept);
void catj_composition(const Source*, size_t, void*,
                      void (*)(void*, Bytes, Bytes) noexcept);
Promotion catj_rank_candidates(
    const Source*, Budget, bool, const Scoring*,
    double (*)(const Scoring*, size_t, int32_t, int32_t) noexcept);
}

CandidateView View(const Candidate& c) {
  return {Bytes(c.key), Bytes(c.value), c.effective_converted_segment_count() == 1,
          (c.attributes & Attribute::USER_DICTIONARY) != 0,
          (c.attributes & Attribute::NO_MODIFICATION) != 0,
          (c.attributes & Attribute::COMMAND_CANDIDATE) != 0,
          (c.attributes & Attribute::SPELLING_CORRECTION) != 0,
          (c.attributes & Attribute::TYPING_CORRECTION) != 0,
          (c.attributes & Attribute::PARTIALLY_KEY_CONSUMED) != 0};
}

Source View(const Segments& segments) {
  return {
      &segments, segments.conversion_segments_size(),
      [](const Segments* input, size_t index) noexcept {
        const auto& segment = input->conversion_segment(index);
        return SegmentView{Bytes(segment.key()),
                           static_cast<int32_t>(segment.candidates_size()),
                           segment.segment_type() == Segment::FIXED_VALUE};
      },
      [](const Segments* input, size_t index, int32_t slot) noexcept {
        return View(input->conversion_segment(index).candidate(slot));
      }};
}

Budget CheckUntil(const Clock::time_point& deadline) {
  return {&deadline, [](const Clock::time_point* limit) noexcept {
            return Clock::now() >= *limit;
          }};
}

std::string_view HeadValue(const Segment* segment) {
  if (!segment || segment->candidates_size() == 0) return {};
  return segment->candidate(0).value;
}

double Score(const Scoring* input, size_t index, int32_t slot, int32_t base) noexcept {
  const auto& segments = input->segments;
  const auto& segment = segments.conversion_segment(index);
  const auto& candidate = segment.candidate(slot);
  const Segment* previous =
      index > 0 ? &segments.conversion_segment(index - 1) : nullptr;
  const Segment* next = index + 1 < segments.conversion_segments_size()
                            ? &segments.conversion_segment(index + 1)
                            : nullptr;
  return input->score(catj::CandidateFeatures{
      .segment_reading = segment.key(),
      .candidate_reading = candidate.key,
      .candidate_value = candidate.value,
      .previous_reading = previous ? previous->key() : "",
      .previous_value = HeadValue(previous),
      .next_reading = next ? next->key() : "",
      .next_value = HeadValue(next),
      .previous_fixed = previous && previous->segment_type() == Segment::FIXED_VALUE,
      .next_fixed = next && next->segment_type() == Segment::FIXED_VALUE,
      .candidate_index = static_cast<size_t>(slot),
      .candidate_cost = static_cast<double>(candidate.cost),
      .baseline_cost = static_cast<double>(segment.candidate(base).cost),
  }, index);
}

bool Apply(Segments& segments, const Promotion& result) {
  if (!result.len) return false;
  auto* segment = segments.mutable_conversion_segment(result.segment);
  for (int i = result.len - 1; i > 0; --i) {
    segment->swap_candidates(result.slots[i], result.slots[i - 1]);
  }
  return true;
}

}  // namespace

void ApplyWordPrediction(Segments& segments,
                         std::span<const catj::WordPrediction> predictions,
                         size_t limit) {
  if (predictions.empty() || !limit || segments.conversion_segments_size() != 1)
    return;
  Segment& s = *segments.mutable_conversion_segment(0);
  if (s.segment_type() == Segment::FIXED_VALUE || s.key().empty() ||
      s.candidates_size() > 64) return;
  const auto& word = predictions.front();
  if (!word.reading.starts_with(s.key()) || word.value.empty()) return;
  // Avoid replacing a good short suggestion with an unrelated completion.
  if (!word.pairs && word.reading != s.key() &&
      (s.key().size() < 6 || word.reading.size() > s.key().size() + 12)) return;
  const auto movable = [](const Candidate& c) {
    return !(c.attributes & (Attribute::USER_DICTIONARY | Attribute::NO_MODIFICATION |
             Attribute::COMMAND_CANDIDATE | Attribute::SPELLING_CORRECTION |
             Attribute::TYPING_CORRECTION | Attribute::PARTIALLY_KEY_CONSUMED)) &&
           c.effective_converted_segment_count() == 1;
  };
  const int n = static_cast<int>(s.candidates_size());
  if (n > 0 && !movable(s.candidate(0))) return;
  int existing = 0;
  while (existing < n && s.candidate(existing).value != word.value) ++existing;
  if (existing < n && (existing == 0 || !movable(s.candidate(existing)) ||
                       s.candidate(existing).key != word.reading)) return;
  // Prefer the native predictor when the only evidence is one ambiguous prefix.
  const bool weak = !word.pairs && word.hits == 1 && word.reading != s.key() &&
                    predictions.size() > 1 &&
                    predictions[1].reading.size() == word.reading.size();
  if (weak && existing < n) return;
  const int dst = weak && n > 0 ? 1 : 0;
  if (static_cast<size_t>(dst) >= limit) return;
  if (existing == n) {
    if (s.candidates_size() >= limit) {
      if (!movable(s.candidate(n - 1))) return;
      s.pop_back_candidate();
      --existing;
    }
    Candidate* c = s.add_candidate();
    c->key = c->content_key = word.reading;
    c->value = c->content_value = word.value;
    c->attributes = Attribute::USER_HISTORY_PREDICTION |
        (word.pairs ? Attribute::BIGRAM : Attribute::UNIGRAM);
  }
  // Do not shift pinned positions, even in the middle of a list.
  for (int i = existing - 1; i >= dst; --i) {
    if (movable(s.candidate(i))) {
      s.swap_candidates(i, existing);
      existing = i;
    }
  }
}

bool IsCatjCorrectionCandidate(const Segment& segment,
                               const Candidate& candidate) {
  return catj_correction_candidate(Bytes(segment.key()), View(candidate));
}

catj::Correction CatjInitialChoice(const Segments& segments, size_t index,
                                   CatjAppliedCorrection applied) {
  const auto source = View(segments);
  catj::Correction choice;
  catj_initial_choice(
      &source, index, applied.segment_index, applied.original_slot, &choice,
      [](void* output, CorrectionView value) noexcept {
        *static_cast<catj::Correction*>(output) = catj::rust::Copy(value);
      });
  return choice;
}

bool TryRerankCatjCorrection(Segments& segments,
                             const catj::CorrectionHistory& history,
                             Clock::time_point deadline,
                             CatjAppliedCorrection* applied) {
  if (applied) *applied = {};
  const auto entries = history.entries();
  if (entries.empty()) return false;
  const auto source = View(segments);
  const auto result = catj_rank_corrections(
      &source, CheckUntil(deadline), kMaxCatjCorrectionSegments, entries.data(),
      entries.size(), [](const catj::Correction* items, size_t index) noexcept {
        return catj::rust::View(items[index]);
      });
  if (!Apply(segments, result)) return false;
  if (applied && result.exact) *applied = {result.segment, result.slots[1]};
  return true;
}

CatjCompositionContext GetCatjCompositionContext(const Segments& segments,
                                                 size_t focus) {
  const auto source = View(segments);
  CatjCompositionContext result;
  catj_composition(&source, focus, &result,
                   [](void* output, Bytes before, Bytes after) noexcept {
                     *static_cast<CatjCompositionContext*>(output) =
                         {before.str(), after.str()};
                   });
  return result;
}

bool TryRerankCatjCandidates(
    Segments& segments, catj::Mode mode, Scorer score, Clock::time_point deadline,
    std::optional<size_t>* compared_segment) {
  if (compared_segment) compared_segment->reset();
  const auto source = View(segments);
  const Scoring scoring{segments, score};
  const auto result = catj_rank_candidates(
      &source, CheckUntil(deadline), mode == catj::Mode::kPrediction, &scoring, Score);
  if (compared_segment && result.segment < source.count) {
    *compared_segment = result.segment;
  }
  return Apply(segments, result);
}

}  // namespace mozc::engine
