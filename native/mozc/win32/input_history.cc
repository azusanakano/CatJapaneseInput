#include "win32/catj/input_history.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/log/log.h"
#include "base/strings/unicode.h"
#include "win32/catj/history_storage.h"

namespace mozc::win32 {
namespace {

constexpr size_t kMaxTextBytes = CatjHistoryStorage::kMaxTextBytes;
constexpr auto kWriteDelay = std::chrono::milliseconds(250);
constexpr auto kMaxRetryDelay = std::chrono::milliseconds(30'000);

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

bool AppendTo(std::string& history, std::string_view text,
              bool starts_new_run) {
  if (text.size() >= kMaxTextBytes) {
    // The previous text and its separator are outside the byte window.
    const auto retained = RetainedSuffix(text);
    const bool truncated = retained.size() != text.size() || !history.empty();
    history.assign(retained);
    return truncated;
  }
  if (!text.empty() && !history.empty() && starts_new_run) {
    history.push_back('\n');
  }
  history.append(text);
  // Trim legacy snapshots even if there is no new input to merge.
  const size_t discarded = history.size() - RetainedSuffix(history).size();
  history.erase(0, discarded);
  return discarded != 0;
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
  const CatjHistoryStorage storage(path_);
  using RestoreStatus = CatjHistoryStorage::RestoreStatus;
  std::unique_lock lock(mutex_);
  auto restore_delay = kWriteDelay;
  const auto interrupted = [this] { return stopping_ || clear_revision_ != 0; };
  while (clear_revision_ == 0) {
    const bool final_attempt = stopping_;
    lock.unlock();
    auto restored = storage.Restore();
    lock.lock();
    if (clear_revision_ != 0) {
      break;
    }
    if (restored.status == RestoreStatus::kRetry) {
      // A failed read cannot authorize replacing the original. Keep appends
      // in memory and make one last attempt on shutdown without waiting.
      if (final_attempt) {
        LOG(WARNING) << "Could not restore the CatJapaneseInput history";
        return;
      }
      wake_.wait_for(lock, restore_delay, interrupted);
      restore_delay = std::min(2 * restore_delay, kMaxRetryDelay);
      continue;
    }
    if (restored.status == RestoreStatus::kUnsupported) {
      // Only a deliberate clear may discard an unknown format.
      LOG(WARNING) << "Unsupported CatJapaneseInput history format";
      wake_.wait(lock, interrupted);
      if (clear_revision_ == 0) {
        return;
      }
      break;
    }
    if (restored.status != RestoreStatus::kLoaded) {
      break;
    }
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
    break;
  }

  // A failed write is still dirty. Clear and shutdown interrupt backoff, and
  // every retry takes a fresh snapshot so it cannot replay a cleared one.
  uint64_t persisted_revision = 0;
  auto delay = kWriteDelay;
  for (;;) {
    wake_.wait(lock,
               [&] { return stopping_ || revision_ != persisted_revision; });
    if (revision_ == persisted_revision) {
      return;
    }
    wake_.wait_for(lock, delay, [this] {
      return stopping_ || clear_revision_ > completed_clear_revision_;
    });

    const bool final_attempt = stopping_;
    const uint64_t target = revision_;
    const uint64_t clear_target = clear_revision_;
    const bool clearing = clear_target > persisted_revision;
    const std::string text = history_;
    const auto corrections = corrections_;
    const bool has_data = !text.empty() || corrections;
    lock.unlock();
    const bool deleted = clearing && storage.Clear();
    const bool finalized =
        has_data ? storage.Save(text, corrections.get()) : deleted;
    if (!finalized && (delay == kWriteDelay || final_attempt)) {
      LOG(WARNING) << "Could not update the encrypted CatJapaneseInput history";
    }
    lock.lock();
    if (clear_target > completed_clear_revision_) {
      completed_clear_revision_ = clear_target;
      clear_succeeded_ = deleted || finalized;
      wake_.notify_all();
    }
    if (final_attempt) {
      return;
    }
    if (finalized) {
      persisted_revision = target;
      delay = kWriteDelay;
    } else {
      // A clear may have succeeded even if saving later input failed.
      if (deleted) {
        persisted_revision = clear_target;
      }
      delay = std::min(2 * delay, kMaxRetryDelay);
    }
  }
}

}  // namespace mozc::win32
