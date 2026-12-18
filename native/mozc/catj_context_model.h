#ifndef MOZC_CATJ_CATJ_CONTEXT_MODEL_H_
#define MOZC_CATJ_CATJ_CONTEXT_MODEL_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace mozc::catj {

namespace rust {
struct Model;
struct History;
}  // namespace rust

enum class Mode { kConversion, kPrediction };

struct WordPrediction {
  std::string reading, value;
  uint32_t hits, pairs;
};
enum class LineState { kUnavailable, kEmpty, kText };

struct ContextLine {
  LineState state = LineState::kUnavailable;
  std::string_view text;
  bool read_truncated = false;
  bool retention_truncated = false;
};

inline constexpr std::size_t kBeforeLineCount = 3;
inline constexpr std::size_t kAfterLineCount = 2;
inline constexpr std::size_t kVisibleLineCount = 2;
inline constexpr std::size_t kCaretLineCount =
    kBeforeLineCount + kAfterLineCount + kVisibleLineCount;

// Left (oldest first), right (nearest first), visible (nearest first).
// Each slot contains at most 128 code points in NFC.
using ContextLines = std::array<ContextLine, kBeforeLineCount>;
using CaretContextLines = std::array<ContextLine, kCaretLineCount>;
using ContextEmbedding = std::array<double, 32>;

class PreparedInputHistory final {
 public:
  bool Contains(std::string_view nfc_surface) const;

 private:
  friend class ContextModel;
  std::shared_ptr<const rust::History> history_;
};

struct CandidateFeatures {
  std::string_view segment_reading;
  std::string_view candidate_reading;
  std::string_view candidate_value;
  std::string_view previous_reading;
  std::string_view previous_value;
  std::string_view next_reading;
  std::string_view next_value;
  bool previous_fixed = false;
  bool next_fixed = false;
  std::optional<std::size_t> candidate_index;
  std::optional<double> candidate_cost;
  std::optional<double> baseline_cost;
};

// Malformed UTF-8 yields nullopt. BoundedFeature also rejects empty text and
// text exceeding 128 code points before or after reading normalization.
std::optional<std::string> NormalizeNfc(std::string_view text);
// Bound canonical ordering work for history scored synchronously on a key.
std::optional<std::string> NormalizeInputHistory(std::string_view text);
std::optional<std::string> NormalizeReading(std::string_view text);
std::optional<std::string> BoundedFeature(std::string_view text);

// Immutable weights from tools/mozc/export-model.mjs. The fixed envelope size
// allows callers to bound reads before constructing an owning model.
class ContextModel final {
 public:
  static constexpr std::size_t kBinarySize = 1'072'752;
  static constexpr std::size_t kCaretBinarySize = 1'082'224;

  static std::unique_ptr<ContextModel> Load(
      std::string_view binary, std::string_view expected_dictionary_sha256);

  bool Trained(Mode mode) const;
  std::size_t line_count() const { return line_count_; }

  // Untrained mode yields zero. Invalid required features produce NaN so
  // the caller can retain the original order for the group.
  double Score(Mode mode, const CandidateFeatures& candidate,
               std::span<const ContextLine> lines) const;
  // Prepare all retained NFC text. The result owns its text
  // and must be scored with the same model that prepared it.
  std::optional<PreparedInputHistory> PrepareInputHistory(
      std::string_view history) const;
  // If supplied, nfc_surface must equal NormalizeNfc(candidate.candidate_value).
  // The reading used for model features has different kana folding rules.
  double ScoreInputHistory(Mode mode, const CandidateFeatures& candidate,
                           const PreparedInputHistory& history,
                           std::optional<std::string_view> nfc_surface = std::nullopt) const;
  // Also report whether the NFC surface occurs anywhere in the retained text,
  // including across line breaks, independently of the model score.
  double ScoreInputHistoryWithMatch(Mode mode, const CandidateFeatures& candidate,
                                    const PreparedInputHistory& history,
                                    std::string_view nfc_surface, bool& matched) const;

 private:
  ContextModel() = default;
  double ScoreImpl(Mode mode, const CandidateFeatures& candidate,
                   std::span<const ContextLine> lines,
                   const rust::History* history,
                   std::optional<std::string_view> nfc_surface = std::nullopt,
                   bool* matched = nullptr) const;
  std::shared_ptr<const rust::Model> model_;
  std::size_t line_count_ = kBeforeLineCount;
  std::uint8_t trained_modes_ = 0;
};

// One snapshot per retained text. Normalization and inference preparation
// run lazily outside the profile lock, after the caller authorizes scoring.
class InputHistorySnapshot final {
 public:
  explicit InputHistorySnapshot(std::string_view text)
      : original_size_(text.size()), text_(text) {}

  std::size_t original_size() const { return original_size_; }
  std::string_view normalized() const;
  std::shared_ptr<const PreparedInputHistory> Prepare(
      const std::shared_ptr<const ContextModel>& model) const;

 private:
  const std::size_t original_size_;
  mutable std::once_flag normalize_once_;
  mutable std::string text_;
  mutable std::mutex mutex_;
  mutable std::weak_ptr<const ContextModel> model_;
  mutable std::shared_ptr<const PreparedInputHistory> prepared_;
};

}  // namespace mozc::catj

#endif  // MOZC_CATJ_CATJ_CONTEXT_MODEL_H_
