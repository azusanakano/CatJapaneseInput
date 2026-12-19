#ifndef MOZC_WIN32_CATJ_EFFICIENCY_LOG_H_
#define MOZC_WIN32_CATJ_EFFICIENCY_LOG_H_

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>

#include "catj/catj_efficiency.h"

namespace mozc::win32 {

// Separate from the encrypted text history. This fixed-size file contains
// only a format marker, the opt-in generation, local dates and counters.
class CatjEfficiencyLog {
 public:
  struct Day {
    uint64_t date, commits, characters, keys, converted, initial;
    uint64_t offered, top1, top3, words, pairs;
    void AddCounts(const Day& other);
    bool operator==(const Day&) const = default;
  };
  using Days = std::array<Day, 30>;

  explicit CatjEfficiencyLog(const std::filesystem::path& history_path);
  ~CatjEfficiencyLog();
  uint64_t Epoch() const;
  bool SetEnabled(bool enabled);
  bool Reset();
  void Record(const catj::EfficiencySample& sample, uint32_t date = 0);
  // Read the recording state and its counters under the same file lock.
  bool Read(Days& days, bool* enabled = nullptr) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace mozc::win32
#endif  // MOZC_WIN32_CATJ_EFFICIENCY_LOG_H_
