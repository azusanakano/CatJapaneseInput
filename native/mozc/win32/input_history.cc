#include "win32/catj/input_history.h"

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>

#include "catj/catj_rust.h"
#ifdef _WIN32
#include "absl/log/log.h"
#endif

namespace mozc::win32 {
namespace {

using catj::rust::Bytes;
using catj::rust::CorrectionView;
using catj::rust::SegmentView;

struct Profile;
#ifdef _WIN32
// Only the diagnostic crosses back to Mozc. Rust owns the paths and I/O.
enum class Warning : uint8_t { kRestore, kUnsupported, kWrite, kWorker };
void Warn(Warning warning) noexcept {
  switch (warning) {
    case Warning::kRestore:
      LOG(WARNING) << "Could not restore the CatJapaneseInput history";
      break;
    case Warning::kUnsupported:
      LOG(WARNING) << "Unsupported CatJapaneseInput history format";
      break;
    case Warning::kWrite:
      LOG(WARNING) << "Could not update the encrypted CatJapaneseInput history";
      break;
    case Warning::kWorker:
      LOG(WARNING) << "CatJapaneseInput history worker unavailable";
      break;
  }
}
#endif
extern "C" {
#ifdef _WIN32
Profile* catj_windows_history_new(const wchar_t*, size_t, bool, void (*)(Warning) noexcept);
#else
bool catj_secret_key(bool, uint8_t*) noexcept;
Profile* catj_linux_history_new(Bytes, bool, bool (*)(bool, uint8_t*) noexcept);
#endif
void catj_words_learn(const Profile*, uint64_t, Bytes, const SegmentView*, size_t);
void catj_words_lookup(const Profile*, Bytes, Bytes, void*,
                       void (*)(void*, SegmentView, uint32_t, uint32_t) noexcept);
bool catj_words_forget(const Profile*, Bytes, Bytes);
void catj_history_drop(Profile*);
uint64_t catj_history_generation(const Profile*);
bool catj_history_append(const Profile*, Bytes, bool, bool, uint64_t);
bool catj_history_record(const Profile*, CorrectionView, uint64_t);
void catj_history_text(const Profile*, uint64_t*, void*,
                       void (*)(void*, Bytes) noexcept);
void catj_history_corrections(
    const Profile*, uint64_t*, void*,
    void (*)(void*, const CorrectionView*, size_t) noexcept);
bool catj_history_clear(const Profile*);
}

}  // namespace

// Rust owns the mutable history, its revisions, and the worker. Cache the
// immutable Mozc snapshots here so accesses on every key need no conversion.
struct CatjInputHistory::Impl {
#ifdef _WIN32
  explicit Impl(const std::filesystem::path& path)
      : efficiency(path),
        profile(catj_windows_history_new(path.c_str(), path.native().size(), false, Warn)),
        words(catj_windows_history_new(path.c_str(), path.native().size(), true, Warn)) {}
#else
  explicit Impl(const std::filesystem::path& path)
      : efficiency(path),
        profile(catj_linux_history_new(Bytes(path.native()), false, catj_secret_key)),
        words(catj_linux_history_new(Bytes(path.native()), true, catj_secret_key)) {}
#endif
  ~Impl() {
    catj_history_drop(words);
    catj_history_drop(profile);
  }

  CatjEfficiencyLog efficiency;
  Profile* const profile;
  Profile* const words;
  std::mutex cache;
  uint64_t text_revision = 0;
  uint64_t corrections_revision = 0;
  std::shared_ptr<const catj::InputHistorySnapshot> text;
  std::shared_ptr<const catj::CorrectionHistory> corrections;
};

CatjInputHistory::CatjInputHistory(std::filesystem::path path)
    : impl_(std::make_unique<Impl>(path)) {}

CatjInputHistory::~CatjInputHistory() = default;

bool CatjInputHistory::Append(std::string_view confirmed_utf8,
                              bool starts_new_run,
                              std::optional<uint64_t> expected_generation) {
  if (!impl_->profile) return false;
  const std::lock_guard lock(impl_->cache);
  const auto generation = catj_history_generation(impl_->profile);
  if (expected_generation && *expected_generation != generation +
          (impl_->words ? catj_history_generation(impl_->words) : 0)) return false;
  if (!catj_history_append(impl_->profile, Bytes(confirmed_utf8), starts_new_run,
                           expected_generation.has_value(), generation)) {
    return false;
  }
  impl_->text.reset();
  return true;
}

std::string CatjInputHistory::Snapshot() {
  std::string result;
  if (impl_->profile) {
    catj_history_text(impl_->profile, nullptr, &result,
                      [](void* out, Bytes bytes) noexcept {
                        *static_cast<std::string*>(out) = bytes.str();
                      });
  }
  return result;
}

std::shared_ptr<const catj::InputHistorySnapshot>
CatjInputHistory::ScoringSnapshot() {
  if (!impl_->profile) return {};
  const std::lock_guard lock(impl_->cache);
  catj_history_text(
      impl_->profile, &impl_->text_revision, impl_.get(),
      [](void* out, Bytes text) noexcept {
        auto& cached = static_cast<Impl*>(out)->text;
        cached = text.len ? std::make_shared<catj::InputHistorySnapshot>(text.view())
                          : nullptr;
      });
  return impl_->text;
}

uint64_t CatjInputHistory::CorrectionGeneration() {
  // Both generations are monotone. Either clear invalidates outstanding IDs.
  return (impl_->profile ? catj_history_generation(impl_->profile) : 0) +
         (impl_->words ? catj_history_generation(impl_->words) : 0);
}

void CatjInputHistory::LearnWords(std::span<const catj::CommittedSegment> parts,
                                  std::string_view previous,
                                  uint64_t expected_generation) {
  std::array<SegmentView, 32> views;
  if (!impl_->words || !impl_->profile || parts.empty() ||
      parts.size() > views.size()) return;
  const auto generation = catj_history_generation(impl_->words);
  if (generation + catj_history_generation(impl_->profile) != expected_generation)
    return;
  for (size_t i = 0; i < parts.size(); ++i) views[i] = catj::rust::View(parts[i]);
  catj_words_learn(impl_->words, generation, Bytes(previous), views.data(), parts.size());
}

std::vector<catj::WordPrediction> CatjInputHistory::PredictWords(
    std::string_view reading, std::string_view previous) {
  std::vector<catj::WordPrediction> results;
  if (impl_->words && !reading.empty()) {
    catj_words_lookup(impl_->words, Bytes(reading), Bytes(previous), &results,
        [](void* out, SegmentView word, uint32_t hits, uint32_t pairs) noexcept {
          static_cast<std::vector<catj::WordPrediction>*>(out)->push_back(
              {word.reading.str(), word.value.str(), hits, pairs});
        });
  }
  return results;
}

bool CatjInputHistory::ForgetWord(std::string_view reading, std::string_view value) {
  return impl_->words && catj_words_forget(impl_->words, Bytes(reading), Bytes(value));
}

bool CatjInputHistory::ClearWords() {
  return impl_->words && catj_history_clear(impl_->words);
}

void CatjInputHistory::RecordCorrection(catj::Correction correction,
                                        uint64_t expected_generation) {
  if (!impl_->profile) return;
  const std::lock_guard lock(impl_->cache);
  const auto generation = catj_history_generation(impl_->profile);
  if (expected_generation != generation +
          (impl_->words ? catj_history_generation(impl_->words) : 0)) return;
  if (catj_history_record(impl_->profile, catj::rust::View(correction), generation)) {
    impl_->corrections.reset();
  }
}

std::shared_ptr<const catj::CorrectionHistory>
CatjInputHistory::CorrectionSnapshot() {
  if (!impl_->profile) return {};
  const std::lock_guard lock(impl_->cache);
  catj_history_corrections(
      impl_->profile, &impl_->corrections_revision, impl_.get(),
      [](void* out, const CorrectionView* entries, size_t count) noexcept {
        auto& cached = static_cast<Impl*>(out)->corrections;
        if (!count) {
          cached.reset();
          return;
        }
        auto snapshot = std::make_shared<catj::CorrectionHistory>();
        snapshot->entries_.reserve(count);
        for (size_t i = 0; i < count; ++i) {
          snapshot->entries_.push_back(catj::rust::Copy(entries[i]));
        }
        cached = std::move(snapshot);
      });
  return impl_->corrections;
}

CatjEfficiencyLog& CatjInputHistory::efficiency() {
  return impl_->efficiency;
}

bool CatjInputHistory::Clear() {
  const bool stats_cleared = impl_->efficiency.Reset();
  const bool words_cleared = ClearWords();
  if (!impl_->profile) return false;
  // Do not block other callers on file I/O. The Rust revisions invalidate
  // stale cached views immediately, even before the worker finishes.
  const bool cleared = catj_history_clear(impl_->profile);
  const std::lock_guard lock(impl_->cache);
  impl_->text.reset();
  impl_->corrections.reset();
  impl_->text_revision = 0;
  impl_->corrections_revision = 0;
  return cleared && words_cleared && stats_cleared;
}

}  // namespace mozc::win32
