#include "win32/catj/input_history.h"

#include <windows.h>

#include <compressapi.h>
#include <dpapi.h>
#include <wil/resource.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/log/log.h"
#include "base/strings/unicode.h"

namespace mozc::win32 {
namespace {

constexpr size_t kMaxTextBytes = 32 * 1024;
// Older files could contain up to 8,193 four-byte scalars.
constexpr size_t kMaxReadableTextBytes = std::max(kMaxTextBytes, size_t{8193 * 4});
constexpr size_t kTextSizeBytes = 4;
constexpr size_t kMaxPayloadBytes = kTextSizeBytes + kMaxReadableTextBytes +
                                    catj::CorrectionHistory::kMaxSerializedBytes;
// Allow overhead for XPRESS and DPAPI, including incompressible input.
constexpr size_t kMaxFileBytes = kMaxPayloadBytes + 16 * 1024;
constexpr std::string_view kLegacyFormat = "CatjInputHistory1";
constexpr std::string_view kCurrentFormat = "CatjInputHistory2";
constexpr auto kWriteDelay = std::chrono::milliseconds(250);

using Compressor = wil::unique_any<COMPRESSOR_HANDLE,
                                   decltype(&CloseCompressor), CloseCompressor>;
using Decompressor =
    wil::unique_any<DECOMPRESSOR_HANDLE, decltype(&CloseDecompressor),
                    CloseDecompressor>;

struct StoredHistory {
  std::string text;
  std::optional<catj::CorrectionHistory> corrections;
};

// The caller has already validated the UTF-8.
std::string_view RetainedSuffix(std::string_view text) {
  if (text.size() > kMaxTextBytes) {
    text.remove_prefix(text.size() - kMaxTextBytes);
    while ((static_cast<unsigned char>(text.front()) & 0xc0) == 0x80) {
      text.remove_prefix(1);
    }
  }
  return text;
}

bool AppendTo(std::string& history, std::string_view text, bool starts_new_run) {
  if (text.empty()) {
    return false;
  }
  if (text.size() >= kMaxTextBytes) {
    // The previous text and its separator are outside the byte window.
    const auto retained = RetainedSuffix(text);
    const bool truncated = retained.size() != text.size() || !history.empty();
    history.assign(retained);
    return truncated;
  }
  if (!history.empty() && starts_new_run) {
    history.push_back('\n');
  }
  history.append(text);
  const size_t discarded = history.size() - RetainedSuffix(history).size();
  history.erase(0, discarded);
  return discarded != 0;
}

StoredHistory ReadHistory(const std::filesystem::path& path) {
  const wil::unique_hfile file(CreateFileW(
      path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!file) {
    return {};
  }
  LARGE_INTEGER file_size;
  if (!GetFileSizeEx(file.get(), &file_size) || file_size.QuadPart <= 0 ||
      file_size.QuadPart > kMaxFileBytes) {
    return {};
  }
  std::vector<BYTE> ciphertext(static_cast<size_t>(file_size.QuadPart));
  DWORD bytes_read = 0;
  if (!ReadFile(file.get(), ciphertext.data(),
                static_cast<DWORD>(ciphertext.size()), &bytes_read, nullptr) ||
      bytes_read != ciphertext.size()) {
    return {};
  }

  DATA_BLOB encrypted = {bytes_read, ciphertext.data()};
  DATA_BLOB decrypted = {};
  if (!CryptUnprotectData(&encrypted, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &decrypted)) {
    return {};
  }
  const wil::unique_hlocal_ptr<BYTE> data(decrypted.pbData);
  if (!data || decrypted.cbData <= kCurrentFormat.size() ||
      decrypted.cbData > kMaxFileBytes) {
    return {};
  }
  const std::string_view format(reinterpret_cast<const char*>(data.get()),
                                kCurrentFormat.size());
  if (format != kLegacyFormat && format != kCurrentFormat) {
    return {};
  }

  Decompressor decompressor;
  if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS, nullptr,
                          decompressor.put())) {
    return {};
  }
  std::vector<char> payload(format == kLegacyFormat ? kMaxReadableTextBytes
                                                    : kMaxPayloadBytes);
  SIZE_T payload_size = 0;
  if (!Decompress(decompressor.get(), data.get() + format.size(),
                  decrypted.cbData - format.size(), payload.data(),
                  payload.size(), &payload_size) ||
      payload_size > payload.size()) {
    return {};
  }

  std::string_view text(payload.data(), payload_size);
  std::optional<catj::CorrectionHistory> corrections;
  if (format == kCurrentFormat) {
    if (text.size() < kTextSizeBytes) {
      return {};
    }
    uint32_t text_size = 0;
    for (size_t i = 0; i < kTextSizeBytes; ++i) {
      text_size |= static_cast<uint32_t>(static_cast<unsigned char>(text[i]))
                   << (i * 8);
    }
    text.remove_prefix(kTextSizeBytes);
    if (text_size > kMaxReadableTextBytes || text_size > text.size()) {
      return {};
    }
    corrections = catj::CorrectionHistory::Deserialize(text.substr(text_size));
    text = text.substr(0, text_size);
  }
  if (!strings::IsValidUtf8(text)) {
    return {};
  }
  return {std::string(RetainedSuffix(text)), std::move(corrections)};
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
                    std::string_view text,
                    const catj::CorrectionHistory* corrections) {
  // V1 is a compressed UTF-8 string. V2 prefixes that string with its byte
  // length (little endian) and appends a serialized correction history.
  const std::string_view format = corrections ? kCurrentFormat : kLegacyFormat;
  std::string payload;
  if (corrections) {
    for (size_t i = 0; i < kTextSizeBytes; ++i) {
      payload.push_back(static_cast<char>((text.size() >> (i * 8)) & 0xff));
    }
    payload.append(text);
    payload.append(corrections->Serialize());
    text = payload;
  }
  Compressor compressor;
  if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS, nullptr, compressor.put())) {
    return false;
  }
  std::vector<BYTE> compressed(kMaxFileBytes);
  std::ranges::copy(format, compressed.begin());
  SIZE_T compressed_size = 0;
  if (!Compress(compressor.get(), text.data(), text.size(),
                compressed.data() + format.size(),
                compressed.size() - format.size(), &compressed_size)) {
    return false;
  }
  DATA_BLOB plaintext = {static_cast<DWORD>(format.size() + compressed_size),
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

bool CatjInputHistory::Append(std::string_view confirmed_utf8,
                             bool starts_new_run,
                             std::optional<uint64_t> expected_generation) {
  if (confirmed_utf8.empty() || !strings::IsValidUtf8(confirmed_utf8)) {
    return false;
  }
  {
    const std::lock_guard lock(mutex_);
    if (expected_generation && *expected_generation != clear_revision_) {
      return false;
    }
    if (history_.empty()) {
      first_append_starts_new_run_ = starts_new_run;
    }
    history_truncated_ |= AppendTo(history_, confirmed_utf8, starts_new_run);
    ++revision_;
  }
  wake_.notify_all();
  return true;
}

std::string CatjInputHistory::Snapshot() {
  const std::lock_guard lock(mutex_);
  return history_;
}

uint64_t CatjInputHistory::CorrectionGeneration() {
  const std::lock_guard lock(mutex_);
  return clear_revision_;
}

void CatjInputHistory::RecordCorrection(catj::Correction correction,
                                       uint64_t expected_generation) {
  {
    const std::lock_guard lock(mutex_);
    if (clear_revision_ != expected_generation) {
      return;
    }
    auto updated = corrections_
                       ? std::make_shared<catj::CorrectionHistory>(*corrections_)
                       : std::make_shared<catj::CorrectionHistory>();
    updated->Record(std::move(correction));
    if (updated->empty()) {
      return;
    }
    corrections_ = std::move(updated);
    ++revision_;
  }
  wake_.notify_all();
}

std::shared_ptr<const catj::CorrectionHistory>
CatjInputHistory::CorrectionSnapshot() {
  const std::lock_guard lock(mutex_);
  return corrections_;
}

bool CatjInputHistory::Clear() {
  const std::lock_guard serialize_clear(clear_mutex_);
  std::unique_lock lock(mutex_);
  history_.clear();
  corrections_.reset();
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

  StoredHistory restored;
  if (GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES) {
    DeleteHistory(path_, temporary, marker);
  } else if (IsMissing(GetLastError())) {
    restored = ReadHistory(path_);
  }
  std::unique_lock lock(mutex_);
  if (clear_revision_ == 0) {
    // Appends may already have discarded text while the worker was reading.
    // In that case the restored text precedes the entire retained suffix.
    if (!history_truncated_) {
      AppendTo(restored.text, history_, first_append_starts_new_run_);
      history_ = std::move(restored.text);
    }
    if (restored.corrections && !restored.corrections->empty()) {
      if (corrections_) {
        for (const auto& correction : corrections_->entries()) {
          restored.corrections->Record(correction);
        }
      }
      corrections_ = std::make_shared<catj::CorrectionHistory>(
          std::move(*restored.corrections));
    }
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
    const auto corrections = corrections_;
    const bool has_data = !text.empty() || corrections;
    lock.unlock();
    const bool deleted = clearing && DeleteHistory(path_, temporary, marker);
    const bool saved = has_data && PersistHistory(path_, temporary, text,
                                                    corrections.get());
    const bool finalized = !has_data || (saved && DeleteIfPresent(marker));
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
