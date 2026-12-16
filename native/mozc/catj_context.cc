#include "catj_context.h"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <vector>

#include "catj_rust.h"

namespace mozc::catj {
namespace {

// Borrow the caller's wire strings only for this call. The Rust side returns
// seven borrowed line views, copied into ExtractedContext before it returns.
using rust::Bytes;
struct Source {
  Bytes bytes;
  bool left, right, present;
};
struct LineView {
  Bytes text;
  bool has_text, empty, read_truncated, retention_truncated;
};
struct Preview {
  bool caret, promoted, from_commits, before, after, replaces_before;
};
using Emit = void (*)(void*, Bytes) noexcept;

static_assert(kBeforeLineCount == 3 && kAfterLineCount == 2 &&
              kVisibleLineCount == 2 && kCaretLineCount == 7);

extern "C" {
double catj_recurrence(double score, bool prepared, bool matched);
void catj_unused_preview(UnusedContext, void*, Emit);
void catj_extract_context(const Source*, void*,
                          void (*)(void*, const LineView*) noexcept);
bool catj_join_context(Bytes, Bytes, bool, void*, Emit);
void catj_context_preview(const LineView*, std::size_t, Preview, void*, Emit);
void catj_correct_preview(Bytes, void*, Emit);
void catj_history_preview(Bytes, const Bytes*, std::size_t, bool, void*, Emit);
}

Source View(std::optional<ContextText> text) {
  if (!text) return {};
  return {text->utf16le, text->left_clipped, text->right_clipped, true};
}

void CopyText(void* output, Bytes bytes) noexcept {
  static_cast<std::string*>(output)->assign(bytes.view());
}

std::string Format(std::span<const ContextLine> lines, Preview options) {
  std::array<LineView, kCaretLineCount> views;
  const auto count = std::min(lines.size(), views.size());
  for (std::size_t i = 0; i < count; ++i) {
    const auto& line = lines[i];
    views[i] = {line.text, line.state == LineState::kText,
                line.state == LineState::kEmpty, line.read_truncated,
                line.retention_truncated};
  }
  std::string text;
  catj_context_preview(views.data(), count, options, &text, CopyText);
  return text;
}

}  // namespace

ContextLines ExtractedContext::lines() const & {
  const auto all = caret_lines();
  return {all[0], all[1], all[2]};
}

CaretContextLines ExtractedContext::caret_lines() const & {
  CaretContextLines views;
  for (std::size_t i = 0; i < views.size(); ++i) {
    const Line& line = lines_[i];
    views[i] = {line.state, line.text, line.read_truncated,
                line.retention_truncated};
  }
  return views;
}

ExtractedContext ExtractContext(std::string_view bytes, bool left_clipped) {
  return ExtractCaretContext(ContextText{bytes, left_clipped}, std::nullopt, {});
}

ExtractedContext ExtractCaretContext(std::optional<ContextText> preceding,
                                     std::optional<ContextText> following,
                                     std::span<const ContextText> visible,
                                     std::optional<ContextText> committed) {
  const std::array<Source, 3 + kVisibleLineCount> sources = {
      View(preceding), View(following), View(committed),
      visible.empty() ? Source{} : View(visible[0]),
      visible.size() < 2 ? Source{} : View(visible[1])};
  ExtractedContext result;
  catj_extract_context(
      sources.data(), &result, [](void* output, const LineView* lines) noexcept {
        auto& dest = static_cast<ExtractedContext*>(output)->lines_;
        for (std::size_t i = 0; i < dest.size(); ++i) {
          const auto& line = lines[i];
          const auto state = line.has_text ? LineState::kText :
                             line.empty ? LineState::kEmpty : LineState::kUnavailable;
          dest[i] = {state, line.text.str(), line.read_truncated,
                     line.retention_truncated};
        }
      });
  return result;
}

std::string JoinCompositionLine(ContextLine& line, std::string_view composition,
                                bool retain_suffix) {
  std::string text;
  const bool truncated = catj_join_context(line.text, composition, retain_suffix,
                                            &text, CopyText);
  if (!text.empty()) {
    line.state = LineState::kText;
    line.retention_truncated |= truncated;
  }
  return text;
}

double ScoreHistoryCandidate(const InputHistorySnapshot& snapshot,
                             const ContextModel* model,
                             const PreparedInputHistory* prepared, Mode mode,
                             const CandidateFeatures& candidate,
                             std::string* match) {
  if (match) match->clear();
  const auto history = snapshot.normalized();
  auto surface = NormalizeNfc(candidate.candidate_value);
  if (history.empty() || !surface || (prepared && !model)) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  const double score = prepared
      ? model->ScoreInputHistory(mode, candidate, *prepared, *surface) : 0.0;
  // Both strings are validated NFC. Length-aware byte search includes NULs.
  const bool found = prepared ? prepared->Contains(*surface)
                              : history.find(*surface) != std::string_view::npos;
  if (found && match) *match = std::move(*surface);
  return catj_recurrence(score, prepared != nullptr, found);
}

std::string FormatUnusedContext(UnusedContext reason) {
  std::string preview;
  catj_unused_preview(reason, &preview, [](void* out, Bytes part) noexcept {
    static_cast<std::string*>(out)->append(part.view());
  });
  return preview;
}

std::string FormatContextPreview(const ContextLines& lines) {
  return Format(lines, {});
}

std::string FormatCaretContextPreview(std::span<const ContextLine> lines,
                                      bool promoted, bool from_commits,
                                      PreviewComposition composition) {
  return Format(lines, {true, promoted, from_commits, composition.before,
                        composition.after, composition.replaces_before});
}

void MarkCorrectionInPreview(std::string& preview) {
  std::string result;
  catj_correct_preview(Bytes(preview), &result, CopyText);
  preview.swap(result);
}

std::string FormatInputHistoryPreview(
    std::string_view scored_history,
    std::span<const std::string_view> matched_surfaces, bool promoted) {
  std::vector<Bytes> matches;
  if (scored_history.empty()) {
    matches.assign(matched_surfaces.begin(), matched_surfaces.end());
  }
  std::string text;
  catj_history_preview(scored_history, matches.data(), matches.size(), promoted,
                       &text, CopyText);
  return text;
}

}  // namespace mozc::catj
