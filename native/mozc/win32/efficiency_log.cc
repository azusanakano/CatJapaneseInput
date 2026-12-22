#include "win32/catj/efficiency_log.h"

#include <windows.h>
#include <wil/resource.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <mutex>
#include <utility>

namespace mozc::win32 {
namespace {

constexpr uint64_t kFormat = 0x314646454a544143ULL;  // CATJEFF1
struct Layout {
  uint64_t format;
  alignas(8) uint64_t epoch;
  CatjEfficiencyLog::Days days;
};
static_assert(sizeof(Layout) == 16 + 30 * 88);

// Coordinate the server and the settings process. Only initialization and
// operations on a complete snapshot require a lock. No UI work under lock.
class FileLock {
 public:
  explicit FileLock(HANDLE file) : file_(file) {
    // A stalled settings process must never block the IME indefinitely.
    constexpr DWORD flags = LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY;
    for (int i = 0; i < 4; ++i) {
      if (LockFileEx(file_, flags, 0, 1, 0, &offset_)) return;
      if (GetLastError() != ERROR_LOCK_VIOLATION || i == 3) break;
      Sleep(1);
    }
    file_ = nullptr;
  }
  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;
  ~FileLock() {
    if (file_) UnlockFileEx(file_, 0, 1, 0, &offset_);
  }
  explicit operator bool() const { return file_ != nullptr; }

 private:
  OVERLAPPED offset_{};
  HANDLE file_;
};

}  // namespace

struct CatjEfficiencyLog::Impl {
  const std::wstring path;
  wil::unique_hfind_change created;
  wil::unique_hfile file;
  wil::unique_handle mapping;
  std::mutex mutex;
  std::atomic<Layout*> data{nullptr};
  ULONGLONG next_check = 0;

  explicit Impl(const std::filesystem::path& history_path)
      : path(history_path.wstring() + L".efficiency") {
    // A profile which never opts in needs no file. Arm the notification
    // before opening to catch a concurrent first opt-in from the other process.
    created.reset(FindFirstChangeNotificationW(
        history_path.parent_path().c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME));
    Open(false);
  }

  // Called at construction or under mutex. A missing file means "off".
  bool Open(bool create) {
    if (data.load()) return true;
    // A sharing violation can disappear without any directory notification.
    // Retry after a delay, never on every key.
    next_check = GetTickCount64() + 1000;
    wil::unique_hfile opened(CreateFileW(
        path.c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        create ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!opened) {
      if (create || GetLastError() != ERROR_FILE_NOT_FOUND) return false;
      if (created) next_check = UINT64_MAX;
      return true;
    }
    FileLock lock(opened.get());
    LARGE_INTEGER size;
    if (!lock || !GetFileSizeEx(opened.get(), &size) ||
        (size.QuadPart != 0 && size.QuadPart != sizeof(Layout))) return false;
    if (!size.QuadPart && !create) return true;
    wil::unique_handle section(CreateFileMappingW(
        opened.get(), nullptr, PAGE_READWRITE, 0, sizeof(Layout), nullptr));
    if (!section) return false;
    wil::unique_mapview_ptr<Layout> view(static_cast<Layout*>(
        MapViewOfFile(section.get(), FILE_MAP_WRITE, 0, 0, sizeof(Layout))));
    if (!view) return false;
    if (!size.QuadPart) *view = {};
    // A crash can leave the mapping at its final size before the marker
    // is written. Treat only a completely blank layout as uninitialized.
    if (!view->format && !view->epoch && view->days == Days{}) {
      if (!create) return true;
      view->format = kFormat;
      if (!FlushViewOfFile(view.get(), sizeof(Layout))) return false;
    }
    if (view->format != kFormat) return false;
    created.reset();
    file = std::move(opened);
    mapping = std::move(section);
    data.store(view.release());
    return true;
  }
  ~Impl() {
    if (auto* view = data.load()) UnmapViewOfFile(view);
  }
  bool Ready() {
    if (data.load()) return true;
    // Open closes the watcher on success. Poll and rearm under the same
    // lock so another reader cannot race a close or consume the same signal.
    const std::lock_guard local(mutex);
    if (data.load()) return true;
    if (created && WaitForSingleObject(created.get(), 0) == WAIT_OBJECT_0) {
      if (!FindNextChangeNotification(created.get())) created.reset();
    } else if (GetTickCount64() < next_check) {
      return false;
    }
    return Open(false) && data.load() != nullptr;
  }
  std::atomic_ref<uint64_t> Generation() {
    return std::atomic_ref<uint64_t>(data.load()->epoch);
  }
};
static_assert(std::atomic_ref<uint64_t>::is_always_lock_free);

CatjEfficiencyLog::CatjEfficiencyLog(const std::filesystem::path& history_path)
    : impl_(std::make_unique<Impl>(history_path)) {}
CatjEfficiencyLog::~CatjEfficiencyLog() = default;

uint64_t CatjEfficiencyLog::Epoch() const {
  if (!impl_->Ready()) return 0;
  const auto epoch = impl_->Generation().load();
  return (epoch & 1) ? epoch : 0;
}

bool CatjEfficiencyLog::SetEnabled(bool enabled) {
  const std::lock_guard local(impl_->mutex);
  if (!impl_->Open(enabled)) return false;
  if (!impl_->data.load()) return !enabled;
  FileLock lock(impl_->file.get());
  if (!lock) return false;
  if (enabled != ((impl_->Generation().load() & 1) != 0)) {
    impl_->Generation().fetch_add(1);
  }
  return true;
}

bool CatjEfficiencyLog::Reset() {
  const std::lock_guard local(impl_->mutex);
  if (!impl_->Open(false)) return false;
  if (!impl_->data.load()) return true;
  FileLock lock(impl_->file.get());
  if (!lock) return false;
  impl_->data.load()->days = {};
  impl_->Generation().fetch_add(2);
  return true;
}

void CatjEfficiencyLog::Day::AddCounts(const Day& other) {
  commits += other.commits;
  characters += other.characters;
  keys += other.keys;
  converted += other.converted;
  initial += other.initial;
  offered += other.offered;
  top1 += other.top1;
  top3 += other.top3;
  words += other.words;
  pairs += other.pairs;
}

void CatjEfficiencyLog::Record(const catj::EfficiencySample& sample, uint32_t date) {
  if (!sample.epoch || !sample.characters || Epoch() != sample.epoch) return;
  if (!date) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    date = now.wYear * 10000 + now.wMonth * 100 + now.wDay;
  }
  const std::lock_guard local(impl_->mutex);
  FileLock lock(impl_->file.get());
  if (!lock || Epoch() != sample.epoch) return;
  auto& days = impl_->data.load()->days;
  auto day = std::ranges::find(days, date, &Day::date);
  if (day == days.end()) {
    day = std::ranges::min_element(days, {}, &Day::date);
    if (day->date > date) return;
    *day = {};
    day->date = date;
  }
  day->AddCounts({.commits = 1, .characters = sample.characters,
                  .keys = sample.keys, .converted = sample.converted,
                  .initial = sample.initial, .offered = sample.offered,
                  .top1 = sample.top1, .top3 = sample.top3,
                  .words = sample.word, .pairs = sample.pair});
}

bool CatjEfficiencyLog::Read(Days& days, bool* enabled) const {
  {
    const std::lock_guard local(impl_->mutex);
    if (!impl_->Open(false)) return false;
    if (!impl_->data.load()) {
      days = {};
      if (enabled) *enabled = false;
      return true;
    }
    FileLock lock(impl_->file.get());
    if (!lock) return false;
    days = impl_->data.load()->days;
    if (enabled) *enabled = (impl_->Generation().load() & 1) != 0;
  }
  std::ranges::sort(days, std::greater<>(), &Day::date);
  return true;
}

}  // namespace mozc::win32
