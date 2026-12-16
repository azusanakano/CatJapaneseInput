// Build against each checkout's catj_context.cc, catj_context_model.cc and
// matching Rust/utf8proc libraries. Run score-bench <CATJINT8.bin>.
#include "catj_context.h"

#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>

namespace {
using namespace mozc::catj;

struct Pair {
  std::string_view reading, first, second;
};
constexpr Pair kPairs[] = {
    {"かいとう", "回答", "解凍"}, {"きかん", "期間", "機関"},
    {"こうせい", "構成", "校正"}, {"かみ", "紙", "神"},
    {"こうか", "効果", "硬貨"}, {"ていき", "定期", "提起"},
    {"きしゃ", "記者", "汽車"}, {"しよう", "使用", "仕様"},
};
constexpr int kRepeats = 48;
constexpr int kCalls = kRepeats * 2 * std::size(kPairs);

// Keep matches in both the older background and the three recent lines.
std::string History(std::size_t bytes) {
  constexpr std::string_view tail =
      "調査への回答をまとめた。\r\n資料の構成を見直す。\n紙に印刷する。\n今回の仕様";
  constexpr std::string_view line = "予定を確認し、次の打ち合わせを準備します。\n";
  static_assert(tail.size() <= 128);
  std::string text;
  while (text.size() + line.size() + tail.size() <= bytes) text += line;
  text.resize(bytes - tail.size(), ' ');
  text += tail;
  return text;
}

bool Measure(const std::shared_ptr<const ContextModel>& model, Mode mode,
             std::size_t bytes) {
  // Empty history is the early-return control. It cannot be prepared.
  const InputHistorySnapshot snapshot(bytes ? History(bytes) : std::string());
  const auto prepared = snapshot.Prepare(model);
  if (bool(prepared) != (bytes != 0) || snapshot.normalized().size() != bytes) return false;

  std::array<double, 7> ns{};
  std::string match;
  std::uint64_t reference = 0;
  for (int batch = -1; batch < static_cast<int>(ns.size()); ++batch) {
    std::uint64_t checksum = 14695981039346656037ULL;
    auto mix = [&](std::uint64_t value) {
      checksum = (checksum ^ value) * 1099511628211ULL;
    };
    const auto start = std::chrono::steady_clock::now();
    for (int repeat = 0; repeat < kRepeats; ++repeat) {
      for (const auto& pair : kPairs) {
        CandidateFeatures candidate{};
        candidate.segment_reading = candidate.candidate_reading = pair.reading;
        candidate.baseline_cost = 1200;
        for (std::size_t i = 0; i < 2; ++i) {
          candidate.candidate_value = i ? pair.second : pair.first;
          candidate.candidate_index = i;
          candidate.candidate_cost = i ? 1250 : 1200;
          const double score = ScoreHistoryCandidate(
              snapshot, model.get(), prepared.get(), mode, candidate, &match);
          if (bytes ? !std::isfinite(score) : !std::isnan(score)) return false;
          mix(std::bit_cast<std::uint64_t>(score));
          mix(match.size());
          for (unsigned char c : match) mix(c);
        }
      }
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    if (batch < 0) {
      reference = checksum;
      continue;
    }
    if (checksum != reference) return false;
    ns[batch] = std::chrono::duration<double, std::nano>(elapsed).count() / kCalls;
  }
  std::cout << "{\"mode\":\"" << (mode == Mode::kConversion ? "conversion" : "prediction")
            << "\",\"bytes\":" << bytes << ",\"callsPerBatch\":" << kCalls
            << ",\"checksum\":\"" << std::hex << reference << std::dec
            << "\",\"nsPerCandidate\":[";
  for (std::size_t i = 0; i < ns.size(); ++i) std::cout << (i ? "," : "") << ns[i];
  std::cout << "]}\n";
  return true;
}
}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
  if (argc != 2) {
    std::cerr << "Usage: score-bench <CATJINT8.bin>\n";
    return 1;
  }
  std::ifstream file(std::filesystem::path(argv[1]), std::ios::binary | std::ios::ate);
  const auto size = static_cast<std::size_t>(file.tellg());
  if (size != ContextModel::kBinarySize && size != ContextModel::kCaretBinarySize) {
    std::cerr << "Unable to open model or unexpected file size\n";
    return 1;
  }
  std::string binary(size, '\0');
  if (!file.seekg(0).read(binary.data(), static_cast<std::streamsize>(size))) return 1;
  // The benchmark has no dictionary. Use the fixture's own hash from its header.
  const std::shared_ptr<const ContextModel> model =
      ContextModel::Load(binary, std::string_view(binary).substr(16, 64));
  if (!model || !(model->Trained(Mode::kConversion) || model->Trained(Mode::kPrediction))) {
    std::cerr << "Expected a valid INT8 model with at least one trained head\n";
    return 1;
  }
  for (const auto mode : {Mode::kConversion, Mode::kPrediction}) {
    if (!model->Trained(mode)) continue;
    for (const auto bytes : {0, 128, 32 * 1024}) {
      if (!Measure(model, mode, bytes)) {
        std::cerr << "Invalid or inconsistent scoring result at " << bytes << " bytes\n";
        return 1;
      }
    }
  }
  return 0;
}
