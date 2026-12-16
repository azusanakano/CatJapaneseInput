#ifndef MOZC_CATJ_CATJ_CORRECTION_HISTORY_H_
#define MOZC_CATJ_CATJ_CORRECTION_HISTORY_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mozc::win32 {
class CatjInputHistory;
}  // namespace mozc::win32

namespace mozc::catj {

struct Correction {
  std::string reading;
  std::string rejected;
  std::string accepted;
  std::string preceding_reading;
  std::string following_reading;
  // Set only while confirming a choice after an exact correction. Record()
  // folds this into the rejected/accepted pair before storing it.
  std::string original_head = {};
};

struct CommittedSegment {
  std::string reading;
  std::string value;
};

// Compare the deleted suffix with its verified replacement. Only learn one
// changed surface, with aligned segment boundaries and matching readings.
std::optional<Correction> FindRetypedCorrection(
    std::span<const CommittedSegment> original,
    std::span<const CommittedSegment> replacement, std::size_t offset_utf16);

class CorrectionHistory {
 public:
  static constexpr std::size_t kMaxEntries = 256;
  static constexpr std::size_t kMaxFieldBytes = 96;
  static constexpr std::size_t kMaxAnchorBytes = 72;
  static constexpr std::size_t kMaxSerializedBytes =
      8 + kMaxEntries * (10 + 3 * kMaxFieldBytes + 2 * kMaxAnchorBytes);

  // Retains at most 72 UTF-8 bytes at the edge of each neighboring reading
  // closest to the correction. Invalid or unchanged choices are ignored.
  void Record(Correction correction);
  void Clear();
  bool empty() const;
  // The newest correction comes last.
  std::span<const Correction> entries() const;
  std::string Serialize() const;
  static std::optional<CorrectionHistory> Deserialize(std::string_view bytes);

 private:
  // The profile worker returns entries already normalized by the Rust core.
  friend class mozc::win32::CatjInputHistory;
  std::vector<Correction> entries_;
};

enum class CorrectionMatch { kNone, kSimilar, kExact };

// Normalize the readings once per segment, independent of history size.
class CorrectionContext {
 public:
  static std::optional<CorrectionContext> Create(
      std::string_view reading, std::string_view preceding,
      std::string_view following);
  CorrectionMatch Match(const Correction& correction) const;

 private:
  // The edge counts must stay paired with the normalized strings.
  CorrectionContext() = default;
  std::string reading_, preceding_, following_;
  std::uint8_t suffix_kana_ = 0;
  std::uint8_t prefix_kana_ = 0;
};

bool MatchesCorrection(const Correction& correction, std::string_view reading,
                       std::string_view preceding_reading,
                       std::string_view following_reading);

}  // namespace mozc::catj

#endif  // MOZC_CATJ_CATJ_CORRECTION_HISTORY_H_
