#ifndef MOZC_ENGINE_CATJ_RERANKER_H_
#define MOZC_ENGINE_CATJ_RERANKER_H_

#include <chrono>
#include <cstddef>
#include <optional>
#include <span>
#include <string>

#include "absl/functional/function_ref.h"
#include "catj/catj_context_model.h"
#include "catj/catj_correction_history.h"
#include "converter/candidate.h"
#include "converter/segments.h"

namespace mozc::engine {

inline constexpr size_t kMaxCatjCorrectionSegments = 32;

// Before list IDs are assigned, offer one verified completion. The
// existing predictor may already have generated it with richer metadata.
void ApplyWordPrediction(Segments& segments,
                         std::span<const catj::WordPrediction> predictions,
                         size_t limit);

// Identifies the displaced head immediately after an exact correction.
struct CatjAppliedCorrection {
  size_t segment_index = kMaxCatjCorrectionSegments;
  int original_slot = 0;
};

// These helpers operate on same-reading, regular conversion candidates.
bool IsCatjCorrectionCandidate(const Segment& segment,
                               const converter::Candidate& candidate);
catj::Correction CatjInitialChoice(const Segments& segments, size_t index,
                                   CatjAppliedCorrection applied = {});
bool TryRerankCatjCorrection(Segments& segments,
                             const catj::CorrectionHistory& history,
                             std::chrono::steady_clock::time_point deadline,
                             CatjAppliedCorrection* applied = nullptr);

struct CatjCompositionContext {
  std::string before;
  std::string after;
};

CatjCompositionContext GetCatjCompositionContext(const Segments& segments,
                                                 size_t focus);

// Reorders at most one newly generated segment, before assigning list IDs.
// Returns false without mutation if no eligible score beats both margins
// or the operation runs out of time.
bool TryRerankCatjCandidates(
    Segments& segments, catj::Mode mode,
    absl::FunctionRef<double(const catj::CandidateFeatures&, size_t)> score,
    std::chrono::steady_clock::time_point deadline,
    std::optional<size_t>* compared_segment = nullptr);

}  // namespace mozc::engine

#endif  // MOZC_ENGINE_CATJ_RERANKER_H_
