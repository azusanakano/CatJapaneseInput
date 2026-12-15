#include "win32/catj/history_storage.h"

#include <windows.h>

#include <compressapi.h>
#include <dpapi.h>
#include <wil/resource.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/unicode.h"

namespace mozc::win32 {
namespace {

// Older files could contain up to 8,193 four-byte scalars.
constexpr size_t kMaxReadableTextBytes =
    std::max(CatjHistoryStorage::kMaxTextBytes, size_t{8193 * 4});
constexpr size_t kTextSizeBytes = 4;
constexpr size_t kMaxPayloadBytes =
    kTextSizeBytes + kMaxReadableTextBytes +
    catj::CorrectionHistory::kMaxSerializedBytes;
// Allow overhead for XPRESS and DPAPI, including incompressible input.
constexpr size_t kMaxFileBytes = kMaxPayloadBytes + 16 * 1024;
constexpr std::string_view kLegacyFormat = "CatjInputHistory1";
constexpr std::string_view kCurrentFormat = "CatjInputHistory2";

using Compressor = wil::unique_any<COMPRESSOR_HANDLE,
                                   decltype(&CloseCompressor), CloseCompressor>;
using Decompressor =
    wil::unique_any<DECOMPRESSOR_HANDLE, decltype(&CloseDecompressor),
                    CloseDecompressor>;

bool IsMissing(DWORD error) {
  return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

bool DeleteIfPresent(const std::filesystem::path& path) {
  return DeleteFileW(path.c_str()) || IsMissing(GetLastError());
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
  const bool saved =
      WriteFile(file.get(), data.pbData, data.cbData, &written, nullptr) &&
      written == data.cbData && FlushFileBuffers(file.get());
  file.reset();
  if (saved &&
      MoveFileExW(temporary.c_str(), path.c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    return true;
  }
  DeleteIfPresent(temporary);
  return false;
}

}  // namespace

CatjHistoryStorage::CatjHistoryStorage(const std::filesystem::path& path)
    : path_(path), temporary_(path), marker_(path) {
  temporary_ += L".tmp";
  marker_ += L".cleared";
}

CatjHistoryStorage::Snapshot CatjHistoryStorage::Restore() const {
  DeleteIfPresent(temporary_);
  if (GetFileAttributesW(marker_.c_str()) != INVALID_FILE_ATTRIBUTES) {
    Clear();
    return {RestoreStatus::kCleared, {}, {}};
  }
  if (!IsMissing(GetLastError())) {
    return {RestoreStatus::kRetry, {}, {}};
  }

  const wil::unique_hfile file(CreateFileW(
      path_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!file) {
    const auto status = IsMissing(GetLastError()) ? RestoreStatus::kMissing
                                                  : RestoreStatus::kRetry;
    return {status, {}, {}};
  }
  LARGE_INTEGER file_size;
  if (!GetFileSizeEx(file.get(), &file_size)) {
    return {RestoreStatus::kRetry, {}, {}};
  }
  if (file_size.QuadPart <= 0) {
    return {RestoreStatus::kCorrupt, {}, {}};
  }
  if (file_size.QuadPart > kMaxFileBytes) {
    return {RestoreStatus::kUnsupported, {}, {}};
  }
  std::vector<BYTE> ciphertext(static_cast<size_t>(file_size.QuadPart));
  DWORD bytes_read = 0;
  if (!ReadFile(file.get(), ciphertext.data(),
                static_cast<DWORD>(ciphertext.size()), &bytes_read, nullptr) ||
      bytes_read != ciphertext.size()) {
    return {RestoreStatus::kRetry, {}, {}};
  }

  DATA_BLOB encrypted = {bytes_read, ciphertext.data()};
  DATA_BLOB decrypted = {};
  if (!CryptUnprotectData(&encrypted, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &decrypted)) {
    const auto status = GetLastError() == ERROR_INVALID_DATA
                            ? RestoreStatus::kCorrupt
                            : RestoreStatus::kRetry;
    return {status, {}, {}};
  }
  const wil::unique_hlocal_ptr<BYTE> data(decrypted.pbData);
  if (!data || decrypted.cbData <= kCurrentFormat.size() ||
      decrypted.cbData > kMaxFileBytes) {
    return {RestoreStatus::kCorrupt, {}, {}};
  }
  const std::string_view format(reinterpret_cast<const char*>(data.get()),
                                kCurrentFormat.size());
  if (format != kLegacyFormat && format != kCurrentFormat) {
    return {RestoreStatus::kUnsupported, {}, {}};
  }

  Decompressor decompressor;
  if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS, nullptr,
                          decompressor.put())) {
    return {RestoreStatus::kRetry, {}, {}};
  }
  std::vector<char> payload(format == kLegacyFormat ? kMaxReadableTextBytes
                                                    : kMaxPayloadBytes);
  SIZE_T payload_size = 0;
  if (!Decompress(decompressor.get(), data.get() + format.size(),
                  decrypted.cbData - format.size(), payload.data(),
                  payload.size(), &payload_size)) {
    const auto status = GetLastError() == ERROR_BAD_COMPRESSION_BUFFER
                            ? RestoreStatus::kCorrupt
                            : RestoreStatus::kRetry;
    return {status, {}, {}};
  }
  if (payload_size > payload.size()) {
    return {RestoreStatus::kUnsupported, {}, {}};
  }

  std::string_view text(payload.data(), payload_size);
  std::optional<catj::CorrectionHistory> corrections;
  if (format == kCurrentFormat) {
    if (text.size() < kTextSizeBytes) {
      return {RestoreStatus::kCorrupt, {}, {}};
    }
    uint32_t text_size = 0;
    for (size_t i = 0; i < kTextSizeBytes; ++i) {
      text_size |= static_cast<uint32_t>(static_cast<unsigned char>(text[i]))
                   << (i * 8);
    }
    text.remove_prefix(kTextSizeBytes);
    if (text_size > kMaxReadableTextBytes || text_size > text.size()) {
      return {RestoreStatus::kCorrupt, {}, {}};
    }
    corrections = catj::CorrectionHistory::Deserialize(text.substr(text_size));
    if (!corrections) {
      return {RestoreStatus::kUnsupported, {}, {}};
    }
    text = text.substr(0, text_size);
  }
  if (!strings::IsValidUtf8(text)) {
    return {RestoreStatus::kCorrupt, {}, {}};
  }
  return {RestoreStatus::kLoaded, std::string(text), std::move(corrections)};
}

bool CatjHistoryStorage::Save(
    std::string_view text, const catj::CorrectionHistory* corrections) const {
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
         WriteAtomically(path_, temporary_, encrypted) &&
         DeleteIfPresent(marker_);
}

bool CatjHistoryStorage::Clear() const {
  {
    // Create the marker first so a locked history file cannot be restored.
    const wil::unique_hfile file(CreateFileW(
        marker_.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, CREATE_NEW, FILE_FLAG_WRITE_THROUGH, nullptr));
    if (file) {
      FlushFileBuffers(file.get());
    }
  }
  const bool deleted = DeleteIfPresent(path_);
  if (!DeleteIfPresent(temporary_) || !deleted) {
    return false;
  }
  DeleteIfPresent(marker_);
  return true;
}

}  // namespace mozc::win32
