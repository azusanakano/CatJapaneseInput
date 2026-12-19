#ifndef MOZC_WIN32_CATJ_INPUT_HISTORY_H_
#define MOZC_WIN32_CATJ_INPUT_HISTORY_H_

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "catj/catj_context_model.h"
#include "catj/catj_correction_history.h"
#include "win32/catj/efficiency_log.h"

namespace mozc::win32 {

// Owns the input history for one profile. The IME server creates one owner.
// Disk and cryptographic operations run on the worker thread.
class CatjInputHistory {
 public:
  explicit CatjInputHistory(std::filesystem::path path);
  ~CatjInputHistory();

  CatjInputHistory(const CatjInputHistory&) = delete;
  CatjInputHistory& operator=(const CatjInputHistory&) = delete;

  // A generation-tagged acknowledgement may only append to its own history.
  bool Append(std::string_view confirmed_utf8, bool starts_new_run,
              std::optional<uint64_t> expected_generation = std::nullopt);
  std::string Snapshot();
  std::shared_ptr<const catj::InputHistorySnapshot> ScoringSnapshot();

  void LearnWords(std::span<const catj::CommittedSegment> parts,
                  std::string_view previous, uint64_t expected_generation);
  std::vector<catj::WordPrediction> PredictWords(
      std::string_view reading, std::string_view previous);
  bool ForgetWord(std::string_view reading, std::string_view value);
  bool ClearWords();
  CatjEfficiencyLog& efficiency();

  // A commit prepared before Clear must not restore deleted learning data.
  uint64_t CorrectionGeneration();
  void RecordCorrection(catj::Correction correction,
                        uint64_t expected_generation);
  std::shared_ptr<const catj::CorrectionHistory> CorrectionSnapshot();

  // Returns whether the worker removed the stored history. The worker marks
  // it for removal before attempting to delete the file.
  bool Clear();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace mozc::win32

#endif  // MOZC_WIN32_CATJ_INPUT_HISTORY_H_
