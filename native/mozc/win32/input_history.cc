#include "win32/catj/input_history.h"

#include <windows.h>

#include <compressapi.h>
#include <dpapi.h>
#include <wil/resource.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

#include "absl/log/log.h"
#include "base/strings/unicode.h"

namespace mozc::win32 {
namespace {

constexpr size_t kMaxCharacters = 1023;
constexpr size_t kMaxTextBytes = kMaxCharacters * 4;
constexpr size_t kMaxFileBytes = 16 * 1024;
constexpr std::string_view kFormat = "CatjInputHistory1";
constexpr auto kWriteDelay = std::chrono::milliseconds(250);

using Compressor = wil::unique_any<COMPRESSOR_HANDLE,
                                   decltype(&CloseCompressor), CloseCompressor>;
using Decompressor =
    wil::unique_any<DECOMPRESSOR_HANDLE, decltype(&CloseDecompressor),
                    CloseDecompressor>;

void AppendTo(std::string& history, std::string_view text, bool starts_new_run) {
  if (text.empty()) {
    return;
  }
  if (!history.empty() && starts_new_run) {
    history.push_back('\n');
  }
  history.append(strings::Utf8SubstringFromEnd(text, kMaxCharacters));
  const size_t retained =
      strings::Utf8SubstringFromEnd(history, kMaxCharacters).size();
  history.erase(0, history.size() - retained);
}

std::string ReadHistory(const std::filesystem::path& path) {
  const wil::unique_hfile file(CreateFileW(
      path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!file) {
    return {};
  }
  std::array<BYTE, kMaxFileBytes + 1> ciphertext;
  DWORD file_size = 0;
  if (!ReadFile(file.get(), ciphertext.data(),
                static_cast<DWORD>(ciphertext.size()), &file_size, nullptr) ||
      file_size == 0 || file_size > kMaxFileBytes) {
    return {};
  }

  DATA_BLOB encrypted = {file_size, ciphertext.data()};
  DATA_BLOB decrypted = {};
  if (!CryptUnprotectData(&encrypted, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &decrypted)) {
    return {};
  }
  const wil::unique_hlocal_ptr<BYTE> data(decrypted.pbData);
  if (!data || decrypted.cbData <= kFormat.size() ||
      decrypted.cbData > kMaxFileBytes ||
      std::string_view(reinterpret_cast<const char*>(data.get()),
                       kFormat.size()) != kFormat) {
    return {};
  }

  Decompressor decompressor;
  if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS, nullptr,
                          decompressor.put())) {
    return {};
  }
  std::array<char, kMaxTextBytes> text;
  SIZE_T text_size = 0;
  if (!Decompress(decompressor.get(), data.get() + kFormat.size(),
                  decrypted.cbData - kFormat.size(), text.data(), text.size(),
                  &text_size) ||
      text_size > text.size()) {
    return {};
  }
  const std::string_view decoded(text.data(), text_size);
  if (!strings::IsValidUtf8(decoded) ||
      strings::Utf8SubstringFromEnd(decoded, kMaxCharacters).size() !=
          decoded.size()) {
    return {};
  }
  return std::string(decoded);
}

bool IsMissing(DWORD error) {
  return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

bool DeleteIfPresent(const std::filesystem::path& path) {
  return DeleteFileW(path.c_str()) || IsMissing(GetLastError());
}

bool DeleteHistory(const std::filesystem::path& path,
                   const std::filesystem::path& temporary,
                   const std::filesystem::path& marker) {
  {
    // Create the marker first so a locked history file cannot be restored.
    const wil::unique_hfile file(CreateFileW(
        marker.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, CREATE_NEW, FILE_FLAG_WRITE_THROUGH, nullptr));
    if (file) {
      FlushFileBuffers(file.get());
    }
  }
  const bool deleted = DeleteIfPresent(path);
  if (!DeleteIfPresent(temporary) || !deleted) {
    return false;
  }
  DeleteIfPresent(marker);
  return true;
}

bool WriteAtomically(const std::filesystem::path& path,
                     const std::filesystem::path& temporary,
                     const DATA_BLOB& data) {
  if (!DeleteIfPresent(temporary)) {
    return false;
  }
  wil::unique_hfile file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0,
                                   nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL,
                                   nullptr));
  if (!file) {
    return false;
  }
  DWORD written = 0;
  const bool saved = WriteFile(file.get(), data.pbData, data.cbData, &written,
                               nullptr) &&
                     written == data.cbData && FlushFileBuffers(file.get());
  file.reset();
  if (saved && MoveFileExW(temporary.c_str(), path.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    return true;
  }
  DeleteIfPresent(temporary);
  return false;
}

bool PersistHistory(const std::filesystem::path& path,
                    const std::filesystem::path& temporary,
                    std::string_view text) {
  Compressor compressor;
  if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS, nullptr, compressor.put())) {
    return false;
  }
  std::array<BYTE, kMaxFileBytes> compressed;
  std::ranges::copy(kFormat, compressed.begin());
  SIZE_T compressed_size = 0;
  if (!Compress(compressor.get(), text.data(), text.size(),
                compressed.data() + kFormat.size(),
                compressed.size() - kFormat.size(), &compressed_size)) {
    return false;
  }
  DATA_BLOB plaintext = {static_cast<DWORD>(kFormat.size() + compressed_size),
                         compressed.data()};
  DATA_BLOB encrypted = {};
  if (!CryptProtectData(&plaintext, nullptr, nullptr, nullptr, nullptr,
                        CRYPTPROTECT_UI_FORBIDDEN, &encrypted)) {
    return false;
  }
  const wil::unique_hlocal_ptr<BYTE> data(encrypted.pbData);
  return data && encrypted.cbData <= kMaxFileBytes &&
         WriteAtomically(path, temporary, encrypted);
}

}  // namespace

CatjInputHistory::CatjInputHistory(std::filesystem::path path)
    : path_(std::move(path)), worker_(&CatjInputHistory::Run, this) {}

CatjInputHistory::~CatjInputHistory() {
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
  worker_.join();
}

void CatjInputHistory::Append(std::string_view confirmed_utf8,
                             bool starts_new_run) {
  if (confirmed_utf8.empty() || !strings::IsValidUtf8(confirmed_utf8)) {
    return;
  }
  {
    const std::lock_guard lock(mutex_);
    if (revision_ == 0) {
      first_append_starts_new_run_ = starts_new_run;
    }
    AppendTo(history_, confirmed_utf8, starts_new_run);
    ++revision_;
  }
  wake_.notify_all();
}

std::string CatjInputHistory::Snapshot() {
  const std::lock_guard lock(mutex_);
  return history_;
}

bool CatjInputHistory::Clear() {
  const std::lock_guard serialize_clear(clear_mutex_);
  std::unique_lock lock(mutex_);
  history_.clear();
  const uint64_t target = ++revision_;
  clear_revision_ = target;
  wake_.notify_all();
  wake_.wait(lock, [this, target] { return completed_clear_revision_ >= target; });
  return clear_succeeded_;
}

void CatjInputHistory::Run() {
  std::filesystem::path temporary = path_;
  temporary += L".tmp";
  std::filesystem::path marker = path_;
  marker += L".cleared";
  DeleteIfPresent(temporary);

  std::string restored;
  if (GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES) {
    DeleteHistory(path_, temporary, marker);
  } else if (IsMissing(GetLastError())) {
    restored = ReadHistory(path_);
  }
  std::unique_lock lock(mutex_);
  if (clear_revision_ == 0) {
    AppendTo(restored, history_, first_append_starts_new_run_);
    history_ = std::move(restored);
  }

  for (;;) {
    wake_.wait(lock,
               [this] { return stopping_ || revision_ != attempted_revision_; });
    if (revision_ == attempted_revision_) {
      return;
    }
    if (!stopping_ && clear_revision_ <= attempted_revision_) {
      wake_.wait_for(lock, kWriteDelay, [this] {
        return stopping_ || clear_revision_ > attempted_revision_;
      });
    }

    const uint64_t target = revision_;
    const uint64_t clear_target = clear_revision_;
    const bool clearing = clear_target > completed_clear_revision_;
    const std::string text = history_;
    lock.unlock();
    const bool deleted = clearing && DeleteHistory(path_, temporary, marker);
    const bool saved = !text.empty() && PersistHistory(path_, temporary, text);
    const bool finalized = text.empty() || (saved && DeleteIfPresent(marker));
    if ((clearing && !deleted && !saved) || !finalized) {
      LOG(WARNING) << "Could not update the encrypted CatJapaneseInput history";
    }
    lock.lock();
    if (clearing) {
      completed_clear_revision_ = clear_target;
      clear_succeeded_ = deleted || saved;
    }
    attempted_revision_ = target;
    wake_.notify_all();
  }
}

}  // namespace mozc::win32
