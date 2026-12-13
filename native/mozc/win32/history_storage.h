#ifndef MOZC_WIN32_CATJ_HISTORY_STORAGE_H_
#define MOZC_WIN32_CATJ_HISTORY_STORAGE_H_

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "catj/catj_correction_history.h"

namespace mozc::win32 {

// Synchronous storage for the history worker. Only the worker accesses these
// files, including the marker that prevents a failed clear from being undone.
class CatjHistoryStorage {
 public:
  static constexpr std::size_t kMaxTextBytes = 32 * 1024;

  struct Snapshot {
    std::string text;
    std::optional<catj::CorrectionHistory> corrections;
  };

  explicit CatjHistoryStorage(const std::filesystem::path& path);

  // Legacy snapshots may exceed the current in-memory text limit.
  Snapshot Restore() const;
  bool Save(std::string_view text,
            const catj::CorrectionHistory* corrections) const;
  bool Clear() const;

 private:
  std::filesystem::path path_;
  std::filesystem::path temporary_;
  std::filesystem::path marker_;
};

}  // namespace mozc::win32

#endif  // MOZC_WIN32_CATJ_HISTORY_STORAGE_H_
