#include "win32/catj/efficiency_log.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <ctime>
#endif
#include <type_traits>

#include "catj/catj_rust.h"

namespace mozc::win32 {
namespace {

// Mirror the two numeric records in rust/src/daily.rs.
using Day = CatjEfficiencyLog::Day;
using Sample = catj::EfficiencySample;
static_assert(std::is_standard_layout_v<Day> && sizeof(Day) == 88);
static_assert(std::is_standard_layout_v<Sample> && sizeof(Sample) == 24);
static_assert(sizeof(CatjEfficiencyLog::Days) == 30 * sizeof(Day));

struct Log;
extern "C" {
#ifdef _WIN32
Log* catj_windows_log_new(const wchar_t*, size_t);
#else
Log* catj_log_new(catj::rust::Bytes);
#endif
void catj_log_drop(Log*);
uint64_t catj_log_epoch(const Log*);
bool catj_log_enable(const Log*, bool);
bool catj_log_reset(const Log*);
void catj_log_record(const Log*, const Sample*, uint32_t);
bool catj_log_read(const Log*, Day*, bool*);
void catj_log_add(Day*, Day);
}

}  // namespace

struct CatjEfficiencyLog::Impl {
  explicit Impl(const std::filesystem::path& path)
#ifdef _WIN32
      : log(catj_windows_log_new(path.c_str(), path.native().size())) {}
#else
      : log(catj_log_new(catj::rust::Bytes(path.native()))) {}
#endif
  ~Impl() { catj_log_drop(log); }
  Log* const log;
};

CatjEfficiencyLog::CatjEfficiencyLog(const std::filesystem::path& path)
    : impl_(std::make_unique<Impl>(path)) {}
CatjEfficiencyLog::~CatjEfficiencyLog() = default;

uint64_t CatjEfficiencyLog::Epoch() const {
  return impl_->log ? catj_log_epoch(impl_->log) : 0;
}

bool CatjEfficiencyLog::SetEnabled(bool enabled) {
  return impl_->log && catj_log_enable(impl_->log, enabled);
}

bool CatjEfficiencyLog::Reset() {
  return impl_->log && catj_log_reset(impl_->log);
}

void CatjEfficiencyLog::Day::AddCounts(const Day& other) {
  catj_log_add(this, other);
}

void CatjEfficiencyLog::Record(const catj::EfficiencySample& sample, uint32_t date) {
  if (!impl_->log || !sample.epoch) return;
  if (!date) {
#ifdef _WIN32
    SYSTEMTIME now;
    GetLocalTime(&now);
    date = now.wYear * 10000 + now.wMonth * 100 + now.wDay;
#else
    std::time_t now = std::time(nullptr);
    std::tm local{};
    if (!localtime_r(&now, &local)) return;
    date = (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
#endif
  }
  catj_log_record(impl_->log, &sample, date);
}

bool CatjEfficiencyLog::Read(Days& days, bool* enabled) const {
  bool recording = false;
  days = {};
  const bool ok = impl_->log && catj_log_read(impl_->log, days.data(), &recording);
  if (enabled) *enabled = ok && recording;
  return ok;
}

}  // namespace mozc::win32
