#ifndef MOZC_CATJ_CATJ_CONTEXT_H_
#define MOZC_CATJ_CATJ_CONTEXT_H_

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "catj_context_model.h"

namespace mozc::catj {

// Only metadata enters the permission check. The caller must wait for an
// affirmative result before normalizing or preparing the retained text.
struct HistoryRequest {
  std::size_t original_size;
  bool has_document;
  bool prediction;
  bool preview;
  bool single_segment;
  bool has_alternatives;
  bool use_history;
  bool context_enabled;
  bool learning_enabled;
};
extern "C" bool catj_use_history(const HistoryRequest*);
extern "C" std::int64_t catj_budget_micros(std::size_t original_size);
// The snapshot validates history once. If prepared is non-null, model must
// be the one that prepared it. A match returns the NFC surface for preview.
double ScoreHistoryCandidate(const InputHistorySnapshot& snapshot,
                             const ContextModel* model,
                             const PreparedInputHistory* prepared, Mode mode,
                             const CandidateFeatures& candidate,
                             std::string* match = nullptr);
enum class UnusedContext : std::uint8_t {
  kUnavailable, kModel, kTimeout, kNoText, kNoCandidates,
};
std::string FormatUnusedContext(UnusedContext reason);

struct ContextText {
  std::string_view utf16le;
  bool left_clipped = false;
  bool right_clipped = false;
};

class ExtractedContext {
 public:
  ContextLines lines() const &;
  ContextLines lines() const && = delete;
  CaretContextLines caret_lines() const &;
  CaretContextLines caret_lines() const && = delete;

 private:
  struct Line {
    LineState state = LineState::kUnavailable;
    std::string text;
    bool read_truncated = false;
    bool retention_truncated = false;
  };
  std::array<Line, kCaretLineCount> lines_;
  friend ExtractedContext ExtractCaretContext(
      std::optional<ContextText>, std::optional<ContextText>,
      std::span<const ContextText>, std::optional<ContextText>);
};

// Decode the TSF capture, keeping the current line and up to two prior lines.
ExtractedContext ExtractContext(std::string_view preceding_utf16le,
                                bool left_clipped);

ExtractedContext ExtractCaretContext(std::optional<ContextText> preceding,
                                     std::optional<ContextText> following,
                                     std::span<const ContextText> visible,
                                     std::optional<ContextText> committed = std::nullopt);

// Join a composition to the nearer end of a context line. On success, updates
// line metadata and returns the owned text for the caller to bind to line.text.
// Empty or invalid input leaves the line unchanged.
std::string JoinCompositionLine(ContextLine& line, std::string_view composition,
                                bool retain_suffix);

struct PreviewComposition {
  bool before = false;
  bool after = false;
  bool replaces_before = false;
};

// Format the same three line slots that were passed to the conversion model.
std::string FormatContextPreview(const ContextLines& lines);
std::string FormatCaretContextPreview(std::span<const ContextLine> lines,
                                      bool promoted, bool from_commits = false,
                                      PreviewComposition composition = {});
// Finalize the heading after correction history changes the ranking.
void MarkCorrectionInPreview(std::string& preview);
std::string FormatInputHistoryPreview(
    std::string_view scored_history,
    std::span<const std::string_view> matched_surfaces, bool promoted);

}  // namespace mozc::catj

#endif  // MOZC_CATJ_CATJ_CONTEXT_H_
