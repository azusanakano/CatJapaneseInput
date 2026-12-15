#include "catj_context.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {

using mozc::catj::ExtractContext;
using mozc::catj::JoinCompositionLine;
using mozc::catj::LineState;

std::string Utf16Le(std::u16string_view text) {
  std::string result;
  for (const char16_t unit : text) {
    result.push_back(static_cast<char>(unit & 0xff));
    result.push_back(static_cast<char>(unit >> 8));
  }
  return result;
}

void Require(bool ok, const char* description) {
  if (!ok) {
    std::cerr << description << '\n';
    std::exit(1);
  }
}

}  // namespace

int main() {
  {
    const auto context = ExtractContext(Utf16Le(u"old\r\nbefore\u2028\u2029now"), false);
    const auto lines = context.lines();
    Require(lines[0].text == "before" && lines[1].state == LineState::kEmpty &&
                lines[2].text == "now", "CRLF and empty line slots");
  }
  {
    const auto context = ExtractContext(Utf16Le(u"\nnow"), true);
    const auto lines = context.lines();
    Require(lines[0].state == LineState::kUnavailable &&
                lines[1].state == LineState::kUnavailable &&
                lines[1].read_truncated && lines[2].text == "now", "clipped CRLF");
  }
  {
    std::u16string invalid = u"previous\n";
    invalid.push_back(0xd800);
    invalid += u"\ncurrent";
    const auto context = ExtractContext(Utf16Le(invalid), false);
    const auto lines = context.lines();
    Require(lines[0].text == "previous" && lines[1].state == LineState::kUnavailable &&
                lines[2].text == "current", "malformed UTF-16 invalidates only its line");
  }
  {
    const auto context = ExtractContext(Utf16Le(std::u16string(1100, u'x')), false);
    const auto lines = context.lines();
    Require(lines[1].state == LineState::kUnavailable && lines[1].read_truncated &&
                lines[2].text == std::string(128, 'x') && lines[2].read_truncated &&
                lines[2].retention_truncated, "UTF-16 read and code point retention limits");
  }
  {
    const std::u16string text = u"\U0001F468\u200D\U0001F469\u200D\U0001F467" +
                                std::u16string(127, u'x');
    const auto context = ExtractContext(Utf16Le(text), false);
    Require(context.lines()[2].text == std::string(127, 'x'), "keep emoji cluster intact");
  }
  {
    const auto context = ExtractContext(Utf16Le(u"\U0001F1EF\U0001F1F5\U0001F1E8x"), true);
    Require(context.lines()[2].text == "x", "clipped regional indicator parity");
  }
  {
    const auto context = ExtractContext(Utf16Le(u"\u304B\u3099"), false);
    Require(context.lines()[2].text == "\xE3\x81\x8C", "NFC converts a decomposed kana");
    const auto expanded = ExtractContext(Utf16Le(std::u16string(127, u'q') + u"\u0344"), false);
    Require(expanded.lines()[2].text == std::string(126, 'q') + "\xCC\x88\xCC\x81" &&
                expanded.lines()[2].retention_truncated, "retention binds again after NFC");
  }
  {
    const auto context = ExtractContext(
        Utf16Le(u"\U0001F468\u200D\U0001F469\u200D\U0001F467" + std::u16string(123, u'x')),
        false);
    auto line = context.lines()[2];
    const auto joined = JoinCompositionLine(line, "箸を", true);
    Require(joined == std::string(123, 'x') + "箸を" &&
                line.state == LineState::kText && line.retention_truncated,
            "left join retains nearby captured text at a grapheme boundary");
  }
  {
    mozc::catj::ContextLine line{
        LineState::kText, "次の文", true, false};
    const std::string composition(127, 'x');
    const auto joined = JoinCompositionLine(line, composition, false);
    Require(joined == composition + "次" && line.state == LineState::kText &&
                line.read_truncated && line.retention_truncated,
            "right join keeps the nearest captured text and prior read flag");
  }
  {
    mozc::catj::ContextLine line{
        LineState::kText, "\xE3\x81\x8B", false, false};
    Require(JoinCompositionLine(line, "\xE3\x82\x99", true) == "\xE3\x81\x8C" &&
                !line.retention_truncated,
            "composition joins and normalizes across the text boundary");
    Require(JoinCompositionLine(line, "", false).empty() &&
                JoinCompositionLine(line, "\xFF", true).empty() &&
                line.text == "\xE3\x81\x8B" && !line.retention_truncated,
            "missing or malformed composition leaves the acquired line intact");
  }
  {
    const auto context = ExtractContext("x", false);
    Require(context.lines()[2].state == LineState::kUnavailable, "odd wire byte count");
    const auto empty = ExtractContext("", false);
    Require(empty.lines()[2].state == LineState::kEmpty, "empty acquired document");
  }
  {
    const auto context = ExtractContext(Utf16Le(u"\n\u304b\u3099"), false);
    Require(mozc::catj::FormatContextPreview(context.lines()) ==
                "変換に使った文脈\r\n2行前　［未取得］\r\n1行前　［空行］\r\n現在行　が",
            "preview keeps line positions and shows the normalized model input");
  }
  {
    const auto context = ExtractContext(
        Utf16Le(std::u16string(127, u'x') + std::u16string(u"\0y", 2)), true);
    Require(mozc::catj::FormatContextPreview(context.lines()).ends_with(
                "現在行　［左端省略］" + std::string(126, 'x') + "␀y"),
            "preview marks truncation and does not hide text after an embedded NUL");
  }
  {
    using mozc::catj::ContextText;
    const auto history = Utf16Le(u"直前に確定した箸");
    const auto current = Utf16Le(u"川の橋");
    const auto following = Utf16Le(u"を渡る");
    const auto extract = [&](std::optional<ContextText> before) {
      return mozc::catj::ExtractCaretContext(before, ContextText{following}, {},
                                             ContextText{history});
    };
    const auto from_commits = extract(std::nullopt);
    Require(from_commits.lines()[2].text == "直前に確定した箸" &&
                from_commits.caret_lines()[3].text == "を渡る",
            "missing left side uses committed text alongside the captured right side");
    const auto preview = mozc::catj::FormatCaretContextPreview(
        from_commits.caret_lines(), true, true);
    Require(preview == "変換に使った文脈\r\n入力位置の前　［確定履歴］直前に確定した箸"
                       "\r\n入力位置の後　を渡る",
            "only the left side is labeled as confirmed history");
    auto composed = from_commits.caret_lines();
    composed[2].text = "入力中の前文";
    composed[3].text = "入力中の後文を渡る";
    const auto composed_preview = mozc::catj::FormatCaretContextPreview(
        composed, true, true, {.before = true, .after = true, .replaces_before = true});
    Require(composed_preview ==
                "変換に使った文脈\r\n入力位置の前　［入力中の文を含む］入力中の前文"
                "\r\n入力位置の後　［入力中の文を含む］入力中の後文を渡る",
            "the preview labels the parts of the scored line from the composition");
    const auto fresh = extract(ContextText{current});
    const auto empty = extract(ContextText{""});
    Require(fresh.lines()[2].text == "川の橋" &&
                empty.lines()[2].state == LineState::kEmpty,
            "live left text, including a confirmed field start, wins over history");
  }
  {
    using mozc::catj::ContextText;
    const auto after = Utf16Le(u"を渡る。\r\n次の行\n対象外");
    const auto message = Utf16Le(u"食卓に箸を並べてください。");
    const std::array nearby = {ContextText{message}};
    const auto context = mozc::catj::ExtractCaretContext(
        ContextText{""}, ContextText{after}, nearby);
    const auto lines = context.caret_lines();
    Require(lines[2].state == LineState::kEmpty && lines[3].text == "を渡る。" &&
                lines[4].text == "次の行" && lines[5].text == "食卓に箸を並べてください。" &&
                lines[6].state == LineState::kUnavailable,
            "the native snapshot keeps both sides and the nearby line independent");
    Require(mozc::catj::FormatCaretContextPreview(lines, false).find(
                "近くの表示文　食卓に箸を並べてください。") != std::string::npos,
            "the preview displays the actual text used by the model");
  }
  {
    const std::string history = "先頭😀\r\n二\r三\n四\u0085五\u2028六\u2029" +
                                std::string(300, 'a') + "末尾";
    const auto preview = mozc::catj::FormatInputHistoryPreview(
        history, {}, false);
    Require(preview ==
                "変換に使った文脈［順位変更なし］\r\n［入力履歴を使用］"
                "\r\n入力履歴　先頭😀↵二↵三↵四↵五↵六↵" +
                    std::string(300, 'a') + "末尾",
            "the preview includes every scored line and both ends of a long line");
  }
  {
    const std::string tail = std::string(366, 'x') + "［順位変更なし］";
    auto preview = mozc::catj::FormatInputHistoryPreview(
        std::string(32000, 'a') + "👩‍👩‍👧‍👦👩‍👩‍👧‍👦" + tail, {}, false);
    mozc::catj::MarkCorrectionInPreview(preview);
    Require(preview == "変換に使った文脈［訂正履歴を使用］\r\n［入力履歴を使用］"
                       "\r\n入力履歴　…👩‍👩‍👧‍👦" + tail,
            "a correction replaces only the heading and retains recent whole clusters");
    preview = "変換に使った文脈\r\n［文脈の使用なし］文章を取得できませんでした";
    mozc::catj::MarkCorrectionInPreview(preview);
    Require(preview == "変換に使った文脈［訂正履歴を使用］",
            "a correction alone must not claim no context was used");
    preview = mozc::catj::FormatInputHistoryPreview("最新", {}, true);
    mozc::catj::MarkCorrectionInPreview(preview);
    Require(preview.ends_with("入力履歴　最新") &&
                preview.starts_with("変換に使った文脈［訂正履歴を使用］"),
            "a correction after model promotion retains context details");
  }
  {
    const std::string long_match = std::string(31, 'x') + "👨‍👩‍👧";
    const std::array<std::string_view, 2> matches = {long_match, "改\n行"};
    const auto preview = mozc::catj::FormatInputHistoryPreview({}, matches, true);
    Require(preview ==
                "変換に使った文脈\r\n［入力履歴を使用］"
                "\r\n入力履歴と一致した候補　" + std::string(31, 'x') +
                    "…、改↵行",
            "exact-only matches are bounded, grapheme-safe and displayed inline");
  }
}
