#include "catj_correction_history.h"

#include <cstdint>
#include <utility>

#include "catj_rust.h"

namespace mozc::catj {
namespace {

using rust::Bytes;
using rust::CorrectionView;
using rust::SegmentView;
using Emit = void (*)(void*, CorrectionView) noexcept;

extern "C" {
std::size_t catj_correction_record(const CorrectionView*, std::size_t,
                                   CorrectionView, void*, Emit);
void catj_correction_serialize(const CorrectionView*, std::size_t, void*,
                               void (*)(void*, Bytes) noexcept);
bool catj_correction_deserialize(Bytes, void*, Emit);
void catj_correction_retyped(const SegmentView*, std::size_t, const SegmentView*,
                            std::size_t, std::size_t, void*, Emit);
void catj_correction_prepare_context(
    Bytes, Bytes, Bytes, void*,
    void (*)(void*, CorrectionView, uint8_t, uint8_t) noexcept);
uint8_t catj_correction_match_prepared(Bytes, Bytes, Bytes, Bytes, uint8_t,
                                       uint8_t);
}

template <class View, class T>
std::vector<View> Views(std::span<const T> entries) {
  std::vector<View> views;
  views.reserve(entries.size());
  for (const auto& entry : entries) views.push_back(rust::View(entry));
  return views;
}

// Rust borrows all inputs for the duration of the call. Copy its output
// before returning and only then mutate the backing vector.
void CopyResult(void* output, CorrectionView entry) noexcept {
  *static_cast<std::optional<Correction>*>(output) = rust::Copy(entry);
}

void AppendResult(void* output, CorrectionView entry) noexcept {
  static_cast<std::vector<Correction>*>(output)->push_back(rust::Copy(entry));
}

}  // namespace

void CorrectionHistory::Record(Correction correction) {
  const auto views = Views<CorrectionView>(entries());
  std::optional<Correction> normalized;
  const auto evict = catj_correction_record(
      views.data(), views.size(), rust::View(correction), &normalized, CopyResult);
  if (!normalized) return;
  if (evict < entries_.size()) entries_.erase(entries_.begin() + evict);
  entries_.push_back(std::move(*normalized));
}

void CorrectionHistory::Clear() { entries_.clear(); }

bool CorrectionHistory::empty() const { return entries_.empty(); }

std::span<const Correction> CorrectionHistory::entries() const { return entries_; }

std::string CorrectionHistory::Serialize() const {
  const auto views = Views<CorrectionView>(entries());
  std::string bytes;
  catj_correction_serialize(
      views.data(), views.size(), &bytes, [](void* output, Bytes value) noexcept {
        *static_cast<std::string*>(output) = value.str();
      });
  return bytes;
}

std::optional<CorrectionHistory> CorrectionHistory::Deserialize(
    std::string_view bytes) {
  CorrectionHistory history;
  if (!catj_correction_deserialize(bytes, &history.entries_, AppendResult)) {
    return std::nullopt;
  }
  return history;
}

std::optional<Correction> FindRetypedCorrection(
    std::span<const CommittedSegment> original,
    std::span<const CommittedSegment> replacement, std::size_t offset_utf16) {
  const auto before = Views<SegmentView>(original);
  const auto after = Views<SegmentView>(replacement);
  std::optional<Correction> change;
  catj_correction_retyped(before.data(), before.size(), after.data(), after.size(),
                          offset_utf16, &change, CopyResult);
  return change;
}

std::optional<CorrectionContext> CorrectionContext::Create(
    std::string_view reading, std::string_view preceding,
    std::string_view following) {
  std::optional<CorrectionContext> result;
  catj_correction_prepare_context(
      reading, preceding, following, &result,
      [](void* output, CorrectionView key, uint8_t suffix, uint8_t prefix) noexcept {
        CorrectionContext value;
        value.reading_ = key.reading.str();
        value.preceding_ = key.preceding_reading.str();
        value.following_ = key.following_reading.str();
        value.suffix_kana_ = suffix;
        value.prefix_kana_ = prefix;
        *static_cast<std::optional<CorrectionContext>*>(output) = std::move(value);
      });
  return result;
}

CorrectionMatch CorrectionContext::Match(const Correction& correction) const {
  // Both readings are already normalized. Skip the FFI call for unrelated
  // entries and pass only the anchors needed to determine specificity.
  if (reading_ != correction.reading) return CorrectionMatch::kNone;
  return static_cast<CorrectionMatch>(catj_correction_match_prepared(
      Bytes(correction.preceding_reading), Bytes(correction.following_reading),
      Bytes(preceding_), Bytes(following_), suffix_kana_, prefix_kana_));
}

bool MatchesCorrection(const Correction& correction, std::string_view reading,
                       std::string_view preceding_reading,
                       std::string_view following_reading) {
  const auto context = CorrectionContext::Create(
      reading, preceding_reading, following_reading);
  return context && context->Match(correction) != CorrectionMatch::kNone;
}

}  // namespace mozc::catj
