#include "win32/catj/history_storage.h"

#include <windows.h>

#include <compressapi.h>
#include <dpapi.h>
#include <wil/resource.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <vector>

#include "absl/log/log.h"

namespace mozc::win32 {
namespace {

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

bool Absent(const std::filesystem::path& path) {
  return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES &&
         IsMissing(GetLastError());
}

void MarkForDeletion(const std::filesystem::path& marker) {
  const wil::unique_hfile file(CreateFileW(
      marker.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE,
      nullptr, CREATE_NEW, FILE_FLAG_WRITE_THROUGH, nullptr));
  if (file) FlushFileBuffers(file.get());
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
    : path_(path), temporary_(path), marker_(path), pending_(path) {
  temporary_ += L".tmp";
  marker_ += L".cleared";
  pending_ += L".pending";
  pending_marker_ = pending_;
  pending_marker_ += L".cleared";
}

CatjHistoryStorage::Callbacks CatjHistoryStorage::callbacks() const {
  return {this, Read, Expand, Write, Clear, Warn};
}

CatjHistoryStorage::Recovery CatjHistoryStorage::Recover() const noexcept {
  // A marker targets the old primary only. A committed .pending file is
  // already encrypted and belongs to the next generation, unlike .tmp.
  // Another explicit clear may have targeted that generation as well.
  if (GetFileAttributesW(pending_marker_.c_str()) != INVALID_FILE_ATTRIBUTES) {
    if (!DeleteIfPresent(pending_) || !DeleteIfPresent(pending_marker_)) {
      return Recovery::kRetry;
    }
  } else if (!IsMissing(GetLastError())) {
    return Recovery::kRetry;
  }
  if (GetFileAttributesW(marker_.c_str()) != INVALID_FILE_ATTRIBUTES) {
    if (!DeleteIfPresent(path_)) return Recovery::kRetry;
    if (!DeleteIfPresent(marker_)) return Recovery::kMarkerLocked;
  } else if (!IsMissing(GetLastError())) {
    return Recovery::kRetry;
  }
  // Also resume a shutdown between removal of the marker and this rename.
  if (!Absent(pending_) &&
      !MoveFileExW(pending_.c_str(), path_.c_str(), MOVEFILE_WRITE_THROUGH)) {
    return Recovery::kRetry;
  }
  return Recovery::kReady;
}

CatjHistoryStorage::Status CatjHistoryStorage::Read(
    const CatjHistoryStorage* storage, uint8_t* output, size_t capacity,
    size_t* size) noexcept {
  DeleteIfPresent(storage->temporary_);
  if (storage->Recover() != Recovery::kReady) return Status::kRetry;

  const wil::unique_hfile file(CreateFileW(
      storage->path_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!file) {
    return IsMissing(GetLastError()) ? Status::kMissing : Status::kRetry;
  }
  LARGE_INTEGER file_size;
  if (!GetFileSizeEx(file.get(), &file_size)) return Status::kRetry;
  if (file_size.QuadPart <= 0) return Status::kCorrupt;
  if (static_cast<uint64_t>(file_size.QuadPart) > capacity) {
    // The worker checks this size against the format limit before retrying.
    if (static_cast<uint64_t>(file_size.QuadPart) <= SIZE_MAX) {
      *size = static_cast<size_t>(file_size.QuadPart);
    }
    return Status::kUnsupported;
  }
  std::vector<BYTE> ciphertext(static_cast<size_t>(file_size.QuadPart));
  DWORD bytes_read = 0;
  if (!ReadFile(file.get(), ciphertext.data(),
                static_cast<DWORD>(ciphertext.size()), &bytes_read, nullptr) ||
      bytes_read != ciphertext.size()) {
    return Status::kRetry;
  }

  DATA_BLOB encrypted = {bytes_read, ciphertext.data()};
  DATA_BLOB decrypted = {};
  if (!CryptUnprotectData(&encrypted, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &decrypted)) {
    return GetLastError() == ERROR_INVALID_DATA ? Status::kCorrupt
                                                : Status::kRetry;
  }
  const wil::unique_hlocal_ptr<BYTE> data(decrypted.pbData);
  if (!data || decrypted.cbData > capacity) return Status::kCorrupt;
  std::memcpy(output, data.get(), decrypted.cbData);
  *size = decrypted.cbData;
  return Status::kLoaded;
}

CatjHistoryStorage::Status CatjHistoryStorage::Expand(
    catj::rust::Bytes compressed, uint8_t* output, size_t capacity,
    size_t* size) noexcept {
  Decompressor decompressor;
  if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS, nullptr,
                          decompressor.put())) {
    return Status::kRetry;
  }
  if (!Decompress(decompressor.get(), compressed.data, compressed.len, output,
                  capacity, size)) {
    // XPRESS writes the required output size to *size on this error.
    if (GetLastError() == ERROR_INSUFFICIENT_BUFFER) return Status::kUnsupported;
    return GetLastError() == ERROR_BAD_COMPRESSION_BUFFER ? Status::kCorrupt
                                                         : Status::kRetry;
  }
  return Status::kLoaded;
}

bool CatjHistoryStorage::Write(const CatjHistoryStorage* storage,
                               catj::rust::Bytes format,
                               catj::rust::Bytes payload,
                               size_t capacity) noexcept {
  Compressor compressor;
  if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS, nullptr, compressor.put()) ||
      format.len >= capacity) {
    return false;
  }
  std::vector<BYTE> compressed(capacity);
  std::memcpy(compressed.data(), format.data, format.len);
  SIZE_T compressed_size = 0;
  if (!Compress(compressor.get(), payload.data, payload.len,
                compressed.data() + format.len, capacity - format.len,
                &compressed_size)) {
    return false;
  }
  DATA_BLOB plaintext = {static_cast<DWORD>(format.len + compressed_size),
                         compressed.data()};
  DATA_BLOB encrypted = {};
  if (!CryptProtectData(&plaintext, nullptr, nullptr, nullptr, nullptr,
                        CRYPTPROTECT_UI_FORBIDDEN, &encrypted)) {
    return false;
  }
  const wil::unique_hlocal_ptr<BYTE> data(encrypted.pbData);
  if (!data || encrypted.cbData > capacity) return false;
  // Never publish a new primary while it could be mistaken for the old one.
  // The worker may save later input even if Clear() just reported failure.
  const auto state = storage->Recover();
  if (state == Recovery::kRetry) return false;
  const auto& destination =
      state == Recovery::kMarkerLocked ? storage->pending_ : storage->path_;
  return WriteAtomically(destination, storage->temporary_, encrypted);
}

bool CatjHistoryStorage::Clear(const CatjHistoryStorage* storage) noexcept {
  // Record deletion before touching either file, even if it is locked.
  if (!Absent(storage->pending_)) MarkForDeletion(storage->pending_marker_);
  MarkForDeletion(storage->marker_);
  const bool deleted = DeleteIfPresent(storage->path_);
  const bool pending_deleted = DeleteIfPresent(storage->pending_) &&
                               DeleteIfPresent(storage->pending_marker_);
  if (!DeleteIfPresent(storage->temporary_) || !deleted || !pending_deleted) {
    return false;
  }
  return DeleteIfPresent(storage->marker_);
}

void CatjHistoryStorage::Warn(Warning warning) noexcept {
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

}  // namespace mozc::win32
