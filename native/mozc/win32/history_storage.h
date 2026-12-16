#ifndef MOZC_WIN32_CATJ_HISTORY_STORAGE_H_
#define MOZC_WIN32_CATJ_HISTORY_STORAGE_H_

#include <cstddef>
#include <cstdint>
#include <filesystem>

#include "catj/catj_rust.h"

namespace mozc::win32 {

// Called by the Rust worker only. Keep the paths alive until it joins.
// Status codes and the callback table mirror rust/src/history.rs.
class CatjHistoryStorage {
 public:
  explicit CatjHistoryStorage(const std::filesystem::path& path);

  enum class Status : uint8_t {
    kLoaded, kMissing, kCleared, kCorrupt, kRetry, kUnsupported,
  };
  enum class Warning : uint8_t { kRestore, kUnsupported, kWrite, kWorker };

  struct Callbacks {
    const CatjHistoryStorage* context;
    Status (*read)(const CatjHistoryStorage*, uint8_t*, size_t, size_t*) noexcept;
    Status (*decompress)(catj::rust::Bytes, uint8_t*, size_t, size_t*) noexcept;
    bool (*write)(const CatjHistoryStorage*, catj::rust::Bytes,
                  catj::rust::Bytes, size_t) noexcept;
    bool (*clear)(const CatjHistoryStorage*) noexcept;
    void (*warn)(Warning) noexcept;
  };
  Callbacks callbacks() const;

 private:
  static Status Read(const CatjHistoryStorage*, uint8_t*, size_t, size_t*) noexcept;
  static Status Expand(catj::rust::Bytes, uint8_t*, size_t, size_t*) noexcept;
  static bool Write(const CatjHistoryStorage*, catj::rust::Bytes,
                    catj::rust::Bytes, size_t) noexcept;
  static bool Clear(const CatjHistoryStorage*) noexcept;
  static void Warn(Warning) noexcept;

  enum class Recovery { kReady, kMarkerLocked, kRetry };
  Recovery Recover() const noexcept;

  std::filesystem::path path_;
  std::filesystem::path temporary_;
  std::filesystem::path marker_;
  std::filesystem::path pending_;
  std::filesystem::path pending_marker_;
};

}  // namespace mozc::win32

#endif  // MOZC_WIN32_CATJ_HISTORY_STORAGE_H_
