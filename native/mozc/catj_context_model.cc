#include "catj_context_model.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

#include "catj_rust.h"

namespace mozc::catj {
namespace rust {

// Layout shared with rust/src/model.rs. All views expire on return. The
// immutable model and prepared history are allocated and released by Rust.
struct ModelFeatures {
  Bytes fields[7];
  Bytes surface;
  std::size_t index;
  double cost;
  double baseline;
  std::uint8_t previous_fixed;
  std::uint8_t next_fixed;
  std::uint8_t has_index;
  std::uint8_t has_cost;
  std::uint8_t has_surface;
};

struct ModelLine {
  Bytes text;
  std::uint8_t has_text;
  std::uint8_t is_empty;
  std::uint8_t read_truncated;
  std::uint8_t retention_truncated;
};

extern "C" {
Model* catj_model_load(Bytes binary, Bytes dictionary_sha256,
                       std::size_t* line_count, std::uint8_t* trained_modes);
void catj_model_free(Model* model);
History* catj_model_prepare(const Model* model, Bytes history);
bool catj_model_history_contains(const History* history, Bytes surface);
void catj_model_history_free(History* history);
double catj_model_score_with_match(
    const Model* model, std::uint8_t mode, const ModelFeatures* candidate,
    const ModelLine* lines, std::size_t count, const History* history,
    bool* matched);
}

}  // namespace rust
namespace {

static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);

std::uint8_t ModeBit(Mode mode) {
  switch (mode) {
    case Mode::kConversion:
      return 1;
    case Mode::kPrediction:
      return 2;
  }
  return 0;
}

enum class Form : std::uint8_t { kNfc, kReading, kFeature, kHistory };
extern "C" void catj_normalize(rust::Bytes, Form, void*,
                                void (*)(void*, rust::Bytes) noexcept);

std::optional<std::string> Normalize(std::string_view text, Form form) {
  std::optional<std::string> result;
  catj_normalize(text, form, &result, [](void* out, rust::Bytes value) noexcept {
    static_cast<std::optional<std::string>*>(out)->emplace(value.view());
  });
  return result;
}

}  // namespace

std::optional<std::string> NormalizeNfc(std::string_view text) {
  return Normalize(text, Form::kNfc);
}

std::optional<std::string> NormalizeInputHistory(std::string_view text) {
  return Normalize(text, Form::kHistory);
}

std::optional<std::string> NormalizeReading(std::string_view text) {
  return Normalize(text, Form::kReading);
}

std::optional<std::string> BoundedFeature(std::string_view text) {
  return Normalize(text, Form::kFeature);
}

std::unique_ptr<ContextModel> ContextModel::Load(
    std::string_view binary, std::string_view expected_dictionary_sha256) {
  auto model = std::unique_ptr<ContextModel>(new ContextModel);
  auto* handle = rust::catj_model_load(binary, expected_dictionary_sha256,
                                       &model->line_count_, &model->trained_modes_);
  if (!handle) return nullptr;
  model->model_.reset(handle, rust::catj_model_free);
  return model;
}

bool ContextModel::Trained(Mode mode) const {
  return (trained_modes_ & ModeBit(mode)) != 0;
}

double ContextModel::Score(Mode mode, const CandidateFeatures& candidate,
                           std::span<const ContextLine> lines) const {
  return ScoreImpl(mode, candidate, lines, nullptr);
}

std::optional<PreparedInputHistory> ContextModel::PrepareInputHistory(
    std::string_view history) const {
  auto* handle = rust::catj_model_prepare(model_.get(), history);
  if (!handle) return std::nullopt;
  PreparedInputHistory result;
  result.history_.reset(handle, rust::catj_model_history_free);
  return result;
}

bool PreparedInputHistory::Contains(std::string_view nfc_surface) const {
  return history_ && rust::catj_model_history_contains(history_.get(), nfc_surface);
}

std::string_view InputHistorySnapshot::normalized() const {
  std::call_once(normalize_once_, [this] {
    text_ = NormalizeInputHistory(text_).value_or(std::string());
  });
  return text_;
}

std::shared_ptr<const PreparedInputHistory> InputHistorySnapshot::Prepare(
    const std::shared_ptr<const ContextModel>& model) const {
  if (!model || normalized().empty()) return {};
  const std::lock_guard lock(mutex_);
  if (model_.lock() != model) {
    auto result = model->PrepareInputHistory(text_);
    prepared_ = result ? std::make_shared<PreparedInputHistory>(std::move(*result))
                       : nullptr;
    model_ = model;
  }
  return prepared_;
}

double ContextModel::ScoreInputHistory(
    Mode mode, const CandidateFeatures& candidate,
    const PreparedInputHistory& history,
    std::optional<std::string_view> nfc_surface) const {
  return ScoreImpl(mode, candidate, {}, history.history_.get(), nfc_surface);
}

double ContextModel::ScoreInputHistoryWithMatch(
    Mode mode, const CandidateFeatures& candidate,
    const PreparedInputHistory& history, std::string_view nfc_surface,
    bool& matched) const {
  matched = false;
  const double score = ScoreImpl(mode, candidate, {}, history.history_.get(),
                                 nfc_surface, &matched);
  // An untrained head or invalid feature can skip the model's line searches.
  if (!Trained(mode) || std::isnan(score)) matched = history.Contains(nfc_surface);
  return score;
}

double ContextModel::ScoreImpl(Mode mode, const CandidateFeatures& candidate,
                               std::span<const ContextLine> lines,
                               const rust::History* history,
                               std::optional<std::string_view> nfc_surface,
                               bool* matched) const {
  if (!Trained(mode)) return 0;
  rust::ModelFeatures features{};
  features.fields[0] = candidate.segment_reading;
  features.fields[1] = candidate.candidate_reading;
  features.fields[2] = candidate.candidate_value;
  features.fields[3] = candidate.previous_reading;
  features.fields[4] = candidate.previous_value;
  features.fields[5] = candidate.next_reading;
  features.fields[6] = candidate.next_value;
  if (nfc_surface) features.surface = *nfc_surface;
  features.has_surface = nfc_surface.has_value();
  features.index = candidate.candidate_index.value_or(0);
  features.cost = candidate.candidate_cost.value_or(0);
  features.baseline = candidate.baseline_cost.value_or(0);
  features.previous_fixed = candidate.previous_fixed;
  features.next_fixed = candidate.next_fixed;
  features.has_index = candidate.candidate_index.has_value();
  features.has_cost = candidate.candidate_cost && candidate.baseline_cost;

  std::array<rust::ModelLine, kCaretLineCount> context{};
  const auto count = std::min(lines.size(), line_count_);
  for (std::size_t i = 0; i < count; ++i) {
    const auto& line = lines[i];
    context[i] = {line.text, line.state == LineState::kText,
                  line.state == LineState::kEmpty, line.read_truncated,
                  line.retention_truncated};
  }
  return rust::catj_model_score_with_match(
      model_.get(), ModeBit(mode), &features, context.data(), count, history,
      matched);
}

}  // namespace mozc::catj
