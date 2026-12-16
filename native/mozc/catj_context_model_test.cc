#include "catj_context.h"
#include "catj_context_model.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {

using mozc::catj::BoundedFeature;
using mozc::catj::CandidateFeatures;
using mozc::catj::ContextModel;
using mozc::catj::ContextText;
using mozc::catj::ExtractCaretContext;
using mozc::catj::InputHistorySnapshot;
using mozc::catj::Mode;
using mozc::catj::NormalizeNfc;
using mozc::catj::NormalizeReading;
using mozc::catj::ScoreHistoryCandidate;

void Check(bool condition, std::string_view description) {
  if (condition) return;
  std::cerr << description << '\n';
  std::exit(EXIT_FAILURE);
}

std::string Utf16Le(std::u16string_view text) {
  std::string bytes;
  for (const char16_t unit : text) {
    bytes.push_back(static_cast<char>(unit & 0xff));
    bytes.push_back(static_cast<char>(unit >> 8));
  }
  return bytes;
}

void CheckInputHistory(const ContextModel& model) {
  using mozc::catj::NormalizeInputHistory;
  Check(NormalizeInputHistory("か\u3099") == "が", "ordinary dakuten failed");
  Check(!NormalizeInputHistory("\xFF"), "invalid history accepted");
  // Several independent NFC spans, including backwards composition with
  // combining class zero, algorithmic Hangul and a singleton decomposition.
  const std::string gap(64, 'x');
  const std::string spans = "\u0301" + gap + "e\u0301" + gap + "か\u3099" +
                            gap + "\u09C7\u09BE" + gap + "\u1100\u1161\u11A8" +
                            gap + "\uAC00\u11A8" + gap + "\u212B\u0327" +
                            std::string("\0", 1) + gap + "A\u030A";
  Check(NormalizeInputHistory(spans) == NormalizeNfc(spans),
        "normalizing separate spans changed the history");
  Check(!NormalizeInputHistory(spans + "\xE0\x80"),
        "invalid UTF-8 after a normalized span accepted");
  std::string run;
  for (int i = 0; i < 32; ++i) run.append("\u0315\u0300");
  Check(NormalizeInputHistory(run + "字" + run) == NormalizeNfc(run + "字" + run),
        "normal marks must still be ordered by NFC");
  Check(!NormalizeInputHistory(run + "\u0300"), "excess marks accepted");
  Check(!NormalizeInputHistory(run + "\uFE0F"),
        "a mark with combining class zero bypassed the limit");
  std::string stress;
  for (int i = 0; i < 256; ++i) stress += run;
  Check(!NormalizeInputHistory(stress), "32 KiB of marks accepted");
  using mozc::catj::ContextLines;
  using mozc::catj::LineState;
  Check(!model.PrepareInputHistory("\r\n\u2028\u2029"),
        "empty lines supplied model text");
  // Check malformed bytes in an evicted line, at line boundaries and at EOF.
  for (const auto* invalid : {"\xFF", "魚\xC2\r\n一\n二\n三", "魚\xE2\x80\n肉",
                              "魚\r\n\x85肉", "魚\xC2", "魚\xE2\x80", "魚\xF0\x9F\x98"}) {
    Check(!model.PrepareInputHistory(invalid), "invalid history UTF-8 accepted");
  }
  const CandidateFeatures candidate = {
      .segment_reading = "かいとう", .candidate_reading = "かいとう",
      .candidate_value = "解凍"};
  const std::string oldest = "肉" + std::string(8192, '\n');
  const ContextLines expected_oldest = {{{LineState::kText, "肉"},
                                         {LineState::kText, "肉"},
                                         {LineState::kEmpty, ""}}};
  const ContextLines expected_short = {{{LineState::kText, "魚"},
                                        {LineState::kText, "冷凍庫"},
                                        {LineState::kEmpty, ""}}};
  // Repeating one complete line preserves the mean of its n-grams. Only the
  // two completed slots inherit the background and its matching surface.
  // U+00A2 and U+202F share UTF-8 prefixes with NEL and LS/PS.
  constexpr std::string_view repeated = "解凍¢\u202F😀";
  constexpr std::string_view current = "魚を使う!?";
  std::string full;
  for (int i = 0; i < 2047; ++i) full.append(repeated).push_back('\n');
  full.append("\n\n").append(current);
  Check(full.size() == 32 * 1024, "full history fixture has the wrong byte size");
  const ContextLines expected_full = {{{LineState::kText, repeated},
                                       {LineState::kText, repeated},
                                       {LineState::kText, current}}};
  std::string single_line = "解凍";
  for (int i = 0; i < 8191; ++i) single_line += "😀";
  const std::string other_line =
      "回答" + single_line.substr(std::string_view("解凍").size());
  std::string half;
  for (int i = 0; i < 255; ++i) half += "肉\n";
  const std::string middle = half + "解凍\n" + half;
  const std::string other_middle = half + "回答\n" + half;
  for (const auto mode : {Mode::kConversion, Mode::kPrediction}) {
    auto score = [&](std::string_view text) {
      const auto prepared = model.PrepareInputHistory(text);
      Check(prepared.has_value(), "valid history was discarded");
      return model.ScoreInputHistory(mode, candidate, *prepared);
    };
    Check(score(oldest) == model.Score(mode, candidate, expected_oldest),
          "a cue followed by 8,192 newlines did not reach the model");
    const double short_score = model.Score(mode, candidate, expected_short);
    for (const auto* separator : {"\r", "\n", "\r\n", "\u0085", "\u2028", "\u2029"}) {
      Check(score(std::string("魚") + separator + "冷凍庫" + separator) == short_score,
            "a history separator changed the trained line positions");
    }
    Check(score(full) == model.Score(mode, candidate, expected_full),
          "32 KiB of repeated lines changed the pooled score or surface match");
    Check(score(single_line) != score(other_line),
          "the start of an 8,193-scalar line did not affect the model");
    Check(score(middle) != score(other_middle),
          "a cue in the middle of 511 nonempty lines did not affect the model");
  }
}

void CheckPreparedRecurrence(const std::shared_ptr<const ContextModel>& model) {
  for (const auto* separator : {"\r", "\n", "\r\n", "\u0085", "\u2028", "\u2029"}) {
    const std::string across = std::string("前") + separator + "後";
    const InputHistorySnapshot snapshot(across + "\n魚\n" + std::string("紙\0が", 7));
    const auto prepared = snapshot.Prepare(model);
    Check(prepared != nullptr, "cannot prepare recurrence fixture");
    CandidateFeatures candidate = {.segment_reading = "が", .candidate_reading = "が"};
    std::string match;
    for (const std::string_view term : std::array<std::string_view, 8>{
             "前", "後", "魚", across, "魚\n紙", std::string_view("紙\0か\u3099", 10),
             std::string_view("紙\0神", 7), "米"}) {
      candidate.candidate_value = term;
      const auto nfc = NormalizeNfc(term);
      Check(nfc.has_value(), "invalid recurrence fixture");
      const bool found = snapshot.normalized().find(*nfc) != std::string_view::npos;
      for (const auto mode : {Mode::kConversion, Mode::kPrediction}) {
        const double score = model->ScoreInputHistory(mode, candidate, *prepared);
        const double actual = ScoreHistoryCandidate(
            snapshot, model.get(), prepared.get(), mode, candidate, &match);
        Check(actual == score + (found ? 0.25 : 0.0) &&
                  match == (found ? *nfc : std::string()),
              "prepared recurrence disagrees with full NFC search");
      }
    }
    candidate.candidate_value = "魚";
    candidate.segment_reading = {};
    Check(std::isnan(ScoreHistoryCandidate(snapshot, model.get(), prepared.get(),
                                           Mode::kConversion, candidate, &match)) &&
              match == "魚", "invalid feature changed the recurrence match");
    Check(std::isnan(ScoreHistoryCandidate(snapshot, nullptr, prepared.get(),
                                           Mode::kConversion, candidate, &match)) &&
              match.empty(), "prepared history accepted a missing model");
  }
}

int Run(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  Check(input.is_open(), "cannot open model fixture");
  const auto size = std::filesystem::file_size(path);
  Check(size == ContextModel::kBinarySize || size == ContextModel::kCaretBinarySize,
        "model fixture size mismatch");
  std::string bytes(size, '\0');
  input.read(bytes.data(), bytes.size());
  Check(input.gcount() == static_cast<std::streamsize>(bytes.size()) &&
            input.peek() == EOF,
        "model fixture size mismatch");
  const std::string hash(64, 'a');
  std::shared_ptr<const ContextModel> model = ContextModel::Load(bytes, hash);
  Check(model && model->Trained(Mode::kConversion) &&
            model->Trained(Mode::kPrediction),
        "valid blob rejected");
  CheckInputHistory(*model);
  CheckPreparedRecurrence(model);
  const InputHistorySnapshot snapshot("魚\nか\u3099");
  Check(snapshot.normalized() == "魚\nが", "snapshot must normalize NFC");
  const auto first = snapshot.Prepare(model);
  Check(first && first == snapshot.Prepare(model), "same model did not reuse history");
  const std::shared_ptr<const ContextModel> other = ContextModel::Load(bytes, hash);
  const auto reloaded = snapshot.Prepare(other);
  Check(reloaded && reloaded != first, "stale history after model change");
  Check(!InputHistorySnapshot("\xff").Prepare(model), "invalid snapshot accepted");
  const CandidateFeatures kana = {
      .segment_reading = "が", .candidate_reading = "が",
      .candidate_value = "か\u3099"};
  const InputHistorySnapshot embedded(std::string_view("紙\0が", 7));
  auto term = kana;
  std::string match;
  term.candidate_value = std::string_view("紙\0か\u3099", 10);
  Check(ScoreHistoryCandidate(embedded, nullptr, nullptr, Mode::kPrediction, term, &match) == 1.0 &&
            match == embedded.normalized(), "NFC match across embedded NUL");
  term.candidate_value = std::string_view("紙\0神", 7);
  Check(ScoreHistoryCandidate(embedded, nullptr, nullptr, Mode::kPrediction, term, &match) == 0.0 &&
            match.empty(), "NUL must not truncate the search");
  term.candidate_value = "\x81";
  Check(std::isnan(ScoreHistoryCandidate(snapshot, nullptr, nullptr, Mode::kPrediction, term)),
        "malformed surface matched part of a UTF-8 scalar");
  Check(std::isnan(ScoreHistoryCandidate(InputHistorySnapshot("\xff"), nullptr, nullptr,
                                         Mode::kPrediction, kana)),
        "invalid history reached recurrence scoring");
  for (const auto mode : {Mode::kConversion, Mode::kPrediction}) {
    const auto expected = model->ScoreInputHistory(mode, kana, *first);
    Check(ScoreHistoryCandidate(snapshot, model.get(), first.get(), mode, kana) ==
              expected + 0.25, "decomposed candidate did not match normalized history");
    Check(std::isfinite(expected) &&
              other->ScoreInputHistory(mode, kana, *reloaded, "が") == expected,
          "reusing a normalized surface changed the score");
  }
  Check(!ContextModel::Load(bytes, std::string(64, 'b')), "wrong hash accepted");
  Check(!ContextModel::Load(std::string_view(bytes).substr(1), hash),
        "truncated blob accepted");
  auto corrupt = bytes;
  corrupt[80] = 1;
  const std::shared_ptr<const ContextModel> conversion = ContextModel::Load(corrupt, hash);
  Check(conversion && !conversion->Trained(Mode::kPrediction),
        "prediction head should be untrained");
  CheckPreparedRecurrence(conversion);
  corrupt[80] = 4;
  Check(!ContextModel::Load(corrupt, hash), "unknown head accepted");
  corrupt[80] = 3;
  corrupt[144] = static_cast<char>(0x80);
  Check(!ContextModel::Load(corrupt, hash), "noncanonical -128 accepted");
  corrupt = bytes;
  corrupt.replace(88, 8, 8, '\0');
  Check(!ContextModel::Load(corrupt, hash), "zero scale accepted");

  Check(NormalizeReading("カイﾄｳ・カ\u3099・ヷ・ヾ・Ａ") ==
            "かいとう・が・わ\u3099・ゞ・Ａ",
        "kana folding did not match the training path");
  Check(NormalizeNfc(std::string("a\0e\xCC\x81", 5)) ==
            std::string("a\0é", 4),
        "NFC truncated embedded NUL");
  Check(!BoundedFeature(std::string(129, 'a')) &&
            !BoundedFeature(std::string("\xED\xA0\x80")) &&
            !BoundedFeature(std::string(127, 'q') + "\u0344"),
        "invalid or overlong feature accepted");

  std::cout << std::setprecision(17);
  for (const Mode mode : {Mode::kConversion, Mode::kPrediction}) {
    for (const std::u16string_view earlier : {u"アンケートへの回答を集めます。",
                                              u"肉を解凍します。"}) {
      const auto preceding = Utf16Le(std::u16string(earlier) + u"\n作業は明日進めます。\n");
      const auto following = Utf16Le(u"かたちを整える。");
      const auto nearby = Utf16Le(earlier);
      const std::array visible = {ContextText{nearby}};
      const auto live = ExtractCaretContext(ContextText{preceding}, ContextText{following}, visible);
      const auto fallback = ExtractCaretContext(std::nullopt, ContextText{following},
                                                visible, ContextText{preceding});
      const auto lines = fallback.caret_lines();
      CandidateFeatures features;
      features.segment_reading = "かいとう";
      features.baseline_cost = 1200;
      features.candidate_reading = "カイﾄｳ";
      features.candidate_value = "回答";
      features.candidate_index = 0;
      features.candidate_cost = 1200;
      const double baseline = model->Score(mode, features, lines);
      // Cross-check both model formats against the JS product evaluator,
      // including a matching surface outside the three most recent lines.
      const std::string history = std::string(live.caret_lines()[0].text) +
                                  "\r\n先週\u2028今日\n作業は明日進めます。\n";
      const InputHistorySnapshot retained(history);
      const auto prepared = retained.Prepare(model);
      Check(prepared != nullptr, "valid product history was discarded");
      const auto history_score = [&]() {
        const double bonus = history.find(features.candidate_value) !=
                                     std::string::npos
                                 ? 0.25 : 0.0;
        const auto actual = ScoreHistoryCandidate(
            retained, model.get(), prepared.get(), mode, features);
        Check(actual == model->ScoreInputHistory(mode, features, *prepared) + bonus,
              "product recurrence differs from independent bonus");
        return actual;
      };
      const double history_baseline = history_score();
      Check(baseline == model->Score(mode, features, live.caret_lines()),
            "confirmed history changed the score of the same live text");
      features.candidate_reading = "かいとう";
      features.candidate_value = "解凍";
      features.candidate_index = 1;
      features.candidate_cost = 1250;
      const double alternate = model->Score(mode, features, lines);
      Check(alternate == model->Score(mode, features, live.caret_lines()),
            "confirmed history changed the score of the alternate candidate");
      Check(std::isfinite(baseline) && std::isfinite(alternate),
            "valid pair yielded a nonfinite score");
      std::cout << baseline << '\n' << alternate << '\n';
      std::cout << history_baseline << '\n' << history_score() << '\n';
    }
  }
  return EXIT_SUCCESS;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
  if (argc != 2) return EXIT_FAILURE;
  return Run(argv[1]);
}
