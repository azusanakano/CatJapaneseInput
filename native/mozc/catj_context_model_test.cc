#include "catj_context.h"
#include "catj_context_model.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace {

using mozc::catj::BoundedFeature;
using mozc::catj::CandidateFeatures;
using mozc::catj::ContextModel;
using mozc::catj::ContextText;
using mozc::catj::ExtractCaretContext;
using mozc::catj::Mode;
using mozc::catj::NormalizeNfc;
using mozc::catj::NormalizeReading;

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

int Run(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  Check(input.is_open(), "cannot open model fixture");
  const auto size = std::filesystem::file_size(path);
  Check(size == ContextModel::kBinarySize || size == ContextModel::kCaretBinarySize,
        "model fixture size mismatch");
  std::string bytes(size, '\0');
  input.read(bytes.data(), bytes.size());
  Check(input.gcount() == bytes.size() && input.peek() == EOF,
        "model fixture size mismatch");
  const std::string hash(64, 'a');
  auto model = ContextModel::Load(bytes, hash);
  Check(model && model->Trained(Mode::kConversion) &&
            model->Trained(Mode::kPrediction),
        "valid blob rejected");
  Check(!ContextModel::Load(bytes, std::string(64, 'b')), "wrong hash accepted");
  Check(!ContextModel::Load(std::string_view(bytes).substr(1), hash),
        "truncated blob accepted");
  auto corrupt = bytes;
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
