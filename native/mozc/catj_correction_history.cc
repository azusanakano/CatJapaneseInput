#include "catj_correction_history.h"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <utility>

#include "catj_context_model.h"
#include "utf8proc.h"

namespace mozc::catj {
namespace {

constexpr std::string_view kFormat = "CATJC1";
constexpr std::size_t kMaxAnchorInputBytes = 4 * 128;
constexpr std::size_t kMinSharedKana = 3;

bool ContainsAsciiControl(std::string_view text) {
  return std::ranges::any_of(text, [](unsigned char byte) {
    return byte < 0x20 || byte == 0x7f;
  });
}

std::optional<std::string> NormalizeField(std::string_view text, bool reading) {
  if (text.empty() || text.size() > CorrectionHistory::kMaxFieldBytes ||
      ContainsAsciiControl(text)) {
    return std::nullopt;
  }
  auto normalized = reading ? NormalizeReading(text) : NormalizeNfc(text);
  if (!normalized || normalized->size() > CorrectionHistory::kMaxFieldBytes) {
    return std::nullopt;
  }
  return normalized;
}

bool IsContinuationByte(char byte) {
  return (static_cast<unsigned char>(byte) & 0xc0) == 0x80;
}

std::optional<std::string> NormalizeAnchor(std::string_view text, bool preceding) {
  if (text.size() > kMaxAnchorInputBytes || ContainsAsciiControl(text)) {
    return std::nullopt;
  }
  auto normalized = NormalizeReading(text);
  constexpr auto limit = CorrectionHistory::kMaxAnchorBytes;
  if (!normalized || normalized->size() <= limit) return normalized;

  if (preceding) {
    std::size_t start = normalized->size() - limit;
    while (IsContinuationByte((*normalized)[start])) ++start;
    normalized->erase(0, start);
  } else {
    std::size_t end = limit;
    while (IsContinuationByte((*normalized)[end])) --end;
    normalized->resize(end);
  }
  return normalized;
}

bool NormalizeCorrection(Correction& correction) {
  auto reading = NormalizeField(correction.reading, true);
  auto rejected = NormalizeField(correction.rejected, false);
  auto accepted = NormalizeField(correction.accepted, false);
  auto preceding = NormalizeAnchor(correction.preceding_reading, true);
  auto following = NormalizeAnchor(correction.following_reading, false);
  if (!reading || !rejected || !accepted || *rejected == *accepted ||
      !preceding || !following) {
    return false;
  }
  correction = {std::move(*reading), std::move(*rejected), std::move(*accepted),
                std::move(*preceding), std::move(*following)};
  return true;
}

std::string_view SharedAnchor(std::string_view saved, std::string_view current,
                              bool preceding) {
  if (!preceding) {
    const auto end = std::mismatch(saved.begin(), saved.end(),
                                   current.begin(), current.end()).first;
    return saved.substr(0, static_cast<std::size_t>(end - saved.begin()));
  }

  const auto end = std::mismatch(saved.rbegin(), saved.rend(),
                                 current.rbegin(), current.rend()).first;
  saved.remove_prefix(static_cast<std::size_t>(end.base() - saved.begin()));
  while (!saved.empty() && IsContinuationByte(saved.front())) {
    saved.remove_prefix(1);
  }
  return saved;
}

bool HasSharedKana(std::string_view saved, std::string_view current, bool preceding) {
  if (saved.empty() || current.empty()) return false;
  auto shared = SharedAnchor(saved, current, preceding);
  std::size_t consecutive = 0;
  while (!shared.empty()) {
    utf8proc_int32_t point;
    const auto width = utf8proc_iterate(
        reinterpret_cast<const utf8proc_uint8_t*>(shared.data()),
        static_cast<utf8proc_ssize_t>(shared.size()), &point);
    // A matching prefix may end partway through a UTF-8 code point.
    if (width <= 0) return false;
    if (point >= 0x3041 && point <= 0x3096) {
      ++consecutive;
      if (!preceding && consecutive >= kMinSharedKana) return true;
    } else if (preceding) {
      consecutive = 0;
    } else {
      return false;
    }
    shared.remove_prefix(static_cast<std::size_t>(width));
  }
  return consecutive >= kMinSharedKana;
}

void AppendUint16(std::string& bytes, std::size_t value) {
  bytes.push_back(static_cast<char>(value & 0xff));
  bytes.push_back(static_cast<char>(value >> 8));
}

void AppendField(std::string& bytes, std::string_view value) {
  AppendUint16(bytes, value.size());
  bytes.append(value);
}

std::optional<std::size_t> ReadUint16(std::string_view& bytes) {
  if (bytes.size() < 2) return std::nullopt;
  const std::size_t value = static_cast<unsigned char>(bytes[0]) |
      (static_cast<std::size_t>(static_cast<unsigned char>(bytes[1])) << 8);
  bytes.remove_prefix(2);
  return value;
}

bool ReadField(std::string_view& bytes, std::size_t limit, std::string& field) {
  const auto size = ReadUint16(bytes);
  if (!size || *size > limit || *size > bytes.size()) return false;
  field.assign(bytes.substr(0, *size));
  bytes.remove_prefix(*size);
  return true;
}

}  // namespace

void CorrectionHistory::Record(Correction correction) {
  if (!NormalizeCorrection(correction)) return;
  std::erase_if(entries_, [&](const Correction& saved) {
    return saved.reading == correction.reading &&
           saved.preceding_reading == correction.preceding_reading &&
           saved.following_reading == correction.following_reading;
  });
  if (entries_.size() == kMaxEntries) entries_.erase(entries_.begin());
  entries_.push_back(std::move(correction));
}

void CorrectionHistory::Clear() { entries_.clear(); }

bool CorrectionHistory::empty() const { return entries_.empty(); }

std::span<const Correction> CorrectionHistory::entries() const { return entries_; }

std::string CorrectionHistory::Serialize() const {
  std::string bytes(kFormat);
  AppendUint16(bytes, entries_.size());
  for (const auto& correction : entries_) {
    AppendField(bytes, correction.reading);
    AppendField(bytes, correction.rejected);
    AppendField(bytes, correction.accepted);
    AppendField(bytes, correction.preceding_reading);
    AppendField(bytes, correction.following_reading);
  }
  return bytes;
}

std::optional<CorrectionHistory> CorrectionHistory::Deserialize(std::string_view bytes) {
  if (bytes.size() > kMaxSerializedBytes || !bytes.starts_with(kFormat)) {
    return std::nullopt;
  }
  bytes.remove_prefix(kFormat.size());
  const auto count = ReadUint16(bytes);
  if (!count || *count > kMaxEntries) return std::nullopt;

  CorrectionHistory history;
  history.entries_.reserve(*count);
  for (std::size_t index = 0; index < *count; ++index) {
    Correction correction;
    if (!ReadField(bytes, kMaxFieldBytes, correction.reading) ||
        !ReadField(bytes, kMaxFieldBytes, correction.rejected) ||
        !ReadField(bytes, kMaxFieldBytes, correction.accepted) ||
        !ReadField(bytes, kMaxAnchorBytes, correction.preceding_reading) ||
        !ReadField(bytes, kMaxAnchorBytes, correction.following_reading)) {
      return std::nullopt;
    }
    history.Record(std::move(correction));
    if (history.entries_.size() != index + 1) return std::nullopt;
  }
  if (!bytes.empty()) return std::nullopt;
  return history;
}

std::optional<Correction> FindRetypedCorrection(
    std::span<const CommittedSegment> original,
    std::span<const CommittedSegment> replacement, std::size_t offset_utf16) {
  if (replacement.empty() || replacement.size() > original.size()) {
    return std::nullopt;
  }
  const std::size_t start = original.size() - replacement.size();
  for (const auto& part : original.first(start)) {
    std::string_view remaining = part.value;
    while (!remaining.empty()) {
      utf8proc_int32_t point;
      const auto width = utf8proc_iterate(
          reinterpret_cast<const utf8proc_uint8_t*>(remaining.data()),
          static_cast<utf8proc_ssize_t>(remaining.size()), &point);
      const std::size_t units = width == 4 ? 2 : 1;
      if (width <= 0 || offset_utf16 < units) return std::nullopt;
      offset_utf16 -= units;
      remaining.remove_prefix(static_cast<std::size_t>(width));
    }
  }
  if (offset_utf16 != 0) return std::nullopt;

  std::optional<Correction> change;
  for (std::size_t i = 0; i < replacement.size(); ++i) {
    const std::size_t index = start + i;
    const auto& before = original[index];
    const auto& after = replacement[i];
    const auto reading = NormalizeField(before.reading, true);
    if (!reading || NormalizeField(after.reading, true) != reading) {
      return std::nullopt;
    }
    const auto rejected = NormalizeField(before.value, false);
    const auto accepted = NormalizeField(after.value, false);
    if (!rejected || !accepted) return std::nullopt;
    if (*rejected == *accepted) continue;
    if (change) return std::nullopt;
    change = Correction{*reading, *rejected, *accepted,
                        index > 0 ? original[index - 1].reading : "",
                        index + 1 < original.size() ? original[index + 1].reading : ""};
  }
  return change;
}

bool MatchesCorrection(const Correction& correction, std::string_view reading,
                       std::string_view preceding_reading,
                       std::string_view following_reading) {
  if (correction.reading != reading) {
    const auto normalized = NormalizeField(reading, true);
    if (!normalized || correction.reading != *normalized) return false;
  }
  if (correction.preceding_reading.empty() && correction.following_reading.empty()) {
    return preceding_reading.empty() && following_reading.empty();
  }
  if (correction.preceding_reading == preceding_reading &&
      correction.following_reading == following_reading) {
    return true;
  }
  const auto preceding = NormalizeAnchor(preceding_reading, true);
  const auto following = NormalizeAnchor(following_reading, false);
  if (!preceding || !following) return false;
  return (correction.preceding_reading == *preceding &&
          correction.following_reading == *following) ||
         HasSharedKana(correction.preceding_reading, *preceding, true) ||
         HasSharedKana(correction.following_reading, *following, false);
}

}  // namespace mozc::catj
