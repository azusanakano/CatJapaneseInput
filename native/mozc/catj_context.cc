#include "catj_context.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "utf8proc.h"

namespace mozc::catj {
namespace {

constexpr std::size_t kReadUnits = 1024;
constexpr std::size_t kRetainPoints = 128;
using Points = std::vector<utf8proc_int32_t>;

char16_t UnitAt(std::string_view bytes, std::size_t index) {
  return static_cast<unsigned char>(bytes[index]) |
         (static_cast<unsigned char>(bytes[index + 1]) << 8);
}

bool IsHighSurrogate(char16_t unit) { return unit >= 0xd800 && unit <= 0xdbff; }
bool IsLowSurrogate(char16_t unit) { return unit >= 0xdc00 && unit <= 0xdfff; }

std::optional<Points> DecodeUtf16(std::u16string_view text) {
  Points result;
  result.reserve(text.size());
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char16_t high = text[i];
    if (IsHighSurrogate(high)) {
      if (++i == text.size() || !IsLowSurrogate(text[i])) return std::nullopt;
      result.push_back(0x10000 + ((high - 0xd800) << 10) + (text[i] - 0xdc00));
    } else if (IsLowSurrogate(high)) {
      return std::nullopt;
    } else {
      result.push_back(high);
    }
  }
  return result;
}

std::optional<Points> DecodeUtf8(std::string_view text) {
  Points result;
  for (std::size_t i = 0; i < text.size();) {
    utf8proc_int32_t value;
    const auto length = utf8proc_iterate(
        reinterpret_cast<const utf8proc_uint8_t*>(text.data() + i),
        static_cast<utf8proc_ssize_t>(text.size() - i), &value);
    if (length <= 0) return std::nullopt;
    result.push_back(value);
    i += length;
  }
  return result;
}

std::string EncodeUtf8(std::span<const utf8proc_int32_t> points) {
  std::string result;
  for (const auto point : points) {
    utf8proc_uint8_t buffer[4];
    const auto count = utf8proc_encode_char(point, buffer);
    result.append(reinterpret_cast<const char*>(buffer), count);
  }
  return result;
}

std::vector<std::size_t> ClusterStarts(std::span<const utf8proc_int32_t> text) {
  std::vector<std::size_t> result{0};
  utf8proc_int32_t state = 0;
  for (std::size_t i = 1; i < text.size(); ++i) {
    if (utf8proc_grapheme_break_stateful(text[i - 1], text[i], &state)) {
      result.push_back(i);
    }
  }
  return result;
}

std::size_t ConfirmedStart(const Points& line) {
  auto possible = ClusterStarts(line);
  possible.erase(possible.begin());
  // These prefixes model the lookbehind state for GB9c, GB11 and GB12/13.
  constexpr std::array<utf8proc_int32_t, 2> kIndic = {0x915, 0x94d};
  constexpr std::array<utf8proc_int32_t, 1> kPictograph = {0x1f600};
  constexpr std::array<utf8proc_int32_t, 1> kRegional = {0x1f1e6};
  for (const auto prefix : std::array<std::span<const utf8proc_int32_t>, 3>{
           kIndic, kPictograph, kRegional}) {
    if (possible.empty()) break;
    Points prefixed(prefix.begin(), prefix.end());
    prefixed.insert(prefixed.end(), line.begin(), line.end());
    const auto known = ClusterStarts(prefixed);
    std::erase_if(possible, [&](std::size_t index) {
      return !std::binary_search(known.begin(), known.end(), index + prefix.size());
    });
  }
  return possible.empty() ? line.size() : possible.front();
}

std::span<const utf8proc_int32_t> RetainSuffix(
    std::span<const utf8proc_int32_t> line, std::size_t limit) {
  if (line.size() <= limit) return line;
  const auto boundaries = ClusterStarts(line);
  const auto start = std::lower_bound(boundaries.begin(), boundaries.end(),
                                      line.size() - limit);
  return start == boundaries.end() ? line.last(0) : line.subspan(*start);
}

std::span<const utf8proc_int32_t> RetainPrefix(
    std::span<const utf8proc_int32_t> line, std::size_t limit) {
  if (line.size() <= limit) return line;
  const auto boundaries = ClusterStarts(line);
  return line.first(*std::prev(
      std::upper_bound(boundaries.begin(), boundaries.end(), limit)));
}

struct RetainedLine {
  std::string text;
  bool truncated;
};

std::optional<RetainedLine> NormalizeRetainedLine(
    std::span<const utf8proc_int32_t> complete, bool retain_suffix) {
  const auto retain = retain_suffix ? RetainSuffix : RetainPrefix;
  const auto retained = retain(complete, kRetainPoints);
  const auto normalized = NormalizeNfc(EncodeUtf8(retained));
  if (!normalized) return std::nullopt;
  const auto normalized_points = DecodeUtf8(*normalized);
  if (!normalized_points) return std::nullopt;
  const auto kept = retain(*normalized_points, kRetainPoints);
  return RetainedLine{EncodeUtf8(kept), retained.size() < complete.size() ||
                                        kept.size() < normalized_points->size()};
}

std::u16string ReadUnits(std::string_view bytes) {
  std::u16string result;
  result.reserve(bytes.size() / 2);
  for (std::size_t i = 0; i < bytes.size(); i += 2) {
    result.push_back(UnitAt(bytes, i));
  }
  return result;
}

void AppendPreviewLine(std::string& preview, const ContextLine& line) {
  switch (line.state) {
    case LineState::kUnavailable:
      preview.append("［未取得］");
      break;
    case LineState::kEmpty:
      preview.append("［空行］");
      break;
    case LineState::kText:
      for (const char byte : line.text) {
        if (byte == '\0') {
          preview.append("␀");
        } else {
          preview.push_back(byte);
        }
      }
      break;
  }
}

void AppendHistoryText(std::string& preview, std::string_view text,
                       std::size_t limit, bool suffix = false) {
  const auto points = DecodeUtf8(text);
  if (!points) return;
  const auto retained = suffix ? RetainSuffix(*points, limit)
                               : RetainPrefix(*points, limit);
  if (suffix && retained.size() < points->size()) preview.append("…");
  bool previous_cr = false;
  for (const auto point : retained) {
    if (point == '\n' && previous_cr) {
      previous_cr = false;
      continue;
    }
    previous_cr = point == '\r';
    if (point == '\r' || point == '\n' || point == 0x85 ||
        point == 0x2028 || point == 0x2029) {
      preview.append("↵");
    } else if (point == 0) {
      preview.append("␀");
    } else {
      utf8proc_uint8_t buffer[4];
      const auto width = utf8proc_encode_char(point, buffer);
      preview.append(reinterpret_cast<const char*>(buffer), width);
    }
  }
  if (!suffix && retained.size() < points->size()) preview.append("…");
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

ExtractedContext::Line ExtractedContext::PrepareLine(
    std::u16string_view line, bool left_clipped, bool right_clipped,
    bool retain_suffix) {
  Line result;
  result.read_truncated = left_clipped || right_clipped;
  const auto points = DecodeUtf16(line);
  if (!points) return result;
  std::span<const utf8proc_int32_t> complete(*points);
  if (left_clipped) complete = complete.subspan(ConfirmedStart(*points));
  if (right_clipped && !complete.empty()) {
    // The following unread code point could continue the last grapheme.
    complete = complete.first(ClusterStarts(complete).back());
  }
  if (result.read_truncated && complete.empty()) return result;
  auto retained = NormalizeRetainedLine(complete, retain_suffix);
  if (!retained) return result;
  result.retention_truncated = retained->truncated;
  if (!retained->text.empty()) {
    result.text = std::move(retained->text);
    result.state = LineState::kText;
  } else if (!result.retention_truncated) {
    result.state = LineState::kEmpty;
  }
  return result;
}

ExtractedContext ExtractContext(std::string_view bytes, bool left_clipped) {
  ExtractedContext result;
  if (bytes.size() % 2 != 0) return result;
  std::size_t start = bytes.size() > 2 * kReadUnits ? bytes.size() - 2 * kReadUnits : 0;
  left_clipped |= start > 0;
  if (left_clipped && start < bytes.size() && IsLowSurrogate(UnitAt(bytes, start)) &&
      (start == 0 || IsHighSurrogate(UnitAt(bytes, start - 2)))) {
    start += 2;
  }

  const auto acquired = ReadUnits(bytes.substr(start));
  std::u16string_view remaining(acquired);
  auto left = std::span(result.lines_).first<kBeforeLineCount>();
  for (auto& slot : left) slot.read_truncated = left_clipped;
  for (auto it = left.rbegin(); it != left.rend(); ++it) {
    const auto newline = remaining.find_last_of(u"\r\n\u2028\u2029");
    const bool leftmost = newline == std::u16string_view::npos;
    const auto line = leftmost ? remaining : remaining.substr(newline + 1);
    *it = ExtractedContext::PrepareLine(line, leftmost && left_clipped, false,
                                        true);
    if (leftmost) break;
    const bool crlf = remaining[newline] == u'\n' && newline > 0 && remaining[newline - 1] == u'\r';
    remaining = remaining.substr(0, newline - static_cast<std::size_t>(crlf));
  }
  return result;
}

ExtractedContext ExtractCaretContext(std::optional<ContextText> preceding,
                                     std::optional<ContextText> following,
                                     std::span<const ContextText> visible,
                                     std::optional<ContextText> committed) {
  ExtractedContext result;
  if (!preceding) preceding = committed;
  if (preceding) {
    result = ExtractContext(preceding->utf16le, preceding->left_clipped);
  }
  if (following && following->utf16le.size() % 2 == 0) {
    constexpr std::size_t kMaxBytes = 512 * 2;
    const bool clipped = following->right_clipped ||
                         following->utf16le.size() > kMaxBytes;
    const auto acquired = ReadUnits(following->utf16le.substr(0, kMaxBytes));
    std::u16string_view remaining(acquired);
    if (clipped && !remaining.empty() &&
        (IsHighSurrogate(remaining.back()) || remaining.back() == u'\r')) {
      remaining.remove_suffix(1);
    }
    for (std::size_t i = 0; i < kAfterLineCount; ++i) {
      const auto newline = remaining.find_first_of(u"\r\n\u2028\u2029");
      const bool last = newline == std::u16string_view::npos;
      result.lines_[kBeforeLineCount + i] = ExtractedContext::PrepareLine(
          remaining.substr(0, newline), false, clipped && last, false);
      if (last) break;
      remaining.remove_prefix(newline + (remaining.substr(newline, 2) == u"\r\n" ? 2 : 1));
    }
  }
  for (std::size_t i = 0; i < std::min(visible.size(), kVisibleLineCount); ++i) {
    const auto& source = visible[i];
    if (source.utf16le.size() % 2 != 0) continue;
    constexpr std::size_t kMaxBytes = 256 * 2;
    const bool right_clipped = source.right_clipped ||
                               source.utf16le.size() > kMaxBytes;
    const auto acquired = ReadUnits(source.utf16le.substr(0, kMaxBytes));
    std::u16string_view line(acquired);
    if (line.find_first_of(u"\r\n\u2028\u2029") != line.npos) continue;
    if (source.left_clipped && !line.empty() && IsLowSurrogate(line.front())) {
      line.remove_prefix(1);
    }
    if (right_clipped && !line.empty() && IsHighSurrogate(line.back())) {
      line.remove_suffix(1);
    }
    result.lines_[kBeforeLineCount + kAfterLineCount + i] =
        ExtractedContext::PrepareLine(line, source.left_clipped, right_clipped,
                                      false);
  }
  return result;
}

std::string JoinCompositionLine(ContextLine& line, std::string_view composition,
                                bool retain_suffix) {
  if (composition.empty()) return {};
  std::string combined;
  combined.reserve(line.text.size() + composition.size());
  if (retain_suffix) {
    combined.append(line.text).append(composition);
  } else {
    combined.append(composition).append(line.text);
  }
  const auto points = DecodeUtf8(combined);
  if (!points) return {};
  auto retained = NormalizeRetainedLine(*points, retain_suffix);
  if (!retained || retained->text.empty()) return {};
  line.state = LineState::kText;
  line.retention_truncated |= retained->truncated;
  return std::move(retained->text);
}

std::string FormatContextPreview(const ContextLines& lines) {
  constexpr std::array<std::string_view, 3> labels = {"2行前", "1行前", "現在行"};
  std::string preview = "変換に使った文脈";
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const ContextLine& line = lines[i];
    preview.append("\r\n").append(labels[i]).append("　");
    if (line.read_truncated || line.retention_truncated) {
      preview.append("［左端省略］");
    }
    AppendPreviewLine(preview, line);
  }
  return preview;
}

std::string FormatCaretContextPreview(std::span<const ContextLine> lines,
                                      bool promoted, bool from_commits,
                                      PreviewComposition composition) {
  constexpr std::array<std::string_view, kCaretLineCount> labels = {
      "入力位置の前（2行前）", "入力位置の前（1行前）", "入力位置の前",
      "入力位置の後", "入力位置の後（次の行）", "近くの表示文", "近くの表示文"};
  std::string preview = "変換に使った文脈";
  if (!promoted) preview.append("［順位変更なし］");
  for (std::size_t i = 0; i < std::min(lines.size(), labels.size()); ++i) {
    const auto& line = lines[i];
    if (line.state == LineState::kUnavailable && !line.read_truncated) continue;
    preview.append("\r\n").append(labels[i]).append("　");
    const bool nearest_before = i == kBeforeLineCount - 1;
    if (from_commits && i < kBeforeLineCount && line.state == LineState::kText &&
        !(nearest_before && composition.replaces_before)) {
      preview.append("［確定履歴］");
    }
    if ((nearest_before && composition.before) ||
        (i == kBeforeLineCount && composition.after)) {
      preview.append("［入力中の文を含む］");
    }
    if (line.read_truncated || line.retention_truncated) preview.append("［一部省略］");
    AppendPreviewLine(preview, line);
  }
  return preview;
}

void MarkCorrectionInPreview(std::string& preview) {
  // Only replace the generated first line, never matching text in the field.
  constexpr std::string_view heading = "変換に使った文脈";
  constexpr std::string_view corrected = "変換に使った文脈［訂正履歴を使用］";
  if (!preview.starts_with(heading) ||
      preview.starts_with("変換に使った文脈\r\n［文脈の使用なし］")) {
    preview.assign(corrected);
    return;
  }
  preview.replace(0, preview.find("\r\n"), corrected);
}

std::string FormatInputHistoryPreview(
    std::string_view scored_history,
    std::span<const std::string_view> matched_surfaces, bool promoted) {
  std::string preview = FormatCaretContextPreview({}, promoted);
  preview.append("\r\n［入力履歴を使用］");
  if (!scored_history.empty()) {
    preview.append("\r\n入力履歴　");
    AppendHistoryText(preview, scored_history, 384, /*suffix=*/true);
    return preview;
  }

  constexpr std::size_t kMaxMatches = 8;
  std::size_t shown = 0;
  for (std::size_t i = 0; i < matched_surfaces.size(); ++i) {
    const auto surface = matched_surfaces[i];
    const auto earlier_matches = matched_surfaces.first(i);
    if (surface.empty() ||
        std::find(earlier_matches.begin(), earlier_matches.end(), surface) !=
            earlier_matches.end()) {
      continue;
    }
    if (shown == kMaxMatches) {
      preview.append("、…");
      break;
    }
    preview.append(shown++ == 0 ? "\r\n入力履歴と一致した候補　" : "、");
    AppendHistoryText(preview, surface, 32);
  }
  return preview;
}

}  // namespace mozc::catj
