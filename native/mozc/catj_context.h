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

// Format the same three line slots that were passed to the conversion model.
std::string FormatContextPreview(const ContextLines& lines);
std::string FormatCaretContextPreview(std::span<const ContextLine> lines,
                                      bool promoted, bool from_commits = false);

}  // namespace mozc::catj

#endif  // MOZC_CATJ_CATJ_CONTEXT_H_
