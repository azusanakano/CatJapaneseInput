#include "catj_context_model.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <span>

#include "catj_rust.h"
#include "utf8proc.h"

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
void catj_model_history_free(History* history);
double catj_model_score(const Model* model, std::uint8_t mode,
                        const ModelFeatures* candidate, const ModelLine* lines,
                        std::size_t count, const History* history);
}

}  // namespace rust
namespace {

static_assert(UTF8PROC_VERSION_MAJOR == 2 && UTF8PROC_VERSION_MINOR == 11 &&
              UTF8PROC_VERSION_PATCH == 3);
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);

constexpr std::size_t kMaxPoints = 128;

std::uint8_t ModeBit(Mode mode) {
  switch (mode) {
    case Mode::kConversion:
      return 1;
    case Mode::kPrediction:
      return 2;
  }
  return 0;
}

bool IsAscii(std::string_view text) {
  return std::all_of(text.begin(), text.end(),
                    [](unsigned char byte) { return byte < 0x80; });
}

std::optional<std::string> ApplyMap(std::string_view text, int options) {
  if (IsAscii(text)) return std::string(text);
  if (text.size() > static_cast<std::size_t>(
                        std::numeric_limits<utf8proc_ssize_t>::max())) {
    return std::nullopt;
  }
  utf8proc_uint8_t* mapped = nullptr;
  const auto size = utf8proc_map(
      reinterpret_cast<const utf8proc_uint8_t*>(text.data()),
      static_cast<utf8proc_ssize_t>(text.size()), &mapped,
      static_cast<utf8proc_option_t>(options | UTF8PROC_STABLE));
  const std::unique_ptr<utf8proc_uint8_t, decltype(&std::free)> out(mapped,
                                                                   &std::free);
  if (size < 0) return std::nullopt;
  return std::string(reinterpret_cast<const char*>(out.get()), size);
}

// utf8proc needs at most 4 bytes to decode one scalar. A small explicit length
// makes this safe for non-NUL-terminated views and keeps embedded NULs.
utf8proc_ssize_t NextPoint(std::string_view text, utf8proc_int32_t* point) {
  return utf8proc_iterate(
      reinterpret_cast<const utf8proc_uint8_t*>(text.data()),
      static_cast<utf8proc_ssize_t>(std::min<std::size_t>(text.size(), 4)),
      point);
}

bool IsBounded(std::string_view text) {
  if (text.size() > kMaxPoints * 4) return false;
  std::size_t count = 0;
  while (!text.empty()) {
    utf8proc_int32_t point;
    const auto width = NextPoint(text, &point);
    if (width <= 0 || ++count > kMaxPoints) return false;
    text.remove_prefix(width);
  }
  return true;
}

bool IsHalfWidthKana(utf8proc_int32_t point) {
  return point >= 0xFF66 && point <= 0xFF9F;
}

}  // namespace

std::optional<std::string> NormalizeNfc(std::string_view text) {
  return ApplyMap(text, UTF8PROC_COMPOSE);
}

std::optional<std::string> NormalizeInputHistory(std::string_view text) {
  // utf8proc uses adjacent swaps for canonical ordering. Decline pathological
  // runs before NFC, including marks that decompose to multiple non-starters.
  constexpr int kMaxConsecutiveMarks = 64;
  int marks = 0;
  for (auto rest = text; !rest.empty();) {
    utf8proc_int32_t point;
    const auto width = NextPoint(rest, &point);
    if (width <= 0) return std::nullopt;
    rest.remove_prefix(width);
    const auto category = utf8proc_category(point);
    if (category == UTF8PROC_CATEGORY_MN || category == UTF8PROC_CATEGORY_MC ||
        category == UTF8PROC_CATEGORY_ME) {
      if (++marks > kMaxConsecutiveMarks) return std::nullopt;
    } else {
      marks = 0;
    }
  }
  return NormalizeNfc(text);
}

std::optional<std::string> NormalizeReading(std::string_view text) {
  if (IsAscii(text)) return std::string(text);
  std::string wide;
  wide.reserve(text.size());
  while (!text.empty()) {
    utf8proc_int32_t point;
    auto width = NextPoint(text, &point);
    if (width <= 0) return std::nullopt;
    if (!IsHalfWidthKana(point)) {
      wide.append(text.substr(0, width));
      text.remove_prefix(width);
      continue;
    }
    // Restrict compatibility folding to consecutive half-width kana, which
    // may contain voiced marks. Leave other compatibility glyphs untouched.
    std::size_t run = width;
    while (run < text.size()) {
      width = NextPoint(text.substr(run), &point);
      if (width <= 0) return std::nullopt;
      if (!IsHalfWidthKana(point)) break;
      run += width;
    }
    const auto normalized = ApplyMap(text.substr(0, run),
                                     UTF8PROC_COMPAT | UTF8PROC_COMPOSE);
    if (!normalized) return std::nullopt;
    wide.append(*normalized);
    text.remove_prefix(run);
  }
  const auto decomposed = ApplyMap(wide, UTF8PROC_DECOMPOSE);
  if (!decomposed) return std::nullopt;
  std::string folded;
  folded.reserve(decomposed->size());
  std::string_view remaining = *decomposed;
  while (!remaining.empty()) {
    utf8proc_int32_t point;
    const auto width = NextPoint(remaining, &point);
    if (width <= 0) return std::nullopt;
    if ((point >= 0x30A1 && point <= 0x30F6) ||
        (point >= 0x30FD && point <= 0x30FE)) {
      utf8proc_uint8_t bytes[4];
      const auto size = utf8proc_encode_char(point - 0x60, bytes);
      folded.append(reinterpret_cast<const char*>(bytes), size);
    } else {
      folded.append(remaining.substr(0, width));
    }
    remaining.remove_prefix(width);
  }
  return NormalizeNfc(folded);
}

// The correction engine uses the same Unicode tables as candidate scoring.
// The caller owns the buffer and can retry if normalization grew the string.
extern "C" std::size_t catj_normalize(rust::Bytes input, bool reading,
                                      std::uint8_t* output,
                                      std::size_t capacity) noexcept {
  const auto value = reading ? NormalizeReading(input.view()) : NormalizeNfc(input.view());
  if (!value) return std::numeric_limits<std::size_t>::max();
  if (value->size() <= capacity) std::copy(value->begin(), value->end(), output);
  return value->size();
}

std::optional<std::string> BoundedFeature(std::string_view text) {
  if (text.empty() || !IsBounded(text)) return std::nullopt;
  auto normalized = NormalizeReading(text);
  if (!normalized || !IsBounded(*normalized)) return std::nullopt;
  return normalized;
}

std::unique_ptr<ContextModel> ContextModel::Load(
    std::string_view binary, std::string_view expected_dictionary_sha256) {
  if (std::string_view(utf8proc_unicode_version()) != "17.0.0") return nullptr;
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

double ContextModel::ScoreInputHistory(Mode mode, const CandidateFeatures& candidate,
                                       const PreparedInputHistory& history) const {
  return ScoreImpl(mode, candidate, {}, history.history_.get());
}

double ContextModel::ScoreImpl(Mode mode, const CandidateFeatures& candidate,
                               std::span<const ContextLine> lines,
                               const rust::History* history) const {
  if (!Trained(mode)) return 0;
  constexpr double invalid = std::numeric_limits<double>::quiet_NaN();
  const std::array<std::string_view, 7> fields = {
      candidate.segment_reading, candidate.candidate_reading,
      candidate.candidate_value, candidate.previous_reading,
      candidate.previous_value, candidate.next_reading, candidate.next_value,
  };
  // Keep every normalized string alive until the synchronous call returns.
  std::array<std::optional<std::string>, 7> normalized;
  rust::ModelFeatures features{};
  for (std::size_t i = 0; i < fields.size(); ++i) {
    // The segment and candidate typically have the same reading. Reuse the
    // validated value until the synchronous score call returns.
    if (i == 1 && fields[1] == fields[0]) {
      features.fields[1] = features.fields[0];
      continue;
    }
    normalized[i] = BoundedFeature(fields[i]);
    if (!normalized[i] && i < 3) return invalid;
    if (normalized[i]) features.fields[i] = rust::Bytes(*normalized[i]);
  }
  const auto surface = NormalizeNfc(candidate.candidate_value);
  if (!surface) return invalid;
  features.surface = rust::Bytes(*surface);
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
  return rust::catj_model_score(model_.get(), ModeBit(mode), &features,
                                context.data(), count, history);
}

}  // namespace mozc::catj
