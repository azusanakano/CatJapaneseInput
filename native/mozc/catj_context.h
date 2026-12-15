#ifndef MOZC_CATJ_CATJ_CONTEXT_H_
#define MOZC_CATJ_CATJ_CONTEXT_H_

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "catj_context_model.h"

namespace mozc::catj {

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
  static Line PrepareLine(std::u16string_view text, bool left_clipped,
                          bool right_clipped, bool retain_suffix);

  friend ExtractedContext ExtractContext(std::string_view, bool);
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
