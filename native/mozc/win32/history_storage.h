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

  enum class RestoreStatus {
    kLoaded,
    kMissing,
    kCleared,
    kCorrupt,      // Discard invalid data when the next write is requested.
    kRetry,        // Preserve the file and try reading it again.
    kUnsupported,  // Preserve the file until an explicit clear.
  };

  struct Snapshot {
    RestoreStatus status;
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
