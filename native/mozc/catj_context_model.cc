#include "catj_context_model.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <span>

#include "utf8proc.h"

namespace mozc::catj {
namespace {

static_assert(UTF8PROC_VERSION_MAJOR == 2 && UTF8PROC_VERSION_MINOR == 11 &&
              UTF8PROC_VERSION_PATCH == 3);
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);

constexpr std::size_t kMaxPoints = 128;
constexpr std::size_t kBuckets = 32'768;
constexpr std::size_t kEmbedding = ContextEmbedding{}.size();
constexpr std::size_t kFirst = 64;
constexpr std::size_t kSecond = 32;
constexpr std::size_t InputWidth(std::size_t line_count) {
  return (line_count + 7) * kEmbedding + line_count * 5 + 6;
}
constexpr std::size_t kFixedHeader = 88;
constexpr std::size_t kHashOffset = 16;
constexpr std::size_t kHashLength = 64;
constexpr std::size_t kModesOffset = 80;
constexpr std::uint32_t kUnicodeVersion = 0x00110000;

enum Parameter : std::size_t {
  kEmbeddingWeights, kFirstWeights, kFirstBias, kSecondWeights, kSecondBias,
  kConversion, kPrediction, kParameterCount,
};

constexpr auto ParameterOffsets(std::size_t line_count) {
  const std::array<std::size_t, kParameterCount> lengths = {
      kBuckets * kEmbedding, InputWidth(line_count) * kFirst, kFirst,
      kFirst * kSecond, kSecond, kSecond, kSecond};
  std::array<std::size_t, kParameterCount + 1> offsets{};
  for (std::size_t i = 0; i < kParameterCount; ++i) {
    offsets[i + 1] = offsets[i] + lengths[i];
  }
  return offsets;
}
constexpr std::size_t kWeightsOffset = kFixedHeader + 8 * kParameterCount;
static_assert(ContextModel::kBinarySize ==
              kWeightsOffset + ParameterOffsets(kBeforeLineCount).back());
static_assert(ContextModel::kCaretBinarySize ==
              kWeightsOffset + ParameterOffsets(kCaretLineCount).back());

template <class T>
T ReadLittleEndian(std::string_view bytes) {
  T value = 0;
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    value |= static_cast<T>(static_cast<unsigned char>(bytes[i])) << (i * 8);
  }
  return value;
}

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

// Pool character n-grams by occurrence. Restarting the hashes at each line
// prevents words on opposite sides of a line break forming a single n-gram.
struct EmbeddingSum {
  std::array<std::int32_t, kEmbedding> sums{};
  std::size_t grams = 0;

  bool AddLine(std::string_view text, std::span<const std::int8_t> weights,
               std::size_t max_points = std::numeric_limits<std::size_t>::max()) {
    const auto row = [&](std::uint32_t hash) {
      return weights.data() + (hash & (kBuckets - 1)) * kEmbedding;
    };
    static constexpr std::int8_t kZero[kEmbedding]{};
    constexpr std::uint32_t kPrime = 16'777'619u;
    std::uint32_t previous_one = 0, previous_two = 0;
    std::size_t length = 0;
    while (!text.empty()) {
      utf8proc_int32_t point;
      const auto width = NextPoint(text, &point);
      if (width <= 0 || length == max_points) return false;
      const auto value = static_cast<std::uint32_t>(point);
      const auto one = (2'166'136'261u ^ value) * kPrime;
      const auto two = (previous_one ^ value) * kPrime;
      // Update the accumulator once per scalar. Missing n-grams at the start
      // of a line contribute zero and are excluded from the denominator.
      const auto* unigram = row(one);
      const auto* bigram = length > 0 ? row(two) : kZero;
      const auto* trigram =
          length > 1 ? row((previous_two ^ value) * kPrime) : kZero;
      for (std::size_t i = 0; i < kEmbedding; ++i) {
        sums[i] += unigram[i] + bigram[i] + trigram[i];
      }
      grams += std::min<std::size_t>(length + 1, 3);
      previous_one = one;
      previous_two = two;
      ++length;
      text.remove_prefix(width);
    }
    return true;
  }

  void Finish(double scale, std::span<double, kEmbedding> out) const {
    for (std::size_t i = 0; i < kEmbedding; ++i) {
      out[i] = grams ? static_cast<double>(sums[i]) / grams * scale : 0;
    }
  }
};

template <std::size_t M>
std::array<double, M> Dense(std::span<const double> input,
                            std::span<const std::int8_t> weights,
                            std::span<const std::int8_t> bias,
                            double weight_scale, double bias_scale) {
  std::array<double, M> out{};
  for (std::size_t row = 0; row < M; ++row) {
    double sum = 0;
    for (std::size_t i = 0; i < input.size(); ++i) {
      sum += weights[row * input.size() + i] * input[i];
    }
    out[row] = std::max(sum * weight_scale + bias[row] * bias_scale, 0.0);
  }
  return out;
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

std::optional<std::string> BoundedFeature(std::string_view text) {
  if (text.empty() || !IsBounded(text)) return std::nullopt;
  auto normalized = NormalizeReading(text);
  if (!normalized || !IsBounded(*normalized)) return std::nullopt;
  return normalized;
}

std::unique_ptr<ContextModel> ContextModel::Load(
    std::string_view binary, std::string_view expected_dictionary_sha256) {
  if (binary.size() < kWeightsOffset || binary.substr(0, 8) != "CATJINT8" ||
      ReadLittleEndian<std::uint32_t>(binary.substr(12, 4)) != kUnicodeVersion ||
      std::string_view(utf8proc_unicode_version()) != "17.0.0" ||
      expected_dictionary_sha256.size() != kHashLength ||
      !std::all_of(expected_dictionary_sha256.begin(),
                   expected_dictionary_sha256.end(), [](char c) {
                     return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                   }) ||
      binary.substr(kHashOffset, kHashLength) != expected_dictionary_sha256) {
    return nullptr;
  }
  const auto version = ReadLittleEndian<std::uint32_t>(binary.substr(8, 4));
  if (!((version == 1 && binary.size() == kBinarySize) ||
        (version == 2 && binary.size() == kCaretBinarySize))) {
    return nullptr;
  }
  const auto modes = static_cast<std::uint8_t>(binary[kModesOffset]);
  const auto reserved = binary.substr(kModesOffset + 1,
                                      kFixedHeader - kModesOffset - 1);
  if ((modes & ~3u) != 0 || reserved.find_first_not_of('\0') != reserved.npos) {
    return nullptr;
  }
  std::array<double, kParameterCount> scales{};
  // Values that round to infinity as JS Float32 do are invalid. Use the
  // midpoint explicitly so no out-of-range C++ double-to-float cast is needed.
  const double largest_float_midpoint = std::ldexp(1.0, 128) - std::ldexp(1.0, 103);
  for (std::size_t i = 0; i < kParameterCount; ++i) {
    const auto bits = ReadLittleEndian<std::uint64_t>(
        binary.substr(kFixedHeader + i * 8, 8));
    scales[i] = std::bit_cast<double>(bits);
    if (!std::isfinite(scales[i]) || scales[i] <= 0 ||
        scales[i] * 127 >= largest_float_midpoint) {
      return nullptr;
    }
  }
  const auto weights = binary.substr(kWeightsOffset);
  if (weights.find(static_cast<char>(0x80)) != weights.npos) return nullptr;
  auto model = std::unique_ptr<ContextModel>(new ContextModel);
  model->line_count_ = version == 1 ? kBeforeLineCount : kCaretLineCount;
  model->trained_modes_ = modes;
  model->scales_ = scales;
  model->weights_.resize(weights.size());
  std::transform(weights.begin(), weights.end(), model->weights_.begin(),
                 [](char byte) { return std::bit_cast<std::int8_t>(byte); });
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
  if (history.empty()) return std::nullopt;
  const auto weights = std::span(weights_).first(kBuckets * kEmbedding);
  PreparedInputHistory result;
  auto& lines = result.lines_;
  EmbeddingSum earlier;
  const auto push_line = [&](std::string_view line) {
    if (lines.front().state != LineState::kUnavailable) {
      const auto oldest = lines.front().text;
      if (!earlier.AddLine(oldest, weights)) return false;
      result.earlier_text_ = history.substr(
          0, (oldest.data() - history.data()) + oldest.size());
    }
    std::rotate(lines.begin(), lines.begin() + 1, lines.end());
    lines.back() = {line.empty() ? LineState::kEmpty : LineState::kText, line};
    return true;
  };
  std::size_t start = 0;
  // Match only complete UTF-8 separators. AddLine decodes and validates every
  // line, including those pooled into the background.
  for (std::size_t offset = 0; offset < history.size();) {
    const auto tail = history.substr(offset);
    std::size_t width;
    if (tail.front() == '\n') {
      width = 1;
    } else if (tail.front() == '\r') {
      width = tail.starts_with("\r\n") ? 2 : 1;
    } else if (tail.starts_with("\u0085")) {
      width = 2;
    } else if (tail.starts_with("\u2028") || tail.starts_with("\u2029")) {
      width = 3;
    } else {
      ++offset;
      continue;
    }
    if (!push_line(history.substr(start, offset - start))) return std::nullopt;
    offset += width;
    start = offset;
  }
  if (!push_line(history.substr(start))) return std::nullopt;

  // The trained left-hand slots retain their positions for short histories.
  // Feed every older line into both completed-line slots as background,
  // keeping the current (possibly unfinished) line distinct.
  bool has_text = false;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    EmbeddingSum sum = i + 1 < lines.size() ? earlier : EmbeddingSum{};
    if (!sum.AddLine(lines[i].text, weights)) return std::nullopt;
    if (sum.grams != 0) {
      lines[i].state = LineState::kText;
      has_text = true;
    }
    sum.Finish(scales_[kEmbeddingWeights], result.embeddings_[i]);
  }
  if (!has_text) return std::nullopt;
  return result;
}

double ContextModel::ScoreInputHistory(Mode mode, const CandidateFeatures& candidate,
                                       const PreparedInputHistory& history) const {
  return ScoreImpl(mode, candidate, history.lines_, &history);
}

double ContextModel::ScoreImpl(Mode mode, const CandidateFeatures& candidate,
                               std::span<const ContextLine> lines,
                               const PreparedInputHistory* history) const {
  if (!Trained(mode)) return 0;
  const double invalid = std::numeric_limits<double>::quiet_NaN();
  const auto offsets = ParameterOffsets(line_count_);
  const auto weights = [this, &offsets](Parameter p) {
    return std::span<const std::int8_t>(weights_).subspan(
        offsets[p], offsets[p + 1] - offsets[p]);
  };
  const auto embedding = weights(kEmbeddingWeights);
  std::array<double, InputWidth(kCaretLineCount)> input{};
  const auto embed = [&](std::size_t slot, std::string_view text) {
    EmbeddingSum sum;
    if (!sum.AddLine(text, embedding, kMaxPoints)) return false;
    sum.Finish(scales_[kEmbeddingWeights],
               std::span<double, kEmbedding>(input.data() + slot * kEmbedding,
                                             kEmbedding));
    return true;
  };
  const std::array<std::string_view, 7> fields = {
      candidate.segment_reading, candidate.candidate_reading,
      candidate.candidate_value, candidate.previous_reading,
      candidate.previous_value, candidate.next_reading, candidate.next_value,
  };
  for (std::size_t i = 0; i < fields.size(); ++i) {
    const auto normalized = BoundedFeature(fields[i]);
    if (!normalized && i < 3) return invalid;
    if (normalized && !embed(line_count_ + i, *normalized)) return invalid;
  }
  const auto surface = NormalizeNfc(candidate.candidate_value);
  if (!surface) return invalid;
  const bool earlier_match = history &&
      history->earlier_text_.find(*surface) != std::string_view::npos;
  std::size_t scalar = (line_count_ + 7) * kEmbedding;
  for (std::size_t i = 0; i < std::min(lines.size(), line_count_); ++i) {
    const auto& line = lines[i];
    if (history) {
      const auto& cached = history->embeddings_[i];
      std::copy(cached.begin(), cached.end(), input.begin() + i * kEmbedding);
    } else if (!embed(i, line.text)) {
      return invalid;
    }
    input[scalar++] = line.state == LineState::kText;
    input[scalar++] = line.state == LineState::kEmpty;
    input[scalar++] = line.read_truncated;
    input[scalar++] = line.retention_truncated;
    input[scalar++] = line.state == LineState::kText &&
        ((earlier_match && i + 1 < lines.size()) ||
         line.text.find(*surface) != line.text.npos);
  }
  scalar = (line_count_ + 7) * kEmbedding + line_count_ * 5;
  const double index = static_cast<double>(candidate.candidate_index.value_or(0));
  const bool has_cost = candidate.candidate_cost && candidate.baseline_cost;
  if (has_cost && (!std::isfinite(*candidate.candidate_cost) ||
                   !std::isfinite(*candidate.baseline_cost))) {
    return invalid;
  }
  input[scalar++] = candidate.previous_fixed;
  input[scalar++] = candidate.next_fixed;
  input[scalar++] = candidate.candidate_index.has_value();
  input[scalar++] = index / (8.0 + index);
  input[scalar++] = has_cost;
  input[scalar] = has_cost
                      ? std::tanh((*candidate.candidate_cost - *candidate.baseline_cost) / 1024.0)
                      : 0;

  const auto first = Dense<kFirst>(
      std::span<const double>(input).first(InputWidth(line_count_)),
      weights(kFirstWeights), weights(kFirstBias), scales_[kFirstWeights],
      scales_[kFirstBias]);
  const auto second =
      Dense<kSecond>(first, weights(kSecondWeights), weights(kSecondBias),
                     scales_[kSecondWeights], scales_[kSecondBias]);
  const Parameter head = mode == Mode::kConversion ? kConversion : kPrediction;
  const auto head_weights = weights(head);
  double score = 0;
  for (std::size_t i = 0; i < kSecond; ++i) score += head_weights[i] * second[i];
  return scales_[head] * score;
}

}  // namespace mozc::catj
