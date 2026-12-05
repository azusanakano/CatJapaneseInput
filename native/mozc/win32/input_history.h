#ifndef MOZC_WIN32_CATJ_INPUT_HISTORY_H_
#define MOZC_WIN32_CATJ_INPUT_HISTORY_H_

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace mozc::win32 {

// Owns the input history for one profile. The IME server creates one owner.
// Disk and cryptographic operations run on the worker thread.
class CatjInputHistory {
 public:
  explicit CatjInputHistory(std::filesystem::path path);
  ~CatjInputHistory();

  CatjInputHistory(const CatjInputHistory&) = delete;
  CatjInputHistory& operator=(const CatjInputHistory&) = delete;

  void Append(std::string_view confirmed_utf8, bool starts_new_run);
  std::string Snapshot();

  // Returns whether the worker removed the stored history. The worker marks
  // it for removal before attempting to delete the file.
  bool Clear();

 private:
  void Run();

  const std::filesystem::path path_;
  std::mutex clear_mutex_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::string history_;
  uint64_t revision_ = 0;
  uint64_t clear_revision_ = 0;
  uint64_t completed_clear_revision_ = 0;
  uint64_t attempted_revision_ = 0;
  bool clear_succeeded_ = false;
  bool first_append_starts_new_run_ = false;
  bool stopping_ = false;
  std::thread worker_;
};

}  // namespace mozc::win32

#endif  // MOZC_WIN32_CATJ_INPUT_HISTORY_H_
